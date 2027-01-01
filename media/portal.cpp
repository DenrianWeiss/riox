#include "fusion.hpp"
#include "automatic.hpp"
#include "portal_nodes.hpp"
#include "portal_restore.hpp"
#include "kde_identity.hpp"
#include <libportal/portal.h>
#include <gst/app/gstappsink.h>
#include <gst/video/video.h>
#include <unistd.h>
#include <iostream>

namespace riox {
namespace {
struct Stream {
  wayland::StreamIdentity identity;
  std::string app, label;
  int fd = -1;
  GstElement *pipe = nullptr;
  GstElement *sink = nullptr;
  Image current;
  ~Stream() {
    if (pipe) {
      gst_element_set_state(pipe, GST_STATE_NULL);
      gst_object_unref(pipe);
    }
    if (sink)
      gst_object_unref(sink);
    if (fd >= 0)
      close(fd);
  }
  void start(uint32_t id) {
      std::string pipeline =
          "pipewiresrc name=source" + (fd >= 0 ? " fd=" + std::to_string(fd) : std::string{}) +
          " path=" + std::to_string(id) +
          " ! videoconvert ! video/x-raw,format=BGRA ! appsink name=frames "
          "sync=false max-buffers=1 drop=true";
      GError *err = nullptr;
      pipe = gst_parse_launch(pipeline.c_str(), &err);
      if (!pipe || err) {
        if (err)
          g_error_free(err);
        throw std::runtime_error(
            "install gstreamer1.0-pipewire and plugins-base");
      }
      // Portal v6 serials survive node ID recycling. Keep the numeric path
      // only for older PipeWire/GStreamer combinations.
      if (!identity.serial.empty()) {
        auto source = gst_bin_get_by_name(GST_BIN(pipe), "source");
        if (source) {
          if (g_object_class_find_property(G_OBJECT_GET_CLASS(source), "target-object"))
            g_object_set(source, "path", nullptr, "target-object",
                         identity.serial.c_str(), nullptr);
          gst_object_unref(source);
        }
      }
      sink = gst_bin_get_by_name(GST_BIN(pipe), "frames");
      if (!sink || gst_element_set_state(pipe, GST_STATE_PLAYING) ==
                         GST_STATE_CHANGE_FAILURE)
        throw std::runtime_error("PipeWire stream failed");
  }
  void update(GstClockTime wait = 150 * GST_MSECOND) {
    auto sample = gst_app_sink_try_pull_sample(
        GST_APP_SINK(sink), current.valid() ? 0 : wait);
    if (!sample) {
      if (gst_app_sink_is_eos(GST_APP_SINK(sink)))
        current = {};
      return;
    }
    GstVideoInfo info;
    GstVideoFrame frame;
    if (gst_video_info_from_caps(&info, gst_sample_get_caps(sample)) &&
        Image::bounds(info.width, info.height) &&
        gst_video_frame_map(&frame, &info, gst_sample_get_buffer(sample),
                            GST_MAP_READ)) {
      current.w = info.width;
      current.h = info.height;
      current.bgra.resize(current.w * current.h * 4);
      for (unsigned y = 0; y < current.h; y++)
        memcpy(&current.bgra[y * current.w * 4],
               (uint8_t *)GST_VIDEO_FRAME_PLANE_DATA(&frame, 0) +
                   y * GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0),
               current.w * 4);
      gst_video_frame_unmap(&frame);
    } else
      current = {};
    gst_sample_unref(sample);
  }
};
#include "auto_desktop.inc"
struct Portal : Desktop {
  bool canControl() const override { return false; }
  XdpPortal *portal = nullptr;
  XdpSession *session = nullptr;
  std::map<uint32_t, Stream> streams;
  bool done = false, ok = false, closed = false;
  ~Portal() {
    streams.clear();
    if (session) {
      xdp_session_close(session);
      g_object_unref(session);
    }
    if (portal)
      g_object_unref(portal);
  }
  void start(const Options &opts) {
    PortalRestore restore(opts.policy.trusted);
    auto token = restore.take();
    gst_init(nullptr, nullptr);
    portal = xdp_portal_new();
    if (!portal)
      throw std::runtime_error("无法连接 Wayland 桌面门户，请检查用户会话的 D-Bus 服务");
    xdp_portal_create_screencast_session(
        portal, XDP_OUTPUT_WINDOW, XDP_SCREENCAST_FLAG_MULTIPLE,
        XDP_CURSOR_MODE_EMBEDDED, opts.rememberWindows ? XDP_PERSIST_MODE_PERSISTENT : XDP_PERSIST_MODE_NONE,
        opts.rememberWindows && !token.empty() ? token.c_str() : nullptr, nullptr,
        [](GObject *p, GAsyncResult *r, gpointer data) {
          auto self = (Portal *)data;
          self->session = xdp_portal_create_screencast_session_finish(
              XDP_PORTAL(p), r, nullptr);
          self->done = true;
        },
        this);
    while (!done)
      g_main_context_iteration(nullptr, true);
    if (!session)
      throw std::runtime_error("Wayland window portal unavailable");
    done = false;
    KdeIdentityBridge kde;
    kde.start();
    xdp_session_start(
        session, nullptr, nullptr,
        [](GObject *p, GAsyncResult *r, gpointer data) {
          auto self = (Portal *)data;
          self->ok = xdp_session_start_finish(XDP_SESSION(p), r, nullptr);
          self->done = true;
        },
        this);
    while (!done)
      g_main_context_iteration(nullptr, true);
    if (!ok)
      throw std::runtime_error("window selection cancelled");
    g_signal_connect(session, "closed",
                     G_CALLBACK(+[](XdpSession *, gpointer data) {
                       ((Portal *)data)->closed = true;
                     }),
                     this);
    wayland::PortalNodes nodes;
    GVariantIter iter;
    g_variant_iter_init(&iter, xdp_session_get_streams(session));
    guint32 id;
    GVariant *props;
    while (g_variant_iter_next(&iter, "(u@a{sv})", &id, &props)) {
      guint32 type = 0;
      g_variant_lookup(props, "source_type", "u", &type);
      if (type == XDP_OUTPUT_WINDOW && id && !streams.count(id)) {
        auto &s = streams[id];
        s.identity.fromPortal(props);
        nodes.add(id, s.identity);
      }
      g_variant_unref(props);
    }
    if (streams.empty())
      throw std::runtime_error("portal did not identify a window stream");
    nodes.read(xdp_session_open_pipewire_remote(session));
    std::map<std::string, std::string> resolved;
    Items apps;
    for (const auto &[id, s] : streams)
      if (!s.identity.app().empty()) {
        apps = localApps();
        break;
      }
    for (auto &[id, s] : streams) {
      if (s.identity.internal) continue;
      s.app = s.identity.app();
      if (!s.app.empty() && !s.identity.kwin.empty()) {
        auto [it, inserted] = resolved.try_emplace(s.app);
        if (inserted) it->second = wayland::desktopId(kde.resolve(s.app));
        if (!it->second.empty()) s.app = it->second;
      }
      if (internalApp(s.app)) continue;
      auto entry = apps.find(s.app + ".desktop");
      s.label = s.app.empty() ? wayland::StreamIdentity::anonymous(id)
                              : entry != apps.end() ? entry->second : s.app;
      s.fd = xdp_session_open_pipewire_remote(session);
      if (s.fd < 0)
        throw std::runtime_error("PipeWire unavailable");
      s.start(id);
    }
    for (auto it = streams.begin(); it != streams.end(); )
      if (it->second.fd < 0) it = streams.erase(it);
      else ++it;
    if (streams.empty())
      throw std::runtime_error("无法共享 Riox 自身窗口，请重新选择其他应用");
    if (opts.rememberWindows) {
      auto next = xdp_session_get_restore_token(session);
      restore.save(next);
      g_free(next);
    }
  }
  Bytes icon(const Window &w) override {
    auto it = streams.find(w.id);
    if (closed || it == streams.end() || it->second.app.empty() ||
        it->second.app != w.app)
      return {};
    return desktopIcon(w.app);
  }
  std::vector<Window> list() override {
    while (g_main_context_iteration(nullptr, false)) {
    }
    std::vector<Window> result;
    if (!closed)
      for (auto &[id, s] : streams) {
        s.update();
        if (s.current.valid())
          result.push_back({id, s.app.empty() ? s.label : s.app, s.label,
                            s.current.w, s.current.h, "portal"});
      }
    return result;
  }
  Image capture(const Window &w) override {
    while (g_main_context_iteration(nullptr, false)) {
    }
    return closed ? Image{} : streams.at(w.id).current;
  }
  bool input(const Window &, const Input &) override { return false; }
  void reset() override {}
};
} // namespace
extern "C" Desktop *riox_portal_v1(const Options &opts) {
  if (!opts.autoApps.empty())
    return new AutomaticDesktop(opts);
  if (!opts.titles.empty() || !opts.processes.empty() ||
      !opts.policy.denied.empty() || opts.policy.onlySelected)
    throw std::runtime_error(
        "portal cannot verify application/title rules; selection refused");
  auto p = std::make_unique<Portal>();
  p->start(opts);
  return p.release();
}
} // namespace riox

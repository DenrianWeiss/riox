// Optional Plasma desktop integration. Only use the globals KWin explicitly
// advertises to this installed component. Never request output/region streams.
#include "automatic.hpp"
#include "kde_identity.hpp"
#include <wayland-client.h>
#include "plasma-window-management-client-protocol.h"
#include "zkde-screencast-unstable-v1-client-protocol.h"
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <map>
#include <poll.h>
#include <stdexcept>
#include <string_view>

namespace riox {
namespace {
using Manager = org_kde_plasma_window_management;
using Native = org_kde_plasma_window;
using Screen = zkde_screencast_unstable_v1;
using Feed = zkde_screencast_stream_unstable_v1;

struct KdeWindow {
  Native *native = nullptr;
  Window window;
  std::string uuid;
  bool ready = false, removed = false;
  uint32_t flags = 0;
  gint64 checkAt = 0;
  ~KdeWindow() {
    if (native) org_kde_plasma_window_destroy(native);
  }
  bool usable() const {
    // Minimized, skipTaskbar and excludeFromCapture, including when
    // building against a protocol definition older than Plasma 6.6.
    return ready && !removed && !(flags & (0x2u | 0x1000u | 0x200000u)) &&
           !window.app.empty() && window.title.size() <= 4096;
  }
  static int event(const void *data, void *, uint32_t, const wl_message *msg, wl_argument *a) {
    auto &w = *static_cast<KdeWindow *>(const_cast<void *>(data));
    const std::string_view key = msg->name;
    if (key == "initial_state") w.ready = true;
    else if (key == "unmapped") w.removed = true;
    else if (key == "app_id_changed") {
      auto app = wayland::desktopId(a[0].s ? a[0].s : "");
      w.checkAt = 0;
      w.window.app = app.empty() ? std::string{} : app + ".desktop";
    } else if (key == "title_changed") w.window.title = a[0].s ? a[0].s : "";
    else if (key == "state_changed") {
      w.flags = a[0].u;
      if (!w.usable()) w.checkAt = 0;
    }
    else if (key == "geometry") {
      w.window.width = a[2].u;
      w.window.height = a[3].u;
    }
    return 0;
  }
};

struct KdeSession {
  wl_display *display = nullptr;
  wl_registry *registry = nullptr;
  Manager *manager = nullptr;
  Screen *screen = nullptr;
  uint32_t managerName = 0, screenName = 0;
  bool lost = false;
  std::map<std::string, std::shared_ptr<KdeWindow>> windows;
  std::map<Id, std::string> permitted;
  Id nextId = 1;
  KdeIdentityBridge script;
  GDBusConnection *bus = nullptr;
  GMainContext *context = nullptr;
  guint locker = 0, owner = 0;
  bool available = false;
  gint64 nextCheck = 0;
  void revoke() {
    available = false;
    nextCheck = 0;
    permitted.clear();
    for (const auto &w : windows) w.second->checkAt = 0;
  }

  ~KdeSession() {
    if (locker) g_dbus_connection_signal_unsubscribe(bus, locker);
    if (owner) g_dbus_connection_signal_unsubscribe(bus, owner);
    g_clear_pointer(&context, g_main_context_unref);
    windows.clear();
    if (screen) zkde_screencast_unstable_v1_destroy(screen);
    if (manager) org_kde_plasma_window_management_destroy(manager);
    if (registry) wl_registry_destroy(registry);
    if (display) {
      wl_display_flush(display);
      wl_display_disconnect(display);
    }
    g_clear_object(&bus);
  }
  static int event(const void *data, void *, uint32_t, const wl_message *msg, wl_argument *a) {
    auto &s = *static_cast<KdeSession *>(const_cast<void *>(data));
    if (strcmp(msg->name, "window_with_uuid") || !a[1].s) return 0;
    std::string uuid = a[1].s;
    if (uuid.size() == 38 && uuid.front() == '{' && uuid.back() == '}')
      uuid = uuid.substr(1,36);
    if (!g_uuid_string_is_valid(uuid.c_str()) || s.windows.count(uuid)) return 0;
    auto w = std::make_shared<KdeWindow>();
    w->uuid = uuid;
    w->window.id = s.nextId++;
    w->native = org_kde_plasma_window_management_get_window_by_uuid(s.manager, a[1].s);
    if (w->native && !wl_proxy_add_dispatcher(reinterpret_cast<wl_proxy *>(w->native),
                                               KdeWindow::event, w.get(), w.get()))
      s.windows.emplace(uuid, std::move(w));
    return 0;
  }
  static void global(void *data, wl_registry *reg, uint32_t id, const char *name, uint32_t v) {
    auto &s = *static_cast<KdeSession *>(data);
    auto &wm = org_kde_plasma_window_management_interface;
    auto &sc = zkde_screencast_unstable_v1_interface;
    if (!s.manager && !strcmp(name, wm.name) && v >= 13) {
      s.manager = static_cast<Manager *>(wl_registry_bind(reg, id, &wm,
          std::min({v, 20u, uint32_t(wm.version)})));
      s.managerName = id;
      if (!s.manager || wl_proxy_add_dispatcher(reinterpret_cast<wl_proxy *>(s.manager),
                                                  event, &s, &s))
        s.lost = true;
    } else if (!s.screen && !strcmp(name, sc.name)) {
      s.screen = static_cast<Screen *>(wl_registry_bind(reg, id, &sc,
          std::min({v, 6u, uint32_t(sc.version)})));
      s.screenName = id;
    }
  }
  static void removed(void *data, wl_registry *, uint32_t id) {
    auto &s = *static_cast<KdeSession *>(data);
    if (id == s.managerName || id == s.screenName) s.lost = true;
  }
  void start() {
    script.start();
    if (!script.enabled())
      throw std::runtime_error("请在系统设置的 KWin 脚本中启用「Riox 窗口共享」");
    bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (!bus) throw std::runtime_error("无法连接 KDE 用户会话");
    context = g_main_context_ref_thread_default();
    // Fail closed immediately on lock or loss of the screen locker. Never
    // resume on a signal alone: the next list must verify the owner and state.
    auto invalidate = [](GDBusConnection *, const char *, const char *, const char *,
                         const char *, GVariant *, gpointer data) {
      static_cast<KdeSession *>(data)->revoke();
    };
    locker = g_dbus_connection_signal_subscribe(
        bus, "org.freedesktop.ScreenSaver", "org.freedesktop.ScreenSaver",
        "ActiveChanged", nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, invalidate, this, nullptr);
    owner = g_dbus_connection_signal_subscribe(
        bus, "org.freedesktop.DBus", "org.freedesktop.DBus", "NameOwnerChanged",
        "/org/freedesktop/DBus", "org.freedesktop.ScreenSaver", G_DBUS_SIGNAL_FLAGS_NONE,
        invalidate, this, nullptr);
    display = wl_display_connect(nullptr);
    if (!display) throw std::runtime_error("无法连接 KDE Wayland 会话");
    registry = wl_display_get_registry(display);
    static const wl_registry_listener listener{global, removed};
    if (!registry || wl_registry_add_listener(registry, &listener, this) ||
        wl_display_roundtrip(display) < 0 || !manager || !screen || lost)
      throw std::runtime_error("KWin 未提供窗口共享权限，请检查 KDE 桌面集成安装或使用系统选窗");
    if (wl_display_roundtrip(display) < 0 || wl_display_roundtrip(display) < 0)
      throw std::runtime_error("KWin 已断开连接");
  }
  bool unlocked() const {
    for (auto path : {"/ScreenSaver", "/org/freedesktop/ScreenSaver"}) {
      auto result = g_dbus_connection_call_sync(
          bus, "org.freedesktop.ScreenSaver", path, "org.freedesktop.ScreenSaver",
          "GetActive", nullptr, G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NO_AUTO_START,
          120, nullptr, nullptr);
      if (!result) continue;
      gboolean active = true;
      g_variant_get(result, "(b)", &active);
      g_variant_unref(result);
      return !active;
    }
    return false;
  }
  bool allowed() {
    if (lost || g_dbus_connection_is_closed(bus)) return false;
    // The video loop calls list() for every frame. Check script enablement
    // and the screen locker periodically in addition to immediate signals.
    const auto now = g_get_monotonic_time();
    if (now >= nextCheck) {
      if (script.enabled() && unlocked()) available = true;
      else revoke();
      nextCheck = now + 250000;
    }
    return available;
  }
  void pump() {
    if (lost) return;
    for (int i = 0; i < 8 && g_main_context_pending(context); ++i)
      g_main_context_iteration(context, false);
    if (wl_display_dispatch_pending(display) < 0 ||
        (wl_display_flush(display) < 0 && errno != EAGAIN)) {
      lost = true;
      return;
    }
    pollfd fd{wl_display_get_fd(display), POLLIN, 0};
    if (poll(&fd,1,0) > 0 && ((fd.revents & (POLLERR|POLLHUP|POLLNVAL)) ||
                                 wl_display_dispatch(display) < 0)) lost = true;
  }
};

struct KdeStream final : AutoCapture {
  std::shared_ptr<KdeSession> session;
  std::shared_ptr<KdeWindow> target;
  std::string app;
  Feed *feed = nullptr;
  bool ended = false;
  uint32_t nodeId = 0;
  uint64_t objectSerial = 0;

  static int event(const void *data, void *, uint32_t, const wl_message *msg, wl_argument *a) {
    auto &s = *static_cast<KdeStream *>(const_cast<void *>(data));
    if (!strcmp(msg->name, "serial")) s.objectSerial = (uint64_t(a[0].u) << 32) | a[1].u;
    if (!strcmp(msg->name, "created")) s.nodeId = a[0].u;
    if (!strcmp(msg->name, "closed") || !strcmp(msg->name, "failed")) s.ended = true;
    return 0;
  }
  ~KdeStream() override {
    if (feed) {
      zkde_screencast_stream_unstable_v1_close(feed);
      wl_display_flush(session->display);
    }
  }
  void pump() override {
    session->pump();
    if (!session->allowed()) ended = true;
  }
  uint32_t node() const override { return closed() ? 0 : nodeId; }
  uint64_t serial() const override { return closed() ? 0 : objectSerial; }
  bool closed() const override {
    const auto it = session->permitted.find(target->window.id);
    return ended || session->lost || !target->usable() || app != target->window.app ||
           it == session->permitted.end() || it->second != app;
  }
};

struct KdeSource final : AutoSource {
  std::shared_ptr<KdeSession> session = std::make_shared<KdeSession>();

  std::vector<AutoWindow> list(const std::set<std::string> &apps) override {
    auto &s = *session;
    s.permitted.clear();
    s.pump();
    std::vector<AutoWindow> result;
    const bool all = apps.size() == 1 && apps.count("*");
    if (apps.empty() || (!all && apps.count("*")) || !s.allowed()) return result;
    for (auto it = s.windows.begin(); it != s.windows.end();) {
      if (it->second->removed) {
        it = s.windows.erase(it);
        continue;
      }
      auto &w = *it++->second;
      if (!w.usable() || (!all && !apps.count(w.window.app))) continue;
      const auto now = g_get_monotonic_time();
      if (now >= w.checkAt) {
        w.window.process = s.script.confirm(w.uuid, wayland::desktopId(w.window.app));
        if (!s.available) return {};
        w.checkAt = now + (w.window.process.empty() ? 150000 : 1000000);
      }
      if (w.window.process.empty()) continue;
      s.permitted.emplace(w.window.id, w.window.app);
      result.push_back({w.window, w.uuid});
      if (result.size() >= 64) break;
    }
    return result;
  }

  std::unique_ptr<AutoCapture> open(const AutoWindow &request) override {
    auto &s = *session;
    s.pump();
    auto it = s.windows.find(request.handle);
    if (it == s.windows.end() || it->second->window.id != request.window.id) return {};
    auto stream = std::make_unique<KdeStream>();
    stream->session = session;
    stream->target = it->second;
    stream->app = request.window.app;
    if (stream->closed() || !s.allowed() || request.window.title != it->second->window.title) return {};
    auto uuid = "{" + request.handle + "}";
    stream->feed = zkde_screencast_unstable_v1_stream_window(
        s.screen, uuid.c_str(), ZKDE_SCREENCAST_UNSTABLE_V1_POINTER_EMBEDDED);
    if (!stream->feed || wl_proxy_add_dispatcher(reinterpret_cast<wl_proxy *>(stream->feed),
                                                 KdeStream::event, stream.get(), stream.get()))
      return {};
    stream->pump();
    return stream;
  }
};
} // namespace
std::unique_ptr<AutoSource> kdeCapture() {
  auto result = std::make_unique<KdeSource>();
  result->session->start();
  return result;
}
} // namespace riox

#include "hw.hpp"
#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/video/video.h>
namespace riox {
namespace {
struct GstDecoder final : HardwareDecoder {
  GstElement *pipeline = nullptr, *src = nullptr, *sink = nullptr;
  const char *backend = nullptr;
  const char *name() const override { return backend; }
  ~GstDecoder() {
    if (pipeline) {
      gst_element_set_state(pipeline, GST_STATE_NULL);
      gst_object_unref(pipeline);
    }
    if (src)
      gst_object_unref(src);
    if (sink)
      gst_object_unref(sink);
  }
  bool open() {
    if (!gst_init_check(nullptr, nullptr, nullptr))
      return false;
    for (auto plugin :
         {"vah264dec", "nvh264dec", "v4l2slh264dec", "vaapih264dec"}) {
      auto f = gst_element_factory_find(plugin);
      if (!f)
        continue;
      gst_object_unref(f);
      backend = plugin;
      break;
    }
    if (!backend)
      return false;
    auto desc =
        std::string("appsrc name=input is-live=true format=time "
                    "caps=video/x-h264,stream-format=byte-stream,alignment=au "
                    "! h264parse ! ") +
        backend +
        " ! videoconvert ! video/x-raw,format=BGRA ! appsink name=output "
        "sync=false max-buffers=1";
    GError *err = nullptr;
    pipeline = gst_parse_launch(desc.c_str(), &err);
    if (err) {
      g_error_free(err);
      return false;
    }
    if (!pipeline)
      return false;
    src = gst_bin_get_by_name(GST_BIN(pipeline), "input");
    sink = gst_bin_get_by_name(GST_BIN(pipeline), "output");
    return src && sink &&
           gst_element_set_state(pipeline, GST_STATE_PLAYING) !=
               GST_STATE_CHANGE_FAILURE;
  }
  Image decode(const Bytes &bytes, uint32_t w, uint32_t h) override {
    if (!pipeline && !open())
      return {};
    auto packet = gst_buffer_new_allocate(nullptr, bytes.size(), nullptr);
    if (!packet)
      return {};
    gst_buffer_fill(packet, 0, bytes.data(), bytes.size());
    if (gst_app_src_push_buffer(GST_APP_SRC(src), packet) != GST_FLOW_OK)
      return {};
    auto frame =
        gst_app_sink_try_pull_sample(GST_APP_SINK(sink), 150 * GST_MSECOND);
    if (!frame)
      return {};
    Image out{w, h, {}};
    GstVideoInfo info;
    GstVideoFrame raw;
    if (gst_video_info_from_caps(&info, gst_sample_get_caps(frame)) &&
        info.width == int(w) && info.height == int(h) &&
        gst_video_frame_map(&raw, &info, gst_sample_get_buffer(frame),
                            GST_MAP_READ)) {
      auto stride = GST_VIDEO_FRAME_PLANE_STRIDE(&raw, 0);
      if (stride >= int(w * 4)) {
        out.bgra.resize(size_t(w) * h * 4);
        for (unsigned y = 0; y < h; y++)
          memcpy(out.bgra.data() + y * w * 4,
                 (uint8_t *)GST_VIDEO_FRAME_PLANE_DATA(&raw, 0) +
                     size_t(y) * stride,
                 w * 4);
      }
      gst_video_frame_unmap(&raw);
    }
    gst_sample_unref(frame);
    return out;
  }
};
} // namespace
std::unique_ptr<HardwareDecoder> platformDecoder() {
  return std::make_unique<GstDecoder>();
}
} // namespace riox

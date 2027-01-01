#include "automatic.hpp"
#include "portal_identity.hpp"
#include <gio/gio.h>

namespace riox {
namespace {
constexpr auto mutter = "org.gnome.Mutter.ScreenCast";
constexpr auto sessionType = "org.gnome.Mutter.ScreenCast.Session";
constexpr auto streamType = "org.gnome.Mutter.ScreenCast.Stream";
constexpr auto clientName = "org.cirnobox.Riox.Desktop1";
using Reply = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;
struct Bus {
  // A dedicated connection releases every session and name even on failure.
  GDBusConnection *c = nullptr;
  Bus() {
    auto address = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (address) {
      c = g_dbus_connection_new_for_address_sync(address,
          GDBusConnectionFlags(G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                               G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
          nullptr, nullptr, nullptr);
      g_free(address);
    }
    if (!c) throw std::runtime_error("无法连接 GNOME 会话");
  }
  ~Bus() {
    g_dbus_connection_close_sync(c, nullptr, nullptr);
    g_object_unref(c);
  }
  Reply call(const char *name, const char *path, const char *iface, const char *method,
             GVariant *args, const char *response) {
    return {g_dbus_connection_call_sync(c, name, path, iface, method, args,
        G_VARIANT_TYPE(response), G_DBUS_CALL_FLAGS_NO_AUTO_START, 1200,
        nullptr, nullptr), g_variant_unref};
  }
};
std::string pathOf(const Reply &result) {
  if (!result) return {};
  const char *path = nullptr;
  g_variant_get(result.get(), "(&o)", &path);
  return path;
}
struct MutterCapture final : AutoCapture {
  Bus &bus;
  std::string session;
  guint added = 0, ended = 0;
  guint32 pipe = 0;
  bool stopped = false;
  explicit MutterCapture(Bus &b) : bus(b) {}
  void start(uint64_t id) {
    session = pathOf(bus.call(mutter, "/org/gnome/Mutter/ScreenCast", mutter,
          "CreateSession", g_variant_new("(a{sv})", nullptr), "(o)"));
    if (session.empty()) throw std::runtime_error("GNOME 未允许创建窗口共享会话");
    ended = g_dbus_connection_signal_subscribe(bus.c, mutter, sessionType, "Closed",
        session.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        [](GDBusConnection *, const char *, const char *, const char *, const char *,
           GVariant *, gpointer p) { static_cast<MutterCapture *>(p)->stopped = true; },
        this, nullptr);
    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&options, "{sv}", "window-id", g_variant_new_uint64(id));
    g_variant_builder_add(&options, "{sv}", "cursor-mode", g_variant_new_uint32(1));
    auto stream = pathOf(bus.call(mutter, session.c_str(), sessionType, "RecordWindow",
          g_variant_new("(a{sv})", &options), "(o)"));
    if (stream.empty()) throw std::runtime_error("GNOME 无法共享指定窗口");
    added = g_dbus_connection_signal_subscribe(bus.c, mutter, streamType,
        "PipeWireStreamAdded", stream.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        [](GDBusConnection *, const char *, const char *, const char *, const char *,
           GVariant *args, gpointer p) {
          if (g_variant_is_of_type(args, G_VARIANT_TYPE("(u)")))
            g_variant_get(args, "(u)", &static_cast<MutterCapture *>(p)->pipe);
        }, this, nullptr);
    if (!bus.call(mutter, session.c_str(), sessionType, "Start", nullptr, "()"))
      throw std::runtime_error("GNOME 未允许启动窗口传输");
  }
  ~MutterCapture() {
    if (added) g_dbus_connection_signal_unsubscribe(bus.c, added);
    if (ended) g_dbus_connection_signal_unsubscribe(bus.c, ended);
    if (!stopped && !session.empty())
      g_dbus_connection_call(bus.c, mutter, session.c_str(), sessionType, "Stop",
          nullptr, nullptr, G_DBUS_CALL_FLAGS_NO_AUTO_START, 800, nullptr, nullptr, nullptr);
  }
  void pump() override {
    while (g_main_context_iteration(nullptr, false)) {}
  }
  uint32_t node() const override { return pipe; }
  bool closed() const override { return stopped || g_dbus_connection_is_closed(bus.c); }
};
struct GnomeSource final : AutoSource {
  Bus bus;
  GnomeSource() {
    auto result = bus.call("org.freedesktop.DBus", "/org/freedesktop/DBus",
        "org.freedesktop.DBus", "RequestName", g_variant_new("(su)", clientName, 4u), "(u)");
    guint status = 0;
    if (result) g_variant_get(result.get(), "(u)", &status);
    if (status != 1) throw std::runtime_error("已有其他 GNOME 自动共享会话");
  }
  std::vector<AutoWindow> list(const std::set<std::string> &apps) override {
    if (apps.empty()) return {};
    std::vector<const char *> names;
    for (const auto &name : apps) names.push_back(name.c_str());
    names.push_back(nullptr);
    auto windows = bus.call("org.gnome.Shell", "/org/cirnobox/Riox/Gnome1",
        "org.cirnobox.Riox.Gnome1", "ListWindows", g_variant_new("(^as)", names.data()),
        "(a(tssss))");
    if (!windows) throw std::runtime_error("GNOME 自动共享不可用，请解锁并启用 Riox 扩展");
    GVariantIter *iter = nullptr;
    g_variant_get(windows.get(), "(a(tssss))", &iter);
    std::vector<AutoWindow> out;
    guint64 id;
    const char *app, *title, *cls, *icon;
    while (g_variant_iter_next(iter, "(t&s&s&s&s)", &id, &app, &title, &cls, &icon)) {
      auto key = wayland::desktopId(app);
      if (id && !key.empty())
        out.push_back({{id, key + ".desktop", title, 0, 0, cls}, std::to_string(id)});
    }
    g_variant_iter_free(iter);
    return out;
  }
  std::unique_ptr<AutoCapture> open(const AutoWindow &w) override {
    auto stream = std::make_unique<MutterCapture>(bus);
    stream->start(w.window.id);
    return stream;
  }
};
}
std::unique_ptr<AutoSource> gnomeCapture() { return std::make_unique<GnomeSource>(); }
} // namespace riox

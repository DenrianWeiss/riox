#pragma once
#include "portal_identity.hpp"
#include <gio/gio.h>
#include <string>

namespace riox {
// KWin scripts only initiate D-Bus calls. Keep a single pull request open
// during portal selection. No installed script means no wait at resolution.
class KdeIdentityBridge {
  static constexpr auto service = "org.cirnobox.Riox.KWinIdentity1";
  static constexpr auto path = "/org/cirnobox/Riox/KWinIdentity1";
  GDBusConnection *bus = nullptr;
  GMainContext *context = nullptr;
  guint registration = 0;
  bool owned = false;
  GDBusMethodInvocation *pending = nullptr;
  std::string kwin, request, answer;

  static bool valid(const std::string &id) {
    return !id.empty() && wayland::desktopId(id) == id;
  }
  GVariant *call(const char *method, GVariant *args, const GVariantType *type) {
    return g_dbus_connection_call_sync(
        bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
        method, args, type, G_DBUS_CALL_FLAGS_NO_AUTO_START, 100, nullptr, nullptr);
  }
  void reply(const std::string &value) {
    if (!pending) return;
    g_dbus_method_invocation_return_value(pending, g_variant_new("(s)", value.c_str()));
    pending = nullptr;
  }
  static void next(GDBusConnection *, const gchar *sender, const gchar *, const gchar *,
                   const gchar *, GVariant *args, GDBusMethodInvocation *invocation,
                   gpointer user) {
    auto &bridge = *static_cast<KdeIdentityBridge *>(user);
    if (!sender || bridge.kwin != sender) {
      g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR,
                                            G_DBUS_ERROR_ACCESS_DENIED, "KWin only");
      return;
    }
    const char *previous = nullptr, *result = nullptr;
    g_variant_get(args, "(&s&s)", &previous, &result);
    if (!bridge.request.empty() && bridge.request == previous) {
      if (valid(result)) bridge.answer = result;
      bridge.request.clear();
    }
    bridge.reply({});
    bridge.pending = invocation;
  }

public:
  KdeIdentityBridge() = default;
  KdeIdentityBridge(const KdeIdentityBridge &) = delete;
  KdeIdentityBridge &operator=(const KdeIdentityBridge &) = delete;
  ~KdeIdentityBridge() { stop(); }

  void start() {
    if (bus) return;
    bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (!bus) return;
    context = g_main_context_ref_thread_default();
    auto owner = call("GetNameOwner", g_variant_new("(s)", "org.kde.KWin"),
                      G_VARIANT_TYPE("(s)"));
    if (!owner) return;
    const char *name = nullptr;
    g_variant_get(owner, "(&s)", &name);
    kwin = name;
    g_variant_unref(owner);
    constexpr auto xml =
        "<node><interface name='org.cirnobox.Riox.KWinIdentity1'>"
        "<method name='Next'><arg type='s' direction='in'/>"
        "<arg type='s' direction='in'/><arg type='s' direction='out'/>"
        "</method></interface></node>";
    static const GDBusInterfaceVTable vtable{next, nullptr, nullptr, {}};
    auto node = g_dbus_node_info_new_for_xml(xml, nullptr);
    if (!node) return;
    registration = g_dbus_connection_register_object(bus, path, node->interfaces[0],
                                                     &vtable, this, nullptr, nullptr);
    g_dbus_node_info_unref(node);
    if (!registration) return;
    auto status = call("RequestName", g_variant_new("(su)", service, 4u),
                       G_VARIANT_TYPE("(u)")); // DO_NOT_QUEUE
    if (!status) return;
    guint32 code = 0;
    g_variant_get(status, "(u)", &code);
    owned = code == 1;
    g_variant_unref(status);
  }
  bool enabled() const {
    if (!owned) return false;
    auto result = g_dbus_connection_call_sync(
        bus, kwin.c_str(), "/Scripting", "org.kde.kwin.Scripting",
        "isScriptLoaded", g_variant_new("(s)", "riox-window-identity"),
        G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 150, nullptr, nullptr);
    if (!result) return false;
    gboolean active = false;
    g_variant_get(result, "(b)", &active);
    g_variant_unref(result);
    return active;
  }
  std::string resolve(const std::string &candidate) {
    return valid(candidate) ? exchange(candidate) : std::string{};
  }
  std::string confirm(const std::string &uuid, const std::string &app) {
    if (!g_uuid_string_is_valid(uuid.c_str()) || !valid(app)) return {};
    return exchange("!" + uuid + "|" + app);
  }

private:
  std::string exchange(const std::string &candidate) {
    if (!owned) return {};
    // The picker may have returned on the same iteration as a script pull.
    for (int i = 0; !pending && i < 8; ++i)
      if (!g_main_context_iteration(context, false)) break;
    if (!pending) return {};
    request = candidate;
    answer.clear();
    reply(candidate);
    auto deadline = g_get_monotonic_time() + 120000;
    while (!request.empty() && g_get_monotonic_time() < deadline)
      if (!g_main_context_iteration(context, false)) g_usleep(1000);
    request.clear();
    return answer;
  }
public:
  void stop() {
    if (!bus) return;
    reply({});
    if (registration) g_dbus_connection_unregister_object(bus, registration);
    if (owned) {
      auto status = call("ReleaseName", g_variant_new("(s)", service), G_VARIANT_TYPE("(u)"));
      if (status) g_variant_unref(status);
    }
    registration = 0;
    owned = false;
    g_clear_object(&bus);
    g_clear_pointer(&context, g_main_context_unref);
  }
};
} // namespace riox

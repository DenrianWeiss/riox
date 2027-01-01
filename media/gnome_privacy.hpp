#pragma once
#include <gio/gio.h>
#include <chrono>
#include <string>
namespace riox {
// Dedicated bus connection. Losing its unique name revokes the Shell grab,
// even if the viewer socket is stuck or the publisher is killed.
class GnomePrivacy {
  using Clock = std::chrono::steady_clock;
  Clock::time_point next{};
  GDBusConnection *bus = nullptr;
  unsigned state = 0;
  void close() {
    if (bus) {
      g_dbus_connection_close_sync(bus, nullptr, nullptr);
      g_clear_object(&bus);
    }
  }
  unsigned call(const char *name, const char *path, const char *iface,
                const char *method, GVariant *params) {
    auto result = g_dbus_connection_call_sync(bus, name, path, iface, method,
        params, G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NO_AUTO_START,
        600, nullptr, nullptr);
    if (!result) return 0;
    guint32 value;
    g_variant_get(result, "(u)", &value);
    g_variant_unref(result);
    return value;
  }
public:
  ~GnomePrivacy() { close(); }
  unsigned update(unsigned cmd, const std::string &label) {
    if (label.empty()) {
      close();
      next = {};
      return state = 0;
    }
    if (state == 3) return state; // local exit veto until disconnect
    auto now = Clock::now();
    if (!cmd && now < next) return state;
    next = now + std::chrono::milliseconds(650);
    if (!bus) {
      // virtual.cpp deliberately redirects the applications' session bus.
      // Only this dedicated publisher connection talks to the host Shell.
      const char *address = g_getenv("RIOX_ORIGINAL_DBUS_SESSION_BUS_ADDRESS");
      if (!address || !*address) return 0;
      bus = g_dbus_connection_new_for_address_sync(address,
          GDBusConnectionFlags(G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                               G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
          nullptr, nullptr, nullptr);
      if (!bus) return 0;
      g_dbus_connection_set_exit_on_close(bus, false);
      if (call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
               "RequestName", g_variant_new("(su)", "org.cirnobox.Riox.Desktop1", 4u)) != 1) {
        close();
        return 0;
      }
    }
    auto result = call("org.gnome.Shell", "/org/cirnobox/Riox/Gnome1",
        "org.cirnobox.Riox.Gnome1", "Privacy", g_variant_new("(us)", cmd, label.c_str()));
    if (!result || result > 3) {
      close();
      next = now + std::chrono::seconds(5);
      return state = state == 2 || cmd == 2 ? 3 : 0;
    }
    return state = result;
  }
};
} // namespace riox

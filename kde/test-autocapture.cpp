// Run ONLY inside a private dbus-run-session and isolated test compositor.
// This probe never publishes frames or exposes any network service.
#include "../media/automatic.hpp"
#include <gio/gio.h>
#include <iostream>
#include <thread>
namespace {
std::atomic<bool> locked{false};
void state(GDBusConnection *, const char *, const char *, const char *,
           const char *, GVariant *, GDBusMethodInvocation *invocation, gpointer) {
  g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", int(locked.load())));
}
}
int main(int argc, char **argv) try {
  if (argc != 2 || !g_getenv("RIOX_ISOLATED_KWIN_TEST") ||
      std::string(g_getenv("RIOX_ISOLATED_KWIN_TEST")) != "1")
    return 2;
  const auto expected = std::string(argv[1]);
  auto bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
  if (!bus) return 3;
  auto node = g_dbus_node_info_new_for_xml(
      "<node><interface name='org.freedesktop.ScreenSaver'>"
      "<method name='GetActive'><arg type='b' direction='out'/></method>"
      "</interface></node>", nullptr);
  static const GDBusInterfaceVTable table{state, nullptr, nullptr, {}};
  g_dbus_connection_register_object(bus, "/ScreenSaver", node->interfaces[0],
                                    &table, nullptr, nullptr, nullptr);
  g_dbus_node_info_unref(node);
  auto result = g_dbus_connection_call_sync(
      bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
      "RequestName", g_variant_new("(su)", "org.freedesktop.ScreenSaver", 4u),
      G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 500, nullptr, nullptr);
  guint status = 0;
  if (result) {
    g_variant_get(result, "(u)", &status);
    g_variant_unref(result);
  }
  if (status != 1) return 4;
  // Serve the mock on the default event loop while the source uses a
  // thread-default context, just as it would with an independent screen locker.
  auto ctx = g_main_loop_new(nullptr, false);
  auto thread = std::thread([ctx] { g_main_loop_run(ctx); });
  thread.detach();
  auto test = g_main_context_new();
  g_main_context_push_thread_default(test);
  auto kde = riox::kdeCapture();
  if (!kde) return 5;
  for (int i=0; i<180; ++i) {
    while (g_main_context_iteration(test,false)) {}
    auto list = kde->list({expected});
    if (!list.empty()) {
      if (list.front().window.app != expected) return 7;
      std::cout << "matched " << expected << std::endl;
      auto stream = kde->open(list.front());
      if (!stream) return 8;
      for (int j=0; j<300 && !stream->node() && !stream->closed(); ++j) {
        stream->pump();
        g_usleep(10000);
      }
      if (!stream->node() || stream->closed()) return 9;
      std::cout << "PipeWire node ready" << std::endl;
      if (!kde->list({"riox-does-not-exist.desktop"}).empty()) return 10;
      if (!kde->list({}).empty()) return 11;
      if (kde->list({expected}).empty()) return 13;
      locked = true;
      g_dbus_connection_emit_signal(bus, nullptr, "/ScreenSaver", "org.freedesktop.ScreenSaver",
          "ActiveChanged", g_variant_new("(b)", TRUE), nullptr);
      g_dbus_connection_flush_sync(bus, nullptr, nullptr);
      for (int wait = 0; wait < 50 && !stream->closed(); ++wait) {
        stream->pump();
        g_usleep(10000);
      }
      if (!stream->closed() || !kde->list({expected}).empty()) return 12;
      std::cout << "KDE capture, deny and screen lock OK" << std::endl;
      return 0;
    }
    g_usleep(100000);
  }
  return 6;
} catch (const std::exception &e) {
  std::cerr << e.what() << std::endl;
  return 1;
}

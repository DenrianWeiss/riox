// Run only in an isolated D-Bus and GNOME Shell test session, as a binary named
// Riox.
#include "../apps/notifications/linux.hpp"
#include <iostream>
int main(int argc, char **argv) {
  using namespace notices;
  if (!getenv("RIOX_ISOLATED_TEST"))
    return 1;
  QApplication app(argc, argv);
  auto &e = engine();
  e.prefs.send = true;
  e.prefs.days = 0;
  if (getenv("RIOX_TEST_VAULT")) {
    S original = "仅测试加密的正文";
    auto sealed = protect(original, true);
    if (sealed.empty() || sealed.find(original) != S::npos ||
        protect(sealed, false) != original)
      return 6;
    sealed.back() ^= 1;
    if (!protect(sealed, false).empty())
      return 7;
    std::cout << "encrypted round trip and integrity passed" << std::endl;
  }
  startBus();
  int state = 0;
  QTimer t;
  QObject::connect(&t, &QTimer::timeout, [&] {
    poll();
    if (state == 0) {
      call("Notify", g_variant_new("(susssasa{sv}i)", "RioxTestCalendar", 0, "",
                                   "Test meeting", "Only a fixture", nullptr,
                                   nullptr, 0));
      state = 1;
    } else if (state == 1 && !e.local.empty()) {
      for (auto &[k, n] : e.local)
        if (n.title == "Test meeting") {
          std::cout << "GNOME read " << n.app << std::endl;
          dismissLocal(n);
          state = 2;
          break;
        }
    } else if (state == 2) {
      for (auto &[k, n] : e.local)
        if (n.title == "Test meeting")
          return;
      std::cout << "GNOME removed matching note" << std::endl;
      display("example/test", "Office", {"", "Calendar", "Sample", "中文"});
      state = 3;
    } else if (state == 3 && !tags.empty()) {
      for (auto &[k, n] : e.local)
        if (n.title.find("Office") != S::npos) {
          std::cerr << "loop detected\n";
          app.exit(8);
          return;
        }
      withdraw("example/test");
      std::cout << "native alert posted" << std::endl;
      state = 4;
    } else if (state == 4 && tags.empty())
      app.quit();
  });
  t.start(700);
  QTimer::singleShot(12000, [&] {
    std::cerr << "timeout status " << state << " local " << e.local.size()
              << "\n";
    app.exit(5);
  });
  return app.exec();
}

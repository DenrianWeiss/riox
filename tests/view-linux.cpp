#include "../apps/linux_view.hpp"
#include <iostream>

int main(int argc, char **argv) {
  bool mutual = argc == 4 && std::string(argv[2]) == "--mutual";
  if (argc != 2 && !mutual)
    return 2;
  QApplication app(argc, argv);
  riox::Group group(argv[1], "VM");
  QPixmap badge(16, 16);
  badge.fill(Qt::blue);
  QElapsedTimer timer;
  timer.start();
  int stage = 0;
  qint64 ready = -1;
  if (mutual)
    app.setDesktopFileName("org.cirnobox.Riox");
  while (timer.elapsed() < 10000) {
    app.processEvents();
    group.tick([&] { return std::make_unique<QtView>(QIcon(badge)); });
    if (mutual) {
      if (group.views.size() > 1 || (ready >= 0 && group.views.empty()))
        return 5;
      if (!group.views.empty()) {
        auto &v = static_cast<QtView &>(*group.views.begin()->second);
        if (v.s.window.title != argv[3])
          return 6;
        if (v.isVisible() && v.s.pixels && v.taskId().startsWith("org.cirnobox.Riox.Remote.")) {
          if (ready < 0) ready = timer.elapsed();
          if (timer.elapsed() - ready >= 4500) {
            std::cout << argv[3] << ": one remote Qt window, no re-export" << std::endl;
            return 0;
          }
        }
      }
      QThread::msleep(15);
      continue;
    }
    for (auto &[id, base] : group.views) {
      auto &v = static_cast<QtView &>(*base);
      if (!v.s.pixels || v.s.window.title.find("RioxTest") != 0)
        continue;
      if (!stage) {
        if (!v.s.icon || !v.s.text)
          return 3;
        auto image = v.windowIcon().pixmap(48, 48).toImage();
        if (image.pixelColor(8, 8) != QColor(Qt::red) ||
            image.pixelColor(35, 35) != QColor(Qt::blue))
          return 4;
        v.emitEvent(riox::Down, 30000, 30000, 1);
        v.emitEvent(riox::Up, 30000, 30000, 1);
        stage++;
      } else if (stage == 1 && v.s.window.title == "RioxTest click") {
        QInputMethodEvent preedit("zhongwen", {});
        QApplication::sendEvent(&v, &preedit);
        QInputMethodEvent commit;
        commit.setCommitString("中文🙂");
        QApplication::sendEvent(&v, &commit);
        stage++;
      } else if (stage == 2 && v.s.window.title == "RioxTest unicode") {
        std::cout << "Qt icon pixels + composition + commit OK" << std::endl;
        return 0;
      }
    }
    QThread::msleep(15);
  }
  std::cerr << "Qt test timeout " << group.lastError << " stage " << stage
            << std::endl;
  return 1;
}

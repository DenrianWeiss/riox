#include "../apps/linux_share.hpp"
#include <iostream>
using namespace ui;
int main(int argc, char **argv) {
  QApplication app(argc, argv);
  Config c{{"share", true},
           {"launch", true},
           {"trust/viewer", 0},
           {"trust/operator", 1},
           {"deny", "hidden\n secret "},
           {"root", "/opt/tools"},
           {"retry", true},
           {"peer/operator/retry", false}};
  if (pref(c, "operator", "retry").toBool() ||
      !pref(c, "viewer", "retry").toBool())
    return 1;
  Config paired{{"share", true},
                {"trust/full", 2},
                {"trust/control", 3},
                {"trust/read", 0}};
  for (bool legacy : {false, true}) {
    paired["launch"] = legacy;
    SharePlan plan(paired, false);
    if (!plan.error.isEmpty() || !plan.apps.contains("full") ||
        plan.apps.contains("control") || plan.apps.contains("read") ||
        !plan.desktop.contains("control"))
      return 31;
#ifdef RIOX_VIRTUAL
    auto isolated = paired;
    isolated["virtual"] = true;
    auto args = SharePlan(isolated, true).desktop;
    if (args.count("--launch-peer") != 1 ||
        args.value(args.indexOf("--launch-peer") + 1) != "full")
      return 32;
#endif
  }
  Config autoSelect{{"share",true},{"trust/example",2},{"waylandMode",2}};
  if (SharePlan(autoSelect,true).error.isEmpty()) return 33;
  autoSelect["waylandApps"] = QStringList{"org.gnome.Calculator.desktop"};
  auto scoped = SharePlan(autoSelect,true);
  if (!scoped.error.isEmpty() || !scoped.desktop.contains("--auto-app") ||
      scoped.desktop.contains("--trust") || scoped.desktop.contains("*") ||
      !scoped.apps.isEmpty()) return 34;
  autoSelect["waylandMode"] = 1;
  if (!SharePlan(autoSelect,true).desktop.contains("--remember-windows") ||
      SharePlan(autoSelect,false).desktop.contains("--remember-windows")) return 35;
  SharePlan x(c, false), way(c, true);
  if (!x.error.isEmpty() || x.apps.contains("viewer") ||
      !x.apps.contains("operator") || !x.apps.contains("/opt/tools") ||
      !x.desktop.contains("--trust-view-only") || !x.desktop.contains("secret"))
    return 2;
  if (!way.apps.isEmpty() || way.desktop.contains("--trust"))
    return 3;
  Config virt = c;
  virt["virtual"] = 1;
  if (!SharePlan(virt, false).desktop.contains("x11")) return 36;
#ifdef RIOX_VIRTUAL
  if (!SharePlan(virt, true).desktop.contains("wayland")) return 37;
  virt["virtualBackend"] = 1;
  if (!SharePlan(virt, true).desktop.contains("x11")) return 38;
  virt.remove("virtualBackend");
#endif
  SharePlan v(virt, true);
  if (!v.error.isEmpty() || !v.apps.isEmpty() ||
      v.desktop.first() != "virtual" || !v.desktop.contains("--allow-launch") ||
      !v.desktop.contains("--trust-view-only"))
    return 18;
  virt["fullOutput"] = true;
  if (SharePlan(virt, true).error.isEmpty())
    return 19;
  virt.remove("deny");
  if (!SharePlan(virt, true).desktop.contains("--full-output"))
    return 20;
  c.remove("trust/operator");
  if (SharePlan(c, false).error.isEmpty())
    return 4;
  c.remove("trust/viewer");
  if (SharePlan(c, true).error.isEmpty())
    return 5;
  c["share"] = false;
  if (!SharePlan(c, false).desktop.isEmpty())
    return 6;
  c["trust/viewer"] = 0;
  Themes themes;
  const auto systemStyle = app.style()->objectName();
  const auto systemColor = app.palette().color(QPalette::Window);
  const auto systemIcons = QIcon::themeName();
  Config applied;
  Settings dialog(
      nullptr, c, {{"viewer", "开发机"}}, "viewer", "已连接", 0,
      [&](auto config) {
        applied = config;
        themes.apply(config);
        return true;
      },
      [] {}, [](auto) { return QIcon(); }, [](auto) {});
  dialog.show();
  auto nav = dialog.findChild<QListWidget *>();
  if (!nav || nav->count() != 6)
    return 7;
  auto scheme = dialog.findChild<QComboBox *>("theme");
  auto styles = dialog.findChild<QComboBox *>("qtStyle");
  auto icons = dialog.findChild<QComboBox *>("iconTheme");
  if (!scheme || !styles || !icons ||
      styles->count() != QStyleFactory::keys().size() + 1)
    return 10;
  qInfo() << QStyleFactory::keys() << iconThemes();
  auto apply =
      dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply);
  if (icons->count() > 1)
    icons->setCurrentIndex(1);
  for (int n = 1; n < styles->count(); n++) {
    if (argc == 1 && styles->itemText(n) != "Fusion" &&
        styles->itemText(n) != "Windows")
      continue;
    if (styles->itemText(n) == "kvantum-dark" &&
        icons->findText("breeze-dark") >= 0)
      icons->setCurrentIndex(icons->findText("breeze-dark"));
    styles->setCurrentIndex(n);
    apply->click();
    app.processEvents();
    dialog.refreshIcons();
    if (argc > 1 && styles->currentText() == "kvantum-dark")
      dialog.grab().save(QString::fromLocal8Bit(argv[1]) + "plugin.png");
    if (applied["qtStyle"] != styles->currentData())
      return 11;
    if (icons->currentIndex() &&
        QIcon::themeName() != icons->currentData().toString())
      return 12;
    if (app.style()->objectName().compare(styles->currentText(),
                                          Qt::CaseInsensitive) != 0)
      return 13;
  }
  styles->setCurrentIndex(styles->findText("Fusion"));
  scheme->setCurrentIndex(2);
  if (icons->findText("breeze-dark") >= 0)
    icons->setCurrentIndex(icons->findText("breeze-dark"));
  apply->click();
  dialog.refreshIcons();
  app.processEvents();
  if (app.palette().color(QPalette::Window).lightness() >= 128)
    return 14;
  if (argc > 1)
    dialog.grab().save(QString::fromLocal8Bit(argv[1]) + "dark.png");
  scheme->setCurrentIndex(1);
  apply->click();
  app.processEvents();
  if (app.palette().color(QPalette::Window).lightness() < 128)
    return 15;
  themes.apply({{"qtStyle", "missing-style"}, {"iconTheme", "missing-theme"}});
  app.processEvents();
  if (app.style()->objectName() != systemStyle ||
      app.palette().color(QPalette::Window) != systemColor ||
      QIcon::themeName() != systemIcons)
    return 16;
  scheme->setCurrentIndex(0);
  styles->setCurrentIndex(0);
  icons->setCurrentIndex(0);
  apply->click();
  dialog.refreshIcons();
  if (applied.contains("qtStyle") || applied.contains("iconTheme"))
    return 17;
  for (int i = 0; i < 6; i++) {
    nav->setCurrentRow(i);
    app.processEvents();
    if (argc > 1)
      dialog.grab().save(QString::fromLocal8Bit(argv[1]) + QString::number(i) +
                         ".png");
  }
  nav->setCurrentRow(4);
  app.processEvents();
  auto source = dialog.findChild<QComboBox *>("virtual");
  if (!source)
    return 21;
  source->setCurrentIndex(1);
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  app.processEvents();
  auto size = dialog.findChild<QComboBox *>("resolution");
  if (!size || size->currentText() != "1920x1080")
    return 22;
  size->setCurrentIndex(2);
  apply->click();
  if (!applied["virtual"].toBool() || applied["resolution"].toInt() != 2)
    return 23;
  if (argc > 1)
    dialog.grab().save(QString::fromLocal8Bit(argv[1]) + "virtual.png");
  auto table = dialog.findChild<QTableWidget *>();
  if (!table || table->rowCount() != 1)
    return 8;
  qobject_cast<QPushButton *>(table->cellWidget(0, 2))->click();
  return table->rowCount() != 0;
}

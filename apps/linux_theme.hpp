#pragma once
#include <QtWidgets>

namespace ui {
inline QStringList iconThemes() {
  QStringList names;
  for (const auto &path : QIcon::themeSearchPaths()) {
    QDir dir(path);
    for (auto &name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
      if (names.contains(name))
        continue;
      const auto file = dir.filePath(name + "/index.theme");
      if (!QFileInfo(file).isReadable())
        continue;
      QSettings index(file, QSettings::IniFormat);
      index.beginGroup("Icon Theme");
      if (!index.value("Hidden", false).toBool() &&
          index.contains("Directories"))
        names << name;
    }
  }
  names.sort(Qt::CaseInsensitive);
  return names;
}

// Keep the platform palette unresolved in automatic mode. Reapplying a
// saved copy would pin the colors that happened to be active at startup.
class Themes {
  QString desktopStyle = qApp->style()->objectName();
  QString styleOverride, iconOverride;
  int scheme = 0;
  bool fallbackPalette = false;
  void colors(int mode) {
    if (fallbackPalette) {
      QPalette inherited;
      inherited.setResolveMask(0);
      qApp->setPalette(inherited);
      fallbackPalette = false;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    if (!mode)
      qApp->styleHints()->unsetColorScheme();
    else
      qApp->styleHints()->setColorScheme(mode == 2 ? Qt::ColorScheme::Dark
                                                   : Qt::ColorScheme::Light);
#endif
    if (!mode)
      return;
    auto pal = qApp->palette();
    const bool dark = mode == 2;
    if ((pal.color(QPalette::Window).lightness() < 128) == dark)
      return;
    // Some QPA themes cannot supply the requested variant.
    QColor fg(dark ? "#eef1f5" : "#242933"), base(dark ? "#20252b" : "#ffffff"),
        bg(dark ? "#2b3036" : "#f3f5f7");
    for (auto role : {QPalette::WindowText, QPalette::Text,
                      QPalette::ButtonText, QPalette::ToolTipText}) {
      pal.setColor(role, fg);
      pal.setColor(QPalette::Disabled, role,
                   dark ? QColor("#89929a") : QColor("#888888"));
    }
    pal.setColor(QPalette::Base, base);
    pal.setColor(QPalette::ToolTipBase, base);
    pal.setColor(QPalette::Window, bg);
    pal.setColor(QPalette::Button, bg);
    pal.setColor(QPalette::AlternateBase, bg);
    pal.setColor(QPalette::PlaceholderText,
                 dark ? QColor("#a4afbb") : QColor("#566578"));
    fallbackPalette = true;
    qApp->setPalette(pal);
  }

public:
  void apply(const QVariantMap &config) {
    auto style = config.value("qtStyle").toString();
    auto icons = config.value("iconTheme").toString();
    int mode = config.value("theme").toInt();
    if (mode < 0 || mode > 2)
      mode = 0;
    if (!QStyleFactory::keys().contains(style, Qt::CaseInsensitive))
      style.clear();
    if (!icons.isEmpty() && !iconThemes().contains(icons))
      icons.clear();
    bool changed = style != styleOverride;
    if (changed) {
      if (styleOverride.isEmpty())
        desktopStyle = qApp->style()->objectName();
      auto key = style.isEmpty() ? desktopStyle : style;
      if (!QApplication::setStyle(key)) {
        if (!styleOverride.isEmpty() && !QApplication::setStyle(desktopStyle))
          QApplication::setStyle("Fusion");
        style.clear();
      }
      styleOverride = style;
    }
    if (icons != iconOverride) {
      QIcon::setThemeName(icons);
      iconOverride = icons;
    }
    if (scheme != mode || (changed && mode))
      colors(mode);
    scheme = mode;
  }
};
} // namespace ui

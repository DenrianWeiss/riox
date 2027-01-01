// Off-process Qt theme lookup keeps Qt out of the SDK and the publisher.
#include "core.hpp"
#include <QGuiApplication>
#include <QIcon>
#include <QImageReader>
#include <QPainter>
#include <QFileInfo>
#include <iostream>
#include <QStandardPaths>
#include <QLibrary>

// Minimal Qt installations often lack the SVG image plugin. Use the host's
// optional GTK loader for scalable icons without a new link dependency.
static QPixmap nativeIcon(const QString &key, int side) {
  static QLibrary gtk("gtk-3", 0);
  static auto create = reinterpret_cast<void *(*)()>(gtk.resolve("gtk_icon_theme_new"));
  static auto set = reinterpret_cast<void (*)(void *, const char *)>(gtk.resolve("gtk_icon_theme_set_custom_theme"));
  static auto load = reinterpret_cast<void *(*)(void *, const char *, int, int, void *)>(gtk.resolve("gtk_icon_theme_load_icon"));
  static auto file = reinterpret_cast<void *(*)(const char *, int, int, int, void *)>(gtk.resolve("gdk_pixbuf_new_from_file_at_scale"));
  static auto unref = reinterpret_cast<void (*)(void *)>(gtk.resolve("g_object_unref"));
  static auto pixels = reinterpret_cast<uchar *(*)(void *)>(gtk.resolve("gdk_pixbuf_get_pixels"));
  using IntProperty = int (*)(void *);
  static auto width = reinterpret_cast<IntProperty>(gtk.resolve("gdk_pixbuf_get_width"));
  static auto height = reinterpret_cast<IntProperty>(gtk.resolve("gdk_pixbuf_get_height"));
  static auto stride = reinterpret_cast<IntProperty>(gtk.resolve("gdk_pixbuf_get_rowstride"));
  static auto alpha = reinterpret_cast<IntProperty>(gtk.resolve("gdk_pixbuf_get_has_alpha"));
  if (!create || !set || !load || !file || !unref || !pixels || !width ||
      !height || !stride || !alpha) return {};
  static void *theme = create();
  if (!theme) return {};
  static const auto themeName = QIcon::themeName().toUtf8();
  set(theme, themeName.constData());
  auto name = key.toUtf8();
  void *pix = key.startsWith('/') ? file(name.constData(), side, side, 1, nullptr)
      : load(theme, name.constData(), side, 0, nullptr);
  if (!pix) return {};
  auto image = QImage(pixels(pix), width(pix), height(pix), stride(pix),
                      alpha(pix) ? QImage::Format_RGBA8888 : QImage::Format_RGB888);
  auto result = QPixmap::fromImage(image.copy());
  unref(pix);
  return result;
}

int main(int argc, char **argv) {
  for (auto key : {"DISPLAY", "WAYLAND_DISPLAY", "QT_QPA_PLATFORM",
                   "DBUS_SESSION_BUS_ADDRESS"}) {
    if (auto original = getenv((std::string("RIOX_ORIGINAL_") + key).c_str())) {
      if (*original) setenv(key, original, 1);
      else unsetenv(key);
    }
  }
  if (!getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY"))
    qputenv("QT_QPA_PLATFORM", "offscreen");
  QGuiApplication app(argc, argv);
  if (QIcon::themeName().isEmpty())
    QIcon::setThemeName("Adwaita");
  auto paths = QIcon::themeSearchPaths();
  for (const auto &dir : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation))
    if (!paths.contains(dir + "/icons")) paths << dir + "/icons";
  QIcon::setThemeSearchPaths(paths);
  constexpr int side = riox::artworkSide;
  QImageReader::setAllocationLimit(32);
  std::string name;
  for (int i = 0; i < 512 && std::getline(std::cin, name, '\0'); ++i) {
    auto key = QString::fromStdString(name);
    QIcon icon;
    if (QFileInfo(key).isAbsolute()) {
      QFileInfo file(key);
      if (file.isFile() && file.size() <= 8 * 1024 * 1024)
        icon = QIcon(key);
    } else if (!key.contains('/')) {
      icon = QIcon::fromTheme(key);
      if (icon.isNull() && key.contains('.'))
        icon = QIcon::fromTheme(key.section('.', 0, -2));
      if (icon.isNull() && !key.isEmpty())
        icon = QIcon("/usr/share/pixmaps/" + key + ".png");
    }
    QImage tile(side, side, QImage::Format_ARGB32_Premultiplied);
    tile.fill(Qt::transparent);
    auto pix = icon.pixmap(QSize(side, side), 1.);
    if (pix.isNull() && (!key.contains('/') || !icon.isNull()))
      pix = nativeIcon(key, side);
    if (!pix.isNull()) {
      QPainter painter(&tile);
      painter.setRenderHint(QPainter::SmoothPixmapTransform);
      auto size = pix.size().scaled(side, side, Qt::KeepAspectRatio);
      painter.drawPixmap((side-size.width())/2, (side-size.height())/2,
                         size.width(), size.height(), pix);
    }
    std::cout.write(reinterpret_cast<const char *>(tile.constBits()), riox::artworkBytes);
    if (!std::cout) return 1;
  }
}

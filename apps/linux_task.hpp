#pragma once
// GNOME and Plasma may use the desktop entry instead of the window icon.
// Scope entries to the same workspace lock as the local activation socket.
struct RemoteTask {
  QString id;
  static QString &scope() {
    static QString current = QString::number(QCoreApplication::applicationPid(), 16)
                                 .rightJustified(16, '0');
    return current;
  }
  static QString prefix() {
    return "org.cirnobox.Riox.Remote.s" + scope() + ".a";
  }
  static QString workspace(const QString &id) {
    static const QRegularExpression pattern(
        R"(\Aorg\.cirnobox\.Riox\.Remote\.s([0-9a-f]{16})\.a[0-9a-f]{24}\z)");
    return pattern.match(id).captured(1);
  }
  static QString digest(QByteArray bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256)
                                   .toHex().left(24));
  }
  static std::shared_ptr<RemoteTask> acquire(const std::string &peer,
                                            const std::string &app) {
    static QMap<QString, std::weak_ptr<RemoteTask>> tasks;
    auto key = prefix() + digest(QByteArray::fromStdString(peer) + '\0' +
                                 QByteArray::fromStdString(app));
    if (auto live = tasks.value(key).lock()) return live;
    tasks.removeIf([](auto i) { return i.value().expired(); });
    auto task = std::make_shared<RemoteTask>();
    task->id = key;
    tasks.insert(key, task);
    return task;
  }
  static QString desktopPath() {
    auto dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    return dir.isEmpty() ? QString() : dir + "/applications";
  }
  static QString cachePath() {
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
  }
  // Called after taking the single-instance lock. Never follow paths from a
  // .desktop file when cleaning up a previous, abnormally terminated session.
  static void startSession(const QString &key) {
    scope() = key;
    if (!desktopPath().isEmpty()) {
      QDir dir(desktopPath());
      for (auto file : dir.entryList({prefix() + "*.desktop"}, QDir::Files | QDir::NoSymLinks)) {
        auto id = file.chopped(8);
        if (workspace(id) == key && managed(dir.filePath(file), id)) dir.remove(file);
      }
    }
    if (!cachePath().isEmpty()) {
      QDir cache(cachePath());
      QRegularExpression png("\\A" + QRegularExpression::escape(prefix()) +
                             "[0-9a-f]{24}-[0-9a-f]{24}\\.png\\z");
      for (auto file : cache.entryList({prefix() + "*.png"}, QDir::Files | QDir::NoSymLinks))
        if (png.match(file).hasMatch()) cache.remove(file);
    }
  }
  // Only a locally generated id goes on the command line. Escape first for
  // Exec quoting and then for the desktop-entry string format.
  static QString activation(QString path, const QString &id) {
    if (workspace(id).isEmpty() || !QDir::isAbsolutePath(path) ||
        path.contains(QRegularExpression("[=\\x00-\\x1f]"))) return {};
    path.replace("\\", "\\\\").replace("\"", "\\\"").replace("$", "\\$")
        .replace("`", "\\`").replace("%", "%%").replace("\\", "\\\\");
    auto exec = "Exec=\"" + path + "\" ";
    return exec + "--focus-remote " + id + "\nActions=Detach;DetachAll;\n"
        "\n[Desktop Action Detach]\nName=Detach current window\nName[zh_CN]=分离当前窗口\n" +
        exec + "--detach-remote " + id + "\n"
        "\n[Desktop Action DetachAll]\nName=Detach all windows of this app\nName[zh_CN]=分离此应用的所有窗口\n" +
        exec + "--detach-all-remote " + id + "\n";
  }
  void publish(QWidget *window, const QIcon &icon, bool original, const QString &label) {
    windows[window] = {icon, original};
    update(label);
  }
  void remove(QWidget *window) {
    windows.remove(window);
    if (!windows.isEmpty()) update(name);
  }
  void setClass(QWidget &window) {
#if defined(QT_FEATURE_xcb) && QT_FEATURE_xcb == 1
    if (QGuiApplication::platformName() != "xcb") return;
    if (auto x = qGuiApp->nativeInterface<QNativeInterface::QX11Application>()) {
      using Change = int (*)(Display *, unsigned long, unsigned long, unsigned long,
                             int, int, const unsigned char *, int);
      static auto change = reinterpret_cast<Change>(
          QLibrary::resolve("X11", 6, "XChangeProperty"));
      auto value = id.toLatin1() + '\0' + id.toLatin1() + '\0';
      // ICCCM WM_CLASS (67), STRING (31), instance and class.
      if (change && x->display()) change(x->display(), window.winId(), 67, 31, 8, 0,
                         reinterpret_cast<const unsigned char *>(value.constData()),
                         value.size());
    }
#endif
  }
  ~RemoteTask() {
    if (!entry.isEmpty() && managed(entry, id)) QFile::remove(entry);
    if (!image.isEmpty()) QFile::remove(image);
  }

private:
  struct Artwork { QIcon icon; bool original; };
  QMap<QWidget *, Artwork> windows;
  QString entry, image, name;
  static QByteArray marker(const QString &id) {
    return "[Desktop Entry]\nX-Riox-Task=" + id.toLatin1() + "\n";
  }
  static bool managed(const QString &path, const QString &id) {
    QFile f(path);
    auto bytes = marker(id);
    return !QFileInfo(path).isSymLink() && f.open(QIODevice::ReadOnly) &&
           f.read(bytes.size()) == bytes;
  }
  static bool write(const QString &path, const QByteArray &bytes) {
    // QSaveFile follows existing symlinks. Use an owner-only temporary file
    // in the same directory and replace the entry itself atomically.
    QTemporaryFile tmp(path + ".XXXXXX");
    if (!tmp.open() || tmp.write(bytes) != bytes.size() || !tmp.flush()) return false;
    tmp.close();
    if (std::rename(QFile::encodeName(tmp.fileName()).constData(),
                    QFile::encodeName(path).constData()) != 0) return false;
    tmp.setAutoRemove(false);
    return true;
  }
  void update(QString label) {
    // A dialog with no icon should not replace its application's artwork.
    auto app = windows.cbegin();
    for (auto it = windows.cbegin(); it != windows.cend(); ++it)
      if (it->original) { app = it; break; }
    for (auto it = windows.cbegin(); it != windows.cend(); ++it) {
      auto icon = it->original ? it->icon : app->icon;
      if (it.key()->windowIcon().cacheKey() != icon.cacheKey())
        it.key()->setWindowIcon(icon);
    }
    const auto data = desktopPath(), cache = cachePath();
    if (data.isEmpty() || cache.isEmpty() || app->icon.isNull() ||
        !QDir().mkpath(data) || !QDir().mkpath(cache)) return;
    auto path = data + "/" + id + ".desktop";
    if (QFileInfo(path).isSymLink() || (QFile::exists(path) && !managed(path, id))) return;
    QByteArray bytes;
    QBuffer png(&bytes);
    if (!png.open(QIODevice::WriteOnly) ||
        !app->icon.pixmap(QSize(128,128), 1.).save(&png, "PNG")) return;
    // New icon paths invalidate the desktop shell's file-icon cache.
    auto next = cache + "/" + id + "-" + digest(bytes) + ".png";
    label.replace(QRegularExpression("[\\x00-\\x1f\\\\]"), " ");
    label = label.simplified().left(150);
    if (next == image && label == name && QFile::exists(next) && QFile::exists(path)) return;
    if (next.contains(QRegularExpression("[\\x00-\\x1f]")) || !write(next, bytes)) return;
    auto escaped = QString(next).replace("\\", "\\\\");
    auto contents = marker(id) + ("Type=Application\nNoDisplay=true\nName=" + label +
                    "\nIcon=" + escaped + "\nStartupWMClass=" + id + "\n" +
                    activation(QCoreApplication::applicationFilePath(), id)).toUtf8();
    if (!write(path, contents)) {
      if (next != image) QFile::remove(next);
      return;
    }
    if (!image.isEmpty() && next != image) QFile::remove(image);
    name = label;
    image = next;
    entry = path;
  }
};

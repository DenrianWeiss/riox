#include "../apps/linux_view.hpp"
#include <iostream>

static QString field(const QString &path, const QByteArray &key) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) return {};
  for (auto line : f.readAll().split('\n'))
    if (line.startsWith(key + '=')) return QString::fromUtf8(line.mid(key.size()+1));
  return {};
}

int main(int argc,char **argv) {
  QTemporaryDir tmp;
  if (!tmp.isValid()) return 1;
  qputenv("XDG_DATA_HOME", tmp.path().toUtf8());
  qputenv("XDG_CACHE_HOME", tmp.path().toUtf8());
  QApplication app(argc,argv);
  QGuiApplication::setDesktopFileName("org.cirnobox.Riox");
  const QString scope = "0123456789abcdef";
  RemoteTask::startSession(scope);
  QDir desktop(tmp.path()+"/applications");
  QDir cache(RemoteTask::cachePath());
  QString first, savedEntry, savedImage;
  QByteArray stale;
  {
    QPixmap badge(32,32);
    badge.fill(Qt::blue);
    std::vector<std::unique_ptr<QtView>> views;
    for (int i=0;i<3;i++) {
      auto &v=*views.emplace_back(std::make_unique<QtView>(QIcon(badge)));
      v.link=std::make_shared<riox::Link>();
      v.link->peer=i==2?"b":"a";
      v.name="RioxTest";
      riox::Surface s;
      s.window={unsigned(i+1),"Editor","RioxTest",280,150,"editor"};
      s.version=1;
      auto pixels=std::make_shared<riox::Bytes>(riox::iconBytes,255);
      for (size_t j=0;j<pixels->size();j+=4) (*pixels)[j]=(*pixels)[j+1]=0;
      v.accept(s);
      auto generic = v.windowIcon().pixmap(128,128).toImage();
      // An iconless dialog inherits the first window's original icon.
      if (v.hasSourceIcon || generic.isNull() || generic.pixelColor(48,48) !=
          (i == 1 ? QColor(Qt::red) : fallbackPixmap().toImage().pixelColor(48,48))) return 5;
      s.icon=std::make_shared<riox::Bytes>(riox::iconBytes,0);
      v.accept(s);
      if (v.hasSourceIcon || v.windowIcon().pixmap(128,128).toImage().pixelColor(95,95)!=Qt::blue) return 6;
      s.icon=pixels;
      v.accept(s);
      app.processEvents();
      auto im=v.windowIcon().pixmap(128,128).toImage();
      if (!v.isWindow() || !v.isVisible() || im.pixelColor(20,20)!=Qt::red ||
          im.pixelColor(95,95)!=Qt::blue) return 2;
      if (RemoteTask::workspace(v.taskId()) != scope ||
          QGuiApplication::desktopFileName() != "org.cirnobox.Riox") return 7;
      if (!i) first = v.taskId();
      if ((v.taskId()==first)!=(i!=2)) return 8;
    }
    if (desktop.entryList({"*.desktop"}, QDir::Files).size()!=2) return 3;
    auto &last = *views.back();
    auto entry = desktop.filePath(last.taskId()+".desktop");
    auto old = field(entry,"Icon");
    if (QImage(old).pixelColor(95,95) != Qt::blue ||
        field(entry,"StartupWMClass") != last.taskId() ||
        field(entry,"NoDisplay") != "true" ||
        field(entry,"Actions") != "Detach;DetachAll;" ||
        !field(entry,"Exec").endsWith(" --focus-remote " + last.taskId())) return 9;
    QFile desktopFile(entry);
    if (!desktopFile.open(QIODevice::ReadOnly)) return 20;
    auto actions = desktopFile.readAll();
    for (auto flag : {"--detach-remote ", "--detach-all-remote "})
      if (!actions.contains(QByteArray(flag) + last.taskId().toLatin1() + "\n")) return 21;
    desktopFile.close();
    last.setBadge({});
    auto plain = field(entry,"Icon");
    if (plain == old || QFile::exists(old) ||
        QImage(plain).pixelColor(95,95) != Qt::red) return 10;
    last.setBadge(QIcon(badge));
    if (field(entry,"Icon") != old || QFile::exists(plain)) return 11;
    for(int i=0;i<10;++i) { app.processEvents(); QThread::msleep(40); }
    views.erase(views.begin());
    savedEntry = desktop.filePath(first+".desktop");
    savedImage = field(savedEntry,"Icon");
    QFile f(savedEntry);
    if (!f.open(QIODevice::ReadOnly) || !QFile::exists(savedImage)) return 12;
    stale = f.readAll();
    auto updated = last.s;
    updated.window.app = "Other\nExec=bad %f";
    last.accept(updated);
    auto next = desktop.filePath(last.taskId()+".desktop");
    if (next == entry || QFile::exists(entry) ||
        field(next,"Exec").contains("bad") || field(next,"Name").contains('\n')) return 13;
    updated.window.app = "portal";
    last.accept(updated);
    auto other = views.front()->s;
    other.window.app = "portal";
    views.front()->accept(other);
    if (views.front()->taskId() == last.taskId()) return 14;
  }
  if (!desktop.entryList({"*.desktop"}, QDir::Files).empty() ||
      !cache.entryList({"*.png"}, QDir::Files).empty()) return 4;
  if (RemoteTask::acquire("a","Editor")->id != first) return 15;
  // Recreate leftovers from a crash. Do not touch a different workspace.
  QFile entry(savedEntry), image(savedImage);
  if (!entry.open(QIODevice::WriteOnly) || entry.write(stale)!=stale.size() ||
      !image.open(QIODevice::WriteOnly)) return 16;
  entry.close();
  image.close();
  RemoteTask::startSession("fedcba9876543210");
  if (!entry.exists() || !image.exists()) return 17;
  RemoteTask::startSession(scope);
  if (entry.exists() || image.exists()) return 18;
  if (!RemoteTask::activation("/tmp/a\nx",first).isEmpty() ||
      !RemoteTask::activation("/usr/bin/Riox",first + " extra").isEmpty() ||
      !RemoteTask::activation("/tmp/50% test/Riox",first).contains("50%% test")) return 19;
  std::cout<<"3 task windows, 2 identities, icon refresh, regrouping and cleanup OK\n";
}

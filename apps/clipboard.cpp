// The helper owns a Qt event loop. Its only IPC endpoint is an inherited
// socket.
#include <QtWidgets>
#include <unistd.h>
#include <sys/socket.h>
#include "codecs.hpp"
using namespace riox;
static bool io(void *buf, size_t len, bool writing) {
  char *p = (char *)buf;
  while (len) {
    auto n = writing ? send(0, p, len, MSG_NOSIGNAL) : read(0, p, len);
    if (n <= 0)
      return false;
    p += n;
    len -= n;
  }
  return true;
}
int main(int argc, char **argv) {
  for (auto name : {"DISPLAY", "XAUTHORITY", "GDK_BACKEND", "XDG_SESSION_TYPE", "WAYLAND_DISPLAY", "QT_QPA_PLATFORM",
                    "DBUS_SESSION_BUS_ADDRESS"}) {
    auto key = std::string("RIOX_ORIGINAL_") + name;
    if (auto value = getenv(key.c_str())) {
      if (*value)
        setenv(name, value, 1);
      else
        unsetenv(name);
    }
  }
  QApplication app(argc, argv);
  if (argc == 4) {
    bool remember = std::string(argv[1]) == "remember";
    auto message = QString::fromUtf8(argv[3]);
    QSettings prefs("cirnobox", "riox");
    auto key =
        "audioConsent/" +
        QCryptographicHash::hash(message.toUtf8(), QCryptographicHash::Sha256)
            .toHex();
    if (remember && prefs.value(key).toBool())
      return 0;
    QMessageBox box(QMessageBox::Question, QString::fromUtf8(argv[2]), message,
                    QMessageBox::Yes | QMessageBox::No);
    box.setDefaultButton(QMessageBox::No);
    if (remember)
      box.setCheckBox(new QCheckBox("记住对此设备的授权"));
    if (box.exec() != QMessageBox::Yes)
      return 1;
    if (remember && box.checkBox()->isChecked())
      prefs.setValue(key, true);
    return 0;
  }
  auto clip = QApplication::clipboard();
  bool changed = true;
  QObject::connect(clip, &QClipboard::dataChanged, [&] { changed = true; });
  QSocketNotifier socket(0, QSocketNotifier::Read);
  QObject::connect(&socket, &QSocketNotifier::activated, [&] {
    socket.setEnabled(false);
    try {
      uint32_t n;
      if (!io(&n, 4, false) || n > 64 * 1024 * 1024)
        return app.quit();
      Writer w;
      if (n) {
        Bytes bytes(n);
        if (!io(bytes.data(), n, false))
          return app.quit();
        Reader r{bytes};
        std::unique_ptr<QMimeData> data(new QMimeData);
        auto count = r.get();
        while (count--) {
          auto name = r.text();
          auto size = r.get();
          if (size > r.left())
            return app.quit();
          QByteArray value((char *)bytes.data() + r.pos, size);
          r.pos += size;
          if (name == "text/plain")
            data->setText(QString::fromUtf8(value));
          else
            data->setData(QString::fromStdString(name), value);
        }
        data->setData("application/x-riox-origin", "1");
        clip->setMimeData(data.release());
        changed = false;
        w.put(1);
      } else if (changed) {
        changed = false;
        const QMimeData *data = clip->mimeData();
        if (data && !data->hasFormat("application/x-riox-origin")) {
          std::map<std::string, QByteArray> f;
          if (data->data("x-kde-passwordManagerHint") != "secret") {
            if (data->hasUrls() && !data->urls().isEmpty() &&
                data->urls().first().isLocalFile())
              f["text/uri-list"] = data->data("text/uri-list");
            else {
              if (data->hasText())
                f["text/plain"] = data->text().toUtf8();
              for (auto k : {"text/html", "text/rtf", "image/png", "image/jpeg",
                             "image/gif", "image/tiff", "image/webp",
                             "text/tab-separated-values"})
                if (data->hasFormat(k))
                  f[k] = data->data(k);
              if (data->hasImage() && !f.count("image/png")) {
                QBuffer buf(&f["image/png"]);
                buf.open(QIODevice::WriteOnly);
                qvariant_cast<QImage>(data->imageData()).save(&buf, "PNG");
              }
            }
          }
          w.put(f.size());
          for (auto &[k, v] : f) {
            w.text(k);
            w.put(v.size());
            w.data.insert(w.data.end(), v.begin(), v.end());
          }
        }
      }
      n = w.data.size();
      if (!io(&n, 4, true) || !io(w.data.data(), n, true))
        return app.quit();
      socket.setEnabled(true);
    } catch (...) {
      app.quit();
    }
  });
  return app.exec();
}

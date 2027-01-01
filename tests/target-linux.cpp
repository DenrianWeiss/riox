#include <QtWidgets>
#ifdef RIOX_TEST_PULSE
#include <pulse/simple.h>
#include <thread>
#endif
class Target : public QWidget {
  void mousePressEvent(QMouseEvent *e) override {
    if (e->button() == Qt::LeftButton) {
      setWindowTitle("RioxTest click");
      update();
    }
  }
  void keyPressEvent(QKeyEvent *e) override {
    if (qEnvironmentVariableIsSet("RIOX_TEST_SYNC")) {
      auto clip = QApplication::clipboard();
      if (e->key() == Qt::Key_F10) {
        auto name = QDir::home().filePath("from-linux.txt");
        QFile file(name);
        if (file.open(QIODevice::WriteOnly)) {
          file.write("Linux clipboard");
          file.close();
          auto data = new QMimeData;
          data->setUrls({QUrl::fromLocalFile(name)});
          clip->setMimeData(data);
        }
      }
      if (e->key() == Qt::Key_F9) {
        if (clip->text() == "Riox 中文" &&
            clip->mimeData()->html().contains("<b>Riox</b>")) {
          auto data = new QMimeData;
          data->setText("收到 🙂");
          QImage image(32, 32, QImage::Format_ARGB32);
          image.fill(Qt::green);
          QByteArray png;
          QBuffer buf(&png);
          buf.open(QIODevice::WriteOnly);
          image.save(&buf, "PNG");
          data->setData("image/png", png);
          clip->setMimeData(data);
        } else
          setWindowTitle("RioxTest clipboard failed");
      }
      if (e->matches(QKeySequence::Paste)) {
        auto urls = clip->mimeData()->urls();
        if (urls.size() == 1) {
          QFile f(urls[0].toLocalFile() + "/data.bin");
          if (f.open(QIODevice::ReadOnly) &&
              f.readAll() == QByteArray(2400000, 'Q'))
            setWindowTitle("RioxTest file");
        }
      }
    }
    static QString text;
    text += e->text();
    if (text.endsWith("中文🙂"))
      setWindowTitle("RioxTest unicode");
    if (e->key() == Qt::Key_A || e->key() == Qt::Key_F8) {
      setWindowTitle("RioxTest key");
      update();
    }
  }
  void paintEvent(QPaintEvent *) override {
    QPainter p(this);
    QImage image(size(), QImage::Format_RGB32);
    quint32 random = 1234;
    for (int y = 0; y < height(); y++)
      for (int x = 0; x < width(); x++)
        image.setPixel(x, y,
                       0xff000000 | (random = random * 1664525 + 1013904223));
    p.drawImage(0, 0, image);
    p.fillRect(10, 10, 250, 80, Qt::white);
    p.drawText(20, 45, windowTitle());
  }
};
int main(int argc, char **argv) {
  QApplication app(argc, argv);
#ifdef RIOX_TEST_PULSE
  if (qEnvironmentVariableIsSet("RIOX_TEST_PULSE") && argc > 1 &&
      QString(argv[1]) == "RioxTest") {
    std::thread([] {
      pa_sample_spec fmt{PA_SAMPLE_S16LE, 48000, 2};
      auto s = pa_simple_new(nullptr, "RioxTest", PA_STREAM_PLAYBACK, nullptr,
                             "Test signal", &fmt, nullptr, nullptr, nullptr);
      if (!s)
        return;
      int16_t tone[1920];
      for (int i = 0; i < 1920; i++)
        tone[i] = (i / 48) % 2 ? 3000 : -3000;
      while (!pa_simple_write(s, tone, sizeof(tone), nullptr)) {
      }
      pa_simple_free(s);
    }).detach();
  }
#endif
  bool mirror = qEnvironmentVariableIsSet("RIOX_TEST_MIRROR");
  if (mirror)
    app.setDesktopFileName("org.cirnobox.Riox.Remote.s0000000000000001.a0123456789abcdefabcdef12");
  Target t;
  QPixmap icon(48, 48);
  icon.fill(Qt::red);
  t.setWindowIcon(QIcon(icon));
  t.setWindowTitle(argc > 1 ? argv[1] : "RioxTest");
  t.resize(mirror ? 1000 : 480, mirror ? 700 : 300);
  t.show();
  return app.exec();
}

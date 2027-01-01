#pragma once
#include "views.hpp"
#include <QtWidgets>
#include <cstdio>
namespace {
#include "linux_task.hpp"
int virtualKey(int key) {
  if ((key >= 48 && key <= 57) || (key >= 65 && key <= 90) || key == 32)
    return key;
  if (key >= Qt::Key_F1 && key <= Qt::Key_F12)
    return 112 + key - Qt::Key_F1;
  static const QMap<int, int> table = {{Qt::Key_Backspace, 8},
                                       {Qt::Key_Tab, 9},
                                       {Qt::Key_Return, 13},
                                       {Qt::Key_Enter, 13},
                                       {Qt::Key_Shift, 16},
                                       {Qt::Key_Control, 17},
                                       {Qt::Key_Alt, 18},
                                       {Qt::Key_Escape, 27},
                                       {Qt::Key_PageUp, 33},
                                       {Qt::Key_PageDown, 34},
                                       {Qt::Key_End, 35},
                                       {Qt::Key_Home, 36},
                                       {Qt::Key_Left, 37},
                                       {Qt::Key_Up, 38},
                                       {Qt::Key_Right, 39},
                                       {Qt::Key_Down, 40},
                                       {Qt::Key_Insert, 45},
                                       {Qt::Key_Delete, 46},
                                       {';', 186},
                                       {'=', 187},
                                       {',', 188},
                                       {'-', 189},
                                       {'.', 190},
                                       {'/', 191},
                                       {96, 192},
                                       {'[', 219},
                                       {92, 220},
                                       {']', 221},
                                       {39, 222}};
  return table.value(key);
}
QPixmap fallbackPixmap() {
  auto themed = QIcon::fromTheme("application-x-executable").pixmap(128,128);
  if (!themed.isNull())
    return themed.scaled(128,128,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
  // Minimal themes may omit the executable icon.
  QPixmap image(128,128);
  image.fill(Qt::transparent);
  QPainter p(&image);
  p.setRenderHint(QPainter::Antialiasing);
  p.setBrush(QColor("#e7eff8"));
  p.setPen(QPen(QColor("#486789"), 3));
  p.drawRoundedRect(5,16,118,96,12,12);
  p.fillRect(7,36,114,3,QColor("#486789"));
  p.setPen(Qt::NoPen);
  p.setBrush(QColor("#486789"));
  for (int x : {17,28,39}) p.drawEllipse(QPoint(x,27),3,3);
  p.fillRect(17,52,56,6,QColor("#7093b8"));
  p.fillRect(17,67,36,6,QColor("#7093b8"));
  p.end();
  return image;
}
class QtView final : public QWidget, public riox::View {
  static constexpr int bar = 32;
  QTimer resizeTimer;
  QIcon mark;
  std::shared_ptr<RemoteTask> task;
  void mapWindow() {
    // QtWayland reads desktopFileName when creating this xdg_toplevel.
    auto previous = QGuiApplication::desktopFileName();
    if (task) {
      QGuiApplication::setDesktopFileName(task->id);
      task->setClass(*this);
    }
    show();
    if (task) QGuiApplication::setDesktopFileName(previous);
  }
  QPoint cursor{10, 40};
  QString preedit;
  QSize expected;
  QPushButton detach{"分离", this};
  int button(Qt::MouseButton b) {
    return b == Qt::LeftButton     ? 1
           : b == Qt::RightButton  ? 3
           : b == Qt::MiddleButton ? 2
                                   : 0;
  }
  void pointer(QPointF p, riox::Action a, int v = 0) {
    if (!s.pixels || height() <= bar)
      return;
    if (p.y() < bar && a != riox::Up)
      return;
    emitEvent(a, riox::norm(p.x(), width()),
              riox::norm(p.y() - bar, height() - bar), v);
  }

public:
  bool syncSize = true, ime = true;
  bool previewOnly = false;
  void hideRemote() override {
    previewOnly = false;
    hide();
  }
  void updateVisibility() {
    if (separated) return;
    // Compositors differ in whether they report occlusion. Never throttle an
    // exposed surface.
    bool obscured =
        windowHandle() && !windowHandle()->isExposed() && !isMinimized();
    if (obscured != previewOnly) {
      previewOnly = obscured;
      emitEvent(riox::PreviewInterval, 0, 0, obscured ? 10 : 0);
    }
  }
  explicit QtView(QIcon icon) {
    setBadge(icon);
    setAttribute(Qt::WA_InputMethodEnabled);
    setMinimumSize(150, 96);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    detach.setFocusPolicy(Qt::NoFocus);
    connect(&detach, &QPushButton::clicked, this, [this] {
      emitEvent(riox::Detach);
    });
    resizeTimer.setSingleShot(true);
    connect(&resizeTimer, &QTimer::timeout, this, [this] {
      if (syncSize && isVisible() && !isMinimized() && size() != expected)
        emitEvent(riox::Resize, width(), height() - bar);
    });
  }
  ~QtView() override {
    if (task) task->remove(this);
  }
  QString taskId() const { return task ? task->id : QString(); }
  void setBadge(const QIcon &icon) {
    mark = icon;
    refreshIcon();
  }
  void refreshIcon() override {
    auto n = riox::iconSide;
    QPixmap pix = hasSourceIcon ? QPixmap::fromImage(QImage(
        s.icon->data(), n, n, n * 4, QImage::Format_ARGB32_Premultiplied))
        : fallbackPixmap();
    pix.setDevicePixelRatio(1);
    QPainter p(&pix);
    p.scale(n / 48., n / 48.);
    p.setRenderHint(QPainter::Antialiasing);
    if (!mark.isNull()) {
      p.setPen(Qt::white);
      p.setBrush(QColor("#137979"));
      p.drawEllipse(25, 25, 22, 22);
      mark.paint(&p, 28, 28, 16, 16);
    }
    p.end();
    if (!link || !s.window.id) {
      setWindowIcon(QIcon(pix));
      return;
    }
    // Older portal senders advertised every anonymous window as "portal".
    auto app = s.window.app;
    if (app.empty() || app == "portal")
      app = "Wayland " + std::to_string(s.window.id);
    auto next = RemoteTask::acquire(link->peer, app);
    bool remap = isVisible() && task != next;
    if (remap) hide();
    if (task && task != next) task->remove(this);
    task = next;
    auto label = QString::fromStdString(app).section('/', -1).section('\\', -1);
    if (label.endsWith(".exe", Qt::CaseInsensitive)) label.chop(4);
    else if (label.endsWith(".desktop")) label.chop(8);
    task->publish(this, QIcon(pix), hasSourceIcon, label + " — " + QString::fromStdString(name));
    if (remap) mapWindow();
  }
  QVariant inputMethodQuery(Qt::InputMethodQuery query) const override {
    if (query == Qt::ImCursorRectangle)
      return QRect(cursor, QSize(2, 18));
    if (query == Qt::ImEnabled)
      return ime && s.text;
    return QWidget::inputMethodQuery(query);
  }
  void inputMethodEvent(QInputMethodEvent *e) override {
    if (!ime)
      return;
    preedit = e->preeditString();
    QWidget::update();
    for (auto cp : e->commitString().toUcs4())
      commit(cp);
    e->accept();
  }
  void update(bool, bool changed) override {
    setWindowTitle(QString::fromStdString(title()));
    if (changed) {
      resizeTimer.stop();
      QSize size(s.window.width, s.window.height + bar);
      auto max = screen()->availableGeometry().size() * 0.9;
      if (size.width() > max.width() || size.height() > max.height())
        size.scale(max, Qt::KeepAspectRatio);
      if (!isMaximized())
        resize(size);
      expected = this->size();
    }
    if (!isVisible()) {
      setAttribute(Qt::WA_ShowWithoutActivating);
      mapWindow();
    }
    QWidget::update();
  }
  void paintEvent(QPaintEvent *) override {
    QPainter p(this);
    p.drawText(QRect(10, 0, width() - 90, bar), Qt::AlignVCenter,
               QString::fromStdString(name) + (s.control ? "" : "  只读"));
    QRect content(0, bar, width(), height() - bar);
    if (s.pixels) {
      auto &im = *s.pixels;
      p.drawImage(content, QImage(im.bgra.data(), im.w, im.h, im.w * 4,
                                  QImage::Format_RGB32));
    } else
      p.drawText(content, Qt::AlignCenter, "等待窗口画面");
    if (!preedit.isEmpty()) {
      auto f = font();
      f.setUnderline(true);
      p.setFont(f);
      auto size =
          p.fontMetrics().size(Qt::TextSingleLine, preedit) + QSize(10, 6);
      QRect box(cursor, size.boundedTo(content.size()));
      if (box.right() > content.right())
        box.moveRight(content.right());
      if (box.bottom() > content.bottom())
        box.moveBottom(content.bottom());
      p.fillRect(box, palette().base());
      p.setPen(palette().text().color());
      p.drawText(box, Qt::AlignCenter, preedit);
    }
  }
  void closeEvent(QCloseEvent *e) override {
    e->ignore();
    emitEvent(s.control ? riox::Close : riox::Detach);
  }
  void resizeEvent(QResizeEvent *) override {
    detach.setGeometry(width() - 72, 2, 66, 28);
    if (isVisible())
      resizeTimer.start(200);
  }
  void changeEvent(QEvent *e) override {
    if (e->type() == QEvent::WindowStateChange)
      emitEvent(isMinimized() ? riox::Pause : riox::Resume);
  }
  void focusInEvent(QFocusEvent *) override {
    if (link)
      focused();
  }
  void focusOutEvent(QFocusEvent *) override {
    if (link)
      link->sync->focus(false);
    preedit.clear();
    QWidget::update();
    QGuiApplication::inputMethod()->reset();
    emitEvent(riox::Release);
  }
  void mouseMoveEvent(QMouseEvent *e) override {
    pointer(e->position(), riox::Move);
  }
  void mousePressEvent(QMouseEvent *e) override {
    cursor = e->position().toPoint();
    QGuiApplication::inputMethod()->update(Qt::ImCursorRectangle);
    pointer(e->position(), riox::Down, button(e->button()));
  }
  void mouseReleaseEvent(QMouseEvent *e) override {
    pointer(e->position(), riox::Up, button(e->button()));
  }
  void mouseDoubleClickEvent(QMouseEvent *e) override { mousePressEvent(e); }
  void wheelEvent(QWheelEvent *e) override {
    pointer(e->position(), riox::Scroll, e->angleDelta().y());
  }
  bool event(QEvent *e) override {
    if (e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease) {
      auto k = static_cast<QKeyEvent *>(e);
      if (!preedit.isEmpty())
        return true;
      int v = virtualKey(k->key());
      if (s.text && !v && !k->text().isEmpty() && e->type() == QEvent::KeyPress)
        for (auto cp : k->text().toUcs4())
          commit(cp);
      if (v)
        emitEvent(e->type() == QEvent::KeyPress ? riox::KeyDown : riox::KeyUp,
                  0, 0, v);
      return true;
    }
    return QWidget::event(e);
  }
};
} // namespace

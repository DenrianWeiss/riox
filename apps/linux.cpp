#include "notifications/linux.hpp"
#include "network.hpp"
#include "pairing.hpp"
#include "sync_controls.hpp"
#include <QtConcurrent>
#include <QtNetwork>
#include "linux_view.hpp"
#include "linux_browser.hpp"
#include "linux_share.hpp"
using namespace ui;
namespace {
constexpr int Role = Qt::UserRole;
QString str(const std::string &s) { return QString::fromStdString(s); }
void present(QWidget *w) {
  if (w->isMinimized())
    w->showNormal();
  else
    w->show();
  w->raise();
  w->activateWindow();
}
QPushButton *button(QString name, QString text,
                    QStyle::StandardPixmap fallback = QStyle::SP_FileIcon) {
  auto b = new QPushButton(icon(name, fallback), text);
  b->setProperty("themeIcon", name);
  b->setProperty("fallback", int(fallback));
  b->setMinimumHeight(34);
  if (text.isEmpty())
    b->setFixedWidth(36);
  return b;
}
void grid(QListWidget *view, bool list, QSize cell, QSize image) {
  view->setViewMode(list ? QListView::ListMode : QListView::IconMode);
  view->setResizeMode(QListView::Adjust);
  view->setMovement(QListView::Static);
  view->setGridSize(list ? QSize() : cell);
  view->setIconSize(list ? QSize(36, 36) : image);
  view->setSpacing(list ? 4 : 0);
  view->setFrameShape(QFrame::NoFrame);
  view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
}
QString category(QString text) {
  text = text.toLower();
  for (auto pair : QList<QPair<QString, QString>>{
           {"开发", "code|studio|konsole|terminal|kate|vim|idea|终端|开发"},
           {"网络", "browser|chrome|firefox|edge|mail|telegram|浏览器|邮件"},
           {"影音与图形",
            "vlc|music|krita|gimp|gwenview|photo|video|图像|音乐|视频"},
           {"办公", "office|word|excel|writer|calc|文档|表格"}})
    if (text.contains(QRegularExpression(pair.second)))
      return pair.first;
  return "其他";
}
QIcon appIcon(QString id, QIcon mark, QIcon fallback = {}) {
  if (id.endsWith(".desktop"))
    id.chop(8);
  if (fallback.isNull() && !id.contains('/') && !id.contains('\\')) {
    auto simple = id.section('.', -1).toLower();
    fallback = QIcon::fromTheme(id, QIcon::fromTheme(simple, fallback));
  }
  if (fallback.isNull())
    fallback = QIcon(fallbackPixmap());
  if (mark.isNull())
    return fallback;
  QPixmap pix(128, 128);
  pix.setDevicePixelRatio(2);
  pix.fill(Qt::transparent);
  QPainter p(&pix);
  fallback.paint(&p, 2, 2, 54, 54);
  p.setRenderHint(QPainter::Antialiasing);
  p.setBrush(QApplication::palette().highlight());
  p.setPen(QApplication::palette().base().color());
  p.drawRoundedRect(38, 38, 25, 25, 6, 6);
  mark.paint(&p, 41, 41, 19, 19);
  p.end();
  return QIcon(pix);
}
class Launcher : public QMainWindow {
  QSettings settings{"cirnobox", "riox"};
  Config prefs = settings.value("config").toMap();
  bool checkedSharing = false;
  QPushButton *clipButton =
      button("edit-paste", "", QStyle::SP_FileDialogContentsView);
  QPushButton *restoreButton = new QPushButton("全部恢复");
  QPushButton *audioButton =
      button("audio-volume-high", "", QStyle::SP_MediaVolume);
  QPushButton *privacyButton = new QPushButton("隐私屏");
  QPushButton *output = new QPushButton("完整虚拟屏");
  Themes themes;
  QTimer repaintIcons;
  Devices names;
  QSet<QString> online, manual;
  std::map<QString, std::unique_ptr<riox::Group>> groups;
  QString selected, service = "正在检查…";
  QListWidget *devices = new QListWidget, *apps = new QListWidget,
              *windows = new QListWidget;
  QLabel *title = label("选择设备", 6), *state = label(""),
         *count = label("已打开的窗口", 2), *status = label(""),
         *total = label(""), *empty = note("");
  QPushButton *fusion = new QPushButton,
              *share = button("network-share", "共享本机"),
              *browse =
                  button("folder-open", "浏览目录", QStyle::SP_DirOpenIcon);
  QLineEdit *search = new QLineEdit;
  QTabBar *tabs = new QTabBar;
  QComboBox *categories =
      combo({"所有分类", "开发", "网络", "影音与图形", "办公", "其他"});
  QWidget *side = new QWidget, *body = new QWidget;
  QSystemTrayIcon tray{qApp->windowIcon(), this};
  QMenu trayMenu;
  QShortcut *shortcut = new QShortcut(this);
  Sharing sharing;
  QPointer<Settings> dialog;
  bool busy = false, quitting = false, pendingRunner = false;
  QPointer<QTimer> resultsChanged;
  int ticket = 0;
  QElapsedTimer previewClock;
  QMap<riox::Id, QPair<qint64, QPixmap>> previews;
  QStackedWidget *content = new QStackedWidget;
  void showApps() {
    content->setCurrentIndex(0);
    if (auto b = content->widget(1)) {
      content->removeWidget(b);
      b->deleteLater();
    }
  }
  QVariant value(QString key, QVariant fallback = {},
                 QString device = {}) const {
    return pref(prefs, device, key, fallback);
  }
  QString badgePath() const {
    return QCoreApplication::applicationDirPath() + "/badges/";
  }
  QIcon badge(const QString &id) {
    QPixmap pix;
    if (!pix.loadFromData(settings.value("badge/" + id).toByteArray()))
      pix.load(badgePath() + "device-desktop.png");
    return QIcon(pix);
  }
  void updateBadge(QString key, const QPixmap &image) {
    if (key.isEmpty())
      return;
    if (image.isNull())
      settings.remove("badge/" + key);
    else {
      QByteArray data;
      QBuffer buf(&data);
      buf.open(QIODevice::WriteOnly);
      image.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation)
          .save(&buf, "PNG");
      settings.setValue("badge/" + key, data);
    }
    configure(key);
    sidebar();
    if (key == selected)
      icons();
  }
  void pickBadge(QString key) {
    if (key.isEmpty())
      return;
    QMenu menu;
    QDir dir(badgePath());
    for (auto file : dir.entryList({"*.png"}, QDir::Files)) {
      auto path = dir.filePath(file);
      menu.addAction(QIcon(path), file.chopped(4), this,
                     [this, key, path] { updateBadge(key, QPixmap(path)); });
    }
    menu.addAction("选择图片…", this, [this, key] {
      auto path = QFileDialog::getOpenFileName(this, "设备标志", {},
                                               "Images (*.png *.jpg *.jpeg)");
      if (path.isEmpty())
        return;
      QImageReader reader(path);
      reader.setScaledSize(QSize(96, 96));
      auto pix = QPixmap::fromImage(reader.read());
      if (!pix.isNull())
        updateBadge(key, pix);
    });
    menu.addAction("恢复默认", this, [this, key] { updateBadge(key, {}); });
    menu.exec(QCursor::pos());
  }
  QIcon mark(QString key) {
    return value("mark", true, key).toBool() ? badge(key) : QIcon();
  }
  void icons() {
    auto image = mark(selected);
    for (int i = 0; i < apps->count(); i++) {
      auto a = apps->item(i);
      a->setIcon(appIcon(a->data(Role).toString(), image,
                         a->data(Role + 2).value<QIcon>()));
    }
  }
  void configure(QString key) {
    if (!groups.count(key))
      return;
    auto &g = *groups.at(key);
    auto link = g.link;
    riox::SyncControls::load(*link->sync, [this, key](std::string k, int v) {
      auto name = str(riox::SyncControls::key(key.toStdString(), k));
      return prefs.value(name, v).toInt();
    });
    int codec = value("codec", 0, key).toInt();
    link->codecMask = codec == 1 ? 1 : codec == 2 ? 3 : 7;
    link->intervalMs =
        QList<int>{20, 34, 50, 100}.value(value("fps", 0, key).toInt(), 20);
    link->retry = value("retry", true, key).toBool();
    bool only = value("only", false, key).toBool();
    if (only && !link->receiveOnly)
      for (auto &entry : g.views)
        entry.second->emitEvent(riox::Release);
    link->receiveOnly = only;
    for (auto &entry : g.views) {
      auto &view = static_cast<QtView &>(*entry.second);
      options(key, view);
      view.setBadge(mark(key));
    }
  }
  void options(QString key, QtView &v) {
    v.syncSize = value("resize", true, key).toBool();
    v.ime = value("ime", true, key).toBool();
    v.setAttribute(Qt::WA_InputMethodEnabled, v.ime);
  }
  void join(QString key) {
    if (key.isEmpty() || groups.count(key))
      return;
    groups[key] = std::make_unique<riox::Group>(
        key.toStdString(), names.value(key, key).toStdString());
    configure(key);
  }
  void automatic() {
    for (auto key : online)
      if (!manual.contains(key) && value("auto", false, key).toBool())
        join(key);
  }
  void sidebar() {
    QSignalBlocker guard(devices);
    auto scroll = devices->verticalScrollBar()->value();
    devices->clear();
    int totalViews = 0;
    for (bool active : {true, false}) {
      auto h = new QListWidgetItem(active ? "融合中" : "其他设备", devices);
      h->setFlags(Qt::NoItemFlags);

      h->setSizeHint({180, 36});
      for (auto key : names.keys()) {
        if (bool(groups.count(key)) != active)
          continue;
        QString info = online.contains(key) ? "在线" : "离线";
        if (active) {
          int n = groups.at(key)->views.size();
          totalViews += n;
          info = QString("%1 个窗口").arg(n);
        }
        auto item =
            new QListWidgetItem(badge(key), names[key] + "\n" + info, devices);
        item->setSizeHint({180, 58});
        item->setData(Role, key);
        item->setToolTip(key);
        if (key == selected)
          devices->setCurrentItem(item);
      }
    }
    devices->verticalScrollBar()->setValue(scroll);
    total->setText(QString("已融合 %1 台设备，共 %2 个窗口")
                       .arg(groups.size())
                       .arg(totalViews));
  }
  void selectDevice(QString key) {
    showApps();
    selected = key;
    if (!key.isEmpty())
      settings.setValue("lastDevice", key);
    previews.clear();
    windows->clear();
    apps->clear();
    search->clear();
    categories->setCurrentIndex(0);
    tabs->setCurrentIndex(value("tab", 1).toInt());
    load();
    updateState();
  }
  bool refreshAfterPair = false;
  void refresh(bool force = false) {
    if (busy)
      return;
    busy = true;
    struct Found {
      Devices list;
      QSet<QString> online;
      QString error;
    };
    auto w = new QFutureWatcher<Found>(this);
    connect(w, &QFutureWatcher<Found>::finished, this, [this, w, force] {
      busy = false;
      auto result = w->result();
      w->deleteLater();
      if (refreshAfterPair) {
        refreshAfterPair = false;
        refresh(true);
        return;
      }
      if (pendingRunner) {
        pendingRunner = false;
        QTimer::singleShot(0, this, &Launcher::runner);
      }
      service = result.error.isEmpty() ? "已连接" : "未连接";
      status->setText("设备网络  " + service);
      if (dialog)
        dialog->serviceState(service);
      if (!result.error.isEmpty()) {
        if (names.isEmpty())
          state->setText("暂时无法连接，请稍后刷新");
        return;
      }
      auto was = online;
      online = result.online;
      names = result.list;
      riox::Items members;
      for (auto key : names.keys())
        members[key.toStdString()] = names[key].toStdString();
      notices::engine().membership(members);
      if (!checkedSharing) {
        checkedSharing = true;
        auto saved = prefs.value("activeSharePeers").toStringList();
        QSet<QString> peers;
        for (const auto &id : saved)
          if (names.contains(id) && prefs.contains("trust/" + id))
            peers.insert(id);
        if (!saved.isEmpty() && sharing.active.isEmpty()) {
          auto next = prefs;
          next["share"] = !peers.isEmpty();
          apply(next, peers);
        }
      }
      for (const auto &id : std::as_const(sharing.active))
        if (!names.contains(id)) {
          sharing.stop();
          stopShare("已授权设备被移除，已停止共享。");
          break;
        }
      for (auto it = groups.begin(); it != groups.end();)
        if (!names.contains(it->first))
          it = groups.erase(it);
        else
          ++it;
      automatic();
      if (!names.contains(selected)) {
        auto key = names.isEmpty() ? QString() : names.firstKey();
        for (auto id : names.keys())
          if (online.contains(id)) {
            key = id;
            break;
          }
        auto last = settings.value("lastDevice").toString();
        selectDevice(online.contains(last) ? last : key);
      } else if (force || was.contains(selected) != online.contains(selected))
        load();
      sidebar();
      updateState();
    });
    w->setFuture(QtConcurrent::run([] {
      Found f;
      try {
        std::set<std::string> live;
        for (auto &[id, name] : riox::networkDevices(QCoreApplication::applicationDirPath().toStdString(), &live))
          f.list[str(id)] = name.empty() ? str(id).left(12) : str(name);
        for (auto &v : live)
          f.online.insert(str(v));
      } catch (const std::exception &e) {
        f.error = QString::fromUtf8(e.what());
      }
      return f;
    }));
  }
  QStringList stored(QString key) {
    return settings.value(key + "/" + selected).toStringList();
  }
  void filter() {
    auto list = stored(tabs->currentIndex() == 0 ? "favorites" : "recent");
    int visible = 0;
    for (int i = 0; i < apps->count(); ++i) {
      auto item = apps->item(i);
      QString id = item->data(Role).toString();
      bool show =
          (!search->text().isEmpty() ||
           ((tabs->currentIndex() == 1 || tabs->currentIndex() == 3)
                ? (tabs->currentIndex() == 3) == item->data(Role + 3).toBool()
                : list.contains(id))) &&
          (!categories->currentIndex() ||
           item->data(Role + 1).toString() == categories->currentText()) &&
          (item->text() + " " + id)
              .contains(search->text(), Qt::CaseInsensitive);
      item->setHidden(!show);
      if (show)
        ++visible;
    }
    if (apps->count())
      empty->setText(visible ? ""
                     : tabs->currentIndex() == 0 && list.isEmpty()
                         ? "右键点击应用即可收藏"
                         : "没有匹配的应用");
    empty->setVisible(!empty->text().isEmpty());
  }
  void load() {
    int request = ++ticket;
    apps->clear();
    empty->show();
    if (!online.contains(selected)) {
      empty->setText(selected.isEmpty() ? "请选择一台在线设备" : "设备离线");
      return;
    }
    empty->setText("正在获取远程应用…");
    using Reply = std::pair<riox::Items, QString>;
    auto w = new QFutureWatcher<Reply>(this);
    connect(w, &QFutureWatcher<Reply>::finished, this, [this, w, request] {
      auto result = w->result();
      w->deleteLater();
      if (request != ticket)
        return;
      empty->setText(result.second.isEmpty()
                         ? "没有已发布的应用"
                         : "无法获取应用，请检查远程启动权限  " +
                               result.second);
      for (auto &[id, name] : result.first) {
        auto item = new QListWidgetItem(str(name), apps);
        item->setData(Role, str(id));
        item->setData(Role + 1, category(str(name) + " " + str(id)));
        item->setData(Role + 3, riox::systemTool(id, name));
        item->setToolTip(str(id).toHtmlEscaped());
      }
      icons();
      if (!result.first.empty()) {
        auto loader = new QFutureWatcher<riox::IconSet>(this);
        connect(loader, &QFutureWatcher<riox::IconSet>::finished, this,
                [this, loader, request] {
          auto tiles = loader->result();
          loader->deleteLater();
          if (!tiles || request != ticket)
            return;
          for (int i = 0; i < apps->count(); ++i) {
            auto item = apps->item(i);
            auto it = tiles->find(item->data(Role).toString().toStdString());
            if (it == tiles->end()) continue;
            constexpr int side = riox::artworkSide;
            QImage im(reinterpret_cast<const uchar *>(it->second.data()),
                      side, side, side * 4, QImage::Format_ARGB32_Premultiplied);
            item->setData(Role + 2, QIcon(QPixmap::fromImage(im.copy())));
          }
          icons();
        });
        loader->setFuture(QtConcurrent::run(
            [peer = selected.toStdString(), list = std::move(result.first)] {
              try { return riox::cachedIcons(peer, list); }
              catch (...) { return riox::IconSet{}; }
            }));
      }
      if (resultsChanged)
        resultsChanged->start(0);
      sortApps();
      filter();
    });
    w->setFuture(QtConcurrent::run([key = selected.toStdString()]() -> Reply {
      try {
        return {riox::remoteApps(key), {}};
      } catch (const std::exception &e) {
        return {{}, QString::fromUtf8(e.what())};
      }
    }));
  }
  void sortApps() {
    apps->sortItems();
    if (tabs->currentIndex() != 2)
      return;
    auto recent = stored("recent");
    for (auto i = recent.crbegin(); i != recent.crend(); ++i)
      for (int n = 0; n < apps->count(); ++n)
        if (apps->item(n)->data(Role) == *i) {
          apps->insertItem(0, apps->takeItem(n));
          break;
        }
  }
  void launch(QString id) {
    auto key = selected;
    if (key.isEmpty() || id.isEmpty())
      return;
    auto w = new QFutureWatcher<QString>(this);
    connect(w, &QFutureWatcher<QString>::finished, this, [this, w, key, id] {
      auto error = w->result();
      w->deleteLater();
      if (!error.isEmpty()) {
        QMessageBox::warning(this, "远程启动失败", error);
        return;
      }
      auto path = "recent/" + key;
      auto recent = settings.value(path).toStringList();
      recent.removeAll(id);
      recent.prepend(id);
      settings.setValue(path, recent.mid(0, 24));
      if (key == selected) {
        sortApps();
        filter();
      }
      statusBar()->showMessage("已请求远端启动", 3500);
    });
    w->setFuture(QtConcurrent::run([key, id]() -> QString {
      try {
        riox::launch(key.toStdString(), id.toStdString());
        return {};
      } catch (const std::exception &e) {
        return QString::fromUtf8(e.what());
      }
    }));
  }
  void updateState() {
    bool active = groups.count(selected), live = online.contains(selected);
    for (auto b : {clipButton, audioButton})
      b->setVisible(active);
    auto privacy = active ? groups.at(selected)->link->privacyStatus() : 0u;
    privacyButton->setVisible(privacy != 0);
    privacyButton->setEnabled(privacy == 1 || privacy == 2);
    privacyButton->setText(privacy == 2 ? "关闭隐私屏" : privacy == 1 ? "开启隐私屏" : "隐私屏已停");
    output->setVisible(active && groups.at(selected)->link->outputAvailable);
    output->setText(active && groups.at(selected)->link->wantOutput
                        ? "窗口融合"
                        : "完整虚拟屏");
    fusion->setText(active ? "断开融合" : "融合");
    fusion->setEnabled(active || live);
    browse->setEnabled(live);
    title->setText(names.value(selected, "选择设备"));
    if (!active)
      state->setText(selected.isEmpty() ? "点击“添加设备”与另一台电脑配对"
                     : live             ? "在线，尚未融合"
                                        : "设备离线");
    else {
      auto &g = *groups.at(selected);
      bool control = false;
      for (auto &v : g.views)
        control |= v.second->s.control;
      state->setText(!g.lastError.empty() ? str(g.lastError)
                     : g.views.empty()    ? "等待共享窗口"
                     : control            ? "已融合，可控制"
                                          : "已融合，仅查看");
    }
  }
  void preview() {
    if (!isVisible() || isMinimized())
      return;
    updateState();
    auto active = groups.count(selected);
    auto n = active ? groups.at(selected)->views.size() : 0;
    restoreButton->setVisible(active && groups.at(selected)->hasSeparated());
    count->setText(QString("已打开的窗口  %1").arg(n));
    if (!n) {
      windows->clear();
      previews.clear();
      return;
    }
    auto &views = groups.at(selected)->views;
    for (int i = windows->count() - 1; i >= 0; --i) {
      auto id = windows->item(i)->data(Role).toULongLong();
      if (!views.count(id)) {
        delete windows->takeItem(i);
        previews.remove(id);
      }
    }
    int row = 0;
    for (auto &[id, v] : views) {
      auto item = windows->item(row);
      if (!item || item->data(Role).toULongLong() != id) {
        item = new QListWidgetItem;
        item->setData(Role, qulonglong(id));
        windows->insertItem(row, item);
      }
      row++;
      auto text =
          str(v->s.window.title.empty() ? v->s.window.app : v->s.window.title);
      if (v->separated) text.prepend("已分离，双击恢复  ");
      item->setText(
          windows->viewMode() == QListView::ListMode
              ? text
              : windows->fontMetrics().elidedText(text, Qt::ElideMiddle, 202));
      item->setToolTip(text.toHtmlEscaped());
      auto &cache = previews[id];
      auto now = previewClock.elapsed();
      if (v->s.pixels &&
          (cache.second.isNull() || now - cache.first >= 10000)) {
        auto &im = *v->s.pixels;
        auto image =
            QImage(im.bgra.data(), im.w, im.h, im.w * 4, QImage::Format_RGB32);
        cache = {now,
                 QPixmap::fromImage(image.scaled(424, 240, Qt::KeepAspectRatio,
                                                 Qt::SmoothTransformation))};
        const auto app = static_cast<QtView *>(v.get())->windowIcon();
        if (!app.isNull()) {
          QPainter overlay(&cache.second);
          const int size =
              qMin(48, qMin(cache.second.width(), cache.second.height()) / 3);
          app.paint(&overlay, 6, cache.second.height() - size - 6, size, size);
        }
        item->setIcon(QIcon(cache.second));
      }
    }
  }
  void tick() {
    bool changed = false;
    for (auto it = groups.begin(); it != groups.end();) {
      auto &g = *it->second;
      auto before = g.views.size();
      g.tick([this, key = it->first] {
        auto v = std::make_unique<QtView>(mark(key));
        options(key, *v);
        return v;
      });
      changed |= before != g.views.size();
      if (!g.link->retry && !g.lastError.empty()) {
        manual.insert(it->first);
        statusBar()->showMessage(str(g.lastError), 5000);
        it = groups.erase(it);
        changed = true;
      } else
        ++it;
    }
    if (changed) {
      sidebar();
      preview();
    }
  }
  void viewMode(bool list) {
    grid(windows, list, {232, 166}, {212, 120});
    previews.clear();
    preview();
  }
  void refreshThemeIcons() {
    for (auto b : findChildren<QPushButton *>()) {
      auto name = b->property("themeIcon").toString();
      if (!name.isEmpty())
        b->setIcon(icon(name, static_cast<QStyle::StandardPixmap>(
                                  b->property("fallback").toInt())));
    }
    if (dialog)
      dialog->refreshIcons();
    for (auto &group : groups)
      for (auto &view : group.second->views)
        if (!view.second->hasSourceIcon) view.second->refreshIcon();
    icons();
  }
  void changeEvent(QEvent *event) override {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::PaletteChange ||
        event->type() == QEvent::StyleChange ||
        event->type() == QEvent::ThemeChange)
      repaintIcons.start(0);
  }
  void stopShare(QString message) {
    prefs["share"] = false;
    prefs.remove("activeSharePeers");
    settings.setValue("config", prefs);
    share->setText("共享本机  已关闭");
    statusBar()->showMessage(message, 10000);
    if (dialog)
      dialog->reject();
  }
  bool apply(Config next, QSet<QString> active = {}) {
    Config policy = next;
    if (!active.isEmpty())
      for (auto k : policy.keys())
        if (k.startsWith("trust/") && !active.contains(k.mid(6)))
          policy.remove(k);
    if (!active.isEmpty()) {
      bool usesGlobal = false;
      for (auto key : active)
        usesGlobal |= policy.value("trust/" + key).toInt() == 1;
      if (!usesGlobal) policy["launch"] = false;
    }
    SharePlan plan(policy);
    if (!plan.error.isEmpty()) {
      QMessageBox::warning(this, "共享与隐私", plan.error);
      return false;
    }
    if (sharing.endsVirtual(plan) &&
        QMessageBox::question(
            this, "结束独立会话",
            "应用此更改会结束当前虚拟会话，未保存的工作可能丢失。继续吗？",
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No) != QMessageBox::Yes)
      return false;
    if (next.contains("login") &&
        next["login"].toBool() != QFile::exists(autostartPath()) &&
        !login(next["login"].toBool())) {
      QMessageBox::warning(this, "常规", "无法更新自动启动配置");
      return false;
    }
    if (!sharing.start(plan)) {
      stopShare("无法启动 rioxd");
      QMessageBox::warning(this, "共享失败", "请检查 Riox 同目录下的 rioxd。");
      return false;
    }
    share->setText(plan.desktop.isEmpty() ? "共享本机  已关闭"
                                          : "共享本机  已开启");
    prefs = next;
    if (checkedSharing) {
      prefs["activeSharePeers"] = QStringList(sharing.active.values());
      settings.setValue("config", prefs);
      settings.sync();
    }
    themes.apply(prefs);
    shortcut->setKey(QKeySequence(value("keys", "Ctrl+Alt+Space").toString()));
    viewMode(value("list").toBool());
    tabs->setCurrentIndex(value("tab", 1).toInt());
    for (auto &it : groups)
      configure(it.first);
    automatic();
    sidebar();
    repaintIcons.stop();
    refreshThemeIcons();
    return true;
  }
  void settingsPage(int page, QString key = {}) {
    if (dialog) {
      present(dialog);
      return;
    }
    auto before=notices::engine().prefs, pending=before;
    Settings d(
        this, prefs, names, key, service, page,
        [this,&before,&pending](auto c) {
          // Unrelated preference changes must not expand a scoped pairing.
          QSet<QString> active;
          if (c.value("share").toBool() && !sharing.active.isEmpty()) {
            active = sharing.active;
            for (const auto &k : c.keys())
              if (k.startsWith("trust/") && prefs.value(k) != c.value(k))
                active.insert(k.mid(6));
          }
          checkedSharing = true;
          if(!apply(c,active))return false;
          notices::applyOptions(pending,before);
          before=pending;
          return true;
        }, [this] { refresh(true); },
        [this](auto id) { return badge(id); },
        [this](auto id) { pickBadge(id); }, notices::appSettings,
        [&pending](QFormLayout *form,Config &draft,std::function<void()> refresh) {
          notices::options(form,pending);
          auto wizard = new QPushButton("重新设置…");
          form->addRow("设置向导",wizard);
          connect(wizard,&QPushButton::clicked,wizard,[wizard,&pending,&draft,refresh]{
            if(notices::wizard(wizard,&draft,&pending))refresh();
          });
        });
    dialog = &d;
    d.exec();
  }
  void quit() {
    if (quitting)
      return;
    bool activeSession = value("share").toBool() && value("virtual").toBool();
    if ((activeSession || value("confirm", true).toBool()) &&
        (!groups.empty() || value("share").toBool()) &&
        QMessageBox::question(
            this, "退出 Riox",
            activeSession
                ? "退出将结束独立虚拟会话，未保存的工作可能丢失。继续吗？"
                : "退出将断开融合并停止本机共享。要继续吗？",
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No) != QMessageBox::Yes)
      return;
    quitting = true;
    sharing.stop();
    groups.clear();
    qApp->quit();
  }
  void closeEvent(QCloseEvent *e) override {
    e->ignore();
    if (value("background", true).toBool())
      hide();
    else
      quit();
  }
#include "linux_pair.hpp"
  void buildSidebar(QHBoxLayout *layout) {
    layout->addWidget(side);
    side->setFixedWidth(218);
    auto left = new QVBoxLayout(side);
    left->setContentsMargins(12, 18, 12, 12);
    auto local = label(QSysInfo::machineHostName(), 4);
    local->setWordWrap(true);
    left->addWidget(local);
    auto sub = new QHBoxLayout;
    sub->addWidget(note("本机"), 1);
    auto reload = button("view-refresh", "", QStyle::SP_BrowserReload);
    reload->setToolTip("重新发现设备");
    auto add = new QPushButton("添加设备");
    connect(add, &QPushButton::clicked, this, &Launcher::addDevice);
    sub->addWidget(add);
    sub->addWidget(reload);
    left->addLayout(sub);
    connect(reload, &QPushButton::clicked, this, [this] { refresh(true); });
    devices->setFrameShape(QFrame::NoFrame);
    devices->setBackgroundRole(QPalette::Window);
    devices->setSpacing(2);
    devices->setIconSize({30, 30});
    devices->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    left->addWidget(devices, 1);
    connect(devices, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem *item) {
              if (item && !item->data(Role).toString().isEmpty())
                selectDevice(item->data(Role).toString());
            });
    auto config =
        button("preferences-system", "设置", QStyle::SP_FileDialogDetailedView);
    left->addWidget(share);
    left->addWidget(config);
    connect(config, &QPushButton::clicked, this, [this] { settingsPage(0); });
    connect(share, &QPushButton::clicked, this, [this] { settingsPage(4); });
  }
  void buildHeader(QVBoxLayout *right) {
    auto head = new QHBoxLayout;
    right->addLayout(head);
    auto collapse = button("sidebar-show", "", QStyle::SP_ArrowLeft);
    collapse->setToolTip("显示或隐藏设备栏");
    connect(collapse, &QPushButton::clicked, this, [this, collapse] {
      side->setVisible(side->isHidden());
      collapse->setProperty(
          "fallback",
          int(side->isHidden() ? QStyle::SP_ArrowRight : QStyle::SP_ArrowLeft));
      collapse->setIcon(icon("sidebar-show", side->isHidden()
                                                 ? QStyle::SP_ArrowRight
                                                 : QStyle::SP_ArrowLeft));
    });
    head->addWidget(collapse);
    auto name = new QVBoxLayout;
    name->addWidget(title);
    name->addWidget(state);
    head->addLayout(name, 1);
    auto info =
        button("document-properties", "", QStyle::SP_MessageBoxInformation);
    info->setToolTip("设备设置");
    connect(info, &QPushButton::clicked, this,
            [this] { settingsPage(2, selected); });
    auto bell=button("preferences-desktop-notification","",QStyle::SP_MessageBoxInformation);
    bell->setToolTip("通知历史");
    connect(bell,&QPushButton::clicked,this,[this]{notices::history(this);});
    head->addWidget(bell);
    head->addWidget(info);
    auto quick = button("system-run", "启动应用", QStyle::SP_MediaPlay);
    head->addWidget(quick);
    connect(quick, &QPushButton::clicked, this, &Launcher::runner);
    fusion->setMinimumHeight(34);
    head->addWidget(fusion);
    connect(fusion, &QPushButton::clicked, this, [this] {
      if (groups.erase(selected))
        manual.insert(selected);
      else {
        manual.remove(selected);
        join(selected);
      }
      sidebar();
      preview();
    });
  }
  void buildContent(QVBoxLayout *right) {
    auto home = new QWidget;
    content->addWidget(home);
    right->addWidget(content, 1);
    right = new QVBoxLayout(home);
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(12);
    auto row = new QHBoxLayout;
    right->addLayout(row);
    row->addWidget(count, 1);
    row->addWidget(restoreButton);
    restoreButton->hide();
    connect(restoreButton, &QPushButton::clicked, this, [this] {
      if (groups.count(selected)) groups.at(selected)->restoreAll();
      preview();
    });
    row->addWidget(note("每 10 秒更新"));
    for (auto b : {clipButton, audioButton}) {
      bool sound = b == audioButton;
      b->setToolTip(sound ? "音频设置" : "剪贴板设置与历史记录");
      row->addWidget(b);
      connect(b, &QPushButton::clicked, this, [this, b, sound] {
        if (!groups.count(selected))
          return;
        auto cfg = groups.at(selected)->link->sync;
        auto save = [this, key = selected.toStdString()](std::string k, int v) {
          prefs[str(riox::SyncControls::key(key, k))] = v;
          settings.setValue("config", prefs);
        };
        riox::SyncControls panel(cfg, sound, save);
        QMenu menu;
        if (sound) {
          auto volume = new QSlider(Qt::Horizontal);
          volume->setRange(0, 100);
          volume->setValue(cfg->volume);
          volume->setMinimumWidth(180);
          auto action = new QWidgetAction(&menu);
          action->setDefaultWidget(volume);
          menu.addAction(action);
          connect(volume, &QSlider::valueChanged, volume, [cfg, save](int n) {
            cfg->volume = n;
            save("volume", n);
          });
        }
        for (auto &[title, act] : panel.items)
          menu.addAction(str(title).replace("&", "&&"), act);
        menu.exec(b->mapToGlobal(QPoint(0, b->height())));
      });
    }
    row->addWidget(privacyButton);
    privacyButton->setToolTip("遮住对方所有屏幕并暂停对方本机键鼠，现场连按三次 Esc 可退出");
    connect(privacyButton, &QPushButton::clicked, this, [this] {
      if (!groups.count(selected)) return;
      auto link = groups.at(selected)->link;
      auto state = link->privacyStatus();
      if (state == 1 || state == 2) link->privacyRequest = state == 2 ? 1 : 2;
    });
    row->addWidget(output);
    connect(output, &QPushButton::clicked, this, [this] {
      if (groups.count(selected)) {
        auto link = groups.at(selected)->link;
        if (link->outputAvailable)
          link->wantOutput = !link->wantOutput;
      }
    });
    for (bool list : {false, true}) {
      auto b = button(list ? "view-list-details" : "view-grid", "",
                      list ? QStyle::SP_FileDialogDetailedView
                           : QStyle::SP_FileDialogListView);
      b->setToolTip(list ? "列表" : "缩略图");
      row->addWidget(b);
      connect(b, &QPushButton::clicked, this, [this, list] { viewMode(list); });
    }
    windows->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(windows, &QWidget::customContextMenuRequested, this,
            [this](QPoint pos) {
              auto item = windows->itemAt(pos);
              if (!item)
                return;
              auto id = item->data(Role).toULongLong();
              auto key = selected;
              QMenu menu;
              if (!groups.count(key) || !groups.at(key)->views.count(id)) return;
              bool parked = groups.at(key)->views.at(id)->separated;
              auto detach = menu.addAction(parked ? "恢复窗口" : "分离窗口");
              if (menu.exec(windows->viewport()->mapToGlobal(pos)) == detach &&
                  groups.count(key)) {
                auto &views = groups.at(key)->views;
                if (views.count(id)) {
                  if (parked) views.at(id)->restore();
                  else views.at(id)->emitEvent(riox::Detach);
                  preview();
                }
              }
            });
    right->addWidget(windows, 4);
    windows->setMinimumHeight(100);
    buildApps(right);
    connect(windows, &QListWidget::itemActivated, this, [this](auto item) {
      if (!groups.count(selected))
        return;
      auto &views = groups.at(selected)->views;
      auto it = views.find(item->data(Role).toULongLong());
      if (it != views.end()) {
        it->second->restore();
        present(static_cast<QtView *>(it->second.get()));
        preview();
      }
    });
  }
  void buildApps(QVBoxLayout *right) {
    auto row = new QHBoxLayout;
    right->addLayout(row);
    row->addWidget(label("远程应用", 2), 1);
    search->setPlaceholderText("搜索应用    Ctrl+F");
    search->setClearButtonEnabled(true);
    search->setMinimumWidth(215);
    row->addWidget(search);
    row->addWidget(browse);
    connect(new QShortcut(QKeySequence::Find, this), &QShortcut::activated,
            search, [this] {
              search->setFocus();
              search->selectAll();
            });
    connect(browse, &QPushButton::clicked, this, [this] {
      auto b = new ProgramBrowser(this, selected.toStdString(),
                                  names.value(selected));
      b->done = [this] { showApps(); };
      content->addWidget(b);
      content->setCurrentWidget(b);
    });
    auto tools = new QHBoxLayout;
    right->addLayout(tools);
    for (auto text : {"收藏", "应用", "最近使用", "系统工具"})
      tabs->addTab(text);
    tabs->setDrawBase(false);
    tools->addWidget(tabs);
    tools->addStretch();
    tools->addWidget(categories);
    grid(apps, false, {112, 91}, {50, 50});
    right->addWidget(empty);
    right->addWidget(apps, 3);
    connect(tabs, &QTabBar::currentChanged, this, [this] {
      sortApps();
      filter();
    });
    connect(categories, &QComboBox::currentIndexChanged, this,
            [this] { filter(); });
    connect(search, &QLineEdit::textChanged, this, [this] { filter(); });
    connect(apps, &QListWidget::itemActivated, this,
            [this](auto item) { launch(item->data(Role).toString()); });
    apps->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(apps, &QWidget::customContextMenuRequested, this,
            [this](QPoint pos) {
              auto item = apps->itemAt(pos);
              if (!item)
                return;
              auto id = item->data(Role).toString(), key = selected;
              auto fav = stored("favorites");
              bool has = fav.contains(id);
              QMenu menu;
              menu.addAction("启动", this, [this, id] { launch(id); });
              auto toggle = menu.addAction(has ? "取消收藏" : "添加到收藏");
              if (menu.exec(apps->mapToGlobal(pos)) == toggle) {
                if (has)
                  fav.removeAll(id);
                else
                  fav << id;
                settings.setValue("favorites/" + key, fav);
                filter();
              }
            });
  }

public:
  void runner() {
    if (auto modal = QApplication::activeModalWidget()) {
      present(modal);
      return;
    }
    if (selected.isEmpty() && busy) {
      pendingRunner = true;
      return;
    }
    if (selected.isEmpty()) {
      present(this);
      statusBar()->showMessage("请先选择在线设备", 3500);
      return;
    }
    QDialog d(this, Qt::Dialog | Qt::FramelessWindowHint);
    d.resize(560, 348);
    auto l = new QVBoxLayout(&d);
    auto q = new QLineEdit;
    q->setPlaceholderText("在 " + names.value(selected) + " 上搜索应用");
    q->setMinimumHeight(44);
    l->addWidget(q);
    auto results = new QListWidget;
    results->setIconSize({32, 32});
    l->addWidget(results);
    auto hint = note("回车启动    Esc 关闭");
    l->addWidget(hint);
    auto fill = [this, q, results, hint] {
      results->clear();
      for (int i = 0; i < apps->count(); i++) {
        auto item = apps->item(i);
        if ((item->text() + " " + item->data(Role).toString())
                .contains(q->text(), Qt::CaseInsensitive)) {
          auto copy = item->clone();
          results->addItem(copy);
          copy->setHidden(false);
        }
      }
      results->setCurrentRow(0);
      hint->setText(results->count() ? "回车启动    Esc 关闭"
                    : apps->count()  ? "没有匹配的应用"
                                     : empty->text());
    };
    connect(q, &QLineEdit::textChanged, &d, fill);
    resultsChanged = new QTimer(&d);
    resultsChanged->setSingleShot(true);
    connect(resultsChanged, &QTimer::timeout, &d, fill);
    connect(q, &QLineEdit::returnPressed, &d, &QDialog::accept);
    connect(results, &QListWidget::itemActivated, &d, &QDialog::accept);
    for (int step : {-1, 1})
      connect(
          new QShortcut(QKeySequence(step < 0 ? Qt::Key_Up : Qt::Key_Down), q),
          &QShortcut::activated, &d, [results, step] {
            results->setCurrentRow(qBound(0, results->currentRow() + step,
                                          qMax(0, results->count() - 1)));
          });
    fill();
    q->setFocus();
    auto key = selected;
    if (d.exec() && key == selected && results->currentItem())
      launch(results->currentItem()->data(Role).toString());
  }
  void detachRemote(const QString &id, bool all) {
    for (auto &[key, group] : groups)
      if (group->detachTask([&](const riox::View &v) {
          return static_cast<const QtView &>(v).taskId() == id;
        }, all)) break;
    preview();
  }
  void focusRemote(const QString &id) {
    for (auto &group : groups)
      for (auto &item : group.second->views) {
        auto view = static_cast<QtView *>(item.second.get());
        if (view->taskId() == id && view->isVisible()) {
          present(view);
          return;
        }
      }
  }
  Launcher() {
    notices::engine().setup();
    notices::startBus();
    notices::openPeer=[this](auto id){auto k=str(id);present(this);if(names.contains(k)){selectDevice(k);join(k);}};
    QTimer::singleShot(0,this,[this]{if(!notices::engine().prefs.setup && notices::wizard(this,&prefs))settings.setValue("config",prefs);notices::engine().start();});
    auto noticeTimer=new QTimer(this);connect(noticeTimer,&QTimer::timeout,this,[]{notices::poll();});noticeTimer->start(2000);
    setWindowTitle("Riox");
    resize(1160, 744);
    auto central = new QWidget;
    setCentralWidget(central);
    auto layout = new QHBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    buildSidebar(layout);
    layout->addWidget(body, 1);
    body->setBackgroundRole(QPalette::Base);
    body->setAutoFillBackground(true);
    auto right = new QVBoxLayout(body);
    right->setContentsMargins(24, 18, 24, 18);
    right->setSpacing(14);
    buildHeader(right);
    buildContent(right);
    statusBar()->addWidget(status, 1);
    statusBar()->addPermanentWidget(total);
    trayMenu.addAction("打开 Riox", this, [this] { present(this); });
    trayMenu.addAction("启动应用", this, &Launcher::runner);
    trayMenu.addSeparator();
    trayMenu.addAction("退出", this, &Launcher::quit);
    tray.setContextMenu(&trayMenu);
    tray.setToolTip("Riox");
    connect(&tray, &QSystemTrayIcon::activated, this, [this](auto reason) {
      if (reason == QSystemTrayIcon::Trigger)
        present(this);
    });
    if (QSystemTrayIcon::isSystemTrayAvailable())
      tray.show();
    auto exit = new QAction("退出 Riox", this);
    exit->setShortcut(QKeySequence::Quit);
    connect(exit, &QAction::triggered, this, &Launcher::quit);

    addAction(exit);
    auto menu = new QMenu(this);
    menu->addAction("设置", this, [this] { settingsPage(0); });
    menu->addAction(exit);
    auto more = new QPushButton("更多");
    more->setMenu(menu);
    more->setToolTip("更多操作");
    statusBar()->addPermanentWidget(more);
    shortcut->setContext(Qt::ApplicationShortcut);
    connect(shortcut, &QShortcut::activated, this, &Launcher::runner);
    sharing.failure = [this](QString error) { stopShare(error); };
    repaintIcons.setSingleShot(true);
    connect(&repaintIcons, &QTimer::timeout, this,
            &Launcher::refreshThemeIcons);
    previewClock.start();
    prefs.remove("share");
    prefs.remove("login");
    apply(prefs);
    refresh();
    updateState();
    auto repeat = [this](int ms, auto fn) {
      auto t = new QTimer(this);
      connect(t, &QTimer::timeout, this, fn);
      t->start(ms);
    };
    repeat(300, [this] {
      if (!QApplication::activeModalWidget() && riox::pairing::listener.incoming()) addDevice();
    });
    repeat(16, [this] { tick(); });
    repeat(400, [this] {
      for (auto &group : groups)
        for (auto &view : group.second->views)
          static_cast<QtView *>(view.second.get())->updateVisibility();
      preview();
    });
    repeat(10000, [this] { refresh(); });
  }
};
} // namespace
int main(int argc, char **argv) {
  QApplication app(argc, argv);
  if (QIcon::themeName().isEmpty())
    QIcon::setFallbackThemeName("Adwaita");
  app.setDesktopFileName("org.cirnobox.Riox");
  app.setWindowIcon(QIcon(":/assets/icon/Riox-Pair-256.png"));
  app.setQuitOnLastWindowClosed(false);
  bool quick = app.arguments().contains("--launcher");
  auto runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
  if (runtime.isEmpty()) return 1;
  const QMap<QString,QByteArray> actions = {{"--focus-remote","focus "},
      {"--detach-remote","detach "},{"--detach-all-remote","detach-all "}};
  auto action = app.arguments().value(1);
  if (actions.contains(action)) {
    // Transient desktop actions operate only on an existing
    // local view; never start a manager, connect a peer or launch an app.
    if (app.arguments().size() != 3) return 1;
    auto id = app.arguments()[2];
    auto scope = RemoteTask::workspace(id);
    if (scope.isEmpty()) return 1;
    QLocalSocket socket;
    socket.connectToServer(runtime + "/riox-" + scope);
    if (!socket.waitForConnected(1000)) return 1;
    auto message = actions.value(action) + id.toLatin1();
    if (socket.write(message) != message.size()) return 1;
    return socket.waitForBytesWritten(1000) || !socket.bytesToWrite() ? 0 : 1;
  }
  auto scope = QString::fromLatin1(QCryptographicHash::hash(
      socketPath().toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
  auto path = runtime + "/riox-" + scope;
  QLockFile lock(path + ".lock");
  if (!lock.tryLock(300)) {
    QLocalSocket socket;
    socket.connectToServer(path);
    if (!socket.waitForConnected(1000))
      return 1;
    socket.write(quick ? "launch" : "open");
    socket.waitForBytesWritten(1000);
    return 0;
  }
  QLocalServer server;
  server.setSocketOptions(QLocalServer::UserAccessOption);
  QLocalServer::removeServer(path);
  if (!server.listen(path))
    return 1;
  RemoteTask::startSession(scope);
  Launcher window;
  QObject::connect(&server, &QLocalServer::newConnection, &window, [&] {
    auto socket = server.nextPendingConnection();
    if (!socket)
      return;
    QObject::connect(socket, &QLocalSocket::disconnected, socket,
                     &QObject::deleteLater);
    auto handle = [socket, &window] {
      auto msg = socket->readAll();
      if (msg == "launch")
        QTimer::singleShot(0, &window, &Launcher::runner);
      else if (msg.startsWith("detach ") || msg.startsWith("detach-all ")) {
        auto id = QString::fromLatin1(msg.mid(msg.indexOf(' ') + 1));
        if (RemoteTask::workspace(id) == RemoteTask::scope())
          window.detachRemote(id, msg.startsWith("detach-all "));
      } else if (msg.startsWith("focus ")) {
        auto id = QString::fromLatin1(msg.mid(6));
        if (RemoteTask::workspace(id) == RemoteTask::scope()) window.focusRemote(id);
      } else if (msg == "open")
        present(&window);
    };
    if (socket->bytesAvailable())
      handle();
    else
      QObject::connect(socket, &QLocalSocket::readyRead, &window, handle);
  });
  window.show();
  if (quick)
    QTimer::singleShot(0, &window, &Launcher::runner);
  return app.exec();
}

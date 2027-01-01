#pragma once
#include "linux_theme.hpp"

namespace ui {
#include "linux_auto.hpp"
using Config = QVariantMap;
using Devices = QMap<QString, QString>;
inline const QStringList displaySizes{"1920x1080", "1280x720", "1600x900",
                                      "2560x1440", "3840x2160"};
inline bool wayland() { return !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"); }
inline QString scope(const QString &id) {
  return id.isEmpty() ? QString() : "peer/" + id + "/";
}
inline QVariant pref(const Config &c, const QString &id, QString key,
                     QVariant fallback = {}) {
  return c.value(scope(id) + key, c.value(key, fallback));
}
inline QString socketPath() {
  auto path = qEnvironmentVariable("SRVX_ENDPOINT");
  if (!path.isEmpty())
    return path;
  path = qEnvironmentVariable("XDG_RUNTIME_DIR");
  if (!path.startsWith('/'))
    path =
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
        "/srvx";
  return path + "/srvx.sock";
}
inline QLabel *label(QString text, int size = 0) {
  auto l = new QLabel;
  l->setTextFormat(Qt::PlainText);
  l->setText(text);
  if (size) {
    auto f = l->font();
    f.setBold(true);
    f.setPointSizeF(f.pointSizeF() + size);
    l->setFont(f);
  }
  return l;
}
inline QLabel *note(QString text) {
  auto l = label(text);
  l->setWordWrap(true);
  l->setForegroundRole(QPalette::PlaceholderText);
  return l;
}
inline QComboBox *combo(QStringList values, int index = 0) {
  auto b = new QComboBox;
  b->addItems(values);
  b->setCurrentIndex(index);
  return b;
}
inline QIcon icon(QString name,
                  QStyle::StandardPixmap fallback = QStyle::SP_DesktopIcon) {
  return QIcon::fromTheme(name, QApplication::style()->standardIcon(fallback));
}
inline QStringList lines(QString s) {
  QStringList result;
  for (auto line : s.split('\n'))
    if (!line.trimmed().isEmpty())
      result << line.trimmed();
  return result;
}
inline QString autostartPath() {
  return QStandardPaths::writableLocation(
             QStandardPaths::GenericConfigLocation) +
         "/autostart/org.cirnobox.Riox.desktop";
}
inline bool login(bool on) {
  QString path = autostartPath();
  if (!on)
    return !QFile::exists(path) || QFile::remove(path);
  QSaveFile out(path);
  if (!QDir().mkpath(QFileInfo(path).path()) || !out.open(QIODevice::WriteOnly))
    return false;
  QString exe = QCoreApplication::applicationFilePath();
  exe.replace("\\", "\\\\\\\\")
      .replace("%", "%%")
      .replace("\"", "\\\\\"")
      .replace("$", "\\\\$")
      .replace("`", "\\\\`");
  out.write(
      ("[Desktop "
       "Entry]\nType=Application\nName=Riox\nIcon=org.cirnobox.Riox\nExec=\"" +
       exe + "\"\n")
          .toUtf8());
  return out.commit();
}
class Settings : public QDialog {
  Config draft;
  Devices devices;
  QListWidget *nav = new QListWidget;
  QComboBox *target = new QComboBox;
  QStackedWidget *pages = new QStackedWidget;
  QPushButton *inherit = new QPushButton("恢复继承");
  QString id;
  QStringList titles{"常规", "连接",       "窗口与输入",
                     "画面", "共享与隐私", "剪贴板与音频"};
  QFormLayout *form = nullptr;
  std::function<bool(const Config &)> save;
  std::function<void()> refresh;
  std::function<QIcon(QString)> badge;
  std::function<void(QString)> choose;
  std::function<void(QWidget*)> applications;
  using NoticePage = std::function<void(QFormLayout*,Config&,std::function<void()>)>;
  NoticePage notifications;
  void section(QString title) {
    auto h = label(title, 1);
    h->setContentsMargins(0, 12, 0, 4);
    form->addRow(h);
  }
  QCheckBox *check(QString title, QString key, bool def = false) {
    auto box = new QCheckBox(title);
    box->setChecked(pref(draft, id, key, def).toBool());
    connect(box, &QCheckBox::toggled, box,
            [this, k = scope(id) + key](bool v) { draft[k] = v; });
    form->addRow(box);
    return box;
  }
  QComboBox *choice(QString title, QString key, QStringList values,
                    int def = 0) {
    auto box = combo(values, pref(draft, id, key, def).toInt());
    box->setObjectName(key);
    connect(box, &QComboBox::currentIndexChanged, box,
            [this, k = scope(id) + key](int v) { draft[k] = v; });
    form->addRow(title, box);
    return box;
  }
  void themeChoice(QString title, QString key, QStringList choices) {
    auto box = new QComboBox;
    box->setObjectName(key);
    box->addItem("跟随桌面", QString());
    for (auto &name : choices)
      box->addItem(name, name);
    box->setCurrentIndex(qMax(0, box->findData(draft.value(key).toString())));
    connect(box, &QComboBox::currentIndexChanged, box, [this, key, box] {
      if (box->currentIndex() == 0)
        draft.remove(key);
      else
        draft[key] = box->currentData();
    });
    form->addRow(title, box);
  }
  void general() {
    section("桌面集成");
    check("登录桌面时启动 Riox", "login", QFile::exists(autostartPath()));
    check("关闭管理窗口后继续在后台运行", "background", true);
    form->addRow(
        note("保留融合窗口，可从系统托盘或应用启动器重新打开管理窗口。"));
    check("退出时若仍有融合窗口，先询问我", "confirm", true);
    if (applications) {
      auto manage = new QPushButton("应用设置…");
      form->addRow("应用通知",manage);
      connect(manage,&QPushButton::clicked,this,[this]{ applications(this); });
    }
    section("外观与启动器");
    choice("配色", "theme", {"跟随桌面主题", "浅色", "深色"});
    themeChoice("Qt 控件样式", "qtStyle", QStyleFactory::keys());
    themeChoice("图标主题", "iconTheme", iconThemes());
    form->addRow(
        note("样式和图标来自本机。安装新主题后重新启动 Riox 即可选择。"));
    choice("默认窗口视图", "list", {"缩略图", "列表"});
    choice("默认应用视图", "tab", {"收藏", "全部应用", "最近使用"}, 1);
    auto keys = new QKeySequenceEdit(
        QKeySequence(draft.value("keys", "Ctrl+Alt+Space").toString()));
    connect(keys, &QKeySequenceEdit::keySequenceChanged, keys,
            [this](auto seq) { draft["keys"] = seq.toString(); });
    form->addRow("打开应用启动器", keys);
    form->addRow(
        note("快捷键在 Riox 内生效。全局快捷键可在桌面系统设置中绑定到 Riox "
             "--launcher。"));
  }
  void connection() {
    section("融合连接");
    check("设备上线时自动融合", "auto");
    check("连接中断后自动重试", "retry", true);
    form->addRow(note("手动断开后，本次运行期间不会自动连接该设备。"));
    section("设备网络");
    form->addRow("连接状态", label(service));
    auto b = new QPushButton("重新发现设备");
    connect(b, &QPushButton::clicked, b, [this] { refresh(); });
    form->addRow(b);
  }
  void input() {
    section("窗口管理");
    check("同步远端窗口大小", "resize", true);
    check("在窗口图标上显示设备角标", "mark", true);
    if (!id.isEmpty()) {
      auto b = new QPushButton(badge(id), "更换设备标志…");
      connect(b, &QPushButton::clicked, b, [this, b] {
        choose(id);
        b->setIcon(badge(id));
      });
      form->addRow("设备标志", b);
    } else
      form->addRow(note("选择具体设备后可以更换设备标志。"));
    section("键盘与鼠标");
    check("仅查看，停用远程输入", "only");
    check("使用本机输入法", "ime", true);
    form->addRow(note("共享方决定最终控制权限。目标机仅允许查看时，关闭「仅查看"
                      "」也不会获得控制权。"));
  }
  void picture() {
    section("画面传输");
    choice("允许接收的编码", "codec",
           {"自动选择", "仅无损 Zstd", "H.264 和无损 Zstd"});
    choice("每台设备帧率上限", "fps",
           {"50 帧/秒", "30 帧/秒", "20 帧/秒", "10 帧/秒"});
    form->addRow(note("自动模式根据两端可用的编码器协商，可使用 "
                      "PyroWave。同一设备的多个窗口共用帧率上限。"));
    section("窗口预览");
    form->addRow(label("管理窗口的缩略图每 10 秒更新一次", 1));
    form->addRow(note(
        "可见的融合窗口实时显示，最小化后暂停画面传输。缩略图复用已有画面。"));
  }
  void rules() {
    QDialog d(this);
    d.setWindowTitle("应用与窗口规则");
    d.resize(580, 460);
    auto l = new QVBoxLayout(&d);
    l->addWidget(note("每行一条规则。黑名单优先。仅发布指定应用时，填写允许的应"
                      "用标识和可执行文件名。"));
    auto tabs = new QTabWidget;
    l->addWidget(tabs);
    QMap<QString, QPlainTextEdit *> edits;
    for (auto pair :
         QList<QPair<QString, QString>>{{"deny", "应用黑名单"},
                                        {"deny-title", "标题关键字"},
                                        {"deny-process", "进程名"},
                                        {"publish", "允许发布"}}) {
      auto e = new QPlainTextEdit(draft.value(pair.first).toString());
      e->setPlaceholderText(pair.first == "deny-title" ? "例如 私密"
                            : pair.first == "deny-process"
                                ? "例如 firefox"
                                : "例如 org.kde.kate.desktop\nkate");
      edits[pair.first] = e;
      tabs->addTab(e, pair.second);
    }
    auto buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("确定");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    l->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    if (d.exec())
      for (auto it = edits.begin(); it != edits.end(); ++it)
        draft[it.key()] = it.value()->toPlainText();
  }
  void sharing() {
    auto on = check("启用共享，重启后自动恢复", "share");
    bool independent = draft.value("virtual").toBool();
    auto source = choice("共享来源", "virtual", {"系统桌面", "独立虚拟会话"});
    connect(source, &QComboBox::currentIndexChanged, source, [this] {
      draft["fullOutput"] = false;
      rebuild();
    });
    if (independent) {
      bool useX = true;
#ifdef RIOX_VIRTUAL
      auto backend = choice("虚拟显示器", "virtualBackend",
                            {"自动选择", "X11 (Xvfb)", "Wayland (wlroots)"});
      connect(backend, &QComboBox::currentIndexChanged, backend, [this] { rebuild(); });
      useX = backend->currentIndex() == 1 || (!backend->currentIndex() && !wayland());
#endif
      if (useX)
        form->addRow(note("使用独立 X11 显示器，需要安装 Xvfb 和 Openbox。"));
      choice("虚拟分辨率", "resolution", displaySizes);
      check("允许已授权设备切换到完整虚拟屏", "fullOutput");
      if (!useX && wayland()) {
        check("允许有控制权的设备开启 GNOME 隐私屏", "privacy");
        auto label = new QLineEdit(draft.value("privacyLabel").toString());
        label->setMaxLength(80);
        label->setPlaceholderText("Riox 隐私屏");
        connect(label, &QLineEdit::textChanged, label, [this](const QString &v) { draft["privacyLabel"] = v; });
        form->addRow("遮罩文字", label);
        form->addRow(note("需启用 Riox GNOME 扩展。遮住所有本机屏幕并拦截普通键鼠输入，连按三次 Esc 退出。断线自动解除。"));
      }
      form->addRow(note("默认只传输应用窗口。断线后应用继续运行。停止共享或退出"
                        " Riox 将结束此虚拟会话。"));
    }
    bool portal = wayland() && !independent;
    if (portal) {
      auto mode = choice("共享窗口", "waylandMode",
          {"每次由系统选窗", "记住上次选择", "自动共享指定应用", "自动共享所有允许的应用"});
      connect(mode, &QComboBox::currentIndexChanged, mode, [this] { rebuild(); });
      int which = mode->currentIndex();
      if (which == 2) {
        auto pick = new QPushButton;
        auto update = [this, pick] {
          pick->setText(QString("选择应用…  已选 %1 个").arg(draft.value("waylandApps").toStringList().size()));
        };
        update();
        form->addRow("共享范围", pick);
        connect(pick, &QPushButton::clicked, pick, [this, update] {
          selectSharedApps(this, draft);
          update();
        });
      }
      form->addRow(note(which >= 2
          ? "请先在本机启用 Riox 窗口共享扩展。获准设备连接后即可查看范围内已有和新开的窗口，包括新文档。"
          : which == 1 ? "首次请在系统选窗时允许记住选择。桌面无法恢复授权时会再次询问。"
                       : "Wayland 系统桌面仅支持查看。由系统选择器指定共享窗口。"));
      if (which < 2)
        form->addRow(note("部分桌面不提供应用标识。请只选本机应用，避免再次共享远端窗口。"));
    } else if (!independent)
      form->addRow(note("X11 会话可分别授予查看或控制权限。"));
    section("允许访问的设备");
    auto table = new QTableWidget(0, 3);
    table->setHorizontalHeaderLabels({"设备", "权限", "操作"});
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setMinimumHeight(110);
    table->setMaximumHeight(132);
    table->verticalHeader()->setDefaultSectionSize(36);
    form->addRow(table);
    auto add = new QPushButton("添加设备…");
    form->addRow(add);
    auto insert = [this, table, portal](QString key) {
      int row = table->rowCount();
      table->insertRow(row);
      auto item = new QTableWidgetItem(badge(key), devices.value(key, key));
      item->setToolTip(key);
      table->setItem(row, 0, item);
      auto mode = combo({"仅查看", "控制，按全局设置启动", "全部授权", "查看与控制"},
                        portal ? 0 : draft.value("trust/" + key).toInt());
      mode->setDisabled(portal);
      table->setCellWidget(row, 1, mode);
      connect(mode, &QComboBox::currentIndexChanged, mode,
              [this, key](int v) { draft["trust/" + key] = v; });
      auto del = new QPushButton("移除");
      table->setCellWidget(row, 2, del);
      connect(del, &QPushButton::clicked, del, [this, key, table, item] {
        draft.remove("trust/" + key);
        table->removeRow(item->row());
      });
    };
    for (auto k : draft.keys())
      if (k.startsWith("trust/"))
        insert(k.mid(6));
    connect(add, &QPushButton::clicked, add, [this, insert] {
      QMenu menu;
      for (auto key : devices.keys())
        if (!draft.contains("trust/" + key))
          menu.addAction(badge(key), devices[key] + "  " + key.left(12), this,
                         [this, key, insert] {
                           draft["trust/" + key] = 0;
                           insert(key);
                         });
      if (menu.isEmpty())
        menu.addAction("暂无可添加的设备")->setEnabled(false);
      menu.exec(QCursor::pos());
    });
    section("应用与隐私");
    auto rulesButton = new QPushButton("编辑规则…");
    form->addRow("窗口与应用黑名单", rulesButton);
    connect(rulesButton, &QPushButton::clicked, this, &Settings::rules);
    if (portal)
      return;
    auto launch = check("允许按全局设置的设备远程启动程序", "launch");
    auto publish = choice("发布应用", "selected",
                          {"所有可见的桌面应用", "仅发布指定应用"});
    auto root = new QPushButton;
    form->addRow("手动浏览范围", root);
    auto update = [this, root, launch, publish, on] {
      root->setText(draft.value("root").toString().isEmpty()
                        ? "整个系统  选择目录…"
                        : draft["root"].toString());
      launch->setEnabled(on->isChecked());
      root->setEnabled(on->isChecked());
      publish->setEnabled(root->isEnabled());
    };
    connect(on, &QCheckBox::toggled, root, update);
    connect(launch, &QCheckBox::toggled, root, update);
    connect(root, &QPushButton::clicked, root, [this, update] {
      auto dir = QFileDialog::getExistingDirectory(
          this, "选择授权目录，选择 / 恢复整个系统",
          draft.value("root", "/").toString());
      if (!dir.isEmpty()) {
        draft["root"] = dir == "/" ? QString() : dir;
        update();
      }
    });
    update();
    form->addRow(note("默认可浏览当前账户能访问的整个系统，并运行有执行权限的文"
                      "件。请仅向可信设备开放。"));
  }
  QString service;
  void rebuild() {
    int n = nav->currentRow();
    bool scoped = n >= 1 && n <= 3;
    target->setVisible(scoped);
    id = scoped ? target->currentData().toString() : QString();
    inherit->setVisible(!id.isEmpty());
    if (auto old = pages->currentWidget()) {
      pages->removeWidget(old);
      old->deleteLater();
    }
    auto scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto w = new QWidget;
    w->setBackgroundRole(QPalette::Base);
    w->setAutoFillBackground(true);
    form = new QFormLayout(w);
    form->setFormAlignment(Qt::AlignTop);
    form->setContentsMargins(20, 12, 20, 20);
    form->setVerticalSpacing(13);
    form->setHorizontalSpacing(24);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    if (n == 0)
      general();
    else if (n == 1)
      connection();
    else if (n == 2)
      input();
    else if (n == 3)
      picture();
    else if (n == 4)
      sharing();
    else if(n==6 && notifications) {
      section("通知同步");
      notifications(form,draft,[this]{rebuild();});
    } else {
      section("剪贴板");
      choice("同步范围", "sync.global",
             {"当前焦点窗口", "所有已连接的控制设备"});
      choice("内存历史", "sync.history", {"20 条，64 MiB", "50 条，256 MiB"});
      choice("发送前确认", "sync.limit", {"1 GiB", "100 MiB", "500 MiB"});
      form->addRow(note("控制权限包含文件复制。跨设备剪切保留源文件。"));
      section("音频默认值");
      choice("音频编码", "sync.defaultCodec", {"自动", "PCM", "FLAC", "Opus"});
      check("默认关闭声音同步", "sync.silent");
      check("保留源设备播放", "sync.local");
      form->addRow(note("无法区分应用时，在源设备确认后才能共享整机声音。设备工"
                        "具栏可覆盖音频默认值。"));
    }
    for (auto b : w->findChildren<QComboBox *>()) {
      b->setMinimumHeight(32);
      b->setMaximumWidth(380);
    }
    for (auto b : w->findChildren<QPushButton *>()) {
      b->setMinimumHeight(30);
      b->setMaximumWidth(380);
    }
    scroll->setWidget(w);
    pages->addWidget(scroll);
  }

public:
  void refreshIcons() {
    QStringList icons{"preferences-system", "network-wired",
                      "input-keyboard",     "video-display",
                      "security-high",      "audio-volume-high", "preferences-desktop-notification"};
    for (int i = 0; i < titles.size(); ++i) {
      static const QStyle::StandardPixmap fallback[] = {
          QStyle::SP_FileDialogDetailedView, QStyle::SP_DriveNetIcon,
          QStyle::SP_TitleBarNormalButton,   QStyle::SP_DesktopIcon,
          QStyle::SP_DialogApplyButton,      QStyle::SP_MediaVolume, QStyle::SP_MessageBoxInformation};
      nav->item(i)->setIcon(icon(icons[i], fallback[i]));
    }
  }
  void serviceState(QString state) {
    if (service == state)
      return;
    service = state;
    if (nav->currentRow() == 1)
      rebuild();
  }
  Settings(QWidget *parent, Config c, Devices known, QString peer,
           QString state, int page, std::function<bool(const Config &)> apply,
           std::function<void()> reload, std::function<QIcon(QString)> mark,
           std::function<void(QString)> pick, std::function<void(QWidget*)> apps = {}, NoticePage alerts = {})
      : QDialog(parent), draft(c), devices(known), save(apply), refresh(reload),
        badge(mark), choose(pick), applications(apps), notifications(alerts), service(state) {
    if (notifications) titles.append("通知");
    setWindowTitle("配置 Riox");
    resize(940, 700);
    auto layout = new QVBoxLayout(this);
    auto row = new QHBoxLayout;
    layout->addLayout(row, 1);
    nav->setFixedWidth(188);
    nav->setIconSize({20, 20});
    nav->setBackgroundRole(QPalette::Window);
    nav->setSpacing(2);
    nav->setFrameShape(QFrame::NoFrame);
    row->addWidget(nav);
    for (auto title : titles) {
      auto item = new QListWidgetItem(title, nav);
      item->setSizeHint({170, 48});
    }
    refreshIcons();
    auto panel = new QWidget;
    panel->setBackgroundRole(QPalette::Base);
    panel->setAutoFillBackground(true);
    auto right = new QVBoxLayout(panel);
    row->addWidget(panel, 1);
    auto top = new QHBoxLayout;
    right->addLayout(top);
    auto title = label("", 5);
    top->setContentsMargins(20, 10, 20, 12);
    top->addWidget(title, 1);
    top->addWidget(target);
    top->addWidget(inherit);
    target->addItem("全局默认设置", "");
    for (auto key : devices.keys())
      target->addItem(badge(key), devices[key], key);
    target->setCurrentIndex(qMax(0, target->findData(peer)));
    right->addWidget(pages);
    connect(nav, &QListWidget::currentRowChanged, this, [this, title](int n) {
      title->setText(titles[n]);
      rebuild();
    });
    connect(target, &QComboBox::currentIndexChanged, this,
            [this] { rebuild(); });
    connect(inherit, &QPushButton::clicked, this, [this] {
      for (auto k : draft.keys())
        if (k.startsWith(scope(id)))
          draft.remove(k);
      rebuild();
    });
    auto buttons = new QDialogButtonBox(
        QDialogButtonBox::RestoreDefaults | QDialogButtonBox::Ok |
        QDialogButtonBox::Cancel | QDialogButtonBox::Apply);
    buttons->button(QDialogButtonBox::Ok)->setText("确定");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    buttons->button(QDialogButtonBox::Apply)->setText("应用");
    buttons->button(QDialogButtonBox::RestoreDefaults)->setText("恢复默认值");
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
      if (save(draft))
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked,
            this, [this] { save(draft); });
    connect(buttons->button(QDialogButtonBox::RestoreDefaults),
            &QPushButton::clicked, this, [this] {
              if (QMessageBox::question(this, "恢复默认值",
                                        "重置全部配置并停止本机共享？") ==
                  QMessageBox::Yes) {
                draft.clear();
                draft["login"] = false;
                rebuild();
              }
            });
    nav->setCurrentRow(page);
  }
};
} // namespace ui

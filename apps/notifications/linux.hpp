#pragma once
#include "sync.hpp"
#include <QtWidgets>
#pragma push_macro("signals")
#undef signals
#include <gio/gio.h>
#pragma pop_macro("signals")
#include <dlfcn.h>
namespace notices {
fs::path folder() {
  return fs::path(g_get_user_data_dir()) / "cirnobox/riox/notifications";
}
template <typename Fn> Fn load(void *lib, const char *key) {
  return lib ? reinterpret_cast<Fn>(dlsym(lib, key)) : nullptr;
}
S protect(const S &data, bool encrypt) {
  static auto sodium = dlopen("libsodium.so.23", RTLD_NOW | RTLD_LOCAL);
  static auto secret = dlopen("libsecret-1.so.0", RTLD_NOW | RTLD_LOCAL);
  using Bytes = unsigned char;
  using Transform = int (*)(Bytes *, const Bytes *, unsigned long long,
                            const Bytes *, const Bytes *);
  static auto init = load<int (*)()>(sodium, "sodium_init");
  static auto random =
      load<void (*)(void *, size_t)>(sodium, "randombytes_buf");
  static auto seal = load<Transform>(sodium, "crypto_secretbox_easy");
  static auto open = load<Transform>(sodium, "crypto_secretbox_open_easy");
  static auto schema =
      load<void *(*)(const char *, int, ...)>(secret, "secret_schema_new");
  static auto lookup = load<char *(*)(void *, GCancellable *, GError **, ...)>(
      secret, "secret_password_lookup_sync");
  static auto store =
      load<int (*)(void *, const char *, const char *, const char *,
                   GCancellable *, GError **, ...)>(
          secret, "secret_password_store_sync");
  static auto release = load<void (*)(char *)>(secret, "secret_password_free");
  if (!init || !random || !open || !seal || !schema || !lookup || !store ||
      !release || init() < 0)
    return {};
  static QByteArray key;
  static std::mutex keyMutex;
  std::lock_guard<std::mutex> guard(keyMutex);
  if (key.isEmpty()) {
    static auto def =
        schema("org.cirnobox.Riox.History", 0, "purpose", 0, nullptr);
    GError *err = nullptr;
    auto password = lookup(def, nullptr, &err, "purpose", "history", nullptr);
    if (err) {
      g_error_free(err);
      return {};
    }
    if (password) {
      key = QByteArray::fromBase64(password);
      release(password);
    } else if (encrypt) {
      QByteArray bytes(32, 0);
      random(bytes.data(), 32);
      if (store(def, nullptr, "Riox 通知历史", bytes.toBase64().constData(),
                nullptr, nullptr, "purpose", "history", nullptr))
        key = bytes;
    }
  }
  if (key.size() != 32 || (!encrypt && data.size() <= 40))
    return {};
  auto k = (const Bytes *)key.constData();
  auto src = (const Bytes *)data.data();
  S out(encrypt ? data.size() + 40 : data.size() - 40, 0);
  auto dst = (Bytes *)out.data();
  if (encrypt) {
    random(dst, 24);
    if (seal(dst + 24, src, data.size(), dst, k))
      return {};
  } else if (open(dst, src + 24, data.size() - 24, src, k))
    return {};
  return out;
}
inline GDBusConnection *bus = nullptr;
constexpr auto dest = "org.freedesktop.Notifications";
constexpr auto path = "/org/freedesktop/Notifications";
constexpr auto iface = "org.cirnobox.Riox.Gnome1";
inline std::map<unsigned, S> tags;
inline Snapshot plasma;
inline S owner;
inline std::function<void(S)> openPeer;
inline void call(const char *method, GVariant *args,
                 const char *interface = dest) {
  if (bus)
    g_dbus_connection_call(bus, dest, path, interface, method, args, nullptr,
                           G_DBUS_CALL_FLAGS_NONE, 1800, nullptr, nullptr,
                           nullptr);
}
void activate(const S &peer, const Note &) {
  QMetaObject::invokeMethod(
      qApp,
      [p = peer] {
        if (openPeer)
          openPeer(p);
      },
      Qt::QueuedConnection);
}
void display(const S &tag, const S &device, const Note &n) {
  QMetaObject::invokeMethod(
      qApp,
      [key = tag, name = device, note = n] {
        if (!bus)
          return;
        const char *actions[] = {"default", "打开", nullptr};
        auto title = note.app + " — " + name;
        auto text = QString::fromStdString(note.title + "\n" + note.body)
                        .toHtmlEscaped()
                        .toStdString();
        GVariantBuilder hints;
        g_variant_builder_init(&hints, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&hints, "{sv}", "desktop-entry",
                              g_variant_new_string("org.cirnobox.Riox"));
        g_dbus_connection_call(
            bus, dest, path, dest, "Notify",
            g_variant_new("(susss^asa{sv}i)", "Riox", 0, "org.cirnobox.Riox",
                          title.c_str(), text.c_str(), actions, &hints, -1),
            G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 3000, nullptr,
            [](GObject *o, GAsyncResult *r, gpointer p) {
              std::unique_ptr<S> key((S *)p);
              auto result = g_dbus_connection_call_finish(G_DBUS_CONNECTION(o),
                                                          r, nullptr);
              if (result) {
                unsigned id;
                g_variant_get(result, "(u)", &id);
                tags[id] = *key;
                g_variant_unref(result);
              }
            },
            new S(key));
      },
      Qt::QueuedConnection);
}
void withdraw(const S &tag) {
  QMetaObject::invokeMethod(
      qApp,
      [key = tag] {
        for (auto it = tags.begin(); it != tags.end(); ++it)
          if (it->second == key) {
            call("CloseNotification", g_variant_new("(u)", it->first));
            tags.erase(it);
            break;
          }
      },
      Qt::QueuedConnection);
}
void dismissLocal(const Note &n) {
  QMetaObject::invokeMethod(
      qApp,
      [note = n] {
        std::lock_guard<std::mutex> guard(engine().mutex);
        for (auto &[key, item] : engine().local)
          if (item == note) {
            if (key.rfind("k:", 0) == 0 && plasma.count(key))
              call("CloseNotification",
                   g_variant_new("(u)", unsigned(std::stoul(key.substr(2)))));
            if (key.rfind("g:", 0) == 0)
              g_dbus_connection_call(
                  bus, "org.gnome.Shell", "/org/cirnobox/Riox/Gnome1", iface,
                  "DismissNotification", g_variant_new("(s)", key.c_str() + 2),
                  nullptr, G_DBUS_CALL_FLAGS_NONE, 1200, nullptr, nullptr,
                  nullptr);
            break;
          }
      },
      Qt::QueuedConnection);
}
inline void signalEvent(GDBusConnection *, const char *, const char *,
                        const char *, const char *member, GVariant *v,
                        gpointer) {
  unsigned id;
  g_variant_get_child(v, 0, "u", &id);
  auto it = tags.find(id);
  if (S(member) == "NotificationClosed") {
    plasma.erase("k:" + std::to_string(id));
    if (it != tags.end()) {
      unsigned reason;
      g_variant_get_child(v, 1, "u", &reason);
      if (reason == 2)
        engine().closed(it->second);
      tags.erase(it);
    }
  } else if (it != tags.end())
    engine().clicked(it->second);
}
inline bool gnome = false, reading = false, watching = false;
inline void poll() {
  if (!bus)
    return;
  bool enabled = engine().prefs.send;
  if (!gnome) {
    if (!owner.empty() && enabled != watching) {
      call(enabled ? "RegisterWatcher" : "UnRegisterWatcher", nullptr,
           "org.kde.NotificationManager");
      watching = enabled;
    }
    if (!enabled)
      plasma.clear();
    engine().collect(plasma);
    return;
  }
  if (!enabled || reading)
    return;
  reading = true;
  g_dbus_connection_call(
      bus, "org.gnome.Shell", "/org/cirnobox/Riox/Gnome1", iface,
      "ListNotifications", nullptr, G_VARIANT_TYPE("(a(ssss))"),
      G_DBUS_CALL_FLAGS_NO_AUTO_START, 1500, nullptr,
      [](GObject *o, GAsyncResult *r, gpointer) {
        reading = false;
        auto result =
            g_dbus_connection_call_finish(G_DBUS_CONNECTION(o), r, nullptr);
        Snapshot items;
        if (result) {
          auto rows = g_variant_get_child_value(result, 0);
          GVariantIter it;
          g_variant_iter_init(&it, rows);
          const char *id, *app, *title, *body;
          while (
              g_variant_iter_next(&it, "(&s&s&s&s)", &id, &app, &title, &body))
            items[S("g:") + id] = {"", app, title, body};
          g_variant_unref(rows);
          g_variant_unref(result);
        }
        engine().collect(std::move(items));
      },
      nullptr);
}
inline void startBus() {
  bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
  if (!bus)
    return;
  gnome = qEnvironmentVariable("XDG_CURRENT_DESKTOP")
              .contains("GNOME", Qt::CaseInsensitive);
  for (auto signal : {"NotificationClosed", "ActionInvoked"})
    g_dbus_connection_signal_subscribe(bus, dest, dest, signal, path, nullptr,
                                       G_DBUS_SIGNAL_FLAGS_NONE, signalEvent,
                                       nullptr, nullptr);
  g_bus_watch_name_on_connection(
      bus, dest, G_BUS_NAME_WATCHER_FLAGS_NONE,
      [](GDBusConnection *, const char *, const char *name, void *) {
        owner = name;
        watching = false;
      },
      [](GDBusConnection *, const char *, void *) {
        owner.clear();
        tags.clear();
        plasma.clear();
      },
      nullptr, nullptr);
  if (gnome) {
    g_bus_own_name_on_connection(bus, "org.cirnobox.Riox.Notifications1",
                                 G_BUS_NAME_OWNER_FLAGS_NONE, nullptr, nullptr,
                                 nullptr, nullptr);
    return;
  }
  const char *xml =
      R"(<node><interface name="org.kde.NotificationWatcher"><method name="Notify"><arg type="u"/><arg type="s"/><arg type="u"/><arg type="s"/><arg type="s"/><arg type="s"/><arg type="as"/><arg type="a{sv}"/><arg type="i"/></method><method name="CloseNotification"><arg type="u"/></method></interface></node>)";
  static auto schema = g_dbus_node_info_new_for_xml(xml, nullptr);
  static GDBusInterfaceVTable table = {
      [](GDBusConnection *, const char *sender, const char *, const char *,
         const char *method, GVariant *args, GDBusMethodInvocation *reply,
         void *) {
        if (owner == sender && engine().prefs.send) {
          unsigned id;
          g_variant_get_child(args, 0, "u", &id);
          auto key = "k:" + std::to_string(id);
          if (S(method) == "CloseNotification")
            plasma.erase(key);
          else {
            const char *app, *title, *body;
            g_variant_get_child(args, 1, "&s", &app);
            g_variant_get_child(args, 4, "&s", &title);
            g_variant_get_child(args, 5, "&s", &body);
            if (plasma.size() < 128 && !riox::internalApp(app))
              plasma[key] = {
                  "", app, title,
                  QTextDocumentFragment::fromHtml(QString::fromUtf8(body))
                      .toPlainText()
                      .toStdString()};
          }
        }
        g_dbus_method_invocation_return_value(reply, nullptr);
      }};
  g_dbus_connection_register_object(bus, "/NotificationWatcher",
                                    schema->interfaces[0], &table, nullptr,
                                    nullptr, nullptr);
}
#include "linux_wizard.hpp"
inline void appSettings(QWidget *parent) {
  QDialog d(parent);
  d.setWindowTitle("应用设置");
  d.resize(460, 360);
  auto v = new QVBoxLayout(&d);
  auto hint = new QLabel("勾选不发送通知的本机应用。列表显示本次运行中收到通知"
                         "的应用和已排除的应用。");
  hint->setWordWrap(true);
  v->addWidget(hint);
  auto row = new QHBoxLayout;
  v->addLayout(row);
  auto field = new QLineEdit;
  field->setPlaceholderText("输入系统通知中显示的应用名称");
  row->addWidget(field);
  auto add = new QPushButton("添加");
  row->addWidget(add);
  auto list = new QListWidget;
  v->addWidget(list);
  auto insert = [list](const S &name, bool on) {
    auto label = QString::fromStdString(name);
    auto found = list->findItems(label, Qt::MatchExactly);
    auto item =
        found.isEmpty() ? new QListWidgetItem(label, list) : found.first();
    item->setCheckState(on ? Qt::Checked : Qt::Unchecked);
    return item;
  };
  for (auto &name : engine().appChoices())
    insert(name, engine().prefs.blocked.count(name));
  QObject::connect(add, &QPushButton::clicked, &d, [&] {
    auto name = appName(field->text().toStdString());
    if (name.empty()) {
      QApplication::beep();
      return;
    }
    list->scrollToItem(insert(name, true));
    field->clear();
  });
  auto buttons =
      new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
  v->addWidget(buttons);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &d, [&] {
    IDs excluded;
    for (int i = 0; i < list->count(); ++i)
      if (list->item(i)->checkState() == Qt::Checked)
        excluded.insert(list->item(i)->text().toStdString());
    if (engine().saveBlocked(excluded))
      d.accept();
    else
      hint->setText("排除名单过长，请减少勾选的应用。");
  });
  d.exec();
}
inline void options(QFormLayout *form, Config &c) {
  auto toggle = [&](QString text, bool &value) {
    auto b = new QCheckBox(text);
    b->setChecked(value);
    form->addRow(b);
    QObject::connect(b,&QCheckBox::toggled,b,[&value](bool on){value=on;});
    return b;
  };
  toggle("接收其他设备的通知",c.receive);
  auto send = toggle("发送本机通知给直接配对的设备（包括验证码）",c.send);
  auto help = new QWidget;
  auto layout = new QVBoxLayout(help);
  layout->setContentsMargins(0,0,0,0);
  extensionHelp(layout);
  help->setVisible(c.send);
  QObject::connect(send,&QCheckBox::toggled,help,&QWidget::setVisible);
  form->addRow(help);
  toggle("手动清除时同步清除原通知",c.clear);
  auto days = new QComboBox;
  for(int n : {0,1,7,30}) days->addItem(n?QString("%1 天").arg(n):QString("不保存"),n);
  days->setCurrentIndex(days->findData(c.days));
  form->addRow("历史保留时间",days);
  QObject::connect(days,&QComboBox::currentIndexChanged,days,[days,&c]{c.days=days->currentData().toInt();});
  form->addRow(new QLabel("设备通知权限"));
  if(c.paired.empty()) form->addRow(new QLabel("暂无已配对的设备"));
  std::lock_guard<std::mutex> lock(engine().mutex);
  for(auto &k:c.paired) {
    auto label=QString::fromStdString(engine().peers.count(k)?engine().peers.at(k):k);
    auto b=new QCheckBox("接收自  " + label.replace("&","&&"));
    auto sendTo=new QCheckBox("发送给  " + label);
    sendTo->setChecked(!c.noSend.count(k));
    QObject::connect(sendTo,&QCheckBox::toggled,sendTo,[&c,k](bool on){
      if(on)c.noSend.erase(k);else c.noSend.insert(k);
    });
    b->setChecked(!c.muted.count(k));
    form->addRow(b,sendTo);
    QObject::connect(b,&QCheckBox::toggled,b,[&c,k](bool on){
      if(on)c.muted.erase(k);else c.muted.insert(k);
    });
  }
}
inline void applyOptions(const Config &next, const Config &before) {
  auto c = engine().prefs;
  if(before.receive!=next.receive)c.receive=next.receive;
  if(before.send!=next.send)c.send=next.send;
  if(before.days!=next.days)c.days=next.days;
  if(before.clear!=next.clear)c.clear=next.clear;
  for(auto &k:next.paired)
    if(c.paired.count(k) && before.muted.count(k)!=next.muted.count(k)) {
      if(next.muted.count(k))c.muted.insert(k);else c.muted.erase(k);
    }
  for(auto &k:next.paired)
    if(c.paired.count(k) && before.noSend.count(k)!=next.noSend.count(k)) {
      if(next.noSend.count(k))c.noSend.insert(k);else c.noSend.erase(k);
    }
  if(c.noSend==engine().prefs.noSend && c.send==engine().prefs.send && c.receive==engine().prefs.receive &&
     c.clear==engine().prefs.clear && c.days==engine().prefs.days &&
     c.muted==engine().prefs.muted) return;
  engine().configure(c);
  poll();
}
inline void history(QWidget *parent) {
  QDialog d(parent);
  d.setWindowTitle("通知历史");
  d.resize(710, 510);
  auto v = new QVBoxLayout(&d);
  auto query = new QLineEdit;
  query->setPlaceholderText("搜索应用、设备、日期或正文");
  v->addWidget(query);
  auto list = new QListWidget;
  list->setSelectionMode(QAbstractItemView::ExtendedSelection);
  list->setWordWrap(true);
  v->addWidget(list);
  for (auto &e : engine().history()) {
    auto item = new QListWidgetItem(QString::fromStdString(e.label()), list);
    item->setData(Qt::UserRole, QString::fromStdString(e.key));
  }
  auto bar = new QHBoxLayout;
  v->addLayout(bar);
  bar->addWidget(new QLabel(engine().storageError
                                ? "无法访问加密历史，请检查密钥环和存储权限。"
                                : "仅删除本机历史，系统通知保持不变。"));
  bar->addStretch();
  auto remove = new QPushButton("删除所选"), all = new QPushButton("清空历史");
  bar->addWidget(remove);
  bar->addWidget(all);
  QObject::connect(query, &QLineEdit::textChanged, &d, [&](QString q) {
    list->clearSelection();
    for (int i = 0; i < list->count(); i++)
      list->item(i)->setHidden(
          !list->item(i)->text().contains(q, Qt::CaseInsensitive));
  });
  QObject::connect(remove, &QPushButton::clicked, &d, [&] {
    IDs keys;
    for (auto item : list->selectedItems()) {
      keys.insert(item->data(Qt::UserRole).toString().toStdString());
      delete item;
    }
    engine().erase(keys);
  });
  QObject::connect(all, &QPushButton::clicked, &d, [&] {
    if (QMessageBox::question(&d, "通知历史", "清空本机全部通知历史？",
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No) == QMessageBox::Yes) {
      engine().erase({}, true);
      list->clear();
    }
  });
  d.exec();
}
} // namespace notices

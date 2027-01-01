#pragma once
// Pick installed application IDs locally. Do not evaluate desktop Exec fields.
inline void selectSharedApps(QWidget *parent, QVariantMap &draft) {
  QDialog dialog(parent);
  dialog.setWindowTitle("选择自动共享的应用");
  dialog.resize(490, 470);
  auto layout = new QVBoxLayout(&dialog);
  auto search = new QLineEdit;
  search->setPlaceholderText("搜索应用名称或标识");
  layout->addWidget(search);
  auto list = new QListWidget;
  layout->addWidget(list);
  const auto chosen = draft.value("waylandApps").toStringList();
  QSet<QString> seen;
  for (auto root : QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation)) {
    QDir dir(root);
    for (auto id : dir.entryList({"*.desktop"}, QDir::Files)) {
      if (seen.contains(id)) continue;
      seen.insert(id);
      if (id.startsWith("org.cirnobox.Riox", Qt::CaseInsensitive)) continue;
      QSettings desktop(dir.filePath(id), QSettings::IniFormat);
      desktop.beginGroup("Desktop Entry");
      if (desktop.value("Type") != "Application" || desktop.value("Hidden").toBool() ||
          desktop.value("NoDisplay").toBool()) continue;
      auto name = desktop.value("Name[" + QLocale().name() + "]",
                                desktop.value("Name", id)).toString();
      auto item = new QListWidgetItem(QIcon::fromTheme(desktop.value("Icon").toString()),
                                      name + "  (" + id + ")", list);
      item->setData(Qt::UserRole, id);
      item->setCheckState(chosen.contains(id) ? Qt::Checked : Qt::Unchecked);
    }
  }
  list->sortItems();
  QObject::connect(search, &QLineEdit::textChanged, list, [list](const QString &query) {
    for (int i=0; i<list->count(); ++i)
      list->item(i)->setHidden(!list->item(i)->text().contains(query, Qt::CaseInsensitive));
  });
  auto actions = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  actions->button(QDialogButtonBox::Ok)->setText("确定");
  actions->button(QDialogButtonBox::Cancel)->setText("取消");
  layout->addWidget(actions);
  QObject::connect(actions, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  QObject::connect(actions, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  if (!dialog.exec()) return;
  QStringList apps;
  for (int i=0; i<list->count(); ++i)
    if (list->item(i)->checkState() == Qt::Checked)
      apps << list->item(i)->data(Qt::UserRole).toString();
  draft["waylandApps"] = apps;
}

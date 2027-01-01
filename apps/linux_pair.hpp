void addDevice() {
  using Pair = riox::pairing::Dialog;
  auto session = riox::pairing::listener.take(wayland() && !prefs.value("virtual").toBool());
  if (!session) return;
  auto &p = *session;
  if (p.page == Pair::Verify) present(this);
  QDialog panel(this);
  panel.setWindowTitle("添加设备");
  auto layout = new QVBoxLayout(&panel);
  layout->setContentsMargins(24, 22, 24, 18);
  layout->setSpacing(14);
  auto heading = label("", 5);
  auto body = new QLabel;
  body->setTextFormat(Qt::PlainText);
  body->setFixedWidth(430);
  body->setWordWrap(true);
  auto address = new QLineEdit;
  address->setMaxLength(128);
  address->setPlaceholderText(str(Pair::placeholder));
  auto nearby = new QListWidget;
  nearby->setMinimumHeight(135);
  nearby->setSpacing(3);
  auto local = new QLabel;
  local->setTextFormat(Qt::PlainText);
  local->setFixedWidth(430);
  local->setWordWrap(true);
  local->setTextInteractionFlags(Qt::TextSelectableByMouse);
  auto extra = new QPushButton("其他方式");
  auto menu = new QMenu(extra);
  extra->setMenu(menu);

  auto choices = new QComboBox;
  auto controls =
      new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  auto ok = controls->button(QDialogButtonBox::Ok);
  controls->button(QDialogButtonBox::Cancel)->setText("取消");
  layout->addWidget(heading);
  layout->addWidget(body);
  layout->addWidget(nearby);
  layout->addWidget(local);
  layout->addWidget(address);
  controls->addButton(extra, QDialogButtonBox::ActionRole);
  layout->addWidget(choices);
  layout->addWidget(controls);
  auto draw = [&] {
    if (p.page == Pair::Done) {
      panel.accept();
      return;
    }
    heading->setText(str(p.title));
    body->setText(str(p.body));
    bool home = p.page == Pair::Home;
    extra->setVisible(home);
    nearby->setVisible(home);
    local->setVisible(home);
    local->setText("本机  " + str(p.local));
    if (home) {
      auto old = nearby->currentItem()
                     ? nearby->currentItem()->data(Qt::UserRole).toString()
                     : QString();
      nearby->clear();
      for (auto &t : p.targets) {
        auto item =
            new QListWidgetItem(style()->standardIcon(QStyle::SP_ComputerIcon),
                                str(t.label()), nearby);
        item->setData(Qt::UserRole, str(t.id));
        item->setSizeHint(QSize(0, 38));
        if (old == str(t.id))
          nearby->setCurrentItem(item);
      }
      if (nearby->currentRow() < 0 && nearby->count())
        nearby->setCurrentRow(0);
    }
    auto old = choices->currentText();
    choices->clear();
    for (auto &s : p.choices)
      choices->addItem(str(s));
    auto idx = choices->findText(old);
    choices->setCurrentIndex(idx < 0 ? 0 : idx);
    choices->setVisible(p.page == Pair::Verify);
    address->setVisible(p.page == Pair::Manual);
    if (p.page == Pair::Manual) {
      address->setText(str(p.address));
      address->selectAll();
      address->setFocus();
    }
    ok->setVisible(!p.action.empty());
    ok->setText(str(p.action));
    ok->setEnabled(p.page == Pair::Manual || p.page == Pair::Failed ||
                   !p.choices.empty());
    ok->setAutoDefault(false);
    ok->setDefault(false);
    panel.adjustSize();
  };
  connect(controls, &QDialogButtonBox::rejected, &panel, &QDialog::reject);
  auto proceed = [&](int i) {
    QString path;
    if (p.page == Pair::Manual)
      p.address = address->text().toStdString();
    if (p.page == Pair::Home && (i == Pair::saveFile || i == Pair::openFile)) {
      auto filter = "Riox 邀请文件 (*.rioxinvite)";
      path = i == Pair::saveFile
                 ? QFileDialog::getSaveFileName(&panel, "保存邀请文件",
                                                "Riox.rioxinvite", filter)
                 : QFileDialog::getOpenFileName(&panel, "打开邀请文件", {},
                                                filter);
      if (path.isEmpty())
        return;
    }
    p.proceed(i, path.toStdString());
    draw();
  };
  menu->addAction("输入 IP", &panel, [&] { proceed(Pair::byIP); });
  menu->addAction("保存邀请文件", &panel, [&] { proceed(Pair::saveFile); });
  menu->addAction("打开邀请文件", &panel, [&] { proceed(Pair::openFile); });
  connect(controls, &QDialogButtonBox::accepted, &panel, [&] {
    proceed(p.page == Pair::Home ? nearby->currentRow()
                                 : choices->currentIndex());
  });
  connect(nearby, &QListWidget::itemDoubleClicked, &panel,
          [&] { proceed(nearby->currentRow()); });
  QTimer timer;
  connect(&timer, &QTimer::timeout, &panel, [&] {
    if (QApplication::activeModalWidget() == &panel &&
        !choices->view()->isVisible() && p.tick())
      draw();
  });
  timer.start(350);
  draw();
  if (panel.exec() != QDialog::Accepted || p.page != Pair::Done)
    return;
  timer.stop();
  notices::engine().pair(p.id, p.all);
  auto key = str(p.id);
  if (p.access) {
    Config next = prefs;
    next["trust/" + key] = p.access == 3 ? 2 : p.access == 2 ? 3 : 0;
    next["share"] = true;
    auto active = sharing.active;
    active.insert(key);
    if (!apply(next, active))
      statusBar()->showMessage("已配对，本机共享未更新", 7000);
  } else {
    prefs.remove("trust/" + key);
    auto saved = settings.value("config").toMap();
    saved.remove("trust/" + key);
    settings.setValue("config", saved);
    statusBar()->showMessage("已配对  " + str(p.name), 5000);
  }
  if (busy) refreshAfterPair = true;
  else refresh(true);
}

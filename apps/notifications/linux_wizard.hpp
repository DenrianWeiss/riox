// Included inside namespace notices, after the GNOME and Plasma adapters.
inline void extensionHelp(QVBoxLayout *layout) {
  auto hint = new QLabel(
      gnome ? "发送需要启用 Riox GNOME 扩展。新安装后可能需要注销并重新登录。"
            : "发送需要桌面提供 Plasma 通知观察接口。");
  hint->setWordWrap(true);
  layout->addWidget(hint);
  if (!gnome)
    return;
  auto action = new QPushButton("检查 GNOME 扩展");
  layout->addWidget(action);
  QObject::connect(action, &QPushButton::clicked, action, [action, hint] {
    const QString id = "riox@cirnobox.org";
    auto command = QStandardPaths::findExecutable("gnome-extensions");
    if (command.isEmpty()) {
      hint->setText("请先安装 GNOME 扩展管理工具。");
      return;
    }
    auto exists = QFileInfo::exists(
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
        "/gnome-shell/extensions/" + id + "/metadata.json");
    if (!exists) {
      auto path = QCoreApplication::applicationDirPath() +
                  "/../share/riox/gnome/" + id + ".shell-extension.zip";
      if (!QFileInfo::exists(path)) {
        hint->setText("未找到扩展包，请从完整的 Riox 安装目录运行。");
        return;
      }
      if (QMessageBox::question(
              action, "安装 GNOME 扩展",
              "为当前用户安装 Riox 扩展？它可读取通知和识别窗口。",
              QMessageBox::Yes | QMessageBox::No,
              QMessageBox::No) != QMessageBox::Yes)
        return;
      if (QProcess::execute(command, {"install", path}) != 0) {
        hint->setText("安装失败，请在 GNOME 扩展管理器中检查现有版本。");
        return;
      }
    }
    if (QProcess::execute(command, {"enable", id}) != 0) {
      hint->setText(
          "扩展尚未加载。请保存工作，注销后重新登录，再点此按钮启用。");
      return;
    }
    hint->setText(
        "已请求启用扩展。若无法发送，请在 GNOME 扩展管理器中检查状态。");
  });
  action->setText("安装或启用 GNOME 扩展");
}
inline bool wizard(QWidget *parent, QVariantMap *prefs = nullptr, Config *pending = nullptr) {
  QWizard d(parent);
  d.setWindowTitle("Riox 设置向导");
  d.setOption(QWizard::NoBackButtonOnStartPage);
  d.setButtonText(QWizard::BackButton, "上一步");
  d.setButtonText(QWizard::NextButton, "下一步");
  d.setButtonText(QWizard::CancelButton,
                  engine().prefs.setup ? "取消" : "稍后设置");
  d.setButtonText(QWizard::FinishButton, "完成");
  auto page = [&](QString title, QString subtitle) {
    auto step = new QWizardPage;
    step->setTitle(title);
    step->setSubTitle(subtitle);
    d.addPage(step);
    return new QVBoxLayout(step);
  };
  auto access = page("窗口访问与操作", "第 1 步，共 2 步。实际权限由共享方决定，不会开启本机共享。");
  auto control = new QCheckBox("允许使用键盘和鼠标操作远端窗口");
  auto automatic = new QCheckBox("设备上线时自动融合窗口");
  control->setChecked(!prefs || !prefs->value("only").toBool());
  automatic->setChecked(prefs && prefs->value("auto", !engine().prefs.setup).toBool());
  access->addWidget(control);
  access->addWidget(automatic);
  access->addStretch();
  auto current = pending ? *pending : engine().prefs;
  auto alerts = page("同步通知", "第 2 步，共 2 步");
  auto recv = new QCheckBox("接收其他设备的通知");
  auto send = new QCheckBox("发送本机通知");
  recv->setChecked(current.receive);
  send->setChecked(current.send);
  alerts->addWidget(recv);
  alerts->addWidget(send);
  auto warning =
      new QLabel("开启发送后，直接配对的设备会收到完整通知，包括验证码。");
  warning->setWordWrap(true);
  alerts->addWidget(warning);
  auto help = new QWidget;
  auto layout = new QVBoxLayout(help);
  layout->setContentsMargins(0, 0, 0, 0);
  extensionHelp(layout);
  help->setVisible(send->isChecked());
  QObject::connect(send, &QCheckBox::toggled, help, &QWidget::setVisible);
  alerts->addWidget(help);
  alerts->addStretch();
  d.resize(480, 360);
  bool accepted = d.exec() == QDialog::Accepted;
  if (!accepted && (current.setup || pending)) return false;
  auto c = pending ? *pending : engine().prefs;
  c.send = accepted && send->isChecked();
  c.receive = accepted && recv->isChecked();
  if (accepted && prefs) {
    prefs->insert("only", !control->isChecked());
    prefs->insert("auto", automatic->isChecked());
  }
  if (pending) { *pending = c; return true; }
  engine().configure(c);
  poll();
  return accepted;
}

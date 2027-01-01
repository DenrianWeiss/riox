- (void)userNotificationCenter:(UNUserNotificationCenter *)center
       willPresentNotification:(UNNotification *)note
         withCompletionHandler:
             (void (^)(UNNotificationPresentationOptions))done {
  done(UNNotificationPresentationOptionBanner |
       UNNotificationPresentationOptionList |
       UNNotificationPresentationOptionSound);
}
- (void)userNotificationCenter:(UNUserNotificationCenter *)center
    didReceiveNotificationResponse:(UNNotificationResponse *)response
             withCompletionHandler:(void (^)(void))done {
  auto tag = notices::bytes(response.notification.request.identifier);
  if ([response.actionIdentifier isEqual:UNNotificationDismissActionIdentifier])
    notices::engine().closed(tag);
  if ([response.actionIdentifier isEqual:UNNotificationDefaultActionIdentifier])
    notices::engine().clicked(tag);
  done();
}
- (void)openNoticeAccessibility:(id)sender {
  [NSWorkspace.sharedWorkspace
      openURL:[NSURL
                  URLWithString:@"x-apple.systempreferences:com.apple."
                                @"preference.security?Privacy_Accessibility"]];
}
- (RXPermissionCard *)permissionCard:(NSView *)box at:(CGFloat)y {
  return [self permissionCard:box at:y forNetwork:NO];
}
- (RXPermissionCard *)permissionCard:(NSView *)box at:(CGFloat)y forNetwork:(BOOL)network {
  auto card = [RXPermissionCard new];
  put(box, card, rect(0, y, 446, 128));
  card.toolTip = network ? @"拖动当前运行的 Riox.app" : @"将 Riox 拖入辅助功能列表";
  textLabel(card, network ? @"将卡片拖入本地网络或辅助功能列表" : @"将下方卡片拖入辅助功能列表", 6, 5, 300, 13, YES);
  if (network && AXIsProcessTrusted())
    card.settingsButton = button(card, @"打开本地网络", rect(310, 0, 132, 30),
                                 self, @selector(openPrivacy:), nil, @"LocalNetwork");
  else
    card.settingsButton = button(card, @"打开辅助功能", rect(310, 0, 132, 30),
                                 self, @selector(openNoticeAccessibility:));
  auto tile = [RXDragTile new];
  put(card, tile, rect(0, 30, 446, 72));
  card.tile = tile;
  picture(tile, NSApp.applicationIconImage, rect(17, 13, 46, 46));
  textLabel(tile, @"Riox", 73, 24, 300, 16, YES);
  textLabel(card,
            network ? @"在「隐私与安全」中选取对应项目。若无法拖入，请点「+」选择 Riox。"
                    : @"拖入后打开 Riox 开关。若已开启仍无效，请移除旧条目后重新拖入。",
            6, 104, 438, 12, NO, YES);
  return card;
}
- (void)toggleSetupSend:(RXButton *)sender {
  NSView *card = [sender.value firstObject];
  NSView *tip = [sender.value lastObject];
  card.hidden = sender.state != NSControlStateValueOn;
  tip.hidden = !card.hidden;
}
- (void)checkLocalNetwork {
  if (self.networkProbe) nw_browser_cancel(self.networkProbe);
  self.networkReady = NO;
  self.networkState = @"正在检查";
  nw_browser_t browser = nw_browser_create(
      nw_browse_descriptor_create_bonjour_service("_srvx._tcp", "local."), nullptr);
  self.networkProbe = browser;
  nw_browser_set_queue(browser, dispatch_get_main_queue());
  __weak Manager *owner = self;
  __weak nw_browser_t probe = browser;
  nw_browser_set_state_changed_handler(browser, ^(nw_browser_state_t state, nw_error_t error) {
    Manager *m = owner;
    if (!m || m.networkProbe != probe || state == nw_browser_state_cancelled) return;
    m.networkReady = state == nw_browser_state_ready;
    if (m.networkReady) {
      m.networkState = @"发现服务可用";
      m.networkDenied = NO;
    } else if (state == nw_browser_state_waiting || state == nw_browser_state_failed) {
      m.networkDenied = error && nw_error_get_error_domain(error) == nw_error_domain_dns &&
                        nw_error_get_error_code(error) == kDNSServiceErr_PolicyDenied;
      m.networkState = m.networkDenied ? @"需允许本地网络" : @"请检查网络连接";
    }
    if (m.tab == 7 && m.settings.visible) [m drawSettings];
  });
  nw_browser_start(browser);
}
- (void)openAlerts:(id)sender {
  [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:
    @"x-apple.systempreferences:com.apple.Notifications-Settings.extension?id=org.cirnobox.riox"]];
}
- (void)openPrivacy:(RXButton *)sender {
  if ([sender.value isEqual:@"LocalNetwork"]) {
    localNetworkSettings::open();
    return;
  }
  NSString *url = [@"x-apple.systempreferences:com.apple.preference.security?Privacy_"
                    stringByAppendingString:sender.value];
  [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:url]];
}
- (void)requestScreen:(id)sender {
  if (!CGPreflightScreenCaptureAccess() && !CGRequestScreenCaptureAccess())
    [self openPrivacy:sender];
}
- (void)checkSharingPermissions {
  if (self.checkingPermissions) return;
  self.checkingPermissions = YES;
  [UNUserNotificationCenter.currentNotificationCenter getNotificationSettingsWithCompletionHandler:
    ^(UNNotificationSettings *settings) {
      dispatch_async(dispatch_get_main_queue(), ^{
        self.checkingPermissions = NO;
        self.notificationsAllowed = settings.authorizationStatus == UNAuthorizationStatusAuthorized ||
                                    settings.authorizationStatus == UNAuthorizationStatusProvisional;
        if (self.tab == 7 && self.settings.visible) [self drawSettings];
        self.notificationsMissing = notices::engine().prefs.receive &&
          (settings.authorizationStatus == UNAuthorizationStatusDenied ||
           settings.authorizationStatus == UNAuthorizationStatusNotDetermined);
        NSMutableArray *missing = [NSMutableArray array];
        if (self.networkDenied) [missing addObject:@"本地网络"];
        if (!CGPreflightScreenCaptureAccess()) [missing addObject:@"屏幕录制"];
        if (!AXIsProcessTrusted()) [missing addObject:@"辅助功能"];
        if (self.notificationsMissing) [missing addObject:@"通知"];
        self.repair.hidden = !missing.count;
        self.repair.title = missing.count == 1 ?
            [@"允许" stringByAppendingString:missing.firstObject] :
            [NSString stringWithFormat:@"补全共享权限（%lu）", (unsigned long)missing.count];
        self.repair.toolTip = [missing componentsJoinedByString:@"、"];
      });
    }];
}
- (void)applicationDidBecomeActive:(NSNotification *)note {
  if (self.tab == 7 && self.settings.visible) [self checkLocalNetwork];
  if (self.repair) [self checkSharingPermissions];
  if (self.waitingForScreen && !self.publisher && CGPreflightScreenCaptureAccess()) {
    self.waitingForScreen = NO;
    NSArray *saved = [defaults() arrayForKey:@"activeSharePeers"];
    if (saved.count) [self startSharingFor:[NSSet setWithArray:saved]];
    [self layout];
    if (self.settings.visible) [self drawSettings];
  }
}
- (void)repairSharing:(id)sender {
  [self checkLocalNetwork];
  self.tab = 7;
  [self showSettings:sender];
  [self checkSharingPermissions];
}
- (void)noticeWizard:(id)sender {
  using namespace notices;
  auto c = engine().prefs;
  BOOL control = !pref(nil,@"onlyView");
  BOOL automatic = !c.setup && ![defaults() objectForKey:@"autoConnect"] ? YES : pref(nil,@"autoConnect");
  BOOL requested = NO;
  for (;;) {
    auto first = [NSAlert new];
    first.messageText = @"窗口访问与共享";
    first.informativeText = @"第 1 步，共 2 步。允许屏幕录制可共享本机窗口和声音，辅助功能用于远程操作。配对时选择权限，双方确认后开始共享。";
    auto access = [RXPane new];
    CGFloat optionsY = 234;
    access.frame = rect(0,0,446,optionsY + 60);
    auto network = textLabel(access, @"", 0, 5, 300, 13, YES);
    button(access, @"本地网络设置", rect(307, 0, 136, 30), self,
           @selector(openPrivacy:), nil, @"LocalNetwork");
    auto screen = textLabel(access, @"", 0, 40, 300, 13, YES);
    auto permit = button(access, @"允许录制", rect(307, 35, 136, 30), self,
                         @selector(requestScreen:), nil, @"ScreenCapture");
    [self permissionCard:access at:92 forNetwork:YES];
    auto ax = textLabel(access, @"", 0, 72, 430, 13, YES);
    auto refresh = ^{
      network.stringValue = [@"本地网络    " stringByAppendingString:self.networkState ?: @"正在检查"];
      BOOL granted = CGPreflightScreenCaptureAccess();
      screen.stringValue = granted ? @"屏幕与系统音频录制    已允许" : @"屏幕与系统音频录制    需允许";
      permit.hidden = granted;
      BOOL trusted = AXIsProcessTrusted();


      ax.stringValue = trusted ? @"辅助功能    已允许" : @"辅助功能    需允许";
    };
    refresh();
    auto check = [NSTimer timerWithTimeInterval:1 repeats:YES block:^(NSTimer *){ refresh(); }];
    [NSRunLoop.currentRunLoop addTimer:check forMode:NSModalPanelRunLoopMode];
    auto input = [NSButton checkboxWithTitle:@"允许使用键盘和鼠标操作远端窗口" target:nil action:nil];
    auto connect = [NSButton checkboxWithTitle:@"设备上线时自动融合窗口" target:nil action:nil];
    input.state = control;
    connect.state = automatic;
    put(access,input,rect(0,optionsY,440,24));
    put(access,connect,rect(0,optionsY+30,440,24));
    first.accessoryView = access;
    [first addButtonWithTitle:@"下一步"];
    [first addButtonWithTitle:c.setup ? @"取消" : @"稍后设置"];
    auto step = [first runModal];
    [check invalidate];
    if (step != NSAlertFirstButtonReturn) break;
    if (!requested && !CGPreflightScreenCaptureAccess()) CGRequestScreenCaptureAccess();
    if (!requested && !AXIsProcessTrusted())
      AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)@{
        (__bridge NSString *)kAXTrustedCheckOptionPrompt : @YES
      });

    requested = YES;
    control = input.state;
    automatic = connect.state;
    auto alert = [NSAlert new];
    alert.messageText = @"同步通知";
    alert.informativeText =
        @"第 2 步，共 2 步。发送会将完整内容和验证码共享给直接配对的设备。";
    auto box = [RXPane new];
    BOOL needsAX = !AXIsProcessTrusted();
    box.frame = rect(0, 0, 446, needsAX ? 196 : 60);
    auto recv = [NSButton checkboxWithTitle:@"接收其他设备的通知"
                                     target:nil
                                     action:nil];
    recv.state = c.receive;
    put(box, recv, rect(0, 0, 300, 24));
    if (self.notificationsMissing)
      button(box, @"通知设置", rect(310, 0, 132, 28), self, @selector(openAlerts:));
    auto send = [RXButton new];
    [send setButtonType:NSButtonTypeSwitch];
    send.title = @"发送本机通知";
    send.state = c.send;

    put(box, send, rect(0, 30, 440, 24));
    if (needsAX) {
      auto tip = [RXPane new];
      put(box, tip, rect(0, 68, 446, 86));
      textLabel(tip, @"仅接收时无需辅助功能权限。", 0, 8, 430, 13, YES);
      textLabel(tip, @"可随时在通知设置中调整接收设备和历史保留时间。", 0, 35,
                430, 12, NO, YES);
      send.value = @[ [self permissionCard:box at:68], tip ];
      send.target = self;
      send.action = @selector(toggleSetupSend:);
      [self toggleSetupSend:send];
    }
    alert.accessoryView = box;
    [alert addButtonWithTitle:@"完成"];
    [alert addButtonWithTitle:@"上一步"];
    [alert addButtonWithTitle:c.setup ? @"取消" : @"稍后设置"];
    auto result = [alert runModal];
    c.receive = recv.state;
    c.send = send.state;
    if (result == NSAlertSecondButtonReturn)
      continue;
    if (result != NSAlertFirstButtonReturn)
      break;
    [defaults() setBool:!control forKey:@"onlyView"];
    [defaults() setBool:automatic forKey:@"autoConnect"];
    auto latest = engine().prefs;
    latest.send = c.send;
    latest.receive = c.receive;
    engine().configure(latest);
    if (self.settings) {
      [self applyPreferences];
      [self drawSettings];
    }
    if (c.receive)
      registerAlerts();
    [self checkSharingPermissions];
    return;
  }
  if (!c.setup) {
    c.receive = c.send = false;
    engine().configure(c);
  }
}
- (NSButton *)appCheck:(NSString *)name list:(NSView *)list checked:(BOOL)on {
  for (NSButton *b in list.subviews)
    if ([b.title isEqualToString:name]) {
      b.state = on;
      return b;
    }
  auto b = [NSButton checkboxWithTitle:name target:nil action:nil];
  b.state = on;
  b.toolTip = name;
  int y = (int)list.subviews.count * 28;
  put(list, b, rect(2, y, 410, 28));
  list.frame = rect(0, 0, 414, MAX(180, y + 28));
  return b;
}
- (void)addNoticeApp:(RXButton *)sender {
  NSTextField *field = sender.value[0];
  auto name = notices::appName(notices::bytes(field.stringValue));
  if (name.empty()) {
    NSBeep();
    return;
  }
  auto b = [self appCheck:str(name) list:sender.value[1] checked:YES];
  [b scrollRectToVisible:b.bounds];
  field.stringValue = @"";
}
- (void)noticeApps:(id)sender {
  auto &e = notices::engine();
  auto alert = [NSAlert new];
  alert.messageText = @"应用设置";
  alert.informativeText = @"勾选不发送通知的本机应用。列表显示本次运行中收到通"
                          @"知的应用和已排除的应用。";
  auto box = [RXPane new];
  box.frame = rect(0, 0, 440, 226);
  auto field = [NSTextField new];
  field.placeholderString = @"输入系统通知中显示的应用名称";
  put(box, field, rect(0, 3, 338, 24));
  auto sc = scrollPane(box, rect(0, 40, 440, 184));
  NSView *list = sc.documentView;
  button(box, @"添加", rect(346, 0, 94, 30), self, @selector(addNoticeApp:),
         nil, @[ field, list ]);
  for (auto &name : e.appChoices())
    [self appCheck:str(name) list:list checked:e.prefs.blocked.count(name)];
  alert.accessoryView = box;
  [alert addButtonWithTitle:@"保存"];
  [alert addButtonWithTitle:@"取消"];
  while ([alert runModal] == NSAlertFirstButtonReturn) {
    notices::IDs excluded;
    for (NSButton *b in list.subviews)
      if (b.state)
        excluded.insert(notices::bytes(b.title));
    if (e.saveBlocked(excluded))
      return;
    alert.informativeText = @"排除名单过长，请减少勾选的应用。";
  }
}
- (void)changeNotice:(NSControl *)sender {
  auto c = notices::engine().prefs;
  if (sender.tag == 4)
    c.days = (int)[(NSPopUpButton *)sender selectedTag];
  else {
    BOOL on = [(NSSwitch *)sender state] == NSControlStateValueOn;
    if (sender.tag == 1) c.receive = on;
    else if (sender.tag == 2) c.send = on;
    else if (sender.tag == 3) c.clear = on;
    else {
      auto k = notices::bytes(sender.identifier);
      auto &disabled = sender.tag == 6 ? c.noSend : c.muted;
      if (on) disabled.erase(k);
      else if (c.paired.count(k)) disabled.insert(k);
    }
  }
  notices::engine().configure(c);
  if (sender.tag == 1 && c.receive) notices::registerAlerts();
  if (sender.tag == 2) [self drawSettings];
  [self checkSharingPermissions];
}
- (void)noticeHistory:(id)sender {
  using namespace notices;
  auto a = [NSAlert new];
  a.messageText = @"通知历史";
  auto box = [RXPane new];
  box.frame = rect(0, 0, 540, 380);
  auto search = [NSSearchField new];
  search.placeholderString = @"搜索设备、应用、日期或正文";
  put(box, search, rect(0, 0, 540, 28));
  auto sc = scrollPane(box, rect(0, 40, 540, 340));
  NSView *list = sc.documentView;
  auto entries = engine().history();
  auto draw = ^{
    clearPane(list);
    int y = 0;
    for (auto &e : entries) {
      if (search.stringValue.length &&
          ![str(e.label())
              localizedCaseInsensitiveContainsString:search.stringValue])
        continue;
      auto b = [NSButton checkboxWithTitle:@"" target:nil action:nil];
      b.identifier = str(e.key);
      put(list, b, rect(0, y + 17, 22, 24));
      textLabel(
          list,
          str(e.item.app + "   " + e.device + "   " + e.label().substr(0, 16)),
          28, y + 4, 482, 13, YES);
      auto l = textLabel(list, str(e.item.title + "   " + e.item.body), 28,
                         y + 28, 482, 13);
      l.toolTip = l.stringValue;
      line(list, 28, y + 54, 482);
      y += 56;
    }
    if (!y)
      textLabel(list, @"没有匹配的通知", 12, 20, 460, 13, NO, YES);
    list.frame = rect(0, 0, 516, MAX(y, 340));
  };
  draw();
  auto observer = [NSNotificationCenter.defaultCenter
      addObserverForName:NSControlTextDidChangeNotification
                  object:search
                   queue:nil
              usingBlock:^(NSNotification *) {
                draw();
              }];
  a.informativeText = engine().storageError
                          ? @"无法访问加密历史，请检查钥匙串和存储权限。"
                          : @"删除记录仅影响本机历史，系统通知保持不变。";
  a.accessoryView = box;
  [a addButtonWithTitle:@"完成"];
  [a addButtonWithTitle:@"删除所选"];
  [a addButtonWithTitle:@"清空历史…"];
  auto result = [a runModal];
  [NSNotificationCenter.defaultCenter removeObserver:observer];
  if (result == NSAlertSecondButtonReturn) {
    IDs selected;
    for (NSView *v in list.subviews)
      if ([v isKindOfClass:NSButton.class] && ((NSButton *)v).state)
        selected.insert(bytes(v.identifier));
    engine().erase(selected);
  }
  if (result == NSAlertThirdButtonReturn) {
    auto warn = [NSAlert new];
    warn.messageText = @"清空本机全部通知历史？";
    [warn addButtonWithTitle:@"取消"];
    [warn addButtonWithTitle:@"清空"];
    if ([warn runModal] == NSAlertSecondButtonReturn)
      engine().erase({}, true);
  }
}

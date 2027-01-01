// Manager settings use the same device IDs as the active sessions.
- (void)showShare:(id)sender {
  self.tab = 4;
  [self showSettings:sender];
}
- (void)deviceSettings:(id)sender {
  self.scope = self.peer;
  self.tab = 1;
  [self showSettings:sender];
}
- (void)showSettings:(id)sender {
  if (!self.settings) {
    self.settings = [[NSWindow alloc]
        initWithContentRect:rect(0, 0, 656, 590)
                  styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                    backing:NSBackingStoreBuffered
                      defer:NO];
    self.settings.title = @"Riox 设置";
    self.settings.releasedWhenClosed = NO;
    self.settings.contentView = [RXPane new];
    [self.settings center];
  }
  [self drawSettings];
  [self.settings makeKeyAndOrderFront:nil];
  [NSApp activateIgnoringOtherApps:YES];
}
- (void)applyPreferences {
  for (auto &entry : groups)
    [self configure:str(entry.first)];
  self.mode.selectedSegment = pref(nil, @"list");
  self.statusItem.visible = !self.window.visible || !pref(nil, @"hideMenu");
  [self render];
}
- (void)tabChanged:(NSButton *)b {
  self.tab = b.tag;
  if (self.tab == 7) {
    [self checkLocalNetwork];
    [self checkSharingPermissions];
  }
  [self drawSettings];
}
- (void)changeScope:(NSPopUpButton *)b {
  self.scope = b.selectedItem.representedObject;
  [self drawSettings];
}
- (void)inherit {
  NSArray *keys = self.tab == 1 ? @[ @"autoConnect", @"reconnect" ]
                  : self.tab == 2
                      ? @[ @"ime", @"onlyView", @"resize", @"nativeCommand" ]
                      : @[ @"quality", @"fps" ];
  for (NSString *k in keys)
    [defaults() removeObjectForKey:prefKey(self.scope, k)];
  [self applyPreferences];
  [self drawSettings];
}
- (void)changeSetting:(NSControl *)sender {
  NSString *key = sender.identifier;
  NSInteger val = [sender isKindOfClass:NSSwitch.class]
                      ? [(NSSwitch *)sender state]
                      : [(NSPopUpButton *)sender selectedTag];
  if ([key isEqual:@"login"]) {
    if (@available(macOS 13, *)) {
      NSError *err = nil;
      auto service = SMAppService.mainAppService;
      if (val)
        [service registerAndReturnError:&err];
      else
        [service unregisterAndReturnError:&err];
      if (err)
        notice(@"登录项设置失败", err.localizedDescription);
      else if (service.status == SMAppServiceStatusRequiresApproval)
        [SMAppService openSystemSettingsLoginItems];
    }
  } else {
    [defaults() setInteger:val forKey:key];
    if ([key isEqual:@"shortcut"])
      [self installShortcut];
    if ([key isEqual:@"allApps"]) {
      self.section.selectedSegment = val || ![self favorites].count ? 1 : 0;
      [self filter];
    }
    [self applyPreferences];
  }
  [self drawSettings];
}
- (void)drawSettings {
  NSView *v = self.settings.contentView;
  if (!v)
    return;
  clearPane(v);
  rounded(v, NSColor.underPageBackgroundColor, 0);
  NSArray *titles = @[
    @"通用", @"连接", @"窗口与输入", @"画面", @"共享与隐私", @"剪贴板与音频", @"通知", @"系统权限"
  ];
  NSArray *glyphs = @[
    @"gearshape", @"globe", @"macwindow", @"display", @"lock.shield",
    @"speaker.wave.2", @"bell", @"hand.raised"
  ];
  CGFloat left = 6;
  for (NSUInteger i = 0; i < titles.count; i++) {
    CGFloat width = i == 5 ? 100 : (i == 2 || i == 4) ? 92 : 72;
    auto b = button(v, titles[i], rect(left, 9, width, 60), self,
                    @selector(tabChanged:));
    left += width;
    b.bordered = NO;
    b.tag = i;
    b.image = [symbol(glyphs[i])
        imageWithSymbolConfiguration:
            [NSImageSymbolConfiguration
                configurationWithPointSize:20
                                    weight:NSFontWeightRegular]];
    b.imagePosition = NSImageAbove;
    b.imageScaling = NSImageScaleNone;
    if (self.tab == i) {
      b.contentTintColor = NSColor.controlAccentColor;
      rounded(b, [NSColor.controlAccentColor colorWithAlphaComponent:.12]);
    }
  }
  line(v, 0, 78, 656);
  BOOL scoped = self.tab > 0 && self.tab < 4;
  if (self.scope && !self.names[self.scope])
    self.scope = nil;
  NSString *device = scoped ? self.scope : nil;
  auto group = [&](NSString *title, int y, int h) {
    textLabel(v, title, 30, y, 470, 14, YES);
    auto box = [RXPane new];
    put(v, box, rect(26, y + 29, 604, h));
    rounded(box, NSColor.controlBackgroundColor);
    return box;
  };
  auto option = [&](NSView *box, int y, NSString *title, NSString *key,
                    NSArray *labels = nil, NSArray *values = nil) {
    if (y)
      line(box, 16, y, 572);
    auto name = prefKey(device, key);
    NSInteger value = pref(device, key);
    auto label = textLabel(box, title, 16, y + 13, 332);
    if (device && [defaults() objectForKey:name])
      label.textColor = NSColor.controlAccentColor;
    NSControl *control;
    if (labels) {
      auto p = [NSPopUpButton new];
      [p addItemsWithTitles:labels];
      for (NSUInteger i = 0; i < labels.count; i++)
        [p itemAtIndex:i].tag = values ? [values[i] integerValue] : i;
      [p selectItemWithTag:value];
      put(box, p, rect(346, y + 8, 244, 31));
      control = p;
    } else {
      auto sw = [NSSwitch new];
      sw.state = value ? NSControlStateValueOn : NSControlStateValueOff;
      if ([key isEqual:@"login"]) {
        if (@available(macOS 13, *))
          sw.state =
              SMAppService.mainAppService.status == SMAppServiceStatusEnabled
                  ? NSControlStateValueOn
                  : NSControlStateValueOff;
        else
          sw.enabled = NO;
      }
      put(box, sw, rect(542, y + 10, 44, 27));
      control = sw;
    }
    control.identifier = name;
    control.target = self;
    control.action = @selector(changeSetting:);
    control.accessibilityLabel = title;
    if (self.tab == 4 && self.publisher)
      control.enabled = NO;
  };
  if (scoped) {
    textLabel(v, @"应用于", 30, 106, 85);
    auto p = [NSPopUpButton new];
    [p addItemWithTitle:@"全局默认设置"];
    for (NSString *k in [self orderedPeers]) {
      [p.menu
          addItemWithTitle:
              [NSString stringWithFormat:@"%@（%@）", self.names[k],
                                         [k substringToIndex:MIN(8, k.length)]]
                    action:nullptr
             keyEquivalent:@""];
      p.lastItem.representedObject = k;
      if ([k isEqual:device])
        [p selectItem:p.lastItem];
    }
    put(v, p, rect(95, 100, 316, 34));
    p.target = self;
    p.action = @selector(changeScope:);
    button(v, @"恢复此页默认值", rect(456, 98, 175, 35), self,
           @selector(inherit))
        .enabled = device != nil;
    textLabel(v,
              device ? @"蓝色项目已为这台设备单独设置，其余沿用全局设置。"
                     : @"仅影响未单独设置该项目的设备。",
              31, 147, 585, 13, NO, YES);
  }
  switch (self.tab) {
  case 0: {
    auto a = group(@"启动与退出", 100, 150);
    option(a, 0, @"登录时启动 Riox", @"login");
    option(a, 48, @"管理窗口打开时隐藏菜单栏图标", @"hideMenu");
    line(a, 16, 96, 572);
    textLabel(
        a, @"关闭管理窗口后保留菜单栏和融合窗口。退出时如有融合窗口，先询问。",
        16, 112, 570, 13, NO, YES);
    auto b = group(@"浏览与启动", 305, 240);
    option(b, 0, @"默认窗口视图", @"list", @[ @"定期更新的缩略图", @"列表" ]);
    option(b, 48, @"默认应用视图", @"allApps", @[ @"收藏优先", @"全部应用" ]);
    option(b, 96, @"显示设备角标", @"badges");
    option(b, 144, @"打开应用启动器", @"shortcut",
           @[ @"关闭", @"⌃ ⌥ 空格", @"⌘ ⌥ 空格" ]);
    line(b,16,192,572);
    textLabel(b,@"应用通知",16,205,330);
    button(b,@"应用设置…",rect(446,200,142,32),self,@selector(noticeApps:));
    break;
  }
  case 1: {
    auto a = group(@"融合连接", 195, 96);
    option(a, 0, @"设备上线时自动融合", @"autoConnect");
    option(a, 48, @"连接中断后自动重试", @"reconnect");
    textLabel(v, @"手动断开后，本次运行期间不会自动连接该设备。", 32, 345, 560,
              13, NO, YES);
    break;
  }
  case 2: {
    auto a = group(@"远程操作", 195, 192);
    option(a, 0, @"仅查看，停用远程输入", @"onlyView");
    option(a, 48, @"使用本机输入法提交文字", @"ime");
    option(a, 96, @"同步窗口尺寸到远端", @"resize");
    option(a, 144, @"将 Command 键作为远端系统键", @"nativeCommand");
    textLabel(v, @"实际控制权限由共享方决定。", 32, 437, 570, 13, NO, YES);
    break;
  }
  case 3: {
    auto a = group(@"融合窗口", 195, 96);
    option(a, 0, @"允许接收的编码", @"quality",
           @[ @"自动（含 PyroWave）", @"仅无损分块", @"H.264 与无损分块" ]);
    option(a, 48, @"每台设备的帧率上限", @"fps",
           @[ @"15 fps", @"30 fps", @"50 fps" ], @[ @15, @30, @50 ]);
    textLabel(v, @"缩略图每 10 秒更新一次，可见的融合窗口保持实时显示。", 30,
              346, 586, 13, NO, YES);
    break;
  }
  case 6: {
    auto c = notices::engine().prefs;
    bool needs = c.send && !AXIsProcessTrusted();
    auto a = group(@"通知同步",94,192);
    button(v,@"设置向导…",rect(496,87,134,30),self,@selector(noticeWizard:));
    auto toggle = [&](NSView *parent, int y, NSString *label, int tag, bool on, NSString *peer=nil) {
      if(y) line(parent,16,y,560);
      textLabel(parent,label,16,y+12,500);
      auto sw = [NSSwitch new];
      sw.tag = tag;
      sw.identifier = peer;
      sw.accessibilityLabel = label;
      sw.state = on;
      sw.target = self;
      sw.action = @selector(changeNotice:);
      put(parent,sw,rect(536,y+10,44,27));
    };
    toggle(a,0,@"接收其他设备的通知",1,c.receive);
    toggle(a,48,@"发送本机通知给直接配对的设备（包括验证码）",2,c.send);
    toggle(a,96,@"手动清除时同步清除原通知",3,c.clear);
    line(a,16,144,572);
    textLabel(a,@"历史保留时间",16,157,300);
    auto p = [NSPopUpButton new];
    [p addItemsWithTitles:@[@"不保存",@"1 天",@"7 天",@"30 天"]];
    NSArray *days = @[@0,@1,@7,@30];
    for (int i=0;i<4;i++) [p itemAtIndex:i].tag = [days[i] integerValue];
    [p selectItemWithTag:c.days];
    p.tag = 4;
    p.target = self;
    p.action = @selector(changeNotice:);
    put(a,p,rect(346,152,244,31));
    if(needs) [self permissionCard:v at:320].frame = rect(105,320,446,128);
    int y = needs ? 452 : 330;
    int h = 544-y;
    auto b = group(@"设备通知权限",y,h);
    NSView *doc = scrollPane(b,rect(0,0,604,h)).documentView;
    int offset = 0;
    for(auto &k:c.paired) {
      auto key = str(k);
      NSString *device = self.names[key] ?: key;
      toggle(doc,offset,[@"接收自  " stringByAppendingString:device],5,!c.muted.count(k),key);
      offset+=46;
      toggle(doc,offset,[@"发送给  " stringByAppendingString:device],6,!c.noSend.count(k),key);
      offset+=46;
    }
    if(!offset) textLabel(doc,@"暂无已配对的设备",16,12,460,13,NO,YES);
    doc.frame = rect(0,0,580,MAX(h,offset));
    break;
  }
  case 5: {
    auto a = group(@"剪贴板", 94, 144);
    option(a, 0, @"同步范围", @"sync.global",
           @[ @"当前焦点窗口", @"所有控制设备" ]);
    option(a, 48, @"内存历史", @"sync.history",
           @[ @"20 条，64 MiB", @"50 条，256 MiB" ]);
    option(a, 96, @"发送前确认", @"sync.limit",
           @[ @"1 GiB", @"100 MiB", @"500 MiB" ]);
    auto b = group(@"音频默认值", 284, 144);
    option(b, 0, @"音频编码", @"sync.defaultCodec",
           @[ @"自动", @"PCM", @"FLAC", @"Opus" ]);
    option(b, 48, @"默认关闭声音同步", @"sync.silent");
    option(b, 96, @"保留源设备播放", @"sync.local");
    textLabel(v, @"跨设备剪切保留源文件。整机声音需要在源设备确认。", 30, 472,
              586, 13, NO, YES);
    break;
  }
  case 7: {
    auto box = group(@"系统权限", 98, 240);
    auto row = [&](int y, NSString *name, NSString *detail, NSString *pane, BOOL granted) {
      if (y) line(box, 16, y, 572);
      textLabel(box, name, 16, y + 6, 420, 14, YES);
      textLabel(box, detail, 16, y + 30, 423, 12, NO, YES);
      auto jump = button(box, @"打开设置…", rect(450, y + 13, 138, 32), self,
                         pane ? @selector(openPrivacy:) : @selector(openAlerts:),
                         nil, pane);
      jump.enabled = !granted;
      jump.accessibilityLabel = [@"打开系统设置中的" stringByAppendingString:name];
    };
    const BOOL screen = CGPreflightScreenCaptureAccess();
    const BOOL control = AXIsProcessTrusted();
    // Discovery can stay ready after the network helper loses access.
    bool network = self.networkReady;
    for (const auto &[key, group] : groups)
      if (group->lastError.find("no route to host") != std::string::npos)
        network = false;
    row(0, @"屏幕与系统音频录制", screen
        ? @"已允许共享本机窗口和声音" : @"共享本机窗口需要此权限，开启后可能需要重启 Riox", @"ScreenCapture", screen);
    row(60, @"辅助功能", control
        ? @"已允许远程操作和读取本机通知" : @"允许对方操作本机窗口或发送本机通知时需要", @"Accessibility", control);
    row(120, @"本地网络", self.networkReady && !network ? @"连接失败，请检查本地网络权限"
        : (self.networkState ?: @"用于发现和连接局域网设备"), @"LocalNetwork", network);
    row(180, @"通知", self.notificationsAllowed ? @"已允许显示来自其他设备的通知"
        : @"要显示其他设备的通知，请允许 Riox 发送通知", nil, self.notificationsAllowed);
    auto card = [self permissionCard:v at:390 forNetwork:YES];
    card.settingsButton.enabled = !(control && network);
    [card setFrameOrigin:NSMakePoint(105,390)];
    textLabel(v, @"更新后若提示缺少权限，请先确认系统设置中授权的是当前安装的 Riox。", 32, 538, 570, 13, NO, YES);
    break;
  }
  case 4: {
    button(v, @"系统权限…", rect(490, 87, 140, 32), self, @selector(repairSharing:));
    auto a = group(@"共享本机", 94, 72);
    picture(a, NSApp.applicationIconImage, rect(12, 9, 54, 54));
    textLabel(a,
              NSHost.currentHost.localizedName
                  ?: NSProcessInfo.processInfo.hostName,
              78, 10, 448, 16, YES);
    auto info = textLabel(
        a,
        self.sharingError
            ?: (self.publisher ? @"重启后自动恢复共享。修改权限和规则前请先关闭共享。"
                               : @"在「添加设备」确认配对并选择授权后自动共享。"),
        78, 39, 450, 12, NO, YES);
    info.toolTip = info.stringValue;
    auto sw = [NSSwitch new];
    sw.state = self.publisher ? NSControlStateValueOn : NSControlStateValueOff;
    sw.target = self;
    sw.action = @selector(toggleShare:);
    put(a, sw, rect(542, 21, 44, 28));
    auto b = group(@"设备访问权限", 214, 110);
    auto sc = scrollPane(b, b.bounds);
    NSView *doc = sc.documentView;
    int y = 0;
    for (NSString *k in [self orderedPeers]) {
      auto chip = [RXPane new];
      put(doc, chip, rect(16, y + 10, 30, 30));
      rounded(chip, NSColor.controlAccentColor, 7);
      picture(chip, badge(k), rect(5, 5, 20, 20)).contentTintColor =
          NSColor.whiteColor;
      textLabel(doc, self.names[k], 60, y + 5, 300, 14, YES);
      textLabel(doc, k, 60, y + 26, 321, 11, NO, YES).toolTip = k;
      auto p = [NSPopUpButton new];
      [p addItemsWithTitles:@[ @"不允许", @"仅查看", @"控制，按全局设置启动", @"全部授权", @"查看与控制" ]];
      [p selectItemAtIndex:pref(k, @"access")];
      p.identifier = prefKey(k, @"access");
      p.target = self;
      p.action = @selector(changeSetting:);
      p.enabled = !self.publisher;
      put(doc, p, rect(390, y + 9, 186, 32));
      y += 52;
    }
    if (!y) {
      textLabel(doc, @"暂无可授权的设备，请先添加设备。", 16, 13, 520, 14, NO,
                YES);
      y = 52;
    }
    doc.frame = rect(0, 0, 580, y);
    auto c = group(@"共享范围", 377, 144);
    option(c, 0, @"发布应用", @"only",
           @[ @"所有可见的桌面应用", @"仅发布指定应用" ]);
    line(c, 16, 48, 572);
    textLabel(c, @"应用列表与窗口黑名单", 16, 61, 332);
    button(c, @"编辑规则…", rect(446, 55, 142, 32), self, @selector(editRules:))
        .enabled = !self.publisher;
    option(c, 96, @"允许按全局设置的设备远程启动应用", @"allowLaunch");
    break;
  }
  }
}
- (void)editRules:(id)sender {
  auto a = [NSAlert new];
  a.messageText = @"编辑共享规则";
  a.informativeText =
      @"每项可用英文逗号分隔。应用使用 Bundle ID（可运行 rioxd local "
      @"查看）。黑名单优先。标题、进程和窗口规则只限制画面共享。";
  auto box = [RXPane new];
  box.frame = rect(0, 0, 490, 280);
  NSArray *keys = @[
    @"--publish", @"--deny", @"--deny-title", @"--deny-process",
    @"--deny-window", @"--app-dir"
  ];
  NSArray *labels = @[
    @"指定应用", @"禁止的应用", @"标题包含", @"进程名", @"窗口 ID", @"应用目录"
  ];
  auto fields = [NSMutableArray array];
  for (int i = 0; i < keys.count; i++) {
    textLabel(box, labels[i], 0, 46 * i + 6, 115);
    auto field = [NSTextField new];
    field.stringValue =
        [[defaults() arrayForKey:keys[i]] componentsJoinedByString:@", "]
            ?: @"";
    put(box, field, rect(110, 46 * i, 375, 29));
    [fields addObject:field];
  }
  a.accessoryView = box;
  [a addButtonWithTitle:@"保存"];
  [a addButtonWithTitle:@"取消"];
  if ([a runModal] != NSAlertFirstButtonReturn)
    return;
  for (int i = 0; i < keys.count; i++) {
    auto list = [NSMutableArray array];
    for (NSString *part in
         [[fields[i] stringValue] componentsSeparatedByString:@","]) {
      auto value = [part stringByTrimmingCharactersInSet:
                             NSCharacterSet.whitespaceAndNewlineCharacterSet];
      if (value.length)
        [list addObject:value];
    }
    [defaults() setObject:list forKey:keys[i]];
  }
}
- (void)stopSharing {
  for (NSTask *task : {self.publisher, self.launcher}) {
    task.terminationHandler = nil;
    if (task.running)
      [task terminate];
  }
  self.publisher = nil;
  self.launcher = nil;
  self.sharedPeers = nil;
}
- (NSTask *)startHelper:(NSArray *)args {
  auto task = [NSTask new];
  task.executableURL = [NSBundle.mainBundle.bundleURL
      URLByAppendingPathComponent:@"Contents/Helpers/rioxd"];
  task.arguments = args;
  // The pipe closes if the manager exits unexpectedly. No standalone CLI is
  // affected.
  task.standardInput = [NSPipe pipe];
  NSMutableDictionary *environment =
      [NSProcessInfo.processInfo.environment mutableCopy];
  environment[@"RIOX_WATCH_STDIN"] = @"1";
  task.environment = environment;
  __weak Manager *owner = self;
  task.terminationHandler = ^(NSTask *ended) {
    dispatch_async(dispatch_get_main_queue(), ^{
      Manager *m = owner;
      if (!m || (ended != m.publisher && ended != m.launcher))
        return;
      [m stopSharing];
      m.sharingError = @"共享服务已停止，请检查网络连接、录屏权限及服务占用。";
      [m layout];
      [m drawSettings];
    });
  };
  NSError *error = nil;
  if (![task launchAndReturnError:&error]) {
    self.sharingError = error.localizedDescription;
    return nil;
  }
  return task;
}
- (void)toggleShare:(NSSwitch *)sender {
  self.sharingError = nil;
  self.waitingForScreen = NO;
  if (self.publisher) {
    [defaults() removeObjectForKey:@"activeSharePeers"];
    [self stopSharing];
  } else
    [self startSharingFor:nil];
  [self layout];
  [self drawSettings];
}
- (void)startSharingFor:(NSSet *)scope {
  NSMutableArray *share = [NSMutableArray arrayWithObject:@"share"],
                 *serve = [NSMutableArray arrayWithObject:@"serve"];
  auto allowed = [NSMutableArray array];
  for (NSString *k in self.names) {
    if (scope && ![scope containsObject:k]) continue;
    NSInteger access = pref(k, @"access");
    if (access >= 1 && access <= 4)
      [allowed addObject:k];
    if (access >= 2 && access <= 4) {
      [share addObjectsFromArray:@[ @"--trust", k ]];
      if (access == 3 || (access == 2 && pref(nil, @"allowLaunch")))
        [serve addObjectsFromArray:@[ @"--trust", k ]];
    } else if (access == 1)
      [share addObjectsFromArray:@[ @"--trust-view-only", k ]];
  }
  if (share.count == 1) {
    self.sharingError = @"请先允许至少一台设备访问。";
    return;
  }
  auto limit = pref(nil, @"sync.limit");
  if (limit)
    [share addObjectsFromArray:@[
      @"--file-confirm-mib", limit == 1 ? @"100" : @"500"
    ]];
  BOOL launch = serve.count > 1;
  if (launch) {
    NSArray *dirs = [defaults() arrayForKey:@"--app-dir"];
    auto alert = [NSAlert new];
    alert.messageText = @"允许远程浏览和启动应用？";
    alert.informativeText =
        dirs.count ? @"有控制权的设备可浏览指定目录，启动允许的应用。"
                   : @"未限制应用目录。有控制权的设备可浏览当前账户可访问的整个"
                     @"系统目录，启动允许的应用。";
    [alert addButtonWithTitle:@"取消"];
    [alert addButtonWithTitle:@"允许"];
    if (!scope && [alert runModal] != NSAlertSecondButtonReturn)
      return;
    for (NSString *dir in dirs)
      [serve addObjectsFromArray:@[ @"--app-dir", dir ]];
  }
  if (pref(nil, @"only")) {
    if (![defaults() arrayForKey:@"--publish"].count) {
      self.sharingError = @"请先在「编辑规则」中指定应用。";
      return;
    }
    [share addObject:@"--only"];
  }
  for (NSString *key in @[
         @"--publish", @"--deny", @"--deny-title", @"--deny-process",
         @"--deny-window"
       ]) {
    if ([key isEqual:@"--publish"] && !pref(nil, @"only"))
      continue;
    for (NSString *value in [defaults() arrayForKey:key]) {
      [share addObjectsFromArray:@[ key, value ]];
      if ([key isEqual:@"--publish"] || [key isEqual:@"--deny"])
        [serve addObjectsFromArray:@[ key, value ]];
    }
  }
  if (!CGPreflightScreenCaptureAccess() && !CGRequestScreenCaptureAccess()) {
    self.waitingForScreen = scope && allowed.count;
    if (self.waitingForScreen)
      [defaults() setObject:allowed forKey:@"activeSharePeers"];
    self.sharingError = @"请在系统设置中允许 Riox 录制屏幕后重新打开应用。";
    [self checkSharingPermissions];
    return;
  }
  self.waitingForScreen = NO;
  self.sharingError = nil;
  self.publisher = [self startHelper:share];
  if (self.publisher)
    self.sharedPeers = allowed;
  if (self.publisher && launch) {
    self.launcher = [self startHelper:serve];
    if (!self.launcher)
      [self stopSharing];
  }
  if (self.publisher)
    [defaults() setObject:allowed forKey:@"activeSharePeers"];
}

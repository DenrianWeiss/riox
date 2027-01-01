- (void)addDevice:(id)sender {
  using Pair = riox::pairing::Dialog;
  auto p = riox::pairing::listener.take();
  if (!p) return;
  if (p->page == Pair::Verify) [NSApp activateIgnoringOtherApps:YES];
  while (p->page != Pair::Done) {
    auto alert = [NSAlert new];
    alert.messageText = str(p->title);
    alert.informativeText = str(p->body);
    auto choices =
        [[NSPopUpButton alloc] initWithFrame:NSMakeRect(0, 0, 328, 28)
                                   pullsDown:NO];
    bool home = p->page == Pair::Home;
    auto source = [RXNearby new];
    auto table = [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, 340, 136)];
    auto other = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(0, 0, 155, 28)
                                            pullsDown:NO];
    auto reload = ^{
      NSString *old =
          table.selectedRow >= 0 ? source.addresses[table.selectedRow] : nil;
      auto names = [NSMutableArray array], ips = [NSMutableArray array];
      for (auto &t : p->targets) {
        [names addObject:str(t.name)];
        [ips addObject:str(t.address)];
      }
      source.names = names;
      source.addresses = ips;
      [table reloadData];
      if (names.count) {
        NSUInteger row = old ? [ips indexOfObject:old] : NSNotFound;
        [table selectRowIndexes:[NSIndexSet indexSetWithIndex:row == NSNotFound
                                                                  ? 0
                                                                  : row]
            byExtendingSelection:NO];
      }
    };
    if (home) {
      auto box = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 350, 208)];
      auto scroll =
          [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 70, 350, 138)];
      scroll.hasVerticalScroller = YES;
      scroll.borderType = NSBezelBorder;
      auto col = [[NSTableColumn alloc] initWithIdentifier:@"device"];
      col.width = 328;
      [table addTableColumn:col];
      table.headerView = nil;
      table.rowHeight = 44;
      table.dataSource = source;
      table.delegate = source;
      scroll.documentView = table;
      [box addSubview:scroll];
      auto local = [NSTextField
          wrappingLabelWithString:[@"本机  "
                                      stringByAppendingString:str(p->local)]];
      local.selectable = YES;
      local.font = [NSFont systemFontOfSize:11];
      local.textColor = NSColor.secondaryLabelColor;
      local.frame = NSMakeRect(2, 33, 344, 31);
      [box addSubview:local];
      [other addItemsWithTitles:@[
        @"附近设备", @"输入 IP", @"保存邀请文件", @"打开邀请文件"
      ]];
      [box addSubview:other];
      alert.accessoryView = box;
      reload();
    } else if (p->page == Pair::Verify) {
      for (auto &s : p->choices)
        [choices addItemWithTitle:str(s)];
      alert.accessoryView = choices;
    }
    NSTextField *address = nil;
    if (p->page == Pair::Manual) {
      address = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 328, 26)];
      address.stringValue = str(p->address);
      address.placeholderString = str(Pair::placeholder);
      alert.accessoryView = address;
      alert.window.initialFirstResponder = address;
    }
    NSButton *ok = nil;
    if (!p->action.empty()) {
      ok = [alert addButtonWithTitle:str(p->action)];
      ok.enabled = !home || !p->targets.empty();
      if (p->page == Pair::Verify)
        ok.keyEquivalent = @"";
    }
    auto cancel = [alert addButtonWithTitle:@"取消"];
    cancel.keyEquivalent = @"\033";
    auto timer = [NSTimer
        timerWithTimeInterval:0.35
                      repeats:YES
                        block:^(NSTimer *timer) {
                          if (home) {
                            ok.enabled = other.indexOfSelectedItem > 0 ||
                                         table.selectedRow >= 0;
                            ok.title = other.indexOfSelectedItem > 0 ? @"继续"
                                                                     : @"配对";
                          }
                          auto previous = p->page;
                          if (!p->tick())
                            return;
                          if (p->page != previous) {
                            [NSApp stopModalWithCode:77];
                            return;
                          }
                          reload();
                          ok.enabled = other.indexOfSelectedItem > 0 ||
                                       table.selectedRow >= 0;
                          alert.informativeText = str(p->body);
                        }];
    [NSRunLoop.currentRunLoop addTimer:timer forMode:NSModalPanelRunLoopMode];
    auto result = [alert runModal];
    [timer invalidate];
    if (result == 77)
      continue;
    if (!ok || result != NSAlertFirstButtonReturn)
      return;
    int index = (int)choices.indexOfSelectedItem;
    if (home) {
      switch (other.indexOfSelectedItem) {
      case 1:
        index = Pair::byIP;
        break;
      case 2:
        index = Pair::saveFile;
        break;
      case 3:
        index = Pair::openFile;
        break;
      default:
        index = (int)table.selectedRow;
        break;
      }
    }
    std::filesystem::path path;
    if (address)
      p->address = address.stringValue.UTF8String;
    if (p->page == Pair::Home &&
        (index == Pair::saveFile || index == Pair::openFile)) {
      NSSavePanel *panel = index == Pair::saveFile ? NSSavePanel.savePanel
                                                   : NSOpenPanel.openPanel;
      if (index == Pair::saveFile)
        panel.nameFieldStringValue = @"Riox.rioxinvite";
      panel.allowedContentTypes =
          @[ [UTType typeWithFilenameExtension:@"rioxinvite"] ];
      if ([panel runModal] != NSModalResponseOK)
        return;
      path = panel.URL.fileSystemRepresentation;
    }
    p->proceed(index, path);
  }
  notices::engine().pair(p->id, p->all);
  if (p->all) notices::registerAlerts();
  NSString *peer = str(p->id);
  self.names[peer] = str(p->name);
  [defaults() setInteger:p->access == 2 ? 4 : p->access
                  forKey:prefKey(peer, @"access")];
  if (p->access) {
    auto active = [NSMutableSet setWithArray:self.sharedPeers ?: @[]];
    [active addObject:peer];
    [self stopSharing];
    self.sharingError = nil;
    [self startSharingFor:active];
    if (self.sharingError) {
      auto alert = [NSAlert new];
      alert.messageText = @"设备已配对，共享未启动";
      alert.informativeText = self.sharingError;
      [alert runModal];
    }
  }
  [self layout];
  [self fetch:YES];
}

#pragma once
@interface RXBrowser
    : NSWindowController <NSTableViewDataSource, NSTableViewDelegate>
@property(copy) NSString *peer;
@property(strong) NSMutableArray *path;
@property(copy) NSArray *rows;
@property(strong) NSTableView *list;
@property(strong) NSTextField *location, *status;
@property(strong) NSButton *back, *open;
@property BOOL busy;
@end
@implementation RXBrowser
- (instancetype)initWithDevice:(NSString *)peer label:(NSString *)name {
  auto w = [[NSWindow alloc]
      initWithContentRect:rect(0, 0, 610, 472)
                styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                  backing:NSBackingStoreBuffered
                    defer:NO];
  self = [super initWithWindow:w];
  if (!self)
    return nil;
  w.title = [@"浏览应用目录 — " stringByAppendingString:name];
  w.releasedWhenClosed = NO;
  self.peer = peer;
  self.path = [NSMutableArray array];
  auto root = [RXPane new];
  w.contentView = root;
  self.back =
      button(root, @"上一级", rect(14, 12, 85, 32), self, @selector(up:));
  self.location = textLabel(root, @"", 107, 18, 480, 14, YES);
  self.location.lineBreakMode = NSLineBreakByTruncatingHead;
  auto scroll = scrollPane(root, rect(18, 55, 574, 360));
  scroll.drawsBackground = YES;
  self.list = [NSTableView new];
  self.list.headerView = nil;
  self.list.rowHeight = 31;
  self.list.usesAlternatingRowBackgroundColors = YES;
  auto col = [[NSTableColumn alloc] initWithIdentifier:@"entry"];
  col.width = 540;
  [self.list addTableColumn:col];
  self.list.delegate = self;
  self.list.dataSource = self;
  self.list.target = self;
  self.list.doubleAction = @selector(activate:);
  scroll.documentView = self.list;
  self.status = textLabel(root, @"", 18, 433, 440, 13, NO, YES);
  self.open = button(root, @"打开", rect(485, 425, 108, 34), self,
                     @selector(activate:));
  self.open.keyEquivalent = @"\r";
  [w center];
  [self fetch:nil];
  return self;
}
- (NSInteger)numberOfRowsInTableView:(NSTableView *)table {
  return self.rows.count;
}
- (NSView *)tableView:(NSTableView *)table
    viewForTableColumn:(NSTableColumn *)column
                   row:(NSInteger)i {
  auto row = [RXPane new];
  NSArray *item = self.rows[i];
  picture(row, symbol([item[0] hasPrefix:@"d"] ? @"folder.fill" : @"app"),
          rect(6, 5, 22, 21))
      .contentTintColor = NSColor.controlAccentColor;
  textLabel(row, item[1], 38, 5, 487);
  return row;
}
- (void)up:(id)sender {
  if (self.busy || !self.path.count)
    return;
  [self.path removeLastObject];
  [self fetch:nil];
}
- (void)activate:(id)sender {
  NSInteger i = self.list.selectedRow;
  if (self.busy || i < 0 || i >= self.rows.count)
    return;
  NSArray *item = self.rows[i];
  if ([item[0] hasPrefix:@"d"]) {
    [self.path addObject:item];
    [self fetch:nil];
  } else
    [self fetch:item[0]];
}
- (void)fetch:(NSString *)app {
  self.busy = YES;
  self.back.enabled = self.open.enabled = NO;
  self.status.stringValue = app ? @"正在启动…" : @"正在读取目录…";
  NSMutableArray *parts = [NSMutableArray arrayWithObject:@"目标机"];
  for (NSArray *entry in self.path)
    [parts addObject:entry[1]];
  self.location.stringValue = [parts componentsJoinedByString:@" / "];
  NSString *token = app ?: (self.path.count ? self.path.lastObject[0] : @"");
  if (!app) {
    self.rows = @[];
    [self.list reloadData];
  }
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    auto list = [NSMutableArray array];
    NSString *err = nil;
    try {
      if (app)
        riox::openEntry(self.peer.UTF8String, token.UTF8String);
      else
        for (auto &[id, name] :
             riox::browse(self.peer.UTF8String, token.UTF8String))
          [list addObject:@[ str(id), str(name) ]];
    } catch (const std::exception &e) {
      err = str(e.what());
    }
    [list sortUsingComparator:^NSComparisonResult(NSArray *a, NSArray *b) {
      BOOL da = [a[0] hasPrefix:@"d"], db = [b[0] hasPrefix:@"d"];
      if (da != db)
        return da ? NSOrderedAscending : NSOrderedDescending;
      return [a[1] localizedStandardCompare:b[1]];
    }];
    dispatch_async(dispatch_get_main_queue(), ^{
      self.busy = NO;
      self.back.enabled = self.path.count > 0;
      if (!app) {
        self.rows = list;
        [self.list reloadData];
        if (list.count)
          [self.list scrollRowToVisible:0];
      }
      self.open.enabled = self.rows.count > 0;
      self.status.stringValue =
          err          ? @"无法访问，请检查目标机版本、目录和启动权限"
          : app        ? @"已请求启动"
          : list.count ? @"双击进入目录或启动应用"
                       : @"没有可启动的程序";
      self.status.toolTip = err;
    });
  });
}
@end

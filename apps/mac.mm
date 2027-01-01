#include <cmath>
#include <atomic>
#include "notifications/mac.hpp"
#include "network.hpp"
#include "pairing.hpp"
#include "sync_controls.hpp"
#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <ServiceManagement/ServiceManagement.h>
#import <Carbon/Carbon.h>
#import <Network/Network.h>
#import <dns_sd.h>
#include "mac_controls.hpp"
#include "mac_network_settings.hpp"
#include "mac_nearby.hpp"

static NSString *str(const std::string &s) {
  return [NSString stringWithUTF8String:s.c_str()] ?: @"";
}
static NSString *remoteError(const std::string &reason, bool apps) {
  if (reason.rfind("UNKNOWN_SERVICE", 0) == 0)
    return apps ? @"对方未开启应用启动服务，请在对方的 Riox 中开启共享并允许启动应用"
                : @"请在对方的 Riox 中开启窗口共享";
  if (reason.rfind("ACCESS_DENIED", 0) == 0)
    return apps ? @"请在对方的 Riox 中允许本机启动应用"
                : @"请在对方的 Riox 中允许本机查看窗口";
  return str(reason);
}
static NSImage *badge(NSString *peer) {
  auto custom =
      [defaults() dataForKey:[@"badge." stringByAppendingString:peer]];
  if (custom)
    return [[NSImage alloc] initWithData:custom];
  NSImage *im = [[NSImage imageNamed:@"device-desktop"] copy]
                    ?: symbol(@"desktopcomputer");
  [im setTemplate:YES];
  return im;
}
#include "mac_view.hpp"
#include "mac_dock.hpp"
#include "mac_browser.hpp"

using DeviceGroups = std::map<std::string, std::unique_ptr<riox::Group>>;
@interface Manager : NSObject <NSApplicationDelegate, NSWindowDelegate,
                               UNUserNotificationCenterDelegate, NSMenuDelegate, NSSearchFieldDelegate> {
  DeviceGroups groups;
  NSMutableDictionary<NSArray *, RXDockEntry *> *dockApps;
  EventHotKeyRef hotKey;
}
@property(strong) RXBrowser *browser;
@property(strong) RXButton *browse;
@property(strong) NSWindow *window, *settings;
@property(strong) NSButton *restoreButton, *repair;
@property(strong) nw_browser_t networkProbe;
@property(copy) NSString *networkState;
@property BOOL networkReady, waitingForScreen, notificationsAllowed, networkDenied, notificationsMissing, checkingPermissions;
@property(strong) NSStatusItem *statusItem;
@property(strong) NSScrollView *devices, *windows, *catalog;
@property(strong) RXPane *root, *content, *side;

@property(strong) NSVisualEffectView *sidebar;
@property(strong) NSSearchField *search;
@property(strong) NSSegmentedControl *mode, *section;
@property(strong) RXButton *fuse, *edit, *info, *output, *clipButton,
    *audioButton;
@property(strong) NSTextField *heading, *detail, *status;
@property(strong) NSMutableDictionary<NSString *, NSString *> *names;
@property(strong) NSSet<NSString *> *online;
@property(strong) NSMutableDictionary<NSString *, NSImage *> *icons;
@property(strong) NSMutableDictionary<NSNumber *, NSImageView *> *previews;
@property(strong) NSMutableSet<NSString *> *manuallyClosed;
@property(copy) NSString *peer, *message, *signature, *scope;
@property(copy) NSArray *apps, *rows;
@property NSUInteger generation, deviceGeneration, tab, frames;
@property BOOL checkedSharing, editing, collapsed, refreshing, retryApps;
@property(strong) NSTask *publisher, *launcher;
@property(copy) NSString *sharingError;
@property(copy) NSArray *sharedPeers;
- (void)showSettings:(id)sender;
- (void)drawSettings;
- (void)stopSharing;
- (void)startSharingFor:(NSSet *)scope;
- (void)showManager:(id)sender;
- (void)refresh;
- (void)render;
- (void)loadApps;
- (void)applyPreferences;
- (void)installShortcut;
@end

static OSStatus shortcutHandler(EventHandlerCallRef, EventRef, void *ctx) {
  [NSApp sendAction:@selector(findApps:) to:(__bridge Manager *)ctx from:nil];
  return noErr;
}
@implementation Manager
- (void)applicationDidFinishLaunching:(NSNotification *)n {
  [defaults() registerDefaults:@{
    @"fps" : @50,
    @"ime" : @YES,
    @"resize" : @YES,
    @"badges" : @YES,
    @"shortcut" : @1,
    @"reconnect" : @YES
  }];
  dockApps = [NSMutableDictionary dictionary];
  self.names = [NSMutableDictionary dictionary];
  self.icons = [NSMutableDictionary dictionary];
  self.manuallyClosed = [NSMutableSet set];
  self.previews = [NSMutableDictionary dictionary];
  self.apps = @[];
  self.rows = @[];
  [self setupMenu];
  EventTypeSpec spec = {kEventClassKeyboard, kEventHotKeyPressed};
  InstallApplicationEventHandler(shortcutHandler, 1, &spec,
                                 (__bridge void *)self, nullptr);
  [self installShortcut];
  auto style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
               NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable |
               NSWindowStyleMaskFullSizeContentView;
  self.window = [[NSWindow alloc] initWithContentRect:rect(0, 0, 1004, 624)
                                            styleMask:style
                                              backing:NSBackingStoreBuffered
                                                defer:NO];
  self.window.title = @"Riox";
  self.window.titleVisibility = NSWindowTitleHidden;
  self.window.titlebarAppearsTransparent = YES;
  self.window.releasedWhenClosed = NO;
  self.window.contentMinSize = NSMakeSize(780, 525);
  self.root = [RXPane new];
  self.window.contentView = self.root;
  self.window.delegate = self;
  self.sidebar = [NSVisualEffectView new];
  self.sidebar.material = NSVisualEffectMaterialSidebar;
  self.sidebar.blendingMode = NSVisualEffectBlendingModeBehindWindow;
  [self.root addSubview:self.sidebar];
  auto side = self.side = [RXPane new];
  [self.sidebar addSubview:side];
  self.devices = scrollPane(side, NSZeroRect);
  self.content = [RXPane new];
  rounded(self.content, NSColor.controlBackgroundColor, 0);
  [self.root addSubview:self.content];
  self.windows = scrollPane(self.content, NSZeroRect);
  self.catalog = scrollPane(self.content, NSZeroRect);
  self.search = [NSSearchField new];
  self.search.placeholderString = @"搜索应用";
  self.search.delegate = self;
  self.search.sendsWholeSearchString = YES;
  self.search.target = self;
  self.search.action = @selector(openFirst);
  [self.content addSubview:self.search];
  self.mode = segments(self.content, @[ @"缩略图", @"列表" ],
                       [defaults() integerForKey:@"list"], NSZeroRect, self,
                       @selector(changeView:));
  [self.mode setImage:symbol(@"square.grid.2x2.fill", @"缩略图") forSegment:0];
  [self.mode setLabel:@"" forSegment:0];
  [self.mode setImage:symbol(@"list.bullet", @"列表") forSegment:1];
  [self.mode setLabel:@"" forSegment:1];
  self.section = segments(self.content, @[ @"★ 收藏", @"应用", @"系统工具" ], 1,
                          NSZeroRect, self, @selector(filter));
  self.clipButton = button(self.content, @"剪贴板设置与历史记录", NSZeroRect,
                           self, @selector(syncPanel:), @"doc.on.clipboard");
  self.audioButton = button(self.content, @"音频设置", NSZeroRect, self,
                            @selector(syncPanel:), @"speaker.wave.2");
  self.output = button(self.content, @"完整虚拟屏", NSZeroRect, self,
                       @selector(toggleOutput));
  self.fuse =
      button(self.content, @"融合", NSZeroRect, self, @selector(toggleFusion));
  self.info = button(self.content, @"设备信息与标志", NSZeroRect, self,
                     @selector(editBadge:), @"info.circle");
  self.browse = button(self.content, @"浏览目录…", NSZeroRect, self,
                       @selector(browseFiles:));
  self.edit = button(self.content, @"编辑收藏", NSZeroRect, self,
                     @selector(editFavorites));
  self.heading = textLabel(self.content, @"", 0, 0, 300, 21, YES);
  self.detail = textLabel(self.content, @"", 0, 0, 300, 13, NO, YES);
  self.restoreButton = button(self.content, @"全部恢复", rect(148, 96, 84, 30), self, @selector(restoreWindows:));
  self.repair = button(self.content, @"检查共享权限", NSZeroRect, self,
                       @selector(repairSharing:));
  self.repair.hidden = YES;
  self.status = textLabel(self.content, @"", 0, 0, 300, 12, NO, YES);
  [self layout];
  [self.window center];
  [self showManager:nil];
  notices::engine().setup();
  UNUserNotificationCenter.currentNotificationCenter.delegate=self;
  notices::restoreMirrorTitles();
  notices::openPeer=[self](auto p){NSString*k=str(p);[self showManager:nil];if(self.names[k]){[self selectPeer:k];if(![self current])[self connect:k];}};
  [self checkLocalNetwork];
  [self refresh];
  if(!notices::engine().prefs.setup)[self noticeWizard:nil];
  notices::engine().start();
  [self checkSharingPermissions];
  auto noticeTimer = [NSTimer timerWithTimeInterval:2 repeats:YES block:^(NSTimer*){notices::poll();}];
  [NSRunLoop.mainRunLoop addTimer:noticeTimer forMode:NSRunLoopCommonModes];
  [NSTimer scheduledTimerWithTimeInterval:1. / 60
                                   target:self
                                 selector:@selector(tick:)
                                 userInfo:nil
                                  repeats:YES];
  [NSTimer scheduledTimerWithTimeInterval:12
                                   target:self
                                 selector:@selector(checkDevices:)
                                 userInfo:nil
                                  repeats:YES];
}
- (void)setupMenu {
  auto main = [NSMenu new];
  auto app = [NSMenu new];
  auto edit = [NSMenu new];
  [main addItem:[NSMenuItem new]];
  [main itemAtIndex:0].submenu = app;
  menuEntry(app, @"关于 Riox", NSApp, @selector(orderFrontStandardAboutPanel:));
  menuEntry(app, @"设置…", self, @selector(showSettings:), @",");
  menuEntry(app, @"打开管理窗口", self, @selector(showManager:), @"0");
  menuEntry(app, @"隐藏 Riox", NSApp, @selector(hide:), @"h");
  [app addItem:NSMenuItem.separatorItem];
  menuEntry(app, @"退出 Riox", NSApp, @selector(terminate:), @"q");
  edit.title = @"编辑";
  [main addItem:[NSMenuItem new]];
  [main itemAtIndex:1].submenu = edit;
  menuEntry(edit, @"剪切", nil, @selector(cut:), @"x");
  menuEntry(edit, @"复制", nil, @selector(copy:), @"c");
  menuEntry(edit, @"粘贴", nil, @selector(paste:), @"v");
  menuEntry(edit, @"全选", nil, @selector(selectAll:), @"a");
  menuEntry(edit, @"搜索应用", self, @selector(findApps:), @"f");
  auto window = [NSMenu new];
  window.title = @"窗口";
  [main addItem:[NSMenuItem new]];
  [main itemAtIndex:2].submenu = window;
  menuEntry(window, @"关闭", nil, @selector(performClose:), @"w");
  menuEntry(window, @"最小化", nil, @selector(performMiniaturize:), @"m");
  NSApp.mainMenu = main;
  self.statusItem = [NSStatusBar.systemStatusBar
      statusItemWithLength:NSVariableStatusItemLength];
  self.statusItem.button.image = menuIcon();
  self.statusItem.button.toolTip = @"Riox";
  auto menu = [NSMenu new];
  menu.delegate = self;
  self.statusItem.menu = menu;
}
- (void)installShortcut {
  if (hotKey) {
    UnregisterEventHotKey(hotKey);
    hotKey = nullptr;
  }
  NSInteger key = [defaults() integerForKey:@"shortcut"];
  if (!key)
    return;
  EventHotKeyID ident = {'RioX', 1};
  OSStatus result = RegisterEventHotKey(
      kVK_Space, key == 1 ? (controlKey | optionKey) : (cmdKey | optionKey),
      ident, GetApplicationEventTarget(), 0, &hotKey);
  if (result) {
    [defaults() setInteger:0 forKey:@"shortcut"];
    notice(@"启动器快捷键不可用", @"请在设置中选择其他组合。");
  }
}
- (void)menuNeedsUpdate:(NSMenu *)m {
  [m removeAllItems];
  menuEntry(m, @"打开管理窗口", self, @selector(showManager:));
  menuEntry(m, @"启动远程应用…", self, @selector(findApps:));
  [m addItem:NSMenuItem.separatorItem];
  for (auto &[key, g] : groups) {
    NSString *peer = str(key);
    auto item = menuEntry(m,
                          [NSString stringWithFormat:@"%@    %zu 个窗口",
                                                     self.names[peer] ?: peer,
                                                     g->views.size()],
                          nil, nullptr);
    item.image = badge(peer);
    item.image.size = NSMakeSize(17, 17);
    auto sub = [NSMenu new];
    item.submenu = sub;
    for (auto &[id, v] : g->views)
      menuEntry(sub, str(v->title()), self, @selector(menuFocus:), @"",
                @[ peer, @(id) ]);
    if (!g->views.empty())
      [sub addItem:NSMenuItem.separatorItem];
    menuEntry(sub, @"管理设备", self, @selector(managePeer:), @"", peer);
    menuEntry(sub, @"断开融合", self, @selector(disconnectMenu:), @"", peer);
  }
  if (!groups.empty())
    [m addItem:NSMenuItem.separatorItem];
  menuEntry(m, self.publisher.running ? @"共享本机（已开启）" : @"共享本机…",
            self, @selector(showShare:));
  menuEntry(m, @"设置…", self, @selector(showSettings:), @",");
  menuEntry(m, @"退出 Riox", NSApp, @selector(terminate:), @"q");
}
- (void)managePeer:(NSMenuItem *)sender {
  [self showManager:nil];
  [self selectPeer:sender.representedObject];
}
- (void)disconnectMenu:(NSMenuItem *)sender {
  [self disconnect:sender.representedObject];
}
- (void)menuFocus:(NSMenuItem *)sender {
  NSArray *value = sender.representedObject;
  [self focus:value[1] device:value[0]];
}
- (void)showManager:(id)sender {
  [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
  if (self.content)
    [self render];
  self.statusItem.visible = !pref(nil, @"hideMenu");
  [self.window makeKeyAndOrderFront:nil];
  [NSApp activateIgnoringOtherApps:YES];
}
- (BOOL)applicationShouldHandleReopen:(NSApplication *)app
                    hasVisibleWindows:(BOOL)flag {
  [self showManager:nil];
  return YES;
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app {
  return NO;
}
- (BOOL)windowShouldClose:(NSWindow *)window {
  if (window != self.window)
    return YES;
  self.statusItem.visible = YES;
  [window orderOut:nil];
  [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
  return NO;
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app {
  NSUInteger count = 0;
  for (auto &entry : groups)
    count += entry.second->views.size();
  if (count) {
    auto a = [NSAlert new];
    a.messageText = @"退出 Riox？";
    a.informativeText = [NSString
        stringWithFormat:@"将断开 %lu 个融合窗口。远端应用会继续运行。",
                         (unsigned long)count];
    [a addButtonWithTitle:@"取消"];
    [a addButtonWithTitle:@"退出 Riox"];
    [NSApp activateIgnoringOtherApps:YES];
    if ([a runModal] != NSAlertSecondButtonReturn)
      return NSTerminateCancel;
  }
  return NSTerminateNow;
}
- (void)applicationWillTerminate:(NSNotification *)n {
  [self stopSharing];
  [dockApps removeAllObjects];
  groups.clear();
  if (hotKey)
    UnregisterEventHotKey(hotKey);
}
- (void)findApps:(id)sender {
  [self showManager:nil];
  self.section.selectedSegment = 1;
  [self filter];
  [self.window makeFirstResponder:self.search];
  [self.search selectText:nil];
}
- (void)windowDidResize:(NSNotification *)note {
  if (note.object == self.window && self.search)
    [self layout];
}
- (void)collapse {
  self.collapsed = !self.collapsed;
  [self layout];
}
- (void)layout {
  CGFloat w = self.root.bounds.size.width, h = self.root.bounds.size.height,
          sw = self.collapsed ? 0 : 242;
  self.sidebar.hidden = self.collapsed;
  self.sidebar.frame = rect(0, 0, sw, h);
  NSView *side = self.side;
  side.frame = self.sidebar.bounds;
  self.content.frame = rect(sw, 0, w - sw, h);
  w -= sw;
  for (NSView *v in side.subviews.copy)
    if (v != self.devices)
      [v removeFromSuperview];
  for (NSView *v in self.content.subviews.copy)
    if (v.tag == 78 || [v.identifier isEqual:@"layout"])
      [v removeFromSuperview];
  if (sw) {
    textLabel(side,
              NSHost.currentHost.localizedName
                  ?: NSProcessInfo.processInfo.hostName,
              22, 57, 204, 16, YES);
    textLabel(side, @"本机", 22, 85, 192, 12, NO, YES);
    button(side, @"添加设备…", rect(130, 76, 94, 30), self, @selector(addDevice:));
    self.devices.frame = rect(10, 116, 222, h - 229);
    line(side, 20, h - 110, 202);
    button(side, @"共享本机", rect(14, h - 99, 114, 32), self,
           @selector(showShare:));
    textLabel(side, self.publisher.running ? @"已开启" : @"已关闭", 158, h - 93,
              70, 12, NO, YES);
    button(side, @"设置…", rect(14, h - 51, 98, 32), self,
           @selector(showSettings:));
    button(side, @"重新发现设备", rect(186, h - 51, 36, 30), self,
           @selector(refresh), @"arrow.clockwise");
  }
  auto sidebarToggle = button(sw ? side : self.content, @"显示或隐藏设备栏",
                              rect(sw ? 191 : 80, 15, 37, 30), self,
                              @selector(collapse), @"sidebar.left");
  sidebarToggle.tag = 78;
  CGFloat start = sw ? 30 : 132;
  self.heading.frame = rect(start, 20, w - start - 260, 32);
  self.detail.frame = rect(start, 55, w - start - 220, 22);
  self.repair.frame = rect(w - 212, 57, 190, 30);
  self.fuse.frame = rect(w - 132, 25, 109, 33);
  button(self.content, @"通知历史",rect(w-250,24,32,32),self,@selector(noticeHistory:),@"bell").tag=78;
  self.info.frame = rect(w - 170, 24, 32, 32);
  button(self.content, @"刷新", rect(w - 210, 24, 32, 32), self,
         @selector(refresh), @"arrow.clockwise")
      .tag = 78;
  textLabel(self.content, @"已打开的窗口", 30, 102, 200, 17, YES).tag = 78;
  self.output.frame = rect(w - 237, 96, 108, 30);
  self.mode.frame = rect(w - 119, 96, 91, 30);
  CGFloat split = round(h * 0.575);
  self.windows.frame = rect(26, 139, w - 52, split - 146);
  auto sep = [NSBox new];
  sep.boxType = NSBoxSeparator;
  put(self.content, sep, rect(30, split, w - 60, 1));
  sep.identifier = @"layout";
  self.section.frame = rect(27, split + 16, 252, 32);
  self.search.frame = rect(w - 282, split + 16, 251, 30);
  self.catalog.frame = rect(26, split + 61, w - 52, h - split - 113);
  self.status.frame = rect(30, h - 36, w - 290, 23);
  self.browse.frame = rect(w - 240, h - 44, 108, 33);
  self.edit.frame = rect(w - 133, h - 44, 110, 33);
  [self render];
}
- (void)checkDevices:(NSTimer *)timer {
  if (!self.refreshing)
    [self fetch:NO];
}
- (void)refresh {
  [self fetch:YES];
}
- (void)fetch:(BOOL)force {
  NSUInteger token = ++self.deviceGeneration;
  self.refreshing = YES;
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    auto names = [NSMutableDictionary dictionary];
    auto online = [NSMutableSet set];
    NSString *error = nil;
    try {
      std::set<std::string> connected;
      for (auto &[key, name] : riox::networkDevices([NSBundle.mainBundle.bundleURL URLByAppendingPathComponent:@"Contents/Helpers"].fileSystemRepresentation, &connected)) {
        names[str(key)] = str(name);
        if (connected.count(key))
          [online addObject:str(key)];
      }
    } catch (const std::exception &e) {
      error = @"暂时无法连接本机网络，请稍后刷新";
    }
    dispatch_async(dispatch_get_main_queue(), ^{
      if (token != self.deviceGeneration)
        return;
      self.refreshing = NO;
      if (error) {
        self.message = error;
        self.status.stringValue = error;
        self.status.toolTip = error;
        if (!self.peer)
          [self render];
        return;
      }
      for (auto it = groups.begin(); it != groups.end();) {
        if (!names[str(it->first)])
          it = groups.erase(it);
        else
          ++it;
      }
      BOOL changed =
          ![self.names isEqual:names] || ![self.online isEqual:online];
      self.names = names;
      self.online = online;
      riox::Items members;
      for (NSString *key in names)
        members[notices::bytes(key)] = notices::bytes(names[key]);
      notices::engine().membership(members);
      // Wait for a successful member list, including paired offline devices.
      if (!self.checkedSharing) {
        self.checkedSharing = YES;
        NSArray *saved = [defaults() arrayForKey:@"activeSharePeers"];
        if (saved.count && !self.publisher) {
          NSMutableSet *peers = [NSMutableSet setWithArray:saved];
          [peers intersectSet:[NSSet setWithArray:names.allKeys]];
          if (peers.count)
            [self startSharingFor:peers];
          else
            [defaults() removeObjectForKey:@"activeSharePeers"];
          [self layout];
        }
      }
      if (self.publisher && changed) {
        for (NSString *k in self.sharedPeers)
          if (!names[k]) {
            [defaults() removeObjectForKey:@"activeSharePeers"];
            [self stopSharing];
            self.sharingError = @"已授权设备被移除，已停止共享。";
            [self layout];
            break;
          }
      }
      if (changed && self.settings.visible)
        [self drawSettings];
      for (NSString *k in online)
        if (pref(k, @"autoConnect") &&
            ![self.manuallyClosed containsObject:k] &&
            !groups.count(k.UTF8String))
          [self connect:k];
      if (!self.peer || !names[self.peer]) {
        NSString *first = groups.empty() ? nil : str(groups.begin()->first);
        [self selectPeer:first ?: [self orderedPeers].firstObject];
      } else if (force || changed || (self.retryApps && self.window.visible && [online containsObject:self.peer])) {
        [self render];
        [self loadApps];
      }
    });
  });
}
- (NSArray *)orderedPeers {
  return [self.names.allKeys
      sortedArrayUsingComparator:^NSComparisonResult(NSString *a, NSString *b) {
        BOOL aa = [self.online containsObject:a],
             bb = [self.online containsObject:b];
        if (aa != bb)
          return aa ? NSOrderedAscending : NSOrderedDescending;
        return [self.names[a] localizedStandardCompare:self.names[b]];
      }];
}
- (void)selectDevice:(RXClick *)area {
  [self selectPeer:area.value];
}
- (void)selectPeer:(NSString *)peer {
  ++self.generation;
  self.peer = peer;
  [self.icons removeAllObjects];
  self.retryApps = NO;
  self.message = nil;
  self.editing = NO;
  self.search.stringValue = @"";
  self.section.selectedSegment =
      [defaults() integerForKey:@"allApps"] || ![self favorites].count ? 1 : 0;
  self.apps = @[];
  self.rows = @[];
  self.signature = nil;
  [self.windows.contentView scrollToPoint:NSZeroPoint];
  [self.catalog.contentView scrollToPoint:NSZeroPoint];
  [self render];
  [self loadApps];
}
- (riox::Group *)current {
  if (!self.peer)
    return nullptr;
  auto it = groups.find(self.peer.UTF8String);
  return it == groups.end() ? nullptr : it->second.get();
}
- (void)connect:(NSString *)peer {
  if (!peer || groups.count(peer.UTF8String))
    return;
  [self.manuallyClosed removeObject:peer];
  groups[peer.UTF8String] = std::make_unique<riox::Group>(
      peer.UTF8String, self.names[peer].UTF8String);
  [self configure:peer];
}
- (void)disconnect:(NSString *)peer {
  [self.manuallyClosed addObject:peer];
  groups.erase(peer.UTF8String);
  [self render];
}
- (void)syncPanel:(NSButton *)sender {
  auto g = [self current];
  if (!g)
    return;
  auto cfg = g->link->sync;
  riox::SyncControls panel(cfg, sender == self.audioButton,
                           [peer = self.peer](std::string k, int v) {
                             [defaults() setInteger:v
                                             forKey:str(riox::SyncControls::key(
                                                        peer.UTF8String, k))];
                           });
  NSMenu *menu = [NSMenu new];
  if (sender == self.audioButton) {
    auto item = [NSMenuItem new];
    auto slider = [NSSlider sliderWithValue:cfg->volume.load()
                                   minValue:0
                                   maxValue:100
                                     target:self
                                     action:@selector(syncVolume:)];
    slider.frame = NSMakeRect(0, 0, 190, 28);
    item.view = slider;
    [menu addItem:item];
  }
  for (auto &entry : panel.items) {
    auto action = entry.second;
    menuEntry(menu, str(entry.first), self, @selector(syncChoice:), @"", ^{
      action();
    });
  }
  [menu popUpMenuPositioningItem:nil
                      atLocation:NSMakePoint(0, NSHeight(sender.bounds))
                          inView:sender];
}
- (void)syncChoice:(NSMenuItem *)item {
  void (^fn)(void) = item.representedObject;
  fn();
}
- (void)syncVolume:(NSSlider *)slider {
  auto g = [self current];
  if (!g)
    return;
  g->link->sync->volume = slider.intValue;
  [defaults()
      setInteger:slider.intValue
          forKey:str(riox::SyncControls::key(self.peer.UTF8String, "volume"))];
}
- (void)toggleOutput {
  auto g = [self current];
  if (g && g->link->privacyStatus()) {
    auto link = g->link;
    auto menu = [NSMenu new];
    if (link->outputAvailable)
      menuEntry(menu, link->wantOutput ? @"窗口融合" : @"完整虚拟屏", self, @selector(syncChoice:), @"", ^{
        link->wantOutput = !link->wantOutput;
      });
    auto state = link->privacyStatus();
    if (state == 1 || state == 2)
      menuEntry(menu, state == 2 ? @"关闭对方隐私屏" : @"遮住对方屏幕并暂停对方键鼠", self, @selector(syncChoice:), @"", ^{
        link->privacyRequest = state == 2 ? 1 : 2;
      });
    else
      [menu addItemWithTitle:@"隐私屏已退出或不可用" action:nil keyEquivalent:@""];
    [menu popUpMenuPositioningItem:nil atLocation:NSMakePoint(0, NSHeight(self.output.bounds)) inView:self.output];
    return;
  }
  if (g && g->link->outputAvailable)
    g->link->wantOutput = !g->link->wantOutput;
  [self render];
}
- (void)toggleFusion {
  if (!self.peer)
    return;
  if ([self current])
    [self disconnect:self.peer];
  else {
    [self connect:self.peer];
    [self render];
  }
}
- (void)configure:(NSString *)peer {
  auto it = groups.find(peer.UTF8String);
  if (it == groups.end())
    return;
  auto &g = *it->second;
  g.link->retry = pref(peer, @"reconnect");
  auto quality = pref(peer, @"quality");
  g.link->codecMask = quality == 1   ? riox::Lossless
                      : quality == 2 ? riox::Lossless | riox::H264
                                     : riox::Lossless | riox::H264 | riox::Wave;
  g.link->intervalMs =
      std::ceil(1000.0 / std::clamp<NSInteger>(pref(peer, @"fps"), 10, 50));
  BOOL only = pref(peer, @"onlyView");
  if (only && !g.link->receiveOnly)
    for (auto &entry : g.views)
      entry.second->emitEvent(riox::Release);
  g.link->receiveOnly = only;
  riox::SyncControls::load(*g.link->sync, [peer](std::string k, int v) {
    NSString *name = str(riox::SyncControls::key(peer.UTF8String, k));
    return [defaults() objectForKey:name] ? (int)[defaults() integerForKey:name]
                                          : v;
  });
  for (auto &entry : g.views)
    [self configureView:static_cast<MacView *>(entry.second.get()) peer:peer];
}
- (void)configureView:(MacView *)view peer:(NSString *)key {
  view->setBadge(pref(key, @"badges") ? key : nil);
  view->configure(pref(key, @"ime"), pref(key, @"resize"),
                  pref(key, @"nativeCommand"));
}
- (NSMenu *)applicationDockMenu:(NSApplication *)app {
  auto menu = [NSMenu new];
  [self menuNeedsUpdate:menu];
  return menu;
}
- (void)syncDock {
  auto stale = [NSMutableSet setWithArray:dockApps.allKeys];
  auto visited = [NSMutableSet set];
  __weak Manager *weak = self;
  for (auto &[peer, group] : groups) {
    for (auto &[wid, view] : group->views) {
      if (view->separated) continue;
      NSString *app = str(view->s.window.app);
      NSArray *key = @[str(peer), app];
      if ([visited containsObject:key]) continue;
      [visited addObject:key];
      [stale removeObject:key];
      RXDockEntry *entry = dockApps[key];
      if (!entry && dockApps.count < 24) {
        NSString *title = [app stringByReplacingOccurrencesOfString:@"\\" withString:@"/"].lastPathComponent;
        if ([title.lowercaseString hasSuffix:@".exe"] || [title hasSuffix:@".desktop"])
          title = title.stringByDeletingPathExtension;
        else if ([title containsString:@"."])
          title = [title componentsSeparatedByString:@"."].lastObject;
        if ([app containsString:@"!"] && ![app containsString:@"\\"]) {
          // Packaged Windows ID: package_publisher!entry.
          title = [[[app componentsSeparatedByString:@"!"].firstObject
                    componentsSeparatedByString:@"_"].firstObject
                    componentsSeparatedByString:@"."].lastObject;
          if ([str(peer) isEqual:self.peer])
            for (NSArray *item in self.apps)
              if ([item[0] isEqual:app]) { title = item[1]; break; }
        }
        auto label = [NSString stringWithFormat:@"%@ — %@", title, str(group->label)];
        entry = [[RXDockEntry alloc] initWithLabel:label];
        if (!entry) continue;
        __block uint64_t last = 0;
        __block double previous = 0;
        entry.action = ^(char command) {
          Manager *owner = weak;
          if (!owner) return;
          auto i = owner->groups.find([key[0] UTF8String]);
          if (i == owner->groups.end()) return;
          double now = NSProcessInfo.processInfo.systemUptime;
          if (command == 'D' || command == 'S') {
            i->second->detachTask([&](const riox::View &v) {
              return v.s.window.app == [key[1] UTF8String];
            }, command == 'D');
            return;
          }
          if (command != 'F' || now - previous < .3) return;
          previous = now;
          uint64_t first = 0, next = 0;
          for (auto &[id, v] : i->second->views) {
            if (v->separated || v->s.window.app != [key[1] UTF8String]) continue;
            if (!first) first = id;
            if (!next && id > last) next = id;
          }
          if (first) {
            last = next ? next : first;
            [owner focus:@(last) device:key[0]];
          }
        };
        dockApps[key] = entry;
      }
      [entry updateImage:dockArtwork(*group, *view)
                           ?: NSApp.applicationIconImage];
    }
  }
  [dockApps removeObjectsForKeys:stale.allObjects];
}
- (void)tick:(NSTimer *)timer {
  BOOL redraw = NO;
  auto failed = [NSMutableArray array];
  constexpr int seconds = 10;
  ++self.frames;
  if (self.frames % 300 == 0 && self.window.visible && (!self.repair.hidden || self.networkDenied))
    [self checkSharingPermissions];
  if (self.frames % 15 == 0 && !NSApp.modalWindow && riox::pairing::listener.incoming())
    [self addDevice:nil];
  for (auto &[key, g] : groups) {
    auto count = g->views.size();
    auto error = g->lastError;
    g->tick([&, key = key] {
      auto view = std::make_unique<MacView>();
      [self configureView:view.get() peer:str(key)];
      return view;
    });
    if (!g->link->retry && !g->lastError.empty())
      [failed addObject:str(key)];
    if (self.frames % 6 == 0)
      for (auto &entry : g->views)
        static_cast<MacView *>(entry.second.get())->updateVisibility(seconds);
    if (self.retryApps && !error.empty() && g->lastError.empty() &&
        [self.peer isEqual:str(key)])
      [self loadApps];
    if (count != g->views.size() || error != g->lastError)
      redraw = YES;
  }
  for (NSString *key in failed)
    [self disconnect:key];
  if (redraw || self.frames % 30 == 0) [self syncDock];
  if (!self.window.visible || self.window.miniaturized)
    return;
  if (self.frames % 10 && !redraw)
    return;
  auto g = [self current];
  NSMutableString *sig = [NSMutableString string];
  if (g)
    [sig appendFormat:@"output%d%d%d", int(g->link->privacyStatus()), int(g->link->outputAvailable.load()),
                      int(g->link->wantOutput.load())];
  for (auto &pair : groups)
    [sig appendFormat:@"%@/%zu/%@", str(pair.first), pair.second->views.size(),
                      str(pair.second->lastError)];
  if (g)
    for (auto &[wid, v] : g->views)
      [sig appendFormat:@"%d/%@/%@/%d/%p/%d", int(v->separated), @(wid), str(v->s.window.title),
                        v->s.control, v->s.icon.get(), bool(v->s.pixels)];
  if (![self.signature isEqual:sig]) {
    self.signature = sig;
    [self render];
  }
  if (!g || !self.previews.count)
    return;
  double now = NSProcessInfo.processInfo.systemUptime;

  for (auto &[wid, v] : g->views) {
    NSImageView *pic = self.previews[@(wid)];
    if (!pic || NSIsEmptyRect(pic.visibleRect))
      continue;
    auto view = static_cast<MacView *>(v.get());
    auto pixels = v->s.pixels;
    if (!pixels) {
      pic.image = view->thumbnail = nil;
      continue;
    }
    if (view->thumbnail && now < view->nextPreview) {
      pic.image = view->thumbnail;
      continue;
    }
    view->nextPreview = now + seconds;
    auto size = pic.bounds.size;
    auto thumb = [NSImage
         imageWithSize:size
               flipped:NO
        drawingHandler:^BOOL(NSRect r) {
          auto cs = CGColorSpaceCreateDeviceRGB();
          auto provider = CGDataProviderCreateWithData(
              nullptr, pixels->bgra.data(), pixels->bgra.size(), nullptr);
          auto image = CGImageCreate(
              pixels->w, pixels->h, 8, 32, pixels->w * 4, cs,
              kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst, provider,
              nullptr, false, kCGRenderingIntentDefault);
          CGFloat scale =
              std::min(r.size.width / pixels->w, r.size.height / pixels->h);
          CGFloat w = pixels->w * scale, h = pixels->h * scale;
          CGContextDrawImage(
              NSGraphicsContext.currentContext.CGContext,
              rect((r.size.width - w) / 2, (r.size.height - h) / 2, w, h),
              image);
          CGImageRelease(image);
          CGDataProviderRelease(provider);
          CGColorSpaceRelease(cs);
          return YES;
        }];
    auto bitmap = [[NSImage alloc] initWithSize:size];
    [bitmap lockFocus];
    [thumb drawInRect:rect(0, 0, size.width, size.height)];
    [bitmap unlockFocus];
    pic.image = view->thumbnail = bitmap;
  }
}
- (void)render {
  NSView *doc = self.devices.documentView;
  clearPane(doc);
  CGFloat y = 0;
  for (int part = 0; part < 2; part++) {
    BOOL first = YES;
    for (NSString *k in [self orderedPeers]) {
      auto it = groups.find(k.UTF8String);
      bool active = it != groups.end();
      if (active != (part == 0))
        continue;
      if (first) {
        textLabel(doc, active ? @"融合中" : @"其他设备", 12, y, 195, 12, YES,
                  YES);
        y += 26;
        first = NO;
      }
      auto row = clickArea(doc, rect(0, y, 220, 56), self,
                           @selector(selectDevice:), k);
      row.toolTip = k;
      if ([k isEqual:self.peer])
        rounded(row, [NSColor.controlAccentColor colorWithAlphaComponent:.15]);
      auto chip = [RXPane new];
      put(row, chip, rect(11, 12, 32, 32));
      rounded(chip,
              active ? NSColor.controlAccentColor : NSColor.systemGrayColor, 8);
      picture(chip, badge(k), rect(5, 5, 22, 22)).contentTintColor =
          NSColor.whiteColor;
      textLabel(row, self.names[k], 54, 6, 132, 14, YES);
      NSString *state =
          active ? (it->second->lastError.empty() ? @"已连接" : @"正在重连")
          : [self.online containsObject:k] ? @"在线"
                                           : @"离线";
      textLabel(
          row,
          [NSString stringWithFormat:@"%@   %@", state,
                                     [k substringToIndex:MIN(8, k.length)]],
          54, 29, 141, 12, NO, YES);
      if (active) {
        auto b = textLabel(
            row, [NSString stringWithFormat:@"%zu", it->second->views.size()],
            184, 16, 26, 13, YES);
        b.alignment = NSTextAlignmentCenter;
        b.textColor = NSColor.controlAccentColor;
      }
      y += 59;
    }
    if (!first)
      y += 15;
  }
  if (!self.names.count) {
    textLabel(doc, @"暂无设备", 12, 5, 186, 14, YES, YES);
    y = 50;
  }
  doc.frame = rect(0, 0, 220, y);
  auto g = [self current];
  self.heading.stringValue =
      self.peer ? (self.names[self.peer] ?: self.peer) : @"远程设备";
  self.browse.enabled = self.peer != nil;
  self.fuse.enabled = self.info.enabled = self.peer != nil;
  self.fuse.title = g ? @"断开融合" : @"融合";
  self.fuse.bezelColor = g ? nil : NSColor.controlAccentColor;
  self.detail.stringValue = !self.peer ? @"请选择要连接的设备"
                            : !g       ? @"未融合"
                            : !g->lastError.empty() ? remoteError(g->lastError, false)
                            : g->views.empty()      ? @"等待共享窗口"
                            : g->views.begin()->second->s.control
                                ? @"已融合，可控制"
                                : @"已融合，仅查看";
  self.detail.toolTip = self.detail.stringValue;
  self.restoreButton.hidden = !g || !g->hasSeparated();
  self.clipButton.hidden = self.audioButton.hidden = !g;
  self.output.hidden = !g || (!g->link->outputAvailable && !g->link->privacyStatus());
  self.clipButton.frame = rect(self.content.bounds.size.width - (self.output.hidden ? 190 : 318),96,32,30);
  self.audioButton.frame = rect(self.content.bounds.size.width - (self.output.hidden ? 152 : 280),96,32,30);
  self.output.title = g && g->link->privacyStatus() ? (g->link->privacyStatus() == 2 ? @"隐私屏已开" : g->link->privacyStatus() == 3 ? @"隐私屏已停" : @"显示选项") : g && g->link->wantOutput ? @"窗口融合" : @"完整虚拟屏";
  self.mode.enabled = g != nullptr;
  [self renderWindows];
  [self renderApps];
}
- (void)changeView:(NSSegmentedControl *)sender {
  [defaults() setInteger:sender.selectedSegment forKey:@"list"];
  [self renderWindows];
}
- (void)renderWindows {
  auto g = [self current];
  NSView *doc = self.windows.documentView;
  clearPane(doc);
  [self.previews removeAllObjects];
  CGFloat w = self.windows.contentSize.width;
  if (!g || g->views.empty()) {
    doc.frame = rect(0, 0, w, 100);
    picture(doc, symbol(@"macwindow"), rect(w / 2 - 20, 15, 40, 34))
        .contentTintColor = NSColor.tertiaryLabelColor;
    auto l = textLabel(doc,
                       !self.peer ? @"点击“添加设备”与另一台电脑配对"
                       : !g       ? @"点击“融合”以显示这台设备的窗口"
                       : g->lastError.empty() ? @"等待源端打开共享窗口"
                                              : remoteError(g->lastError, false),
                       5, 60, w - 10, 14, NO, YES);
    l.alignment = NSTextAlignmentCenter;
    return;
  }
  BOOL list = self.mode.selectedSegment == 1;
  int cols = list ? 1 : std::max(2, int(w / 223)), i = 0;
  CGFloat cw = floor(w / cols),
          height =
              list ? 55
                   : std::max(
                         140.,
                         std::min(205., self.windows.bounds.size.height - 5));
  for (auto &[wid, v] : g->views) {
    auto row = clickArea(
        doc, rect((i % cols) * cw + 5, (i / cols) * height, cw - 10, height),
        self, @selector(focusRow:), @(wid));
    CGFloat top = list ? 5 : height - 52;
    if (!list) {
      auto pic = picture(row, nil, rect(0, 0, cw - 12, top - 8));
      rounded(pic, NSColor.controlBackgroundColor, 9);
      self.previews[@(wid)] = pic;
      if (!v->s.pixels)
        textLabel(row, @"源窗口暂停", 0, top / 2 - 18, cw - 12, 13, NO, YES)
            .alignment = NSTextAlignmentCenter;
    }
    picture(row, static_cast<MacView *>(v.get())->displayIcon(),
            rect(0, top, 36, 36));
    NSString *title = str(v->s.window.title);
    if (!title.length)
      title = str(v->s.window.app);
    row.toolTip = title;
    textLabel(row, title, 43, top, cw - (v->separated ? 111 : 95), 13, YES);
    NSString *appName = str(v->s.window.app);
    for (NSArray *item in self.apps)
      if ([item[0] isEqual:appName]) {
        appName = item[1];
        break;
      }
    textLabel(row, v->separated ? @"已分离" : appName, 43, top + 19, cw - 95, 11, NO, YES);
    if (v->separated)
      button(row, @"恢复", rect(cw - 62, top + 3, 52, 29), self,
             @selector(detachRow:), nil, @(wid));
    else button(row, @"分离，保留源窗口", rect(cw - 44, top + 3, 30, 29), self,
           @selector(detachRow:), @"rectangle.portrait.and.arrow.right",
           @(wid));
    i++;
  }
  doc.frame = rect(0, 0, w, ((i + cols - 1) / cols) * height);
}
- (void)focus:(NSNumber *)wid device:(NSString *)peer {
  auto g = groups.find(peer.UTF8String);
  if (g == groups.end())
    return;
  auto it = g->second->views.find(wid.unsignedLongLongValue);
  if (it != g->second->views.end())
    static_cast<MacView *>(it->second.get())->focus();
}
- (void)focusRow:(RXClick *)row {
  [self focus:row.value device:self.peer];
}
- (void)restoreWindows:(id)sender {
  if (auto g = [self current]) g->restoreAll();
  [self render];
}
- (void)detachRow:(RXButton *)sender {
  auto g = [self current];
  NSNumber *wid = sender.value;
  if (!g)
    return;
  auto it = g->views.find(wid.unsignedLongLongValue);
  if (it != g->views.end()) {
    if (it->second->separated) [self focus:wid device:self.peer];
    else it->second->emitEvent(riox::Detach);
    [self render];
  }
}
- (void)browseFiles:(id)sender {
  if (!self.peer)
    return;
  [self.browser close];
  self.browser = [[RXBrowser alloc] initWithDevice:self.peer
                                             label:self.names[self.peer]];
  [self.browser showWindow:nil];
}
- (void)loadApps {
  NSString *peer = self.peer;
  if (!peer)
    return;
  NSUInteger generation = ++self.generation;
  self.apps = @[];
  [self filter];
  self.retryApps = NO;
  self.status.stringValue = @"正在获取应用…";
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    NSMutableArray *list = [NSMutableArray array];
    auto catalog = std::make_shared<riox::Items>();
    NSString *error = nil;
    try {
      *catalog = riox::remoteApps(peer.UTF8String);
      for (const auto &[key, name] : *catalog)
        [list addObject:@[ str(key), str(name) ]];
    } catch (const std::exception &e) {
      error = remoteError(e.what(), true);
    }
    [list sortUsingComparator:^NSComparisonResult(NSArray *a, NSArray *b) {
      return [a[1] localizedStandardCompare:b[1]];
    }];
    dispatch_async(dispatch_get_main_queue(), ^{
      if (generation != self.generation)
        return;
      self.retryApps = error != nil;
      self.apps = list;
      self.message = error;
      [self renderWindows];
      [self filter];
      if (error)
        self.status.stringValue = error;
      if (!list.count)
        return;
      dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        auto artwork = [NSMutableDictionary dictionary];
        try {
          auto tiles = riox::cachedIcons(peer.UTF8String, *catalog);
          for (const auto &[key, pixels] : *tiles) {
            auto icon = appArtwork(pixels.data(), pixels.size());
            if (icon)
              artwork[str(key)] = icon;
          }
        } catch (const std::exception &) {
          // Older publishers provide names only.
          return;
        }
        dispatch_async(dispatch_get_main_queue(), ^{
          if (generation != self.generation || !artwork.count)
            return;
          [self.icons addEntriesFromDictionary:artwork];
          [self renderApps];
        });
      });
    });
  });
}
- (void)controlTextDidChange:(NSNotification *)note {
  [self filter];
}
- (NSArray *)favorites {
  return [defaults() arrayForKey:prefKey(self.peer, @"favorites")] ?: @[];
}
- (void)filter {
  NSString *query = self.search.stringValue;
  NSArray *fav = [self favorites];
  self.rows = [self.apps
      filteredArrayUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(
                                                   NSArray *row,
                                                   NSDictionary *bindings) {
        if (query.length)
          return [row[1] localizedCaseInsensitiveContainsString:query] ||
                 [row[0] localizedCaseInsensitiveContainsString:query];
        if (!self.section.selectedSegment)
          return [fav containsObject:row[0]];
        return riox::systemTool([row[0] UTF8String], [row[1] UTF8String]) ==
               (self.section.selectedSegment == 2);
      }]];
  [self.catalog.contentView scrollToPoint:NSZeroPoint];
  [self renderApps];
}
- (void)editFavorites {
  self.editing = !self.editing;
  if (self.editing)
    self.section.selectedSegment = 1;
  [self filter];
}
- (void)renderApps {
  NSView *doc = self.catalog.documentView;
  clearPane(doc);
  self.edit.title = self.editing ? @"完成" : @"编辑收藏";
  self.edit.enabled = self.apps.count > 0;
  self.status.stringValue =
      self.message
          ?: (!self.peer     ? @""
              : self.editing ? @"单击应用添加或取消收藏"
              : self.rows.count
                  ? [NSString stringWithFormat:@"双击应用即可在 %@ 上打开",
                                               self.names[self.peer]]
              : self.apps.count ? @"没有匹配的应用"
                                : @"暂无可启动的应用");
  self.status.toolTip = self.status.stringValue;
  CGFloat w = self.catalog.contentSize.width;
  int cols = std::max(1, int(w / 108)), i = 0;
  CGFloat cw = floor(w / cols);
  auto fav = [self favorites];
  auto g = [self current];
  for (NSArray *item in self.rows) {
    NSString *app = item[0];
    auto row = clickArea(doc, rect((i % cols) * cw, (i / cols) * 102, cw, 101),
                         self, @selector(clickApp:), app);
    row.doubleClick = !self.editing;
    row.toolTip = app;
    NSImage *icon = self.icons[app];
    BOOL marked = NO;
    if (g && (!icon || icon.size.width < riox::artworkSide))
      for (auto &entry : g->views)
        if (entry.second->s.window.app == app.UTF8String &&
            entry.second->hasSourceIcon) {
          icon = static_cast<MacView *>(entry.second.get())->displayIcon();
          marked = YES;
          break;
        }
    if (!icon) {
      auto ws = NSWorkspace.sharedWorkspace;
      auto url = [ws URLForApplicationWithBundleIdentifier:app];
      icon = url ? [ws iconForFile:url.path] : fallbackImage();
      self.icons[app] = icon;
    }
    picture(row, icon, rect(cw / 2 - 29, 6, 58, 58));
    if (!marked && pref(self.peer, @"badges")) {
      auto chip = [RXPane new];
      put(row, chip, rect(cw / 2 + 12, 46, 22, 22));
      rounded(chip, NSColor.controlAccentColor, 6);
      picture(chip, badge(self.peer), rect(3, 3, 16, 16)).contentTintColor =
          NSColor.whiteColor;
    }
    if (self.editing)
      picture(row, symbol([fav containsObject:app] ? @"star.fill" : @"star"),
              rect(4, 3, 18, 18))
          .contentTintColor = NSColor.systemOrangeColor;
    textLabel(row, item[1], 2, 73, cw - 4, 13).alignment =
        NSTextAlignmentCenter;
    i++;
  }
  doc.frame = rect(0, 0, w, ((i + cols - 1) / cols) * 102);
}
- (void)clickApp:(RXClick *)sender {
  if (!self.editing) {
    [self openApp:sender.value];
    return;
  }
  NSMutableArray *fav = [[self favorites] mutableCopy];
  if ([fav containsObject:sender.value])
    [fav removeObject:sender.value];
  else
    [fav addObject:sender.value];
  [defaults() setObject:fav forKey:prefKey(self.peer, @"favorites")];
  [self filter];
}
- (void)openFirst {
  if (self.search.stringValue.length && self.rows.count && !self.editing)
    [self openApp:self.rows[0][0]];
}
- (void)openApp:(NSString *)app {
  NSString *peer = self.peer;
  if (!peer)
    return;
  self.status.stringValue = @"正在启动…";
  NSUInteger generation = self.generation;
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    NSString *status = @"已请求远端启动";
    try {
      riox::launch(peer.UTF8String, app.UTF8String);
    } catch (const std::exception &e) {
      status = remoteError(e.what(), true);
    }
    dispatch_async(dispatch_get_main_queue(), ^{
      if (self.generation == generation) {
        self.message = status;
        self.status.stringValue = status;
      }
    });
  });
}
- (void)editBadge:(NSButton *)sender {
  if (!self.peer)
    return;
  NSMenu *menu = [NSMenu new];
  menuEntry(menu, self.peer, nil, nullptr);
  menuEntry(menu, @"设备偏好设置…", self, @selector(deviceSettings:));
  [menu addItem:NSMenuItem.separatorItem];
  for (NSString *name in @[
         @"device-desktop", @"device-laptop", @"device-mobile",
         @"device-tablet", @"server", @"cpu", @"cloud", @"router", @"device-tv",
         @"device-gamepad-2", @"home", @"building", @"选择图片…", @"恢复默认"
       ]) {
    NSMenuItem *item = [menu addItemWithTitle:name
                                       action:@selector(pick:)
                                keyEquivalent:@""];
    item.target = self;
    item.image = [[NSImage imageNamed:name] copy];
    item.image.size = NSMakeSize(20, 20);
  }
  [menu popUpMenuPositioningItem:nil
                      atLocation:NSMakePoint(0, sender.bounds.size.height)
                          inView:sender];
}
- (void)pick:(NSMenuItem *)item {
  NSString *peer = self.peer;
  NSImage *image = item.image;
  if ([item.title isEqualToString:@"选择图片…"]) {
    NSOpenPanel *panel = NSOpenPanel.openPanel;
    panel.allowedContentTypes = @[ UTTypePNG, UTTypeJPEG ];
    if ([panel runModal] != NSModalResponseOK)
      return;
    image = [[NSImage alloc] initWithContentsOfURL:panel.URL];
    if (!image.valid)
      return;
  }
  NSString *key = [@"badge." stringByAppendingString:peer];
  if (image) {
    NSImage *icon = [[NSImage alloc] initWithSize:NSMakeSize(96, 96)];
    [icon lockFocus];
    [image drawInRect:NSMakeRect(0, 0, 96, 96)];
    [icon unlockFocus];
    [NSUserDefaults.standardUserDefaults setObject:icon.TIFFRepresentation
                                            forKey:key];
  } else
    [NSUserDefaults.standardUserDefaults removeObjectForKey:key];
  [self applyPreferences];
}
#include "notifications/mac_ui.hpp"
#include "mac_settings.hpp"
#include "mac_pair.hpp"
@end

int main() {
  @autoreleasepool {
    NSApplication *app = NSApplication.sharedApplication;
    __attribute__((objc_precise_lifetime)) Manager *manager = [Manager new];
    app.delegate = manager;
    [app setActivationPolicy:NSApplicationActivationPolicyRegular];
    [app run];
    (void)manager;
  }
}

// One Dock entry per remote application. The parent owns the windows and all
// network connections. No title or device information is written to disk.
#import <AppKit/AppKit.h>
#include <unistd.h>

@interface DockEntry : NSObject <NSApplicationDelegate>
@property BOOL ready;
@end
@implementation DockEntry
- (void)applicationDidFinishLaunching:(NSNotification *)note {
  dispatch_async(dispatch_get_main_queue(), ^{
    self.ready = YES;
  });
}
- (void)applicationDidBecomeActive:(NSNotification *)note {
  if (self.ready)
    write(STDOUT_FILENO, "F", 1);
}
- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)visible {
  write(STDOUT_FILENO, "F", 1);
  return NO;
}
- (NSMenu *)applicationDockMenu:(NSApplication *)app {
  auto menu = [NSMenu new];
  for (NSString *name in @[@"分离当前窗口", @"分离此应用的所有窗口"]) {
    auto item = [menu addItemWithTitle:name action:@selector(detach:) keyEquivalent:@""];
    item.target = self;
    item.tag = menu.numberOfItems;
  }
  return menu;
}
- (void)detach:(NSMenuItem *)item {
  write(STDOUT_FILENO, item.tag == 1 ? "S" : "D", 1);
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender {
  write(STDOUT_FILENO, "D", 1);
  return NSTerminateNow;
}
@end

int main(int argc, char **argv) {
  @autoreleasepool {
    if (argc != 2 || isatty(STDIN_FILENO)) return 1;
    NSProcessInfo.processInfo.processName = [NSString stringWithUTF8String:argv[1]];
    auto app = NSApplication.sharedApplication;
    auto owner = [DockEntry new];
    app.delegate = owner;
    [app setActivationPolicy:NSApplicationActivationPolicyRegular];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
      auto input = NSFileHandle.fileHandleWithStandardInput;
      for (;;) @autoreleasepool {
        NSData *header = [input readDataOfLength:4];
        if (header.length != 4) break;
        uint32_t size;
        [header getBytes:&size length:4];
        if (!size || size > 1024 * 1024) break;
        NSData *png = [input readDataOfLength:size];
        if (png.length != size) break;
        dispatch_async(dispatch_get_main_queue(), ^{
          NSImage *icon = [[NSImage alloc] initWithData:png];
          if (icon) NSApp.applicationIconImage = icon;
        });
      }
      _exit(0);
    });
    [app run];
    (void)owner;
  }
}

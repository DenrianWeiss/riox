#pragma once
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>

// Some macOS releases stop at Privacy & Security. Only navigate an exact
// System Settings navigation button. Never interact with permission switches.
namespace localNetworkSettings {
inline id attribute(id element, NSString *key) {
  CFTypeRef value = nullptr;
  AXUIElementCopyAttributeValue((__bridge AXUIElementRef)element,
                                (__bridge CFStringRef)key, &value);
  return CFBridgingRelease(value);
}
inline bool navigate(id element, NSSet<NSString *> *names, int depth) {
  if (!element || depth > 12) return false;
  NSString *role = attribute(element, @"AXRole");
  if ([role isEqual:@"AXButton"]) {
    NSString *key = attribute(element, @"AXIdentifier");
    if (![key isKindOfClass:NSString.class]) return false;
    for (NSString *name in names) {
      NSString *prefix = [name stringByAppendingString:@"_Navigator"];
      if ([key isEqual:prefix] || [key hasPrefix:[prefix stringByAppendingString:@","]])
        return AXUIElementPerformAction((__bridge AXUIElementRef)element,
                                        kAXPressAction) == kAXErrorSuccess;
    }
    return false;
  }
  if (![role isEqual:@"AXWindow"] && ![role isEqual:@"AXGroup"] &&
      ![role isEqual:@"AXSplitGroup"] && ![role isEqual:@"AXScrollArea"])
    return false;
  for (id child in attribute(element, @"AXChildren"))
    if (navigate(child, names, depth + 1)) return true;
  return false;
}
inline void reveal() {
  auto app = [NSRunningApplication
      runningApplicationsWithBundleIdentifier:@"com.apple.systempreferences"].firstObject;
  if (!app.active || !AXIsProcessTrusted()) return;
  auto names = [NSMutableSet setWithArray:@[@"本地网络", @"本機網路", @"Local Network"]];
  auto bundle = [NSBundle bundleWithPath:@"/System/Library/ExtensionKit/Extensions/SecurityPrivacyExtension.appex"];
  NSString *title = [bundle localizedStringForKey:@"LOCAL_NETWORK" value:@"Local Network" table:nil];
  if (title.length) [names addObject:title];
  id root = CFBridgingRelease(AXUIElementCreateApplication(app.processIdentifier));
  navigate(attribute(root, @"AXFocusedWindow"), names, 0);
}
inline void open() {
  [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:
      @"x-apple.systempreferences:com.apple.preference.security?Privacy_LocalNetwork"]];
  if (AXIsProcessTrusted())
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 800 * NSEC_PER_MSEC),
                   dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
      @autoreleasepool { reveal(); }
    });
}
} // namespace localNetworkSettings

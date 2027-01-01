#import <AppKit/AppKit.h>
#import <UserNotifications/UserNotifications.h>
#import <Security/Security.h>
#import <ApplicationServices/ApplicationServices.h>
#include "sync.hpp"

// Offer the running bundle, even if the user moved it after unpacking.
@interface RXDragTile : NSView
@end
@implementation RXDragTile
- (BOOL)isFlipped {
  return YES;
}
- (void)drawRect:(NSRect)dirty {
  auto path =
      [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(self.bounds, 6, 6)
                                      xRadius:14
                                      yRadius:14];
  [NSGraphicsContext saveGraphicsState];
  auto shadow = [NSShadow new];
  shadow.shadowColor = [NSColor.blackColor colorWithAlphaComponent:.13];
  shadow.shadowBlurRadius = 4;
  shadow.shadowOffset = NSMakeSize(0, -1);
  [shadow set];
  [NSColor.controlBackgroundColor setFill];
  [path fill];
  [NSGraphicsContext restoreGraphicsState];
  [NSColor.separatorColor setStroke];
  path.lineWidth = .6;
  [path stroke];
  [NSColor.tertiaryLabelColor setFill];
  for (int x : {408, 414})
    for (int y : {29, 35, 41})
      [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(x, y, 3, 3)] fill];
}
@end
@interface RXPermissionCard : NSView <NSDraggingSource>
@property(weak) NSButton *settingsButton;
@property(weak) RXDragTile *tile;
@property NSPoint origin;
@property BOOL trackingClick;
@end
@implementation RXPermissionCard
- (BOOL)isFlipped {
  return YES;
}
- (BOOL)acceptsFirstMouse:(NSEvent *)event {
  return YES;
}
- (BOOL)mouseDownCanMoveWindow {
  return NO;
}
// Labels, whitespace and the button all start the same drag. The button still
// supports keyboard activation and a release inside it without dragging.
- (NSView *)hitTest:(NSPoint)point {
  return [super hitTest:point] ? self : nil;
}
- (void)resetCursorRects {
  [self addCursorRect:self.bounds cursor:NSCursor.openHandCursor];
  if (self.settingsButton.enabled)
    [self addCursorRect:self.settingsButton.frame cursor:NSCursor.pointingHandCursor];
}
- (void)mouseDown:(NSEvent *)event {
  self.origin = [self convertPoint:event.locationInWindow fromView:nil];
  self.trackingClick = self.settingsButton.enabled &&
      NSPointInRect(self.origin, self.settingsButton.frame);
  [self.settingsButton highlight:self.trackingClick];
}
- (void)mouseUp:(NSEvent *)event {
  auto end = [self convertPoint:event.locationInWindow fromView:nil];
  [self.settingsButton highlight:NO];
  if (self.trackingClick && NSPointInRect(end, self.settingsButton.frame))
    [self.settingsButton performClick:self];
  self.trackingClick = NO;
}
- (void)mouseDragged:(NSEvent *)event {
  auto pt = [self convertPoint:event.locationInWindow fromView:nil];
  if (hypot(pt.x - self.origin.x, pt.y - self.origin.y) < 4)
    return;
  self.trackingClick = NO;
  [self.settingsButton highlight:NO];
  auto item = [[NSDraggingItem alloc]
      initWithPasteboardWriter:NSBundle.mainBundle.bundleURL];
  auto tile = self.tile;
  NSImage *preview = NSApp.applicationIconImage;
  auto frame = NSMakeRect(pt.x - 24, pt.y - 24, 48, 48);
  if (tile) {
    auto rep = [tile bitmapImageRepForCachingDisplayInRect:tile.bounds];
    if (rep) {
      [tile cacheDisplayInRect:tile.bounds toBitmapImageRep:rep];
      preview = [[NSImage alloc] initWithSize:tile.bounds.size];
      [preview addRepresentation:rep];
      frame =
          NSOffsetRect(tile.frame, pt.x - self.origin.x, pt.y - self.origin.y);
      if (!NSPointInRect(pt, frame))
        frame.origin =
            NSMakePoint(pt.x - NSMidX(tile.bounds), pt.y - NSMidY(tile.bounds));
    }
  }
  [item setDraggingFrame:frame contents:preview];
  [self beginDraggingSessionWithItems:@[ item ] event:event source:self];
}
- (NSDragOperation)draggingSession:(NSDraggingSession *)session
    sourceOperationMaskForDraggingContext:(NSDraggingContext)context {
  return context == NSDraggingContextOutsideApplication ? NSDragOperationCopy
                                                        : NSDragOperationNone;
}
@end

namespace notices {
static NSString *ns(const S &s) {
  return [NSString stringWithUTF8String:s.c_str()] ?: @"";
}
static S bytes(NSString *s) { return s.UTF8String ?: ""; }
fs::path folder() {
  return fs::path([NSFileManager.defaultManager
                      URLsForDirectory:NSApplicationSupportDirectory
                             inDomains:NSUserDomainMask]
                      .firstObject.fileSystemRepresentation) /
         "org.cirnobox.riox" / "notifications";
}
static NSString *const historyKeyLabel = @"Riox 通知历史加密密钥";
static SecKeyRef historyKey(NSData *tag) {
  NSDictionary *query = @{
    (id)kSecClass : (id)kSecClassKey,
    (id)kSecAttrApplicationTag : tag,
    (id)kSecAttrKeyType : (id)kSecAttrKeyTypeECSECPrimeRandom,
    (id)kSecAttrKeyClass : (id)kSecAttrKeyClassPrivate,
    (id)kSecReturnRef : @YES
  };
  CFTypeRef ref = nullptr;
  auto rc = SecItemCopyMatching((__bridge CFDictionaryRef)query, &ref);
  if (!rc)
    return (SecKeyRef)ref;
  if (rc != errSecItemNotFound)
    return nullptr;
  NSDictionary *attr = @{
    (id)kSecAttrKeyType : (id)kSecAttrKeyTypeECSECPrimeRandom,
    (id)kSecAttrKeySizeInBits : @256,
    (id)kSecPrivateKeyAttrs : @{
      (id)kSecAttrIsPermanent : @YES,
      (id)kSecAttrLabel : historyKeyLabel,
      (id)kSecAttrApplicationTag : tag,
      (id)kSecAttrAccessible : (id)kSecAttrAccessibleWhenUnlockedThisDeviceOnly
    }
  };
  return SecKeyCreateRandomKey((__bridge CFDictionaryRef)attr, nullptr);
}
S protect(const S &input, bool encrypt) {
  @autoreleasepool {
    static SecKeyRef key =
        historyKey([@"org.cirnobox.riox.notifications.history.private-key"
            dataUsingEncoding:NSUTF8StringEncoding]);
    if (!key || input.empty())
      return {};
    static SecKeyRef pub = SecKeyCopyPublicKey(key);
    if (!pub)
      return {};
    auto alg =
        kSecKeyAlgorithmECIESEncryptionCofactorVariableIVX963SHA256AESGCM;
    NSData *d = [NSData dataWithBytes:input.data() length:input.size()];
    NSData *result = CFBridgingRelease(
        encrypt ? SecKeyCreateEncryptedData(pub, alg, (__bridge CFDataRef)d,
                                            nullptr)
                : SecKeyCreateDecryptedData(key, alg, (__bridge CFDataRef)d,
                                            nullptr));
    return result.length ? S((const char *)result.bytes, result.length) : S{};
  }
}
static void registerAlerts() {
  auto center = UNUserNotificationCenter.currentNotificationCenter;
  [center
      setNotificationCategories:
          [NSSet
              setWithObject:
                  [UNNotificationCategory
                      categoryWithIdentifier:@"riox"
                                     actions:@[]
                           intentIdentifiers:@[]
                                     options:
                                         UNNotificationCategoryOptionCustomDismissAction]]];
  [center requestAuthorizationWithOptions:UNAuthorizationOptionAlert |
                                          UNAuthorizationOptionSound
                        completionHandler:^(BOOL, NSError *){
                        }];
}
// Some macOS versions expose the rendered title, not the sender, at the
// beginning of AXDescription. Don't forward our own mirrors back as new alerts.
static NSMutableOrderedSet<NSString *> *mirrorTitles() {
  static auto titles = [NSMutableOrderedSet<NSString *> orderedSet];
  return titles;
}
static void rememberMirror(NSString *title) {
  if (!title.length)
    return;
  auto titles = mirrorTitles();
  @synchronized(titles) {
    [titles addObject:title];
    if (titles.count > 512)
      [titles removeObjectAtIndex:0];
  }
}
static bool isMirror(NSString *description) {
  if (!description.length)
    return false;
  if ([description.lowercaseString hasPrefix:@"riox"])
    return true;
  if (![description containsString:@" — "])
    return false;
  auto titles = mirrorTitles();
  @synchronized(titles) {
    for (NSString *title in titles)
      if ([description hasPrefix:title] &&
          (description.length == title.length ||
           [@" ,，\n"
               containsString:[description
                                  substringWithRange:NSMakeRange(title.length,
                                                                 1)]]))
        return true;
  }
  return false;
}
static void restoreMirrorTitles() {
  [UNUserNotificationCenter.currentNotificationCenter
      getDeliveredNotificationsWithCompletionHandler:^(
          NSArray<UNNotification *> *entries) {
        for (UNNotification *entry in entries)
          if ([entry.request.content.categoryIdentifier
                  isEqualToString:@"riox"])
            rememberMirror(entry.request.content.title);
      }];
}
void display(const S &tag, const S &device, const Note &n) {
  @autoreleasepool {
    auto content = [UNMutableNotificationContent new];
    content.title =
        [NSString stringWithFormat:@"%@ — %@", ns(n.app), ns(device)];
    rememberMirror(content.title);
    content.subtitle = ns(n.title);
    content.body = ns(n.body);
    content.sound = UNNotificationSound.defaultSound;
    content.categoryIdentifier = @"riox";
    content.threadIdentifier = ns(tag.substr(0, tag.find('/')) + "/" + n.app);
    [UNUserNotificationCenter.currentNotificationCenter
        addNotificationRequest:[UNNotificationRequest
                                   requestWithIdentifier:ns(tag)
                                                 content:content
                                                 trigger:nil]
         withCompletionHandler:nil];
  }
}
void withdraw(const S &tag) {
  @autoreleasepool {
    auto center = UNUserNotificationCenter.currentNotificationCenter;
    [center removePendingNotificationRequestsWithIdentifiers:@[ ns(tag) ]];
    [center removeDeliveredNotificationsWithIdentifiers:@[ ns(tag) ]];
  }
}
static id attr(AXUIElementRef elem, NSString *key) {
  CFTypeRef val = nullptr;
  if (AXUIElementCopyAttributeValue(elem, (__bridge CFStringRef)key, &val) !=
      kAXErrorSuccess)
    return nil;
  return CFBridgingRelease(val);
}
static dispatch_queue_t axQueue() {
  static auto q =
      dispatch_queue_create("org.cirnobox.riox.ax", DISPATCH_QUEUE_SERIAL);
  return q;
}
static NSMutableDictionary *elements() {
  static auto tree = [NSMutableDictionary dictionary];
  return tree;
}
static Note parseAlert(AXUIElementRef el) {
  NSString *desc = attr(el, @"AXDescription");
  if (![desc isKindOfClass:NSString.class] || isMirror(desc))
    return {};
  NSString *sep = [desc containsString:@", "] ? @", " : @"，";
  NSArray *fields = [desc componentsSeparatedByString:sep];
  if (fields.count < 2)
    return {};
  return {"", bytes(fields[0]), bytes(fields[1]),
          bytes([[fields subarrayWithRange:NSMakeRange(2, fields.count - 2)]
              componentsJoinedByString:sep])};
}
static void scan(AXUIElementRef el, Snapshot &found, NSMutableDictionary *seen,
                 int depth, int &budget) {
  if (depth > 13 || --budget < 0)
    return;
  NSString *role = attr(el, @"AXSubrole");
  if ([role isEqual:@"AXNotificationCenterAlert"] ||
      [role isEqual:@"AXNotificationCenterBanner"]) {
    auto n = parseAlert(el);
    if (n.app.empty())
      return;
    NSString *k = [NSString stringWithFormat:@"%lu", (unsigned long)CFHash(el)];
    found[bytes(k)] = n;
    seen[k] = (__bridge id)el;
    return;
  }
  for (id child in attr(el, @"AXChildren"))
    scan((__bridge AXUIElementRef)child, found, seen, depth + 1, budget);
}
static void poll() {
  static std::atomic<bool> running{false};
  if (!engine().prefs.send || running.exchange(true))
    return;
  dispatch_async(axQueue(), ^{
    @autoreleasepool {
      auto app = [NSRunningApplication runningApplicationsWithBundleIdentifier:
                                           @"com.apple.notificationcenterui"]
                     .firstObject;
      Snapshot notes;
      auto seen = [NSMutableDictionary dictionary];
      if (app && AXIsProcessTrusted()) {
        auto el = AXUIElementCreateApplication(app.processIdentifier);
        AXUIElementSetMessagingTimeout(el, .25);
        int budget = 800;
        scan(el, notes, seen, 0, budget);
        CFRelease(el);
      }
      [elements() setDictionary:seen];
      engine().collect(std::move(notes));
      running = false;
    }
  });
}
void dismissLocal(const Note &n) {
  auto target = n;
  dispatch_async(axQueue(), ^{
    // Never open Notification Center, expand a stack, click a default action
    // or request access on behalf of a remote dismissal.
    if (!AXIsProcessTrusted())
      return;
    NSString *k = nil;
    {
      auto &e = engine();
      std::lock_guard<std::mutex> guard(e.mutex);
      if (!e.prefs.send)
        return;
      for (const auto &[key, item] : e.local)
        if (item == target) {
          k = ns(key);
          break;
        }
    }
    if (!k)
      return;
    auto el = (__bridge AXUIElementRef)elements()[k];
    if (!el)
      return;
    @autoreleasepool {
      NSString *role = attr(el, @"AXSubrole");
      if (![role isEqual:@"AXNotificationCenterAlert"] &&
          ![role isEqual:@"AXNotificationCenterBanner"])
        return;
      Note current = parseAlert(el);
      current.id = target.id;
      if (!(current == target))
        return;
      CFArrayRef actions = nullptr;
      if (AXUIElementCopyActionNames(el, &actions) != kAXErrorSuccess)
        return;
      for (NSString *action in CFBridgingRelease(actions)) {
        if ([action isEqual:@"AXClose"] || [action hasSuffix:@" - Close"] ||
            [action hasSuffix:@" - 关闭"] ||
            [action hasPrefix:@"Name:关闭\n"] ||
            [action hasPrefix:@"Name:Close\n"]) {
          AXUIElementPerformAction(el, (__bridge CFStringRef)action);
          return;
        }
      }
    }
  });
}
inline std::function<void(S)> openPeer;
void activate(const S &peer, const Note &) {
  auto p = peer;
  dispatch_async(dispatch_get_main_queue(), ^{
    if (openPeer)
      openPeer(p);
  });
}
} // namespace notices

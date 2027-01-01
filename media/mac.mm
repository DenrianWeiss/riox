#include "fusion.hpp"
#include "keys.hpp"
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include <unistd.h>
#include <cmath>
#include <iostream>
namespace riox {
namespace {
struct AXRef {
  CFTypeRef value = nullptr;
  explicit AXRef(CFTypeRef v) : value(v) {}
  AXRef(AXUIElementRef e, CFStringRef attr) {
    if (e)
      AXUIElementCopyAttributeValue(e, attr, &value);
  }
  AXRef(const AXRef &) = delete;
  ~AXRef() {
    if (value)
      CFRelease(value);
  }
  AXUIElementRef el() const { return (AXUIElementRef)value; }
};
bool match(AXUIElementRef ax, SCWindow *target) {
  AXRef position(ax, kAXPositionAttribute), size(ax, kAXSizeAttribute);
  CGPoint origin;
  CGSize extent;
  if (!position.value || !size.value ||
      !AXValueGetValue((AXValueRef)position.value, kAXValueTypeCGPoint,
                       &origin) ||
      !AXValueGetValue((AXValueRef)size.value, kAXValueTypeCGSize, &extent))
    return false;
  CGRect r = target.frame;
  return fabs(origin.x - r.origin.x) < 2 && fabs(origin.y - r.origin.y) < 2 &&
         fabs(extent.width - r.size.width) < 2 &&
         fabs(extent.height - r.size.height) < 2;
}
bool unlocked() {
  NSDictionary *session = CFBridgingRelease(CGSessionCopyCurrentDictionary());
  return session && ![session[@"CGSSessionScreenIsLocked"] boolValue] &&
         [session[(__bridge NSString *)kCGSessionOnConsoleKey] boolValue];
}
class MacDesktop final : public Desktop {
  NSMutableDictionary<NSNumber *, SCWindow *> *windows =
      [NSMutableDictionary dictionary];
  std::set<int> keys, buttons;
  pid_t pid = 0;
  CGWindowID targetWindow = 0;
  CGPoint last{};
  CGEventFlags flags() const {
    return (keys.count(16) ? kCGEventFlagMaskShift : 0) |
           (keys.count(17) || keys.count(91) ? kCGEventFlagMaskCommand : 0) |
           (keys.count(18) ? kCGEventFlagMaskAlternate : 0);
  }
  void post(CGEventRef ev) {
    if (!ev)
      return;
    CGEventSetFlags(ev, flags());
    if (CGEventGetType(ev) != kCGEventKeyDown &&
        CGEventGetType(ev) != kCGEventKeyUp) {
      CGEventSetIntegerValueField(ev, kCGMouseEventWindowUnderMousePointer,
                                  targetWindow);
      CGEventSetIntegerValueField(
          ev, kCGMouseEventWindowUnderMousePointerThatCanHandleThisEvent,
          targetWindow);
    }
    if (CGEventGetType(ev) == kCGEventKeyDown ||
        CGEventGetType(ev) == kCGEventKeyUp)
      CGEventPostToPid(pid, ev);
    else
      CGEventPost(kCGHIDEventTap, ev);
    CFRelease(ev);
  }
  void key(int v, bool down) {
    int code = macPhysical(v == 17 ? 91 : v);
    if (code >= 0)
      post(CGEventCreateKeyboardEvent(nullptr, code, down));
  }
  bool hit(CGPoint point, AXUIElementRef expected) {
    AXRef system(AXUIElementCreateSystemWide());
    AXUIElementRef element = nullptr;
    if (AXUIElementCopyElementAtPosition(system.el(), point.x, point.y,
                                         &element) != kAXErrorSuccess ||
        !element)
      return false;
    AXRef item(element), window(element, kAXWindowAttribute);
    return CFEqual(expected, element) ||
           (window.value && CFEqual(expected, window.value));
  }
  void button(int b, bool down) {
    auto type = b == 1 ? (down ? kCGEventLeftMouseDown : kCGEventLeftMouseUp)
                : b == 3
                    ? (down ? kCGEventRightMouseDown : kCGEventRightMouseUp)
                    : (down ? kCGEventOtherMouseDown : kCGEventOtherMouseUp);
    auto ev = CGEventCreateMouseEvent(nullptr, type, last,
                                      b == 1   ? kCGMouseButtonLeft
                                      : b == 3 ? kCGMouseButtonRight
                                               : kCGMouseButtonCenter);
    if (ev)
      CGEventSetIntegerValueField(ev, kCGMouseEventClickState, 1);
    post(ev);
  }
  bool valid(const Window &w) {
    auto a = windows[@(w.id)];
    if (!a || !unlocked())
      return false;
    id info = CFBridgingRelease(CGWindowListCopyWindowInfo(
        kCGWindowListOptionIncludingWindow, a.windowID));
    NSDictionary *item = [(NSArray *)info firstObject];
    return item &&
           [item[(__bridge NSString *)kCGWindowOwnerPID] intValue] ==
               int(w.id >> 32) &&
           [item[(__bridge NSString *)kCGWindowIsOnscreen] boolValue] &&
           [item[(__bridge NSString *)kCGWindowSharingState] intValue] !=
               kCGWindowSharingNone &&
           [((NSString *)item[(__bridge NSString *)kCGWindowName]
                 ?: @"") isEqualToString:(a.title ?: @"")];
  }

public:
  bool canControl() const override { return AXIsProcessTrusted(); }
  void reset() override {
    @autoreleasepool {
      auto held = keys;
      keys.clear();
      for (int k : held)
        key(k, false);
      for (int b : buttons)
        button(b, false);
      buttons.clear();
      pid = 0;
    }
  }
  std::vector<Window> list() override {
    @autoreleasepool {
      std::vector<Window> out;
      [windows removeAllObjects];
      if (!unlocked())
        return out;
      auto sem = dispatch_semaphore_create(0);
      __block SCShareableContent *content = nil;
      [SCShareableContent
          getShareableContentExcludingDesktopWindows:YES
                                 onScreenWindowsOnly:YES
                                   completionHandler:^(SCShareableContent *s,
                                                       NSError *) {
                                     content = s;
                                     dispatch_semaphore_signal(sem);
                                   }];
      if (dispatch_semaphore_wait(
              sem, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC * 3)))
        return out;
      for (SCWindow *w in content.windows) {
        auto app = w.owningApplication;
        if (!app || !app.bundleIdentifier.length || app.processID == getpid() ||
            w.windowLayer != 0 || !w.onScreen ||
            [app.bundleIdentifier isEqualToString:@"org.cirnobox.riox"] ||
            [app.bundleIdentifier isEqualToString:@"com.apple.loginwindow"] ||
            [app.bundleIdentifier isEqualToString:@"com.apple.SecurityAgent"])
          continue;
        auto run = [NSRunningApplication
            runningApplicationWithProcessIdentifier:app.processID];
        if (!run ||
            run.activationPolicy != NSApplicationActivationPolicyRegular)
          continue;
        Id id = (uint64_t(app.processID) << 32) | w.windowID;
        windows[@(id)] = w;
        out.push_back(
            {id, app.bundleIdentifier.UTF8String, (w.title ?: @"").UTF8String,
             uint32_t(round(w.frame.size.width)),
             uint32_t(round(w.frame.size.height)),
             (run.executableURL.lastPathComponent ?: app.applicationName)
                 .UTF8String});
      }
      return out;
    }
  }
  Bytes icon(const Window &w) override {
    @autoreleasepool {
      auto app = [NSRunningApplication
          runningApplicationWithProcessIdentifier:pid_t(w.id >> 32)];
      auto image = [app.icon CGImageForProposedRect:nullptr
                                            context:nil
                                              hints:nil];
      if (!image)
        return {};
      Bytes result(iconBytes);
      auto cs = CGColorSpaceCreateDeviceRGB();
      auto c = CGBitmapContextCreate(
          result.data(), iconSide, iconSide, 8, iconSide * 4, cs,
          kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst);
      CGColorSpaceRelease(cs);
      if (!c)
        return {};
      CGContextDrawImage(c, CGRectMake(0, 0, iconSide, iconSide), image);
      CGContextRelease(c);
      return result;
    }
  }
  Image capture(const Window &w) override {
    @autoreleasepool {
      if (!valid(w))
        return {};
      if (@available(macOS 14.0, *)) {
        auto filter = [[SCContentFilter alloc]
            initWithDesktopIndependentWindow:windows[@(w.id)]];
        auto config = [SCStreamConfiguration new];
        config.width = w.width;
        config.height = w.height;
        config.showsCursor = NO;
        config.ignoreShadowsSingleWindow = YES;
        auto sem = dispatch_semaphore_create(0);
        __block id holder = nil;
        [SCScreenshotManager
            captureImageWithFilter:filter
                     configuration:config
                 completionHandler:^(CGImageRef image, NSError *err) {
                   if (image && !err)
                     holder = (__bridge id)image;
                   dispatch_semaphore_signal(sem);
                 }];
        if (dispatch_semaphore_wait(
                sem, dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC)) ||
            !holder || !valid(w))
          return {};
        Image result{w.width, w.height, Bytes(w.width * w.height * 4)};
        auto cs = CGColorSpaceCreateDeviceRGB();
        auto context = CGBitmapContextCreate(
            result.bgra.data(), w.width, w.height, 8, w.width * 4, cs,
            kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst);
        CGColorSpaceRelease(cs);
        if (!context)
          return {};
        CGContextDrawImage(context, CGRectMake(0, 0, w.width, w.height),
                           (__bridge CGImageRef)holder);
        CGContextRelease(context);
        return result;
      }
      return {};
    }
  }
  bool input(const Window &w, const Input &e) override {
    @autoreleasepool {
      if (!AXIsProcessTrusted() || !valid(w))
        return false;
      SCWindow *sc = windows[@(w.id)];
      pid_t target = w.id >> 32;
      AXRef app(AXUIElementCreateApplication(target)),
          items(app.el(), kAXWindowsAttribute);
      AXUIElementRef ax = nullptr;
      for (id item in (__bridge NSArray *)items.value)
        if (match((__bridge AXUIElementRef)item, sc)) {
          if (ax)
            return false;
          ax = (__bridge AXUIElementRef)item;
        }
      if (!ax) {
        return false;
      }
      if (e.action == Resize) {
        CGSize size = CGSizeMake(e.x, e.y);
        AXRef value(AXValueCreate(kAXValueTypeCGSize, &size));
        return AXUIElementSetAttributeValue(ax, kAXSizeAttribute,
                                            value.value) == kAXErrorSuccess;
      }
      if (e.action == Close) {
        AXRef close(ax, kAXCloseButtonAttribute);
        return close.value &&
               AXUIElementPerformAction(close.el(), kAXPressAction) ==
                   kAXErrorSuccess;
      }
      if (e.action == Down) {
        [[NSRunningApplication runningApplicationWithProcessIdentifier:target]
            activateWithOptions:0];
        AXUIElementPerformAction(ax, kAXRaiseAction);
        for (int i = 0; i < 15; i++) {
          AXRef raised(app.el(), kAXFocusedWindowAttribute);
          if (raised.value && CFEqual(raised.value, ax) &&
              NSWorkspace.sharedWorkspace.frontmostApplication
                      .processIdentifier == target)
            break;
          usleep(20000);
        }
      }
      AXRef focus(app.el(), kAXFocusedWindowAttribute);
      if (!focus.value || !CFEqual(focus.value, ax) ||
          NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier !=
              target) {
        return false;
      }
      pid = target;
      targetWindow = sc.windowID;
      if (e.action == Commit) {
        auto units = utf16(e.value);
        for (bool down : {true, false}) {
          auto event = CGEventCreateKeyboardEvent(nullptr, 0, down);
          if (!event)
            return false;
          CGEventKeyboardSetUnicodeString(
              event, units.size(),
              reinterpret_cast<const UniChar *>(units.data()));
          CGEventSetFlags(event, 0);
          CGEventPostToPid(pid, event);
          CFRelease(event);
        }
        return true;
      }
      if (e.action == KeyDown || e.action == KeyUp) {
        bool pressed = e.action == KeyDown;
        if (pressed)
          keys.insert(e.value);
        else if (!keys.erase(e.value))
          return false;
        key(e.value, pressed);
        return true;
      }
      auto location = CGPointMake(sc.frame.origin.x + pixel(e.x, w.width),
                                  sc.frame.origin.y + pixel(e.y, w.height));
      if (e.action == Down)
        for (int i = 0; i < 12 && !hit(location, ax); ++i)
          usleep(20000);
      if (!hit(location, ax) ||
          NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier !=
              target ||
          !valid(w))
        return false;
      last = location;
      if (e.action == Scroll) {
        auto ev = CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitLine,
                                                1, e.value > 0 ? 1 : -1);
        if (ev)
          CGEventSetLocation(ev, last);
        post(ev);
      } else if (e.action == Move) {
        auto type = buttons.count(1)   ? kCGEventLeftMouseDragged
                    : buttons.count(3) ? kCGEventRightMouseDragged
                                       : kCGEventMouseMoved;
        post(CGEventCreateMouseEvent(nullptr, type, last,
                                     buttons.count(3) ? kCGMouseButtonRight
                                                      : kCGMouseButtonLeft));
      } else {
        if (e.action == Down)
          buttons.insert(e.value);
        else if (!buttons.erase(e.value))
          return false;
        button(e.value, e.action == Down);
      }
      return true;
    }
  }
};
} // namespace
std::unique_ptr<Desktop> desktop(const Options &opts) {
  if (!CGPreflightScreenCaptureAccess())
    throw std::runtime_error("Grant Screen Recording to the host in System "
                             "Settings, then restart rioxd");
  if (!opts.readOnly && !AXIsProcessTrusted())
    std::cerr << "Accessibility permission missing; input unavailable"
              << std::endl;
  return std::make_unique<MacDesktop>();
}
} // namespace riox

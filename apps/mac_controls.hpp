#pragma once
#import <AppKit/AppKit.h>

@interface RXPane : NSView
@end
@implementation RXPane
- (BOOL)isFlipped {
  return YES;
}
@end

@interface RXClick : RXPane
@property(weak) id target;
@property SEL action;
@property(strong) id value;
@property BOOL doubleClick;
@end
@implementation RXClick
- (void)mouseDown:(NSEvent *)event {
  if (!self.doubleClick || event.clickCount == 2)
    [NSApp sendAction:self.action to:self.target from:self];
}
- (NSView *)hitTest:(NSPoint)p {
  NSView *v = [super hitTest:p];
  return !v || [v isKindOfClass:NSButton.class] ? v : self;
}
@end

@interface RXButton : NSButton
@property(strong) id value;
@end
@implementation RXButton
@end

static NSUserDefaults *defaults() {
  return NSUserDefaults.standardUserDefaults;
}
static NSString *prefKey(NSString *peer, NSString *name) {
  return peer.length ? [NSString stringWithFormat:@"device.%@.%@", peer, name]
                     : name;
}
static NSInteger pref(NSString *peer, NSString *name) {
  return [defaults() objectForKey:prefKey(peer, name)]
             ? [defaults() integerForKey:prefKey(peer, name)]
             : [defaults() integerForKey:name];
}
static NSRect rect(CGFloat x, CGFloat y, CGFloat w, CGFloat h) {
  return NSMakeRect(x, y, w, h);
}
static void put(NSView *parent, NSView *v, NSRect frame) {
  v.frame = frame;
  [parent addSubview:v];
}
static void clearPane(NSView *p) {
  for (NSView *v in p.subviews.copy)
    [v removeFromSuperview];
}
static NSTextField *textLabel(NSView *v, NSString *s, CGFloat x, CGFloat y,
                              CGFloat w, CGFloat size = 14, BOOL strong = NO,
                              BOOL muted = NO) {
  auto t = [NSTextField labelWithString:s ?: @""];
  t.font = [NSFont
      systemFontOfSize:size
                weight:strong ? NSFontWeightSemibold : NSFontWeightRegular];
  t.lineBreakMode = NSLineBreakByTruncatingTail;
  if (muted)
    t.textColor = NSColor.secondaryLabelColor;
  put(v, t, rect(x, y, w, ceil(size * 1.6)));
  return t;
}
static NSImage *symbol(NSString *name, NSString *help = nil) {
  return [NSImage imageWithSystemSymbolName:name accessibilityDescription:help];
}
static NSImageView *picture(NSView *v, NSImage *im, NSRect f) {
  auto pic = [NSImageView new];
  pic.image = im;
  pic.imageScaling = NSImageScaleProportionallyUpOrDown;
  put(v, pic, f);
  return pic;
}
static RXButton *button(NSView *v, NSString *title, NSRect frame, id target,
                        SEL action, NSString *sf = nil, id value = nil) {
  auto b = [RXButton new];
  b.title = sf ? @"" : title;
  b.target = target;
  b.action = action;
  b.value = value;
  b.bezelStyle = NSBezelStyleRounded;
  if (sf) {
    b.image = symbol(sf, title);
    b.bordered = NO;
    b.toolTip = title;
    b.accessibilityLabel = title;
  }
  put(v, b, frame);
  return b;
}
static NSScrollView *scrollPane(NSView *parent, NSRect f) {
  auto scroll = [NSScrollView new];
  scroll.drawsBackground = NO;
  scroll.hasVerticalScroller = YES;
  scroll.autohidesScrollers = YES;
  scroll.documentView = [RXPane new];
  put(parent, scroll, f);
  return scroll;
}
static void line(NSView *v, CGFloat x, CGFloat y, CGFloat width) {
  auto box = [NSBox new];
  box.boxType = NSBoxSeparator;
  put(v, box, rect(x, y, width, 1));
}
static RXClick *clickArea(NSView *v, NSRect f, id target, SEL action,
                          id value) {
  auto a = [RXClick new];
  a.target = target;
  a.action = action;
  a.value = value;
  put(v, a, f);
  return a;
}
static void rounded(NSView *v, NSColor *color, CGFloat radius = 10) {
  v.wantsLayer = YES;
  v.layer.backgroundColor = color.CGColor;
  v.layer.cornerRadius = radius;
  v.layer.masksToBounds = YES;
}
static NSSegmentedControl *segments(NSView *v, NSArray *names,
                                    NSInteger selected, NSRect f, id owner,
                                    SEL action) {
  auto seg = [NSSegmentedControl
      segmentedControlWithLabels:names
                    trackingMode:NSSegmentSwitchTrackingSelectOne
                          target:owner
                          action:action];
  seg.selectedSegment = selected;
  put(v, seg, f);
  return seg;
}
static void notice(NSString *message, NSString *detail) {
  auto alert = [NSAlert new];
  alert.messageText = message;
  alert.informativeText = detail ?: @"";
  [alert runModal];
}
static NSMenuItem *menuEntry(NSMenu *m, NSString *title, id target, SEL action,
                             NSString *key = @"", id value = nil) {
  auto item = [m addItemWithTitle:title action:action keyEquivalent:key];
  item.target = target;
  item.representedObject = value;
  return item;
}
static NSImage *menuIcon() {
  NSImage *im = [NSImage
       imageWithSize:NSMakeSize(22, 18)
             flipped:YES
      drawingHandler:^BOOL(NSRect rect) {
        [NSColor.blackColor setFill];
        for (int i = 0; i < 2; i++) {
          auto p = [NSBezierPath bezierPath];
          auto point = [&](CGFloat x, CGFloat y) {
            return i ? NSMakePoint(22 - x, 18 - y) : NSMakePoint(x, y);
          };
          [p moveToPoint:point(10.6, 8.5)];
          for (auto xy :
               {NSMakePoint(2, 6), NSMakePoint(5, 4.9), NSMakePoint(2, 2),
                NSMakePoint(4, .3), NSMakePoint(7, 3.5), NSMakePoint(8, 0.6)})
            [p lineToPoint:point(xy.x, xy.y)];
          [p closePath];
          [p fill];
        }
        return YES;
      }];
  [im setTemplate:YES];
  return im;
}

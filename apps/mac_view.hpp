#pragma once
#include "views.hpp"
#include "keys.hpp"

static NSImage *appArtwork(const void *bytes, size_t size) {
    const auto side = size == riox::artworkBytes ? riox::artworkSide : riox::iconSide;
    if (size != size_t(side * side * 4))
      return nil;
    auto cs = CGColorSpaceCreateDeviceRGB();
    auto data = [NSData dataWithBytes:bytes length:size];
    auto provider = CGDataProviderCreateWithCFData((__bridge CFDataRef)data);
    auto cg = CGImageCreate(
        side, side, 8, 32, side * 4, cs,
        kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst, provider,
        nullptr, false, kCGRenderingIntentDefault);
    NSImage *app = [[NSImage alloc] initWithCGImage:cg size:NSMakeSize(side, side)];
    CGImageRelease(cg);
    CGDataProviderRelease(provider);
    CGColorSpaceRelease(cs);
    return app;
}

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
static NSImage *fallbackImage() {
  static NSImage *icon = [NSWorkspace.sharedWorkspace iconForContentType:UTTypeApplicationBundle];
  return icon;
}

@interface RioxCanvas : NSView <NSWindowDelegate, NSTextInputClient>
@property(nonatomic, assign) riox::View *owner;
@property BOOL adjusting, physicalOnly, localSize, nativeCommand;
@property(copy) NSString *marked;
@property NSPoint caret;
@property BOOL handled;

@property(strong) NSMutableIndexSet *consumed;
@property NSEventModifierFlags flags;
@end
@implementation RioxCanvas
- (BOOL)isFlipped {
  return YES;
}
- (BOOL)acceptsFirstResponder {
  return YES;
}
- (BOOL)acceptsFirstMouse:(NSEvent *)event {
  return YES;
}
- (void)drawRect:(NSRect)dirty {
  [NSColor.windowBackgroundColor setFill];
  NSRectFill(dirty);
  if (!self.owner)
    return;
  auto p = self.owner->s.pixels;
  if (!p)
    return;
  auto cs = CGColorSpaceCreateDeviceRGB();
  auto provider = CGDataProviderCreateWithData(nullptr, p->bgra.data(),
                                               p->bgra.size(), nullptr);
  auto image =
      CGImageCreate(p->w, p->h, 8, 32, p->w * 4, cs,
                    kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst,
                    provider, nullptr, false, kCGRenderingIntentDefault);
  auto c = NSGraphicsContext.currentContext.CGContext;
  CGContextSaveGState(c);
  CGContextTranslateCTM(c, 0, self.bounds.size.height);
  CGContextScaleCTM(c, 1, -1);
  CGContextDrawImage(c, self.bounds, image);
  CGContextRestoreGState(c);
  if (self.hasMarkedText)
    [self.marked drawAtPoint:self.caret
              withAttributes:@{
                NSBackgroundColorAttributeName : NSColor.textBackgroundColor,
                NSForegroundColorAttributeName : NSColor.textColor,
                NSUnderlineStyleAttributeName : @1
              }];
  CGImageRelease(image);
  CGDataProviderRelease(provider);
  CGColorSpaceRelease(cs);
}
- (void)pointer:(NSEvent *)e action:(riox::Action)a {
  if (!self.owner)
    return;
  NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
  if (a == riox::Down) {
    self.caret = p;
    [self.inputContext invalidateCharacterCoordinates];
  }
  int value = a == riox::Scroll     ? (e.scrollingDeltaY > 0 ? 120 : -120)
              : e.buttonNumber == 0 ? 1
              : e.buttonNumber == 1 ? 3
                                    : 2;
  self.owner->emitEvent(a, riox::norm(p.x, self.bounds.size.width),
                        riox::norm(p.y, self.bounds.size.height), value);
}
- (void)mouseDown:(NSEvent *)e {
  [self pointer:e action:riox::Down];
}
- (void)mouseUp:(NSEvent *)e {
  [self pointer:e action:riox::Up];
}
- (void)rightMouseDown:(NSEvent *)e {
  [self mouseDown:e];
}
- (void)rightMouseUp:(NSEvent *)e {
  [self mouseUp:e];
}
- (void)otherMouseDown:(NSEvent *)e {
  [self mouseDown:e];
}
- (void)otherMouseUp:(NSEvent *)e {
  [self mouseUp:e];
}
- (void)mouseMoved:(NSEvent *)e {
  [self pointer:e action:riox::Move];
}
- (void)mouseDragged:(NSEvent *)e {
  [self mouseMoved:e];
}
- (void)rightMouseDragged:(NSEvent *)e {
  [self mouseMoved:e];
}
- (void)scrollWheel:(NSEvent *)e {
  if (e.scrollingDeltaY)
    [self pointer:e action:riox::Scroll];
}
- (BOOL)hasMarkedText {
  return self.marked.length != 0;
}
- (NSRange)markedRange {
  return self.hasMarkedText ? NSMakeRange(0, self.marked.length)
                            : NSMakeRange(NSNotFound, 0);
}
- (NSRange)selectedRange {
  return NSMakeRange(self.marked.length, 0);
}
- (void)setMarkedText:(id)value
        selectedRange:(NSRange)selection
     replacementRange:(NSRange)replacement {
  self.marked =
      [value isKindOfClass:NSAttributedString.class] ? [value string] : value;
  self.handled = YES;
  self.needsDisplay = YES;
}
- (void)unmarkText {
  self.marked = nil;
  self.needsDisplay = YES;
}
- (NSArray *)validAttributesForMarkedText {
  return @[];
}
- (NSUInteger)characterIndexForPoint:(NSPoint)p {
  return NSNotFound;
}
- (NSAttributedString *)attributedSubstringForProposedRange:(NSRange)range
                                                actualRange:
                                                    (NSRangePointer)actual {
  return nil;
}
- (NSRect)firstRectForCharacterRange:(NSRange)range
                         actualRange:(NSRangePointer)actual {
  if (actual)
    *actual = range;
  return [self.window
      convertRectToScreen:[self convertRect:NSMakeRect(self.caret.x,
                                                       self.caret.y, 2, 20)
                                     toView:nil]];
}
- (void)insertText:(id)value replacementRange:(NSRange)replacement {
  NSString *text =
      [value isKindOfClass:NSAttributedString.class] ? [value string] : value;
  self.handled = YES;
  [self unmarkText];
  if (!self.owner)
    return;
  for (NSUInteger i = 0; i < text.length; i++) {
    auto c = [text characterAtIndex:i];
    if (CFStringIsSurrogateHighCharacter(c) && i + 1 < text.length &&
        CFStringIsSurrogateLowCharacter([text characterAtIndex:i + 1]))
      self.owner->commit(CFStringGetLongCharacterForSurrogatePair(
          c, [text characterAtIndex:++i]));
    else
      self.owner->commit(c);
  }
}
- (void)doCommandBySelector:(SEL)selector {
  self.handled = self.hasMarkedText;
}
- (void)keyDown:(NSEvent *)e {
  if (!self.owner)
    return;
  if (!self.physicalOnly && self.owner->s.text &&
      !(e.modifierFlags &
        (NSEventModifierFlagCommand | NSEventModifierFlagControl))) {
    self.handled = NO;
    [self interpretKeyEvents:@[ e ]];
    if (self.handled || self.hasMarkedText) {
      [self.consumed addIndex:e.keyCode];
      return;
    }
  }
  auto k = riox::macVirtual(e.keyCode);
  if (k)
    self.owner->emitEvent(riox::KeyDown, 0, 0, k);
}
- (void)keyUp:(NSEvent *)e {
  if ([self.consumed containsIndex:e.keyCode]) {
    [self.consumed removeIndex:e.keyCode];
    return;
  }
  auto k = riox::macVirtual(e.keyCode);
  if (self.owner && k)
    self.owner->emitEvent(riox::KeyUp, 0, 0, k);
}
- (BOOL)performKeyEquivalent:(NSEvent *)e {
  if (e.modifierFlags & NSEventModifierFlagCommand) {
    if (e.keyCode == 13) {
      [self.window performClose:nil];
      return YES;
    }
    if (e.keyCode == 12 || e.keyCode == 46 || e.keyCode == 4)
      return NO;
    [self keyDown:e];
    return YES;
  }
  return NO;
}
- (void)flagsChanged:(NSEvent *)e {
  if (!self.owner)
    return;
  auto flags = e.modifierFlags;
  for (auto pair : {std::pair<NSUInteger, int>{NSEventModifierFlagCommand,
                                               self.nativeCommand ? 91 : 17},
                    {NSEventModifierFlagControl, 17},
                    {NSEventModifierFlagOption, 18},
                    {NSEventModifierFlagShift, 16}}) {
    if ((flags ^ self.flags) & pair.first)
      self.owner->emitEvent(flags & pair.first ? riox::KeyDown : riox::KeyUp, 0,
                            0, pair.second);
  }
  self.flags = flags;
}
- (void)windowDidBecomeKey:(NSNotification *)note {
  if (self.owner && self.owner->link)
    self.owner->focused();
}
- (void)windowDidResignKey:(NSNotification *)note {
  if (self.owner && self.owner->link)
    self.owner->link->sync->focus(false);
  [self.inputContext discardMarkedText];
  [self unmarkText];
  [self.consumed removeAllIndexes];
  self.flags = 0;
  if (self.owner)
    self.owner->emitEvent(riox::Release);
}
- (void)windowDidMiniaturize:(NSNotification *)note {
  if (self.owner)
    self.owner->emitEvent(riox::Pause);
}
- (void)windowDidDeminiaturize:(NSNotification *)note {
  if (self.owner)
    self.owner->emitEvent(riox::Resume);
}
- (void)commitSize {
  if (!self.localSize && self.owner && !self.adjusting &&
      !self.window.miniaturized)
    self.owner->emitEvent(riox::Resize, int(self.bounds.size.width),
                          int(self.bounds.size.height));
}
- (void)windowDidResize:(NSNotification *)note {
  [NSObject cancelPreviousPerformRequestsWithTarget:self
                                           selector:@selector(commitSize)
                                             object:nil];
  if (!self.adjusting)
    [self performSelector:@selector(commitSize) withObject:nil afterDelay:.22];
}
- (BOOL)windowShouldClose:(NSWindow *)sender {
  if (self.owner)
    self.owner->emitEvent(self.owner->s.control ? riox::Close : riox::Detach);
  return NO;
}
- (void)detach:(id)sender {
  if (self.owner)
    self.owner->emitEvent(riox::Detach);
}
@end

class MacView final : public riox::View {
  NSWindow *panel;
  RioxCanvas *canvas;
  NSButton *detach;

public:
  MacView() {
    panel =
        [[NSWindow alloc] initWithContentRect:NSMakeRect(120, 120, 540, 350)
                                    styleMask:NSWindowStyleMaskTitled |
                                              NSWindowStyleMaskResizable |
                                              NSWindowStyleMaskClosable |
                                              NSWindowStyleMaskMiniaturizable
                                      backing:NSBackingStoreBuffered
                                        defer:NO];
    panel.releasedWhenClosed = NO;
    panel.acceptsMouseMovedEvents = YES;
    canvas = [RioxCanvas new];
    canvas.consumed = [NSMutableIndexSet indexSet];
    canvas.owner = this;
    panel.contentView = canvas;
    panel.delegate = canvas;
    [panel makeFirstResponder:canvas];
    auto acc = [NSTitlebarAccessoryViewController new];
    detach = [NSButton buttonWithTitle:@"分离"
                                target:canvas
                                action:@selector(detach:)];
    detach.bezelStyle = NSBezelStyleAccessoryBarAction;
    detach.imagePosition = NSImageLeft;
    detach.imageScaling = NSImageScaleProportionallyDown;
    detach.frame = NSMakeRect(0, 0, 76, 24);
    acc.view = detach;
    acc.layoutAttribute = NSLayoutAttributeRight;
    [panel addTitlebarAccessoryViewController:acc];
  }
  NSImage *thumbnail = nil;
  double nextPreview = 0;
  int previewSeconds = 0;
  void hideRemote() override {
    previewSeconds = 0;
    [panel orderOut:nil];
  }
  void updateVisibility(int seconds) {
    if (separated) return;
    int desired = (panel.occlusionState & NSWindowOcclusionStateVisible) ||
                          panel.miniaturized
                      ? 0
                      : seconds;
    if (desired == previewSeconds)
      return;
    previewSeconds = desired;
    emitEvent(riox::PreviewInterval, 0, 0, desired);
  }
  NSImage *displayIcon() const { return detach.image; }
  void focus() {
    restore();
    if (panel.miniaturized)
      [panel deminiaturize:nil];
    [panel makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
  }
  void configure(bool ime, bool resize, bool nativeCommand) {
    canvas.physicalOnly = !ime;
    canvas.localSize = !resize;
    canvas.nativeCommand = nativeCommand;
  }
  NSImage *mark = nil;
  void setBadge(NSString *key) {
    mark = key ? badge(key) : nil;
    refreshIcon();
  }
  void refreshIcon() override {
    NSImage *app = hasSourceIcon ? appArtwork(s.icon->data(), s.icon->size())
                                 : fallbackImage();
    if (!mark) {
      detach.image = app;
      return;
    }
    NSImage *device = mark;
    detach.image = [NSImage
         imageWithSize:NSMakeSize(128, 128)
               flipped:NO
        drawingHandler:^BOOL(NSRect r) {
          [app drawInRect:r];
          [NSColor.systemTealColor setFill];
          [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(68, 0, 60, 60)]
              fill];
          [device drawInRect:NSMakeRect(76, 8, 44, 44)];
          return YES;
        }];
  }
  ~MacView() {
    [NSObject cancelPreviousPerformRequestsWithTarget:canvas];
    canvas.owner = nullptr;
    panel.delegate = nil;
    [panel close];
  }
  void update(bool, bool changed) override {
    if (changed || !s.pixels) {
      thumbnail = nil;
      nextPreview = 0;
    }
    panel.title = str(title());
    if (changed && !panel.zoomed) {
      canvas.adjusting = YES;
      auto limit = (panel.screen ?: NSScreen.mainScreen).visibleFrame.size;
      double scale = std::min({1., .92 * limit.width / s.window.width,
                               .87 * limit.height / s.window.height});
      [panel setContentSize:NSMakeSize(s.window.width * scale,
                                       s.window.height * scale)];
      canvas.adjusting = NO;
    }
    if (!panel.visible && !panel.miniaturized) {
      static NSPoint next = NSZeroPoint;
      next = [panel cascadeTopLeftFromPoint:next];
      [panel orderFront:nil];
    }
    canvas.needsDisplay = YES;
  }
};

// A dialog without artwork may precede its application's main window.
static NSImage *dockArtwork(const riox::Group &group, riox::View &first) {
  if (!first.hasSourceIcon)
    for (const auto &[id, other] : group.views)
      if (!other->separated && other->hasSourceIcon &&
          other->s.window.app == first.s.window.app)
        return static_cast<MacView *>(other.get())->displayIcon();
  return static_cast<MacView &>(first).displayIcon();
}

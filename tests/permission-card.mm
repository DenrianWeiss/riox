// Build with AppKit, ApplicationServices, Security, UserNotifications and the
// notification engine. Exercise tracking without opening System Settings.
#include <atomic>
#include <cmath>
#include "../apps/notifications/mac.hpp"

@interface CardProbe : RXPermissionCard
@property NSInteger clicks;
@property NSInteger drags;
@end
@implementation CardProbe
- (void)clicked:(id)sender { self.clicks++; }
- (NSDraggingSession *)beginDraggingSessionWithItems:(NSArray<NSDraggingItem *> *)items
                                              event:(NSEvent *)event
                                             source:(id<NSDraggingSource>)source {
  if (items.count == 1 && items.firstObject.draggingFrame.size.width == 446 && [items.firstObject.item isEqual:NSBundle.mainBundle.bundleURL])
    self.drags++;
  return nil;
}
@end
int main() {
  @autoreleasepool {
    [NSApplication sharedApplication];
    auto w = [[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,500,180)
        styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    auto card = [[CardProbe alloc] initWithFrame:NSMakeRect(16,20,446,128)];
    [w.contentView addSubview:card];
    auto button = [NSButton buttonWithTitle:@"打开辅助功能" target:card action:@selector(clicked:)];
    button.frame = NSMakeRect(310,3,128,28);
    [card addSubview:button];
    card.settingsButton = button;
    auto label = [NSTextField labelWithString:@"权限说明"];
    label.frame = NSMakeRect(70,32,340,24);
    auto tile = [[RXDragTile alloc] initWithFrame:NSMakeRect(0,30,446,72)];
    card.tile = tile;
    [card addSubview:tile];
    [tile addSubview:label];
    [tile addSubview:[[NSImageView alloc] initWithFrame:NSMakeRect(9,17,50,50)]];
    auto event = [&](NSEventType type, NSPoint p) {
      return [NSEvent mouseEventWithType:type location:[card convertPoint:p toView:nil]
          modifierFlags:0 timestamp:0 windowNumber:w.windowNumber context:nil
          eventNumber:1 clickCount:1 pressure:1];
    };
    for (auto p : {NSMakePoint(25,58),NSMakePoint(95,74),NSMakePoint(410,63),NSMakePoint(359,14)}) {
      if ([card hitTest:[card convertPoint:p toView:w.contentView]] != card) return 1;
      [card mouseDown:event(NSEventTypeLeftMouseDown,p)];
      p.x += 12;
      [card mouseDragged:event(NSEventTypeLeftMouseDragged,p)];
      [card mouseUp:event(NSEventTypeLeftMouseUp,p)];
    }
    if (card.drags!=4 || card.clicks) return 2;
    [card mouseDown:event(NSEventTypeLeftMouseDown,NSMakePoint(359,14))];
    [card mouseDragged:event(NSEventTypeLeftMouseDragged,NSMakePoint(360,15))];
    [card mouseUp:event(NSEventTypeLeftMouseUp,NSMakePoint(360,15))];
    if (card.clicks!=1 || card.drags!=4) return 3;
    button.enabled = NO;
    [card mouseDown:event(NSEventTypeLeftMouseDown,NSMakePoint(359,14))];
    [card mouseUp:event(NSEventTypeLeftMouseUp,NSMakePoint(359,14))];
    [card mouseDown:event(NSEventTypeLeftMouseDown,NSMakePoint(359,14))];
    [card mouseDragged:event(NSEventTypeLeftMouseDragged,NSMakePoint(369,14))];
    if (card.clicks!=1 || card.drags!=5) return 4;
    puts("Card drag origins and enabled/disabled button behavior passed");
  }
}

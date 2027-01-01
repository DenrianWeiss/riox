#import <AppKit/AppKit.h>
@interface TestCanvas : NSView <NSWindowDelegate>
@end
@implementation TestCanvas
- (BOOL)acceptsFirstResponder {
  return YES;
}
- (void)mouseDown:(NSEvent *)e {
  self.window.title = @"RioxTest click";
  self.needsDisplay = YES;
}
- (void)keyDown:(NSEvent *)e {
  static NSMutableString *text = [NSMutableString string];
  [text appendString:e.characters ?: @""];
  if ([text hasSuffix:@"中文🙂"]) {
    self.window.title = @"RioxTest unicode";
    return;
  }
  if (!e.keyCode || e.keyCode == 100) {
    self.window.title = @"RioxTest key";
    self.needsDisplay = YES;
  }
}
- (void)windowWillClose:(NSNotification *)n {
  [NSApp terminate:nil];
}
- (void)drawRect:(NSRect)dirty {
  [[NSColor systemBlueColor] setFill];
  NSRectFill(self.bounds);
  [self.window.title
         drawAtPoint:NSMakePoint(20, 40)
      withAttributes:@{NSFontAttributeName : [NSFont systemFontOfSize:26]}];
}
@end
int main() {
  @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    auto panel =
        [[NSWindow alloc] initWithContentRect:NSMakeRect(200, 200, 480, 300)
                                    styleMask:NSWindowStyleMaskTitled |
                                              NSWindowStyleMaskClosable |
                                              NSWindowStyleMaskResizable
                                      backing:NSBackingStoreBuffered
                                        defer:NO];
    panel.releasedWhenClosed = NO;
    auto view = [TestCanvas new];
    panel.contentView = view;
    panel.delegate = view;
    panel.title = @"RioxTest";
    [panel makeFirstResponder:view];
    [panel makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    [NSApp run];
  }
}

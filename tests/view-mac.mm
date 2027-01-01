#import <AppKit/AppKit.h>
#include <iostream>
static NSString *str(const std::string &s) {
  return [NSString stringWithUTF8String:s.c_str()] ?: @"";
}
static NSImage *badge(NSString *) { return nil; }
#include "../apps/mac_view.hpp"
int main(int argc, char **argv) {
  if (argc == 1) {
    @autoreleasepool {
      [NSApplication sharedApplication];
      [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
      [NSApp finishLaunching];
      MacView view;
      view.link = std::make_shared<riox::Link>();
      riox::Surface frame;
      frame.window = {42, "editor", "RioxTest", 320, 240};
      frame.version = 1;
      view.accept(frame);
      {
        riox::Group group("local", "test", std::make_shared<riox::Link>());
        auto main = std::make_unique<MacView>();
        auto app = frame;
        app.window.id = 43;
        app.icon = std::make_shared<riox::Bytes>(riox::iconBytes, 255);
        main->accept(app);
        auto image = main->displayIcon();
        group.views[43] = std::move(main);
        if (!image || dockArtwork(group, view) != image) return 20;
        group.views[43]->separated = true;
        if (dockArtwork(group, view) != view.displayIcon()) return 21;
      }
      NSWindow *panel = nil;
      for (NSWindow *window in NSApp.windows)
        if ([window.contentView isKindOfClass:RioxCanvas.class] &&
            ((RioxCanvas *)window.contentView).owner == &view) panel = window;
      if (!panel.visible) return 6;
      view.emitEvent(riox::Detach);
      frame.window.title = "New title";
      view.accept(frame);
      if (panel.visible || !view.separated) return 7;
      view.restore();
      if (!panel.visible || view.separated || ![panel.title hasPrefix:@"New title"]) return 8;
      riox::Group group("test", "Test", view.link);
      for (unsigned i = 1; i <= 3; ++i) {
        auto item = std::make_unique<MacView>();
        item->link = view.link;
        frame.window.id = i;
        frame.window.app = i == 3 ? "other" : "editor";
        item->accept(frame);
        group.views[i] = std::move(item);
      }
      auto editor = [](const riox::View &v){return v.s.window.app == "editor";};
      group.views[1]->focused();
      group.views[2]->focused();
      group.views[3]->focused();
      if (!group.detachTask(editor, false) || group.views[1]->separated ||
          !group.views[2]->separated || group.views[3]->separated) return 9;
      group.restoreAll();
      if (!group.detachTask(editor, true) || !group.views[1]->separated ||
          !group.views[2]->separated || group.views[3]->separated) return 10;
      return 0;
    }
  }
  if (argc != 2)
    return 2;
  @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [NSApp finishLaunching];
    riox::Group group(argv[1], "VM");
    bool detached = false, sent = false,clicked=false;
    for (int i = 0; i < 250; i++)
      @autoreleasepool {
        group.tick([] { return std::make_unique<MacView>(); });
        if (detached && group.hasSeparated() && group.lastError.empty()) {
          group.restoreAll();
          if (group.hasSeparated()) return 6;
          std::cout << "AppKit fusion + detach OK" << std::endl;
          return 0;
        }
        for (NSWindow *w in NSApp.windows) {
          if (![w.contentView isKindOfClass:RioxCanvas.class] ||
              ![w.title hasPrefix:@"RioxTest"])
            continue;
          auto c = (RioxCanvas *)w.contentView;
          if (!detached && c.owner->s.pixels) {
            [w display];
            if (!clicked) {
              if (!c.owner->s.icon || !c.owner->s.text)
                return 3;
              c.owner->emitEvent(riox::Down, 30000, 30000, 1);
              c.owner->emitEvent(riox::Up, 30000, 30000, 1);
              clicked=true;
              continue;
            }
            if(!sent&&[w.title hasPrefix:@"RioxTest click"]){
              [c setMarkedText:@"zhongwen"
                     selectedRange:NSMakeRange(8, 0)
                  replacementRange:NSMakeRange(NSNotFound, 0)];
              if (!c.hasMarkedText)
                return 4;
              [c insertText:@"中文🙂"
                  replacementRange:NSMakeRange(NSNotFound, 0)];
              if (c.hasMarkedText)
                return 5;
              sent = true;
            }
            if (![w.title hasPrefix:@"RioxTest unicode"])
              continue;
            std::cout << "AppKit composition and commit OK" << std::endl;
            [c detach:nil];
            detached = true;
          }
        }
        [NSRunLoop.currentRunLoop
            runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.04]];
      }
    std::cerr << "AppKit timeout clicked="<<clicked<<" sent="<<sent<<" " << group.lastError << std::endl;
  }
  return 1;
}

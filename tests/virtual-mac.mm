#import <AppKit/AppKit.h>
#include <iostream>
#include <fstream>
static NSString *str(const std::string &s) {
  return [NSString stringWithUTF8String:s.c_str()] ?: @"";
}
static NSImage *badge(NSString *) { return nil; }
#include "../apps/mac_view.hpp"
int main(int argc, char **argv) {
  if (argc != 3)
    return 2;
  @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [NSApp finishLaunching];
    riox::Group group(argv[1], "Ubuntu");
    int stage = 0;
    uint64_t first = 0, second = 0;
    for (int i = 0; i < 1500; i++)
      @autoreleasepool {
        group.tick([] { return std::make_unique<MacView>(); });
        if (stage == 2 && !group.lastError.empty() && group.views.empty()) {
          std::cerr << "transport down: " << group.lastError << std::endl;
          stage = 3;
        }
        if (group.views.size() > 2)
          return 3;
        if (group.views.size() == 2) {
          for (auto &[id, v] : group.views) {
            if (v->s.window.title == "RioxHidden")
              return 4;
            if (v->s.window.title == "Other")
              second = id;
            if (v->s.window.title == "RioxTest" && !stage)
              first = id;
          }
          if (first && second && group.views.count(first) &&
              group.views.count(second)) {
            auto &v = *group.views.at(first);
            auto &other = *group.views.at(second);
            int native = 0;
            for (NSWindow *window in NSApp.windows)
              if ([window.contentView isKindOfClass:RioxCanvas.class] &&
                  window.visible) {
                [window display];
                native++;
              }
            if (v.s.pixels && other.s.pixels && native == 2 && v.s.control &&
                other.s.window.title == "Other") {
              if (!stage) {
                std::cout << "2 AppKit windows, ids " << first << " " << second
                          << " codec=" << v.s.codec << std::endl;
                v.emitEvent(riox::Down, 30000, 30000, 1);
                v.emitEvent(riox::Up, 30000, 30000, 1);
                stage = 1;
              } else if (stage == 1 && v.s.window.title == "RioxTest click") {
                v.emitEvent(riox::KeyDown, 0, 0, 16);
                std::ofstream(argv[2]) << "disconnect";
                stage = 2;
              } else if (stage == 3 && v.s.window.title == "RioxTest click") {
                std::cout << "original ids and application state restored"
                          << std::endl;
                v.emitEvent(riox::KeyDown, 0, 0, 119);
                v.emitEvent(riox::KeyUp, 0, 0, 119);
                stage = 4;
              } else if (stage == 4 && v.s.window.title == "RioxTest key") {
                for (auto cp : std::u32string(U"中文🙂"))
                  v.commit(cp);
                stage = 5;
              } else if (stage == 5 && v.s.window.title == "RioxTest unicode") {
                std::cout << "post-reconnect keyboard and Unicode OK; second "
                             "window unchanged"
                          << std::endl;
                return 0;
              }
            }
          }
        }
        [NSRunLoop.currentRunLoop
            runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.04]];
      }
    std::cerr << "virtual test timeout stage=" << stage
              << " views=" << group.views.size() << " error=" << group.lastError
              << std::endl;
    return 1;
  }
}

#import <AppKit/AppKit.h>
#include "../apps/mac_dock.hpp"

// Launch Services may share names for hard links to the same helper.
int main() {
  @autoreleasepool {
    auto first = [[RXDockEntry alloc] initWithLabel:@"RioxTestEditor"];
    auto second = [[RXDockEntry alloc] initWithLabel:@"RioxTestCalculator"];
    if (!first || !second) return 1;
    auto files = [NSMutableSet set];
    for (RXDockEntry *entry in @[first, second]) {
      NSURL *url = entry.task.executableURL;
      if (![url.lastPathComponent isEqual:entry.task.arguments.firstObject])
        return 2;
      id identity = nil;
      if (![url getResourceValue:&identity forKey:NSURLFileResourceIdentifierKey
                            error:nil] || !identity)
        return 3;
      [files addObject:identity];
    }
    return files.count == 2 ? 0 : 4;
  }
}

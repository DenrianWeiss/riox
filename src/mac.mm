#include "core.hpp"
#import <AppKit/AppKit.h>
#include <atomic>
#include <memory>

namespace riox {
static Items scan(const std::string &target, NSURL *__strong *chosen) {
  Items apps;
  NSFileManager *fm = NSFileManager.defaultManager;
  for (NSString *root in @[
         @"/System/Applications", @"/Applications",
         [@"~/Applications" stringByExpandingTildeInPath]
       ]) {
    NSURL *base = [NSURL fileURLWithPath:root isDirectory:YES];
    auto opts = NSDirectoryEnumerationSkipsHiddenFiles |
                NSDirectoryEnumerationSkipsPackageDescendants;
    for (NSURL *url in [fm enumeratorAtURL:base
                includingPropertiesForKeys:nil
                                   options:opts
                              errorHandler:nil]) {
      if (![url.pathExtension.lowercaseString isEqualToString:@"app"])
        continue;
      NSBundle *bundle = [NSBundle bundleWithURL:url];
      if (!bundle.bundleIdentifier.length || !bundle.executableURL ||
          ![NSFileManager.defaultManager isExecutableFileAtPath:bundle.executableURL.path] ||
          [[bundle objectForInfoDictionaryKey:@"LSUIElement"] boolValue] ||
          [[bundle objectForInfoDictionaryKey:@"LSBackgroundOnly"] boolValue])
        continue;
      std::string id = bundle.bundleIdentifier.UTF8String;
      NSString *name =
          [[fm displayNameAtPath:url.path] stringByDeletingPathExtension];
      if (internalApp(id) || maintenanceApp(id, name.UTF8String) || mappedApp(id, name.UTF8String) ||
          internalApp(bundle.executableURL.lastPathComponent.UTF8String))
        continue;
      if (apps.emplace(id, name.UTF8String).second && chosen && id == target)
        *chosen = url;
    }
  }
  return apps;
}
Items localApps() {
  @autoreleasepool {
    return scan("", nullptr);
  }
}
Items localIcons(const Policy &policy) {
  Items out;
  for (const auto &[id, name] : localApps()) {
    if (!policy.publishes(id))
      continue;
    @autoreleasepool {
      auto ws = NSWorkspace.sharedWorkspace;
      auto url = [ws URLForApplicationWithBundleIdentifier:
          [NSString stringWithUTF8String:id.c_str()]];
      if (!url) continue;
      auto icon = [ws iconForFile:url.path];
      NSRect rect = NSMakeRect(0, 0, artworkSide, artworkSide);
      auto image = [icon CGImageForProposedRect:&rect context:nil hints:nil];
      if (!image) continue;
      std::string pixels(artworkBytes, '\0');
      auto cs = CGColorSpaceCreateDeviceRGB();
      auto ctx = CGBitmapContextCreate(pixels.data(), artworkSide, artworkSide, 8,
          artworkSide * 4, cs, kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst);
      CGColorSpaceRelease(cs);
      if (!ctx) continue;
      CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
      CGContextDrawImage(ctx, rect, image);
      CGContextRelease(ctx);
      out.emplace(id, std::move(pixels));
    }
    if (out.size() == 512) break;
  }
  return out;
}
static void openBundle(NSURL *url) {
  auto outcome = std::make_shared<std::atomic<int>>(0);
  [NSWorkspace.sharedWorkspace
      openApplicationAtURL:url
             configuration:NSWorkspaceOpenConfiguration.configuration
         completionHandler:^(NSRunningApplication *app, NSError *error) {
           outcome->store(app && !error ? 1 : -1);
         }];
  NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:10];
  while (!outcome->load() && deadline.timeIntervalSinceNow > 0)
    [NSRunLoop.currentRunLoop
        runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.025]];
  if (outcome->load() != 1)
    throw std::runtime_error("application launch failed or pending");
}
void startLocal(const std::string &id) {
  @autoreleasepool {
    NSURL *url = nil;
    scan(id, &url);
    if (!url)
      throw std::runtime_error("application disappeared");
    openBundle(url);
  }
}
} // namespace riox

#include "appdirs.hpp"
namespace riox {
std::string appIdentity(const fs::path &p) {
  @autoreleasepool {
    NSBundle *bundle =
        [NSBundle bundleWithPath:[NSString stringWithUTF8String:p.c_str()]];
    if (!bundle.executableURL ||
          ![NSFileManager.defaultManager isExecutableFileAtPath:bundle.executableURL.path] || !bundle.bundleIdentifier.length ||
        [[bundle objectForInfoDictionaryKey:@"LSUIElement"] boolValue] ||
        [[bundle objectForInfoDictionaryKey:@"LSBackgroundOnly"] boolValue])
      return {};
    return bundle.bundleIdentifier.UTF8String;
  }
}
void openProgram(const fs::path &p) {
  @autoreleasepool {
    NSURL *url =
        [NSURL fileURLWithPath:[NSString stringWithUTF8String:p.c_str()]
                   isDirectory:YES];
    openBundle(url);
  }
}
} // namespace riox

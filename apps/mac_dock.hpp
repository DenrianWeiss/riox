#pragma once
@interface RXDockEntry : NSObject
@property(copy) NSString *folder;
@property(strong) NSTask *task;
@property(strong) NSFileHandle *input, *output;
@property(strong) NSImage *image;
@property(strong) dispatch_queue_t writer;
@property(copy) void (^action)(char);
- (instancetype)initWithLabel:(NSString *)label;
- (void)updateImage:(NSImage *)image;
@end
@implementation RXDockEntry
- (instancetype)initWithLabel:(NSString *)label {
  if (!(self = [super init])) return nil;
  auto t = [NSTask new];
  t.executableURL = [NSBundle.mainBundle.bundleURL
      URLByAppendingPathComponent:@"Contents/Helpers/RioxDock"];
  // Dock derives the visible name from the launched file, not argv.
  // Give the signed local helper a private, temporary per-app name.
  NSString *safe = [[label componentsSeparatedByCharactersInSet:
      [NSCharacterSet characterSetWithCharactersInString:@"/:\\\n\r"]]
      componentsJoinedByString:@" "];
  if (safe.length > 54)
    safe = [safe substringWithRange:[safe rangeOfComposedCharacterSequencesForRange:NSMakeRange(0,54)]];
  auto fm = NSFileManager.defaultManager;
  self.folder = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
  NSString *file = [self.folder stringByAppendingPathComponent:safe];
  if ([fm createDirectoryAtPath:self.folder withIntermediateDirectories:NO
                      attributes:@{NSFilePosixPermissions:@0700} error:nil] &&
      ![safe hasPrefix:@"."] && safe.length &&
      // Hard links share a file identity. Launch Services may then reuse
      // another running helper's display name for this Dock tile.
      [fm copyItemAtPath:t.executableURL.path toPath:file error:nil])
    t.executableURL = [NSURL fileURLWithPath:file];
  t.arguments = @[label];
  auto inPipe = [NSPipe pipe], outPipe = [NSPipe pipe];
  t.standardInput = inPipe;
  t.standardOutput = outPipe;
  if (![t launchAndReturnError:nil]) return nil;
  self.task = t;
  self.input = inPipe.fileHandleForWriting;
  self.output = outPipe.fileHandleForReading;
  self.writer = dispatch_queue_create("org.cirnobox.riox.dock", DISPATCH_QUEUE_SERIAL);
  __weak RXDockEntry *weak = self;
  self.output.readabilityHandler = ^(NSFileHandle *handle) {
    NSData *data = handle.availableData;
    if (!data.length) {
      handle.readabilityHandler = nil;
      return;
    }

    dispatch_async(dispatch_get_main_queue(), ^{
      RXDockEntry *entry = weak;
      const char *commands = (const char *)data.bytes;
      for (NSUInteger i = 0; entry.action && i < data.length; ++i)
        entry.action(commands[i]);
    });
  };
  return self;
}
- (void)updateImage:(NSImage *)image {
  if (!image || self.image == image) return;
  self.image = image;
  auto bitmap = [[NSBitmapImageRep alloc] initWithData:image.TIFFRepresentation];
  NSData *png = [bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
  if (!png.length || png.length > 1024*1024) return;
  uint32_t size = (uint32_t)png.length;
  auto packet = [NSMutableData dataWithBytes:&size length:4];
  [packet appendData:png];
  auto handle = self.input;
  dispatch_async(self.writer, ^{
    [handle writeData:packet error:nil];
  });
}
- (void)dealloc {
  _output.readabilityHandler = nil;
  [_input closeFile];
  if (_folder) [NSFileManager.defaultManager removeItemAtPath:_folder error:nil];
}
@end

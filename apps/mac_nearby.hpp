#pragma once
@interface RXNearby : NSObject <NSTableViewDataSource, NSTableViewDelegate>
@property(strong) NSArray<NSString *> *names;
@property(strong) NSArray<NSString *> *addresses;
@end
@implementation RXNearby
- (NSInteger)numberOfRowsInTableView:(NSTableView *)table {
  return self.names.count;
}
- (NSView *)tableView:(NSTableView *)table
    viewForTableColumn:(NSTableColumn *)column
                   row:(NSInteger)row {
  auto cell = [NSTableCellView new];
  auto image = [[NSImageView alloc] initWithFrame:NSMakeRect(4, 10, 26, 24)];
  image.image = [NSImage imageWithSystemSymbolName:@"desktopcomputer"
                          accessibilityDescription:@"电脑"];
  image.contentTintColor = NSColor.controlAccentColor;
  [cell addSubview:image];
  auto name = [NSTextField labelWithString:self.names[row]];
  name.frame = NSMakeRect(42, 22, 266, 18);
  name.lineBreakMode = NSLineBreakByTruncatingTail;
  [cell addSubview:name];
  auto detail = [NSTextField labelWithString:self.addresses[row]];
  detail.frame = NSMakeRect(42, 3, 266, 17);
  detail.font = [NSFont systemFontOfSize:11];
  detail.textColor = NSColor.secondaryLabelColor;
  [cell addSubview:detail];
  return cell;
}
@end

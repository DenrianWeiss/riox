// Run only in a user session. Use a unique test tag, never the release key.
#include <atomic>
#include <cmath>
#include "../apps/notifications/mac.hpp"

int main() {
  @autoreleasepool {
    using namespace notices;
    rememberMirror(@"Calendar — Lab");
    if (!isMirror(@"Calendar — Lab，meeting") ||
        !isMirror(@"Calendar — Lab title, body") ||
        isMirror(@"Calendar — Laboratory, message") ||
        isMirror(@"Other, Calendar — Lab") || isMirror(nil))
      return 1;
    NSData *tag = [[@"org.cirnobox.riox.test."
        stringByAppendingString:NSUUID.UUID.UUIDString]
        dataUsingEncoding:NSUTF8StringEncoding];
    auto key = historyKey(tag);
    if (!key)
      return 2;
    NSDictionary *query = @{
      (id)kSecClass : (id)kSecClassKey,
      (id)kSecAttrKeyClass : (id)kSecAttrKeyClassPrivate,
      (id)kSecAttrApplicationTag : tag,
      (id)kSecAttrKeyType : (id)kSecAttrKeyTypeECSECPrimeRandom
    };
    NSMutableDictionary *read = [query mutableCopy];
    read[(id)kSecReturnAttributes] = @YES;
    CFTypeRef ref = nullptr;
    auto status = SecItemCopyMatching((__bridge CFDictionaryRef)read, &ref);
    NSDictionary *attrs = CFBridgingRelease(ref);
    auto again = historyKey(tag);
    bool same = again && CFEqual(key, again);
    auto label = (NSString *)attrs[(id)kSecAttrLabel];
    bool named = [label isEqualToString:@"Riox 通知历史加密密钥"];
    printf("lookup=%d named=%d same=%d\n", (int)status, named, same);
    if (again)
      CFRelease(again);
    CFRelease(key);
    if (SecItemDelete((__bridge CFDictionaryRef)query) != errSecSuccess)
      return 3;
    return status || !named || !same ? 4 : 0;
  }
}

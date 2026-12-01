#include <chrono>
#include <string_view>

#import <AppKit/AppKit.h>
#include <CoreFoundation/CoreFoundation.h>

bool ReadModPreReleaseUpdatesMac()
{
  // Game-thread reads share the launcher's subscription, independent of the active profile.
  // This adapter never sets preferences. Refresh only this explicit domain's cached reads.
  using Clock = std::chrono::steady_clock;
  static auto next = Clock::time_point{};
  static bool pre = false;
  const auto now = Clock::now();
  if (now < next)
    return pre;
  next = now + std::chrono::seconds{5};

  const auto domain = CFSTR("com.stfcmod.startrekpatch");
  const bool refreshed = CFPreferencesSynchronize(domain, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
  const auto value = refreshed ? CFPreferencesCopyValue(CFSTR("launcher.modUpdateChannel"), domain,
                                                       kCFPreferencesCurrentUser, kCFPreferencesAnyHost)
                               : nullptr;
  pre = value && CFGetTypeID(value) == CFStringGetTypeID()
        && CFStringCompare(static_cast<CFStringRef>(value), CFSTR("pre"), 0) == kCFCompareEqualTo;
  if (value)
    CFRelease(value);
  return pre;
}

bool OpenModReleaseMac(std::string_view url)
{
  @autoreleasepool {
    NSString* text = [[NSString alloc] initWithBytes:url.data() length:url.size() encoding:NSUTF8StringEncoding];
    NSURL* address = text ? [NSURL URLWithString:text] : nil;
    const bool opened = address && [[NSWorkspace sharedWorkspace] openURL:address];
#if !__has_feature(objc_arc)
    [text release];
#endif
    return opened;
  }
}

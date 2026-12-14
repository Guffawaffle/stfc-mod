#include "mod_updates.h"
#include <chrono>
#include <string_view>

#import <AppKit/AppKit.h>
#include <CoreFoundation/CoreFoundation.h>

namespace
{
  using Clock = std::chrono::steady_clock;
  const auto        channel_key = CFSTR("launcher.modUpdateChannel");
  const auto        domain      = CFSTR("com.stfcmod.startrekpatch");
  Clock::time_point next_read{};
  bool              include_pre_release = false;

  // The preference belongs to the launcher and is shared by all profiles.
  bool RefreshPreference()
  {
    next_read = Clock::now() + std::chrono::seconds{5};
    if (!CFPreferencesSynchronize(domain, kCFPreferencesCurrentUser, kCFPreferencesAnyHost))
      return false;
    const auto value = CFPreferencesCopyValue(channel_key, domain, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    include_pre_release = value && CFEqual(value, CFSTR("pre"));
    if (value)
      CFRelease(value);
    return true;
  }
} // namespace

bool ReadModPreReleaseUpdatesMac()
{
  if (Clock::now() >= next_read)
    RefreshPreference();
  return include_pre_release;
}

bool mod_updates::SetPreReleaseUpdatesMac(bool enabled)
{
  CFPreferencesSetValue(channel_key, enabled ? CFSTR("pre") : CFSTR("release"), domain,
                        kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
  return RefreshPreference() && include_pre_release == enabled;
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

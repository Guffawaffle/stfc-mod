#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string_view>

namespace mod_updates
{
enum class Channel { Release, Pre, Dev };

// A stable-only build can hide the preview switch without changing DEV subscriptions.
inline constexpr bool kChannelSelectionEnabled =
#if defined(STFC_UPDATE_CHANNEL_SELECTION) && STFC_UPDATE_CHANNEL_SELECTION
    true;
#else
    false;
#endif

inline constexpr Channel EffectiveUpdateSubscription(Channel requested)
{ return kChannelSelectionEnabled || requested == Channel::Dev ? requested : Channel::Release; }

// Only local core builds opt into previews through the manual download action.
// Other unpublished builds keep their stable recovery path.
inline constexpr bool LocalCiBuild(std::string_view display)
{ return display.ends_with(" · CI local"); }

inline constexpr Channel LocalDownloadChannel(std::string_view display, Channel subscription)
{ return LocalCiBuild(display) && subscription == Channel::Pre ? Channel::Pre : Channel::Release; }

inline constexpr std::chrono::hours AutomaticCheckInterval(Channel subscription)
{ return std::chrono::hours{subscription == Channel::Pre ? 1 : 24}; }

inline constexpr std::chrono::seconds AutomaticCheckDelay(Channel subscription, int64_t last, int64_t now)
{
  using namespace std::chrono_literals;
  if (last <= 0 || last > now)
    return 0s;
  return std::max(0s, AutomaticCheckInterval(subscription) - std::chrono::seconds(now - last));
}
} // namespace mod_updates

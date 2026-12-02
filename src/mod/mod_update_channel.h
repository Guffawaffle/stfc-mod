#pragma once

namespace mod_updates
{
enum class Channel { Release, Pre, Dev };

// Retain channel selection for a later rollout. Normal packages follow stable releases until enabled at build time.
inline constexpr bool kChannelSelectionEnabled =
#if defined(STFC_UPDATE_CHANNEL_SELECTION) && STFC_UPDATE_CHANNEL_SELECTION
    true;
#else
    false;
#endif

inline constexpr Channel EffectiveUpdateSubscription(Channel requested)
{ return kChannelSelectionEnabled || requested == Channel::Dev ? requested : Channel::Release; }
} // namespace mod_updates

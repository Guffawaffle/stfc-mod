#pragma once

#include "mod_update_channel.h"
#include "release_version.h"

#include <nlohmann/json.hpp>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace mod_updates
{
inline std::string_view ChannelKey(Channel channel)
{
  switch (channel) {
    case Channel::Release:
      return "release";
    case Channel::Pre:
      return "pre";
    case Channel::Dev:
      return "dev";
  }
  return {};
}

using ReleaseVersion = mod_version::Version;

inline std::optional<ReleaseVersion> ParseReleaseTag(std::string_view tag, Channel channel)
{
  if (!tag.starts_with('v'))
    return {};
  const auto version = mod_version::Parse(tag.substr(1));
  if (!version)
    return {};
  using mod_version::Family;
  using mod_version::Stage;
  const auto expected = channel == Channel::Release         ? Stage::Release
                        : channel == Channel::Dev           ? Stage::Dev
                        : version->family == Family::Legacy ? Stage::Release
                                                            : Stage::Rc;
  return version->stage == expected ? version : std::nullopt;
}

// A package's published track is separate from the player's update subscription.
// Legacy labels and development packages do not identify a supported signed-package track.
inline std::optional<Channel> PublishedChannel(const ReleaseVersion& version)
{
  if (version.family != mod_version::Family::Independent)
    return {};
  if (version.stage == mod_version::Stage::Release)
    return Channel::Release;
  if (version.stage == mod_version::Stage::Rc)
    return Channel::Pre;
  return {};
}

inline std::optional<Channel> PublishedChannel(std::string_view tag)
{
  const auto version = tag.starts_with('v') ? mod_version::Parse(tag.substr(1)) : std::nullopt;
  return version ? PublishedChannel(*version) : std::nullopt;
}

struct InstalledRelease {
  Channel        channel;
  ReleaseVersion version;
  std::string    tag{};
};

inline std::optional<InstalledRelease> IdentifyRelease(std::string_view display)
{
  constexpr std::array labels{std::pair{Channel::Release, std::string_view{" · Release"}},
                              std::pair{Channel::Pre, std::string_view{" · Pre"}},
                              std::pair{Channel::Dev, std::string_view{" · DEV"}}};
  for (const auto& [channel, suffix] : labels) {
    if (!display.ends_with(suffix))
      continue;
    const auto tag = "v" + std::string(display.substr(0, display.size() - suffix.size()));
    if (const auto version = ParseReleaseTag(tag, channel))
      return InstalledRelease{channel, *version, tag};
  }
  return {};
}

enum class CheckStatus { Idle, Current, Available, Failed };

struct PublicationDates {
  std::string installed, available;
};

struct CheckResult {
  CheckStatus                     status = CheckStatus::Failed;
  std::string                     tag;
  std::optional<PublicationDates> publication{};
};

inline bool IsIgnoredUpdate(const CheckResult& result, std::string_view ignored_tag)
{ return result.status == CheckStatus::Available && !ignored_tag.empty() && result.tag == ignored_tag; }

inline CheckResult RestoreCheck(std::string_view tag, const InstalledRelease& installed)
{
  const auto available = ParseReleaseTag(tag, installed.channel);
  if (!available)
    return {CheckStatus::Idle, {}};
  return {*available > installed.version ? CheckStatus::Available : CheckStatus::Current, std::string(tag)};
}

// Pre subscriptions include final releases. Compare against the installed version
// even when the player changes tracks; selecting another track never offers a downgrade.
inline std::optional<ReleaseVersion> ParseSubscribedTag(std::string_view tag, Channel subscription)
{
  auto available = ParseReleaseTag(tag, subscription);
  if (!available && subscription == Channel::Pre)
    available = ParseReleaseTag(tag, Channel::Release);
  return available;
}

inline CheckResult RestoreCheck(std::string_view tag, const InstalledRelease& installed, Channel subscription)
{
  const auto available = ParseSubscribedTag(tag, subscription);
  if (!available)
    return {CheckStatus::Idle, {}};
  return {*available > installed.version ? CheckStatus::Available : CheckStatus::Current, std::string(tag)};
}

inline constexpr size_t max_index_bytes = 4096;

namespace detail
{
  inline nlohmann::json IndexChannels(std::string_view body)
  {
    if (body.empty() || body.size() > max_index_bytes)
      return {};
    auto index = nlohmann::json::parse(body, nullptr, false);
    if (!index.is_object() || !index.contains("schema") || !index["schema"].is_number_integer() || index["schema"] != 1
        || !index.contains("channels") || !index["channels"].is_object())
      return {};
    // Shipped clients keep reading channels, which can offer an updater bridge.
    // A bridge-capable client follows currentChannels without changing feed URLs.
    // A malformed current map must not silently strand it on the bridge again.
    if (const auto current = index.find("currentChannels"); current != index.end())
      return current->is_object() ? std::move(*current) : nlohmann::json{};
    return std::move(index["channels"]);
  }

  struct ReleaseCandidate {
    std::string    tag;
    ReleaseVersion version;
    Channel        channel;
  };

  struct SubscriptionCandidates {
    ReleaseCandidate                 stable;
    std::optional<ReleaseCandidate> preview;
  };

  inline std::optional<SubscriptionCandidates> ReadSubscriptionCandidates(std::string_view body,
                                                                          Channel subscription)
  {
    if (subscription != Channel::Release && subscription != Channel::Pre)
      return {};
    const auto channels = IndexChannels(body);
    if (!channels.is_object())
      return {};
    const auto release = channels.find(ChannelKey(Channel::Release));
    if (release == channels.end() || !release->is_string())
      return {};
    const auto& stable_tag = release->get_ref<const std::string&>();
    const auto stable      = ParseReleaseTag(stable_tag, Channel::Release);
    if (!stable)
      return {};
    SubscriptionCandidates candidates{{stable_tag, *stable, Channel::Release}, {}};
    if (subscription == Channel::Pre) {
      const auto pre = channels.find(ChannelKey(Channel::Pre));
      if (pre != channels.end()) {
        if (!pre->is_string())
          return {};
        const auto& pre_tag = pre->get_ref<const std::string&>();
        if (!pre_tag.empty()) {
          const auto preview = ParseReleaseTag(pre_tag, Channel::Pre);
          if (!preview)
            return {};
          candidates.preview = ReleaseCandidate{pre_tag, *preview, Channel::Pre};
        }
      }
    }
    return candidates;
  }
} // namespace detail

inline CheckResult CheckIndex(std::string_view body, const InstalledRelease& installed)
{
  const auto channels = detail::IndexChannels(body);
  if (!channels.is_object())
    return {};
  const auto entry = channels.find(ChannelKey(installed.channel));
  if (entry == channels.end() || !entry->is_string())
    return {};
  auto result = RestoreCheck(entry->get_ref<const std::string&>(), installed);
  return result.status == CheckStatus::Idle ? CheckResult{} : std::move(result);
}

inline CheckResult CheckIndex(std::string_view body, const InstalledRelease& installed, Channel subscription)
{
  if (subscription == Channel::Dev)
    return CheckIndex(body, InstalledRelease{Channel::Dev, installed.version});
  auto candidates = detail::ReadSubscriptionCandidates(body, subscription);
  if (!candidates)
    return {};
  // Keep the Release entry on ties, including historical identical channel tags.
  auto& candidate = candidates->preview && candidates->preview->version > candidates->stable.version
                        ? *candidates->preview
                        : candidates->stable;
  return {candidate.version > installed.version ? CheckStatus::Available : CheckStatus::Current,
          std::move(candidate.tag)};
}

// A local build has no installed publication date or signed tag. Its compiled
// base still sets the lower bound, with CI ordered before RC and final.
inline CheckResult CheckLocalIndex(std::string_view body, std::string_view base, Channel channel)
{
  auto current = mod_version::Parse(base);
  if (!current || PublishedChannel(*current) != Channel::Release || channel == Channel::Dev)
    return {};
  current->stage = mod_version::Stage::Ci;
  return CheckIndex(body, InstalledRelease{Channel::Release, *current}, channel);
}
} // namespace mod_updates

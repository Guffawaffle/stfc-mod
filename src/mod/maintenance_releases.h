#pragma once

// Recovery history is release discovery, not package authority. The selected
// manifest, payload hash and publisher still require verification before use.
#include "release_index.h"

#include <algorithm>
#include <map>
#include <stdexcept>
#include <vector>

namespace mod_updates
{
inline constexpr size_t max_maintenance_releases_bytes = 8 * 1024 * 1024;
inline constexpr size_t maintenance_release_page_size  = 100;
inline constexpr size_t max_maintenance_release_pages  = 10;

// First release with the unified Play/Mod window. Older packages stay available
// for explicit repair, including when an older public recommendation is pinned.
inline bool SupportsUnifiedLauncher(std::string_view tag)
{
  if (tag.starts_with('v'))
    tag.remove_prefix(1);
  const auto floor     = mod_version::Parse("2.9.0");
  const auto candidate = mod_version::Parse(tag);
  return candidate && candidate->family == floor->family && candidate->base >= floor->base;
}

struct ReleaseChoice {
  std::string tag, version, published_at;
  bool        recommended = false;
  Channel     channel     = Channel::Release;
  // Display text from the release listing. It never establishes package identity.
  std::string release_notes;
};

namespace maintenance_detail
{
  inline std::string ReleaseNotes(const nlohmann::json& release)
  {
    const auto body = release.find("body");
    if (body == release.end() || !body->is_string())
      return {};
    const auto& text = body->get_ref<const std::string&>();
    constexpr size_t limit = 16 * 1024;
    auto end = std::min(text.size(), limit);
    // The JSON parser has validated UTF-8. Do not split a character at the display bound.
    while (end < text.size() && end && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80)
      --end;
    std::string result;
    result.reserve(end);
    for (size_t i = 0; i < end; ++i) {
      const auto c = static_cast<unsigned char>(text[i]);
      if (c == '\r') {
        if (i + 1 == end || text[i + 1] != '\n')
          result += '\n';
      } else if (c == '\n' || c == '\t' || (c >= 0x20 && c != 0x7f))
        result += static_cast<char>(c);
      else
        result += ' ';
    }
    if (end < text.size())
      result += "\n\n[Notes shortened for this view.]";
    return result;
  }

  inline nlohmann::json ReadJson(std::string_view text, size_t bound)
  {
    if (text.empty() || text.size() > bound)
      throw std::runtime_error("Release discovery returned an empty or oversized response.");
    const auto result = nlohmann::json::parse(
        text,
        [](int depth, nlohmann::json::parse_event_t, nlohmann::json&) {
          if (depth > 16)
            throw std::runtime_error("Release discovery returned excessively nested metadata.");
          return true;
        },
        false);
    if (result.is_discarded())
      throw std::runtime_error("Release discovery returned invalid JSON.");
    return result;
  }

  inline bool AppendPage(nlohmann::json& releases, size_t& received, std::string_view text)
  {
    if (received >= max_maintenance_releases_bytes)
      throw std::runtime_error("Release discovery exceeded its combined response limit.");
    const auto page = ReadJson(text, max_maintenance_releases_bytes - received);
    if (!page.is_array() || page.size() > maintenance_release_page_size || !releases.is_array()
        || releases.size() + page.size() > maintenance_release_page_size * max_maintenance_release_pages)
      throw std::runtime_error("Release discovery did not return a bounded history page.");
    received += text.size();
    for (const auto& release : page)
      releases.push_back(release);
    return page.size() < maintenance_release_page_size;
  }

  inline bool PublishedTimestamp(std::string_view text)
  {
    if (text.size() != 20 || text[4] != '-' || text[7] != '-' || text[10] != 'T' || text[13] != ':' || text[16] != ':'
        || text[19] != 'Z')
      return false;
    const auto number = [&](size_t start, size_t count) {
      int result = 0;
      for (size_t i = start; i != start + count; ++i) {
        if (text[i] < '0' || text[i] > '9')
          return -1;
        result = result * 10 + text[i] - '0';
      }
      return result;
    };
    const auto year = number(0, 4), month = number(5, 2), day = number(8, 2);
    const auto hour = number(11, 2), minute = number(14, 2), second = number(17, 2);
    if (year < 1970 || month < 1 || month > 12 || day < 1 || hour < 0 || hour > 23 || minute < 0 || minute > 59
        || second < 0 || second > 59)
      return false;
    constexpr std::array days{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool           leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    return day <= days[month - 1] + (month == 2 && leap);
  }

  inline bool StableTag(std::string_view tag)
  {
    if (tag.size() > 64)
      return false;
    const auto version = ParseReleaseTag(tag, Channel::Release);
    return version && version->family == mod_version::Family::Independent;
  }

  inline std::string Recommendation(std::string_view text)
  {
    const auto index = ReadJson(text, max_index_bytes);
    if (!index.is_object() || !index.contains("schema") || !index["schema"].is_number_integer() || index["schema"] != 1
        || !index.contains("channels") || !index["channels"].is_object())
      throw std::runtime_error("The release recommendation feed is invalid.");
    const auto& channels = index.contains("currentChannels") ? index["currentChannels"] : index["channels"];
    if (!channels.is_object() || !channels.contains("release") || !channels["release"].is_string())
      throw std::runtime_error("The release recommendation feed has no valid Release channel.");
    const auto tag = channels["release"].get<std::string>();
    if (!StableTag(tag))
      throw std::runtime_error("The release recommendation is not a supported stable fork release.");
    return tag;
  }
} // namespace maintenance_detail

// Keep the most recently published selected releases and also the stable recommendation,
// which may deliberately be older. An absent recommendation's publication date
// stays unknown; no release asset URL or package authority is inferred here.
// An empty feed means its recommendation is unavailable; explicit history
// selection remains possible. A malformed nonempty feed is refused. Partial
// pagination can allow an empty intermediate selection; final discovery cannot.
inline std::vector<ReleaseChoice> SelectMaintenanceReleases(std::string_view github_release_list,
                                                            std::string_view update_index, size_t limit = 5,
                                                            bool allow_empty = false, bool include_prereleases = false)
{
  if (limit == 0 || limit > 20)
    throw std::runtime_error("Release history must request between 1 and 20 recent releases.");
  const auto recommended = update_index.empty() ? std::string{} : maintenance_detail::Recommendation(update_index);
  const auto releases    = maintenance_detail::ReadJson(github_release_list, max_maintenance_releases_bytes);
  if (!releases.is_array() || releases.size() > maintenance_release_page_size * max_maintenance_release_pages)
    throw std::runtime_error("Release discovery did not return a bounded release list.");
  std::map<std::string, ReleaseChoice> unique;
  for (const auto& release : releases) {
    if (!release.is_object() || !release.contains("draft") || !release["draft"].is_boolean()
        || !release.contains("prerelease") || !release["prerelease"].is_boolean())
      throw std::runtime_error("Release discovery returned an invalid publication state.");
    const bool prerelease = release["prerelease"].get<bool>();
    if (release["draft"].get<bool>() || (prerelease && !include_prereleases)) {
      if (release.contains("tag_name") && release["tag_name"].is_string()
          && release["tag_name"].get_ref<const std::string&>() == recommended)
        throw std::runtime_error("The recommended release is not published as a stable release.");
      continue;
    }
    if (!release.contains("tag_name") || !release["tag_name"].is_string())
      throw std::runtime_error("Release discovery returned a missing or invalid tag.");
    const auto tag = release["tag_name"].get<std::string>();
    if (tag == recommended && prerelease)
      throw std::runtime_error("The recommended release is not published as a stable release.");
    const auto channel = tag.size() <= 64 ? PublishedChannel(tag) : std::nullopt;
    if (!channel || (*channel == Channel::Pre) != prerelease)
      continue;
    if (!release.contains("published_at") || release["published_at"].is_null()) {
      if (tag == recommended)
        throw std::runtime_error("The recommended release has no publication date.");
      continue;
    }
    if (!release["published_at"].is_string())
      throw std::runtime_error("Release discovery returned an invalid publication date.");
    const auto published = release["published_at"].get<std::string>();
    if (!maintenance_detail::PublishedTimestamp(published))
      throw std::runtime_error("Release discovery returned an invalid UTC publication date.");
    ReleaseChoice choice{tag,       tag.substr(1),
                         published, tag == recommended && SupportsUnifiedLauncher(tag),
                         *channel,  maintenance_detail::ReleaseNotes(release)};
    const auto [existing, inserted] = unique.emplace(tag, std::move(choice));
    if (!inserted && existing->second.published_at != published)
      throw std::runtime_error("Release discovery returned conflicting publication dates for one release.");
  }
  std::vector<ReleaseChoice> result;
  result.reserve(unique.size() + 1);
  for (const auto& [tag, release] : unique)
    result.push_back(release);
  std::sort(result.begin(), result.end(), [](const auto& left, const auto& right) {
    if (left.published_at != right.published_at)
      return left.published_at > right.published_at;
    return *ParseReleaseTag(left.tag, left.channel) > *ParseReleaseTag(right.tag, right.channel);
  });
  if (result.size() > limit)
    result.resize(limit);
  if (!recommended.empty()
      && std::none_of(result.begin(), result.end(), [&](const auto& release) { return release.tag == recommended; })) {
    const auto found = unique.find(recommended);
    result.push_back(
        found != unique.end()
            ? found->second
            : ReleaseChoice{
                  recommended, recommended.substr(1), {}, SupportsUnifiedLauncher(recommended), Channel::Release, {}});
  }
  if (result.empty() && !allow_empty)
    throw std::runtime_error("No published stable releases or release recommendation are available.");
  return result;
}
} // namespace mod_updates

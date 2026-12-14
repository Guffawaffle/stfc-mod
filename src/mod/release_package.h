#pragma once

// Public release selection reuses the installed channel/version grammar. A manifest's
// hashes bind the download; the platform must additionally verify its pinned publisher.
#include "release_index.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace mod_updates
{
inline constexpr std::string_view package_repository   = "Guffawaffle/stfc-mod";
inline constexpr std::string_view package_release_root = "https://github.com/Guffawaffle/stfc-mod/releases/download/";
inline constexpr std::string_view update_index_url =
    "https://raw.githubusercontent.com/Guffawaffle/stfc-mod/play/releases/update-index-v2.json";
inline constexpr size_t           max_package_manifest_bytes = 128 * 1024;
inline constexpr size_t           max_windows_update_bytes   = 128 * 1024 * 1024;

// Bounded HTTPS worker I/O shared by discovery and package downloads. Asset
// redirects are restricted to GitHub's known HTTPS release hosts.
std::string FetchReleaseBody(std::string url, size_t limit, bool asset_redirects = false);
std::string FetchReleaseBodyCancellable(std::string url, size_t limit, bool asset_redirects,
                                        const std::function<bool()>& cancelled);
CheckResult FetchUpdateRecommendation(const InstalledRelease& installed, Channel subscription,
                                      const std::function<bool()>& cancelled = {});

inline bool LowerHex(std::string_view value, size_t count)
{ return value.size() == count && value.find_first_not_of("0123456789abcdef") == std::string_view::npos; }

struct ReleaseAsset {
  std::string tag, version, source_commit, sha256, profiles_revision, name;
  std::string Url() const
  { return std::string(package_release_root) + tag + "/" + name; }
};

inline std::optional<ReleaseAsset> SelectReleaseAsset(std::string_view text, std::string_view tag, Channel channel,
                                                      std::string_view name)
{
  // DEV's trust/package format is separate. This study only installs signed independent Release/Pre artifacts.
  const auto version = ParseReleaseTag(tag, channel);
  if (!version || version->family != mod_version::Family::Independent || channel == Channel::Dev
      || (name != "version.dll" && name != "stfc-community-mod-installer.dmg") || text.empty()
      || text.size() > max_package_manifest_bytes)
    return {};
  const auto data = nlohmann::json::parse(text, nullptr, false);
  if (!data.is_object())
    return {};
  const auto string_value = [&](const char* key) -> std::string {
    const auto entry = data.find(key);
    return entry != data.end() && entry->is_string() ? entry->get<std::string>() : std::string{};
  };
  const auto prerelease = data.find("prerelease");
  if (string_value("repository") != package_repository || string_value("tag") != tag
      || string_value("sourceBranch") != (channel == Channel::Pre ? "play" : "main") || prerelease == data.end()
      || !prerelease->is_boolean() || prerelease->get<bool>() != (channel == Channel::Pre))
    return {};
  const auto selection = data.find("featureSelection");
  if (selection == data.end() || !selection->is_object())
    return {};
  for (const auto [key, expected] : {std::pair{"profiles", true}, std::pair{"aai", false}, std::pair{"uiLab", false}}) {
    const auto field = selection->find(key);
    if (field == selection->end() || !field->is_boolean() || field->get<bool>() != expected)
      return {};
  }
  ReleaseAsset result{
      std::string(tag), std::string(tag.substr(1)), string_value("sourceCommit"), {}, string_value("profilesRevision"),
      std::string(name)};
  if (!LowerHex(result.source_commit, 40) || !LowerHex(result.profiles_revision, 40))
    return {};
  const auto hashes = data.find("payloadSha256");
  if (hashes == data.end() || !hashes->is_object())
    return {};
  const auto digest = hashes->find(name);
  if (digest == hashes->end() || !digest->is_string())
    return {};
  result.sha256 = digest->get<std::string>();
  return LowerHex(result.sha256, 64) ? std::optional{std::move(result)} : std::nullopt;
}

inline bool UpdateDownloadUrl(std::string_view url)
{
  // GitHub release assets redirect to this exact HTTPS host. No supplied endpoint,
  // credentials, alternate repository or plaintext redirect is accepted.
  constexpr std::string_view origins[]{"https://github.com/", "https://release-assets.githubusercontent.com/",
                                       "https://objects.githubusercontent.com/"};
  for (const auto origin : origins)
    if (url.starts_with(origin))
      return url.find_first_of("\r\n\\") == std::string_view::npos;
  return false;
}
} // namespace mod_updates

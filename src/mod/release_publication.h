#pragma once

#include "release_index.h"

namespace mod_updates
{
inline constexpr size_t max_release_publication_bytes = 512 * 1024;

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
      result = result * 10 + (text[i] - '0');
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

inline std::optional<std::string> ReadReleasePublication(std::string_view body, std::string_view tag, Channel channel)
{
  if (body.empty() || body.size() > max_release_publication_bytes)
    return {};
  const auto release = nlohmann::json::parse(body, nullptr, false);
  if (!release.is_object())
    return {};
  const auto name = release.find("tag_name"), draft = release.find("draft"), preview = release.find("prerelease"),
             date = release.find("published_at");
  if (name == release.end() || !name->is_string() || name->get_ref<const std::string&>() != tag
      || draft == release.end() || !draft->is_boolean() || draft->get<bool>() || preview == release.end()
      || !preview->is_boolean() || preview->get<bool>() != (channel == Channel::Pre) || date == release.end()
      || !date->is_string())
    return {};
  const auto& published = date->get_ref<const std::string&>();
  return PublishedTimestamp(published) ? std::optional{published} : std::nullopt;
}

inline CheckResult CheckPublication(std::string_view tag, Channel channel, const std::string& installed_date,
                                    const auto& publication)
{
  auto date = publication(tag, channel);
  if (!date)
    return {};
  // Both dates are canonical UTC strings, so their lexicographic order is chronological.
  if (*date < installed_date)
    return {CheckStatus::Current, {}};
  return {CheckStatus::Available, std::string(tag), PublicationDates{installed_date, std::move(*date)}};
}

// Ordinary callers supply an installation identified by IdentifyRelease and exact,
// verified publication metadata for each requested tag.
inline CheckResult CheckPublishedIndex(std::string_view body, const InstalledRelease& installed, Channel subscription,
                                       const auto& publication)
{
  const auto candidates = detail::ReadSubscriptionCandidates(body, subscription);
  if (!candidates)
    return {};
  const auto* preview = candidates->preview && candidates->preview->version != candidates->stable.version
                            ? &*candidates->preview
                            : nullptr;
  std::array  ordered{&candidates->stable, preview};
  if (preview && preview->version > candidates->stable.version)
    std::swap(ordered[0], ordered[1]);
  if (ordered[0]->version <= installed.version)
    return {CheckStatus::Current, {}};

  const auto installed_date = publication(installed.tag, installed.channel);
  if (!installed_date)
    return {};
  bool unverified = false;
  for (const auto* candidate : ordered) {
    if (!candidate || candidate->version <= installed.version)
      continue;
    auto result = CheckPublication(candidate->tag, candidate->channel, *installed_date, publication);
    if (result.status == CheckStatus::Available)
      return result;
    unverified |= result.status == CheckStatus::Failed;
  }
  return {unverified ? CheckStatus::Failed : CheckStatus::Current, {}};
}

// Download honors the checked offer. A new Check is required to select another release.
inline std::optional<Channel> VerifyPublishedOffer(std::string_view tag, const InstalledRelease& installed,
                                                   Channel subscription, const auto& publication)
{
  const auto version = ParseSubscribedTag(tag, subscription);
  if (!version || *version <= installed.version)
    return {};
  const auto channel = PublishedChannel(*version);
  if (!channel)
    return {};
  const auto installed_date = publication(installed.tag, installed.channel);
  if (!installed_date || CheckPublication(tag, *channel, *installed_date, publication).status != CheckStatus::Available)
    return {};
  return channel;
}

inline nlohmann::json SavePublishedCheck(const CheckResult& checked, const InstalledRelease& installed)
{
  if (checked.status == CheckStatus::Current)
    return {{"installed_tag", installed.tag}, {"available_tag", ""}};
  if (checked.status != CheckStatus::Available || !checked.publication)
    return {};
  return {{"installed_tag", installed.tag},
          {"available_tag", checked.tag},
          {"installed_published_at", checked.publication->installed},
          {"available_published_at", checked.publication->available}};
}

inline CheckResult RestorePublishedCheck(const nlohmann::json& saved, const InstalledRelease& installed,
                                         Channel subscription)
{
  const CheckResult idle{CheckStatus::Idle, {}};
  if (!saved.is_object())
    return idle;
  const auto baseline = saved.find("installed_tag"), candidate = saved.find("available_tag");
  if (baseline == saved.end() || !baseline->is_string() || baseline->get_ref<const std::string&>() != installed.tag
      || installed.tag.empty() || candidate == saved.end() || !candidate->is_string())
    return idle;
  const auto& tag = candidate->get_ref<const std::string&>();
  if (tag.empty())
    return {CheckStatus::Current, {}};
  const auto version = ParseSubscribedTag(tag, subscription);
  if (!version || *version <= installed.version)
    return idle;
  const auto baseline_date = saved.find("installed_published_at"), date = saved.find("available_published_at");
  if (baseline_date == saved.end() || !baseline_date->is_string() || date == saved.end() || !date->is_string())
    return idle;
  const auto& installed_date = baseline_date->get_ref<const std::string&>();
  const auto& available_date = date->get_ref<const std::string&>();
  if (!PublishedTimestamp(installed_date) || !PublishedTimestamp(available_date) || available_date < installed_date)
    return idle;
  return {CheckStatus::Available, tag, PublicationDates{installed_date, available_date}};
}
} // namespace mod_updates

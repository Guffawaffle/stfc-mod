#pragma once
#include "config.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sync_settings
{
inline constexpr size_t max_routes = 16; // Bound concurrent upload workers per active account.
inline constexpr std::array<std::string_view, 23> categories{
    "Alliance", "Away teams",    "Journals",     "Buffs",        "Buildings", "Diagnostics", "Haven",     "Inventory",
    "Jobs",     "Mission reqs",  "Missions",     "Officers",     "Profile",   "Research",    "Resources", "Ships",
    "Slots",    "Store bundles", "Store offers", "Store orders", "Tech",      "Territories", "Traits"};
static_assert(categories.size() == SyncOptions.size());
inline constexpr std::array<std::string_view, 4>  groups{"Progress", "Activity", "Economy", "Advanced"};
inline constexpr std::array<std::string_view, 23> group_keys{"profile",
                                                             "officers",
                                                             "ships",
                                                             "research",
                                                             "buildings",
                                                             "buffs",
                                                             "traits",
                                                             "tech",
                                                             "slots",
                                                             "haven",
                                                             "battlelogs",
                                                             "missions",
                                                             "mission_requirements",
                                                             "away_assignments",
                                                             "jobs",
                                                             "alliance",
                                                             "territories",
                                                             "inventory",
                                                             "resources",
                                                             "store_offers",
                                                             "store_bundles",
                                                             "store_orders",
                                                             "diagnostics"};
inline constexpr std::array<size_t, 5>            boundaries{0, 10, 17, 22, 23};
inline constexpr auto                             indices = [] {
  std::array<size_t, group_keys.size()> out{};
  for (size_t i = 0; i < out.size(); ++i) {
    auto found = std::ranges::find(SyncOptions, group_keys[i], &SyncConfig::Option::key);
    out[i]     = found - SyncOptions.begin();
  }
  return out;
}();
static_assert(std::ranges::all_of(indices, [](size_t i) { return i < SyncOptions.size(); }));

struct Route {
  uint64_t         id      = 0;
  bool             enabled = false;
  SyncTargetConfig target;
  bool             operator==(const Route&) const = default;
};
using Routes = std::vector<Route>;

inline bool ValidUrl(std::string_view url)
{
  if (!url.starts_with("https://") || url.size() > 512)
    return false;
  url.remove_prefix(8);
  const auto host = url.substr(0, url.find('/'));
  if (host.empty() || host.size() > 253 || host.find('.') == host.npos || host.find("..") != host.npos
      || host.front() == '.' || host.back() == '.')
    return false;
  constexpr std::string_view safe = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-";
  return host.find_first_not_of(safe) == host.npos && url.find_first_not_of(std::string(safe) + "/_~") == url.npos;
}
inline bool ValidToken(std::string_view token)
{
  return !token.empty() && token.size() <= 4096
         && std::ranges::all_of(token, [](unsigned char c) { return c >= 33 && c <= 126; });
}
inline std::string Host(const Route& route)
{
  auto url = std::string_view(route.target.url);
  if (!ValidUrl(url))
    return "Choose a service";
  url.remove_prefix(8);
  return std::string(url.substr(0, url.find('/')));
}
inline size_t SelectedCount(const SyncConfig& target)
{
  return std::ranges::count_if(SyncOptions, [&](const auto& opt) { return target.*opt.option; });
}

inline size_t Count(const Route& route)
{ return SelectedCount(route.target); }
inline bool Ready(const Route& route)
{ return ValidUrl(route.target.url) && ValidToken(route.target.token) && Count(route); }
inline std::string Invalid(const Routes& rows)
{
  if (rows.size() > max_routes)
    return "Too many destinations.";
  for (const auto& row : rows) {
    if (!row.id || row.id > 999999999 || !ValidUrl(row.target.url)
        || (!row.target.token.empty() && !ValidToken(row.target.token)) || row.target.account_generation
        || !row.target.verify_ssl || !row.target.proxy.empty())
      return "Invalid web destination.";
    if (row.enabled && !Ready(row))
      return "Add a token and select data before enabling.";
    for (const auto& other : rows)
      if (&row != &other
          && (row.id == other.id
              || (!row.target.token.empty() && row.target.token == other.target.token
                  && row.target.url == other.target.url)))
        return "Duplicate destination and token.";
  }
  return {};
}

// Guidance for the native editor only. A setup example is not an allowlist.
// Match the complete endpoint. A different path on the same host is custom.
enum class Advice { Unverified, Default, Optional, GuideOff };
struct ServiceGuide {
  std::string_view                       name, url;
  std::array<Advice, SyncOptions.size()> advice{};

  using Fields = std::initializer_list<bool SyncConfig::*>;
  consteval ServiceGuide(std::string_view name, std::string_view url, Fields defaults, Fields off, Fields optional = {})
      : name(name)
      , url(url)
  {
    auto mark = [&](Fields fields, Advice value) {
      for (auto field : fields) {
        auto  entry = std::ranges::find(SyncOptions, field, &SyncConfig::Option::option);
        auto& slot  = advice.at(entry - SyncOptions.begin());
        if (slot != Advice::Unverified)
          throw "Duplicate Sync category in service guide";
        slot = value;
      }
    };
    mark(defaults, Advice::Default);
    mark(off, Advice::GuideOff);
    mark(optional, Advice::Optional);
  }
  void ApplyDefaults(SyncConfig& data) const
  {
    for (size_t i = 0; i < advice.size(); ++i)
      data.*SyncOptions[i].option = advice[i] == Advice::Default;
  }
  bool MatchesDefaults(const SyncConfig& data) const
  {
    for (size_t i = 0; i < advice.size(); ++i)
      if (data.*SyncOptions[i].option != (advice[i] == Advice::Default))
        return false;
    return true;
  }
};

// Sources and selection rationale are in docs/FEATURES.md, Data sync.
// The two Spock's Club guides spell officers as "officer". STFC Data's
// Logbuch lists four core categories. Its privacy notice describes more.
inline constexpr std::array services{
    ServiceGuide{
        "Spock's Club",
        "https://spocks.club/sync/ingress/",
        {&SyncConfig::resources, &SyncConfig::officers, &SyncConfig::research, &SyncConfig::buildings},
        {&SyncConfig::battlelogs, &SyncConfig::missions, &SyncConfig::tech, &SyncConfig::traits, &SyncConfig::ships}},
    ServiceGuide{"STFC Data",
                 "https://sync.stfcdata.de",
                 {&SyncConfig::research, &SyncConfig::buildings, &SyncConfig::ships, &SyncConfig::officers},
                 {},
                 {&SyncConfig::tech, &SyncConfig::resources, &SyncConfig::inventory, &SyncConfig::missions,
                  &SyncConfig::jobs, &SyncConfig::buffs, &SyncConfig::haven, &SyncConfig::battlelogs}},
    ServiceGuide{"Next Spock's Club",
                 "https://next.spocks.club/sync/ingress/",
                 {&SyncConfig::buffs, &SyncConfig::buildings, &SyncConfig::haven, &SyncConfig::inventory,
                  &SyncConfig::missions, &SyncConfig::officers, &SyncConfig::research, &SyncConfig::resources,
                  &SyncConfig::ships, &SyncConfig::slots, &SyncConfig::tech, &SyncConfig::traits},
                 {&SyncConfig::away_assignments, &SyncConfig::battlelogs, &SyncConfig::jobs}}};

inline const ServiceGuide* GuideFor(std::string_view url)
{
  for (const auto& service : services)
    if (url == service.url)
      return &service;
  return nullptr;
}
inline std::string_view Service(std::string_view url)
{
  if (auto* guide = GuideFor(url))
    return guide->name;
  return "Custom service";
}
// A file row carries a service label and category flags only. The native editor
// never receives the file's credential, arbitrary URL, target name or proxy.
struct FileRow {
  std::string      name;
  bool             paused;
  SyncConfig       data;
  uint32_t            line                             = 0;
  const ServiceGuide* guide                            = nullptr;
  bool             operator==(const FileRow&) const = default;
};
template <typename F> void VisitFile(const Config::Sync& sync, F visit)
{
  // Merge by target key so a pause never reorders destinations.
  auto paused = sync.paused.begin();
  for (const auto& [k, t] : sync.targets) {
    if (t.account_generation)
      continue;
    while (paused != sync.paused.end() && paused->first < k) {
      visit(paused->first, paused->second, true);
      ++paused;
    }
    visit(k, t, false);
  }
  for (; paused != sync.paused.end(); ++paused)
    visit(paused->first, paused->second, true);
}
inline bool MatchesFile(const Config::Sync& sync, const Route& route)
{
  if (route.target.token.empty())
    return false;
  bool duplicate = false;
  VisitFile(sync, [&](const auto&, const auto& target, bool) {
    duplicate |= target.url == route.target.url && target.token == route.target.token;
  });
  return duplicate;
}
inline std::string FileName(std::string_view url)
{
  auto service = Service(url);
  if (service != "Custom service" || !ValidUrl(url))
    return std::string(service);
  url.remove_prefix(8);
  return std::string(url.substr(0, url.find('/')));
}
inline auto FileRows(const Config::Sync& sync)
{
  std::vector<FileRow> rows;
  VisitFile(sync, [&](const auto& key, const auto& t, bool paused) {
    auto& row = rows.emplace_back(FileRow{FileName(t.url), paused, {}, 0, GuideFor(t.url)});
    if (auto line = sync.target_lines.find(key); line != sync.target_lines.end())
      row.line = line->second;
    for (auto& opt : SyncOptions)
      row.data.*opt.option = t.*opt.option;
  });
  return rows;
}

inline std::string DestinationSummary(const Config::Sync& sync, const Routes& account)
{
  size_t           on = 0, paused = 0, files = 0;
  std::string_view service;
  VisitFile(sync, [&](const auto&, const auto& t, bool off) {
    service = Service(t.url);
    ++files;
    if (!off && SelectedCount(t))
      ++on;
    else
      ++paused;
  });
  for (const auto& r : account) {
    service = Service(r.target.url);
    if (r.enabled)
      ++on;
    else
      ++paused;
  }
  if (!on && !paused)
    return "No web destinations";
  if (on + paused == 1)
    return std::string(service) + (on ? " · On" : " · Paused") + (files ? " · TOML" : "");
  std::string out = std::to_string(on) + " on";
  if (paused)
    out += " · " + std::to_string(paused) + " paused";
  if (files)
    out += " · " + std::to_string(files) + " TOML";
  return out;
}
struct FileChange {
  size_t  index;
  FileRow row;
  bool    remove;
};

struct Draft {
  uint64_t generation = 0, revision = 0;
  Routes   original, rows;
  std::vector<FileRow>      files;
  std::optional<FileChange> file_change;
  bool     named_profile = false, reviewed = false;
  bool     Changed() const
  { return file_change || original != rows; }
  Route* Add(std::string_view url)
  {
    if (rows.size() >= max_routes || !ValidUrl(url))
      return nullptr;
    uint64_t id = 1;
    for (auto* list : {&original, &rows})
      for (auto& r : *list)
        id = std::max(id, r.id + 1);
    if (id > 999999999)
      return nullptr;
    auto& row      = rows.emplace_back();
    row.id         = id;
    row.target.url = url;
    if (auto* guide = GuideFor(url))
      guide->ApplyDefaults(row.target);
    return &row;
  }
  bool SetToken(size_t i, std::string_view value)
  {
    if (i >= rows.size() || !ValidToken(value))
      return false;
    rows[i].target.token = value;
    rows[i].enabled      = false;
    return true;
  }
};
struct Status {
  std::string text;
  bool        can_edit = false;
};
Status                 Current();
std::shared_ptr<Draft> Open();
bool                   IsCurrent(const Draft&);
bool                   Apply(const Draft&);
std::string            Paste();
} // namespace sync_settings

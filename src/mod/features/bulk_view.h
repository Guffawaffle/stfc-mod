#pragma once

#include "features/bulk_history.h"
#include "features/bulk_mirror.h"
#include <chrono>
#include <spdlog/fmt/fmt.h>

namespace bulk_copy
{
// Summarize the whole file. A filtered page must never imply a partial replacement.
struct ImportOutcome {
  std::string headline, detail, review;
  bool        mixed{};
};
inline ImportOutcome DescribeImport(const mirror::Preview& preview)
{
  const auto n = preview.source.entries.size(), changes = preview.rows.size();
  if (!changes)
    return {n == 1 ? "The selection and quantity match." : fmt::format("All {} selections and quantities match.", n),
            "Nothing needs to change.", "Done"};
  if (changes == preview.removed.size())
    return {n == 1 ? "The choice in the file is already selected."
                   : fmt::format("All {} choices in the file are already selected.", n),
            changes == 1 ? "Replacing your list would remove this selection."
                         : fmt::format("Replacing your list would remove these {} selections.", changes),
            fmt::format("Review {} removal{}", changes, changes == 1 ? "" : "s")};
  if (changes == preview.added)
    return {changes == 1 ? "The file adds one selection." : fmt::format("The file adds {} selections.", changes),
            "No existing selections or quantities would change.",
            fmt::format("Review {} addition{}", changes, changes == 1 ? "" : "s")};
  if (changes == preview.changed)
    return {changes == 1 ? "One quantity would change." : fmt::format("{} quantities would change.", changes),
            "No selections would be added or removed.",
            changes == 1 ? "Review 1 quantity" : fmt::format("Review {} quantities", changes)};
  return {fmt::format("Replacing your list would make {} changes.", changes),
          {},
          fmt::format("Review all {}", changes),
          true};
}

inline std::string ImportImpact(const mirror::Preview& preview)
{
  // The native confirmation is small. Repeat short removal lists by name when they fit.
  if (preview.rows.size() == preview.removed.size() && preview.rows.size() <= 2) {
    std::string names;
    for (const auto& row : preview.rows)
      names += fmt::format("Remove {} ×{}\n", row.label.name, row.before);
    if (names.size() <= 100)
      return names;
  }
  std::string impact;
  if (!preview.removed.empty())
    impact += fmt::format("Remove {}\n", preview.removed.size());
  if (preview.changed)
    impact += preview.changed == 1 ? "Change 1 quantity\n" : fmt::format("Change {} quantities\n", preview.changed);
  if (preview.added)
    impact += fmt::format("Add {}\n", preview.added);
  return impact;
}

// Saving a selection can reset the same flag used at startup. Keep the
// technical reason in the log and let the open review retry in either case.
// An exact three-way match permits exporting or comparing a file even
// when unresolved IDs prevent a whole-list write.
inline bool MatchesBackup(const Scope& scope, const History& history, const Choices& live, const Choices& persisted)
{
  return scope.Valid() && !live.empty() && live == persisted
         && SavedList(history, live, scope.client) == ListState::Saved;
}

// A save can leave absent IDs in the game's pending dictionary, even after
// Confirm drops them from preferences. Only the active list can be exported.
// This check never authorizes a write or treats a pending ID as removed.
inline bool MatchesActiveBackup(const Scope& scope, const History& history, const Choices& live,
                                const Choices& persisted, const Ids& unlisted, bool verified_pending)
{
  if (unlisted.empty())
    return MatchesBackup(scope, history, live, persisted);
  if (!scope.Valid() || live.empty() || (live != persisted && !verified_pending))
    return false;
  const auto memory = CountMemory(history, live, scope.client);
  if (!memory.OnlyAbsent(unlisted.size()) || memory.total != live.size() + unlisted.size())
    return false;
  for (auto id : unlisted) {
    auto row = history.find(id);
    if (live.contains(id) || row == history.end() || !row->second.Remembered(scope.client))
      return false;
  }
  for (const auto& [id, q] : live)
    if (!persisted.contains(id) || persisted.at(id) != q)
      return false;
  for (const auto& [id, q] : persisted)
    if (!live.contains(id) && (!unlisted.contains(id) || history.at(id).confirmed != q))
      return false;
  return true;
}

// Report only what we could read. Equal counts alone never prove a match.
struct SelectionPreview {
  std::string title, detail;
};
inline SelectionPreview DescribeReload(const Choices& live, const Choices& persisted, size_t saved)
{
  if (live.empty() || live != persisted)
    return {"Checking selections…", "Waiting for the game to finish updating your list."};
  return {fmt::format("{} selected in game", live.size()),
          fmt::format("{} saved on this PC. Checking for changes…", saved)};
}

// Only an open view can back off and retry an unfinished native operation.
struct Retry {
  using Clock = std::chrono::steady_clock;
  Clock::time_point         next{};
  std::chrono::milliseconds delay{250};
  std::string               reason;
  bool                      Due(Clock::time_point now) const
  { return !reason.empty() && now >= next; }
  // A View return can refresh the existing header without another load
  // or resolution. Collapse the burst into one read after native callbacks.
  void Refreshed(Clock::time_point now)
  {
    if (!reason.empty())
      next = std::min(next, now + std::chrono::milliseconds(100));
  }
  bool Schedule(Clock::time_point now, std::string why)
  {
    if (why.empty()) {
      *this = Retry{};
      return false;
    }
    bool changed = reason != why;
    if (changed)
      delay = std::chrono::milliseconds(250);
    reason = std::move(why);
    next   = now + delay;
    delay  = std::min(delay * 2, std::chrono::milliseconds(5000));
    return changed;
  }
};

// A header redraw can change the tab and the selection on the same tick.
// Only a checked read can consume the request. A newer catalog also makes
// the previous decisions stale, even when the quantities are identical.
struct StoreRefresh {
  using Clock = Retry::Clock;
  std::optional<Clock::time_point> next;
  uint64_t                         revision{}, displayed{};

  void Request(Clock::time_point now)
  {
    if (!next)
      next = now + std::chrono::milliseconds(100);
  }
  bool Due(Clock::time_point now, bool capturing) const
  { return !capturing && next && now >= *next; }
  bool NeedAssessment(bool reason_changed, bool same_selection) const
  { return reason_changed || !same_selection || !Current(); }
  bool Current() const
  { return revision == displayed; }
  void Presented()
  { displayed = revision; }
};

// A native file dialog can complete after a new comparison has taken its
// place. Preserve the original account, binding and exact selection maps.
template <class State> struct TransferOrigin {
  State    initial;
  uint64_t revision;
  bool     backup_only;
  bool     Matches(const State& current, uint64_t now, bool read_only) const
  { return revision == now && backup_only == read_only && initial == current; }
};

// Approval is specific to both sides of a substitution. A second candidate
// can invalidate the pairing while the original target itself is unchanged.
inline bool SameReplacement(const review::Item& expected, const review::Items& reassessed)
{
  const auto* item = review::OfferFor(reassessed, expected.id, review::Tile(expected));
  return expected.CrossOffer() && item && expected.variant == item->variant && expected.replacement == item->replacement
         && item->Individual() && expected.quantity == item->quantity && expected.label == item->label
         && expected.Target() == item->Target() && expected.terms == item->terms
         && expected.prior_terms == item->prior_terms && expected.confirmed_client == item->confirmed_client
         && expected.return_receipt == item->return_receipt
         && (expected.return_receipt.empty() || expected.signature == item->signature);
}

// Category keys match the existing history format, including when the bundle
// itself is no longer loaded. The friendly title is never an identity.
struct StoreTab {
  std::string category, title;
  bool        operator==(const StoreTab&) const = default;
};

// Only the text of unambiguous sidebar rows survives a redraw.
using TabTitles = std::map<std::string, std::string>;

inline std::string CategoryKey(std::string category, int64_t faction)
{
  std::ranges::replace(category, '_', ' ');
  if (category.empty())
    category = "Other";
  if (faction > 0)
    category += " #" + std::to_string(faction);
  return category;
}

inline std::string CategoryTitle(std::string category)
{
  if (category == "refining emperors vault")
    return "GS-31";
  if (category == "refining season 1")
    return "Outbreak";
  if (category == "refining nx01 resources")
    return "NX-01";
  if (category.starts_with("refining "))
    category.erase(0, 9);
  bool start = true;
  for (auto& c : category) {
    if (start && c >= 'a' && c <= 'z')
      c -= 'a' - 'A';
    start = c == ' ';
  }
  return category.empty() ? "Category unknown" : category;
}

// A shared ID seen on two simultaneously selected offers is a counterexample
// to treating the ID as a single replaceable selection.
struct AliasGroups {
  struct Count {
    size_t      offers{}, selected{};
    std::string first_name;
    bool        different_names{};
  };
  std::map<int64_t, Count> counts;
  size_t                   missing{}, positive{}, shared{}, simultaneous{}, mixed_names{};
  void                     Add(std::optional<int64_t> id, const ClaimRow& row)
  {
    if (!id) {
      ++missing;
      return;
    }
    if (*id <= 0)
      return;
    ++positive;
    auto& count = counts[*id];
    if (++count.offers == 2)
      ++shared;
    if (row.selected && ++count.selected == 2)
      ++simultaneous;
    if (count.offers == 1)
      count.first_name = NameKey(row.label.name);
    else if (!count.different_names && count.first_name != NameKey(row.label.name)) {
      ++mixed_names;
      count.different_names = true;
    }
  }
};

// Test whether StoreBundleId actually links offers. It cannot authorize a
// substitution, including when title, category and standing also agree.
struct OfferGroups {
  AliasGroups                   native, secondary, memberships;
  size_t                        native_is_bundle{}, empty_groups{};
  size_t                        zero{}, negative{}, unavailable{};
  size_t                        with_store_id{}, shared{}, simultaneous{}, differing_standing{}, standing_rules{};
  std::map<std::string, size_t> types;

  explicit OfferGroups(const Comparison& lists)
  {
    struct Group {
      size_t            count{}, selected{};
      std::set<int64_t> standings;
    };
    std::map<int64_t, Group> groups;
    for (auto& row : lists.available) {
      auto& facts = row.facts;
      native.Add(facts.native_id, row);
      native_is_bundle += facts.native_id == row.id;
      secondary.Add(facts.secondary, row);
      if (!facts.groups)
        ++memberships.missing;
      else if (facts.groups->empty())
        ++empty_groups;
      else
        for (auto id : *facts.groups)
          memberships.Add(id, row);
      if (!facts.type.empty())
        ++types[facts.type];
      if (facts.standing)
        ++standing_rules;
      if (facts.store_id <= 0) {
        if (!facts.store_read)
          ++unavailable;
        else if (!facts.store_id)
          ++zero;
        else
          ++negative;
        continue;
      }
      ++with_store_id;
      auto& group = groups[facts.store_id];
      ++group.count;
      group.selected += row.selected;
      if (facts.standing)
        group.standings.insert(*facts.standing);
    }
    for (auto& [id, group] : groups) {
      shared += group.count > 1;
      simultaneous += group.selected > 1;
      differing_standing += group.standings.size() > 1;
    }
  }
};
} // namespace bulk_copy

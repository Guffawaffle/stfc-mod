#pragma once

#include "features/bulk_history.h"
#include "text.h"

namespace bulk_copy
{
// Category keys match the existing history format, including when the bundle
// itself is no longer loaded. The friendly title is never an identity.
struct StoreTab {
  std::string category, title;
  bool        operator==(const StoreTab&) const = default;
};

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

struct ClaimFilter {
  StoreTab    tab;
  bool        all{};
  std::string query;

  bool Current() const
  { return !all && !tab.category.empty(); }

  bool Matches(const ClaimRow& row) const
  {
    const bool here = !tab.category.empty() && NameKey(row.label.category) == tab.category;
    if (Current() && !here)
      return false;
    if (query.empty())
      return true;
    return SearchMatches(row.label.name + " " + row.label.category + " " + (here ? tab.title : "") + " "
                             + row.facts.type + " " + std::to_string(row.id),
                         query);
  }
};

// References live only for one draw. Filtering never changes the store-wide
// comparison, backup or restore plan. A pending selection can also be unseen.
struct VisibleClaims {
  using Rows = std::vector<const ClaimRow*>;
  Rows selected, available, changes, unseen;

  VisibleClaims(const Comparison& lists, const ClaimFilter& filter)
  {
    auto collect = [&](const auto& from, Rows& into) {
      for (auto& row : from)
        if (filter.Matches(row)) {
          into.push_back(&row);
          if (row.selected)
            selected.push_back(&row);
        }
    };
    collect(lists.available, available);
    collect(lists.unseen, unseen);
    for (const auto& row : lists.changes)
      if (filter.Matches(row))
        changes.push_back(&row);
  }
};

// Test whether StoreBundleId actually links offers. It cannot authorize a
// substitution, including when title, category and standing also agree.
struct OfferGroups {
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
      if (!facts.type.empty())
        ++types[facts.type];
      if (facts.standing)
        ++standing_rules;
      if (facts.store_id <= 0)
        continue;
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

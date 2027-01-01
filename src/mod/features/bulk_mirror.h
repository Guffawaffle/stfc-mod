#pragma once
#include "features/bulk_decision.h"

namespace bulk_copy::mirror
{
// Compare one imported snapshot with the active list. Zero is only the display value for an absent ID.
struct Row {
  int64_t      id;
  uint32_t     before, after;
  Label        label;
  review::Json terms;
  bool         namesake{};
};
struct Preview {
  Snapshot         source;
  std::vector<Row> rows;
  Ids              removed;
  size_t           added{}, changed{};
  Ids              unverified;
  bool             checked{};

  bool CanReplace() const
  { return checked && unverified.empty() && !rows.empty(); }

  // Keep every difference in a comparison. The game saves the whole list,
  // so even an unchanged entry that fails its check needs a visible row.
  // Applying a reviewed file must fail on the first mismatch, without
  // changing the preview or promoting a previous failure to an approval.
  bool CheckOffers(const Choices& live, bool applying, auto check_change, auto compatible)
  {
    if (applying ? !CanReplace() : checked)
      return false;
    for (auto& row : rows) {
      if (check_change(row))
        continue;
      if (applying)
        return false;
      unverified.insert(row.id);
    }
    for (auto [id, q] : source.entries) {
      auto it = live.find(id);
      if (it == live.end() || it->second != q || compatible(id, q))
        continue;
      if (applying)
        return false;
      unverified.insert(id);
      rows.push_back({id, q, q});
    }
    checked = true;
    return true;
  }

  // A replacement can remove one ID and add a different one with the very same title.
  void MarkNamesakes()
  {
    std::map<std::string_view, Row*> first;
    for (auto& row : rows) {
      auto [it, unique] = first.emplace(row.label.name, &row);
      if (!unique)
        it->second->namesake = row.namesake = true;
    }
  }

  // Compare groups removals, quantity edits and additions in that order.
  enum class Filter { All, Remove, Quantity, Add };
  std::pair<size_t, size_t> Range(Filter filter) const
  {
    const auto first_edit = removed.size(), first_add = first_edit + changed;
    switch (filter) {
      case Filter::Remove:
        return {0, first_edit};
      case Filter::Quantity:
        return {first_edit, first_add};
      case Filter::Add:
        return {first_add, first_add + added};
      default:
        return {0, rows.size()};
    }
  }
};

inline Preview Compare(const Choices& live, Snapshot source)
{
  Preview     result{std::move(source)};
  const auto& desired = result.source.entries;
  // Show removals first, especially on a small screen.
  for (auto [id, q] : live)
    if (!desired.contains(id)) {
      result.rows.push_back({id, q, 0});
      result.removed.insert(id);
    }
  for (auto [id, q] : live)
    if (auto to = desired.find(id); to != desired.end() && to->second != q) {
      result.rows.push_back({id, q, to->second});
      ++result.changed;
    }
  for (auto [id, q] : desired)
    if (!live.contains(id)) {
      result.rows.push_back({id, 0, q});
      ++result.added;
    }
  return result;
}

// The native serializer may omit staged removals. It must never show an unrelated change.
inline bool Staged(const Choices& live, const Choices& staged, const Ids& expected, const Ids& removed)
{
  if (removed != expected)
    return false;
  if (live == staged)
    return true;
  auto remaining = live;
  for (auto id : removed)
    remaining.erase(id);
  return remaining == staged;
}

struct Records {
  History guard, confirmed;
};
inline std::optional<Records> Prepare(const Scope& scope, const Choices& live, const History& history,
                                      const Preview& preview, auto checksum, const Ids& absent = {})
{
  const auto& desired = preview.source.entries;
  if (!preview.CanReplace() || !scope.Valid() || Encode(scope, preview.source, checksum).empty())
    return {};
  auto    expected = live;
  Ids     removed, seen;
  Records result{history, history};
  for (const auto& row : preview.rows) {
    if (row.id <= 0 || !seen.insert(row.id).second || row.before == row.after
        || (live.contains(row.id) ? live.at(row.id) : 0u) != row.before || row.label.name.empty()
        || row.label.category.empty())
      return {};
    if (row.before && !history.contains(row.id))
      return {};
    if (result.guard.contains(row.id)) {
      auto& old = result.guard.at(row.id);
      old.automatic.clear();
      old.review_required = true;
    }
    auto& target = result.confirmed[row.id];
    target.label = row.label;
    target.automatic.clear();
    target.acknowledged.clear();
    if (row.after) {
      if (!review::Quote(row.terms, row.after).is_array())
        return {};
      expected[row.id] = row.after;
    } else {
      expected.erase(row.id);
      removed.insert(row.id);
    }
  }
  // Confirm the entire reviewed list, including unchanged choices on a first import.
  // Only the verified readback may publish these records.
  if (expected != desired || removed != preview.removed
      || !ConfirmEdits(result.confirmed, live, desired, desired, desired, removed, scope.client))
    return {};
  // The file replaces the in-game list only. An unavailable selection is never part of that edit.
  for (auto id : absent) {
    auto it = history.find(id);
    if (it == history.end() || live.contains(id) || desired.contains(id) || !review::SavedAway(it->second, scope.client)
        || result.confirmed.at(id) != it->second)
      return {};
  }
  const auto counts = CountMemory(result.confirmed, desired, scope.client);
  if (counts.conflict || counts.missing != absent.size() || counts.total != desired.size() + absent.size())
    return {};
  // A first import has no prior approvals to suspend. WriteHistory still verifies the unchanged empty history.
  if ((!result.guard.empty() && EncodeHistory(scope, result.guard, checksum).empty())
      || EncodeHistory(scope, result.confirmed, checksum).empty())
    return {};
  return result;
}
} // namespace bulk_copy::mirror

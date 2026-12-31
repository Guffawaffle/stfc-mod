#pragma once
#include "features/bulk_decision.h"

namespace bulk_copy::mirror
{
// Compare one imported snapshot with one settled store. Zero is only the display value for an absent ID.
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
        return {first_add, rows.size()};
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
                                      const Preview& preview, auto checksum)
{
  const auto& desired = preview.source.entries;
  if (preview.rows.empty() || !scope.Valid() || Encode(scope, preview.source, checksum).empty())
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
    target.review_required = false;
    target.present         = row.after != 0;
    if (row.after) {
      if (!review::Quote(row.terms, row.after).is_array())
        return {};
      target.removed = false;
      target.last = target.confirmed = row.after;
      target.confirmed_client        = scope.client;
      target.change                  = Change::Confirmed;
      expected[row.id]               = row.after;
    } else {
      target.ForgetChoice();
      target.change = Change::Removed;
      expected.erase(row.id);
      removed.insert(row.id);
    }
  }
  // A first import has no prior approvals to suspend. WriteHistory still verifies the unchanged empty history.
  if (expected != desired || removed != preview.removed
      || (!result.guard.empty() && EncodeHistory(scope, result.guard, checksum).empty())
      || EncodeHistory(scope, result.confirmed, checksum).empty())
    return {};
  return result;
}
} // namespace bulk_copy::mirror

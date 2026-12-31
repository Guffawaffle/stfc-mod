#pragma once
#include "features/bulk_review.h"

namespace bulk_copy::review
{
enum class Pick { Once, Always, Leave, Automatic };

// A failed save can leave volatile choices for a later native Confirm. A successful save with an
// unexpected readback is different: the client may already have committed it.
inline bool SaveStaged(bool ready, auto save, auto clear)
{
  if (ready && save())
    return true;
  clear();
  return false;
}

// A pending selection has an exact saved quantity but no live entry. Only
// tolerate this difference when the game independently identifies every one.
inline std::optional<Choices> Pending(const Choices& live, const Choices& saved, auto check)
{
  if (live.size() > saved.size() || saved.size() > MaxChoices)
    return {};
  for (auto [id, q] : live)
    if (!saved.contains(id) || saved.at(id) != q)
      return {};
  Choices waiting;
  for (auto [id, q] : saved) {
    if (live.contains(id))
      continue;
    if (!check(id, q))
      return {};
    waiting.emplace(id, q);
  }
  return waiting;
}

inline std::string Approval(const Json& terms, uint32_t quantity, auto checksum)
{
  if (!CompatibleTerms(terms, terms, quantity))
    return {};
  return checksum(Json::array({quantity, Quote(terms, quantity), terms.at("requires"), terms.at("rewards")}).dump());
}

// Prepare a single history update before staging any native edits. The caller publishes it only after readback.
inline std::optional<History> BatchHistory(const Scope& scope, const History& history, const Choices& live,
                                           const Items& items, const Plan& plan, auto checksum)
{
  auto expected = live;
  expected.insert(plan.restore.begin(), plan.restore.end());
  auto next = history;
  Compare(next, expected, live, Change::Restored);
  Compare(next, expected, expected, Change::Confirmed, plan.leave);
  for (auto id : plan.leave)
    next.at(id).review_required = false;
  for (auto [id, q] : plan.restore) {
    auto&       row  = next.at(id);
    const auto& item = items.at(id);
    if (!Quote(item.terms, q).is_array() || (!item.confirmed_client.empty() && item.confirmed_client != scope.client))
      return {};
    row.review_required  = false;
    row.confirmed        = q;
    row.confirmed_client = scope.client;
    row.acknowledged     = ValidNotice(item.signature) ? item.signature : std::string{};
    row.automatic        = plan.always.contains(id) ? Approval(item.terms, q, checksum) : std::string{};
    if (plan.always.contains(id) && !ValidNotice(row.automatic))
      return {};
  }
  if (EncodeHistory(scope, next, checksum).empty())
    return {};
  return next;
}

// A pending store can show the same ID before and after the faction
// suffix loads. Require a matching standing rule in either direction.
inline bool SameRefineryLabel(const Record& row, const Label& current, const Json& terms, const Scope& scope)
{
  if (scope.key != Refinery || !row.Remembered(scope.client) || row.review_required || row.last != row.confirmed
      || row.label.name.empty() || row.label.name != current.name || !terms.contains("requires"))
    return false;
  const auto& rules = terms.at("requires");
  return RefinerySuffix(row.label.category, current.category, rules)
         || RefinerySuffix(current.category, row.label.category, rules);
}

inline bool SameRefineryApproval(const Record& row, const Label& current, const Json& terms, const Scope& scope,
                                 auto checksum)
{
  return ValidNotice(row.automatic) && SameRefineryLabel(row, current, terms, scope)
         && row.automatic == Approval(terms, row.confirmed, checksum);
}

inline void ObserveLabel(Record& row, const Label& current, const Json& terms, const Scope& scope, auto checksum)
{
  if (row.label == current || (current.name.empty() && !row.label.name.empty()))
    return;
  if (!row.automatic.empty() && !SameRefineryApproval(row, current, terms, scope, checksum))
    row.automatic.clear();
  row.label = current;
}

inline bool Approved(const Record& row, const Item& item, const Scope& scope, auto checksum)
{
  if (item.level || !item.Individual() || !ValidNotice(row.automatic) || !row.Remembered(scope.client)
      || row.review_required || row.confirmed != item.quantity || row.last != item.quantity)
    return false;
  // A closed drawer compares against disk before the observed label is saved.
  if (row.label != item.label)
    return !item.replacement && SameRefineryApproval(row, item.label, item.terms, scope, checksum);
  if (row.automatic == Approval(item.terms, item.quantity, checksum))
    return true;
  return item.replacement && row.automatic == Approval(item.prior_terms, item.quantity, checksum)
         && CompatibleTerms(item.prior_terms, item.terms, item.quantity);
}

// Retire an existing grant before changing native preferences. If the write
// is interrupted, the next session must ask again even for a matching offer.
inline std::optional<History> GuardApprovals(const History& history, const Ids& ids, Pick pick)
{
  std::optional<History> guard;
  if (pick == Pick::Automatic)
    return guard;
  for (auto id : ids) {
    auto it = history.find(id);
    if (it == history.end() || it->second.automatic.empty())
      continue;
    if (!guard)
      guard = history;
    auto& row = guard->at(id);
    row.automatic.clear();
    row.review_required = true;
  }
  return guard;
}

// Recheck the old ID only when we are about to substitute a different one.
inline bool CanSubstitute(const Item& item, auto lookup)
{
  if (!item.replacement)
    return true;
  auto original = lookup(item.id);
  return original.succeeded && original.value == nullptr;
}

struct Edit {
  Choices live, saved;
  History history;
};
// GetBulkSelectionStringList serializes the committed selection until
// ApplyChanges. Build the exact supplement for that list, including the
// verified addition and all unrelated pending choices, without duplicating IDs.
inline std::optional<Choices> Supplement(const Choices& committed, const Choices& saved, const Edit& plan, int64_t from,
                                         int64_t to, uint32_t quantity, bool add)
{
  auto live     = committed;
  auto expected = saved;
  expected.erase(from);
  if (add && (!live.emplace(to, quantity).second || !expected.emplace(to, quantity).second))
    return {};
  if (live != plan.live || expected != plan.saved)
    return {};
  return Pending(committed, expected, [&](int64_t id, uint32_t q) {
    return (add && id == to && q == quantity) || (saved.contains(id) && saved.at(id) == q);
  });
}

inline bool CanChoose(const Item& item, const Scope& scope, const History& history, const Choices& live,
                      const Choices& saved)
{
  const auto from = item.id, to = Tile(item);
  const auto q = item.quantity;
  if (!scope.Valid() || !item.Individual() || !q || from <= 0 || to <= 0 || !history.contains(from)
      || live.contains(from) || live.contains(to) || saved.contains(to)
      || (saved.contains(from) && saved.at(from) != q))
    return false;
  const auto& old = history.at(from);
  if (old.removed || old.last != q || (old.confirmed && old.confirmed != q))
    return false;
  if (old.label != item.label
      && (from != to || item.replacement || !SameRefineryLabel(old, item.label, item.terms, scope)))
    return false;
  // Even a matching price is not permission to move to a different tier or research level.
  if (item.level
      && (!item.replacement || !old.Remembered(scope.client) || old.confirmed != q || old.review_required
          || history.contains(to)
          || CompareLevel(old.label, item.Target(), q, item.prior_terms, item.terms) != item.level))
    return false;
  if (item.replacement) {
    if (from == to || (!saved.contains(from) && !old.Remembered(scope.client))
        || (!item.level && !CompatibleTerms(item.prior_terms, item.terms, q)))
      return false;
    if (auto it = history.find(to); it != history.end()
                                    && (it->second.removed || it->second.confirmed || it->second.review_required
                                        || it->second.present || it->second.label != item.label))
      return false;
  } else if (from != to || !item.recoverable || !item.missing
             || (!item.confirmed_client.empty()
                 && (item.confirmed_client != scope.client || !old.Remembered(scope.client) || old.review_required))
             || (old.present && !old.Remembered(scope.client)))
    return false;
  return true;
}

// The worker may have filled in a label or a backup-only record that has
// not reached disk yet. Offer the same decisions the click can verify.
inline void PendingChoices(Items& items, const Scope& scope, const History& history, const Choices& live,
                           const Choices& saved)
{
  for (auto& [id, item] : items) {
    if (!item.Individual() || (item.id == id && CanChoose(item, scope, history, live, saved)))
      continue;
    item.warning  = fmt::format("Saved choice · ×{}", item.quantity);
    item.guidance = "Wait for selections to load or use the bulk editor and press Confirm.";
  }
}

// Single choices and the whole batch use the same history transitions. The caller
// verifies the complete game list before publishing the new history.
inline void RecordChoice(History& history, const Scope& scope, const Item& item, bool add)
{
  const auto from = item.id, to = Tile(item);
  if (from != to || !add) {
    auto& prior = history.at(from);
    prior.ForgetChoice();
    prior.present = prior.review_required = false;
    prior.acknowledged.clear();
    prior.change = Change::Removed;
  }
  if (!add)
    return;
  auto& row = history[to];
  row.label = item.Target();
  row.last = row.confirmed = item.quantity;
  row.confirmed_client = scope.client;
  row.removed = row.review_required = false;
  row.present = true;
  row.change = Change::Restored;
  row.acknowledged = ValidNotice(item.signature) ? item.signature : std::string{};
  row.automatic.clear();
}

inline std::optional<Edit> Select(const Item& item, Pick pick, const Scope& scope, const History& history,
                                  const Choices& live, const Choices& saved, auto checksum)
{
  const auto from = item.id, to = Tile(item);
  const auto q = item.quantity;
  if (!CanChoose(item, scope, history, live, saved)
      || (pick == Pick::Automatic && !Approved(history.at(from), item, scope, checksum)))
    return {};
  Edit plan{live, saved, history};
  RecordChoice(plan.history, scope, item, pick != Pick::Leave);
  if (from != to || pick == Pick::Leave)
    plan.saved.erase(from);
  if (pick != Pick::Leave) {
    if (plan.saved.size() >= MaxChoices || !Quote(item.terms, q).is_array())
      return {};
    plan.live.emplace(to, q);
    plan.saved.emplace(to, q);
    if (pick == Pick::Always || pick == Pick::Automatic) {
      auto& row = plan.history.at(to);
      row.automatic = Approval(item.terms, q, checksum);
      if (!ValidNotice(row.automatic))
        return {};
    }
  }
  if (EncodeHistory(scope, plan.history, checksum).empty())
    return {};
  return plan;
}

// Both batch commands are additive, one-time decisions. A replacement can only enter
// through an explicit row selection, and the original must have disappeared.
struct Recovery {
  History history;
  Choices expected;
  std::map<int64_t, int64_t> targets; // New ID -> reviewed ID
  Ids affected;
};

inline std::optional<Recovery> PrepareRecovery(const Scope& scope, const History& history, const Choices& live,
                                               const Items& items, const Draft& draft, bool unchanged, auto checksum)
{
  if (draft.empty() || live.size() + draft.size() > MaxChoices)
    return {};
  Recovery plan{history, live};
  for (auto [id, decision] : draft) {
    auto it = items.find(id);
    if (decision != Decision::Restore || it == items.end() || it->second.id != id)
      return {};
    const auto& item = it->second;
    auto to = Tile(item);
    if ((unchanged && !VerifiedMissing(item)) || !CanChoose(item, scope, history, live, live)
        || history.at(id).review_required || history.at(id).present
        || !Quote(item.terms, item.quantity).is_array() || !plan.targets.emplace(to, id).second
        || (id != to && draft.contains(to)) || !plan.expected.emplace(to, item.quantity).second)
      return {};
    plan.affected.insert(id);
    RecordChoice(plan.history, scope, item, true);
  }
  if (EncodeHistory(scope, plan.history, checksum).empty())
    return {};
  return plan;
}
} // namespace bulk_copy::review

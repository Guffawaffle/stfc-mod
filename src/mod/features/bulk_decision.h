#pragma once
#include "features/bulk_review.h"

namespace bulk_copy::review
{
enum class Pick { Once, Always, Leave, Automatic, Price, Forever };

inline bool StagedPending(const Choices& before, int32_t count, const std::optional<Choices>& after)
{ return count >= 0 && size_t(count) == before.size() && after && *after == before; }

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

// Call only for the current store's clean main binding. Readback also
// verifies the exact requested result, never just its size.
// PendingOnly is evidence for a clean native Confirm. It never
// authorizes a mod edit, even when the preferences also look empty.
enum class Access { Blocked, PendingOnly, Individual, Complete };

inline Access SelectionAccess(const Choices& live, const Choices& saved, const Choices& pending,
                              const Choices* expected = nullptr)
{
  if (expected && (live != *expected || !pending.empty()))
    return Access::Blocked;
  if (pending.empty())
    return live == saved ? Access::Complete : Access::Blocked;
  if (pending.size() > MaxChoices)
    return Access::Blocked;
  for (const auto& [id, q] : pending)
    if (id <= 0 || !q || live.contains(id))
      return Access::Blocked;
  // Confirm may have omitted pending IDs. Check every saved-only quantity
  // here. Any extra pending IDs must also be proven against local history.
  auto missing =
      Pending(live, saved, [&](int64_t id, uint32_t q) { return pending.contains(id) && pending.at(id) == q; });
  if (!missing)
    return Access::Blocked;
  return live.empty() ? Access::PendingOnly : Access::Individual;
}

inline bool KnownPending(const Choices& pending, const Choices& saved, const History& history, std::string_view client)
{
  for (const auto& [id, q] : pending) {
    if (auto it = saved.find(id); it != saved.end()) {
      if (it->second != q)
        return false;
      continue;
    }
    const auto row = history.find(id);
    if (row == history.end() || !row->second.Remembered(client) || row->second.confirmed != q
        || row->second.review_required || row->second.last != q)
      return false;
  }
  return true;
}

// Only a clean post-Confirm binding can establish a native edit. A saved
// difference must be both pending now and independently known before Confirm.
inline bool ConfirmNative(History& rows, const Choices& before, const Choices& edited, const Choices& live,
                          const Choices& saved, const Ids& removed, std::string_view client, const Choices& pending,
                          Access access)
{
  if (access == Access::Complete)
    return pending.empty() && ConfirmEdits(rows, before, edited, live, saved, removed, client);
  if (access == Access::Blocked || SelectionAccess(live, saved, pending) != access
      || !KnownPending(pending, before, rows, client))
    return false;
  if (access == Access::PendingOnly) {
    // Confirm can repeat after the last removal. Every prior ID must
    // still be accounted for, even if the editor made no changes.
    for (const auto& [id, q] : before)
      if (!removed.contains(id) && !pending.contains(id))
        return false;
    for (const auto& [id, q] : edited)
      if (!removed.contains(id))
        return false;
  }
  auto resolved = saved;
  for (const auto& [id, q] : pending) {
    if (removed.contains(id) || edited.contains(id))
      return false;
    if (auto row = rows.find(id); row != rows.end()) {
      const auto& old = row->second;
      if (old.removed || old.review_required || old.last != q
          || (old.confirmed && (!old.Remembered(client) || old.confirmed != q)))
        return false;
    }
    resolved.erase(id);
  }
  return ConfirmEdits(rows, before, edited, live, resolved, removed, client);
}

inline std::string Approval(const Json& terms, uint32_t quantity, auto checksum)
{
  if (!CompatibleTerms(terms, terms, quantity))
    return {};
  return checksum(Json::array({quantity, Quote(terms, quantity), terms.at("requires"), terms.at("rewards")}).dump());
}

// Bind the price to the actual pull option, including every currency. Ignore
// display values, ordering and reward changes. An empty cost array means free.
inline std::string PriceApproval(const Json& terms, uint32_t quantity, auto checksum)
{
  auto quote = Quote(terms, quantity);
  if (!quantity || !quote.is_array())
    return {};
  std::vector<std::string> costs;
  for (const auto& cost : quote) {
    if (cost.at("type").get_ref<const std::string&>().empty() || cost.at("id").get_ref<const std::string&>().empty())
      return {};
    costs.push_back(Json::array({cost.at("type"), cost.at("id"), cost.at("amount64")}).dump());
  }
  std::ranges::sort(costs);
  return "p" + checksum(Json::array({quantity, costs}).dump());
}

// Reuse the scoped approval format. Previous readers can load every history
// row but see an unmatched price, since price inputs always start with a JSON array.
inline std::string VersionApproval(int64_t id, uint32_t quantity, auto checksum)
{ return "p" + checksum(fmt::format("offer-version:{}:{}", id, quantity)); }

// Repeating Always Keep on the exact returning offer must not widen its rule.
inline std::string ForeverRule(const Item& item, const Record& prior, auto checksum)
{
  auto version = VersionApproval(Tile(item), item.quantity, checksum);
  return item.variant || (item.id == Tile(item) && prior.automatic == version) ? version : "always";
}

inline bool KeepRule(std::string_view code)
{ return code == "always" || (code.starts_with('p') && ValidApproval(code)); }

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
inline bool SameRefineryCategory(const Record& row, const Label& current, const Json& terms, const Scope& scope)
{
  if (scope.key != Refinery || !row.Remembered(scope.client) || row.review_required || row.last != row.confirmed
      || row.label.name.empty() || !terms.contains("requires"))
    return false;
  const auto& rules = terms.at("requires");
  return RefinerySuffix(row.label.category, current.category, rules)
         || RefinerySuffix(current.category, row.label.category, rules);
}

inline bool SameRefineryLabel(const Record& row, const Label& current, const Json& terms, const Scope& scope)
{ return row.label.name == current.name && SameRefineryCategory(row, current, terms, scope); }

// For the same bundle ID a level suffix can also advance in place.
// A different family, category, progress scale or unrecognized rename still stops recovery.
inline bool SameKeptLabel(const Record& row, const Label& next, const Json& terms, const Scope& scope)
{
  const bool sameSuffix = SameRefineryCategory(row, next, terms, scope);
  if (sameSuffix && row.label.name == next.name)
    return true;
  if (!KeepRule(row.automatic) || row.label.category.empty() || (row.label.category != next.category && !sameSuffix))
    return false;
  auto old = ParseLevel(row.label.name), now = ParseLevel(next.name);
  return !old.name.empty() && old.name == now.name && now.research_max == old.research_max && now.value > old.value;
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
  if (!row.automatic.empty() && !(KeepRule(row.automatic) && SameKeptLabel(row, current, terms, scope))
      && !SameRefineryApproval(row, current, terms, scope, checksum))
    row.automatic.clear();
  row.label = current;
}

// A selected offer can also generate a price or reward alert. Only skip that
// comparison for a current Keep rule, never for a removed or mismatched quantity.
inline bool CoversSelected(const Record& row, const Item& item, const Scope& scope, auto checksum)
{
  return item.selected && !item.off && !item.missing && !item.possible_offer && item.guidance.empty()
         && row.Remembered(scope.client) && !row.review_required && row.confirmed == item.quantity
         && row.last == item.quantity && row.label == item.label && KeepRule(row.automatic)
         && Quote(item.terms, item.quantity).is_array()
         && (row.automatic == "always" || row.automatic == VersionApproval(item.id, item.quantity, checksum)
             || row.automatic == PriceApproval(item.terms, item.quantity, checksum));
}

inline bool Approved(const Record& row, const Item& item, const Scope& scope, auto checksum)
{
  // A renamed, more expensive exchange needs its own decision, even if
  // the old offer had an automatic rule.
  if (item.variant || item.renamed_exchange || !item.Individual() || !ValidApproval(row.automatic)
      || !row.Remembered(scope.client) || row.review_required || row.confirmed != item.quantity
      || row.last != item.quantity)
    return false;
  if (row.automatic.starts_with('p') && row.automatic == VersionApproval(item.id, item.quantity, checksum))
    return Original(item) && row.label == item.label && Quote(item.terms, item.quantity).is_array();
  if ((item.upgrade || (item.level && item.level->current > item.level->previous))
      && !SameConditionTypes(item.prior_terms, item.terms))
    return false;
  // CanChoose separately proves the replacement belongs to this offer.
  if (KeepRule(row.automatic)) {
    if (row.label != item.label && (item.replacement || !SameKeptLabel(row, item.label, item.terms, scope)))
      return false;
    return row.automatic == "always" || row.automatic == PriceApproval(item.terms, item.quantity, checksum);
  }
  if (item.level || item.upgrade)
    return false;
  // A closed drawer compares against disk before the observed label is saved.
  if (row.label != item.label)
    return !item.replacement && SameRefineryApproval(row, item.label, item.terms, scope, checksum);
  if (row.automatic == Approval(item.terms, item.quantity, checksum))
    return true;
  return item.replacement && row.automatic == Approval(item.prior_terms, item.quantity, checksum)
         && CompatibleTerms(item.prior_terms, item.terms, item.quantity);
}

// Either member can gain a faction suffix or advance a level while its
// counterpart is absent. This comparison can only veto an automatic move.
inline bool SameOfferFamily(const Label& a, const Label& b)
{
  if (LevelCategory(a.category) != LevelCategory(b.category))
    return false;
  if (a.name == b.name)
    return true;
  const auto left = ParseLevel(a.name), right = ParseLevel(b.name);
  return !left.name.empty() && left.name == right.name && left.research_max == right.research_max;
}

// The original in an approved pair may still have its old price or terms
// restriction. Keep that restriction, but never use it to replace the pair
// with an unreviewed third ID. A verified return goes through CanRotate.
inline bool Approved(const History& history, const Item& item, const Scope& scope, auto checksum)
{
  auto old = history.find(item.id);
  if (old == history.end() || !Approved(old->second, item, scope, checksum))
    return false;
  if (item.replacement) {
    for (const auto& [id, row] : history)
      if (id != item.id && row.confirmed && row.automatic.starts_with('p')
          && SameOfferFamily(row.label, old->second.label)
          && row.automatic == VersionApproval(id, row.confirmed, checksum))
        return false;
  }
  return true;
}

// Retire an existing grant before changing native preferences. If the write
// is interrupted, the next session must ask again even for a matching offer.
inline std::optional<History> GuardApprovals(const History& history, const Ids& ids, Pick pick,
                                             bool replacement = false)
{
  std::optional<History> guard;
  // A one-time substitute leaves the original rule in force even if the
  // native save is interrupted. A transfer must retire the original first.
  if ((pick == Pick::Automatic && !replacement) || (pick == Pick::Once && replacement))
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
  if (!item.CrossOffer())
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
  if (old.label != item.label && (from != to || item.replacement || !SameKeptLabel(old, item.label, item.terms, scope)))
    return false;
  if (item.variant)
    return from != to && !item.replacement && !item.level && !item.upgrade && !item.renamed_exchange && !item.off
           && !item.selected && !item.missing && item.confirmed_client == scope.client && old.Remembered(scope.client)
           && !old.review_required && (item.return_receipt.empty() ? !history.contains(to) : history.contains(to))
           && VariantReward(item.prior_terms, item.terms, q).has_value();
  // Recheck the old and new terms even for an unconditional Keep.
  if (item.renamed_exchange
      && (scope.key != Refinery || !item.upgrade || item.level || !DroppedGrade(old.label, *item.renamed_exchange)))
    return false;
  if (item.level || item.upgrade) {
    if (!item.replacement || !old.Remembered(scope.client) || old.confirmed != q || old.review_required
        || history.contains(to))
      return false;
    if (item.level && CompareLevel(old.label, item.Target(), q, item.prior_terms, item.terms) != item.level)
      return false;
    if (item.upgrade
        && (item.level || item.confirmed_client != scope.client
            || CompareUpgrade(item.prior_terms, item.terms, q) != item.upgrade))
      return false;
  }
  if (item.replacement) {
    if (from == to || (!saved.contains(from) && !old.Remembered(scope.client))
        || (!item.level && !item.upgrade && !CompatibleTerms(item.prior_terms, item.terms, q)))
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

// An earlier comparison identifies the pair, never consent. Require a
// separate current Keep for each ID. Add Once also records a comparison.
inline bool RotationApproved(const Item& item, const Scope& scope, const History& history, auto checksum)
{
  if (!item.variant || !ValidNotice(item.return_receipt) || !ValidNotice(item.signature) || !history.contains(item.id)
      || !history.contains(Tile(item)))
    return false;
  const auto  from = item.id, to = Tile(item);
  const auto& old  = history.at(from);
  const auto& next = history.at(to);
  const auto  q    = item.quantity;
  if (!ValidApproval(old.automatic) || !ValidApproval(next.automatic) || !next.Remembered(scope.client)
      || next.review_required || next.last != q || next.confirmed != q || next.label != item.label)
    return false;
  const bool priorVersion = old.automatic == VersionApproval(from, q, checksum);
  const bool nextVersion  = next.automatic == VersionApproval(to, q, checksum);
  if (!(priorVersion && old.acknowledged == item.return_receipt)
      && !(nextVersion && next.acknowledged == item.signature))
    return false;
  auto permitted = [&](const Record& row, const Json& terms, bool version) {
    if (version || row.automatic == "always")
      return true;
    // An older exact-terms grant stays exact in either direction.
    return row.automatic
           == (row.automatic.starts_with('p') ? PriceApproval(terms, q, checksum) : Approval(terms, q, checksum));
  };
  return permitted(old, item.prior_terms, priorVersion) && permitted(next, item.terms, nextVersion);
}

inline bool CanRotate(const Item& item, const Scope& scope, const History& history, const Choices& live,
                      const Choices& saved, const Choices& pending, auto checksum)
{
  if (live.empty() || item.return_receipt.empty() || !CanChoose(item, scope, history, live, saved)
      || !RotationApproved(item, scope, history, checksum))
    return false;
  const auto access = SelectionAccess(live, saved, pending);
  return access == Access::Complete
         || (access == Access::Individual && (!pending.contains(item.id) || pending.at(item.id) == item.quantity)
             && !pending.contains(Tile(item)) && KnownPending(pending, saved, history, scope.client));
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
inline void RecordChoice(History& history, const Scope& scope, const Item& item, Pick pick)
{
  const auto from = item.id, to = Tile(item);
  if (from != to && (pick == Pick::Once || item.variant)) {
    // The native list takes the substitute. Keep the original's exact
    // local intent so the two IDs can return independently.
    auto& prior   = history.at(from);
    prior.present = false;
    prior.change  = Change::Missing;
  } else if (from != to || pick == Pick::Leave) {
    auto& prior = history.at(from);
    prior.ForgetChoice();
    prior.present = prior.review_required = false;
    prior.acknowledged.clear();
    prior.change = Change::Removed;
  }
  if (pick == Pick::Leave)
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
  if (!CanChoose(item, scope, history, live, saved))
    return {};
  const bool rotate = !item.return_receipt.empty();
  if (rotate) {
    if (pick != Pick::Automatic || live.empty() || !RotationApproved(item, scope, history, checksum))
      return {};
  } else if ((item.variant && pick != Pick::Once && pick != Pick::Forever)
             || (pick == Pick::Automatic && !Approved(history, item, scope, checksum)))
    return {};
  Edit plan{live, saved, history};
  RecordChoice(plan.history, scope, item, pick);
  if (from != to || pick == Pick::Leave)
    plan.saved.erase(from);
  if (pick != Pick::Leave) {
    if (plan.saved.size() >= MaxChoices || !Quote(item.terms, q).is_array())
      return {};
    plan.live.emplace(to, q);
    plan.saved.emplace(to, q);
    if (pick != Pick::Once) {
      auto& row = plan.history.at(to);
      const auto& prior = history.at(from).automatic;
      if (rotate)
        row.automatic = history.at(to).automatic;
      else if (pick == Pick::Automatic && KeepRule(prior))
        row.automatic = prior;
      else if (pick == Pick::Price)
        row.automatic = PriceApproval(item.terms, q, checksum);
      else if (pick == Pick::Forever) {
        row.automatic = ForeverRule(item, history.at(from), checksum);
        // The player chose both versions at this quantity. Keep any
        // existing restriction on the original, including At This Price.
        if (item.variant && prior.empty())
          plan.history.at(from).automatic = VersionApproval(from, q, checksum);
      } else
        row.automatic = Approval(item.terms, q, checksum);
      if (!ValidApproval(row.automatic))
        return {};
    }
  }
  if (EncodeHistory(scope, plan.history, checksum).empty())
    return {};
  return plan;
}

// Group Keep is additive. A replacement can only enter
// through an explicit row selection, and the original must have disappeared.
struct Recovery {
  History history;
  Choices expected;
  std::map<int64_t, int64_t> targets; // New ID -> reviewed ID
  Ids affected;
};

inline std::optional<Recovery> PrepareRecovery(const Scope& scope, const History& history, const Choices& live,
                                               const Items& items, const Draft& draft, bool unchanged, auto checksum,
                                               Pick pick)
{
  const bool automatic = pick == Pick::Automatic;
  if (draft.empty() || live.size() + draft.size() > MaxChoices
      || (!automatic && pick != Pick::Once && pick != Pick::Price && pick != Pick::Forever)
      || (!unchanged && (pick == Pick::Forever || pick == Pick::Price)))
    return {};
  Recovery plan{history, live};
  for (auto [id, decision] : draft) {
    auto it = items.find(id);
    if (decision != Decision::Restore || it == items.end() || it->second.id != id)
      return {};
    const auto& item = it->second;
    auto to = Tile(item);
    if (item.variant || (unchanged && !VerifiedMissing(item)) || !CanChoose(item, scope, history, live, live)
        || history.at(id).review_required || (!automatic && history.at(id).present)
        || (automatic
            && (!Original(item) || !KeepRule(history.at(id).automatic) || !Approved(history, item, scope, checksum)))
        || !Quote(item.terms, item.quantity).is_array() || !plan.targets.emplace(to, id).second
        || (id != to && draft.contains(to)) || !plan.expected.emplace(to, item.quantity).second)
      return {};
    plan.affected.insert(id);
    RecordChoice(plan.history, scope, item, pick);
    if (automatic)
      plan.history.at(to).automatic = history.at(id).automatic;
    else if (unchanged && pick != Pick::Once) {
      auto& rule = plan.history.at(to).automatic;
      rule       = pick == Pick::Forever ? ForeverRule(item, history.at(id), checksum)
                                         : PriceApproval(item.terms, item.quantity, checksum);
      if (!ValidApproval(rule))
        return {};
    }
  }
  if (EncodeHistory(scope, plan.history, checksum).empty())
    return {};
  return plan;
}
} // namespace bulk_copy::review

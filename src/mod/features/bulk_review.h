#pragma once
#include "features/bulk_economy.h"
#include "features/bulk_history.h"
#include <spdlog/fmt/fmt.h>

namespace bulk_copy::review
{
using economy::Json;

struct Line {
  std::string label, previous, current;
  int64_t     icon{};
  bool        worse{};
};
struct Delta {
  Line cost, reward;
  bool alternate{};
  bool rewards_changed{};
};

// Review rows own plain data. A variant keeps the original choice, unlike a permanent upgrade.
struct ResourcePrice {
  int64_t resource{}, previous{}, current{};
  bool    operator==(const ResourcePrice&) const = default;
};
struct Upgrade {
  ResourcePrice price;
  size_t        higher{};
  bool          operator==(const Upgrade&) const = default;
};
struct LevelChange {
  Label       target;
  uint32_t    from{}, to{}, research_max{}; // Ship tiers have no research scale.
  int64_t     resource{}, previous{}, current{};
  std::string returns;
  bool        operator==(const LevelChange&) const = default;
};

struct Item {
  int64_t     id{};
  Label       label;
  uint32_t    quantity{};
  bool        missing{}, recoverable{};
  std::string price, warning, reason;
  Json        terms;
  std::string signature;
  Delta       delta;
  bool        selected{}, off{};
  std::string confirmed_client;
  // Namesakes stay out of the batch and snapshot restoration paths.
  int64_t possible_offer{};
  bool    replacement{};
  Json    prior_terms;
  std::optional<LevelChange> level;
  std::optional<Upgrade>     upgrade;
  std::string               guidance; // Informational discrepancies have no direct write path.
  bool                       changed_offer{};
  bool                       same_terms{};
  bool                       forget_only{};
  uint32_t                   conflicting_quantity{};
  bool                       unavailable{}; // Only in the open list, never a tile, alert or recovery candidate.
  bool                       unsupported{}; // The store withdrew bulk selection or the chosen quantity.
  bool                       namesake{};
  std::optional<Label>       renamed_exchange;
  bool                       pending_check{}; // Saved locally, still waiting for the store to verify availability.
  bool                       variant{};       // Alternating versions keep separate records and rules.
  std::string                return_receipt;  // Exact prior comparison, only on an automatic return.
  bool                       CrossOffer() const
  { return replacement || variant; }
  bool                       ListOnly() const
  { return unavailable || pending_check; }
  bool                       LocalOnly() const
  { return unavailable || unsupported; }
  const Label&              Target() const
  { return level ? level->target : renamed_exchange ? *renamed_exchange : label; }
  bool Individual() const
  {
    return !pending_check && !LocalOnly() && guidance.empty()
           && (CrossOffer() || (missing && recoverable && !possible_offer));
  }
};
using Items = std::map<int64_t, Item>;
using AwayNotes = std::map<int64_t, std::string>;

// The exported list excludes pending substitutions. An active selection
// with an outstanding warning still blocks this backup preview.
inline bool OnlyUnlistedReplacements(const Items& items, const Ids& unlisted)
{
  return std::ranges::all_of(items, [&](const auto& pair) {
    const auto& item = pair.second;
    return item.id == pair.first && item.replacement && item.Individual() && unlisted.contains(item.id);
  });
}

// Check the whole review before filtering, paging or opening a single offer.
inline void MarkNamesakes(Items& items)
{
  std::map<std::string_view, Item*> first;
  for (auto& [id, item] : items) {
    auto [it, unique] = first.emplace(item.Target().name, &item);
    if (!unique)
      it->second->namesake = item.namesake = true;
  }
}

// Only a complete, settled store can report an absence. A verified replacement,
// comparison or interrupted edit already using this ID always takes precedence.
inline bool SavedAway(const Record& row, std::string_view client)
{ return row.Remembered(client) && !row.present && !row.review_required && row.last == row.confirmed; }

inline void AddUnavailable(Items& items, const History& history, const Ids& absent, std::string_view client,
                           const AwayNotes& notes = {})
{
  for (auto id : absent) {
    auto it = history.find(id);
    if (it == history.end() || !SavedAway(it->second, client) || items.contains(id))
      continue;
    Item item{id, it->second.label, it->second.confirmed};
    item.unavailable = true;
    if (auto note = notes.find(id); note != notes.end())
      item.reason = note->second;
    items.emplace(id, std::move(item));
  }
}

// A completed catalog scan can identify unlisted IDs while the native selection
// is still resolving. Display only the player's saved quantity, without a decision.
inline Items PendingItems(const History& history, const Ids& unlisted, std::string_view client)
{
  Items items;
  for (auto id : unlisted) {
    auto it = history.find(id);
    if (it == history.end() || !it->second.Remembered(client))
      continue;
    Item item{id, it->second.label, it->second.confirmed};
    item.pending_check = true;
    items.emplace(id, std::move(item));
  }
  return items;
}

// Only call after a complete, settled scan of this store, including historical IDs.
// A returned offer expires the preference even if the player hasn't selected it.
inline void PruneLater(Choices& later, const History& history, const Ids& absent, std::string_view client)
{
  std::erase_if(later, [&](const auto& entry) {
    auto it = history.find(entry.first);
    return !absent.contains(entry.first) || it == history.end() || !SavedAway(it->second, client)
           || it->second.confirmed != entry.second;
  });
}

inline void DeferUnavailable(Items& items, Items& deferred, const Choices& later)
{
  for (auto [id, quantity] : later) {
    auto it = items.find(id);
    if (it != items.end() && it->second.ListOnly() && it->second.quantity == quantity)
      deferred.insert(items.extract(it));
  }
}

inline bool StillUnavailable(const History& history, const Scope& scope, const Item& item, const Choices& live)
{
  auto it = history.find(item.id);
  return item.LocalOnly() && it != history.end() && !live.contains(item.id) && SavedAway(it->second, scope.client)
         && it->second.confirmed == item.quantity && it->second.label == item.label;
}

inline bool ForgetUnavailable(History& history, const Scope& scope, const Item& item, const Choices& live)
{
  if (!StillUnavailable(history, scope, item, live))
    return false;
  auto& row = history.at(item.id);
  row.ForgetChoice();
  row.acknowledged.clear();
  row.change = Change::Removed;
  return true;
}

// After a passive quantity change neither amount is safe to replay. Only
// offer to forget local intent when both game lists have lost the choice.
inline bool QuantityConflict(int64_t id, const Record& row, std::string_view client, const Choices& live,
                             const Choices& persisted)
{
  return !row.present && !row.review_required && row.Remembered(client) && row.last && row.last != row.confirmed
         && !live.contains(id) && !persisted.contains(id);
}

inline void AddUnresolved(Items& items, const History& history, std::string_view client, const Choices& live,
                          const Choices& persisted)
{
  for (const auto& [id, row] : history) {
    const bool conflict = QuantityConflict(id, row, client, live, persisted);
    if (!conflict && !Interrupted(id, row, live))
      continue;
    Item item{id, row.label, conflict ? row.confirmed : row.last};
    item.forget_only = true;
    if (conflict) {
      item.conflicting_quantity = row.last;
      item.warning              = fmt::format("You saved ×{}. The game last showed ×{}.", row.confirmed, row.last);
    } else
      item.warning = fmt::format("Missing ×{}  ·  The last save was interrupted.", row.last);
    item.guidance    = "Select it again in the game or forget this choice.";
    items.insert_or_assign(id, std::move(item));
  }
}

inline bool ForgetUnresolved(History& history, const Item& item, std::string_view client, const Choices& live,
                             const Choices& persisted)
{
  auto it = history.find(item.id);
  if (!item.forget_only || it == history.end() || it->second.label != item.label)
    return false;
  auto& row = it->second;
  if (item.conflicting_quantity) {
    if (!QuantityConflict(item.id, row, client, live, persisted) || row.last != item.conflicting_quantity
        || row.confirmed != item.quantity)
      return false;
  } else if (!Interrupted(item.id, row, live) || row.last != item.quantity)
    return false;
  row.ForgetChoice();
  row.acknowledged.clear();
  row.review_required = row.present = false;
  row.change                        = Change::Removed;
  return true;
}

inline int64_t Tile(const Item& item)
{ return item.possible_offer ? item.possible_offer : item.id; }

inline bool CanRespond(const Item& item, bool can_review)
{
  return can_review && !item.ListOnly() && !item.missing && !item.Individual() && item.guidance.empty()
         && ValidNotice(item.signature);
}

inline std::string MissingStatus(const Item& item, std::string_view store)
{
  if (!item.replacement && !item.warning.empty()) {
    const auto& cost = item.delta.cost;
    if (cost.icon && cost.previous != cost.current)
      return fmt::format("Missing ×{}  ·  {}   {} → {}", item.quantity, cost.label, cost.previous, cost.current);
    return fmt::format("Missing  ·  Now {}", item.price);
  }
  return fmt::format("Missing from {}  ·  ×{}", store, item.quantity);
}

// A card may point at a replacement, whose current ID differs from the
// remembered ID. Never fall through to another row or to a group action.
inline const Item* OfferFor(const Items& items, int64_t saved, int64_t offer)
{
  auto it = items.find(saved);
  if (saved <= 0 || offer <= 0 || it == items.end() || it->second.id != saved || it->second.ListOnly()
      || Tile(it->second) != offer)
    return nullptr;
  for (const auto& [id, other] : items)
    if (id != saved && !other.ListOnly() && Tile(other) == offer)
      return nullptr;
  return &it->second;
}

inline std::string_view TileCaption(const Item& item)
{
  if (item.level)
    return item.level->research_max ? "Research changed" : "Tier changed";
  if (!item.guidance.empty())
    return "Check selection";
  if (item.upgrade)
    return "Price increased";
  if (item.replacement)
    return "Review replacement";
  if (item.missing)
    return "Missing choice";
  return item.delta.rewards_changed ? "Rewards changed" : "Price changed";
}

inline std::string_view LevelCategory(std::string_view category)
{ return category.starts_with("refining ") ? category.substr(0, category.find(" #")) : category; }

inline std::string TabKey(const Label& label)
{ return std::string(LevelCategory(NameKey(label.category))); }

// The store button, affected categories and review use one eligibility rule.
// In preview a concrete price/reward comparison is still worth looking at.
// An unresolved selection by itself is never a call to action.
struct Indicators {
  struct Marker {
    int64_t          saved{};
    std::string      category;
    std::string_view caption;
    bool             operator==(const Marker&) const = default;
  };
  std::map<int64_t, Marker>     offers;
  std::map<std::string, size_t> categories;
  size_t                        count{};
  bool                          operator==(const Indicators&) const = default;

  static bool Show(int64_t id, const Item& item, bool canChoose)
  {
    if (item.ListOnly())
      return false;
    if (item.forget_only)
      return canChoose && id > 0 && item.id == id;
    if (item.id != id || Tile(item) <= 0 || NameKey(item.Target().category).empty())
      return false;
    return item.missing ? canChoose && (item.recoverable || item.unsupported) : !item.warning.empty();
  }

  static Indicators From(const Items& items, bool canChoose)
  {
    Indicators result;
    for (const auto& [id, item] : items) {
      if (!Show(id, item, canChoose))
        continue;
      auto category = TabKey(item.Target());
      ++result.categories[category];
      ++result.count;
      // More than one old ID can point to one new tile. Never pick one arbitrarily.
      auto [it, unique] = result.offers.try_emplace(Tile(item), Marker{id, category, TileCaption(item)});
      if (!unique)
        it->second = {0, category, "Review changes"};
    }
    return result;
  }
};

// Use the same eligibility check for the visible cards and the toolbar. The
// latter can also show a pending row if that saved ID has no visible decision.
inline void PrepareRows(Items& items, bool can_choose, Items pending)
{
  std::erase_if(items, [&](const auto& row) { return !Indicators::Show(row.first, row.second, can_choose); });
  items.merge(pending);
}

enum class Decision { Restore, Always, LeaveOff };
using Draft = std::map<int64_t, Decision>;

inline bool Original(const Item& item)
{
  return !item.ListOnly() && item.id > 0 && item.quantity && item.missing && item.recoverable && !item.possible_offer
         && !item.replacement && !item.level && !item.upgrade && item.guidance.empty() && !item.off && !item.selected;
}

// Store-wide selection must not accept a changed offer, a name match or a quantity inferred from an old capture.
inline bool VerifiedMissing(const Item& item)
{
  return Original(item) && item.same_terms && !item.confirmed_client.empty() && item.warning.empty()
         && !item.changed_offer;
}

inline void SelectVerified(Draft& draft, const Items& items)
{
  for (auto& [id, item] : items)
    if (id == item.id && VerifiedMissing(item))
      draft.try_emplace(id, Decision::Restore);
}

inline void ToggleDecision(Draft& draft, int64_t id, Decision decision)
{
  auto [it, added] = draft.try_emplace(id, decision);
  if (!added) {
    if (it->second == decision)
      draft.erase(it);
    else
      it->second = decision;
  }
}


// Never silently skip a disabled or warning-only row in a page-wide action.
inline Draft VisibleRestores(const std::vector<const Item*>& rows, size_t first, size_t end)
{
  Draft choices;
  if (first >= end || end > rows.size())
    return {};
  for (auto i = first; i < end; ++i) {
    auto& item = *rows[i];
    if (!Original(item) || item.changed_offer)
      return {};
    choices.emplace(item.id, Decision::Restore);
  }
  return choices;
}

struct Plan {
  Choices restore;
  Ids     leave, always;
};
inline std::optional<Plan> Decide(const Items& items, const Draft& choices, const History& history, const Choices& live)
{
  if (choices.empty())
    return {};
  Plan out;
  for (auto [id, decision] : choices) {
    auto item = items.find(id);
    auto h    = history.find(id);
    if (item == items.end() || item->second.id != id || !Original(item->second) || live.contains(id)
        || h == history.end() || h->second.removed || h->second.present || !h->second.last
        || h->second.last != item->second.quantity || h->second.label != item->second.label)
      return {};
    if (h->second.review_required || (h->second.confirmed && h->second.confirmed != item->second.quantity)
        || (!item->second.confirmed_client.empty()
            && (!h->second.Remembered(item->second.confirmed_client) || h->second.confirmed != item->second.quantity)))
      return {};
    if (decision == Decision::LeaveOff)
      out.leave.insert(id);
    else {
      out.restore.emplace(id, item->second.quantity);
      if (decision == Decision::Always)
        out.always.insert(id);
    }
  }
  if (live.size() + out.restore.size() > MaxChoices)
    return {};
  return out;
}

inline Json Quote(const Json& details, uint32_t quantity)
{
  if (!details.is_object() || !details.contains("prices") || !details.at("prices").is_array())
    return nullptr;
  Json price = nullptr;
  for (auto& p : details.at("prices")) {
    if (!p.is_object() || !p.contains("quantity") || !p.contains("cost"))
      return nullptr;
    if (p.at("quantity") != quantity)
      continue;
    if (!price.is_null() || !p.at("cost").is_array())
      return nullptr;
    for (auto& c : p.at("cost")) {
      if (!c.is_object() || !c.contains("type") || !c.at("type").is_string() || !c.contains("id")
          || !c.at("id").is_string() || !c.contains("amount64") || !c.at("amount64").is_number_integer()
          || c.at("amount64").get<int64_t>() < 0)
        return nullptr;
    }
    price = p.at("cost");
  }
  return price;
}
inline std::string Unit(const Json& res)
{
  if (res.value("type", "") == "resource") {
    auto id = res.value("id", "");
    if (id == "242008317")
      return "Planetary Charts";
    if (id == "505277399")
      return "uncommon Augment credits";
    if (id == "2091114360")
      return "common Augment credits";
  }
  return {};
}
inline std::string Price(const Json& price, uint32_t q)
{
  if (!price.is_array())
    return fmt::format("x{} price unavailable", q);
  if (price.empty())
    return fmt::format("x{} · No listed cost", q);
  if (price.size() != 1 || !price.front().is_object())
    return fmt::format("x{} · Check costs in store", q);
  const auto& c = price.front();
  if (!c.contains("amount64") || !c.at("amount64").is_number_integer())
    return "Check cost in store";
  auto unit = Unit(c);
  if (unit.empty())
    unit = "units";
  return fmt::format("x{} · {} {}", q, c.at("amount64").get<int64_t>(), unit);
}

// Only static entries are counted. A showcase can repeat the same item and
// a random roll never establishes the quantity a player will receive.
inline std::optional<int64_t> Charts(const Json& rewards)
{
  if (!rewards.is_object() || !rewards.contains("static") || !rewards.at("static").is_array())
    return {};
  int64_t n = 0;
  for (auto& item : rewards.at("static")) {
    if (!item.is_object() || !item.contains("id") || !item.at("id").is_string() || !item.contains("type")
        || !item.at("type").is_string())
      return {};
    if (item.at("type") != "resource" || item.at("id") != "242008317")
      continue;
    if (!item.contains("quantity") || !item.at("quantity").is_number_integer())
      return {};
    auto value = item.at("quantity").get<int64_t>();
    if (value < 0 || value > INT64_MAX - n)
      return {};
    n += value;
  }
  return n;
}
inline std::string Warning(const Json& past, const Json& now, uint32_t q, bool variant)
{
  auto        a = Quote(past, q), b = Quote(now, q);
  const auto  same    = a.is_array() && a == b;
  const auto  changed = a.is_array() && b.is_array() && a != b;
  std::string suffix  = same ? " · Same price" : changed ? " · Price changed" : "";
  if (past.contains("rewards") && now.contains("rewards") && past.at("rewards").is_object()
      && now.at("rewards").is_object() && past.at("rewards") != now.at("rewards")) {
    auto before = Charts(past.at("rewards")), after = Charts(now.at("rewards"));
    if (before && after && before != after)
      return fmt::format("Planetary Charts  ·  {} {}  ·  Now {}{}", variant ? "Alternate" : "Previously", *before,
                         *after, suffix);
    return std::string(variant ? "Different rewards on alternate offer" : "Listed rewards changed") + suffix;
  }
  if (changed)
    return "Price changed · Was " + Price(a, q);
  return {};
}

inline std::string Amount(int64_t n)
{
  auto text = std::to_string(n);
  for (auto i = text.size(); i > 3; i -= 3)
    text.insert(i - 3, 1, ',');
  return text;
}

inline std::string UpgradeSummary(const Upgrade& change)
{
  const auto& price = change.price;
  return fmt::format("Cost {} → {} ({:+.1f}%) · {} {} improved", Amount(price.previous), Amount(price.current),
                     100. * (double(price.current) / price.previous - 1), change.higher,
                     change.higher == 1 ? "reward" : "rewards");
}

// Summarize fixed lines only when their identities still agree. Never
// count an extra type, a reroll or a duplicate as a quantity increase.
inline std::string FixedChanges(const Json& past, const Json& now, bool& worse)
{
  if (!past.contains("static") || !now.contains("static"))
    return {};
  auto& a = past.at("static");
  auto& b = now.at("static");
  if (!a.is_array() || !b.is_array() || a.size() != b.size())
    return {};
  size_t up{}, down{};
  for (size_t i = 0; i < a.size(); ++i) {
    auto x = a[i], y = b[i];
    if (!x.is_object() || !y.is_object() || !x.contains("id") || !x.contains("type") || !x.contains("quantity")
        || !y.contains("quantity") || !x["quantity"].is_number_integer() || !y["quantity"].is_number_integer())
      return {};
    up += y["quantity"] > x["quantity"];
    down += y["quantity"] < x["quantity"];
    x.erase("quantity");
    y.erase("quantity");
    if (x != y)
      return {};
  }
  if (up && !down)
    return fmt::format("{} higher", up);
  if (down && !up) {
    worse = true;
    return fmt::format("{} lower", down);
  }
  return {};
}

// Only compare numbers in the same units. Unknown and unlisted aren't zero.
inline Delta CompareTerms(const Json& past, const Json& now, uint32_t q, bool alternate)
{
  auto  a = Quote(past, q), b = Quote(now, q);
  Delta d{{"Cost", "—", "—"}, {"Listed rewards", "—", "—"}, alternate};
  if (a.is_array() && b.is_array()) {
    auto    unit = a.size() == 1 ? Unit(a.front()) : std::string{};
    int64_t id{};
    if (b.size() == 1 && !unit.empty() && unit == Unit(b.front())
        && Number(a.front().at("id").get<std::string>(), id)) {
      const auto x = a.front().at("amount64").get<int64_t>(), y = b.front().at("amount64").get<int64_t>();
      if (unit.starts_with("common"))
        unit[0] = 'C';
      if (unit.starts_with("uncommon"))
        unit[0] = 'U';
      d.cost = {unit, Amount(x), Amount(y), id, y > x};
    } else {
      d.cost.current = a == b ? "Same" : "Changed";
      d.cost.worse   = a != b;
    }
  }
  if (past.contains("rewards") && now.contains("rewards") && past.at("rewards").is_object()
      && now.at("rewards").is_object()) {
    const auto& old     = past.at("rewards");
    const auto& current = now.at("rewards");
    d.rewards_changed   = old != current;
    auto        x = Charts(old), y = Charts(current);
    if (x && y && x != y)
      d.reward = {"Planetary Charts", Amount(*x), Amount(*y), 242008317, *y < *x};
    else if (auto summary = FixedChanges(old, current, d.reward.worse); !summary.empty()) {
      d.reward.label    = "Fixed rewards";
      d.reward.previous = fmt::format("{} items", old.at("static").size());
      d.reward.current  = std::move(summary);
    } else {
      d.reward.current = old == current ? "Same" : "Changed";
      d.reward.worse   = old != current;
    }
  }
  return d;
}

// A removal may only stage a single known, selected ID. No namesake or
// backup may ever provide the quantity or identity for this operation.
inline std::optional<Choices> Without(const Item& item, const Choices& live)
{
  auto it = live.find(item.id);
  if (!item.selected || item.off || item.missing || !item.quantity || !ValidNotice(item.signature) || it == live.end()
      || it->second != item.quantity || !Quote(item.terms, item.quantity).is_array())
    return {};
  auto expected = live;
  expected.erase(item.id);
  return expected;
}

inline bool StagedRemoval(const Choices& before, const Choices& expected, const Choices& live, const Choices& saved,
                          const Ids& removed, int64_t id)
{ return saved == before && (live == before || live == expected) && removed.size() == 1 && removed.contains(id); }

inline bool SameCapture(const Json& past, const Json& doc)
{
  return past.is_object() && past.contains("client") && past.contains("store") && past.value("version", 0) == 2
         && past.value("complete", false) && past.at("client") == doc.at("client")
         && past.at("store") == doc.at("store") && past.contains("tracked") && past.at("tracked").is_object()
         && past.contains("offers") && past.at("offers").is_object();
}
inline const Json* Entry(const Json& doc, const char* key, const std::string& id)
{
  if (!doc.is_object() || !doc.contains(key) || !doc.at(key).is_object())
    return nullptr;
  auto& rows = doc.at(key);
  auto  it   = rows.find(id);
  return it == rows.end() || !it->is_object() ? nullptr : &*it;
}
// The native saved quantity is independent of the history label, which can
// survive client upgrades. Carry it only within this account/store/client.
inline uint32_t PreviousQuantity(const Json& past, const std::string& key)
{
  auto* t = Entry(past, "tracked", key);
  if (!t || t->value("removed", false))
    return 0;
  auto q = t->value("saved", 0u);
  return q ? q : t->value("verified_quantity", 0u);
}
// A failed native read is not a new price or reward. Preserve genuine empty collections.
inline bool CompleteValue(const Json& value)
{ return !value.is_null() && (!value.is_structured() || std::ranges::all_of(value, CompleteValue)); }

inline bool CompleteTerms(const Json& row)
{
  if (!row.is_object() || row.value("availability", "") == "Loading" || !row.contains("details"))
    return false;
  const auto& terms = row.at("details");
  return terms.contains("prices") && terms.at("prices").is_array() && CompleteValue(terms.at("prices"))
         && terms.contains("rewards") && terms.at("rewards").is_object() && CompleteValue(terms.at("rewards"));
}

// Compare the selected quantity only. Both sides must pay the same single
// resource. The native amount field is the narrow copy of amount64.
inline std::optional<ResourcePrice> ComparePrice(const Json& before, const Json& now, uint32_t q)
{
  auto a = Quote(before, q), b = Quote(now, q);
  if (!a.is_array() || !b.is_array() || a.size() != 1 || b.size() != 1 || !CompleteValue(a) || !CompleteValue(b))
    return {};
  ResourcePrice result;
  auto&         price = a.front();
  if (price.value("type", "") != "resource" || !Number(price.value("id", ""), result.resource))
    return {};
  result.previous = price.at("amount64").get<int64_t>();
  result.current  = b.front().at("amount64").get<int64_t>();
  if (result.previous <= 0 || result.current <= 0)
    return {};
  price["amount64"] = result.current;
  price.erase("amount");
  b.front().erase("amount");
  if (a != b)
    return {};
  return result;
}

// Requirements and non-fixed rewards must match exactly. Require the same
// fixed reward identities in the same order and no smaller quantity.
inline std::optional<size_t> ImprovedRewards(const Json& before, const Json& now)
{
  if (!before.contains("requires") || !before.at("requires").is_array() || !CompleteValue(before.at("requires"))
      || !now.contains("requires") || before.at("requires") != now.at("requires") || !before.contains("rewards")
      || !now.contains("rewards"))
    return {};
  auto a = before.at("rewards"), b = now.at("rewards");
  if (!a.is_object() || !b.is_object() || !CompleteValue(a) || !CompleteValue(b) || !a.contains("static")
      || !b.contains("static") || !a["static"].is_array() || a["static"].empty() || !b["static"].is_array()
      || a["static"].size() != b["static"].size())
    return {};
  size_t higher{};
  for (size_t i = 0; i < a["static"].size(); ++i) {
    auto& x = a["static"][i];
    auto& y = b["static"][i];
    if (!x.is_object() || !y.is_object() || !x["type"].is_string() || !x["id"].is_string() || x["type"] == ""
        || x["id"] == "" || !x["quantity"].is_number_integer() || !y["quantity"].is_number_integer()
        || x["quantity"] <= 0 || y["quantity"] < x["quantity"])
      return {};
    higher += y["quantity"] > x["quantity"];
    x["quantity"] = y["quantity"];
  }
  if (a != b)
    return {};
  return higher;
}

inline bool CompatibleTerms(const Json& before, const Json& now, uint32_t q)
{
  auto price = Quote(before, q);
  return price.is_array() && CompleteValue(price) && price == Quote(now, q) && ImprovedRewards(before, now).has_value();
}

// A cooldown can disappear between visits. Every other gate must still match.
inline bool VariantConditions(const Json& before, const Json& now)
{
  auto types = [](const Json& terms) -> std::optional<std::vector<std::string_view>> {
    auto conditions = terms.find("conditions");
    if (conditions == terms.end() || !conditions->is_array())
      return {};
    std::vector<std::string_view> result;
    for (const auto& condition : *conditions) {
      auto type = condition.find("type");
      if (type == condition.end() || !type->is_string() || *type == "")
        return {};
      if (*type != "before_timer")
        result.push_back(type->get_ref<const std::string&>());
    }
    return result;
  };
  auto old = types(before);
  return old && old == types(now);
}

// A single fixed resource can come and go at the same price. Show exactly
// that difference. A second listing of it in the showcase is not a second payout.
inline std::optional<Line> VariantReward(const Json& before, const Json& now, uint32_t q)
{
  auto price = Quote(before, q);
  if (!price.is_array() || !CompleteValue(price) || price != Quote(now, q) || !before.contains("requires")
      || !before.at("requires").is_array() || !CompleteValue(before.at("requires")) || !now.contains("requires")
      || before.at("requires") != now.at("requires") || !before.contains("rewards") || !now.contains("rewards")
      || !VariantConditions(before, now))
    return {};
  const auto& a = before.at("rewards");
  const auto& b = now.at("rewards");
  if (!a.contains("static") || !b.contains("static") || !a.at("static").is_array() || !b.at("static").is_array()
      || !CompleteValue(a) || !CompleteValue(b))
    return {};
  const bool  lost  = a.at("static").size() > b.at("static").size();
  const auto& fewer = lost ? b : a;
  auto        more  = lost ? a : b;
  const auto& base  = fewer.at("static");
  auto&       fixed = more.at("static");
  if (fixed.size() != base.size() + 1)
    return {};
  auto    extra = std::mismatch(fixed.begin(), fixed.end(), base.begin(), base.end()).first;
  int64_t resource{};
  if (!extra->is_object() || extra->value("type", "") != "resource" || !extra->contains("id")
      || !extra->at("id").is_string() || !Number(extra->value("id", ""), resource) || !extra->contains("quantity")
      || !extra->at("quantity").is_number_integer() || extra->at("quantity").get<int64_t>() <= 0
      || std::ranges::any_of(base, [&](const auto& r) {
           return !r.is_object() || (r.value("type", "") == "resource" && r.value("id", "") == extra->value("id", ""));
         }))
    return {};
  auto label  = Unit(*extra);
  auto amount = Amount(extra->at("quantity").get<int64_t>());
  if (more.contains("showcase") && more["showcase"].is_array() && fewer.contains("showcase")
      && more["showcase"] != fewer.at("showcase")) {
    auto& show = more["showcase"];
    if (auto copy = std::find(show.begin(), show.end(), *extra); copy != show.end())
      show.erase(copy);
  }
  fixed.erase(extra);
  if (more != fewer)
    return {};
  return Line{label.empty() ? fmt::format("Resource #{}", resource) : label, lost ? amount : "0", lost ? "0" : amount,
              resource, lost};
}

inline std::optional<Upgrade> CompareUpgrade(const Json& before, const Json& now, uint32_t q)
{
  auto price = ComparePrice(before, now, q);
  if (!price || price->current <= price->previous)
    return {};
  auto higher = ImprovedRewards(before, now);
  if (!higher || !*higher)
    return {};
  return Upgrade{*price, *higher};
}

// A timer can change whether a condition is met. A new or unreadable
// condition type, however, needs a player decision before a costlier swap.
inline bool SameConditionTypes(const Json& before, const Json& now)
{
  const auto a = before.find("conditions"), b = now.find("conditions");
  if (a == before.end() || b == now.end() || !a->is_array() || !b->is_array())
    return false;
  return std::ranges::equal(*a, *b, [](const Json& old, const Json& next) {
    auto type = old.find("type");
    return type != old.end() && type->is_string() && !type->get_ref<const std::string&>().empty()
           && next.contains("type") && next.at("type") == *type;
  });
}

// Namesake lists span the store. Only the exact tab can identify a unique candidate.
inline std::string SameTabCandidate(const Json& doc, const Json& match, const Json& old)
{
  std::string target;
  for (const auto& candidate : match.at("candidates")) {
    auto  k   = std::to_string(candidate.get<int64_t>());
    auto* row = Entry(doc, "loaded", k);
    if (!row || row->value("name", "") != old.value("name", "")
        || row->value("category", "") != old.value("category", ""))
      continue;
    if (!target.empty())
      return {};
    target = std::move(k);
  }
  return target;
}

// A removed ID can still have a counterpart on the same tab. Explain the
// current listing without making it a recovery target or changing history.
inline AwayNotes ExplainAway(const Json& doc, Choices* alternate_selected = nullptr)
{
  AwayNotes notes;
  if (!doc.value("complete", false) || !doc.value("settled", false) || !doc.contains("matches"))
    return notes;
  for (const auto& match : doc.at("matches")) {
    const auto id  = match.value("missing", int64_t{});
    const auto q   = match.value("confirmed", 0u);
    const auto key = std::to_string(id);
    auto*      old = Entry(doc, "offers", key);
    if (id <= 0 || !q || match.value("removed", false) || !old || !old->value("absent", false)
        || old->value("client", "").empty() || Entry(doc, "loaded", key)
        || old->value("client", "") != doc.value("client", "") || !CompleteTerms(*old)
        || old->value("type", "") != "virtual" || old->value("name", "").empty() || old->value("category", "").empty()
        || !match.contains("candidates"))
      continue;
    auto  target = SameTabCandidate(doc, match, *old);
    auto* next = Entry(doc, "offers", target);
    if (!next || !CompleteTerms(*next) || next->value("absent", false)
        || next->value("name", "") != old->value("name", "")
        || next->value("category", "") != old->value("category", "")
        || next->value("client", "") != old->value("client", "") || next->value("type", "") != old->value("type", "")
        || next->value("standing", Json(nullptr)) != old->value("standing", Json(nullptr)))
      continue;
    const auto& before = old->at("details");
    const auto& now    = next->at("details");
    // Keep the absent version accessible in Saved for later while the player
    // has the alternate selected. Recompute this on each complete comparison.
    const auto* active   = Entry(doc, "tracked", target);
    const auto  selected = next->value("selected", 0u);
    if (alternate_selected && active && selected && next->value("saved", 0u) == selected
        && active->value("confirmed", 0u) == selected && !active->value("removed", false)
        && next->value("bulk_eligible", Json(nullptr)) == true && VariantReward(before, now, q)) {
      alternate_selected->emplace(id, q);
      notes[id] = fmt::format("Other version selected ×{}", selected);
      continue;
    }
    if (before.at("rewards") != now.at("rewards") || !before.contains("requires") || !now.contains("requires")
        || !before.at("requires").is_array() || !CompleteValue(before.at("requires"))
        || before.at("requires") != now.at("requires"))
      continue;
    auto eligible = next->value("bulk_eligible", Json(nullptr));
    if (eligible == true && next->value("selected", 0u) == q && next->value("saved", 0u) == q
        && Quote(now, q).is_array() && Quote(before, q) == Quote(now, q))
      notes[id] = fmt::format("Similar offer already selected ×{}", q);
    else if (eligible == false && now.at("prices").empty() && !next->value("selected", 0u) && !next->value("saved", 0u)
             && !before.at("prices").empty()) {
      // A capped reward can have an unpriced, non-bulk version. The
      // eligibility flag alone cannot tell us the player's balance.
      notes[id] = "Similar offer unavailable in bulk. Check the item limit.";
    }
  }
  return notes;
}

inline const Json* Alternative(const Json& doc, const std::string& id, const Json& current, const Json& loaded)
{
  auto* lost = Entry(doc, "offers", id);
  if (!lost || !lost->value("absent", false) || !lost->contains("possible_id"))
    return nullptr;
  const auto key   = lost->at("possible_id").get<std::string>();
  auto*      other = Entry(doc, "offers", key);
  if (loaded.contains(key) || !other || !CompleteTerms(*other) || other->value("selected", 0u)
      || other->value("absent", false) || other->at("category") != current.at("category")
      || lost->at("category") != current.at("category") || other->at("name") != current.at("name")
      || lost->at("name") != current.at("name") || other->at("type") != current.at("type")
      || other->at("standing") != current.at("standing"))
    return nullptr;
  return other;
}
// Identity is scoped by the history file's account and store. Include both
// sides of the displayed comparison, excluding cooldown and unlock progress.
inline std::string NoticeVersion(const Json& doc, const std::string& key, const std::string& target, uint32_t q,
                                 const Json& past, const Json& now)
{
  return Json::array({doc.at("client"), doc.at("store"), key, target, q, Quote(past, q),
                      past.value("rewards", Json(nullptr)), Quote(now, q), now.value("rewards", Json(nullptr))})
      .dump();
}

inline void ResolveNotices(Items& items, const Json& doc, std::map<int64_t, std::string>& comparisons, auto checksum,
                           Items* remembered = nullptr)
{
  for (auto it = items.begin(); it != items.end();) {
    auto& item = it->second;
    if (!item.signature.empty()) {
      item.signature = checksum(item.signature);
      auto* row      = Entry(doc, "tracked", std::to_string(item.id));
      if (!item.missing && ValidNotice(item.signature) && row && row->value("acknowledged", "") == item.signature) {
        comparisons[item.id] = item.warning;
        if (remembered)
          remembered->emplace(item.id, std::move(item));
        it             = items.erase(it);
        continue;
      }
    }
    ++it;
  }
}

// Only explicit, terminal progress labels identify a level. Keep the full
// labels on the review so selecting can verify both offers again.
struct OfferLevel {
  std::string_view name;
  uint32_t         value{}, research_max{};
};

inline OfferLevel ParseLevel(std::string_view name)
{
  constexpr std::string_view tier = " - Tier ", research = " - [Research ";
  const auto                 split = name.rfind(" - ");
  if (!split || split == name.npos)
    return {};
  const auto stem   = name.substr(0, split);
  auto       suffix = name.substr(split);
  uint32_t   value{}, maximum{};
  if (suffix.starts_with(tier) && Number(suffix.substr(tier.size()), value))
    return {stem, value};
  if (!suffix.starts_with(research) || !suffix.ends_with(']'))
    return {};
  suffix.remove_prefix(research.size());
  suffix.remove_suffix(1);
  const auto slash = suffix.find('/');
  // Unresearched offers really do start at [Research 0/N].
  if (slash == suffix.npos || (suffix.substr(0, slash) != "0" && !Number(suffix.substr(0, slash), value))
      || !Number(suffix.substr(slash + 1), maximum) || value > maximum)
    return {};
  return {stem, value, maximum};
}

// The Refinery may report its faction suffix only after the tab loads.
// Require one unambiguous standing rule for that exact ID.
inline bool RefinerySuffix(std::string_view bare, std::string_view full, const Json& requirements)
{
  if (!bare.starts_with("refining ") || bare == "refining " || bare == full || bare != LevelCategory(full)
      || !requirements.is_array())
    return false;
  const auto id = full.substr(bare.size() + 2);
  int64_t    faction{};
  if (!Number(id, faction))
    return false;
  bool found = false;
  for (const auto& rule : requirements) {
    if (!rule.is_object() || !rule.contains("type") || !rule.at("type").is_string())
      return false;
    if (rule.at("type") != "faction_standing")
      continue;
    auto key = rule.find("id");
    if (found || key == rule.end() || !key->is_string() || key->get_ref<const std::string&>() != id)
      return false;
    found = true;
  }
  return found;
}

inline std::optional<LevelChange> CompareLevel(const Label& old, const Label& next, uint32_t q, const Json& prior,
                                               const Json& current)
{
  auto [name, from, maximum] = ParseLevel(old.name);
  auto [title, to, next_max] = ParseLevel(next.name);
  if (name.empty() || title != name || maximum != next_max || to <= from || to - from != 1 || old.category.empty()
      || LevelCategory(old.category) != LevelCategory(next.category) || !prior.contains("requires")
      || !current.contains("requires") || !prior.at("requires").is_array() || !CompleteValue(prior.at("requires"))
      || prior.at("requires") != current.at("requires"))
    return {};
  if (old.category != next.category && !RefinerySuffix(old.category, next.category, prior.at("requires")))
    return {};
  auto price = ComparePrice(prior, current, q);
  if (!price || !prior.contains("rewards") || !current.contains("rewards"))
    return {};
  LevelChange result{next, from, to, maximum, price->resource, price->previous, price->current};

  // Match identities, levels, ordering and random reward groups. A pool
  // without probabilities cannot support a total efficiency estimate.
  auto        rewards = prior.at("rewards");
  const auto& now     = current.at("rewards");
  if (!rewards.is_object() || !now.is_object() || !CompleteValue(rewards) || !CompleteValue(now)
      || !rewards.contains("static") || !rewards.contains("dynamic") || !rewards["static"].is_array()
      || !rewards["dynamic"].is_array() || rewards["static"].empty())
    return {};
  double low{}, high{};
  auto   match = [&](Json& x, const Json& y, bool fixed) {
    if (!x.is_array() || !y.is_array() || x.size() != y.size() || x.empty())
      return false;
    for (size_t i = 0; i < x.size(); ++i) {
      auto& line  = x[i];
      auto& other = y[i];
      if (!line.is_object() || !other.is_object() || line.value("id", "").empty() || line.value("type", "").empty()
          || !line.contains("quantity") || !other.contains("quantity") || !line["quantity"].is_number_integer()
          || !other["quantity"].is_number_integer())
        return false;
      auto before = line["quantity"].get<int64_t>(), after = other["quantity"].get<int64_t>();
      if (before <= 0 || after <= 0)
        return false;
      if (fixed) {
        const auto rate = 100.0 * (double(after) / before * result.previous / result.current - 1);
        low             = i ? std::min(low, rate) : rate;
        high            = i ? std::max(high, rate) : rate;
      }
      line["quantity"] = after;
    }
    return x == y;
  };
  if (!now.contains("static") || !now.contains("dynamic") || !match(rewards["static"], now["static"], true)
      || !now["dynamic"].is_array() || rewards["dynamic"].size() != now["dynamic"].size())
    return {};
  for (size_t i = 0; i < rewards["dynamic"].size(); ++i)
    if (!match(rewards["dynamic"][i], now["dynamic"][i], false))
      return {};
  if (rewards != now)
    return {};
  result.returns = !rewards["dynamic"].empty() ? "Random rewards · Return per unit unknown"
                   : low == high               ? fmt::format("Reward per unit spent  {:+.1f}%", low)
                                               : fmt::format("Rewards per unit spent  {:+.1f}% to {:+.1f}%", low, high);
  return result;
}

// Some refinery exchange upgrades drop the grade after the Mark. Keep
// the Mark and every other word, including any numbers in the item name.
inline std::string ExchangeName(std::string_view name)
{
  if (!name.starts_with("[Mark ") || !name.ends_with(" Exchange"))
    return {};
  auto end = name.find("] ");
  if (end == name.npos || end <= 6)
    return {};
  auto body = name.substr(end + 2);
  if (body.size() > 3 && body[0] == 'G' && body[1] >= '1' && body[1] <= '9' && body[2] == ' ')
    body.remove_prefix(3);
  return body.size() > 9 ? std::string(name.substr(0, end + 2)) + std::string(body) : std::string{};
}

inline bool DroppedGrade(const Label& old, const Label& next)
{
  return !old.category.empty() && old.category == next.category && old.name != next.name && !next.name.empty()
         && ExchangeName(old.name) == next.name && ExchangeName(next.name) == next.name;
}

// A level or exchange change needs one current target in the same store.
// The family key is only a shortlist. Verify both sets of terms below.
inline void AddLevelChanges(Items& items, const Json& doc)
{
  if (!doc.contains("loaded") || !doc["loaded"].is_object() || doc.value("client", "").empty())
    return;
  using Family        = std::pair<std::string_view, std::string>;
  const bool refinery = doc.value("store", "") == Refinery;
  auto       family   = [refinery](const Json& r) -> Family {
    if (!r.contains("name") || !r["name"].is_string() || !r.contains("category") || !r["category"].is_string())
      return {};
    const auto& name     = r["name"].get_ref<const std::string&>();
    const auto& category = r["category"].get_ref<const std::string&>();
    auto        level    = ParseLevel(name);
    if (!level.name.empty())
      return {LevelCategory(category), std::string(level.name)};
    return refinery ? Family{category, ExchangeName(name)} : Family{};
  };
  std::map<Family, std::string> current;
  for (auto& [key, row] : doc.at("loaded").items()) {
    auto group = family(row);
    if (group.second.empty())
      continue;
    auto [it, unique] = current.emplace(group, key);
    if (!unique)
      it->second.clear();
  }
  for (auto& [key, t] : doc.at("tracked").items()) {
    int64_t id{}, target{};
    auto    q = t.value("confirmed", 0u);
    if (!q || !Number(key, id) || items.contains(id) || t.value("removed", false) || t.value("live", 0u)
        || t.value("quantity", 0u) != q || (t.value("saved", 0u) && t.at("saved") != q)
        || doc.at("loaded").contains(key))
      continue;
    auto* old = Entry(doc, "offers", key);
    if (!old || !old->value("absent", false) || !CompleteTerms(*old)
        || old->value("client", "") != doc.value("client", "") || old->value("name", "") != t.value("name", "")
        || old->value("category", "") != t.value("category", ""))
      continue;
    auto match = current.find(family(*old));
    if (match == current.end() || !Number(match->second, target) || target == id)
      continue;
    auto* next = Entry(doc, "offers", match->second);
    if (!next || !CompleteTerms(*next) || next->value("absent", false)
        || next->value("client", "") != doc.value("client", "") || next->value("bulk_eligible", Json(nullptr)) != true
        || next->value("selected", 0u) || next->value("saved", 0u)
        || next->value("availability", "") == "Quantity unavailable" || next->value("type", "") != "virtual"
        || old->value("type", "") != next->value("type", "") || doc.at("tracked").contains(match->second))
      continue;
    const auto& live = doc.at("loaded").at(match->second);
    if (live.value("name", "") != next->value("name", "") || live.value("category", "") != next->value("category", "")
        || live.value("bulk_eligible", Json(nullptr)) != true)
      continue;
    const auto was = old->value("standing", Json(nullptr)), now = next->value("standing", Json(nullptr));
    if (was != now && !(was.is_null() && now == 0 && old->at("category") != next->at("category")))
      continue;
    Item item{id, {old->at("name"), old->at("category")}, q};
    Label label{next->at("name"), next->at("category")};
    if (refinery && DroppedGrade(item.label, label)) {
      if (old->value("bulk_eligible", Json(nullptr)) != true || t.value("observed_only", false))
        continue;
      item.upgrade = CompareUpgrade(old->at("details"), next->at("details"), q);
      if (!item.upgrade)
        continue;
      item.renamed_exchange = label;
      item.confirmed_client = doc.at("client").get<std::string>();
      const auto& price     = item.upgrade->price;
      item.delta.cost       = {"Cost", Amount(price.previous), Amount(price.current), price.resource, true};
    } else {
      item.level = CompareLevel(item.label, label, q, old->at("details"), next->at("details"));
      if (!item.level)
        continue;
    }
    item.possible_offer = target;
    item.replacement    = true;
    item.warning        = TileCaption(item);
    item.prior_terms    = old->at("details");
    item.terms          = next->at("details");
    items.emplace(id, std::move(item));
  }
}

// A deliberate removal that came back or an unexpected quantity can
// be corrected in the native editor. Never rewrite either on observation.
inline void AddSelectionDifferences(Items& items, const Json& doc)
{
  if (!doc.value("complete", false))
    return;
  for (const auto& [key, row] : doc.at("tracked").items()) {
    int64_t id{};
    auto    selected = row.value("live", 0u), wanted = row.value("confirmed", 0u);
    if (!Number(key, id) || items.contains(id) || !selected || row.value("saved", 0u) != selected
        || (!row.value("removed", false) && (!wanted || selected == wanted)))
      continue;
    const auto* offer = Entry(doc, "loaded", key);
    if (!offer || offer->value("name", "").empty() || offer->value("category", "").empty())
      continue;
    Item notice{id, {offer->at("name"), offer->at("category")}, selected};
    notice.warning  = row.value("removed", false) ? fmt::format("Back on your list  ·  ×{}", selected)
                                                  : fmt::format("Remembered ×{}  ·  Selected ×{}", wanted, selected);
    notice.guidance = "Edit your bulk selection in the store, then Confirm.";
    items.emplace(id, std::move(notice));
  }
}

// A different tier can reuse the same ID and price. A passive capture must not accept new terms.
inline bool ChangedOffer(const Json& prior, const std::string& key, const Json& row, uint32_t q, bool refinery)
{
  auto* old = Entry(prior, "offers", key);
  if (!old)
    return false;
  if (!CompleteTerms(*old) || !CompleteTerms(row) || old->value("name", "") != row.value("name", ""))
    return true;
  const auto& previous = old->at("details");
  const auto& now      = row.at("details");
  if (Quote(previous, q) != Quote(now, q) || previous.at("rewards") != now.at("rewards")
      || previous.contains("requires") != now.contains("requires"))
    return true;
  auto a = old->value("category", ""), b = row.value("category", "");
  if (!now.contains("requires"))
    return a != b;
  const auto& rules = now.at("requires");
  return rules != previous.at("requires") || !rules.is_array() || !CompleteValue(rules)
         || (a != b && !(refinery && (RefinerySuffix(a, b, rules) || RefinerySuffix(b, a, rules))));
}

// Some upgrades and alternating versions keep the same name. Require the observed one-for-one swap
// as well as a confirmed choice and a unique, still eligible store listing.
inline bool UniqueCandidate(const Json& doc, const Json& tracked, const Json& candidate, const std::string& target,
                            const Item& item)
{
  const auto* live   = Entry(doc, "loaded", target);
  const auto  client = doc.value("client", "");
  if (!live || tracked.value("confirmed", 0u) != item.quantity || tracked.value("name", "") != item.label.name
      || tracked.value("category", "") != item.label.category || client.empty()
      || candidate.value("client", "") != client || candidate.value("type", "") != "virtual"
      || live->value("bulk_eligible", Json(nullptr)) != true || live->value("name", "") != item.label.name
      || live->value("category", "") != item.label.category)
    return false;
  for (const auto& [key, row] : doc.at("loaded").items())
    if (key != target && row.is_object() && row.value("name", "") == item.label.name
        && row.value("category", "") == item.label.category)
      return false;
  return true;
}

inline Items Assess(Json& doc, const Json& prior, const Json& matches)
{
  Items results;
  if (doc.at("complete") != true)
    return results;
  const bool known = SameCapture(prior, doc), matched = SameCapture(matches, doc);
  for (auto& [key, t] : doc.at("tracked").items()) {
    int64_t id{};
    const bool off = t.value("removed", false);
    if (!Number(key, id) || t.value("observed_only", false) || (off && !t.value("watch_terms", false)))
      continue;
    const auto q = t.value("quantity", 0u);
    if (!q)
      continue;
    auto     saved = t.value("saved", 0u), live = t.value("live", 0u);
    // The game can drop the choice *after* a changed offer became visible, even during a subsequent save.
    // Keep the exclusion through selected and pending states until retirement or a new confirmed quantity.
    if (!off && known) {
      auto* current  = Entry(doc, "offers", key);
      auto* priorRow = Entry(prior, "tracked", key);
      const auto approved = t.value("confirmed", 0u);
      const bool revised = approved && approved == live && live == saved && priorRow && priorRow->value("confirmed", 0u)
                           && approved != priorRow->value("confirmed", 0u);
      // A loading sample has no current terms. Compare its last verified
      // baseline on the next complete read without recording a false change.
      if (!revised
          && ((priorRow && priorRow->value("review_individually", false))
              || (current && !current->contains("last_verified")
                  && ChangedOffer(prior, key, *current, q, doc.value("store", "") == Refinery))))
        t["review_individually"] = true;
    }
    if (off && (saved || live))
      continue; // A returned selection belongs in Changes.
    if (!off && !saved && !live && t.contains("confirmed") && t.at("confirmed") != q)
      continue; // AddUnresolved uses the saved quantity and never offers a restore.
    uint32_t verified = saved;
    if (!verified && known)
      verified = PreviousQuantity(prior, key);
    if (!verified && matched)
      verified = PreviousQuantity(matches, key);
    if (verified == q)
      t["verified_quantity"] = verified;
    auto* row = Entry(doc, "offers", key);
    if (!row)
      continue;
    // A verified loss of bulk or quantity support can be dismissed even if
    // prices or rewards failed to load. Never offer recovery on that evidence.
    if (!off && !live && !saved && t.value("confirmed", 0u) == q && !row->value("absent", false)
        && doc.at("loaded").contains(key)) {
      const auto eligible = row->value("bulk_eligible", Json(nullptr));
      if (eligible == false || (eligible == true && row->value("availability", "") == "Quantity unavailable")) {
        Item blocked{id, {row->value("name", ""), row->value("category", "")}, q, true};
        if (!blocked.label.name.empty() && !blocked.label.category.empty()) {
          blocked.unsupported      = true;
          blocked.confirmed_client = doc.at("client").get<std::string>();
          blocked.reason           = eligible == false ? "Unavailable in bulk right now" : "Quantity no longer offered";
          results.emplace(id, std::move(blocked));
        }
        continue;
      }
    }
    if (!row->contains("details"))
      continue;
    if (row->value("absent", false)) {
      // The observed transition is evidence for a single decision, never a batch restore.
      if (off || !row->contains("possible_id") || !row->at("possible_id").is_string()
          || row->at("client") != doc.at("client"))
        continue;
      auto  altKey    = row->at("possible_id").get<std::string>();
      auto* candidate = Entry(doc, "offers", altKey);
      if (!candidate || !doc.at("loaded").contains(altKey) || candidate->value("selected", 0u)
          || !candidate->contains("details") || candidate->at("name") != row->at("name")
          || candidate->at("category") != row->at("category") || candidate->at("type") != row->at("type")
          || candidate->at("standing") != row->at("standing"))
        continue;
      // A previously chosen or explicitly excluded version owns its own tile and quantity.
      const auto* other = Entry(doc, "tracked", altKey);
      if (other
          && (other->value("confirmed", 0u) || other->value("removed", false) || other->value("saved", 0u)
              || other->value("live", 0u)))
        continue;
      Item notice{id, {row->value("name", ""), row->value("category", "")}, q};
      if (!Number(altKey, notice.possible_offer) || notice.possible_offer <= 0 || notice.possible_offer == id)
        continue;
      const auto& past  = row->at("details");
      const auto& now   = candidate->at("details");
      notice.warning    = Warning(past, now, q, false);
      notice.delta      = CompareTerms(past, now, q, false);
      if (!live && (!saved || saved == q) && (saved == q || t.value("confirmed", 0u) == q)
          && !doc.at("loaded").contains(key) && !candidate->value("absent", false) && !candidate->value("saved", 0u)
          && candidate->contains("bulk_eligible") && candidate->at("bulk_eligible") == true && CompleteTerms(*candidate)
          && CompleteTerms(*row) && candidate->value("availability", "") != "Quantity unavailable"
          && !notice.label.category.empty() && !notice.label.name.empty()) {
        notice.replacement = CompatibleTerms(past, now, q);
        if (!notice.replacement && !other && UniqueCandidate(doc, t, *candidate, altKey, notice)) {
          notice.upgrade = CompareUpgrade(past, now, q);
          if (notice.upgrade) {
            notice.replacement      = true;
          } else if (row->value("bulk_eligible", Json(nullptr)) == true) {
            if (auto reward = VariantReward(past, now, q)) {
              notice.variant      = true;
              notice.delta.reward = std::move(*reward);
            }
          }
          if (notice.CrossOffer())
            notice.confirmed_client = doc.at("client").get<std::string>();
        }
        if (notice.CrossOffer()) {
          notice.terms       = now;
          notice.prior_terms = past;
          if (notice.warning.empty())
            notice.warning = "Same price and rewards";
        }
      }
      if (notice.warning.empty())
        continue;
      notice.price  = "Possible match  ·  " + Price(Quote(candidate->at("details"), q), q);
      notice.signature = NoticeVersion(doc, key, altKey, q, row->at("details"), candidate->at("details"));
      if (notice.upgrade) {
        const auto& price = notice.upgrade->price;
        notice.delta.cost = {"Cost", Amount(price.previous), Amount(price.current), price.resource, true};
      }
      if (!notice.CrossOffer())
        notice.reason = "Original offer unavailable. Verify this possible match in store.";
      results.emplace(id, std::move(notice));
      continue;
    }
    if (!doc.at("loaded").contains(key))
      continue;
    auto& current = row->at("details");
    if (!current.is_object())
      continue;
    auto price = Quote(current, q);
    Item item{id, {row->value("name", ""), row->value("category", "")}, q, !off && !live && !saved};
    item.off      = off;
    item.selected = live == q && saved == q;
    if (item.label.name.empty() || item.label.category.empty())
      continue;
    if (row->contains("previous_details"))
      item.warning = Warning(row->at("previous_details"), current, q, false);
    if (!item.warning.empty()) {
      item.signature = NoticeVersion(doc, key, key, q, row->at("previous_details"), current);
      item.delta     = CompareTerms(row->at("previous_details"), current, q, false);
    }
    // Returning IDs can regain their original rewards. Compare with the
    // actual intervening version even when same-ID terms never changed.
    const Json* source = &prior;
    const Json* alt = known ? Alternative(prior, key, *row, doc.at("loaded")) : nullptr;
    if (!alt && matched) {
      source = &matches;
      alt = Alternative(matches, key, *row, doc.at("loaded"));
    }
    if (alt && !Entry(doc, "tracked", source->at("offers").at(key).at("possible_id").get<std::string>())) {
      auto note = Warning(alt->at("details"), current, q, true);
      if (!note.empty() && item.warning.empty()) {
        item.warning = std::move(note);
        item.delta     = CompareTerms(alt->at("details"), current, q, true);
        item.signature = NoticeVersion(doc, source->at("offers").at(key).at("possible_id").get<std::string>(), key, q,
                                       alt->at("details"), current);
      }
    }
    if (!item.missing && item.warning.empty())
      continue;
    item.price = Price(price, q);
    if (item.selected || item.off)
      item.terms = current;
    if (item.missing) {
      item.changed_offer = t.value("review_individually", false);
      // A missing price history is not evidence of an unchanged price. Carry proof
      // across repeated scans only while this same offer and quantity still match.
      const auto* old = known ? Entry(prior, "offers", key) : nullptr;
      const auto* savedRow = known ? Entry(prior, "tracked", key) : nullptr;
      if (old && savedRow && !old->value("absent", false) && !item.changed_offer
          && savedRow->value("quantity", 0u) == q && !savedRow->value("removed", false)
          && (savedRow->value("saved", 0u) == q || savedRow->value("same_terms", false))
          && CompleteTerms(*old) && CompleteTerms(*row) && current.contains("requires")
          && price.is_array() && !ChangedOffer(prior, key, *row, q, doc.value("store", "") == Refinery)) {
        item.same_terms = true;
        t["same_terms"] = true;
      }
      // Use only the current in-memory capture for the confirmation record.
      // Old diagnostics must not turn a conflicting observation into intent.
      const bool confirmed = t.value("confirmed", 0u) == q;
      if (confirmed)
        item.confirmed_client = doc.at("client").get<std::string>();
      const bool proven = t.contains("confirmed") ? confirmed : (verified == q || row->value("backup", 0u) == q);
      item.recoverable  = proven && row->at("bulk_eligible") == true && price.is_array()
                          && row->value("availability", "") != "Quantity unavailable"
                          && row->value("availability", "") != "Loading";
      if (item.recoverable) {
        item.terms = current;
        if (row->contains("previous_details"))
          item.prior_terms = row->at("previous_details");
      } else
        item.reason = proven ? "Check availability and quantity in store" : "No verified save on this client";
    }
    results.emplace(id, std::move(item));
  }
  AddLevelChanges(results, doc);
  // Competing saved IDs must never adopt the same replacement.
  std::map<int64_t, size_t> targets;
  for (const auto& [id, i] : results)
    ++targets[Tile(i)];
  std::erase_if(results, [&](const auto& pair) {
    return (pair.second.level || pair.second.renamed_exchange) && targets[Tile(pair.second)] != 1;
  });
  for (auto& [id, i] : results)
    if (i.CrossOffer() && targets[Tile(i)] != 1)
      i.variant = i.replacement = false;
  return results;
}

// A known version has its own missing row. Keep that row for manual review if
// we cannot prove the reverse of the player's exact two-offer comparison.
inline Items Rotations(const Items& items, const Json& doc, auto checksum)
{
  Items rotations;
  if (items.empty() || !doc.value("complete", false) || !doc.contains("matches"))
    return rotations;
  for (const auto& match : doc.at("matches")) {
    const auto  from = match.value("missing", int64_t{});
    const auto  key  = std::to_string(from);
    const auto* past = Entry(doc, "offers", key);
    if (from <= 0 || !past || !match.contains("candidates"))
      continue;
    const auto target = SameTabCandidate(doc, match, *past);
    int64_t    to{};
    if (!Number(target, to))
      continue;
    const auto* row = OfferFor(items, to, to);
    if (!row || !Original(*row) || row->confirmed_client.empty() || row->changed_offer || !row->warning.empty())
      continue;
    const auto* now = Entry(doc, "offers", target);
    const auto* old = Entry(doc, "tracked", key);
    if (!old || old->value("removed", false) || old->value("live", 0u) || !now || !past->value("absent", false)
        || Entry(doc, "loaded", key) || past->value("client", "") != row->confirmed_client
        || past->value("type", "") != "virtual" || past->value("bulk_eligible", Json(nullptr)) != true
        || past->value("name", "") != row->label.name || past->value("category", "") != row->label.category
        || !past->contains("standing") || past->at("standing") != now->value("standing", Json(nullptr))
        || !CompleteTerms(*past) || !CompleteTerms(*now) || !UniqueCandidate(doc, *old, *now, target, *row))
      continue;
    const auto& previous = past->at("details");
    if (!VariantReward(previous, row->terms, row->quantity))
      continue;
    Item swap{from, row->label, row->quantity};
    swap.possible_offer   = to;
    swap.variant          = true;
    swap.confirmed_client = row->confirmed_client;
    swap.prior_terms      = previous;
    swap.terms            = row->terms;
    swap.return_receipt   = checksum(NoticeVersion(doc, target, key, row->quantity, row->terms, previous));
    swap.signature        = checksum(NoticeVersion(doc, key, target, row->quantity, previous, row->terms));
    const auto& current   = doc.at("tracked").at(target);
    if (ValidNotice(swap.signature) && ValidNotice(swap.return_receipt)
        && (old->value("acknowledged", "") == swap.return_receipt
            || current.value("acknowledged", "") == swap.signature))
      rotations.emplace(from, std::move(swap));
  }
  return rotations;
}
} // namespace bulk_copy::review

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

// Review rows own plain data. Only an individually verified replacement can change IDs.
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
  bool    Individual() const
  { return replacement || (missing && recoverable && !possible_offer); }
};
using Items = std::map<int64_t, Item>;
inline int64_t Tile(const Item& item)
{ return item.possible_offer ? item.possible_offer : item.id; }

inline bool FocusOffer(Items& items, Items& other, int64_t saved, int64_t offer)
{
  auto it = items.find(saved);
  if (!other.empty() || it == items.end() || it->second.id != saved || Tile(it->second) != offer)
    return false;
  other.swap(items);
  items.insert(other.extract(saved));
  return true;
}

inline std::string_view TileCaption(const Item& item)
{
  if (item.replacement)
    return "Review replacement";
  if (item.missing)
    return "Missing choice";
  return item.delta.rewards_changed ? "Rewards changed" : "Price changed";
}

// Store-wide, independent of the diagnostic drawer's search and category.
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

  static bool Show(const Item& item, bool settled)
  { return item.missing ? settled && item.recoverable : !item.warning.empty(); }

  static Indicators From(const Items& items, bool settled)
  {
    Indicators result;
    for (const auto& [id, item] : items) {
      if (!Show(item, settled))
        continue;
      auto category = NameKey(item.label.category);
      if (category.empty() || item.id != id || Tile(item) <= 0)
        continue;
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
enum class Decision { Restore, LeaveOff };
using Draft = std::map<int64_t, Decision>;

// A forced save can reset the game's initial-load flag. Only a post-save
// readback with the exact expected ID/quantity map may ignore that flag.
inline bool MatchesSelection(bool loaded, const Choices& live, const Choices& saved, const Choices* expected = nullptr)
{ return live == saved && (expected ? live == *expected : loaded); }

// Never silently skip a disabled or warning-only row in a page-wide action.
inline Draft VisibleRestores(const std::vector<const Item*>& rows, size_t first, size_t end)
{
  Draft choices;
  if (first >= end || end > rows.size())
    return {};
  for (auto i = first; i < end; ++i) {
    auto& item = *rows[i];
    if (!item.missing || !item.recoverable || item.possible_offer)
      return {};
    choices.emplace(item.id, Decision::Restore);
  }
  return choices;
}

struct Plan {
  Choices restore;
  Ids     leave;
};
inline std::optional<Plan> Decide(const Items& items, const Draft& choices, const History& history, const Choices& live)
{
  if (choices.empty())
    return {};
  Plan out;
  for (auto [id, decision] : choices) {
    auto item = items.find(id);
    auto h    = history.find(id);
    if (item == items.end() || item->second.id != id || item->second.possible_offer || !item->second.missing
        || live.contains(id) || h == history.end() || h->second.removed || h->second.present || !h->second.last
        || h->second.last != item->second.quantity || h->second.label != item->second.label)
      return {};
    if (decision == Decision::LeaveOff)
      out.leave.insert(id);
    else if (item->second.recoverable
             && (item->second.confirmed_client.empty()
                 || (h->second.Remembered(item->second.confirmed_client) && h->second.confirmed == item->second.quantity
                     && !h->second.review_required)))
      out.restore.emplace(id, item->second.quantity);
    else
      return {};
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

// Price identity and non-fixed rewards must match exactly. Require the same
// fixed reward identities in the same order and no smaller quantity.
inline bool CompatibleTerms(const Json& before, const Json& now, uint32_t q)
{
  auto price = Quote(before, q);
  if (!price.is_array() || !CompleteValue(price) || price != Quote(now, q) || !before.contains("requires")
      || !before.at("requires").is_array() || !CompleteValue(before.at("requires")) || !now.contains("requires")
      || before.at("requires") != now.at("requires") || !before.contains("rewards") || !now.contains("rewards"))
    return false;
  auto a = before.at("rewards"), b = now.at("rewards");
  if (!a.is_object() || !b.is_object() || !CompleteValue(a) || !CompleteValue(b) || !a.contains("static")
      || !b.contains("static") || !a["static"].is_array() || a["static"].empty() || !b["static"].is_array()
      || a["static"].size() != b["static"].size())
    return false;
  for (size_t i = 0; i < a["static"].size(); ++i) {
    auto& x = a["static"][i];
    auto& y = b["static"][i];
    if (!x.is_object() || !y.is_object() || !x["type"].is_string() || !x["id"].is_string() || x["type"] == ""
        || x["id"] == "" || !x["quantity"].is_number_integer() || !y["quantity"].is_number_integer()
        || x["quantity"] <= 0 || y["quantity"] < x["quantity"])
      return false;
    x["quantity"] = y["quantity"];
  }
  return a == b;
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

inline Items Assess(Json& doc, const Json& prior, const Json& matches)
{
  Items results;
  if (doc.at("complete") != true)
    return results;
  const bool known = SameCapture(prior, doc), matched = SameCapture(matches, doc);
  for (auto& [key, t] : doc.at("tracked").items()) {
    int64_t id{};
    const bool off = t.value("removed", false);
    if (!Number(key, id) || (off && !t.value("watch_terms", false)))
      continue;
    const auto q = t.value("quantity", 0u);
    if (!q)
      continue;
    auto     saved = t.value("saved", 0u), live = t.value("live", 0u);
    if (off && (saved || live))
      continue; // A returned selection belongs in Changes.
    uint32_t verified = saved;
    if (!verified && known)
      verified = PreviousQuantity(prior, key);
    if (!verified && matched)
      verified = PreviousQuantity(matches, key);
    if (verified == q)
      t["verified_quantity"] = verified;
    auto* row = Entry(doc, "offers", key);
    if (!row || !row->contains("details"))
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
      Item notice{id, {row->value("name", ""), row->value("category", "")}, q};
      if (!Number(altKey, notice.possible_offer) || notice.possible_offer <= 0 || notice.possible_offer == id)
        continue;
      const auto& past  = row->at("details");
      const auto& now   = candidate->at("details");
      notice.warning    = Warning(past, now, q, false);
      const auto* other = Entry(doc, "tracked", altKey);
      if (!live && (!saved || saved == q) && (saved == q || t.value("confirmed", 0u) == q)
          && !doc.at("loaded").contains(key) && !candidate->value("absent", false) && !candidate->value("saved", 0u)
          && (!other
              || (!other->value("removed", false) && !other->value("saved", 0u) && !other->value("live", 0u)
                  && !other->value("confirmed", 0u)))
          && candidate->contains("bulk_eligible") && candidate->at("bulk_eligible") == true && CompleteTerms(*candidate)
          && CompleteTerms(*row) && candidate->value("availability", "") != "Quantity unavailable"
          && !notice.label.category.empty() && !notice.label.name.empty() && CompatibleTerms(past, now, q)) {
        notice.replacement = true;
        notice.terms       = now;
        notice.prior_terms = past;
        if (notice.warning.empty())
          notice.warning = "Same price and rewards";
      }
      if (notice.warning.empty())
        continue;
      notice.price  = "Possible match  ·  " + Price(Quote(candidate->at("details"), q), q);
      notice.signature = NoticeVersion(doc, key, altKey, q, row->at("details"), candidate->at("details"));
      notice.delta     = CompareTerms(row->at("details"), candidate->at("details"), q, false);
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
    if (alt) {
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
  // Competing saved IDs must never adopt the same replacement.
  std::map<int64_t, size_t> targets;
  for (const auto& [id, i] : results)
    ++targets[Tile(i)];
  for (auto& [id, i] : results)
    if (i.replacement && targets[Tile(i)] != 1)
      i.replacement = false;
  return results;
}
} // namespace bulk_copy::review

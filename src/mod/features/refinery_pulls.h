#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace refinery_pulls
{
// A pull buys the entire selected tier once. The game prices each tier separately.
struct Price {
  int64_t  resource;
  uint64_t amount;
};

struct Balance {
  int64_t resource;
  int64_t amount;
};

// Don't pick an arbitrary offer when the selected quantity occurs twice.
inline std::optional<int32_t> Tier(uint32_t quantity, int32_t length, auto read_quantity)
{
  if (!quantity)
    return {};
  std::optional<int32_t> match;
  for (int32_t i = 0; i < length; ++i) {
    auto q = read_quantity(i);
    if (!q)
      return {};
    if (*q == quantity) {
      if (match)
        return {};
      match = i;
    }
  }
  return match;
}

// Match the selected tier before using the game's current cost and owned amounts.
// Never turn an unknown price, a different resource or a failed read into "0 PULLS".
inline std::optional<int64_t> Count(Price listed, Balance cost, Balance owned)
{
  if (listed.resource <= 0 || listed.resource != cost.resource || cost.resource != owned.resource || cost.amount <= 0
      || listed.amount != static_cast<uint64_t>(cost.amount) || owned.amount < 0)
    return {};
  return owned.amount / cost.amount;
}

inline std::string Label(int64_t count)
{ return std::to_string(count) + (count == 1 ? " PULL" : " PULLS"); }

// A saved set includes all the selected tiers that draw on one resource in
// the current tab. Only the game's first batch contributes to this click.
struct Offer {
  int64_t     id;
  int64_t     cost;
  bool        next;
  std::string name;
  bool        operator==(const Offer&) const = default;
};

struct Material {
  int64_t            stock{}, per_set{}, spend{};
  std::string        name;
  std::vector<Offer> offers;

  bool    operator==(const Material&) const = default;
  int64_t Sets() const
  { return stock / per_set; }
  int64_t After() const
  { return stock - spend; }
  int64_t SetsAfter() const
  { return After() / per_set; }
};

using Shared = std::map<int64_t, Material>;

// Never show a subtotal as a complete set. Require one observation of each
// selection and exact agreement with the game's next-batch quantities.
class Selection
{
  std::set<int64_t> seen_;
  int32_t           ready_{};
  Shared            materials_;

public:
  bool Add(int64_t id, uint32_t quantity, uint32_t next, Price price, Balance owned)
  {
    if (id <= 0 || !quantity || (next && next != quantity) || !seen_.insert(id).second)
      return false;
    if (next)
      ++ready_;
    if (!price.amount)
      return true; // Verified zero-cost tier, e.g. free converter.
    if (price.resource <= 0 || price.resource != owned.resource || owned.amount < 0 || price.amount > INT64_MAX)
      return false;
    auto& m = materials_[price.resource];
    if (m.offers.empty())
      m.stock = owned.amount;
    const auto amount = static_cast<int64_t>(price.amount);
    if (m.stock != owned.amount || amount > INT64_MAX - m.per_set || (next && amount > m.stock - m.spend))
      return false;
    m.per_set += amount;
    if (next)
      m.spend += amount;
    m.offers.push_back({id, amount, next != 0, {}});
    return true;
  }

  Shared Finish(int32_t selected, int32_t batch) &&
  {
    if (selected < 2 || seen_.size() != static_cast<size_t>(selected) || batch != ready_)
      return {};
    std::erase_if(materials_, [](const auto& entry) { return entry.second.offers.size() < 2; });
    return std::move(materials_);
  }
};

inline std::string SetsLabel(int64_t n)
{ return std::to_string(n) + (n == 1 ? " full set" : " full sets"); }

// Use exact abbreviations only. A rounded balance can change a pull count.
inline std::string Amount(int64_t n)
{
  constexpr std::string_view units  = "KMBT";
  auto                       digits = std::to_string(n);
  if (n < 1000)
    return digits;
  const auto unit  = std::min(units.size(), (digits.size() - 1) / 3);
  const auto point = digits.size() - unit * 3;
  const auto end   = digits.find_last_not_of('0') + 1;
  if (end > point + 2)
    return digits;
  auto value = digits.substr(0, point);
  if (end > point)
    value += "." + digits.substr(point, end - point);
  return value + units[unit - 1];
}

inline std::string Stock(int64_t n)
{
  auto digits = std::to_string(n);
  for (auto i = digits.size(); i > 3; i -= 3)
    digits.insert(i - 3, 1, ',');
  return digits;
}

// All distances are in the selection header's local units. Measure to the
// right of the last native control, including disabled Claim and Confirm.
struct FactionBar {
  float                  width{}, bottom{};
  static constexpr float gap = 12;

  static FactionBar Fit(float available, float height, float free_right)
  {
    const float beside = std::min(available * .5f, free_right) - 2 * gap;
    if (beside >= 330)
      return {std::min(704.f, beside), 6};
    // Unknown bounds or a narrow footer. Details open upwards from here.
    return {std::min(704.f, available - 2 * gap), std::max(64.f, height + 4)};
  }
};

// Keep the visible resources in a stable order as cooldowns expire. On a
// narrow footer or a tab with more resources, page just the material bar.
struct BarPage {
  size_t                 first, count, pages;
  float                  cell;
  static constexpr float pager = 76;

  static BarPage For(float width, size_t total, size_t page)
  {
    if (!total || !(width >= 330))
      return {};
    const size_t columns = width >= 600 + (total > 2 ? pager : 0) ? 2 : 1;
    const size_t pages   = 1 + (total - 1) / columns;
    const auto   first   = (page % pages) * columns;
    const auto   count   = std::min(columns, total - first);
    const auto   cell    = (width - 2 - (pages > 1 ? pager : 0)) / static_cast<float>(count);
    return {first, count, pages, cell};
  }
};

// One dropdown at a time. Selections are resource IDs, never screen positions.
struct Expansion {
  int64_t resource{};
  size_t  page{};

  void Toggle(int64_t id)
  { resource = id == resource ? 0 : id; }
  void Advance(size_t pages)
  {
    resource = 0;
    page     = pages ? (page + 1) % pages : 0;
  }
};

inline std::string Breakdown(const Material& m)
{
  std::string body = "<b><color=#A6E4FF>" + m.name + "</color></b>  ·  " + Stock(m.stock) + " in stock  ·  "
                     + Stock(m.per_set) + " per set";
  if (m.spend)
    body += "\n<b>Cost now " + Stock(m.spend) + "</b>  ·  After claim " + Stock(m.After()) + " ("
            + SetsLabel(m.SetsAfter()) + ")";
  else
    body += "\nNone ready";

  size_t column = 0;
  for (const auto& offer : m.offers)
    column = std::max(column, Amount(offer.cost).size());

  const bool partial = m.spend && m.spend < m.per_set;
  for (bool next : {true, false}) {
    if (partial)
      body += next ? "\n<b>This claim</b>" : "\n<b>Other selected offers</b>";
    for (const auto& offer : m.offers) {
      if (offer.next != next)
        continue;
      const auto cost = Amount(offer.cost);
      body += "\n<mspace=0.62em>" + std::string(column - cost.size(), ' ') + cost + "</mspace>    " + offer.name;
    }
  }
  return body;
}

// At 20 point type, reserve at least one line per explicit row even if TMP
// still reports a single line on first open. Keep extra height for wrapping.
inline float BreakdownHeight(std::string_view body, float preferred)
{
  const float rows = 1.f + static_cast<float>(std::count(body.begin(), body.end(), '\n'));
  return std::max(rows * 25.f, preferred) + 24.f;
}

inline constexpr std::string_view kChestAtlas = "STFC_PULLS_CHEST";

// Leave four units clear on either side of the 148-unit Faction Store strip.
inline bool FitsFactionStrip(float width)
{ return width > 0 && width <= 140; }

// A tab switch can make the visible faction's lookup return zero for a
// still-bound outgoing card. Only consult that offer's own committed selection
// for a missing display quantity. A preview of zero is a real deselection.
inline uint32_t DisplayQuantity(uint32_t quantity, bool faction, bool editing, auto read_offer)
{ return quantity || !faction || editing ? quantity : read_offer(); }

// The outer callback owns the caption until the game finishes localizing it.
// Other cards can nest independently. A new bind or release on the same
// widget retires the previous owner, even inside a standalone setter.
template <typename Widget> struct QuantityBind {
  static inline thread_local QuantityBind* current{};
  Widget*                                  widget;
  std::optional<uint32_t>                  quantity;
  bool                                     dirty{};
  QuantityBind*                            parent;

  explicit QuantityBind(Widget* owner)
      : widget(owner)
      , parent(current)
  {
    Release(owner);
    current = this;
  }
  ~QuantityBind()
  { current = parent; }
  QuantityBind(const QuantityBind&)            = delete;
  QuantityBind& operator=(const QuantityBind&) = delete;

  static QuantityBind* Find(Widget* owner)
  {
    for (auto* bind = current; bind; bind = bind->parent)
      if (bind->widget == owner)
        return bind;
    return nullptr;
  }
  static void Release(Widget* owner)
  {
    if (auto* bind = Find(owner))
      bind->widget = nullptr;
  }

  // A dirty callback during binding can be the only quantity signal.
  // Delay its live lookup until the game finishes localizing the card.
  static void Bind(Widget* owner, auto original, auto refresh, auto hide)
  {
    std::optional<uint32_t> setter;
    bool                    dirtyUpdate{};
    {
      QuantityBind bind(owner);
      original();
      if (!bind.widget)
        return;
      setter      = bind.quantity;
      dirtyUpdate = bind.dirty;
    }
    if (setter || dirtyUpdate)
      refresh(owner, setter);
    else
      hide(owner);
  }

  // Dirty callbacks may call the setter themselves. Keep the last explicit
  // quantity (including a zero preview), reading live only if none was set.
  static void Update(Widget* owner, std::optional<uint32_t> setter, auto original, auto refresh)
  {
    if (auto* active = Find(owner)) {
      if (setter)
        active->quantity = setter;
      else
        active->dirty = true;
      original();
      return;
    }
    {
      QuantityBind update(owner);
      update.quantity = setter;
      original();
      if (!update.widget)
        return;
      setter = update.quantity;
    }
    refresh(owner, setter);
  }
};

// Faction cards have about 148 canvas units for both counters. Keep the
// selected tier independent of the localized label and the reward amount.
inline std::string FactionStrip(uint32_t quantity, int64_t count)
{
  auto tier  = std::to_string(quantity);
  auto pulls = std::to_string(count);
  if (pulls.size() > 4) {
    auto compact = Amount(count);
    if (compact.size() < pulls.size())
      pulls = compact;
  }
  const auto  digits = tier.size() + pulls.size();
  std::string result = digits <= 5 ? "<size=20>" : "<size=16>";
  result += "<sprite=\"";
  result += kChestAtlas;
  result += "\" index=0 tint=0> " + tier + " | " + pulls;
  result += digits <= 5 ? " <size=15>" : " <size=13>";
  result += "<color=#B8EBFF>";
  result += count == 1 ? "PULL" : "PULLS";
  return result + "</color></size></size>";
}

// Only restore a label if it still contains our own rendering. A pooled card
// or a localization pass may have already replaced the text.
struct Strip {
  std::string native, rendered;
  std::string Update(std::string_view current, std::optional<int64_t> count, uint32_t faction_quantity = 0)
  {
    if (current != rendered)
      native = current;
    rendered = native;
    if (!native.empty() && count) {
      if (faction_quantity)
        rendered = FactionStrip(faction_quantity, *count);
      else
        rendered += "  |  " + Label(*count);
    }
    return rendered;
  }
};

// A mode change already runs the native quantity setter. Other store updates
// can change the balance or selection without rebinding the visible card.
constexpr bool NeedsRefresh(int32_t flags)
{
  constexpr int32_t resources = 64, selection_mode = 8192, selection_list = 16384;
  return !(flags & selection_mode) && (flags & (resources | selection_list));
}
} // namespace refinery_pulls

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

inline std::string Summary(const Material& m)
{ return SetsLabel(m.Sets()) + "  |  " + (m.spend ? "Cost now " + Amount(m.spend) : "None ready"); }

// Prefer a material in the next claim. Its neighbours can still be on cooldown.
inline auto Featured(const Shared& materials)
{
  auto ready = std::ranges::find_if(materials, [](const auto& pair) { return pair.second.spend > 0; });
  return ready == materials.end() ? materials.begin() : ready;
}

inline std::string DetailsLabel(size_t count, bool compact)
{
  if (count <= 1)
    return "DETAILS  >";
  return compact ? "+" + std::to_string(count - 1) + " MORE" : std::to_string(count) + " MATERIALS  >";
}

inline std::string Stock(int64_t n)
{
  auto digits = std::to_string(n);
  for (auto i = digits.size(); i > 3; i -= 3)
    digits.insert(i - 3, 1, ',');
  return digits;
}

inline std::string Breakdown(const Shared& materials)
{
  if (materials.empty())
    return {};
  const bool  any_ready = Featured(materials)->second.spend > 0;
  std::string body;
  if (!any_ready)
    body = "None ready. A full set includes each selected offer once.";

  // Keep the game's scrollable text viewport. Only the price column uses
  // fixed-width spacing, so long localized names can wrap naturally.
  size_t column = 0;
  for (const auto& [id, m] : materials)
    for (const auto& offer : m.offers)
      column = std::max(column, Amount(offer.cost).size());

  for (const auto& [id, m] : materials) {
    if (!body.empty())
      body += "\n\n";
    body += "<size=110%><b><color=#A6E4FF>" + m.name + "</color>  ·  " + SetsLabel(m.Sets()) + "</b></size>";
    body += "\n" + Stock(m.stock) + " in stock  ·  " + Stock(m.per_set) + " per set";
    if (any_ready && !m.spend)
      body += "  ·  None in this claim";

    const bool partial = m.spend && m.spend < m.per_set;
    for (bool next : {true, false}) {
      if (partial)
        body += next ? "\n<b>This claim</b>" : "\n<b>Other selected offers</b>";
      for (const auto& offer : m.offers) {
        if (offer.next != next)
          continue;
        auto cost = Amount(offer.cost);
        body += "\n<mspace=0.62em>" + std::string(column - cost.size(), ' ') + cost + "</mspace>    " + offer.name;
      }
    }
    if (m.spend)
      body += "\n<b>Cost now " + Stock(m.spend) + "</b>  ·  After claim " + Stock(m.After()) + " ("
              + SetsLabel(m.SetsAfter()) + ")";
  }
  return body;
}

// Only restore a label if it still contains our own rendering. A pooled card
// or a localization pass may have already replaced the text.
struct Strip {
  std::string native, rendered;
  std::string Update(std::string_view current, std::optional<int64_t> count)
  {
    if (current != rendered)
      native = current;
    rendered = native;
    if (!native.empty() && count)
      rendered += "  |  " + Label(*count);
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

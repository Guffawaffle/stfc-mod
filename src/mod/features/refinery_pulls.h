#pragma once

#include <cstdint>
#include <optional>
#include <string>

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
// Never turn an unknown price, a different resource or a failed read into "0 pulls".
inline std::optional<int64_t> Count(Price listed, Balance cost, Balance owned)
{
  if (listed.resource <= 0 || listed.resource != cost.resource || cost.resource != owned.resource || cost.amount <= 0
      || listed.amount != static_cast<uint64_t>(cost.amount) || owned.amount < 0)
    return {};
  return owned.amount / cost.amount;
}

inline std::string Label(int64_t count)
{ return std::to_string(count) + (count == 1 ? " pull" : " pulls"); }

// A mode change already runs the native quantity setter. Other store updates
// can change the balance or selection without rebinding the visible card.
constexpr bool NeedsRefresh(int32_t flags)
{
  constexpr int32_t resources = 64, selection_mode = 8192, selection_list = 16384;
  return !(flags & selection_mode) && (flags & (resources | selection_list));
}
} // namespace refinery_pulls

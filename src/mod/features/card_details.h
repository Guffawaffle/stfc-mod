#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

struct InventoryUseRowWidget;

namespace card_details
{
inline bool row_hook_installed{};
inline void (*after_row_bind)(InventoryUseRowWidget*){};

enum class Change { Keep, Clear, Replace };
constexpr Change Rebind(std::string_view old_key, bool alive, std::string_view next)
{
  if (next.empty())
    return Change::Clear;
  return alive && next == old_key ? Change::Keep : Change::Replace;
}

// No observation and a real zero have different meanings. Costs can lag a card rebind.
inline std::string Shards(int64_t spec, std::optional<int64_t> amount, int64_t cost_spec, int64_t needed)
{
  if (spec <= 0 || !amount || *amount < 0)
    return {};
  auto count = std::to_string(*amount);
  if (spec == cost_spec && needed > 0)
    return count + " / " + std::to_string(needed);
  return count + " shards";
}

inline std::string ResourceArt(int64_t result, int64_t art, std::string_view group)
{
  if (result <= 0 || art <= 0 || group.empty())
    return {};
  return std::string(group) + "/icon_" + std::to_string(art);
}

inline std::string ConversionArt(int64_t source, int64_t from, int64_t to, int64_t result, int64_t art,
                                 std::string_view group)
{
  if (source <= 0 || source != from || to <= 0 || to != result || source == to)
    return {};
  return ResourceArt(result, art, group);
}
} // namespace card_details

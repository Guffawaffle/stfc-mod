#pragma once

#include <charconv>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace bulk_copy
{
using Choices                         = std::map<int64_t, uint32_t>;
constexpr size_t           MaxChoices = 4096;
constexpr size_t           MaxBytes   = 192 * 1024;
constexpr std::string_view Refinery = "RefineSelection", Factions = "FactionSelection";

template <typename T> bool Number(std::string_view text, T& out)
{
  if (text.empty() || text.front() == '0')
    return false;
  auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
  return ec == std::errc{} && end == text.data() + text.size() && out > 0;
}

// Current native List<string> uses a bundle id and an unsigned quantity, separated by a colon.
inline bool Add(Choices& target, std::string_view entry)
{
  auto     colon = entry.find(':');
  int64_t  id{};
  uint32_t qty{};
  return target.size() < MaxChoices && colon != entry.npos && Number(entry.substr(0, colon), id)
         && Number(entry.substr(colon + 1), qty) && target.emplace(id, qty).second;
}

struct Scope {
  std::string owner, client, key;
  bool        operator==(const Scope&) const = default;
  bool        Valid() const
  {
    return !owner.empty() && !client.empty() && (key == Refinery || key == Factions)
           && owner.find_first_of("\r\n") == owner.npos && client.find_first_of("\r\n") == client.npos;
  }
  std::string Header() const
  { return "STFC-BULK-1\n" + owner + "\n" + client + "\n" + key + "\n"; }
};
struct Snapshot {
  int64_t saved{};
  Choices entries;
  bool    operator==(const Snapshot&) const = default;
};

inline std::string Encode(const Scope& scope, const Snapshot& snap, auto checksum)
{
  if (!scope.Valid() || snap.entries.empty() || snap.entries.size() > MaxChoices || snap.saved <= 0)
    return {};
  auto payload = scope.Header() + std::to_string(snap.saved) + "\n";
  for (const auto& [id, q] : snap.entries) {
    if (id <= 0 || !q)
      return {};
    payload += std::to_string(id) + ":" + std::to_string(q) + "\n";
  }
  return checksum(payload) + "\n" + payload;
}

inline std::optional<Snapshot> Decode(const Scope& scope, std::string_view bytes, auto checksum)
{
  if (!scope.Valid() || bytes.size() > MaxBytes)
    return {};
  auto take = [&]() {
    auto end = bytes.find('\n');
    if (end == bytes.npos)
      return std::string_view{};
    auto line = bytes.substr(0, end);
    bytes.remove_prefix(end + 1);
    return line;
  };
  auto       digest = take();
  const auto header = scope.Header();
  if (digest.empty() || digest != checksum(bytes) || !bytes.starts_with(header))
    return {};
  bytes.remove_prefix(header.size());
  Snapshot result;
  if (!Number(take(), result.saved))
    return {};
  while (!bytes.empty())
    if (!Add(result.entries, take()))
      return {};
  if (result.entries.empty())
    return {};
  return result;
}

// Restoring fills gaps. Never remove a newer selection or change its quantity.
struct Plan {
  Choices missing;
  size_t  skipped{}, kept{};
};
inline Plan Reconcile(const Snapshot& copy, const Choices& current, auto available)
{
  Plan plan;
  for (auto [id, q] : copy.entries) {
    if (current.contains(id))
      ++plan.kept;
    else if (!available(id, q))
      ++plan.skipped;
    else
      plan.missing.emplace(id, q);
  }
  return plan;
}
} // namespace bulk_copy

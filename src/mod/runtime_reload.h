#pragma once

// An owned snapshot selected by the host's receipt policy before reading disk. This helper only overlays those
// protected values on a throw-away input table; it does not parse files, acknowledge saves or choose live timing.
#include <toml++/toml.h>

#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace runtime_config
{
using ReloadScalar = std::variant<bool, std::string, double, std::int64_t>;
struct ReloadValue {
  std::string  section, key;
  ReloadScalar value;
  // Absent means unconditional protection. A present wrapper distinguishes a
  // missing key (empty), its raw node (value), and a non-table section (section).
  std::optional<toml::table>               disk_baseline;
  std::vector<std::optional<ReloadScalar>> owned_file_values;
  std::uint64_t                            intent_token = 0;
};
struct ReloadCapture;
struct ReloadSnapshot {
  std::vector<ReloadValue>             values;
  std::shared_ptr<const ReloadCapture> capture;
  ReloadSnapshot() = default;
  ReloadSnapshot(std::initializer_list<ReloadValue> initial)
      : values(initial)
  {
  }
  auto begin()
  { return values.begin(); }
  auto end()
  { return values.end(); }
  auto begin() const
  { return values.begin(); }
  auto end() const
  { return values.end(); }
  auto size() const
  { return values.size(); }
  bool empty() const
  { return values.empty(); }
  auto& operator[](std::size_t index)
  { return values[index]; }
  const auto& operator[](std::size_t index) const
  { return values[index]; }
  void reserve(std::size_t count)
  { values.reserve(count); }
  void push_back(ReloadValue value)
  { values.push_back(std::move(value)); }
  void clear()
  {
    values.clear();
    capture.reset();
  }
};

inline toml::table ReadReloadDiskValue(const toml::table& input, std::string_view section, std::string_view key)
{
  toml::table result;
  if (const auto* parent = input.get(section)) {
    if (const auto* table = parent->as_table()) {
      if (const auto* value = table->get(key))
        result.insert_or_assign("value", *value);
    } else
      result.insert_or_assign("section", *parent);
  }
  return result;
}

inline toml::table ReloadDiskScalar(const std::optional<ReloadScalar>& value)
{
  toml::table result;
  if (value)
    std::visit([&](const auto& item) { result.insert_or_assign("value", item); }, *value);
  return result;
}

inline bool ReloadValueProtected(const toml::table& input, const ReloadValue& setting)
{
  if (!setting.disk_baseline)
    return true;
  const auto disk = ReadReloadDiskValue(input, setting.section, setting.key);
  if (disk == *setting.disk_baseline)
    return true;
  for (const auto& owned : setting.owned_file_values)
    if (disk == ReloadDiskScalar(owned))
      return true;
  return false;
}

inline void ApplyReloadSnapshot(toml::table& input, const ReloadSnapshot& snapshot)
{
  // Validate the entire known shape before changing the candidate. Allocation
  // failures can still interrupt assignment; callers must discard it on failure.
  for (std::size_t i = 0; i < snapshot.size(); ++i) {
    const auto& setting = snapshot[i];
    if (setting.section.empty() || setting.key.empty())
      throw std::invalid_argument("A protected setting has no registered identity");
    if (const auto* value = std::get_if<double>(&setting.value); value && !std::isfinite(*value))
      throw std::invalid_argument("A protected setting has no finite value");
    if (ReloadValueProtected(input, setting) && input.contains(setting.section)
        && !input.get_as<toml::table>(setting.section))
      throw std::invalid_argument("A protected setting section is not a table");
    for (std::size_t previous = 0; previous < i; ++previous)
      if (snapshot[previous].section == setting.section && snapshot[previous].key == setting.key)
        throw std::invalid_argument("A protected setting appears more than once");
  }
  for (const auto& setting : snapshot) {
    if (!ReloadValueProtected(input, setting))
      continue;
    auto* section = input.get_as<toml::table>(setting.section);
    if (!section) {
      input.insert_or_assign(setting.section, toml::table{});
      section = input.get_as<toml::table>(setting.section);
    }
    // Both strings are literal path segments. A dot or Unicode key does not
    // become a different hierarchy, and false/zero/empty remain real values.
    std::visit([&](const auto& value) { section->insert_or_assign(setting.key, value); }, setting.value);
  }
}
} // namespace runtime_config

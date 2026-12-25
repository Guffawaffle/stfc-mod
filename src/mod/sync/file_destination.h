#pragma once
#include "settings/sync_destinations.h"

#include <ranges>
#include <stdexcept>
#include <stfc_toml/editor.h>

namespace sync_settings
{
// A full reload may have read the previous file before the worker committed.
// Compare the actual file entries, independent of profile and local-export refreshes.
inline bool SameFileDestinations(const Config::Sync& a, const Config::Sync& b)
{
  const auto file = [](const auto& entry) { return !entry.second.account_generation; };
  return a.legacy_default == b.legacy_default && a.paused == b.paused
         && std::ranges::equal(a.targets | std::views::filter(file), b.targets | std::views::filter(file));
}
inline bool ActivateFileEdit(const Config::Sync& before, Config::Sync saved)
{
  const auto active = Config::Sync::Get();
  if (SameFileDestinations(*active, saved))
    return true;
  if (!SameFileDestinations(*active, before))
    return false;
  Config::PublishFileDestinations(std::move(saved));
  return true;
}

// One confirmed destination per replacement. Reparse with the same inheritance,
// aliases and default precedence as the game. Never write tokens from the UI.
inline std::string PrepareFileEdit(std::string text, const Config::Sync& loaded, const FileChange& change,
                                   Config::Sync* result = nullptr)
{
  using Path   = stfc::toml_edit::Path;
  auto require = [](bool ok) {
    if (!ok)
      throw std::runtime_error("Sync destination changed");
  };
  auto current = Config::Sync::ReadDestinations(stfc::toml_edit::Parse(text));
  require(SameFileDestinations(loaded, current));
  std::optional<std::string> key;
  size_t                     index = 0;
  VisitFile(current, [&](const auto& name, const auto&, bool) {
    if (index++ == change.index)
      key = name;
  });
  require(key.has_value());
  const bool legacy = *key == "default" && current.legacy_default;
  auto&      source = current.paused.contains(*key) ? current.paused : current.targets;
  auto       target = source.at(*key);
  require(change.row.name == FileName(target.url));
  const bool paused = current.paused.contains(*key);
  source.erase(*key);
  Path section = legacy ? Path{"sync", "legacy"} : Path{"sync", "targets", *key};
  auto set     = [&](std::string_view key, std::string_view literal) {
    auto path = section;
    path.emplace_back(key);
    text = stfc::toml_edit::Prepare(text, "set", path, literal);
  };
  if (change.remove) {
    // Blank is the reader's unconfigured placeholder. Keep comments and other fields.
    if (legacy)
      section = {"sync"};
    set("token", "\"\"");
  } else {
    if (change.row.paused != paused)
      set("paused", change.row.paused ? "true" : "false");
    for (const auto& field : SyncOptions) {
      bool desired = change.row.data.*field.option;
      if (target.*field.option == desired)
        continue;
      set(field.key, desired ? "true" : "false");
      target.*field.option = desired;
    }
    (change.row.paused ? current.paused : current.targets).emplace(*key, std::move(target));
  }
  // Removing an explicit default must never silently activate a shadowed legacy credential.
  auto after = Config::Sync::ReadDestinations(stfc::toml_edit::Parse(text));
  require(after.targets == current.targets && after.paused == current.paused);
  if (result)
    *result = std::move(after);
  return text;
}
} // namespace sync_settings

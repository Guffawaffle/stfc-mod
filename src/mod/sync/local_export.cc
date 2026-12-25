// Local v4 battle documents, based on chenid0's journal format in Guffawaffle/stfc-mod #626.
#include "sync/local_export.h"
#include "sync/proto_json.h"
#include "version.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <stdexcept>

#if _WIN32
#include <Windows.h>
#endif

namespace data_sync
{
namespace
{
  constexpr std::string_view kJournalType  = "Digit.PrimeServer.Models.JournalResponse";
  constexpr std::string_view kItemType     = "Digit.PrimeServer.Models.InventoryItem";
  constexpr size_t           kRecentChests = 4096;
} // namespace

std::optional<json> JournalDocument(uint64_t id, std::string_view message, const json& legacy)
{
  if (!id)
    return std::nullopt;
  const auto key = std::to_string(id);
  json       journal;
  if (!message.empty()) {
    ProtoJsonNotes notes;
    auto           converted = ProtoJson(kJournalType, message, nullptr, &notes);
    if (!converted || converted->at("id") != std::to_string(static_cast<int64_t>(id)))
      return std::nullopt;
    if (!notes.skipped.empty() || !notes.unknown.empty()) {
      static std::atomic_bool warned = false;
      if (!warned.exchange(true))
        spdlog::warn("[Local export] Journal fields skipped ({}) or unknown ({})", notes.skipped, notes.unknown);
    }
    journal = std::move(*converted);
  } else {
    const auto field = legacy.find("id");
    if (field == legacy.end() || !(field->is_number_integer() ? field->get<uint64_t>() == id : *field == key))
      return std::nullopt;
    journal = legacy;
  }
  return json{{"schema_version", 4},
              {"journal_format", message.empty() ? "server-json" : "pb-json-1"},
              {"mod_version", VER_FILE_VERSION_STR},
              {"source", "server_journal"},
              {"journal_id", key},
              {"journal", std::move(journal)},
              {"inventory_chests", json::object()}};
}

std::filesystem::path LocalFeed::BattlePath(uint64_t id) const
{ return root / "battles" / (std::to_string(id) + ".json"); }

namespace
{
  namespace fs = std::filesystem;
  // The selected parent may be redirected deliberately. Never follow a redirect inside the managed tree.
  bool Redirected(const fs::path& path)
  {
#if _WIN32
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
      return true;
#endif
    return fs::is_symlink(fs::symlink_status(path));
  }

  bool BattleFolder(const fs::path& root)
  { return !Redirected(root) && !Redirected(root / "battles"); }

  // Require our envelope and both identities, even on a second read before replacing or pruning a file.
  std::optional<json> ReadBattle(const fs::path& path, uint64_t id, bool* retry = nullptr)
  {
    if (Redirected(path) || !fs::is_regular_file(path))
      return {};
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in || in.tellg() < 0) {
      if (retry)
        *retry = true;
      return {};
    }
    if (in.tellg() > (128u << 20))
      return {};
    in.seekg(0);
    auto doc = json::parse(in, nullptr, false);
    if (in.bad()) {
      if (retry)
        *retry = true;
      return {};
    }
    const auto key = std::to_string(id);
    if (!doc.is_object() || doc["schema_version"] != 4 || doc["source"] != "server_journal"
        || (doc["journal_format"] != "pb-json-1" && doc["journal_format"] != "server-json")
        || !doc["mod_version"].is_string() || doc["journal_id"] != key || !doc["inventory_chests"].is_object()
        || !doc["journal"].is_object())
      return {};
    const auto& inner = doc["journal"]["id"];
    if (inner != key && !(inner.is_number_unsigned() && inner.get<uint64_t>() == id))
      return {};
    return doc;
  }
} // namespace

bool LocalFeed::Write(const fs::path& file, const json& document, const std::function<bool()>& current) const
{
  const auto safe = [&] {
    return current() && !Redirected(root) && !Redirected(file.parent_path()) && !Redirected(file);
  };
  if (!safe())
    return false;
  std::error_code error;
  fs::create_directories(file.parent_path(), error);
  std::string problem;
  return !error && ReplaceFileContents(file, document.dump(), problem, safe);
}

std::vector<std::string> LocalFeed::MissingChests(json& document, bool attach) const
{
  std::vector<std::string> missing;
  const auto&              journal = document.at("journal");
  const bool               legacy  = journal.contains("chest_drop");
  const auto               drop    = legacy ? "chest_drop" : "chestDrop";
  const auto               gained  = legacy ? "chests_gained" : "chestsGained";
  const auto               params  = legacy ? "params" : "commonParams";
  const auto               field   = legacy ? "ref_id" : "refId";
  if (!options.chests || !journal.contains(drop) || !journal.at(drop).contains(gained))
    return missing;
  auto& known = document.at("inventory_chests");
  for (const auto& chest : journal.at(drop).at(gained)) {
    if (!chest.contains(params) || !chest.at(params).contains(field))
      continue;
    const auto& ref = chest.at(params).at(field);
    if (!ref.is_string() && !ref.is_number_integer())
      continue;
    const auto key = ref.is_string() ? ref.get<std::string>() : ref.dump();
    if (key == "0" || known.contains(key))
      continue;
    if (auto it = cache->chests.find(key); attach && it != cache->chests.end())
      known[key] = it->second;
    else
      missing.push_back(key);
  }
  return missing;
}

bool LocalFeed::LoadBattles(const std::function<bool()>& current)
{
  if (!options.battlelogs || options.battle_limit < 1 || !current() || !BattleFolder(root))
    return false;
  if (loaded)
    return true;
  const auto folder = root / "battles";
  journals.clear();
  deferred_reads.clear();
  if (fs::exists(folder)) {
    for (const auto& entry : fs::directory_iterator(folder)) {
      if (!current())
        return false;
      if (entry.path().extension() != ".json")
        continue;
      const auto name      = entry.path().stem().u8string();
      const auto first     = reinterpret_cast<const char*>(name.data());
      uint64_t   id        = 0;
      const auto [end, ec] = std::from_chars(first, first + name.size(), id);
      if (ec != std::errc{} || !id || end != first + name.size() || entry.path() != BattlePath(id))
        continue;
      bool retry = false;
      if (auto doc = ReadBattle(entry.path(), id, &retry))
        journals.emplace(id, MissingChests(*doc, false));
      else if (retry)
        deferred_reads.push_back(id);
    }
  }
  loaded = true;
  return true;
}

void LocalFeed::TrimBattles(const std::function<bool()>& current)
{
  while (journals.size() > static_cast<size_t>(options.battle_limit)) {
    if (!current() || !BattleFolder(root))
      return;
    const auto id    = journals.begin()->first;
    const auto file  = BattlePath(id);
    bool       retry = false;
    if (ReadBattle(file, id, &retry)) {
      if (!current())
        return;
      fs::remove(file);
    }
    if (retry)
      return; // Keep the oldest entry in the index until it can be verified.
    journals.erase(journals.begin());
  }
}

bool LocalFeed::NeedsBattle(uint64_t id, const std::function<bool()>& current)
{
  std::scoped_lock lock(cache->mutex);
  if (!LoadBattles(current) || journals.contains(id))
    return false;
  if (journals.size() >= static_cast<size_t>(options.battle_limit) && id < journals.begin()->first)
    return false;
  return !fs::exists(fs::symlink_status(BattlePath(id)));
}

bool LocalFeed::SaveBattle(uint64_t id, json& document, const std::function<bool()>& current)
{
  std::scoped_lock lock(cache->mutex);
  if (!LoadBattles(current) || fs::exists(fs::symlink_status(BattlePath(id))))
    return false;
  auto missing = MissingChests(document, true);
  if (!Write(BattlePath(id), document, current))
    return false;
  journals.emplace(id, std::move(missing));
  TrimBattles(current);
  return true;
}

void LocalFeed::UpdateBattles(const std::map<int64_t, std::string>& messages, const std::function<bool()>& current)
{
  std::scoped_lock lock(cache->mutex);
  auto&            chests = cache->chests;
  auto&            order  = cache->order;
  // A chest may arrive before its journal. Unmatched inventory stays only in this session's bounded cache.
  for (const auto& [id, bytes] : messages) {
    const auto ref = std::to_string(id);
    if (!options.chests || !id || chests.contains(ref))
      continue;
    auto item = ProtoJson(kItemType, bytes);
    if (!item || !item->contains("chestParams") || !item->contains("commonParams")
        || item->at("commonParams").at("refId") != ref)
      continue;
    chests.emplace(ref, std::move(*item));
    order.push_back(ref);
    if (order.size() > kRecentChests) {
      chests.erase(order.front());
      order.pop_front();
    }
  }
  const bool retry_reads = loaded && !deferred_reads.empty();
  if (!LoadBattles(current))
    return;
  // A reader may have opened a journal exclusively during startup. Revisit only those paths.
  if (retry_reads) {
    std::erase_if(deferred_reads, [&](uint64_t id) {
      if (!current())
        return false;
      bool retry = false;
      if (auto doc = ReadBattle(BattlePath(id), id, &retry))
        journals.emplace(id, MissingChests(*doc, false));
      return !retry;
    });
  }
  // Also applies a lower limit on startup or settings reload, even before the next battle.
  TrimBattles(current);
  if (chests.empty())
    return;
  // For late observations, read only journals with a matching outstanding reference.
  for (auto& [id, missing] : journals) {
    if (!std::ranges::any_of(missing, [&](const auto& ref) { return chests.contains(ref); }))
      continue;
    if (!current() || !BattleFolder(root))
      return;
    const auto file = BattlePath(id);
    if (auto doc = ReadBattle(file, id)) {
      const auto before    = doc->at("inventory_chests").size();
      auto       remaining = MissingChests(*doc, true);
      if (doc->at("inventory_chests").size() != before && !Write(file, *doc, current))
        throw std::runtime_error("chest update failed");
      missing = std::move(remaining);
    }
  }
}
} // namespace data_sync

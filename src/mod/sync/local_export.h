#pragma once

#include "sync/sync.h"

namespace data_sync
{
// Only these extra observations come from the game thread. Never put them into delivery records.
struct AccountDetails {
  std::optional<int32_t>     syndicate, emerald;
  std::map<int64_t, int64_t> skill_owners; // selectable slot spec -> officer
  bool                       operator==(const AccountDetails&) const = default;

  // The loyalty manager can change independently of Sync. Zero can be provisional during login.
  std::chrono::seconds RecheckAfter(bool changed, bool missing_skills) const
  {
    if (syndicate == 0 || emerald == 0 || (changed && (!syndicate || !emerald || missing_skills)))
      return std::chrono::seconds(2);
    return std::chrono::seconds(30);
  }
};

struct LocalAccount {
  static constexpr Stream streams[] = {Stream::kBuildings, Stream::kResearch,       Stream::kResources,
                                       Stream::kTech,      Stream::kActiveMissions, Stream::kCompletedMissions,
                                       Stream::kOfficers,  Stream::kTraits,         Stream::kShips,
                                       Stream::kEmerald,   Stream::kSlots,          Stream::kInventory,
                                       Stream::kHaven,     Stream::kHavenProsperity};
  static constexpr bool   Tracks(Stream stream)
  {
    for (const auto candidate : streams)
      if (candidate == stream)
        return true;
    return false;
  }

  using Versions = std::array<uint64_t, static_cast<size_t>(Stream::kCount)>;
  Versions                                                   versions{};
  AccountDetails                                             details;
  std::map<Stream, std::vector<std::shared_ptr<const json>>> rows;

  // One per feed. Only unresolved spec IDs need another game-thread read.
  struct SkillLookup {
    uint64_t             generation = 0, revision = 0;
    std::vector<int64_t> pending;
  };
  static bool RefreshSkills(const RecordStore& store, const AccountDetails& known, SkillLookup& lookup);

  // Under the record lock. No managed pointers, file operations or JSON serialization.
  static std::string                 Owner(const RecordStore& store);
  static std::vector<int64_t>        MissingSpecs(const RecordStore& store, const AccountDetails& known);
  static std::optional<LocalAccount> Capture(const RecordStore& store, const AccountDetails& details,
                                             const Versions& written, const AccountDetails& previous);
  // Apply captured sections to this feed's complete document. The first capture supplies every section.
  void UpdateDocument(json& out, std::string_view observed, std::string_view exported) const;
};

std::string         ExportTimestamp();
std::optional<json> JournalDocument(uint64_t id, std::string_view message, const json& legacy);

struct LocalFeed {
  const uint64_t              generation;
  const Config::Sync::Local   options;
  const std::filesystem::path root;
  LocalFeed(uint64_t gen, const Config::Sync::Local& flags, std::filesystem::path path,
            const LocalFeed* prior = nullptr)
      : generation(gen)
      , options(flags)
      , root(std::move(path))
  {
    // The game thread can hand off the cache without taking the workers' file lock.
    if (prior && prior->generation == generation && prior->root == root && options.battlelogs && options.chests
        && prior->options.battlelogs && prior->options.chests)
      cache = prior->cache;
    else
      cache = std::make_shared<ChestCache>();
  }

  // SharedState::mutex guards these.
  AckedBattles   saved;
  AccountDetails details;
  LocalAccount::SkillLookup skills;
  bool                      account_dirty = false;

  // Only the local file worker advances the account cursor, after a successful rename.
  LocalAccount::Versions written{};
  AccountDetails         previous;
  json                   document;

  std::filesystem::path BattlePath(uint64_t id) const;
  bool Write(const std::filesystem::path& file, const json& document, const std::function<bool()>& current) const;
  bool NeedsBattle(uint64_t id, const std::function<bool()>& current);
  bool SaveBattle(uint64_t id, json& document, const std::function<bool()>& current);
  void UpdateBattles(const std::map<int64_t, std::string>& messages, const std::function<bool()>& current);

private:
  // File worker and battle worker only. Never held on the game thread.
  struct ChestCache {
    std::mutex                  mutex;
    std::map<std::string, json> chests;
    std::deque<std::string>     order;
  };
  std::shared_ptr<ChestCache> cache;
  bool                        loaded = false;
  // Game journal IDs increase with battle time. Download order and file mtimes change on backfill and chest updates.
  std::map<uint64_t, std::vector<std::string>> journals;
  std::vector<uint64_t>                        deferred_reads;
  bool                                         LoadBattles(const std::function<bool()>& current);
  void                                         TrimBattles(const std::function<bool()>& current);
  std::vector<std::string>                     MissingChests(json& document, bool attach) const;
};

inline bool CurrentFeed(const std::shared_ptr<LocalFeed>& feed)
{
  if (!feed || !OrdinarySessionOpen(feed->generation) || Config::Sync::Get()->local != feed->options)
    return false;
  std::scoped_lock lock(State().mutex);
  return State().local == feed && OrdinarySessionOpen(feed->generation);
}

void ObserveChest(uint64_t generation, int64_t ref, std::string message);
void FollowLocalExport(const Config::Sync::Local& options);
} // namespace data_sync

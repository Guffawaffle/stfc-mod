// Account export is an explicit allowlist. In particular, never serialize whole records, profiles, slots or settings.
#include "sync/local_export.h"

#include <Digit.PrimeServer.Models.pb.h>
#include <algorithm>

#include <ctime>
#include <set>

namespace data_sync
{
namespace pb = Digit::PrimeServer::Models;

std::string ExportTimestamp()
{
  const auto now = std::time(nullptr);
  std::tm    utc{};
#if _WIN32
  gmtime_s(&utc, &now);
#else
  gmtime_r(&now, &utc);
#endif
  char value[32]{};
  std::strftime(value, sizeof(value), "%Y-%m-%dT%H:%M:%S+00:00", &utc);
  return value;
}

std::string LocalAccount::Owner(const RecordStore& store)
{
  const auto& own = store.streams_[static_cast<size_t>(Stream::kProfile)];
  if (!own || !own->full || own->records.size() != 1 || !own->records.begin()->first.is_string())
    return {};
  return own->records.begin()->first.get<std::string>();
}

bool LocalAccount::RefreshSkills(const RecordStore& store, const AccountDetails& known, SkillLookup& lookup)
{
  const auto& slots    = store.streams_[static_cast<size_t>(Stream::kSlots)];
  const auto  revision = slots ? slots->version : 0;
  if (lookup.generation != store.Generation() || lookup.revision != revision) {
    lookup = {store.Generation(), revision, MissingSpecs(store, known)};
    return true;
  }
  std::erase_if(lookup.pending, [&](int64_t id) { return known.skill_owners.contains(id); });
  return false;
}

std::vector<int64_t> LocalAccount::MissingSpecs(const RecordStore& store, const AccountDetails& known)
{
  std::vector<int64_t> missing;
  if (const auto& slots = store.streams_[static_cast<size_t>(Stream::kSlots)]) {
    for (const auto& [key, row] : slots->records) {
      if (row->at("slot_type") != pb::SLOTTYPE_SELECTABLESKILL || !row->at("item_id").is_number_integer())
        continue;
      const auto spec = row->at("spec_id").get<int64_t>();
      if (!known.skill_owners.contains(spec))
        missing.push_back(spec);
    }
  }
  return missing;
}

std::optional<LocalAccount> LocalAccount::Capture(const RecordStore& store, const AccountDetails& observed,
                                                  const Versions& written, const AccountDetails& previous)
{
  // Login arrives in pieces. A profile or resource delta alone must never replace yesterday's snapshot.
  for (const auto stream : {Stream::kResources, Stream::kShips, Stream::kInventory}) {
    const auto& source = store.streams_[static_cast<size_t>(stream)];
    if (!source || !source->full)
      return std::nullopt;
  }
  for (const auto stream : {Stream::kBuildings, Stream::kResearch, Stream::kOfficers})
    if (!store.streams_[static_cast<size_t>(stream)])
      return std::nullopt;

  LocalAccount     copy;
  for (const auto stream : streams) {
    const auto i = static_cast<size_t>(stream);
    if (const auto& source = store.streams_[i])
      copy.versions[i] = source->version;
  }
  if (written == copy.versions && observed == previous)
    return std::nullopt;
  const bool first   = written == Versions{};
  const auto changed = [&](Stream stream) {
    const auto i = static_cast<size_t>(stream);
    return first || copy.versions[i] != written[i];
  };
  // Each of these sections has more than one input. Capture all of its inputs together.
  const bool missions = changed(Stream::kActiveMissions) || changed(Stream::kCompletedMissions);
  const bool loyalty  = observed.syndicate != previous.syndicate || observed.emerald != previous.emerald;
  const bool skills   = observed.skill_owners != previous.skill_owners;
  copy.details = observed;
  for (const auto stream : streams) {
    if (!changed(stream) && !(missions && (stream == Stream::kActiveMissions || stream == Stream::kCompletedMissions))
        && !(stream == Stream::kEmerald && loyalty) && !(stream == Stream::kSlots && skills))
      continue;
    auto& rows = copy.rows[stream];
    if (const auto& source = store.streams_[static_cast<size_t>(stream)]) {
      rows.reserve(source->records.size());
      for (const auto& [key, record] : source->records)
        rows.push_back(record);
    }
  }
  return copy;
}

void LocalAccount::UpdateDocument(json& out, std::string_view observed, std::string_view exported) const
{
  const auto project = [&](Stream stream, const char* name,
                           std::initializer_list<std::pair<const char*, const char*>> columns) {
    if (!rows.contains(stream))
      return;
    auto& list = out[name] = json::array();
    for (const auto& record : rows.at(stream)) {
      json row;
      for (const auto& [from, to] : columns)
        row[to] = record->at(from);
      list.push_back(std::move(row));
    }
  };
  project(Stream::kBuildings, "buildings", {{"bid", "id"}, {"level", "level"}});
  project(Stream::kResearch, "research", {{"rid", "id"}, {"level", "level"}});
  project(Stream::kResources, "resources", {{"rid", "id"}, {"amount", "amount"}});
  project(Stream::kTech, "tech", {{"fid", "id"}, {"tier", "tier"}, {"level", "level"}, {"shard_count", "shards"}});
  project(Stream::kOfficers, "officers",
          {{"oid", "id"}, {"rank", "rank"}, {"level", "level"}, {"shard_count", "shards"}});
  project(Stream::kTraits, "traits", {{"tid", "id"}, {"oid", "officer_id"}, {"level", "level"}});
  project(Stream::kShips, "ships",
          {{"psid", "id"}, {"hull_id", "hull_id"}, {"tier", "tier"}, {"level", "level"}, {"components", "components"}});
  project(Stream::kInventory, "inventory_items", {{"item_type", "type"}, {"refid", "ref_id"}, {"count", "count"}});
  project(Stream::kHaven, "haven_structures",
          {{"id", "player_building_id"},
           {"sid", "spec_id"},
           {"level", "level"},
           {"status", "status"},
           {"position", "position"}});
  if (rows.contains(Stream::kHavenProsperity)) {
    const auto& prosperity  = rows.at(Stream::kHavenProsperity);
    out["haven_prosperity"] = prosperity.empty() ? json(0) : prosperity.front()->at("prosperity");
  }

  if (rows.contains(Stream::kActiveMissions)) {
    auto& missions = out["missions"] = json::array();
    struct Flags {
      bool active = false, completed = false;
    };
    std::map<int64_t, Flags> flags;
    for (const auto& list : rows.at(Stream::kActiveMissions))
      for (const auto& item : *list)
        if (!item.at("mid").is_null())
          flags[item.at("mid").get<int64_t>()].active = true;
    for (const auto& item : rows.at(Stream::kCompletedMissions))
      flags[item->at("mid").get<int64_t>()].completed = true;
    for (const auto& [id, state] : flags)
      missions.push_back({{"id", id}, {"active", state.active}, {"completed", state.completed}});
  }

  if (rows.contains(Stream::kEmerald)) {
    auto& loyalty = out["loyalty"] = json::array();
    auto  emerald                  = details.emerald;
    if (!emerald && !rows.at(Stream::kEmerald).empty()) {
      const auto claimed = rows.at(Stream::kEmerald).front()->at("level").get<int32_t>();
      if (claimed >= 0)
        emerald = claimed;
    }
    if (details.syndicate && emerald)
      loyalty.push_back({{"emerald_chain", *emerald}, {"syndicate", *details.syndicate}});
  }

  if (rows.contains(Stream::kSlots)) {
    auto&                                 commanders = out["fleet_commanders"] = json::array();
    std::set<int64_t>                     active;
    std::set<std::pair<int64_t, int64_t>> skills;
    for (const auto& slot : rows.at(Stream::kSlots)) {
      if (!slot->at("item_id").is_number_integer())
        continue;
      const auto item = slot->at("item_id").get<int64_t>();
      if (!item)
        continue;
      if (slot->at("slot_type") == pb::SLOTTYPE_FLEETCOMMANDER)
        active.insert(item);
      if (slot->at("slot_type") == pb::SLOTTYPE_SELECTABLESKILL) {
        const auto known = details.skill_owners.find(slot->at("spec_id").get<int64_t>());
        if (known != details.skill_owners.end())
          skills.emplace(known->second, item);
      }
    }
    for (const auto& [id, skill] : skills)
      commanders.push_back({{"id", id}, {"skill", skill}, {"enabled", active.contains(id)}});
  }
  out["meta"] = {{"last_synced_at", observed}, {"exported_at", exported}};
}
} // namespace data_sync

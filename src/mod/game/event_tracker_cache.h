#pragma once

#include "event_names.h"
#include "missions.h"

#include <il2cpp/il2cpp.h>
#include <unity/core.h>

#include <string>

namespace event_tracker_cache
{
struct MissionManager : MonoSingleton<MissionManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Missions", "MissionManager">;
};

struct ITournament : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Models", "ITournament">;
};

struct AllianceGamesManager : MonoSingleton<AllianceGamesManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Alliances.Games", "AllianceGamesManager">;

  auto ActiveTaskId()
  { return TryCall<"get_ActiveTaskId", int64_t()>(); }

  EventModel* Tournament()
  {
    ITournament* game  = nullptr;
    const auto   found = TryCall<"TryGetAllianceGame", bool(ITournament*&)>(game);
    return found && found.value && game ? game->As<EventModel>() : nullptr;
  }

  // UpdateActiveTaskId uses the registered task's ILeaderboard.EventId. Selecting a tile only previews it.
  EventModel* RegisteredTask(int64_t active)
  {
    auto* list = Get<"TaskList", il2cpp::List<ITournament*>*>();
    if (!list)
      return nullptr;
    const auto count = list->Count();
    for (int32_t i = 0; i < count; ++i) {
      auto* item = (*list)[i];
      auto* task = item ? item->As<EventModel>() : nullptr;
      if (!task)
        continue;
      const auto id = task->TryEventId();
      if (id && id.value == active && task->IsRegistered())
        return task;
    }
    return nullptr;
  }
};

// Borrow the managers and their models only for this restore pass on the game thread.
struct Cache {
  TournamentManager* manager = nullptr;

  // The manager scans the service's existing category lists for the first matching ConfigId.
  // The caller checks its category and round before restoring a saved choice.
  EventModel* Find(const std::string& config)
  {
    if (!manager || config.empty())
      return nullptr;
    auto* id = il2cpp::NewString(config);
    if (!id)
      return nullptr;
    ITournament* result = nullptr;
    const auto   found = manager->TryCall<"TryGetTournamentByConfigId", bool(Il2CppString*, ITournament*&)>(id, result);
    return found && found.value && result ? result->As<EventModel>() : nullptr;
  }

  LocaleTextContext* TitleTemplate(bool daily)
  {
    if (!manager)
      return nullptr;
    if (daily) {
      auto* missions = MissionManager::Existing();
      auto* locale =
          unity::Alive(missions) ? missions->Field<"_missionsLocaleSettings", MissionsLocaleSettings*>() : nullptr;
      return unity::Alive(locale) ? locale->Field<"_dailyTitleIdFormat", LocaleTextContext*>() : nullptr;
    }
    auto* locale = manager->Field<"_tournamentLocaleSettings", TournamentLocaleSettings*>();
    return unity::Alive(locale) ? locale->EventNameLocale() : nullptr;
  }
};

inline Cache Existing()
{
  auto* manager = MonoSingleton<TournamentManager>::Existing();
  return {unity::Alive(manager) ? manager : nullptr};
}
} // namespace event_tracker_cache

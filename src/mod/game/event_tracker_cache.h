#pragma once

#include "event_names.h"
#include "missions.h"

#include <il2cpp/il2cpp.h>
#include <unity/core.h>

#include <string>
#include <type_traits>
#include <utility>

namespace event_tracker_cache
{
struct MissionManager : MonoSingleton<MissionManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Missions", "MissionManager">;
};

inline MissionsLocaleSettings* DailyLocale()
{
  auto* missions = MissionManager::Existing();
  auto* locale =
      unity::Alive(missions) ? missions->Field<"_missionsLocaleSettings", MissionsLocaleSettings*>() : nullptr;
  return unity::Alive(locale) ? locale : nullptr;
}

struct ITournament : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Models", "ITournament">;
};

// Read the model bound to the visible details view. Opening from the HUD need not create a carousel card.
struct DetailContext : il2cpp::Object {
  using Class =
      il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Tournaments", "TournamentDetailSectionViewControllerContext">;

  EventModel* Event()
  {
    auto* tournament = Field<"Event", ITournament*>();
    return tournament ? tournament->As<EventModel>() : nullptr;
  }
  int64_t SelectedId()
  { return Field<"SelectedEventId", int64_t>(); }
};

struct DetailView : unity::Behaviour {
  using Class   = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Tournaments", "TournamentDetailSectionViewController">;
  using Context = DetailContext;
};

struct ClashContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Tournaments", "TournamentDetailServerClashContext">;

  EventModel* Event()
  { return Get<"Event", EventModel*>(); }
};

struct ClashView : unity::Behaviour {
  using Class =
      il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Tournaments", "TournamentDetailServerClashViewController">;
  using Context = ClashContext;
};

struct Detail {
  unity::Behaviour* owner    = nullptr;
  EventModel*       event    = nullptr;
  TextLocalizer*    title    = nullptr;
  int64_t           selected = 0;
};

template <typename View> Detail ReadDetail(unity::GameObject* root)
{
  Detail result;
  for (auto* view : il2cpp::Items(root->GetComponentsInChildren<View>(false))) {
    if (!unity::Alive(view) || !unity::ActiveAndEnabled(view))
      continue;
    auto* raw     = view->template Get<"CanvasContext", il2cpp::Object*>();
    auto* context = raw ? raw->template As<typename View::Context>() : nullptr;
    if (!context || result.owner)
      return {};
    result = {view, context->Event(), view->template Field<"_titleText", TextLocalizer*>()};
    if constexpr (std::is_same_v<View, DetailView>)
      result.selected = context->SelectedId();
  }
  return result;
}

struct AllianceGamesManager : MonoSingleton<AllianceGamesManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Alliances.Games", "AllianceGamesManager">;

  auto ActiveTaskId()
  { return TryCall<"get_ActiveTaskId", int64_t()>(); }

  auto FeatureDisabled()
  { return TryCall<"IsAllianceGamesFeatureDisabled", bool()>(); }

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

struct MetaEventCategory : TournamentGroup {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.MetaEvents", "MetaEventCategory">;
};

struct MetaLocale : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.MetaEvents", "MetaEventLocaleSettings">;
};

// Match MetaEventSectionTabContext.RegenerateTabContext. It supplies day, section and event ConfigId.
// Borrow the settings for one pass only. Never edit the tab's shared template.
inline il2cpp::Object* MetaSettings()
{
  for (auto* value : il2cpp::Items(unity::FindObjectsOfTypeAll<MetaLocale>()))
    if (unity::Alive(value) && value->Get<"SectionTabLocale", LocaleTextContext*>())
      return value;
  return nullptr;
}

inline LocaleTextContext* SectionTemplate()
{
  auto* settings = MetaSettings();
  return settings ? settings->Get<"SectionTabLocale", LocaleTextContext*>() : nullptr;
}

inline std::string SectionTitle(LocaleTextContext* locale, EventModel* event, int32_t day, int32_t section)
{
  auto* id     = locale && event ? event->Get<"ConfigId", Il2CppString*>() : nullptr;
  auto* object = il2cpp::ObjectClass();
  auto* args   = id && object ? il2cpp::Array<Il2CppObject*>::New(object, 3) : nullptr;
  if (!args)
    return {};
  auto* day_value     = il2cpp::Box(day);
  auto* section_value = il2cpp::Box(section);
  if (!day_value || !section_value)
    return {};
  args->Set(0, day_value);
  args->Set(1, section_value);
  args->Set(2, &id->object);
  return EventTrackerText(EventLocaleCopy(locale, args), id);
}

struct MetaContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.MetaEvents", "MetaEventContext">;
};

struct MetaList : Widget<MetaContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.MetaEvents", "ObjectiveListWidget">;

  EventModel* FirstObjective()
  {
    auto* list  = Field<"_activeObjectives", TournamentGroup::Events*>();
    auto* first = list && list->Count() > 0 ? (*list)[0] : nullptr;
    return first ? first->As<EventModel>() : nullptr;
  }
};

struct MetaTabContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.MetaEvents", "MetaEventTabContext">;
};

struct MetaView : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.MetaEvents", "MetaEventViewController">;

  MetaList* Objectives()
  { return Field<"_objectiveListWidget", MetaList*>(); }

  // Use the live tab data. Neither day nor category numbers are list offsets.
  std::pair<TabBar*, int32_t> FindTab(bool day, int64_t event_id, int32_t wanted_day, int32_t wanted_section)
  {
    auto* owner = day ? Field<"_dayTabBarViewController", TabBarViewController*>()
                      : Field<"_sectionTabBarViewController", TabBarViewController*>();
    auto* bar   = unity::Alive(owner) ? owner->tabBar() : nullptr;
    if (!unity::Alive(bar) || !unity::ActiveAndEnabled(bar))
      return {};
    const auto count = bar->TryCall<"get_Count", int32_t()>();
    if (!count || count.value <= 0)
      return {};
    for (int32_t i = 0; i < count.value; ++i) {
      auto* item = bar->DataItem(i);
      auto* tab  = item ? item->As<MetaTabContext>() : nullptr;
      if (!tab || tab->Field<"_metaEventId", int64_t>() != event_id || tab->Field<"_day", int32_t>() != wanted_day
          || (!day && tab->Field<"_section", int32_t>() != wanted_section))
        continue;
      const auto locked = tab->TryCall<"get_IsLocked", bool()>();
      if (!locked || locked.value)
        return {};
      return {bar, i};
    }
    return {};
  }
};

struct MetaTab : Widget<MetaTabContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.MetaEvents.Controllers", "MetaEventTabWidget">;
  il2cpp::Object* Label()
  {
    auto* button = Field<"_tabButton", GenericButtonWidget*>();
    auto* text   = unity::Alive(button) ? button->mainText() : nullptr;
    return unity::Alive(text) ? text->Target() : nullptr;
  }
};

enum class Lookup { Details, Scoring, Daily };

// Borrow the managers and their models only for this restore pass or click on the game thread.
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

  EventModel* FindById(int64_t id)
  {
    if (!manager || !id)
      return nullptr;
    ITournament* result = nullptr;
    const auto   found  = manager->TryCall<"TryGetTournament", bool(int64_t, ITournament*&)>(id, result);
    return found && found.value && result ? result->As<EventModel>() : nullptr;
  }

  // The parent's objective list is scoped to one event, unlike the manager's list of all objectives.
  MetaEventCategory* MetaEvent(EventModel* parent)
  {
    if (!manager || !parent)
      return nullptr;
    const auto id = parent->TryEventId();
    if (!id || !id.value)
      return nullptr;
    MetaEventCategory* group = nullptr;
    const auto found = manager->TryCall<"TryGetMetaEventById", bool(int64_t, MetaEventCategory*&)>(id.value, group);
    if (!found || !found.value || !group || !group->Is<MetaEventCategory>())
      return nullptr;
    const auto key = group->TryCall<"get_EventId", int64_t()>();
    return key && key.value == id.value ? group : nullptr;
  }

  // Prefer the displayed native ID. ConfigId may be shared with an older round.
  EventModel* FindRound(const std::string& config, int64_t start, int64_t end, int64_t details_id, Lookup lookup)
  {
    auto* event = FindById(details_id);
    // Only page navigation needs the manager's ID lookup. Reads can also verify the same model by config.
    if (!event && lookup != Lookup::Details)
      event = Find(config);
    if (!event || event->ConfigId() != config || event->DailyGoal() != (lookup == Lookup::Daily))
      return nullptr;
    if (details_id) {
      const auto id = event->TryEventId();
      if (!id || id.value != details_id)
        return nullptr;
    }
    auto* schedule = event->Schedule();
    if (!schedule)
      return nullptr;
    const auto from = schedule->TryStartTime();
    const auto to   = schedule->TryEndTime();
    return from && to && from.value.Ticks() == start && to.value.Ticks() == end ? event : nullptr;
  }

  // Only request the native details page. Never press a card's action button.
  bool OpenDetails(int64_t id)
  { return manager && id && manager->TryCall<"GoToTournamentDetails", void(int64_t)>(id); }

  TournamentLocaleSettings* TournamentLocale()
  {
    auto* locale = manager ? manager->Field<"_tournamentLocaleSettings", TournamentLocaleSettings*>() : nullptr;
    return unity::Alive(locale) ? locale : nullptr;
  }

  LocaleTextContext* TitleTemplate(bool daily)
  {
    if (!manager)
      return nullptr;
    if (daily) {
      auto* locale = DailyLocale();
      return locale ? locale->Field<"_dailyTitleIdFormat", LocaleTextContext*>() : nullptr;
    }
    auto* locale = TournamentLocale();
    return locale ? locale->EventNameLocale() : nullptr;
  }
};

inline Cache Existing()
{
  auto* manager = MonoSingleton<TournamentManager>::Existing();
  return {unity::Alive(manager) ? manager : nullptr};
}
} // namespace event_tracker_cache

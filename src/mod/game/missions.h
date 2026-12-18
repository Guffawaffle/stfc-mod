#pragma once

// The missions screen and its daily goals.

#include "server.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>
#include <unity/ui.h>

// An ITournament from the missions screen's claimable dailies; today an EventModel. Read on its runtime class.
struct DailyGoal : il2cpp::Object {
  il2cpp::List<InventoryItem*>* factionPointRewards()
  { return Field<"_factionPointRewards", il2cpp::List<InventoryItem*>*>(); }
};

struct TournamentService : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Content", "TournamentService">;
};

struct MissionsLocaleSettings : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Missions", "MissionsLocaleSettings">;
};

struct MissionContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Missions", "MissionContext">;

  ServerManagedReference* DailyList()
  {
    enum class MissionListView : int32_t { Daily = 3 };
    const auto view = TryCall<"get_CurrentListView", MissionListView()>();
    return view && view.value == MissionListView::Daily ? Get<"Missions", ServerManagedReference*>() : nullptr;
  }
};

// The individual ITournament rows. The chest track above the list has a separate model.
struct MissionDailyWidget : Widget<ServerManagedReference> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Missions", "MissionDailyWidget">;

  EventModel* Goal()
  {
    auto* context = Context();
    auto* event   = context ? context->As<EventModel>() : nullptr;
    return event && event->DailyGoal() ? event : nullptr;
  }
  LocaleTextContext* TitleTemplate()
  {
    auto* locale = Field<"_missionLocale", MissionsLocaleSettings*>();
    return unity::Alive(locale) ? locale->Field<"_dailyTitleIdFormat", LocaleTextContext*>() : nullptr;
  }
  // This label is an anchor only. Its point award is unrelated to the objective's fraction.
  il2cpp::Object* AwardLabel()
  {
    auto* points = Field<"_pointsRequired", TextLocalizer*>();
    return unity::Alive(points) ? points->Target() : nullptr;
  }
};

struct MissionViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Missions", "MissionViewController">;

  unity::Toggle* claimAllToggle()
  { return Field<"_claimAllToggle", unity::Toggle*>(); }

  static ServerManagedReference* DailyListFor(MissionDailyWidget* row)
  {
    auto* type    = Class::TypeObject();
    auto* view    = type ? row->Call<"GetComponentInParent", MissionViewController*>(type) : nullptr;
    auto* context = unity::Alive(view) ? view->Field<"m_context", MissionContext*>() : nullptr;
    return unity::Alive(context) ? context->DailyList() : nullptr;
  }
};

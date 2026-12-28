#pragma once

// The full-screen scan (versus) screen and the battle report summary built on it: each side's target info, with its
// ship's officers and tech slots. Also the ship screen's officer tiles.

#include "battle.h"
#include "fleet.h"
#include "server.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>

#include <cstdint>
#include <string>

// An officer type's fixed data.
struct OfficerSpec : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "OfficerSpec">;

  int64_t Id()
  { return Get<"Id", int64_t>(); }
  // The id that names the officer's synergy group in the game's texts.
  int64_t SynergyLocaId()
  { return Get<"SynergyLocaId", int64_t>(); }
};

struct Officer : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "Officer">;

  // The officer's id, which its names are looked up by.
  int64_t Id()
  { return Get<"Id", int64_t>(); }
  OfficerSpec* Spec()
  { return Get<"Spec", OfficerSpec*>(); }

  // At the officer's highest rank and level.
  bool IsMaxed()
  { return Call<"IsMaxed", bool>(); }
  // The ship the officer sits on, or null. Named after the property, so the type needs `::` here.
  ::FleetPlayerData* AssignedFleet()
  { return Get<"AssignedFleet", ::FleetPlayerData*>(); }
  bool IsAssignedToAwayTeam()
  { return Get<"IsAssignedToAwayTeam", bool>(); }
};

// A scanned or own ship as the scan screen shows it.
struct TargetData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "TargetData">;

  // The whole crew by seat: the captain, the two bridge officers, then below decks
  // (FleetDeployedData.FIRST_BELOW_DECK_OFFICER_INDEX). An IList<Officer>; empty seats can be null.
  il2cpp::List<Officer*>* Officers()
  { return Get<"Officers", il2cpp::List<Officer*>*>(); }
  // Named after the properties, so the types need `::` here.
  ::FleetDeployedData* FleetDeployedData()
  { return Get<"FleetDeployedData", ::FleetDeployedData*>(); }
  ::FleetPlayerData* PlayerFleetData()
  { return Get<"PlayerFleetData", ::FleetPlayerData*>(); }
  HullSpec* Hull()
  { return Get<"Hull", HullSpec*>(); }
  bool IsStarbase()
  { return Get<"IsStarbase", bool>(); }
  bool IsAllianceStarbase()
  { return Get<"IsAllianceStarbase", bool>(); }
  bool IsOutpost()
  { return Get<"IsOutpost", bool>(); }
  UserProfile* user()
  { return Field<"User", UserProfile*>(); }
  // The ship's level, shown by its name.
  int32_t TargetLevel()
  { return Get<"TargetLevel", int32_t>(); }
  // The player's side of the report, or the player's own ship on the scan screen.
  bool isPlayer()
  { return Field<"IsPlayer", bool>(); }
  // Null on the scan screen.
  BattleFleet* battleFleetData()
  { return Field<"BattleFleetData", BattleFleet*>(); }
  BattleTargetData* parentData()
  { return Field<"ParentData", BattleTargetData*>(); }
};

struct TargetDataContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Combat", "TargetDataContext">;

  TargetData* targetData()
  { return Field<"TargetData", TargetData*>(); }
};

// One officer's portrait tile.
struct OfficerWidget : Widget<Officer> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Officers", "OfficerWidget">;

  // The IDataContextProvider the tile was bound by.
  il2cpp::Object* DataProvider()
  { return Get<"DataProvider", il2cpp::Object*>(); }
  // Widget.BindDataContext(IDataContextProvider, object), which Widget<T> overrides to set its context.
  void BindDataContext(il2cpp::Object* provider, Officer* officer)
  { Call<"BindDataContext", void(il2cpp::Object*, il2cpp::Object*)>(provider, officer); }
  void RefreshAppearance()
  { Call<"RefreshAppearance">(); }

  // Rarity and empty-seat visuals run on different layers of the copied
  // tile's animator. Observe only the initial transition, never force a state.
  bool AppearanceChanging()
  {
    auto* animator = Field<"_animator", il2cpp::Object*>();
    if (!unity::Alive(animator) || !unity::ActiveAndEnabled(animator))
      return false;
    const auto initialized = animator->TryCall<"get_isInitialized", bool()>();
    if (!initialized)
      return false;
    if (!initialized.value)
      return true;
    const auto layers = animator->TryCall<"get_layerCount", int32_t()>();
    if (!layers)
      return false;
    for (int32_t i = 0; i < layers.value; ++i) {
      const auto changing = animator->TryCall<"IsInTransition", bool(int32_t)>(i);
      if (changing && changing.value)
        return true;
    }
    return false;
  }
};

// The ship screen's captain and bridge officer tiles, bound to the ship's fleet.
struct FleetOfficersWidget : Widget<FleetPlayerData> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "FleetOfficersWidget">;

  OfficerWidget* captainTile()
  { return Field<"_captainTile", OfficerWidget*>(); }
  OfficerWidget* leftOfficerTile()
  { return Field<"_leftOfficerTile", OfficerWidget*>(); }
  OfficerWidget* rightOfficerTile()
  { return Field<"_rightOfficerTile", OfficerWidget*>(); }
};

enum class ForbiddenTechSlotState : int32_t {
  Locked        = 0,
  ReadyToUnlock = 1,
  Unlocked      = 2,
  Equipped      = 3,
  Hidden        = 4,
};

struct ForbiddenTechSlotContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ForbiddenTechs", "ForbiddenTechSlotContext">;

  // Its constructors read a ship or fleet; il2cpp::Allocate makes an empty one, which these setters fill in.
  void SetSlotSpecId(int64_t slot_spec_id)
  { Set<"SlotSpecId">(slot_spec_id); }
  void SetState(ForbiddenTechSlotState state)
  { Set<"State">(state); }
  void SetForbiddenTech(::ForbiddenTech* tech)
  { Set<"ForbiddenTech">(tech); }
  // Named after the property, so the type needs `::` here.
  ::ForbiddenTech* ForbiddenTech()
  { return Get<"ForbiddenTech", ::ForbiddenTech*>(); }
};

// One forbidden or chaos tech slot, with the tech's token.
struct ForbiddenTechSlotWidget : Widget<ForbiddenTechSlotContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ForbiddenTechs", "ForbiddenTechSlotWidget">;

  il2cpp::Object* DataProvider()
  { return Get<"DataProvider", il2cpp::Object*>(); }
  void BindDataContext(il2cpp::Object* provider, ForbiddenTechSlotContext* context)
  { Call<"BindDataContext", void(il2cpp::Object*, il2cpp::Object*)>(provider, context); }
  void RefreshAppearance()
  { Call<"RefreshAppearance">(); }
  // The slot's button to the player's tech inventory. An empty slot's "+" is its PlusIcon child, which the slot's
  // animator shows.
  unity::Button* redirectButton()
  { return Field<"_redirectButton", unity::Button*>(); }
  unity::Button* infoTooltipButton()
  { return Field<"_infoTooltipButton", unity::Button*>(); }
};

// A set of sprites that loads with its asset bundle, such as the tech tokens.
struct DynamicSpriteDatabase : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "DynamicSpriteDatabase">;

  // Copy the registered dictionary's values using managed methods rather than its entry layout.
  static il2cpp::GcHandle Registered()
  {
    auto       registry = il2cpp::GcHandle::Strong(Class::Field<"_staticDB", il2cpp::Object*>());
    const auto observed = registry ? registry.Get<il2cpp::Object>()->TryCall<"get_Values", il2cpp::Object*>()
                                   : il2cpp::CallResult<il2cpp::Object*>{};
    auto       values   = il2cpp::GcHandle::Strong(observed ? observed.value : nullptr);
    auto*      data     = values.Get<il2cpp::Object>();
    if (!data)
      return {};
    const auto count = data->TryCall<"get_Count", int32_t>();
    auto*      type  = Class::Raw();
    if (!count || count.value <= 0 || !type)
      return {};
    auto items =
        il2cpp::GcHandle::Strong(il2cpp::Array<DynamicSpriteDatabase*>::New(type, static_cast<size_t>(count.value)));
    if (!items || !data->TryCall<"CopyTo", void(il2cpp::Object*, int32_t)>(items.Get<il2cpp::Object>(), 0))
      return {};
    return items;
  }

  std::string Name()
  { return il2cpp::ToUtf8(Get<"name", Il2CppString*>()); }
  void Load(bool clear)
  { Call<"Load", void(bool)>(clear); }
};

// One side of the scan screen, and of a battle report's summary, which is the same screen.
struct TargetInfoWidget : Widget<TargetDataContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Combat", "TargetInfoWidget">;

  // The "i" info view is up on this side: its stats take the place of the officers.
  bool showInfo()
  { return Field<"_showInfo", bool>(); }

  // The captain's and bridge officers' tiles.
  il2cpp::Array<OfficerWidget*>* bridgeOfficersWidgets()
  { return Field<"_bridgeOfficersWidgets", il2cpp::Array<OfficerWidget*>*>(); }
  // The forbidden and chaos tech slots, which a battle report leaves off even when the side had tech fitted.
  ForbiddenTechSlotWidget* techSlotWidget()
  { return Field<"_techSlotWidget", ForbiddenTechSlotWidget*>(); }
  ForbiddenTechSlotWidget* chaosTechSlotWidget()
  { return Field<"_chaosTechSlotWidget", ForbiddenTechSlotWidget*>(); }
};

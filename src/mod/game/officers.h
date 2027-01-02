#pragma once

// The officer roster and officer assignment screens, and the sort options their lists offer.

#include "scan.h"
#include "settings.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>

// The filters behind the officer lists' funnel button. Calls to the toggles change only the pending selection that
// the funnel's panel shows; ApplyFilter makes it the one the list uses.
struct OfficerFilterContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Officers", "OfficerFilterContext">;

  // The "Officer's Availability" toggles.
  SettingsContainerContext* AvailabilityOptions()
  { return Get<"AvailabilityOptionContext", SettingsContainerContext*>(); }
  // The count on the funnel button's badge.
  int32_t SelectedFiltersAmount()
  { return Get<"SelectedFiltersAmount", int32_t>(); }

  // Drops the pending selection for the applied one.
  void CancelFilter()
  { Call<"CancelFilter">(); }
  void ApplyFilter()
  { Call<"ApplyFilter">(); }
  // Turns every "Officer's Functionality" ability off.
  void ResetAbilityFilters()
  { Call<"ResetAbilityFilters">(); }
  void ToggleDockedShips(bool on)
  { Call<"ToggleDockedShips">(on); }
  void ToggleDeployedShips(bool on)
  { Call<"ToggleDeployedShips">(on); }
  void ToggleAwayTeamAssigment(bool on)
  { Call<"ToggleAwayTeamAssigment">(on); }
  void ToggleMatchAllAbilityFilters(bool on)
  { Call<"ToggleMatchAllAbilityFilters">(on); }
};

// The strip along the bottom of the officer assignment screen that holds the CONFIRM button.
struct AssignOfficerCarouselWidget : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.OfficerAssignment", "AssignOfficerCarouselWidget">;

  GenericButtonWidget* ConfirmButton()
  { return Get<"ConfirmButton", GenericButtonWidget*>(); }
};

// One seat on the officer assignment screen: the captain's, a bridge officer's or a below decks officer's.
struct CrewTileHandler : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.OfficerAssignment", "CrewTileHandler">;

  Officer* OfficerAssigned()
  { return Get<"OfficerAssigned", Officer*>(); }
  il2cpp::CallResult<Officer*> TryOfficerAssigned()
  { return TryCall<"get_OfficerAssigned", Officer*>(); }
  il2cpp::CallResult<bool> TryIsLocked()
  { return TryCall<"get_IsLocked", bool>(); }
};

// One officer tile on the officer assignment screen: in a seat, or in the list of officers to pick from.
struct OfficerAssignmentTileWidget : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.OfficerAssignment", "OfficerAssignmentTileWidget">;

  // Declared on Widget`1; null while the tile is unbound.
  Officer* Context()
  { return Get<"Context", Officer*>(); }
};

struct OfficerAssignmentViewContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.OfficerAssignment", "OfficerAssignmentViewContext">;

  // The ship whose crew the screen edits, as it was when the screen opened.
  FleetPlayerData* CurrentFleet()
  { return Field<"CurrentFleet", FleetPlayerData*>(); }
  bool ScreenDirty()
  { return Get<"ScreenDirty", bool>(); }
};

struct OfficerAssignmentViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.OfficerAssignment", "OfficerAssignmentViewController">;

  InputFieldWidget* inputField()
  { return Field<"_inputField", InputFieldWidget*>(); }
  GenericButtonWidget* officerPresetsButton()
  { return Field<"_officerPresetsButton", GenericButtonWidget*>(); }
  AssignOfficerCarouselWidget* assignOfficerCarouselWidget()
  { return Field<"_assignOfficerCarouselWidget", AssignOfficerCarouselWidget*>(); }
  // The funnel button that opens the filter panel.
  GenericButtonWidget* filterButton()
  { return Field<"_filterButton", GenericButtonWidget*>(); }
  // Every seat, captain first, then the bridge and below decks.
  il2cpp::Array<CrewTileHandler*>* crewTileHandlers()
  { return Field<"_crewTileHandlers", il2cpp::Array<CrewTileHandler*>*>(); }
  // The funnel panel's "Officer's Availability" toggles.
  BaseListContainer* filtersTogglesContainer()
  { return Field<"_filtersTogglesContainer", BaseListContainer*>(); }
  // The badge on the funnel button with the number of filters in use.
  unity::GameObject* filterAmountContainer()
  { return Field<"_filterAmountContainer", unity::GameObject*>(); }
  OfficerFilterContext* FilterContext()
  { return Get<"FilterContext", OfficerFilterContext*>(); }
  // m_context lives on the generic ViewController`1 base; field lookup walks the parents.
  OfficerAssignmentViewContext* context()
  { return Field<"m_context", OfficerAssignmentViewContext*>(); }

  // Puts `officer` in a seat, or empties it for null, as a click would: the officer list, stats, synergy and whether
  // the screen has changes to confirm all follow.
  bool AssignOfficerToCrewTile(CrewTileHandler* tile, Officer* officer)
  { return TryCall<"AssignOfficerToCrewTile", void(CrewTileHandler*, Officer*)>(tile, officer).succeeded; }
  // The Unselect All button: clears which seat is picked, leaving the officers in place.
  void UnselectAllButtonClicked()
  { Call<"UnselectAllButtonClicked">(); }
  // The funnel panel's own Reset: every ability off, and the ability toggles redrawn.
  void ResetAbilityFilters()
  { Call<"ResetAbilityFilters">(); }
  // Filters the officer list by name, as confirming the search box does.
  void TextSearchInputConfirmed(Il2CppString* text)
  { Call<"TextSearchInputConfirmed">(text); }
};

// The static comparers the officer lists sort with. Only looked up, for their methods.
using SortingPredicates = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Core", "SortingPredicates">;

struct SortFunction : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.Client.Core", "SortFunction">;

  // Func<object, object, int> delegates.
  il2cpp::Object* ascending()
  { return Field<"_ascending", il2cpp::Object*>(); }
  void SetAscending(Il2CppObject* value)
  { SetField<"_ascending">(value); }
  void SetDescending(Il2CppObject* value)
  { SetField<"_descending">(value); }
  void SetDisplayKey(Il2CppString* value)
  { SetField<"_displayKey">(value); }
};

// One entry in a list's sort menu.
struct ProcessingOption : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Sorting", "SortComparer/ProcessingOption">;

  Il2CppString* displayKey()
  { return Field<"_displayKey", Il2CppString*>(); }
  void SetDisplayKey(Il2CppString* value)
  { SetField<"_displayKey">(value); }
  SortFunction* sortingOption()
  { return Field<"_sortingOption", SortFunction*>(); }
  void SetSortingOption(SortFunction* value)
  { SetField<"_sortingOption">(value); }
};

// Builds the sort menus of the officer roster and the officer assignment screen.
struct OfficerSortGenerators : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Officers", "OfficerSortGenerators">;

  il2cpp::List<SortFunction*>* rosterSorters()
  { return Field<"_rosterSorters", il2cpp::List<SortFunction*>*>(); }
  il2cpp::List<ProcessingOption*>* rosterOptions()
  { return Field<"_rosterOptions", il2cpp::List<ProcessingOption*>*>(); }
  il2cpp::List<ProcessingOption*>* assignmentOptions()
  { return Field<"_assignmentOptions", il2cpp::List<ProcessingOption*>*>(); }
};

// The source explicitly qualifies these fields before creating managed menu
// entries. Missing default-returning setters must not publish an incomplete sorter.
inline bool OfficerSortFieldsAvailable()
{
  return SortFunction::Class::HasField<"_displayKey", Il2CppString*>()
         && SortFunction::Class::HasField<"_ascending", il2cpp::Object*>()
         && SortFunction::Class::HasField<"_descending", il2cpp::Object*>()
         && ProcessingOption::Class::HasField<"_displayKey", Il2CppString*>()
         && ProcessingOption::Class::HasField<"_sortingOption", SortFunction*>()
         && OfficerSortGenerators::Class::HasField<"_rosterSorters", il2cpp::List<SortFunction*>*>()
         && OfficerSortGenerators::Class::HasField<"_rosterOptions", il2cpp::List<ProcessingOption*>*>()
         && OfficerSortGenerators::Class::HasField<"_assignmentOptions", il2cpp::List<ProcessingOption*>*>();
}

// The officer roster's texts. Each names an officer by the id of its spec.
struct OfficersLocaleSettings : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Officers", "OfficersLocaleSettings">;

  // Such as "Kathryn Janeway" and "Janeway".
  LocaleTextContext* OfficerFullName()
  { return Get<"OfficerFullName", LocaleTextContext*>(); }
  LocaleTextContext* OfficerShortName()
  { return Get<"OfficerShortName", LocaleTextContext*>(); }
  // An officer's synergy group, such as "Voyager", by OfficerSpec::SynergyLocaId.
  LocaleTextContext* SynergyGroup()
  { return Get<"SynergyGroup", LocaleTextContext*>(); }
};

struct OfficerManager : MonoSingleton<OfficerManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Officers", "OfficerManager">;

  // Every saved officer preset, all loaded, whichever the Officer Presets screen has drawn.
  il2cpp::List<EntitySlot*>* PresetSlots()
  { return Get<"PresetSlots", il2cpp::List<EntitySlot*>*>(); }
  OfficersLocaleSettings* LocaleSettings()
  { return Get<"LocaleSettings", OfficersLocaleSettings*>(); }
};

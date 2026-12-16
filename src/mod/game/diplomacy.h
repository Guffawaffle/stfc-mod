#pragma once

#include "ui.h"

enum class AllianceDiplomacyStatus : int32_t {
  Neutral    = 0,
  Enemy      = 1,
  Friendly   = 2,
  Ally       = 3,
  Unfriendly = 4,
  Caution    = 5,
  Civil      = 6,
};

struct AllianceProfile : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "AllianceProfile">;

  AllianceDiplomacyStatus DiplomacyStatus()
  { return Get<"DiplomacyStatus", AllianceDiplomacyStatus>(); }
};

struct AllianceDiplomacyListItemWidget : Widget<AllianceProfile> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Alliances", "AllianceDiplomacyListItemWidget">;

  ImageSelector* DiplomacyIcon()
  { return Field<"_allianceDiplomacyIcon", ImageSelector*>(); }
};

struct GenericToggleWidget : unity::Component {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "GenericToggleWidget">;

  ImageSelector* ActionIcon()
  { return Field<"_showIcon", bool>() ? Field<"_actionIcon", ImageSelector*>() : nullptr; }
};

struct GenericToggleGroup : unity::Component {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.UI", "GenericToggleGroup">;

  il2cpp::Array<GenericToggleWidget*>* ToggleWidgets()
  {
    auto* source = Get<"ToggleWidgets", il2cpp::ArrayObject*>();
    return il2cpp::TryReferenceArray<GenericToggleWidget*>(source).value;
  }
};

struct AllianceDiplomacyStatusViewController : unity::Component {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Alliances", "AllianceDiplomacyStatusViewController">;

  GenericToggleGroup* StatusItemGroup()
  { return Field<"_statusItemGroup", GenericToggleGroup*>(); }
};

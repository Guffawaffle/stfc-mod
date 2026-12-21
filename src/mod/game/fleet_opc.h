#pragma once

// Native mining, cargo and HUD contracts shared by the ship panel and OPC indicators.
#include "fleet.h"

#include <unity/ui.h>

namespace fleet_opc_binding
{
struct Progress : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "ProgressData">;
  il2cpp::CallResult<double> Current()
  { return TryCall<"get_CurrentValue", double>(); }
  il2cpp::CallResult<double> Protected()
  { return TryCall<"get_MinValue", double>(); }
};
struct Hold : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "CargoHoldData">;
  ProgressData* Current()
  { return Get<"CurrentCargo", ProgressData*>(); }
  il2cpp::CallResult<Progress*> Unprotected()
  { return TryCall<"get_UnprotectedCargoProgress", Progress*>(); }
};
struct Mining : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "IMiningSlot">;
  il2cpp::CallResult<float> Speed()
  { return TryCall<"get_MiningSpeed", float>(); }
  il2cpp::CallResult<double> Mined()
  { return TryCall<"get_AmountMined", double>(); }
  il2cpp::CallResult<int64_t> Amount()
  { return TryCall<"get_Amount", int64_t>(); }
};
struct Timer : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "TimerWidget">;
};
struct StateWidget : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.HUD", "FleetStateWidget">;
};
struct FlagWidget : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.HUD", "FleetbarFlagWidget">;
};

inline il2cpp::CallResult<Hold*> Cargo(FleetPlayerData* fleet)
{ return fleet ? fleet->TryCall<"get_CargoHoldData", Hold*>() : il2cpp::CallResult<Hold*>{}; }
inline il2cpp::CallResult<Mining*> MiningData(FleetPlayerData* fleet)
{ return fleet ? fleet->TryCall<"get_MiningData", Mining*>() : il2cpp::CallResult<Mining*>{}; }
inline il2cpp::CallResult<FleetPlayerData*> Fleet(il2cpp::Object* widget, bool local_view)
{
  return !widget      ? il2cpp::CallResult<FleetPlayerData*>{}
         : local_view ? widget->TryCall<"get_fleet", FleetPlayerData*>()
                      : widget->TryCall<"get_Context", FleetPlayerData*>();
}
inline unity::Transform* Transform(il2cpp::Object* object)
{
  auto* component = object ? object->As<unity::Component>() : nullptr;
  return component ? component->transform() : nullptr;
}
template <typename T> T* NearestOwner(il2cpp::Object* object)
{
  // Pooled fleet widgets can change owners between refreshes. Include inactive
  // parents so a disabled widget can still clean up its previous artwork.
  auto* transform = Transform(object);
  auto* type      = transform ? T::Class::TypeObject() : nullptr;
  if (!type)
    return nullptr;
  const auto owner = transform->TryCall<"GetComponentInParent", T*>(type, true);
  return owner ? owner.value : transform->FindInParents<T>();
}
inline FleetBarViewController* Bar(il2cpp::Object* object)
{ return NearestOwner<FleetBarViewController>(object); }
inline unity::Transform* Body(il2cpp::Object* object)
{
  auto* view      = NearestOwner<FleetLocalViewController>(object);
  auto* transform = Transform(view);
  return transform ? transform->Find("BodyContainer") : nullptr;
}
inline unity::Transform* TimerAnchor(FleetLocalViewController* panel)
{
  auto* timer = panel ? panel->Field<"_timerWidget", Timer*>() : nullptr;
  return timer ? timer->transform() : nullptr;
}
inline unity::GameObject* ChildObject(unity::Transform* parent, std::string_view name)
{
  auto* child = parent ? parent->Find(name) : nullptr;
  return child ? child->gameObject() : nullptr;
}
inline void Name(il2cpp::Object* object, std::string_view name)
{
  if (object)
    (void)object->TryCall<"set_name", void>(il2cpp::NewString(name));
}
} // namespace fleet_opc_binding

struct CargoAnimator : unity::Behaviour {
  using Class = il2cpp::Class<"UnityEngine.AnimationModule", "UnityEngine", "Animator">;
};

// Digit.Client.Animation.AnimatorParameterInfo, passed by value to the game's SetParameter overload.
struct CargoAnimatorParameter {
  int32_t       hash;
  Il2CppObject* parameter;
};

struct CargoHoldWidget : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.FleetManagement", "CargoHoldWidget">;
  enum class State : int32_t { CargoEmpty = -1, CargoUnderProtected, CargoOverProtected, CargoFull };

  fleet_opc_binding::Hold* context()
  { return Field<"m_context", fleet_opc_binding::Hold*>(); }
  State state()
  { return Field<"_cargoState", State>(); }

  bool ShowFull(fleet_opc_binding::Hold* hold)
  {
    auto* animator = Field<"_animator", CargoAnimator*>();
    auto* amount   = Field<"_colouredAmountLocalizer", ColourTextLocalizer*>();
    auto* palette  = Field<"_protectedCargoStateTextColours", il2cpp::ArrayObject*>();
    if (!animator || !amount || !palette)
      return false;
    // The array binding alone doesn't check the element stride.
    using Color      = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Color">;
    const auto* type = il2cpp_class_get_type(palette->klass);
    if (!type || type->type != IL2CPP_TYPE_SZARRAY
        || !il2cpp::detail::ValueClassMatches(type->data.type, Color::Raw(), sizeof(unity::Color)))
      return false;
    const auto     colors = il2cpp::Items(reinterpret_cast<il2cpp::Array<unity::Color>*>(palette));
    constexpr auto full   = static_cast<int32_t>(State::CargoFull);
    if (colors.size() <= full)
      return false;
    const auto color = colors[full];
    const auto param = Field<"_protectedCargoStateParam", CargoAnimatorParameter>();
    using Extensions = il2cpp::Class<"Digit.Engine.AnimationUtilities.Runtime", "UnityEngine", "AnimatorExtensions">;
    if (!Extensions::Call<"SetParameter", bool>(animator, param, full))
      return false;
    if (!amount->TryCall<"SetColor", void>(color)) {
      Extensions::Call<"SetParameter", bool>(animator, param, static_cast<int32_t>(State::CargoOverProtected));
      return false;
    }
    if (context() != hold)
      return false;
    // Native redraws skip an unchanged state. Cache the visual we applied so the next ship can clear it.
    SetField<"_cargoState">(State::CargoFull);
    return true;
  }
};

// FleetsManager chooses one of these icons for each fleet bar item.
enum class FleetPipType : int32_t {
  None                         = 0,
  HasCargo                     = 1,
  CargoFull                    = 2,
  UpgradeAvailable             = 3,
  NoOfficers                   = 4,
  Damaged                      = 6,
  Destroyed                    = 7,
  WarpCharging                 = 8,
  Warping                      = 9,
  Impulse                      = 10,
  IdleInSpace                  = 11,
  Home                         = 12,
  Targeting                    = 13,
  InArmadaEligible             = 14,
  InArmadaNotEligible          = 15,
  CaptureNode                  = 16,
  CaptureNodeNoTakeover        = 17,
  CaptureNodeTakeoverJoined    = 18,
  InSoloArmadaEligible         = 19,
  InSoloArmadaNotEligible      = 20,
  InAssaultArmadaEligible      = 21,
  InAssaultArmadaNotEligible   = 22,
  InMtaEligible                = 23,
  InMtaNotEligible             = 24,
  InOutpost                    = 25,
  InOutpostArmadaEligible      = 26,
  InOutpostArmadaNotEligible   = 27,
  InCrossArmadaEligible        = 28,
  InCrossArmadaNotEligible     = 29,
  InGroupBossArmadaEligible    = 30,
  InGroupBossArmadaNotEligible = 31,
  InSoloBossArmadaEligible     = 32,
  InSoloBossArmadaNotEligible  = 33,
};

#pragma once

// Passive observations for the ability-timer study. No activation, timer ticks,
// metadata consumption, widget binding, or display repair happens here.
#include "fleet.h"
#include "hyperthermic_decay.h"
#include "navigation.h"

#include <unity/ui.h>

namespace ability_timer_science_binding
{
enum class EntityType : int32_t {
  Player        = 859804212,
  Ship          = 73015892,
  DeployedFleet = 2129559302,
};

template <il2cpp::Name Name, class Value, class Binding> il2cpp::CallResult<Value> Read(Binding* object)
{
  static auto* field =
      il2cpp::detail::ResolveField(Binding::Class::Raw(), Name.View(), il2cpp::detail::SlotOf<Value>(), false);
  return field ? il2cpp::CallResult<Value>{true, il2cpp::detail::ReadField<Value>(field, object)}
               : il2cpp::CallResult<Value>{};
}

struct Timer : TimerDataContext {
  il2cpp::CallResult<bool> TryShowTimerLabel()
  { return TryCall<"get_ShowTimerLabel", bool>(); }
  il2cpp::CallResult<int32_t> TryState()
  { return TryCall<"get_TimerState", int32_t>(); }
  il2cpp::CallResult<int32_t> TryType()
  { return TryCall<"get_TimerType", int32_t>(); }
  il2cpp::CallResult<bool> TryInfinite()
  { return TryCall<"get_IsInfinite", bool>(); }

  template <il2cpp::Name Name, class Value, class ManagedClass> il2cpp::CallResult<Value> TryValue()
  {
    const auto* getter = il2cpp::detail::Lookup<Timer>(*this, [](Il2CppClass* klass) {
      const auto* method = il2cpp::detail::MethodCall<Value()>::Resolve(klass, Name.View(), false);
      return method && il2cpp::detail::ValueClassMatches(method->return_type, ManagedClass::Raw(), sizeof(Value))
                 ? method
                 : nullptr;
    });
    return getter ? il2cpp::detail::TryInvoke<Value>(getter, this) : il2cpp::CallResult<Value>{};
  }

  il2cpp::CallResult<unity::TimeSpan> TryDuration()
  { return TryValue<"get_TotalDuration", unity::TimeSpan, il2cpp::Class<"mscorlib", "System", "TimeSpan">>(); }
  template <il2cpp::Name Name> il2cpp::CallResult<int64_t> TryDateTicks()
  {
    const auto value =
        TryValue<Name, hyperthermic_decay_binding::NativeDateTime, hyperthermic_decay_binding::DateTimeClass>();
    return value ? il2cpp::CallResult<int64_t>{true, value.value.Ticks()} : il2cpp::CallResult<int64_t>{};
  }
  il2cpp::CallResult<int64_t> TryStartTicks()
  { return TryDateTicks<"get_StartTime">(); }
  il2cpp::CallResult<int64_t> TryDueTicks()
  { return TryDateTicks<"get_DueTime">(); }
};

struct Effect : StatusEffect {
  il2cpp::CallResult<int32_t> TryEffectType()
  { return TryCall<"get_EffectType", int32_t>(); }
  il2cpp::CallResult<int64_t> TryEntityId()
  { return TryCall<"get_EntityId", int64_t>(); }
  il2cpp::CallResult<EntityType> TryEntityType()
  { return TryCall<"get_EntityType", EntityType>(); }
  il2cpp::CallResult<bool> TryInfinite()
  { return TryCall<"get_IsInfiniteStatus", bool>(); }
  il2cpp::CallResult<bool> TryComplete()
  { return TryCall<"get_IsTimerStateComplete", bool>(); }
  il2cpp::CallResult<Timer*> TryTimer()
  { return TryCall<"get_Timer", Timer*>(); }
};

struct AbilityProgressContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "AbilityButtonProgressContext">;
  il2cpp::Object* progress()
  { return Field<"ProgressData", il2cpp::Object*>(); }
  int32_t progressType()
  { return Field<"AbilityProgressTypeEnum", int32_t>(); }
  il2cpp::CallResult<il2cpp::Object*> TryProgress()
  { return Read<"ProgressData", il2cpp::Object*>(this); }
  il2cpp::CallResult<int32_t> TryProgressType()
  { return Read<"AbilityProgressTypeEnum", int32_t>(this); }
};

struct AbilityProgressWidget : Widget<AbilityProgressContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "AbilityButtonProgressWidget">;
  il2cpp::CallResult<AbilityProgressContext*> TryContext()
  { return TryCall<"get_Context", AbilityProgressContext*>(); }
  AbilityProgressContext* context()
  { return Context(); }
  unity::GameObject* cooldownLabel()
  { return Field<"_cooldownLabelObject", unity::GameObject*>(); }
  unity::GameObject* pointsLabel()
  { return Field<"_pointsLabelObject", unity::GameObject*>(); }
  il2cpp::Object* progressBar()
  { return Field<"_progressBarWidget", il2cpp::Object*>(); }
};

struct EffectsWidget : Widget<il2cpp::Object> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "ActiveAbilityEffectsWidget">;
  il2cpp::List<StatusEffect*>* buffs()
  { return Field<"_buffEffectDataContexts", il2cpp::List<StatusEffect*>*>(); }
  il2cpp::List<StatusEffect*>* debuffs()
  { return Field<"_debuffEffectDataContexts", il2cpp::List<StatusEffect*>*>(); }
  int32_t maxTimers()
  { return Field<"_maxTimersToDisplay", int32_t>(); }
  int32_t activatedAbilityType()
  { return Field<"_activatedAbilityType", int32_t>(); }
  il2cpp::Object* buffTimers()
  { return Field<"_buffTimerList", il2cpp::Object*>(); }
  il2cpp::Object* debuffTimers()
  { return Field<"_debuffTimerList", il2cpp::Object*>(); }
};

struct Panel : ShipActionPanelLocalViewController {
  il2cpp::CallResult<il2cpp::Array<AbilityProgressWidget*>*> TryProgressWidgets()
  {
    const auto observed = Read<"_buttonsProgressBarWidgets", il2cpp::ArrayObject*>(this);
    return observed ? il2cpp::TryReferenceArray<AbilityProgressWidget*>(observed.value)
                    : il2cpp::CallResult<il2cpp::Array<AbilityProgressWidget*>*>{};
  }
  il2cpp::Array<AbilityProgressWidget*>* progressWidgets()
  { return TryProgressWidgets().value; }
  EffectsWidget* effectsWidget()
  { return Field<"_activeAbilityEffectsWidget", EffectsWidget*>(); }
};

struct SimpleTimer : Widget<TimerDataContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "SimpleTimerWidget">;
  il2cpp::CallResult<TimerDataContext*> TryContext()
  { return TryCall<"get_Context", TimerDataContext*>(); }
  TextLocalizer* dynamicText()
  { return Field<"_dynamicText", TextLocalizer*>(); }
};

struct NavigationWidget : NavigationFleetWidget {
  template <il2cpp::Name Name> il2cpp::CallResult<TextLocalizer*> TryGlyph()
  { return Read<Name, TextLocalizer*>(this); }
};

struct UnityTime {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Time">;
  static il2cpp::CallResult<float> TryTimeScale()
  { return Class::TryCall<"get_timeScale", float>(); }
  static il2cpp::CallResult<float> TryRealtimeSinceStartup()
  { return Class::TryCall<"get_realtimeSinceStartup", float>(); }
};

struct Application {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Application">;
  static il2cpp::CallResult<Il2CppString*> TryVersion()
  { return Class::TryCall<"get_version", Il2CppString*>(); }
};

struct Cooldown : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "ActivatedAbilityCooldown">;
  il2cpp::CallResult<int32_t> TryAbilityType()
  { return TryCall<"get_ActivatedAbilityType", int32_t>(); }
  il2cpp::CallResult<int64_t> TryEntityId()
  { return TryCall<"get_EntityId", int64_t>(); }
  il2cpp::CallResult<EntityType> TryEntityType()
  { return TryCall<"get_EntityType", EntityType>(); }
  il2cpp::CallResult<bool> TryActive()
  { return TryCall<"get_IsCooldownActive", bool>(); }
  il2cpp::CallResult<bool> TryComplete()
  { return TryCall<"get_IsTimerStateComplete", bool>(); }
  il2cpp::CallResult<Timer*> TryTimer()
  { return TryCall<"get_Timer", Timer*>(); }
};

struct Manager : ActivatedAbilityManager {
  il2cpp::CallResult<bool> TryActiveEffects(EntityType type, int64_t id, il2cpp::List<StatusEffect*>*& effects)
  {
    effects = nullptr;
    return TryCall<"TryGetActiveStatusEffects", bool(EntityType, int64_t, il2cpp::List<StatusEffect*>*&)>(type, id,
                                                                                                          effects);
  }
  il2cpp::CallResult<int32_t> TryActiveStatusCount(int64_t id)
  { return TryCall<"GetActiveStatusCount", int32_t(int64_t)>(id); }
  il2cpp::CallResult<Timer*> TryCooldown(EntityType type, int64_t entity_id, int64_t ability_id)
  { return TryCall<"GetRemainingCooldownContext", Timer*(EntityType, int64_t, int64_t)>(type, entity_id, ability_id); }
  il2cpp::CallResult<EntityType> TryEntityType(int64_t ability_id)
  { return TryCall<"GetEntityType", EntityType(int64_t)>(ability_id); }
  il2cpp::CallResult<int32_t> TryAbilityType(int64_t ability_id)
  { return TryCall<"GetActivatedAbilityType", int32_t(int64_t)>(ability_id); }
  il2cpp::CallResult<StatusEffectType> TryEffectType(int64_t ability_id)
  { return TryCall<"GetStatusEffectType", StatusEffectType(int64_t)>(ability_id); }
};
} // namespace ability_timer_science_binding

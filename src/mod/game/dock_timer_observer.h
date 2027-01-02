#pragma once

#include "hyperthermic_decay.h"

#include <functional>
#include <vector>

namespace dock_timer_binding
{
using Ref        = settings_binding::ReferenceObject;
namespace native = hyperthermic_decay_binding;

struct AbilityService : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Services", "ActivatedAbilityService">;
};
struct AbilityEvents : il2cpp::Object {
  using Class =
      il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Events", "ActivatedAbilityEventsContainer">;
};
struct BuffEvents : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Services", "BuffEventsContainer">;
};
using StatusEvents = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Events", "StatusEffectEvents">;

// The action panel passes the ship instance to the cooldown service. The effects
// widget passes the fleet ID to that same entity type.
constexpr int32_t kDeployedFleet = 2129559302;

template <typename T> bool VisitList(il2cpp::Object* list, auto visit)
{
  auto  root = il2cpp::GcHandle::Strong(list);
  auto* data = root.Get<il2cpp::List<T*>>();
  if (!data || !native::IsManagedListOf<T>(*data))
    return false;
  const auto count = data->template TryCall<"get_Count", int32_t>();
  if (!count || count.value < 0)
    return false;
  for (int32_t i = 0; i < count.value; ++i) {
    const auto item = data->template TryCall<"get_Item", T*>(i);
    if (!item || !item.value || !visit(item.value))
      return false;
  }
  return true;
}

inline bool Roster(FleetsManager* fleets, auto visit)
{
  const auto list = fleets->TryCall<"GetAllPlayerFleets", Ref*()>();
  return list && VisitList<FleetPlayerData>(list.value, visit);
}

// Compare server deadlines, never two rounded readings of RemainingTime.
inline bool VisitTimer(il2cpp::Object* value, int64_t now, auto visit)
{
  if (!value)
    return true;
  auto  root  = il2cpp::GcHandle::Strong(value);
  auto* timer = root.Get<TimerDataContext>();
  if (!timer)
    return false;
  const auto infinite = timer->TryCall<"get_IsInfinite", bool()>();
  if (!infinite || infinite.value)
    return infinite.succeeded;
  using Date         = game_time::DateTime;
  const auto* method = il2cpp::detail::Lookup<TimerDataContext>(*timer, [](Il2CppClass* klass) {
    return il2cpp::detail::MethodCall<Date()>::Resolve(klass, "get_DueTime", false);
  });
  if (!method || !il2cpp::detail::ValueClassMatches(method->return_type, native::DateTimeClass::Raw(), sizeof(Date)))
    return false;
  const auto due = il2cpp::detail::TryInvoke<Date>(method, timer);
  return due && (due.value.Ticks() <= now || visit(due.value.Ticks()));
}

inline bool CopyIds(il2cpp::ArrayObject* ids, std::vector<int64_t>& out)
{
  auto        root  = il2cpp::GcHandle::Strong(ids);
  auto*       array = root.Get<il2cpp::Array<int64_t>>();
  const auto* type  = array && ids->klass ? il2cpp_class_get_type(ids->klass) : nullptr;
  if (!type || type->type != IL2CPP_TYPE_SZARRAY
      || !il2cpp::detail::ExactScalarMatches(type->data.type, IL2CPP_TYPE_I8))
    return false;
  for (size_t i = 0; i < array->size(); ++i)
    if ((*array)[i] > 0)
      out.push_back((*array)[i]);
  return true;
}

inline bool AbilityIds(ActivatedAbilityManager* manager, FleetPlayerData* fleet, std::vector<int64_t>& out)
{
  il2cpp::ArrayObject* ids   = nullptr;
  const auto           found = manager->TryCall<"TryGetActivatedAbilityIds", bool>(fleet, std::ref(ids));
  return found && (!found.value || CopyIds(ids, out));
}

inline bool VisitCooldowns(ActivatedAbilityManager* manager, int64_t ship, const std::vector<int64_t>& ids, int64_t now,
                           auto visit, size_t& queries, ShipActionPanelLocalViewController* panel = nullptr)
{
  for (const int64_t id : ids) {
    ++queries;
    auto record = [&](int64_t due) {
      const auto type = manager->TryCall<"GetActivatedAbilityType", int32_t(int64_t)>(id);
      if (!type)
        return false;
      visit(type.value, due);
      return true;
    };
    if (panel) {
      const auto timer = panel->TryRemainingCooldown(id);
      if (!timer || !VisitTimer(timer.value, now, record))
        return false;
    } else {
      const auto timer =
          manager->TryCall<"GetRemainingCooldownContext", Ref*(int32_t, int64_t, int64_t)>(kDeployedFleet, ship, id);
      if (!timer || !VisitTimer(timer.value, now, record))
        return false;
    }
  }
  return true;
}

inline bool VisitEffects(ActivatedAbilityManager* manager, FleetPlayerData* fleet, int64_t fleet_id, int64_t now,
                         auto visit)
{
  auto read = [&](StatusEffect* effect) {
    const auto active = effect->TryIsStatusActive();
    if (!active || !active.value)
      return active.succeeded;
    const auto type = effect->TryEffectType();
    if (!type || type.value == StatusEffectType::MirrorUniverseTimer)
      return type.succeeded;
    const auto timer = effect->TryCall<"get_Timer", Ref*()>();
    return timer && timer.value && VisitTimer(timer.value, now, [&](int64_t due) {
             visit(static_cast<int32_t>(type.value), due);
             return true;
           });
  };
  Ref*       list   = nullptr;
  const auto active = manager->TryCall<"TryGetActiveStatusEffects", bool>(kDeployedFleet, fleet_id, std::ref(list));
  if (!active || (active.value && !VisitList<StatusEffect>(list, read)))
    return false;
  list              = nullptr;
  const auto legacy = fleet->TryCall<"TryGetActiveStatusEffects", bool>(std::ref(list));
  return legacy && (!legacy.value || VisitList<StatusEffect>(list, read));
}

inline bool VisitMetadata(ActivatedAbilityManager* manager, int64_t fleet_id, int64_t now, auto visit)
{
  // Defaulting the final argument consumes the game's pending entry.
  Ref*       value = nullptr;
  const auto found =
      manager->TryCall<"TryGetActiveAbilityMetaData", bool>(kDeployedFleet, fleet_id, std::ref(value), false);
  if (!found || !found.value)
    return found.succeeded;
  auto  root     = il2cpp::GcHandle::Strong(value);
  auto* metadata = root.Get<il2cpp::Object>();
  if (!metadata)
    return false;
  const auto active = metadata->TryCall<"get_IsTimerActive", bool()>();
  if (!active || !active.value)
    return active.succeeded;
  const auto timer = metadata->TryCall<"get_Timer", Ref*()>();
  const auto id    = metadata->TryCall<"get_AbilityId", int64_t()>();
  return id && timer && timer.value && VisitTimer(timer.value, now, [&](int64_t due) {
           visit(id.value, due);
           return true;
         });
}

inline bool VisitTimedBuff(native::BuffData* buff, int64_t now, auto visit)
{
  const auto expiry = buff->TryExpiryTicks();
  if (!expiry || !expiry.value || *expiry.value <= now)
    return expiry.succeeded;
  const auto expired = buff->TryHasExpired();
  if (!expired || expired.value)
    return expired.succeeded;
  const auto id = buff->TryId();
  return id && visit(id.value, *expiry.value);
}
} // namespace dock_timer_binding

#pragma once

#include "features/dock_timer_state.h"
#include "game/hyperthermic_decay.h"

namespace dock_timer::art
{
namespace native = hyperthermic_decay_binding;

struct Request {
  const char* source{};
  std::string key;
};

inline std::string Pattern(ImageSelector* selector)
{
  static const bool available = ImageSelector::Class::HasField<"m_identifier", Il2CppString*>();
  if (!available || !unity::Alive(selector))
    return {};
  auto* value = selector->Field<"m_identifier", Il2CppString*>();
  return value ? il2cpp::ToUtf8(value) : std::string{};
}

// Read only the template's format string. The live panel's bound ship, sprite,
// timer, tooltip and input handlers never become part of a dock row.
inline std::string EffectIcon(native::AbilityTimers* timers, int64_t type)
{
  if (!unity::Alive(timers))
    return {};
  static const bool available = native::ActiveEffectWidget::Class::HasField<"_iconSelector", ImageSelector*>();
  if (!available)
    return {};
  auto*      settings = timers->Settings();
  const auto category = unity::Alive(settings) ? settings->Category(static_cast<StatusEffectType>(type))
                                               : il2cpp::CallResult<std::optional<native::AbilityCategory>>{};
  const bool debuff   = category && category.value == native::AbilityCategory::Debuff;
  auto*      prefab   = timers->Template(debuff);
  auto*      widget   = prefab ? native::ActiveEffectWidget::Find(prefab) : nullptr;
  if (!unity::Alive(widget))
    return {};
  return IconKey(Pattern(widget->Field<"_iconSelector", ImageSelector*>()), type);
}

inline std::string AutomaticIcon(int64_t id)
{
  const auto manager = native::TryCurrentManager();
  if (!manager || !unity::Alive(manager.value))
    return {};
  const auto found = manager.value->TryUserBuff(id);
  if (!found || !found.value)
    return {};
  const auto art = found.value->TryCall<"get_ArtId", int64_t()>();
  if (!art || art.value <= 0)
    return {};
  static const bool available = native::AutoBuffWidget::Class::HasField<"_iconImage", ImageSelector*>();
  const auto        source    = native::TryAutoBuffTemplate();
  if (!available || !source || !unity::Alive(source.value.object))
    return {};
  auto* widget = source.value.object->GetComponent<native::AutoBuffWidget>();
  if (!unity::Alive(widget))
    return {};
  return IconKey(Pattern(widget->Field<"_iconImage", ImageSelector*>()), art.value);
}

// Same authored button context as ActiveAbilityWidget. Status effects and
// activated abilities are different enums even when their numbers coincide.
inline std::string ButtonIcon(native::AbilitySettings* settings, const Row& row)
{
  if (!unity::Alive(settings) || row.kind == Kind::Automatic)
    return {};
  enum class ActivatedType : int32_t {};
  native::AbilityStyle* style = nullptr;
  const auto found = row.kind == Kind::Cooldown ? settings->TryCall<"TryGetStyleContextAbilityType", bool>(
                                                      static_cast<ActivatedType>(row.timer.type), std::ref(style))
                                                : settings->TryCall<"TryGetStyleContextByStatusEffect", bool>(
                                                      static_cast<StatusEffectType>(row.timer.type), std::ref(style));
  if (!found || !found.value || !style)
    return {};
  const auto context = style->TryCall<"get_ActionPanelButtonContext", GenericButtonContext*>();
  if (!context || !context.value)
    return {};
  const auto key = context.value->TryCall<"get_ActionIconIdentifier", Il2CppString*>();
  return key && key.value ? il2cpp::ToUtf8(key.value) : std::string{};
}

inline Request Resolve(const Row& row)
{
  if (row.kind == Kind::Automatic)
    return {"buff", AutomaticIcon(row.timer.type)};

  // The manager is available even when another ship owns the action panel.
  auto*             manager = ActivatedAbilityManager::Existing();
  static const bool available =
      ActivatedAbilityManager::Class::HasField<"_shipAbilitiesSettings", native::AbilitySettings*>();
  auto* settings = available && unity::Alive(manager)
                       ? manager->Field<"_shipAbilitiesSettings", native::AbilitySettings*>()
                       : nullptr;
  if (row.kind == Kind::Cooldown && unity::Alive(settings))
    if (auto key = ButtonIcon(settings, row); !key.empty())
      return {"ability", std::move(key)};

  auto  actions = native::FleetActions();
  auto* panel   = native::AbilityTimers::FromActions(actions.Get<ShipActionPanelLocalViewController>());
  if (row.kind == Kind::Effect) {
    if (auto key = EffectIcon(panel, row.timer.type); !key.empty())
      return {"effect", std::move(key)};
    auto  owner   = native::LoadedShipManagement();
    auto* managed = native::AbilityTimers::FromManageShip(owner.Get<ShipManagementViewController>());
    if (auto key = EffectIcon(managed, row.timer.type); !key.empty())
      return {"effect", std::move(key)};
  }
  if (unity::Alive(panel) && (!unity::Alive(settings) || row.kind == Kind::Cooldown))
    settings = panel->Settings();
  return {row.kind == Kind::Cooldown ? "ability" : "effect-style", ButtonIcon(settings, row)};
}
} // namespace dock_timer::art

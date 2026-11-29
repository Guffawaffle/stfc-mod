// Science-only observation of native ability cooldowns, effects and their UI.
// Nothing here activates an ability, ticks a timer, binds a widget or repairs UI.
#include "features/ability_timer_science.h"
#include "config.h"
#include "features/ability_timer_science_trace.h"
#include "features/features.h"

#include "game/ability_timer_science.h"

#include <unity/application.h>
#include <unity/tracker.h>

#include <chrono>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace
{
namespace ability_timer_probe
{
  namespace binding = ability_timer_science_binding;
  using Event       = diagnostics::Event;

  struct Roots {
    std::vector<il2cpp::GcHandle> values;
    template <class T> T*         Keep(T* value)
    {
      if (!value)
        return nullptr;
      values.push_back(il2cpp::GcHandle::Strong(value));
      return values.back().Get<T>();
    }
    template <class T> T* Keep(il2cpp::CallResult<T*> value)
    { return value ? Keep(value.value) : nullptr; }
  };

  uint64_t sample = 0;

  Event Make(std::string type)
  { return {std::move(type), {{"sample", sample}, {"frame", int64_t{unity::Time::frameCount()}}}}; }

  template <class T> void Value(Event& event, std::string name, il2cpp::CallResult<T> value)
  {
    diagnostics::Scalar scalar;
    if (value) {
      if constexpr (std::is_same_v<T, unity::TimeSpan>)
        scalar = value.value.ticks;
      else if constexpr (std::is_enum_v<T>)
        scalar = int64_t{std::to_underlying(value.value)};
      else if constexpr (std::is_integral_v<T> && !std::is_same_v<T, bool>)
        scalar = int64_t{value.value};
      else
        scalar = value.value;
    }
    event.fields.push_back({std::move(name), std::move(scalar)});
  }

  void Ui(Event& event, const std::string& prefix, il2cpp::Object* object, Roots& roots)
  {
    event.fields.push_back({prefix + "_present", object != nullptr});
    if (!object)
      return;
    Value(event, prefix + "_active", object->TryCall<"get_isActiveAndEnabled", bool>());
    auto* go = roots.Keep(object->TryCall<"get_gameObject", unity::GameObject*>());
    if (go)
      Value(event, prefix + "_hierarchy_active", go->TryActiveInHierarchy());
  }

  void GameObjectState(Event& event, const std::string& prefix, unity::GameObject* go)
  {
    event.fields.push_back({prefix + "_present", go != nullptr});
    if (go) {
      Value(event, prefix + "_active_self", go->TryCall<"get_activeSelf", bool>());
      Value(event, prefix + "_hierarchy_active", go->TryActiveInHierarchy());
    }
  }

  void Timer(Roots& roots, binding::Timer* timer, std::string owner, int64_t slot, int64_t ability_id = 0)
  {
    auto event = Make("timer");
    event.fields.insert(
        event.fields.end(),
        {{"owner", std::move(owner)}, {"slot", slot}, {"ability_id", ability_id}, {"present", timer != nullptr}});
    if (timer) {
      Value(event, "remaining_ticks", timer->TryRemainingTime());
      Value(event, "duration_ticks", timer->TryDuration());
      Value(event, "start_ticks", timer->TryStartTicks());
      Value(event, "due_ticks", timer->TryDueTicks());
      Value(event, "show_label", timer->TryShowTimerLabel());
      Value(event, "state", timer->TryState());
      Value(event, "type", timer->TryType());
      Value(event, "infinite", timer->TryInfinite());
    }
    ability_timer_science::Submit(std::move(event));
  }

  void Effects(Roots& roots, il2cpp::List<StatusEffect*>* list, const std::string& owner)
  {
    auto event = Make("effect_list");
    event.fields.push_back({"owner", owner});
    const auto count = list ? list->TryCall<"get_Count", int32_t>() : il2cpp::CallResult<int32_t>{};
    Value(event, "count", count);
    ability_timer_science::Submit(std::move(event));
    if (!count || count.value < 0)
      return;
    for (int32_t index = 0; index < count.value; ++index) {
      auto* effect = static_cast<binding::Effect*>(roots.Keep(list->TryCall<"get_Item", StatusEffect*>(index)));
      auto  row    = Make("effect");
      row.fields.insert(row.fields.end(), {{"owner", owner}, {"slot", int64_t{index}}, {"present", effect != nullptr}});
      if (effect) {
        Value(row, "effect_type", effect->TryEffectType());
        Value(row, "entity_type", effect->TryEntityType());
        Value(row, "active", effect->TryIsStatusActive());
        Value(row, "infinite", effect->TryInfinite());
        Value(row, "complete", effect->TryComplete());
        Value(row, "remaining_ticks", effect->TryRemainingTimespan());
      }
      ability_timer_science::Submit(std::move(row));
      if (effect)
        Timer(roots, roots.Keep(effect->TryTimer()), owner + "_effect", index);
    }
  }

  void TimerWidgets(Roots& roots, il2cpp::Object* container, const std::string& owner)
  {
    auto* go      = container ? roots.Keep(container->TryCall<"get_gameObject", unity::GameObject*>()) : nullptr;
    auto* widgets = go ? roots.Keep(go->GetComponentsInChildren<binding::SimpleTimer>(true)) : nullptr;
    auto  event   = Make("timer_widgets");
    event.fields.push_back({"owner", owner});
    Ui(event, "container", container, roots);
    Value(event, "count",
          widgets ? il2cpp::CallResult<int64_t>{true, static_cast<int64_t>(widgets->size())}
                  : il2cpp::CallResult<int64_t>{});
    ability_timer_science::Submit(std::move(event));
    if (!widgets)
      return;
    for (size_t index = 0; index < widgets->size(); ++index) {
      auto* widget = roots.Keep((*widgets)[index]);
      auto  row    = Make("timer_widget");
      row.fields.insert(row.fields.end(), {{"owner", owner}, {"slot", static_cast<int64_t>(index)}});
      Ui(row, "widget", widget, roots);
      auto* label = widget ? roots.Keep(widget->dynamicText()) : nullptr;
      Ui(row, "text", label, roots);
      if (label) {
        const auto text = label->TryCall<"CurrentText", Il2CppString*>();
        row.fields.push_back(
            {"text", text && text.value ? diagnostics::Scalar{il2cpp::ToUtf8(text.value)} : diagnostics::Scalar{}});
      }
      ability_timer_science::Submit(std::move(row));
      auto* timer = widget ? static_cast<binding::Timer*>(roots.Keep(widget->TryContext())) : nullptr;
      Timer(roots, timer, owner + "_widget", index);
    }
  }

  void Panel(Roots& roots, binding::Panel* panel, binding::Manager* manager)
  {
    const auto ids       = panel->TryAbilityIds();
    auto*      abilities = roots.Keep(ids);
    auto*      buttons   = roots.Keep(panel->TryButtons());
    auto*      progress  = roots.Keep(panel->TryProgressWidgets());
    auto       event     = Make("panel");
    Ui(event, "panel", panel, roots);
    Value(event, "active_effect", panel->TryCall<"HasShipAnActiveAbilityWithActiveEffect", bool>());
    Value(event, "has_effects", panel->TryCall<"HasActiveStatusEffects", bool>());
    Value(event, "only_hidden_effects", panel->TryCall<"HasOnlyHiddenActiveStatusEffects", bool>());
    event.fields.insert(event.fields.end(),
                        {{"abilities_readable", static_cast<bool>(ids)},
                         {"ability_count", abilities ? static_cast<int64_t>(abilities->size()) : int64_t{-1}},
                         {"button_count", buttons ? static_cast<int64_t>(buttons->size()) : int64_t{-1}},
                         {"progress_count", progress ? static_cast<int64_t>(progress->size()) : int64_t{-1}}});
    ability_timer_science::Submit(std::move(event));
    if (abilities) {
      for (size_t index = 0; index < abilities->size(); ++index) {
        const auto id  = (*abilities)[index];
        auto       row = Make("ability");
        row.fields.insert(row.fields.end(), {{"slot", static_cast<int64_t>(index)}, {"ability_id", id}});
        auto* button  = buttons && index < buttons->size() ? roots.Keep((*buttons)[index]) : nullptr;
        auto* context = button ? roots.Keep(button->TryCall<"get_Context", GenericButtonContext*>()) : nullptr;
        Ui(row, "button", button, roots);
        if (context)
          Value(row, "interactable", context->TryCall<"get_Interactable", bool>());
        if (manager) {
          Value(row, "ability_type", manager->TryAbilityType(id));
          Value(row, "effect_type", manager->TryEffectType(id));
          Value(row, "entity_type", manager->TryEntityType(id));
        }
        auto* widget = progress && index < progress->size() ? roots.Keep((*progress)[index]) : nullptr;
        Ui(row, "progress", widget, roots);
        auto*      data = widget ? roots.Keep(widget->TryContext()) : nullptr;
        const auto kind = data ? data->TryProgressType() : il2cpp::CallResult<int32_t>{};
        Value(row, "progress_type", kind);
        if (widget) {
          GameObjectState(row, "cooldown_label", roots.Keep(widget->cooldownLabel()));
          GameObjectState(row, "points_label", roots.Keep(widget->pointsLabel()));
        }
        ability_timer_science::Submit(std::move(row));
        auto* cooldown = static_cast<binding::Timer*>(roots.Keep(panel->TryRemainingCooldown(id)));
        Timer(roots, cooldown, "panel_cooldown", index, id);
        if (data && kind && kind.value == 0) {
          auto* observed_progress = roots.Keep(data->TryProgress());
          Timer(roots, static_cast<binding::Timer*>(observed_progress), "button_progress", index, id);
        }
        if (widget)
          TimerWidgets(roots, widget, "button_" + std::to_string(index));
      }
    }
    auto* effects = roots.Keep(panel->effectsWidget());
    auto  row     = Make("effects_widget");
    Ui(row, "widget", effects, roots);
    if (effects) {
      row.fields.push_back({"max_timers", int64_t{effects->maxTimers()}});
      row.fields.push_back({"ability_type", int64_t{effects->activatedAbilityType()}});
    }
    ability_timer_science::Submit(std::move(row));
    if (effects) {
      Effects(roots, roots.Keep(effects->buffs()), "card_buffs");
      Effects(roots, roots.Keep(effects->debuffs()), "card_debuffs");
      TimerWidgets(roots, effects, "card_effects");
    }
  }

  template <il2cpp::Name Name> void Glyph(Roots& roots, binding::NavigationWidget* widget, const char* name)
  {
    auto event = Make("system_glyph");
    event.fields.push_back({"glyph", std::string{name}});
    const auto observed = widget->template TryGlyph<Name>();
    event.fields.push_back({"readable", static_cast<bool>(observed)});
    auto* glyph = roots.Keep(observed);
    Ui(event, "glyph", glyph, roots);
    if (glyph) {
      const auto text = glyph->template TryCall<"CurrentText", Il2CppString*>();
      event.fields.push_back(
          {"text", text && text.value ? diagnostics::Scalar{il2cpp::ToUtf8(text.value)} : diagnostics::Scalar{}});
    }
    ability_timer_science::Submit(std::move(event));
  }

  void Frame()
  {
    static Throttle throttle(std::chrono::seconds(1));
    if (!throttle.Due())
      return;
    static const bool initialized = [] {
      const auto version = binding::Application::TryVersion();
      ability_timer_science::Init(version && version.value ? il2cpp::ToUtf8(version.value) : "unavailable");
      return true;
    }();
    if (!ability_timer_science::Recording())
      return;
    ++sample;
    Roots      roots;
    auto*      bar        = roots.Keep(unity::Newest<FleetBarViewController>());
    auto*      controller = bar ? roots.Keep(bar->TryPanel()) : nullptr;
    auto*      fleet      = controller ? roots.Keep(controller->TryCall<"get_fleet", FleetPlayerData*>()) : nullptr;
    const auto id         = fleet ? fleet->TryId() : il2cpp::CallResult<int64_t>{};
    auto*      panel   = controller ? static_cast<binding::Panel*>(roots.Keep(controller->TryActionPanel())) : nullptr;
    auto*      manager = static_cast<binding::Manager*>(roots.Keep(ActivatedAbilityManager::Existing()));
    auto       event   = Make("snapshot");
    Value(event, "fleet_id", id);
    Value(event, "fleet_state",
          fleet ? fleet->TryCall<"get_CurrentState", FleetState>() : il2cpp::CallResult<FleetState>{});
    Value(event, "server_ticks", hyperthermic_decay_binding::TryServerTicks());
    Value(event, "unity_time_scale", binding::UnityTime::TryTimeScale());
    Value(event, "unity_realtime_s", binding::UnityTime::TryRealtimeSinceStartup());
    event.fields.push_back({"section", int64_t{std::to_underlying(Hub::CurrentSection())}});
    event.fields.insert(event.fields.end(),
                        {{"bar_present", bar != nullptr},
                         {"panel_present", panel != nullptr},
                         {"manager_present", manager != nullptr},
                         {"ability_button_recovery_enabled", Config::Get().patches.abilitybuttonrecoveryhooks},
                         {"object_tracker_enabled", Config::Get().patches.objecttracker},
                         {"label_hooks_enabled", Config::Get().patches.zoomhooks}});
    ability_timer_science::Submit(std::move(event));
    if (!fleet || !id || id.value <= 0)
      return;
    il2cpp::List<StatusEffect*>* native_effects = nullptr;
    const auto                   native =
        fleet->TryCall<"TryGetActiveStatusEffects", bool(il2cpp::List<StatusEffect*>*&)>(native_effects);
    auto result = Make("native_effects");
    Value(result, "found", native);
    if (manager)
      Value(result, "manager_count", manager->TryActiveStatusCount(id.value));
    ability_timer_science::Submit(std::move(result));
    Effects(roots, native ? roots.Keep(native_effects) : nullptr, "fleet_model");
    if (panel)
      Panel(roots, panel, manager);
    // Label discovery traverses the existing registry only every five seconds.
    if (sample % 5 == 0) {
      auto  label  = AbilityTimerScienceLabel(id.value);
      auto* widget = static_cast<binding::NavigationWidget*>(label.Get<NavigationFleetWidget>());
      auto  row    = Make("system_label");
      Ui(row, "widget", widget, roots);
      ability_timer_science::Submit(std::move(row));
      if (widget) {
        TimerWidgets(roots, widget, "system_label");
        Glyph<"_supportStatusGlyph">(roots, widget, "support");
        Glyph<"_regularSysWideBuffStatusGlyph">(roots, widget, "system_buff");
        Glyph<"_supremeSysWideBuffStatusGlyph">(roots, widget, "supreme_buff");
        Glyph<"_warShieldStatusGlyph">(roots, widget, "war_shield");
        Glyph<"_autoBuffsStatusGlyph">(roots, widget, "auto_buffs");
        Glyph<"_enhancedStatusGlyph">(roots, widget, "enhanced");
        auto*                        deployed = roots.Keep(widget->TryCall<"get_Context", FleetDeployedData*>());
        il2cpp::List<StatusEffect*>* deployed_effects = nullptr;
        const auto                   found =
            deployed
                ? deployed->TryCall<"TryGetActiveStatusEffects", bool(il2cpp::List<StatusEffect*>*&)>(deployed_effects)
                : il2cpp::CallResult<bool>{};
        auto model = Make("system_model");
        Value(model, "found", found);
        ability_timer_science::Submit(std::move(model));
        Effects(roots, found ? roots.Keep(deployed_effects) : nullptr, "system_model");
      }
    }
    auto  end                = Make("snapshot_end");
    auto* current_controller = bar ? roots.Keep(bar->TryPanel()) : nullptr;
    auto* current_fleet =
        current_controller ? roots.Keep(current_controller->TryCall<"get_fleet", FleetPlayerData*>()) : nullptr;
    auto* current_panel = current_controller ? roots.Keep(current_controller->TryActionPanel()) : nullptr;
    end.fields.push_back({"selection_consistent", bar == unity::Newest<FleetBarViewController>()
                                                      && current_controller == controller && current_fleet == fleet
                                                      && current_panel == panel});
    ability_timer_science::Submit(std::move(end));
  }
} // namespace ability_timer_probe
} // namespace

const Feature kAbilityTimerScience{
    "AbilityTimerScience",       nullptr, nullptr, ability_timer_probe::Frame, InstallRequirement::kOptional,
    ability_timer_science::Reset};

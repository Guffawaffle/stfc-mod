#pragma once
#include "native_datetime.h"

// Read the game's current automatic buffs and active abilities. No service creation,
// scene discovery, network requests, or combat-history reconstruction.
#include "fleet.h"
#include "settings.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string_view>
#include <type_traits>

namespace hyperthermic_decay_binding
{
struct BuffData;
using BuffList = il2cpp::List<BuffData*>;

using DateTimeClass = il2cpp::Class<"mscorlib", "System", "DateTime">;
using NativeDateTime = game_time::DateTime;

struct DateTimeUtils {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.Networking.Core", "DateTimeUtils">;
};

// Native HasExpired uses this server-adjusted clock, rather than the PC clock.
inline il2cpp::CallResult<int64_t> TryServerTicks()
{
  static const auto* getter = [] {
    const auto* method =
        il2cpp::detail::MethodCall<NativeDateTime()>::Resolve(DateTimeUtils::Class::Raw(), "get_UtcNow", true);
    return method
                   && il2cpp::detail::ValueClassMatches(method->return_type, DateTimeClass::Raw(),
                                                        sizeof(NativeDateTime))
               ? method
               : nullptr;
  }();
  if (!getter)
    return {};
  const auto value = il2cpp::detail::TryInvoke<NativeDateTime>(getter, nullptr);
  return value ? il2cpp::CallResult<int64_t>{true, value.value.Ticks()} : il2cpp::CallResult<int64_t>{};
}

struct BuffData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "BuffData">;

  il2cpp::CallResult<int64_t> TryId()
  { return TryCall<"get_Id", int64_t>(); }
  il2cpp::CallResult<int32_t> TryRank()
  { return TryCall<"get_Rank", int32_t>(); }
  il2cpp::CallResult<double> TryValue()
  { return TryCall<"get_Value", double>(); }
  il2cpp::CallResult<bool> TryHasExpired()
  { return TryCall<"get_HasExpired", bool>(); }

  il2cpp::CallResult<std::optional<int64_t>> TryExpiryTicks()
  {
    using Expiry       = il2cpp::Nullable<NativeDateTime>;
    static auto* field = [] {
      auto* candidate = il2cpp::detail::ResolveField(Class::Raw(), "<ExpiresAt>k__BackingField",
                                                     il2cpp::detail::SlotOf<Expiry>(), false);
      return candidate
                     && il2cpp::detail::NullableLayoutMatches(candidate->type, DateTimeClass::Raw(), sizeof(Expiry),
                                                              alignof(Expiry), offsetof(Expiry, has_value),
                                                              offsetof(Expiry, value))
                 ? candidate
                 : nullptr;
    }();
    if (!field)
      return {};
    // Client 275's generated getter only reads this backing field. Qualify the
    // exact Nullable<DateTime> storage before copying it; no box or aggregate
    // return ABI is needed. Metadata drift remains an unavailable observation.
    const auto expiry = il2cpp::detail::ReadField<Expiry>(field, this);
    if (!expiry.has_value)
      return {true, std::nullopt};
    return {true, expiry.value.Ticks()};
  }
};

// The game's complete Manage Ship buff widget. Context binding/release must use
// the virtual object overload: Widget<BuffData> also exposes a typed overload.
struct AutoBuffWidget : Widget<BuffData> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ShipManagement", "ShipAutoBuffWidget">;

  unity::GameObject* gameObject()
  {
    auto* component = As<unity::Component>();
    return component ? component->gameObject() : nullptr;
  }
  unity::RectTransform* Rect()
  {
    auto* component = As<unity::Component>();
    auto* transform = component ? component->transform() : nullptr;
    return transform ? transform->As<unity::RectTransform>() : nullptr;
  }
  il2cpp::CallResult<void> TryBind(BuffData* data)
  {
    auto* widget = As<UntypedWidget>();
    if (!widget || !data)
      return {};
    const auto bound = widget->TryBindContext(nullptr, data);
    return bound && Context() == data ? il2cpp::CallResult<void>{true} : il2cpp::CallResult<void>{};
  }
  // Only for an owned clone, after each native bind. Keep the selector, center
  // Image and its raycast target alive for the native click/tooltip path; the
  // timer ring is a separate Image. Overlay labels must not receive raycasts.
  il2cpp::CallResult<void> TryMuteCenterIcon()
  {
    auto  selector_root = il2cpp::GcHandle::Strong(Field<"_iconImage", ImageSelector*>());
    auto* selector      = selector_root.Get<ImageSelector>();
    if (!unity::Alive(selector))
      return {};
    auto  image_root = il2cpp::GcHandle::Strong(selector->Target());
    auto* image      = image_root.Get<unity::Image>();
    auto  timer_root = il2cpp::GcHandle::Strong(Field<"_timerImage", unity::Image*>());
    auto* timer      = timer_root.Get<unity::Image>();
    if (!unity::Alive(image) || !unity::Alive(timer) || image == timer)
      return {};
    const auto observed = image->TryCall<"get_color", unity::Color>();
    if (!observed)
      return {};
    if (observed.value.a == 0.0f)
      return {true};
    auto color = observed.value;
    color.a    = 0.0f;
    if (!image->TryCall<"set_color", void(unity::Color)>(color))
      return {};
    const auto muted = image->TryCall<"get_color", unity::Color>();
    return muted && muted.value.a == 0.0f ? il2cpp::CallResult<void>{true} : il2cpp::CallResult<void>{};
  }
  il2cpp::CallResult<void> TryRelease()
  {
    auto* widget = As<UntypedWidget>();
    return widget ? widget->TryReleaseContext() : il2cpp::CallResult<void>{};
  }
};

struct AutoBuffList : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "DynamicListContainer">;
};

struct AutoBuffTemplate {
  unity::GameObject* object = nullptr;
  // Zero means unavailable geometry, not an absent prefab. The consumer can
  // choose a layout fallback without assigning a gameplay meaning to it.
  float width = 0;
};

struct SectionDirector : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Sections", "SectionDirectorBase">;
};
struct ShipDetailsDirector : SectionDirector {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "ShipManagementDetailsSectionDirector">;
};
struct SectionRegistry : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Sections", "SectionDirectorMemoryManager">;
};
struct ScreenLoader : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "GenericLoadAndShowUI">;
};
struct ScreenResource : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Engine.AssetBundle.Runtime", "Digit.Client.AssetBundles", "AssetBundleResource">;
};
struct SectionDictionary : il2cpp::Object {
};

inline bool SectionDictionaryClass(const il2cpp::Object& object)
{
  return il2cpp::detail::Lookup<SectionDictionary>(object, [](Il2CppClass* klass) {
    using IdClass = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Sections", "SectionID">;
    if (!klass || il2cpp_class_is_valuetype(klass)
        || std::strcmp(il2cpp_class_get_namespace(klass), "System.Collections.Generic")
        || std::strcmp(il2cpp_class_get_name(klass), "Dictionary`2"))
      return false;
    const auto* contains = il2cpp::detail::MethodCall<bool(SectionID)>::Resolve(klass, "ContainsKey", false);
    const auto* item     = il2cpp::detail::MethodCall<SectionDirector*(SectionID)>::Resolve(klass, "get_Item", false);
    return contains && item && il2cpp::detail::ExactScalarMatches(contains->return_type, IL2CPP_TYPE_BOOLEAN)
           && !contains->parameters[0]->byref && !item->parameters[0]->byref
           && il2cpp_class_from_type(contains->parameters[0]) == IdClass::Raw()
           && il2cpp_class_from_type(item->parameters[0]) == IdClass::Raw()
           && il2cpp_class_from_type(item->return_type) == SectionDirector::Class::Raw();
  });
}

// Reads the exact Manage Ship section's already-loaded prefab, including its
// inactive components. Never opens a screen, loads an asset, creates a director,
// scans scene objects, or refreshes a native list. A cold/unloaded section is
// unavailable, not proof that its prefab or native buff widget is absent.
// Keep the owner alive while obtaining either of its timer templates.
inline il2cpp::GcHandle LoadedShipManagement()
{
  static auto* instance = [] {
    auto* klass = SectionRegistry::Class::Raw();
    auto* field = klass ? il2cpp_class_get_field_from_name(klass, "_instance") : nullptr;
    return field && settings_binding::Reference(field->type) && (field->type->attrs & FIELD_ATTRIBUTE_STATIC)
                   && il2cpp_class_from_type(field->type) == klass
               ? field
               : nullptr;
  }();
  if (!instance)
    return {};
  // get_Instance constructs the registry when absent. Read the existing static
  // reference without calling that allocating Instance getter.
  SectionRegistry* existing = nullptr;
  il2cpp_field_static_get_value(instance, &existing);
  auto  registry_root = il2cpp::GcHandle::Strong(existing);
  auto* registry      = registry_root.Get<SectionRegistry>();
  if (!registry)
    return {};
  const auto sections        = registry->TryCall<"get_SectionIDToBase", settings_binding::ReferenceObject*>();
  auto       dictionary_root = il2cpp::GcHandle::Strong(sections ? sections.value : nullptr);
  auto*      dictionary      = dictionary_root.Get<SectionDictionary>();
  if (!dictionary || !SectionDictionaryClass(*dictionary))
    return {};
  const auto contains = dictionary->TryCall<"ContainsKey", bool(SectionID)>(SectionID::ShipManagement_Details);
  if (!contains || !contains.value)
    return {};
  const auto section = dictionary->TryCall<"get_Item", SectionDirector*(SectionID)>(SectionID::ShipManagement_Details);
  auto       director_root = il2cpp::GcHandle::Strong(section ? section.value : nullptr);
  auto*      base_director = director_root.Get<SectionDirector>();
  auto*      director      = base_director ? base_director->As<ShipDetailsDirector>() : nullptr;
  if (!unity::Alive(director))
    return {};
  auto  loader_root = il2cpp::GcHandle::Strong(director->Field<"_loadAndShow", ScreenLoader*>());
  auto* loader      = loader_root.Get<ScreenLoader>();
  if (!unity::Alive(loader))
    return {};
  const auto resource         = loader->TryCall<"get_Resource", ScreenResource*>();
  auto       resource_root    = il2cpp::GcHandle::Strong(resource ? resource.value : nullptr);
  auto*      current_resource = resource_root.Get<ScreenResource>();
  if (!current_resource)
    return {};
  const auto loaded        = current_resource->TryCall<"get_LoadedResource", unity::GameObject*>();
  auto       loaded_root   = il2cpp::GcHandle::Strong(loaded ? loaded.value : nullptr);
  auto*      loaded_object = loaded_root.Get<il2cpp::Object>();
  auto*      loaded_prefab = loaded_object ? loaded_object->As<unity::GameObject>() : nullptr;
  if (!unity::Alive(loaded_prefab))
    return {};
  auto* owner_type = ShipManagementViewController::Class::TypeObject();
  if (!owner_type)
    return {};
  const auto controller =
      loaded_prefab->TryCall<"GetComponentInChildren", ShipManagementViewController*>(owner_type, true);
  return il2cpp::GcHandle::Strong(controller ? controller.value : nullptr);
}

inline il2cpp::CallResult<AutoBuffTemplate> TryAutoBuffTemplate()
{
  auto  owner_root = LoadedShipManagement();
  auto* owner      = owner_root.Get<ShipManagementViewController>();
  if (!unity::Alive(owner))
    return {};
  auto  list_root = il2cpp::GcHandle::Strong(owner->Field<"_autoBuffsList", AutoBuffList*>());
  auto* list      = list_root.Get<AutoBuffList>();
  if (!unity::Alive(list))
    return {};
  const auto acquired = list->TryCall<"get_Template", unity::GameObject*>();
  if (!acquired)
    return {};
  auto       prefab_root = il2cpp::GcHandle::Strong(acquired.value);
  auto*      prefab      = prefab_root.Get<unity::GameObject>();
  const auto width       = prefab ? list->TryCall<"get_TemplateWidth", float>() : il2cpp::CallResult<float>{};
  return {true, {prefab, width ? width.value : 0.0f}};
}

// The active ability lists use StatusEffect, not the BuffData used by
// ShipAutoBuffWidget. Only individual timer templates may be cloned. The live
// panel and its lists belong to the game and already have event subscriptions.
struct ActiveEffectWidget : Widget<StatusEffect> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "ActiveEffectWidget">;

  static ActiveEffectWidget* Find(unity::GameObject* source)
  {
    auto* type = Class::TypeObject();
    return type && unity::Alive(source) ? source->Call<"GetComponentInChildren", ActiveEffectWidget*>(type, true)
                                        : nullptr;
  }

  using TimerRead = il2cpp::CallResult<settings_binding::ReferenceObject*>;
  static TimerRead TryTimer(StatusEffect* effect)
  { return effect->TryCall<"get_Timer", settings_binding::ReferenceObject*>(); }

  // The game can reuse the same status and timer for a different effect type.
  struct Binding {
    StatusEffectType type{StatusEffectType::Invalid};
    il2cpp::GcHandle effect, timer;
    bool             timer_known{};

    bool Capture(StatusEffectType kind, StatusEffect* status, TimerRead clock)
    {
      type        = kind;
      effect      = il2cpp::GcHandle::Strong(status);
      timer       = il2cpp::GcHandle::Strong(clock.value);
      timer_known = clock.succeeded;
      return effect && (!clock.value || timer);
    }

    bool Matches(StatusEffectType kind, StatusEffect* status, TimerRead clock) const
    { return type == kind && effect.Get() == status && timer_known == clock.succeeded && timer.Get() == clock.value; }

    // Two unavailable reads may keep an icon on screen, but cannot authorize
    // replacing its tooltip. A successful null read is a real timerless effect.
    bool CanRefresh(StatusEffect* status, TimerRead clock) const
    { return clock.succeeded && Matches(type, status, clock); }
  };

  il2cpp::Object* Tooltip()
  { return Field<"_tooltip", settings_binding::ReferenceObject*>(); }

  bool RefreshTooltip(il2cpp::Object* trigger, StatusEffect* effect);

  bool HasCountdown()
  {
    auto* clock = Field<"_simpleTimerWidget", unity::Component*>();
    return unity::Alive(clock) && unity::ActiveAndEnabled(clock);
  }

  bool Bind(StatusEffect* effect)
  {
    auto* widget = As<UntypedWidget>();
    return widget && effect && widget->TryBindContext(nullptr, effect) && Context() == effect;
  }
};

template <typename T> inline bool IsManagedListOf(const il2cpp::Object& object)
{
  return il2cpp::detail::Lookup<il2cpp::List<T*>>(object, [](Il2CppClass* klass) {
    if (!klass || il2cpp_class_is_valuetype(klass)
        || std::strcmp(il2cpp_class_get_namespace(klass), "System.Collections.Generic")
        || std::strcmp(il2cpp_class_get_name(klass), "List`1"))
      return false;
    auto* field = il2cpp::detail::ResolveField(klass, "_items", il2cpp::detail::SlotOf<il2cpp::ArrayObject*>(), false);
    const auto* type    = field ? field->type : nullptr;
    const auto* element = type && !type->byref && type->type == IL2CPP_TYPE_SZARRAY ? type->data.type : nullptr;
    return element && !element->byref && il2cpp_class_from_type(element) == T::Class::Raw();
  });
}

enum class AbilityCategory : int32_t { Utility = 0, Buff = 1, Debuff = 2 };

struct AbilityStyle : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "VisualStyleContext">;
};

struct AbilitySettings : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "ActivatedShipAbilitiesSettings">;

  // A private destination selects the native builder's ValueCopy path, which
  // copies the parameters instead of sharing a template's parameter array.
  il2cpp::GcHandle BuildTooltip(StatusEffect* effect)
  {
    auto  root  = il2cpp::GcHandle::Strong(il2cpp::New<LocaleTextContext>());
    auto* entry = root.Get<LocaleTextContext>();
    if (!entry)
      return {};
    const auto built = TryCall<"TryBuildEffectTooltipEntry", bool>(effect, std::ref(entry));
    if (!built || !built.value || !entry)
      return {};
    if (entry != root.Get())
      root = il2cpp::GcHandle::Strong(entry);
    auto* text = root.Get<LocaleTextContext>();
    if (!text || !text->TryCall<"set_OverrideBaseIdentifier", void>(true))
      return {};
    return root;
  }

  // A known style is required before creating an icon for a fleet-only status.
  // Distinguish a missing style from an unavailable lookup.
  il2cpp::CallResult<std::optional<AbilityCategory>> Category(StatusEffectType type)
  {
    AbilityStyle* style = nullptr;
    const auto    found = TryCall<"TryGetStyleContextByStatusEffect", bool>(type, std::ref(style));
    if (!found)
      return {};
    if (!found.value)
      return {true, std::nullopt};
    auto  root    = il2cpp::GcHandle::Strong(style);
    auto* current = root.Get<AbilityStyle>();
    if (!current)
      return {};
    const auto category = current->TryCall<"get_AbilityEffectCategory", AbilityCategory>();
    if (!category || category.value < AbilityCategory::Utility || category.value > AbilityCategory::Debuff)
      return {};
    return {true, category.value};
  }
};

inline bool ActiveEffectWidget::RefreshTooltip(il2cpp::Object* trigger, StatusEffect* effect)
{
  if (!trigger || !effect || Tooltip() != trigger || Context() != effect)
    return false;
  auto* settings = Field<"_abilitiesSettings", AbilitySettings*>();
  if (!unity::Alive(settings))
    return false;
  auto entry = settings->BuildTooltip(effect);
  return entry && unity::Alive(this) && Context() == effect && Tooltip() == trigger && unity::Alive(trigger)
         && trigger->TryCall<"set_Description", void>(entry.Get<LocaleTextContext>());
}

struct AbilityTimers : Widget<il2cpp::Object> {
  using Class   = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "ActiveAbilityEffectsWidget">;
  using Effects = il2cpp::List<StatusEffect*>;

  AbilitySettings* Settings()
  { return Field<"_shipAbilitiesSettings", AbilitySettings*>(); }

  static bool VisitTypes(settings_binding::ReferenceObject* list, auto visit)
  {
    auto  root    = il2cpp::GcHandle::Strong(list);
    auto* effects = root.Get<Effects>();
    if (!effects || !IsManagedListOf<StatusEffect>(*effects))
      return false;
    const auto count = effects->TryCall<"get_Count", int32_t>();
    if (!count || count.value < 0)
      return false;
    for (int32_t i = 0; i < count.value; ++i) {
      const auto item = effects->TryCall<"get_Item", StatusEffect*>(i);
      if (!item)
        return false;
      if (!item.value)
        continue;
      const auto type = item.value->TryEffectType();
      if (!type)
        return false;
      visit(type.value);
    }
    return true;
  }

  // This query works even when the action panel has no data context.
  static bool VisitFleet(FleetPlayerData* fleet, auto visit)
  {
    settings_binding::ReferenceObject* list = nullptr;
    const auto found = fleet->TryCall<"TryGetActiveStatusEffects", bool>(std::ref(list));
    return found && (!found.value || VisitTypes(list, visit));
  }

  // The matched panel can supply native group and ordering information.
  // Never transfer a panel's StatusEffect object into our display.
  bool VisitDisplayed(auto visit)
  {
    for (bool debuff : {false, true}) {
      using Reference = settings_binding::ReferenceObject*;
      auto* list = debuff ? Field<"_debuffEffectDataContexts", Reference>() : Field<"_buffEffectDataContexts", Reference>();
      if (list && !VisitTypes(list, [&](StatusEffectType type) { visit(type, debuff); }))
        return false;
    }
    return true;
  }

  unity::GameObject* Template(bool debuff)
  {
    auto* list = debuff ? Field<"_debuffTimerList", AutoBuffList*>() : Field<"_buffTimerList", AutoBuffList*>();
    if (!unity::Alive(list))
      return nullptr;
    auto* source = list->Call<"get_Template", unity::GameObject*>();
    return unity::Alive(ActiveEffectWidget::Find(source)) ? source : nullptr;
  }

  static AbilityTimers* FromManageShip(ShipManagementViewController* owner)
  { return unity::Alive(owner) ? owner->Field<"_abilityTimersWidget", AbilityTimers*>() : nullptr; }

  static AbilityTimers* FromActions(ShipActionPanelLocalViewController* actions)
  { return unity::Alive(actions) ? actions->Field<"_activeAbilityEffectsWidget", AbilityTimers*>() : nullptr; }
};

inline il2cpp::GcHandle FleetActions()
{
  auto* bar = unity::Newest<FleetBarViewController>();
  if (!unity::Alive(bar))
    return {};
  const auto panel = bar->TryPanel();
  if (!panel || !unity::Alive(panel.value))
    return {};
  const auto actions = panel.value->TryActionPanel();
  return actions && unity::Alive(actions.value) ? il2cpp::GcHandle::Strong(actions.value) : il2cpp::GcHandle{};
}

// GetRemainingCooldown reads IFleetsContext.CurrentFleet from the canvas.
// LocalViewController.Context is a separate binding and can be empty.
inline std::string_view CooldownOwnerError(ShipActionPanelLocalViewController* panel, FleetPlayerData* selected,
                                           int64_t ship)
{
  if (!unity::Alive(panel) || !selected)
    return "panel";
  // Require a managed reference before resolving IFleetsContext on its runtime class.
  const auto      context = panel->TryCall<"get_CanvasContext", settings_binding::ReferenceObject*()>();
  il2cpp::Object* canvas  = context ? context.value : nullptr;
  if (!canvas)
    return "canvas";
  const auto current = canvas->TryCall<"get_CurrentFleet", FleetPlayerData*()>();
  if (!current || !current.value)
    return "current_fleet";
  if (current.value != selected)
    return "fleet_changed";
  if (selected->ShipInstanceId() != ship)
    return "ship_changed";
  return {};
}

struct CooldownRead {
  std::string_view error;
  size_t           scanned{}, timers{}, failed{}, reused{};

  bool Complete() const
  { return error.empty() && !failed; }
};

// Sample the timer itself. The ability's effect, percentage progress and
// button interactability are independent of the remaining cooldown.
template <typename Cached = std::nullptr_t>
inline CooldownRead VisitCooldowns(ShipActionPanelLocalViewController* panel, FleetPlayerData* selected, int64_t ship,
                                   auto visit, Cached cached = nullptr)
{
  CooldownRead read{CooldownOwnerError(panel, selected, ship)};
  if (!read.error.empty())
    return read;
  const auto ids = panel->TryAbilityIds();
  if (!ids)
    return {"ids_metadata"};
  if (!ids.value)
    return {"ids_missing"};
  auto root = il2cpp::GcHandle::Strong(ids.value);
  if (!root)
    return {"ids_root"};
  for (size_t i = 0; i < ids.value->size(); ++i) {
    const auto id = (*ids.value)[i];
    if (id <= 0)
      continue;
    ++read.scanned;
    if constexpr (!std::is_same_v<Cached, std::nullptr_t>) {
      if (const auto ticks = cached(id); ticks && *ticks > 0) {
        ++read.timers;
        ++read.reused;
        visit(id, i, *ticks, false);
        continue;
      }
    }
    const auto result = panel->TryRemainingCooldown(id);
    auto       timer  = result ? il2cpp::GcHandle::Strong(result.value) : il2cpp::GcHandle{};
    if (!timer) {
      read.failed += !result || result.value != nullptr;
      continue;
    }
    auto*      data      = timer.Get<TimerDataContext>();
    const auto infinite  = data->TryCall<"get_IsInfinite", bool()>();
    const auto remaining = data->TryRemainingTime();
    if (!infinite || !remaining) {
      ++read.failed;
      continue;
    }
    ++read.timers;
    visit(id, i, remaining.value.ticks, infinite.value);
  }
  if (read.scanned)
    read.error = CooldownOwnerError(panel, selected, ship);
  return read;
}

// Borrow just the sprite from the corresponding button. Never clone its input handlers.
inline unity::Sprite* CooldownSprite(ShipActionPanelLocalViewController* panel, size_t slot, int64_t ability)
{
  if (!unity::Alive(panel))
    return nullptr;
  const auto ids     = panel->TryAbilityIds();
  const auto buttons = panel->TryButtons();
  if (!ids || !ids.value || slot >= ids.value->size() || (*ids.value)[slot] != ability || !buttons || !buttons.value
      || slot >= buttons.value->size())
    return nullptr;
  auto*             button    = (*buttons.value)[slot];
  static const bool available = GenericButtonWidget::Class::HasField<"_actionIcon", ImageSelector*>();
  auto* selector = available && unity::Alive(button) ? button->Field<"_actionIcon", ImageSelector*>() : nullptr;
  auto* image    = unity::Alive(selector) ? selector->Target() : nullptr;
  if (!unity::Alive(image))
    return nullptr;
  auto* sprite = image->overrideSprite();
  return unity::Alive(sprite) ? sprite : image->sprite();
}

struct Service : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Services", "BuffService">;
};

// Only a qualified List<T> revision can establish that an index is reusable.
// Missing metadata falls back to enumeration on every sample.
inline std::optional<int32_t> BuffListRevision(BuffList* list)
{
  auto* field = il2cpp::detail::Lookup<BuffList>(*list, [](Il2CppClass* klass) {
    auto* candidate = il2cpp::detail::ResolveField(klass, "_version", il2cpp::detail::SlotOf<int32_t>(), false);
    return candidate && il2cpp::detail::ExactScalarMatches(candidate->type, IL2CPP_TYPE_I4) ? candidate : nullptr;
  });
  if (!field)
    return std::nullopt;
  return il2cpp::detail::ReadField<int32_t>(field, list);
}

struct Manager : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Buffs", "BuffsManager">;

  il2cpp::CallResult<Service*> TryExistingService()
  {
    struct CachedService {
      Service* service = nullptr;
    };
    static auto* field =
        il2cpp::detail::ResolveField(Class::Raw(), "_cachedService", il2cpp::detail::SlotOf<CachedService>(), false);
    static const bool qualified = [] {
      auto* type = field && field->type && !field->type->byref ? il2cpp_class_from_type(field->type) : nullptr;
      if (!type || !il2cpp_class_is_valuetype(type) || il2cpp::ClassName(type) != "Digit.Client.UI.CachedService`1")
        return false;
      uint32_t alignment = 0;
      if (il2cpp_class_value_size(type, &alignment) != sizeof(CachedService))
        return false;
      auto* cached = il2cpp::detail::ResolveField(type, "_cachedService", il2cpp::detail::SlotOf<Service*>(), false);
      return cached && cached->offset == sizeof(Il2CppObject);
    }();
    if (!qualified)
      return {};
    auto* service = il2cpp::detail::ReadField<CachedService>(field, this).service;
    return !service || service->As<Service>() ? il2cpp::CallResult<Service*>{true, service}
                                              : il2cpp::CallResult<Service*>{};
  }

  // ShipManagementViewController.UpdateAutoBuffs uses this fleet-filtered list.
  il2cpp::GcHandle ShipBuffs(FleetPlayerData* fleet)
  {
    const auto list = TryCall<"GetActiveAutoBuffs", settings_binding::ReferenceObject*(FleetPlayerData*)>(fleet);
    if (!list || !list.value || !IsManagedListOf<BuffData>(*list.value))
      return {};
    return il2cpp::GcHandle::Strong(list.value);
  }

  // Diagnostic comparison only. A failed lookup must never become an observed removal.
  il2cpp::CallResult<BuffData*> TryUserBuff(int64_t id)
  {
    BuffData*  value = nullptr;
    const auto found = TryCall<"TryGetActiveUserBuff", bool(int64_t, BuffData*&)>(id, value);
    if (!found || (found.value && !value))
      return {};
    return {true, found.value ? value : nullptr};
  }

  il2cpp::CallResult<bool> TryAppliesTo(BuffData* buff, FleetPlayerData* fleet)
  {
    auto* data     = buff->As<IBuffData>();
    auto* comparer = fleet->As<IBuffComparer>();
    if (!data || !comparer)
      return {};
    return TryCall<"AreAllBuffConditionsMet", bool(IBuffData*, IBuffComparer*)>(data, comparer);
  }

  // The three known Actian effects are controlled independently of Manage Ship.
  bool AppliesTo(BuffData* buff, FleetPlayerData* fleet)
  {
    const auto result = TryAppliesTo(buff, fleet);
    return result && result.value;
  }

  // The returned list is borrowed. Root it while traversing; any retained buff
  // needs its own root, held through the native widget's unbind lifecycle.
  // A missing baseline is unavailable, not an observed empty buff set.
  il2cpp::CallResult<BuffList*> TryActiveBuffs()
  {
    // The native facade looks up an existing registry service and warms its
    // own cache. It never constructs services or requests server data.
    const auto value = TryCall<"GetAllActiveUserBuffs", settings_binding::ReferenceObject*>();
    if (!value || !value.value || !IsManagedListOf<BuffData>(*value.value))
      return {};
    auto list_root = il2cpp::GcHandle::Strong(value.value);
    if (!list_root)
      return {};
    const auto service = TryExistingService();
    auto       root    = il2cpp::GcHandle::Strong(service ? service.value : nullptr);
    if (!root)
      return {};
    auto*      current = root.Get<Service>();
    const auto ready   = current->TryCall<"HasData", bool>();
    if (!ready || !ready.value)
      return {};
    return {true, reinterpret_cast<BuffList*>(value.value)};
  }
};

inline il2cpp::CallResult<Manager*> TryCurrentManager()
{ return settings_binding::ExistingSingleton<Manager>(); }
} // namespace hyperthermic_decay_binding

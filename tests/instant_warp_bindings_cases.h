#pragma once

// Included after the controlled runtime and fleet fragment. Exercises the
// production prompt, click-intent and label owner, not another policy model.
#include "../src/mod/features/instant_warp.cc"

namespace
{
struct InstantWarpPopupObject {
  Il2CppObject  header;
  Il2CppObject* widget = nullptr;
};
struct InstantWarpWidgetObject {
  Il2CppObject  header;
  Il2CppObject* context = nullptr;
  Il2CppObject* button  = nullptr;
};
struct InstantWarpContextObject {
  Il2CppObject  header;
  bool          instant = true;
  Il2CppObject* course  = nullptr;
  bool          out_of_range = false;
  Il2CppObject* costs        = nullptr;
};
struct InstantWarpTextObject {
  Il2CppObject  header;
  bool          overridden = false;
  Il2CppString* text       = nullptr;
};
std::vector<std::unique_ptr<std::byte[]>> instant_warp_strings;
Il2CppString*                             InstantWarpString(std::string_view text)
{
  auto  storage = std::make_unique<std::byte[]>(sizeof(Il2CppString) + text.size() * sizeof(Il2CppChar));
  auto* value   = reinterpret_cast<Il2CppString*>(storage.get());
  reinterpret_cast<Il2CppObject*>(value)->klass = &string_class.klass;
  value->length                                 = static_cast<int32_t>(text.size());
  std::copy(text.begin(), text.end(), value->chars);
  instant_warp_strings.push_back(std::move(storage));
  return value;
}
Il2CppObject*         instant_warp_fleet          = nullptr;
Il2CppObject*         instant_warp_selected_fleet = nullptr;
Il2CppObject*         instant_warp_indexed_fleet  = nullptr;
bool                  instant_warp_fleet_throws = false, instant_warp_lookup_throws = false;
int                   instant_warp_lookup_calls = 0, instant_warp_selected_reads = 0;
int64_t               instant_warp_lookup_id = 0;
std::function<void()> instant_warp_lookup_read;
Il2CppObject          instant_warp_hull{};
Il2CppString*         instant_warp_name = nullptr;
int  instant_warp_regular = 0, instant_warp_jump = 0, instant_warp_overrides = 0, instant_warp_clears = 0;
bool instant_warp_text_throws = false, instant_warp_set_throws = false;
std::function<void()> instant_warp_name_read;
std::function<void()> instant_warp_context_read;
Il2CppObject*         InstantWarpFleet(Il2CppObject*, const MethodInfo*)
{
  if (instant_warp_fleet_throws)
    throw Il2CppExceptionWrapper(&thrown);
  return instant_warp_fleet;
}
Il2CppObject* InstantWarpSelectedFleet(Il2CppObject*, const MethodInfo*)
{
  ++instant_warp_selected_reads;
  return instant_warp_selected_fleet;
}
Il2CppObject* InstantWarpFleetById(Il2CppObject*, int64_t id, const MethodInfo*)
{
  ++instant_warp_lookup_calls;
  instant_warp_lookup_id = id;
  if (instant_warp_lookup_throws)
    throw Il2CppExceptionWrapper(&thrown);
  if (instant_warp_lookup_read)
    instant_warp_lookup_read();
  return instant_warp_indexed_fleet;
}
Il2CppObject* InstantWarpFleetByIndex(Il2CppObject*, int32_t, const MethodInfo*)
{ throw std::runtime_error("course fleet ID was incorrectly used as a fleet index"); }
Il2CppObject  instant_warp_manager{};
Il2CppObject* InstantWarpManager(const MethodInfo*)
{ return &instant_warp_manager; }
int64_t InstantWarpNodeId(Il2CppObject*, const MethodInfo*)
{ return 9007199254740995LL; }
Il2CppObject* InstantWarpHull(Il2CppObject*, const MethodInfo*)
{ return &instant_warp_hull; }
int64_t InstantWarpLoca(Il2CppObject*, const MethodInfo*)
{ return 123; }
void          InstantWarpLocaleCtor(LocaleTextContext*, Il2CppString*, Il2CppString*, const MethodInfo*) {}
Il2CppString* InstantWarpLocalise(LocaleTextContext*, bool, int32_t, const MethodInfo*)
{
  if (instant_warp_name_read)
    instant_warp_name_read();
  return instant_warp_name;
}
CoursePromptPopupDataContext* InstantWarpContext(CoursePromptPopupWidget* widget, const MethodInfo*)
{
  auto* context =
      reinterpret_cast<CoursePromptPopupDataContext*>(reinterpret_cast<InstantWarpWidgetObject*>(widget)->context);
  if (instant_warp_context_read)
    instant_warp_context_read();
  return context;
}
float                 warp_duration  = 0;
int                   duration_reads = 0;
bool                  jump_enabled = true, can_afford = true;
std::function<void()> on_cost_check;
float                 InstantWarpDuration(Il2CppObject*, const MethodInfo*)
{
  ++duration_reads;
  return warp_duration;
}
bool InstantWarpEnabled(Il2CppObject*, const MethodInfo*)
{ return jump_enabled; }
bool InstantWarpAffordable(Il2CppObject* costs, const MethodInfo*)
{
  if (on_cost_check)
    on_cost_check();
  return costs && can_afford;
}
void InstantWarpRegular(CoursePromptPopupWidget*, const MethodInfo*)
{ ++instant_warp_regular; }
void InstantWarpJump(CoursePromptPopupWidget*, const MethodInfo*)
{ ++instant_warp_jump; }
Il2CppString* InstantWarpCurrentText(TextLocalizer* label, const MethodInfo*)
{
  if (instant_warp_text_throws)
    throw Il2CppExceptionWrapper(&thrown);
  return reinterpret_cast<InstantWarpTextObject*>(label)->text;
}
void InstantWarpOverrideText(TextLocalizer* label, Il2CppString* text, const MethodInfo*)
{
  if (instant_warp_set_throws)
    throw Il2CppExceptionWrapper(&thrown);
  ++instant_warp_overrides;
  auto* value       = reinterpret_cast<InstantWarpTextObject*>(label);
  value->overridden = true;
  value->text       = text;
}
void InstantWarpClearText(TextLocalizer* label, const MethodInfo*)
{
  ++instant_warp_clears;
  auto* value       = reinterpret_cast<InstantWarpTextObject*>(label);
  value->overridden = false;
  value->text       = InstantWarpString("Set Course");
}

void InstantWarpNativeCases(std::string_view mode)
{
  auto& popup_class =
      Define("Digit.Prime.ObjectViewer", "CoursePromptPopupViewController", IL2CPP_TYPE_CLASS, &object_class);
  auto& widget_class = Define("Digit.Prime.Navigation", "CoursePromptPopupWidget", IL2CPP_TYPE_CLASS, &object_class);
  auto& context_class =
      Define("Digit.Prime.Navigation", "CoursePromptPopupDataContext", IL2CPP_TYPE_CLASS, &object_class);
  auto& label_class     = Define("Digit.Client.UI", "TextLocalizer", IL2CPP_TYPE_CLASS, &unity_object_class);
  auto& hull_class      = Define("Digit.PrimeServer.Models", "HullSpec", IL2CPP_TYPE_CLASS, &object_class);
  auto& localizer_class = Define("Digit.Client.Localization", "Localizer", IL2CPP_TYPE_CLASS, &object_class);
  auto& fleets_class = Define("Digit.Prime.FleetManagement", "FleetsManager", IL2CPP_TYPE_CLASS, &unity_object_class);
  auto& button_class    = Define("Digit.Client.UI", "GenericButtonContext", IL2CPP_TYPE_CLASS, &object_class);
  auto& resources       = Define("", "ResourcesUtilities", IL2CPP_TYPE_CLASS, &object_class);
  AddField(widget_class, "_instantWarpButtonContext", button_class, offsetof(InstantWarpWidgetObject, button));
  AddField(context_class, "IsOutOfWarpRange", bool_class, offsetof(InstantWarpContextObject, out_of_range));
  AddField(context_class, "InstantWarpCost", object_class, offsetof(InstantWarpContextObject, costs));
  AddMethod(button_class, "get_Interactable", reinterpret_cast<void*>(&InstantWarpEnabled), T(bool_class), {});
  AddProperty(button_class, "Interactable", button_class.methods.back());
  AddMethod(resources, "CanAfford", reinterpret_cast<void*>(&InstantWarpAffordable), T(bool_class), {T(object_class)},
            METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddMethod(warp_course_class, "get_TotalDuration", reinterpret_cast<void*>(&InstantWarpDuration), T(float_class), {});
  AddField(popup_class, "_coursePromptPopupWidget", widget_class, offsetof(InstantWarpPopupObject, widget));
  AddField(context_class, "HasInstantWarp", bool_class, offsetof(InstantWarpContextObject, instant));
  AddField(context_class, "CourseData", warp_course_class, offsetof(InstantWarpContextObject, course));
  AddField(label_class, "_textOverride", mode == "instant-warp-missing-override" ? int_class : bool_class,
           offsetof(InstantWarpTextObject, overridden));
  AddMethod(widget_class, "get_Context", reinterpret_cast<void*>(&InstantWarpContext), T(context_class), {});
  AddMethod(widget_class, "InitiateRegularWarp", reinterpret_cast<void*>(&InstantWarpRegular), T(void_class), {});
  AddMethod(widget_class, "OnInstantWarpButtonClick", reinterpret_cast<void*>(&InstantWarpJump), T(void_class), {});
  AddMethod(warp_course_class, "get_PlayerFleet", reinterpret_cast<void*>(&InstantWarpFleet), T(fleet_data_class), {});
  AddMethod(warp_node_class, "get_ID", reinterpret_cast<void*>(&InstantWarpNodeId), T(long_class), {});
  AddMethod(fleets_class, "get_Instance", reinterpret_cast<void*>(&InstantWarpManager), T(fleets_class), {},
            METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddMethod(fleets_class, "GetSelectedFleetData", reinterpret_cast<void*>(&InstantWarpSelectedFleet),
            T(fleet_data_class), {});
  AddMethod(fleets_class, "GetFleetPlayerData", reinterpret_cast<void*>(&InstantWarpFleetByIndex), T(fleet_data_class),
            {T(int_class)});
  AddMethod(fleets_class, "GetFleetPlayerData", reinterpret_cast<void*>(&InstantWarpFleetById), T(fleet_data_class),
            {T(long_class)});
  AddMethod(fleet_data_class, "get_Hull", reinterpret_cast<void*>(&InstantWarpHull), T(hull_class), {});
  AddProperty(fleet_data_class, "Hull", fleet_data_class.methods.back());
  AddMethod(fleet_data_class, "GetLocaId", reinterpret_cast<void*>(&InstantWarpLoca), T(long_class), {});
  AddMethod(warp_locale_class, ".ctor", reinterpret_cast<void*>(&InstantWarpLocaleCtor), T(void_class),
            {T(string_class), T(string_class)});
  AddMethod(localizer_class, "Localise", reinterpret_cast<void*>(&InstantWarpLocalise), T(string_class),
            {T(warp_locale_class), T(bool_class), T(int_class)}, METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddMethod(label_class, "CurrentText", reinterpret_cast<void*>(&InstantWarpCurrentText), T(string_class), {});
  AddMethod(label_class, "OverrideLocalizedText", reinterpret_cast<void*>(&InstantWarpOverrideText), T(void_class),
            {T(string_class)});
  AddMethod(label_class, "ClearTextOverride", reinterpret_cast<void*>(&InstantWarpClearText), T(void_class), {});
  instant_warp_hull.klass     = &hull_class.klass;
  instant_warp_manager.klass  = &fleets_class.klass;
  instant_warp_fleet          = reinterpret_cast<Il2CppObject*>(&identity_fleet);
  instant_warp_selected_fleet = instant_warp_fleet;
  instant_warp_name           = InstantWarpString("U.S.S. Enterprise-D");
  InstantWarpContextObject context{{&context_class.klass}, true, &warp_course};
  InstantWarpWidgetObject  widget{{&widget_class.klass}, &context.header};
  InstantWarpPopupObject   popup{{&popup_class.klass}, &widget.header};
  InstantWarpTextObject    label{{&label_class.klass}, false, InstantWarpString("Set Course")};
  auto*                    fleet        = reinterpret_cast<FleetPlayerData*>(instant_warp_fleet);
  auto*                    text         = reinterpret_cast<TextLocalizer*>(&label);
  auto&                    ui           = Config::Get().ui;
  const auto               reset_policy = [&] {
    ui.instant_warp_jump_after   = 0;
    ui.auto_confirm_instant_warp = InstantWarpConfirmation::kJump;
    ui.instant_warp_always_ask   = {};
    ui.instant_warp_auto_jump    = {};
    ui.instant_warp_auto_warp    = {};
  };
  reset_policy();
  const auto initial_roots = warp_roots.size();
  OwnedLabel owned;
  if (mode == "instant-warp-missing-override") {
    owned.Apply(text, "JUMP");
    Require(!owned.Get() && instant_warp_overrides == 0 && !label.overridden,
            "unavailable override ownership never becomes an observed external=false");
    Require(warp_roots.size() == initial_roots, "unavailable label storage releases temporary roots");
    return;
  }
  Require(mode == "instant-warp-native" || mode == "instant-warp-targeting", "unknown instant warp fixture mode");
  const auto resolve = [&] { return ResolveConfirmation(fleet, [](int) { return true; }); };
  Require(resolve() == InstantWarpConfirmation::kJump, "valid native ship uses the configured default");
  ui.instant_warp_auto_warp.names = {ShipNameWords("Enterprise-D")};
  Require(resolve() == InstantWarpConfirmation::kWarp,
          "localized hull words retain punctuation normalization and suffix matching");
  ui.instant_warp_auto_jump.names = {ShipNameWords("Enterprise-D")};
  Require(resolve() == InstantWarpConfirmation::kJump, "jump wins over overlapping warp filter");
  ui.instant_warp_always_ask.names = {ShipNameWords("Enterprise-D")};
  Require(resolve() == InstantWarpConfirmation::kNone, "always-ask wins over both automatic filters");
  instant_warp_name = nullptr;
  Require(resolve() == InstantWarpConfirmation::kNone,
          "unavailable localization cannot rule out a named always-ask exclusion");
  reset_policy();
  Require(resolve() == InstantWarpConfirmation::kJump,
          "default remains usable when no name-dependent policy needs localization");
  ui.instant_warp_auto_jump.all   = true;
  ui.instant_warp_auto_warp.names = {ShipNameWords("Enterprise-D")};
  Require(resolve() == InstantWarpConfirmation::kJump,
          "a known wildcard decision does not require irrelevant lower-priority name resolution");
  reset_policy();
  instant_warp_name       = InstantWarpString("U.S.S. Enterprise-D");
  auto*      native_popup = reinterpret_cast<CoursePromptPopupViewController*>(&popup);
  int        originals    = 0;
  const auto show         = [&] {
    CoursePromptPopupViewController_AboutToShow_Hook([&](auto*) { ++originals; }, native_popup);
  };
  show();
  Require(originals == 1 && instant_warp_jump == 1 && instant_warp_regular == 0,
          "production popup invokes original once before its qualified configured action");
  if (mode == "instant-warp-targeting") {
    constexpr int64_t exact_fleet = 9007199254740993LL;
    fleet_identity_value = warp_course_fleet_id = exact_fleet;
    instant_warp_indexed_fleet                  = instant_warp_fleet;
    instant_warp_fleet                          = nullptr;
    const auto changed_policy                   = [&](auto change) {
      reset_policy();
      const auto final_lookup  = instant_warp_lookup_calls + 2;
      instant_warp_lookup_read = [&] {
        if (instant_warp_lookup_calls == final_lookup)
          change();
      };
      const auto before_original = originals;
      show();
      instant_warp_lookup_read = {};
      Require(instant_warp_jump == 1 && instant_warp_regular == 0 && originals == before_original + 1,
              "policy changed during final fleet lookup must leave the warp prompt unanswered");
    };
    changed_policy([&] { ui.auto_confirm_instant_warp = InstantWarpConfirmation::kNone; });
    changed_policy([&] { ui.instant_warp_always_ask.all = true; });
    changed_policy([&] { ui.instant_warp_always_ask.names = {ShipNameWords("Enterprise-D")}; });
    changed_policy([&] { ui.auto_confirm_instant_warp = InstantWarpConfirmation::kWarp; });
    changed_policy([&] { ui.instant_warp_auto_jump.all = true; });
    changed_policy([&] { ui.instant_warp_auto_warp.names = {ShipNameWords("Enterprise-D")}; });
    reset_policy();
    int context_reads         = 0;
    instant_warp_context_read = [&] {
      if (++context_reads == 2)
        ui.auto_confirm_instant_warp = InstantWarpConfirmation::kNone;
    };
    show();
    instant_warp_context_read = {};
    Require(instant_warp_jump == 1 && instant_warp_regular == 0,
            "final context observation cannot dispatch an invalidated policy");
    reset_policy();
    context_reads             = 0;
    instant_warp_context_read = [&] {
      if (++context_reads == 2)
        context.instant = false;
    };
    show();
    instant_warp_context_read = {};
    Require(instant_warp_jump == 1 && instant_warp_regular == 0,
            "instant-warp availability lost in the final context observation stays native");
    context.instant = true;
    reset_policy();
    show();
    Require(instant_warp_jump == 2 && instant_warp_regular == 0, "later stable policy can answer its own prompt once");
    Require(warp_roots.size() == initial_roots, "warp targeting rejects and success release temporary custody");
    std::cout << "Instant warp targeting: live mode/filters, final lookup/context changes and retry passed\n";
    return;
  }
  context.course = nullptr;
  show();
  Require(instant_warp_jump == 1, "missing course does not authorize configured jump");
  context.course     = &warp_course;
  instant_warp_fleet = nullptr;
  show();
  Require(instant_warp_jump == 1, "missing player fleet leaves the native prompt available");
  instant_warp_fleet = reinterpret_cast<Il2CppObject*>(&identity_fleet);
  context.instant    = false;
  show();
  Require(instant_warp_jump == 1, "ordinary non-instant prompt is not answered");
  context.instant        = true;
  instant_warp_name_read = [&] { context.course = nullptr; };
  show();
  Require(instant_warp_jump == 1, "course rebound during localization cannot receive the stale decision");
  instant_warp_name_read        = {};
  context.course                = &warp_course;
  constexpr int64_t exact_fleet = 9007199254740993LL;
  warp_click_intent.Begin(true, exact_fleet, 1);
  // The first popup has a different positively observed node: consume without
  // inheriting a manual choice; the next popup follows ordinary configuration.
  const auto node_id = reinterpret_cast<CourseNode*>(&warp_node)->TryId();
  Require(node_id.succeeded, "fixture node identity is populated");
  ++input_frame;
  any_held                                                   = true;
  held_keys[std::to_underlying(unity::KeyCode::LeftControl)] = true;
  held_keys[std::to_underlying(unity::KeyCode::LeftCommand)] = true;
  instant_mouse_held                                         = true;
  int        moves                                           = 0;
  const auto move                                            = [&](int64_t fleet_id, int64_t target) {
    NavigationManager_OnMoveFleetAction_ChoiceHook([&](auto*, auto, int64_t, int64_t, bool) { ++moves; },
                                                   reinterpret_cast<NavigationManager*>(&warp_navigation),
                                                   il2cpp::Nullable<unity::Vector3>{}, target, fleet_id, false);
  };
  move(exact_fleet, node_id.value);
  Require(moves == 1 && warp_click_intent.fleet == exact_fleet && warp_click_intent.destination == node_id.value,
          "actual move hook captures held modified-click exact identities before the original");
  instant_mouse_held     = false;
  instant_mouse_released = true;
  move(exact_fleet, node_id.value);
  Require(moves == 2 && warp_click_intent.fleet == exact_fleet,
          "mouse release edge also captures a modified native click");
  instant_mouse_released = false;
  ++input_frame;
  any_held = false;
  held_keys.fill(false);
  show();
  Require(instant_warp_jump == 1 && !warp_click_intent.fleet,
          "matching exact-ID manual request consumes once and retains native choice");
  show();
  Require(instant_warp_jump == 2, "consumed request cannot suppress another popup");
  warp_click_intent.Begin(true, exact_fleet, node_id.value);
  move(exact_fleet, node_id.value);
  Require(!warp_click_intent.fleet && moves == 3,
          "ordinary move clears an earlier modified-click intent before its native original");
  warp_click_intent.Begin(true, exact_fleet, node_id.value + 1);
  show();
  Require(instant_warp_jump == 3 && !warp_click_intent.fleet,
          "positively mismatched trip does not inherit the earlier request");
  warp_click_intent.Begin(true, 0, node_id.value);
  show();
  Require(instant_warp_jump == 3, "unresolved explicit manual request cannot auto-select a paid option");
  warp_root_failure = true;
  show();
  warp_root_failure = false;
  Require(instant_warp_jump == 3, "unavailable source custody leaves popup action native");

  // Reproduce the live sequence: ordinary warp, explicit choice, then an
  // ordinary cached course whose PlayerFleet is null but FleetID is intact.
  reset_policy();
  ui.auto_confirm_instant_warp = InstantWarpConfirmation::kWarp;
  fleet_identity_value         = exact_fleet;
  move(-1, node_id.value);
  show();
  Require(instant_warp_regular == 1, "ordinary click initially answers warp");
  const auto initial_lookups = instant_warp_lookup_calls;
  ++input_frame;
  any_held                                                   = true;
  held_keys[std::to_underlying(unity::KeyCode::LeftControl)] = true;
  held_keys[std::to_underlying(unity::KeyCode::LeftCommand)] = true;
  instant_mouse_held                                         = true;
  move(-1, node_id.value);
  show();
  Require(instant_warp_regular == 1 && !warp_click_intent.fleet && instant_warp_lookup_calls == initial_lookups,
          "explicit choice consumes once without consulting the fallback");
  ++input_frame;
  any_held = false;
  held_keys.fill(false);
  instant_mouse_held          = false;
  instant_warp_indexed_fleet  = instant_warp_fleet;
  instant_warp_fleet          = nullptr;
  instant_warp_selected_fleet = nullptr;
  const auto selected_reads   = instant_warp_selected_reads;
  move(-1, node_id.value);
  show();
  Require(instant_warp_regular == 2 && instant_warp_lookup_calls == initial_lookups + 2
              && instant_warp_lookup_id == exact_fleet && instant_warp_selected_reads == selected_reads,
          "following plain click resolves and revalidates exact course fleet, independently of selected fleet");
  show();
  Require(instant_warp_regular == 3, "later ordinary popup does not inherit the manual choice");
  // Ship-specific policy still uses the recovered course ship.
  ui.instant_warp_auto_jump.names = {ShipNameWords("Enterprise-D")};
  show();
  Require(instant_warp_jump == 4, "recovered fleet retains named policy precedence over the default");
  ui.instant_warp_always_ask.names = {ShipNameWords("Enterprise-D")};
  show();
  Require(instant_warp_jump == 4 && instant_warp_regular == 3, "recovered fleet respects named always-ask policy");
  reset_policy();
  ui.auto_confirm_instant_warp = InstantWarpConfirmation::kWarp;
  fleet_identity_value         = exact_fleet + 1;
  show();
  Require(instant_warp_regular == 3, "mismatched lookup fleet never authorizes warp");
  fleet_identity_value       = exact_fleet;
  instant_warp_indexed_fleet = nullptr;
  show();
  Require(instant_warp_regular == 3, "absent exact fleet never falls back to current selection");
  instant_warp_indexed_fleet = reinterpret_cast<Il2CppObject*>(&identity_fleet);
  instant_warp_lookup_throws = true;
  show();
  instant_warp_lookup_throws = false;
  Require(instant_warp_regular == 3, "failed native lookup retains the native choice");
  const auto lookups_before_failure = instant_warp_lookup_calls;
  instant_warp_fleet_throws         = true;
  show();
  instant_warp_fleet_throws = false;
  Require(instant_warp_regular == 3 && instant_warp_lookup_calls == lookups_before_failure,
          "failed PlayerFleet observation is not treated as a successful null");
  warp_course_fleet_id = 0;
  show();
  Require(instant_warp_regular == 3 && instant_warp_lookup_calls == lookups_before_failure,
          "unknown course fleet ID cannot authorize lookup");
  warp_course_fleet_id   = exact_fleet;
  instant_warp_name_read = [&] { warp_course_fleet_id = exact_fleet + 1; };
  show();
  instant_warp_name_read = {};
  warp_course_fleet_id   = exact_fleet;
  Require(instant_warp_regular == 3, "in-place course identity change during localization rejects stale result");
  instant_warp_name_read = [&] { fleet_identity_value = exact_fleet + 1; };
  show();
  instant_warp_name_read = {};
  fleet_identity_value   = exact_fleet;
  Require(instant_warp_regular == 3, "in-place fleet identity change during localization rejects stale result");
  instant_warp_name_read = [&] { instant_warp_indexed_fleet = nullptr; };
  show();
  instant_warp_name_read = {};
  Require(instant_warp_regular == 3, "lookup disappearance during localization rejects stale result");
  instant_warp_indexed_fleet     = reinterpret_cast<Il2CppObject*>(&identity_fleet);
  const auto revalidation_lookup = instant_warp_lookup_calls + 2;
  instant_warp_lookup_read       = [&] {
    if (instant_warp_lookup_calls == revalidation_lookup)
      context.course = nullptr;
  };
  show();
  instant_warp_lookup_read = {};
  context.course           = &warp_course;
  Require(instant_warp_regular == 3, "popup rebound by final fleet lookup cannot receive a stale decision");
  instant_warp_fleet                   = reinterpret_cast<Il2CppObject*>(&instant_warp_hull);
  const auto lookups_before_wrong_type = instant_warp_lookup_calls;
  show();
  Require(instant_warp_regular == 3 && instant_warp_lookup_calls == lookups_before_wrong_type,
          "nonnull invalid fleet does not take the successful-null fallback");
  instant_warp_fleet          = reinterpret_cast<Il2CppObject*>(&identity_fleet);
  instant_warp_selected_fleet = instant_warp_fleet;
  fleet_identity_value        = 999;
  Require(warp_roots.size() == initial_roots, "course fallback and rejection paths release every temporary root");

  owned.Apply(text, "JUMP");
  Require(label.overridden && owned.Get() == text && il2cpp::ToUtf8(label.text) == "JUMP" && instant_warp_overrides == 1
              && warp_roots.size() == initial_roots + 1,
          "production label owner retains only one weak handle between updates");
  owned.Apply(text, "JUMP");
  Require(instant_warp_overrides == 1, "unchanged frame does not rewrite localized label");
  label.text = InstantWarpString("External");
  owned.Clear();
  Require(label.overridden && il2cpp::ToUtf8(label.text) == "External" && instant_warp_clears == 0,
          "cleanup cannot erase another owner's replacement text");
  owned.Apply(text, "WARP");
  Require(!owned.Get() && instant_warp_overrides == 1, "existing external text override is not acquired");
  label.overridden = false;
  label.text       = InstantWarpString("Set Course");
  owned.Apply(text, "WARP");
  instant_warp_text_throws = true;
  owned.Apply(text, "JUMP");
  instant_warp_text_throws = false;
  Require(!owned.Get() && instant_warp_overrides == 2 && instant_warp_clears == 0,
          "failed current-text read neither overwrites nor clears unknown text");
  label.overridden = false;
  owned.Apply(text, "JUMP");
  owned.Clear();
  Require(!label.overridden && instant_warp_clears == 1 && warp_roots.size() == initial_roots,
          "known owned label clears and releases its handle on unbind");
  instant_warp_set_throws = true;
  owned.Apply(text, "WARP");
  instant_warp_set_throws = false;
  Require(!owned.Get() && owned.text.empty() && warp_roots.size() == initial_roots,
          "failed native setter cannot manufacture successful retained label ownership");
  reset_policy();
  ui.auto_confirm_instant_warp = InstantWarpConfirmation::kNone;
  Il2CppObject jump_button{&button_class.klass}, costs{&object_class.klass};
  widget.button   = &jump_button;
  context.costs   = &costs;
  warp_duration   = 60;
  const int jumps = instant_warp_jump, warps = instant_warp_regular;
  show();
  Require(duration_reads == 0 && instant_warp_jump == jumps, "disabled timer never reads the route");
  Require(reinterpret_cast<CourseData*>(&warp_course)->TryTotalDuration().value == 60,
          "duration getter reads native seconds");
  Require(reinterpret_cast<CoursePromptPopupDataContext*>(&context)->InWarpRange(), "prompt range binding");
  Require(reinterpret_cast<CoursePromptPopupWidget*>(&widget)->instantWarpButtonContext()
              == reinterpret_cast<GenericButtonContext*>(&jump_button),
          "prompt button binding");
  Require(reinterpret_cast<GenericButtonContext*>(&jump_button)->Interactable(), "prompt interactable binding");
  Require(reinterpret_cast<CoursePromptPopupDataContext*>(&context)->InstantWarpCost()
              == reinterpret_cast<ServerManagedReference*>(&costs),
          "prompt costs binding");
  Require(ResourcesUtilities::CanAfford(reinterpret_cast<ServerManagedReference*>(&costs)),
          "prompt affordability binding");
  ui.instant_warp_jump_after = 60;
  show();
  Require(instant_warp_jump == jumps + 1, "an affordable jump at the exact boundary answers the prompt");
  for (auto seconds :
       {59.99f, -1.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
    warp_duration = seconds;
    show();
  }
  warp_duration        = 61;
  context.out_of_range = true;
  show();
  context.out_of_range = false;
  jump_enabled         = false;
  show();
  jump_enabled  = true;
  context.costs = nullptr;
  show();
  context.costs = &costs;
  can_afford    = false;
  show();
  Require(instant_warp_jump == jumps + 1 && instant_warp_regular == warps, "unknown or ineligible travel retains ask");
  ui.auto_confirm_instant_warp = InstantWarpConfirmation::kWarp;
  show();
  Require(instant_warp_regular == warps + 1, "unaffordable jump uses configured warp fallback");
  can_afford    = true;
  int button_reads          = 0;
  instant_warp_context_read = [&] {
    if (++button_reads == 2)
      jump_enabled = false;
  };
  show();
  instant_warp_context_read = {};
  jump_enabled              = true;
  on_cost_check             = [&] { jump_enabled = false; };
  show();
  jump_enabled  = true;
  on_cost_check = [&] { warp_duration = 2; };
  show();
  warp_duration = 61;
  on_cost_check = [&] { context.costs = nullptr; };
  show();
  context.costs = &costs;
  on_cost_check = [&] { ui.instant_warp_jump_after = 90; };
  show();
  on_cost_check              = {};
  ui.instant_warp_jump_after = 60;
  Require(instant_warp_jump == jumps + 1 && instant_warp_regular == warps + 1,
          "stale button, duration, cost or timer leaves native choice");
  const int reads               = duration_reads;
  ui.instant_warp_auto_warp.all = true;
  show();
  ui.instant_warp_always_ask.all = true;
  show();
  Require(duration_reads == reads && instant_warp_regular == warps + 2 && instant_warp_jump == jumps + 1,
          "explicit warp and always ask both outrank the timer");
  ui.instant_warp_always_ask = {};
  ui.instant_warp_auto_warp  = {};
  show();
  Require(instant_warp_jump == jumps + 2 && warp_roots.size() == initial_roots,
          "long affordable trip overrides default warp and releases managed roots");
  std::cout << "Instant-warp production prompt, policy, intent and owned-label adapters passed\n";
}
} // namespace

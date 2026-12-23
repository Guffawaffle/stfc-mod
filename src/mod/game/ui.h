#pragma once

// The game's UI framework (Digit.Client.UI): widgets, view controllers, canvases, buttons, lists, localization,
// shortcuts, message boxes and toasts.

#include "app.h"
#include "server.h"

#include <il2cpp/il2cpp.h>
#include <unity/input.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

// Digit.Client.UI.Widget`1. Members resolve on each widget's runtime class, so this cannot derive from
// unity::Behaviour, which would bind them to Behaviour's class.
template <typename T> struct Widget : il2cpp::Object {
  T* Context()
  { return Get<"Context", T*>(); }
  bool enabled()
  { return Get<"enabled", bool>(); }
  bool isActiveAndEnabled()
  { return unity::ActiveAndEnabled(this); }
  bool IsActive()
  { return Call<"IsActive", bool>(); }
};

struct WidgetDataProvider : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "IDataContextProvider">;
};

// Bind through Widget's object overload: Widget<T> also declares a typed
// overload, and reference assignability alone cannot distinguish those two.
struct UntypedWidget : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "Widget">;

  static il2cpp::Method BindMethod()
  {
    static const auto method = [] {
      const auto candidate = Class::Method<void(WidgetDataProvider*, il2cpp::Object*)>("BindDataContext");
      return BindSignature(candidate.Info()) ? candidate : il2cpp::Method{};
    }();
    return method;
  }

  // Arguments are borrowed. The owner keeps the widget and context rooted
  // while bound; TryReleaseContext, rather than a null bind, clears the context.
  il2cpp::CallResult<void> TryBindContext(WidgetDataProvider* provider, il2cpp::Object* context)
  {
    const auto schema = BindMethod();
    if (!schema || !context || !IsReceiver())
      return {};
    const auto* actual = il2cpp_object_get_virtual_method(this, schema.Info());
    if (!actual || actual->slot != schema.Info()->slot || !BindSignature(actual))
      return {};
    return il2cpp::detail::TryInvoke<void>(actual, this, provider, context);
  }

  // Virtual dispatch is essential: Widget<T>'s sealed override removes its
  // reactive subscription and clears the typed context before destruction.
  il2cpp::CallResult<void> TryReleaseContext()
  {
    static const auto schema = [] {
      const auto candidate = Class::Method<void()>("ReleaseDataContext");
      return ReleaseSignature(candidate.Info()) ? candidate : il2cpp::Method{};
    }();
    if (!schema || !IsReceiver())
      return {};
    const auto* actual = il2cpp_object_get_virtual_method(this, schema.Info());
    if (!actual || actual->slot != schema.Info()->slot || !ReleaseSignature(actual))
      return {};
    return il2cpp::detail::TryInvoke<void>(actual, this);
  }

private:
  static bool ReferenceIs(const Il2CppType* type, Il2CppClass* expected)
  {
    return type && !type->byref && expected
           && (type->type == IL2CPP_TYPE_CLASS || type->type == IL2CPP_TYPE_OBJECT
               || type->type == IL2CPP_TYPE_GENERICINST)
           && !il2cpp_class_is_valuetype(expected) && il2cpp_class_from_type(type) == expected;
  }
  static bool VirtualVoid(const MethodInfo* method)
  {
    return method && !(method->flags & METHOD_ATTRIBUTE_STATIC) && (method->flags & METHOD_ATTRIBUTE_VIRTUAL)
           && method->return_type && !method->return_type->byref && method->return_type->type == IL2CPP_TYPE_VOID;
  }
  static bool BindSignature(const MethodInfo* method)
  {
    return VirtualVoid(method) && method->parameters_count == 2 && method->parameters
           && ReferenceIs(method->parameters[0], WidgetDataProvider::Class::Raw())
           && ReferenceIs(method->parameters[1], il2cpp::ObjectClass());
  }
  static bool ReleaseSignature(const MethodInfo* method)
  { return VirtualVoid(method) && method->parameters_count == 0; }
  bool IsReceiver()
  {
    auto* expected = Class::Raw();
    return expected && klass && il2cpp_class_is_assignable_from(expected, klass);
  }
};

enum class VisibilityState : int32_t {
  Unknown = 0,
  Show    = 1,
  Hide    = 2,
  Hidden  = 3,
  Visible = 4,
};

struct VisibilityController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "VisibilityController">;

  // bool selects Show(bool)/Hide(bool) over the int entry-point overloads.
  void Show(bool instant = false)
  { Call<"Show">(instant); }
  void Hide(bool instant = false)
  { Call<"Hide">(instant); }

  // The field is the state as last applied; the property is what the controller reports, which can differ while a
  // transition runs. The property is called VisibilityState, a name this header gives the enum.
  VisibilityState state()
  { return Field<"_state", VisibilityState>(); }
  il2cpp::CallResult<VisibilityState> TryState()
  {
    static const bool available = Class::HasField<"_state", VisibilityState>();
    return available ? il2cpp::CallResult<VisibilityState>{true, state()} : il2cpp::CallResult<VisibilityState>{};
  }
  VisibilityState State()
  { return Get<"VisibilityState", VisibilityState>(); }

  // Shown or on its way in.
  static bool IsShown(VisibilityState value)
  { return value == VisibilityState::Visible || value == VisibilityState::Show; }
  bool IsShown()
  { return IsShown(state()); }
};

struct CanvasController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "CanvasController">;

  bool Visible()
  { return Get<"Visible", bool>(); }
  // The canvas prefab's authored input-exclusivity flag, not an observation of current keyboard focus.
  il2cpp::CallResult<bool> TryExclusiveInput()
  { return TryCall<"get_ExclusiveInput", bool>(); }
  il2cpp::Object* Context()
  { return Get<"Context", il2cpp::Object*>(); }
  Il2CppString* name()
  { return Get<"name", Il2CppString*>(); }

  // The canvas a component is drawn on. Passing System.Type selects GetComponentInParent(Type) over the generic
  // overload.
  static CanvasController* Of(il2cpp::Object* component)
  { return component ? component->Call<"GetComponentInParent", CanvasController*>(Class::TypeObject()) : nullptr; }
  // Distinguish a known absent canvas from an unavailable parent observation.
  static il2cpp::CallResult<CanvasController*> TryOf(il2cpp::Object* component)
  {
    auto* type = Class::TypeObject();
    return component && type ? component->TryCall<"GetComponentInParent", CanvasController*>(type)
                             : il2cpp::CallResult<CanvasController*>{};
  }

  // `component` is on a canvas that is currently visible.
  static bool Shows(il2cpp::Object* component)
  {
    auto* canvas = Of(component);
    return canvas && canvas->Visible();
  }
  // `view` is active and enabled, and its canvas is visible: a hidden screen can keep active views.
  static bool OnScreen(unity::Behaviour* view)
  { return unity::ActiveAndEnabled(view) && Shows(view); }
};

struct SmartScrollerBase : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "SmartScrollerBase">;
};

namespace ui_scroller_game
{
// Runtime invokers own Vector2 marshaling. Notify the native recycler at the observed position without moving it.
inline il2cpp::CallResult<unity::Vector2> NormalizedPosition(SmartScrollerBase* smart)
{
  static const auto* method   = SmartScrollerBase::Class::Method<unity::Vector2()>("get_NormalizedPosition").Info();
  auto*              expected = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Vector2">::Raw();
  if (!smart || !method || !method->invoker_method
      || !il2cpp::detail::ValueClassMatches(method->return_type, expected, sizeof(unity::Vector2)))
    return {};
  const auto observed = il2cpp::detail::TryInvokeBoxed(method, smart, nullptr);
  auto       box      = observed ? il2cpp::GcHandle::Strong(observed.value) : il2cpp::GcHandle{};
  if (!box || !box.Get() || box.Get()->klass != expected)
    return {};
  return {true, il2cpp::detail::FromBoxed<unity::Vector2>(box.Get())};
}
inline bool NotifyPosition(SmartScrollerBase* smart, unity::Vector2 position)
{
  static const auto* method   = SmartScrollerBase::Class::Method<void(unity::Vector2)>("OnValueChangedCallback").Info();
  auto*              expected = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Vector2">::Raw();
  if (!smart || !method || !method->invoker_method || method->parameters_count != 1
      || !il2cpp::detail::ValueClassMatches(method->parameters[0], expected, sizeof(position)))
    return false;
  void* args[]{&position};
  return il2cpp::detail::TryInvokeBoxed(method, smart, args).succeeded;
}

// A value-only game-thread observation: callers retain the scroller, and no borrowed Unity pointer escapes.
struct Snapshot {
  bool           initialized = false, ready = false, regenerating = false, spawning = false, initializing = false;
  unity::Rect    viewport_rect{};
  unity::Vector2 content_position{}, normalized_position{};
  float          screen_width = 0, screen_height = 0;

  bool Idle() const
  {
    return initialized && ready && !regenerating && !spawning && !initializing && std::isfinite(viewport_rect.x)
           && std::isfinite(viewport_rect.y) && std::isfinite(viewport_rect.width) && viewport_rect.width > 0
           && std::isfinite(viewport_rect.height) && viewport_rect.height > 0 && std::isfinite(content_position.x)
           && std::isfinite(content_position.y) && std::isfinite(normalized_position.x)
           && std::isfinite(normalized_position.y) && std::isfinite(screen_width) && screen_width > 0
           && std::isfinite(screen_height) && screen_height > 0;
  }
};

// Fail unavailable when any required metadata/getter/custody observation is missing. A false/zero native value
// remains an observation for the caller to defer; it is never a guessed idle state after a failed binding.
inline il2cpp::CallResult<Snapshot> ReadReady(SmartScrollerBase* smart)
{
  using Class = SmartScrollerBase::Class;
  static const bool fields =
      Class::HasField<"_isInitialized", bool>() && Class::HasField<"_isReadyForInitialization", bool>()
      && Class::HasField<"_regeneratingContent", bool>() && Class::HasField<"_spawnerCoroutine", il2cpp::Object*>()
      && Class::HasField<"_dataHeldWhilstInitializing", il2cpp::Object*>()
      && Class::HasField<"_viewport", unity::RectTransform*>() && Class::HasField<"_content", unity::RectTransform*>()
      && Class::HasField<"_screenWidth", float>() && Class::HasField<"_screenHeight", float>();
  if (!smart || !fields)
    return {};
  auto       owner = il2cpp::GcHandle::Strong(smart);
  const auto alive = unity::TryAlive(smart);
  if (!owner || !alive || !alive.value)
    return {};
  auto viewport = il2cpp::GcHandle::Strong(smart->Field<"_viewport", unity::RectTransform*>());
  auto content  = il2cpp::GcHandle::Strong(smart->Field<"_content", unity::RectTransform*>());
  if (!viewport || !content)
    return {};
  auto*      viewport_rect  = viewport.Get<unity::RectTransform>();
  auto*      content_rect   = content.Get<unity::RectTransform>();
  const auto viewport_alive = unity::TryAlive(viewport_rect), content_alive = unity::TryAlive(content_rect);
  if (!viewport_alive || !viewport_alive.value || !content_alive || !content_alive.value)
    return {};
  const auto bounds   = viewport_rect->TryCall<"get_rect", unity::Rect>();
  const auto position = content_rect->TryCall<"get_anchoredPosition", unity::Vector2>();
  const auto normal   = NormalizedPosition(smart);
  if (!bounds || !position || !normal)
    return {};
  return {true,
          {smart->Field<"_isInitialized", bool>(), smart->Field<"_isReadyForInitialization", bool>(),
           smart->Field<"_regeneratingContent", bool>(),
           smart->Field<"_spawnerCoroutine", il2cpp::Object*>() != nullptr,
           smart->Field<"_dataHeldWhilstInitializing", il2cpp::Object*>() != nullptr, bounds.value, position.value,
           normal.value, smart->Field<"_screenWidth", float>(), smart->Field<"_screenHeight", float>()}};
}
} // namespace ui_scroller_game

struct ImageSelector : unity::Component {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "ImageSelector">;

  unity::Image* Target()
  {
    const auto observed = TryCall<"get_Target", il2cpp::Object*>();
    return observed && observed.value ? observed.value->As<unity::Image>() : nullptr;
  }
  bool SetArt(int64_t id)
  {
    auto       root   = il2cpp::GcHandle::Strong(il2cpp::Box(id));
    const auto method = ArtSetter();
    if (!root || !method)
      return false;
    void* args[] = {root.Get()};
    return il2cpp::detail::TryInvokeBoxed(method.Info(), this, args).succeeded;
  }
  static il2cpp::Method ArtSetter()
  {
    // Object and object[] overloads are not interchangeable. Preserve the exact
    // existing native scalar-identifier contract instead of an untyped ref match.
    static const auto method = Class::Method("SetIdentifierParams", {"System.Object"});
    const auto*       info   = method.Info();
    return info && !(info->flags & METHOD_ATTRIBUTE_STATIC) && info->return_type && !info->return_type->byref
                   && info->return_type->type == IL2CPP_TYPE_VOID
               ? method
               : il2cpp::Method{};
  }
};

// Digit.Client.UI.TextLocalizer: the label component that renders localized, parameterized text.
struct TextLocalizer : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "TextLocalizer">;

  // Declared on GraphicLocalizer<,>.
  Il2CppString* identifier()
  { return Field<"m_identifier", Il2CppString*>(); }
  // The backing field, not the SignificantDecimals property.
  void SetSignificantDecimals(int32_t value)
  { SetField<"m_significantDecimals">(value); }
  int32_t significantDecimals()
  { return Field<"m_significantDecimals", int32_t>(); }
  static bool CargoFormatFieldsAvailable()
  {
    static const bool available =
        Class::HasField<"m_identifier", Il2CppString*>() && Class::HasField<"m_significantDecimals", int32_t>();
    return available;
  }
  bool textOverride()
  { return Field<"_textOverride", bool>(); }
  il2cpp::CallResult<bool> TryTextOverride()
  {
    static const bool available = Class::HasField<"_textOverride", bool>();
    return available ? il2cpp::CallResult<bool>{true, textOverride()} : il2cpp::CallResult<bool>{};
  }
  // Declared on GraphicLocalizer<,>: the rendered graphic, resolved lazily even on inactive labels.
  il2cpp::Object* Target()
  { return Get<"Target", il2cpp::Object*>(); }

  Il2CppString* CurrentText()
  { return Call<"CurrentText", Il2CppString*>(); }
  void ClearTextOverride()
  { Call<"ClearTextOverride">(); }
  void OverrideLocalizedText(Il2CppString* text)
  { Call<"OverrideLocalizedText">(text); }

  // These localizers render on every UI update, so the identifier is compared without converting it.
  bool IdentifierIs(std::string_view name)
  { return il2cpp::Equals(identifier(), name); }
};

struct ColourTextLocalizer : TextLocalizer {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "ColourTextLocalizer">;
};

// Identifier and category that the localizer turns into display text. Construct with
// il2cpp::New<LocaleTextContext>(identifier, category).
struct LocaleTextContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "LocaleTextContext">;

  il2cpp::CallResult<il2cpp::ArrayObject*> TryTextParameters()
  { return TryCall<"get_TextParameters", il2cpp::ArrayObject*>(); }

  std::string Identifier()
  { return il2cpp::ToUtf8(Get<"Identifier", Il2CppString*>()); }
  std::string Category()
  { return il2cpp::ToUtf8(Get<"Category", Il2CppString*>()); }

  // Fills the {N} slots of the identifier itself, e.g. "ship_name_{0}".
  void ApplyIdentifierParameters(il2cpp::Array<Il2CppObject*>* parameters)
  { Call<"ApplyIdentifierParameters">(parameters); }
  // Fills the {N} slots of the localized text, e.g. "+{0}% Damage".
  void SetTextParameters(il2cpp::Array<Il2CppObject*>* parameters)
  { Set<"TextParameters">(parameters); }
};

// Two ways into the game's localization, each used where the game itself uses it: LocaleUtilities for texts with
// parameters, such as toasts, and Localizer for plain identifiers, such as ship names.
struct LocaleUtilities {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Localization", "LocaleUtilities">;

  static Il2CppString* Localize(LocaleTextContext* context, bool localizeTextParams = false,
                                bool invariantCulture = false)
  { return Class::Call<"Localize", Il2CppString*>(context, localizeTextParams, invariantCulture); }

  // `identifier` (such as "ship_name_{0}") in `category`, with its one slot filled by `parameter`. Empty when the
  // text cannot be built. An unknown identifier localizes to itself.
  // `text_parameter`, when given, fills the text's own {0} slot.
  static std::string Localize(std::string_view identifier, std::string_view category, Il2CppObject* parameter,
                              Il2CppObject* text_parameter = nullptr)
  {
    auto* parameters = parameter ? il2cpp::Array<Il2CppObject*>::New(il2cpp::ObjectClass(), 1) : nullptr;
    auto* context    = parameters
                           ? il2cpp::New<LocaleTextContext>(il2cpp::NewString(identifier), il2cpp::NewString(category))
                           : nullptr;
    if (!context)
      return {};
    parameters->Set(0, parameter);
    context->ApplyIdentifierParameters(parameters);
    if (text_parameter)
      if (auto* text_parameters = il2cpp::Array<Il2CppObject*>::New(il2cpp::ObjectClass(), 1)) {
        text_parameters->Set(0, text_parameter);
        context->SetTextParameters(text_parameters);
      }
    return il2cpp::ToUtf8(Localize(context, false, false));
  }
};

struct Localizer {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Localization", "Localizer">;

  // textCase is TextLocalizer.TextCase; 0 leaves the text as translated.
  static Il2CppString* Localise(LocaleTextContext* context, bool forceCommas = false, int32_t textCase = 0)
  { return Class::Call<"Localise", Il2CppString*>(context, forceCommas, textCase); }
};

struct LanguageManager : MonoSingleton<LanguageManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Localization", "LanguageManager">;

  bool Localize(Il2CppString*& translation, LocaleTextContext* context)
  { return Call<"Localize", bool(Il2CppString*&, LocaleTextContext*)>(translation, context); }

  static void ClearCache()
  { Class::Call<"ClearCache">(); }
};

struct SemaphoreListenerBase : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "SemaphoreListenerBase">;
};

struct SemaphoreButtonListener : SemaphoreListenerBase {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "SemaphoreButtonListener">;

  unity::Button* button()
  { return Field<"_button", unity::Button*>(); }

  // Presses the listener's button, if it has one.
  void Press()
  {
    if (auto* target = button())
      target->Press();
  }
};

struct GenericButtonContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "GenericButtonContext">;

  enum class Appearance : int32_t { Primary = 0, Secondary = 1 };
  void SetAppearance(Appearance value)
  { Set<"AppearanceType">(value); }

  // The widget keeps its prefab caption unless it is told to use the context's label.
  bool TrySetMainText(LocaleTextContext* value)
  {
    return value && TryCall<"set_MainTextContext", void(LocaleTextContext*)>(value)
           && TryCall<"set_OverrideLabelConfiguration", void(bool)>(true);
  }
  bool Interactable()
  { return Get<"Interactable", bool>(); }
  void SetInteractable(bool value)
  { Set<"Interactable">(value); }
};

struct GenericButtonWidget : Widget<GenericButtonContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "GenericButtonWidget">;

  SemaphoreButtonListener* semaphoreButtonListener()
  { return Field<"_semaphoreButtonListener", SemaphoreButtonListener*>(); }
  TextLocalizer* mainText()
  { return Field<"_mainText", TextLocalizer*>(); }
  il2cpp::CallResult<TextLocalizer*> TryMainText()
  {
    static const bool available = Class::HasField<"_mainText", TextLocalizer*>();
    return available ? il2cpp::CallResult<TextLocalizer*>{true, mainText()} : il2cpp::CallResult<TextLocalizer*>{};
  }
  bool Interactable()
  { return Get<"Interactable", bool>(); }

  // Over what its context says, until the widget shows another. A button without a context takes them as well.
  void OverrideInteractable(bool value)
  { Call<"OverrideInteractable">(value); }
  void OverrideTextContext(LocaleTextContext* value)
  { Call<"OverrideTextContext">(value); }
  void OverrideAppearance(GenericButtonContext::Appearance value)
  { Call<"OverrideAppearance">(value); }

  // The Unity button behind the widget, or null.
  unity::Button* UnityButton()
  {
    auto* listener = semaphoreButtonListener();
    return listener ? listener->button() : nullptr;
  }
};

struct ButtonAndContextWrapper : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "ButtonAndContextWrapper">;

  GenericButtonWidget* Widget()
  { return Field<"Widget", GenericButtonWidget*>(); }
};

struct InputFieldWidget : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "InputFieldWidget">;

  void Focus()
  { Call<"Focus">(); }
};

// Digit.Client.UI list hierarchy: BaseListContainer <- SelectableListBase <- SelectableList <- TabBar.
// Data is a System.Collections.IList; elements are whatever the list was bound to.
struct BaseListContainer : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "BaseListContainer">;

  il2cpp::List<il2cpp::Object*>* data()
  { return Field<"_data", il2cpp::List<il2cpp::Object*>*>(); }
  int32_t Count()
  { return Get<"Count", int32_t>(); }

  // Regenerates the tiles from `data`, a System.Collections.IList; `provider` is the IDataContextProvider the tiles
  // bind to.
  bool ClearAndGenerateContents(il2cpp::Object* provider, il2cpp::Object* data)
  {
    return static_cast<bool>(
        TryCall<"ClearAndGenerateContents", void(il2cpp::Object*, il2cpp::Object*)>(provider, data));
  }
};

// A sort dropdown: the wide widget, and the dropdown button inside it.
struct SortWidgetReborn : unity::Component {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "SortWidgetReborn">;

  unity::Component* dropdown()
  { return Field<"_dropdown", unity::Component*>(); }
};

struct SelectableList : BaseListContainer {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "SelectableList">;

  int32_t SelectedIndex()
  { return Get<"SelectedIndex", int32_t>(); }

  // Declared on SelectableListBase. The int overload is picked over RequestSelect(Component, bool).
  void RequestSelect(int32_t index, bool simulated = false)
  { Call<"RequestSelect">(index, simulated); }

  // Null when `index` is outside Data.
  il2cpp::Object* DataItem(int32_t index)
  { return il2cpp::At(Get<"Data", il2cpp::List<il2cpp::Object*>*>(), index); }

  // Regenerates the list's tiles from its current Data, through the game's SelectableListBase
  // .ClearAndGenerateContents; `provider` is the IDataContextProvider the tiles bind to.
  void Rebuild(il2cpp::Object* provider)
  {
    if (auto* data = Get<"Data", il2cpp::Object*>())
      Rebuild(provider, data);
  }
  void Rebuild(il2cpp::Object* provider, il2cpp::Object* data)
  { ClearAndGenerateContents(provider, data); }
};

// A list whose rows can be ticked, such as the Inbox's battle reports.
struct MultiSelectableList : BaseListContainer {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "MultiSelectableList">;

  // Declared on SelectableListBase: the rows' data, and what they bind to.
  il2cpp::List<il2cpp::Object*>* Data()
  { return Get<"Data", il2cpp::List<il2cpp::Object*>*>(); }
  il2cpp::Object* provider()
  { return Field<"_provider", il2cpp::Object*>(); }
};

struct TabBar : SelectableList {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "TabBar">;
};

struct TabBarViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "TabBarViewController">;

  TabBar* tabBar()
  { return Field<"_tabBar", TabBar*>(); }
};

struct UIFrameComponent : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "UIFrameComponent">;

  unity::RectTransform* rectTransform()
  { return Get<"RectTransform", unity::RectTransform*>(); }
  float MinWidth()
  { return Get<"MinWidth", float>(); }
  float PreferredWidth()
  { return Get<"PreferredWidth", float>(); }
  bool SetWidthLimits(float minimum, float preferred)
  {
    static const bool available = Class::HasField<"_minWidth", float>() && Class::HasField<"_preferredWidth", float>();
    if (!available)
      return false;
    SetField<"_minWidth">(minimum);
    SetField<"_preferredWidth">(preferred);
    return true;
  }
};

struct UIFrameResizeHandler : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "UIFrameResizeHandler">;

  il2cpp::CallResult<unity::Vector2> TryDesiredSize()
  { return TryCall<"get_DesiredSize", unity::Vector2>(); }
  il2cpp::CallResult<bool> TryDragging()
  {
    static const bool available = Class::HasField<"_isDragging", bool>();
    return available ? il2cpp::CallResult<bool>{true, Field<"_isDragging", bool>()} : il2cpp::CallResult<bool>{};
  }
};

struct UIFrameManager : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "UIFrameManager">;

  UIFrameComponent* mainFrame()
  { return Field<"_mainFrame", UIFrameComponent*>(); }
  UIFrameComponent* sideFrame()
  { return Field<"_sideFrame", UIFrameComponent*>(); }
  UIFrameResizeHandler* sideFrameResizer()
  { return Field<"_sideFrameResizer", UIFrameResizeHandler*>(); }
  unity::RectTransform* canvasRoot()
  { return Field<"_canvasRoot", unity::RectTransform*>(); }
  float MaxSideFrameWidth()
  { return Call<"GetMaxSideFrameWidth", float>(); }

  // Native code clamps width to the side frame's minimum and the available canvas space.
  bool ResizeSideFrame(float width)
  { return static_cast<bool>(TryCall<"ResizeSideFrame", void(float)>(width)); }
};

struct ScreenManager : MonoSingleton<ScreenManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "ScreenManager">;

  // Native layers are Default=0, Hud=1 and Dialog=2. The bool-only overload queries Default, not every layer.
  static il2cpp::CallResult<CanvasController*> TryGetTopCanvas(int32_t priority, bool visible_only)
  { return Class::TryCall<"GetTopCanvas", CanvasController*(int32_t, bool)>(priority, visible_only); }

  static bool IsForegroundCanvas(il2cpp::Object* view)
  {
    const auto owner = CanvasController::TryOf(view);
    if (!owner || !owner.value)
      return false;
    // Native priorities run from Debug down to Background. Covered canvases can remain visible.
    for (int32_t priority = 6; priority >= -1; --priority) {
      const auto top = TryGetTopCanvas(priority, true);
      if (!top)
        return false;
      if (top.value == owner.value) {
        const auto transition = owner.value->TryCall<"get_InTransition", bool>();
        return transition && !transition.value;
      }
      if (top.value)
        return false;
    }
    return false;
  }

  // Owners can live on separate registered canvases, outside the top interaction hierarchy.
  // Use the expected instance to distinguish visible canvases with the same context type.
  // Read the existing singleton only: Instance may create one during a scene transition.
  template <typename Controller, typename Context>
  static Controller* RegisteredController(const il2cpp::Object* expected_context = nullptr)
  {
    auto* manager = Class::Field<"s_instance", ScreenManager*>();
    if (!unity::Alive(manager))
      return nullptr;
    auto manager_root = il2cpp::GcHandle::Strong(manager);
    if (!manager_root)
      return nullptr;
    auto* screens = manager->Field<"_screens", il2cpp::List<CanvasController*>*>();
    if (!screens)
      return nullptr;
    auto screens_root = il2cpp::GcHandle::Strong(screens);
    if (!screens_root)
      return nullptr;
    const auto count = screens->TryCall<"get_Count", int32_t>();
    if (!count || count.value < 0)
      return nullptr;
    for (int32_t index = 0; index < count.value; ++index) {
      const auto item   = screens->TryCall<"get_Item", CanvasController*>(index);
      auto*      canvas = item ? item.value : nullptr;
      if (!unity::Alive(canvas))
        continue;
      auto canvas_root = il2cpp::GcHandle::Strong(canvas);
      if (!canvas_root)
        continue;
      auto* context = canvas->Context();
      if (!context || (expected_context && context != expected_context) || !context->Is<Context>()
          || !canvas->Visible())
        continue;
      auto* object     = canvas->gameObject();
      auto* controller = object ? object->GetComponentInChildren<Controller>() : nullptr;
      if (unity::Alive(controller) && unity::ActiveAndEnabled(controller))
        return controller;
    }
    return nullptr;
  }

  unity::CanvasScaler* canvasRootScaler()
  { return Field<"m_canvasRootScaler", unity::CanvasScaler*>(); }
  UIFrameManager* frameManager()
  { return Field<"_frameManager", UIFrameManager*>(); }
};

struct KeyboardConfirmHandler : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "KeyboardConfirmHandler">;
};

struct ShortcutsManager : MonoSingleton<ShortcutsManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameInput", "ShortcutsManager">;

  bool ShowKeybindings()
  { return Get<"ShowKeybindings", bool>(); }
  void SetShowKeybindings(bool value)
  { Set<"ShowKeybindings">(value); }

  // Runs one of the On*Action(InputAction.CallbackContext) handlers, as the game's own shortcut for it would.
  template <il2cpp::Name Action> void Run()
  { Call<Action>(unity::InputActionCallbackContext{}); }

  // The private static gate the game's own shortcut actions check (tutorial, modals, text input).
  static bool CanUseShortcuts()
  { return Class::Get<"CanUseShortcuts", bool>(); }
};

// The badge next to a button that shows the key of one of the game's input actions.
struct ShortcutKeybindHint : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameInput", "ShortcutKeybindHint">;

  unity::InputActionReference* inputAction()
  { return Field<"_inputAction", unity::InputActionReference*>(); }
  TextLocalizer* keyTextLocalizer()
  { return Field<"_keyTextLocalizer", TextLocalizer*>(); }
  void UpdateText()
  { Call<"UpdateText">(); }
};

// Digit.Client.UI.MessageBox. Only hooked.
using GameMessageBox = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "MessageBox">;

// MessageBox.ButtonResult
enum class MessageBoxResult : int32_t {
  Confirm = 1,
  Yes     = 3,
};

struct MessageBoxContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "MessageBoxContext">;

  // Action<MessageBox.ButtonResult>
  Il2CppDelegate* OnSelection()
  { return Field<"OnSelection", Il2CppDelegate*>(); }
};

// Digit.Prime.HUD.ToastState: what a toast banner reports.
enum class ToastState : int32_t {
  Standard                          = 0,
  FactionWarning                    = 1,
  FactionLevelUp                    = 2,
  FactionLevelDown                  = 3,
  FactionDiscovered                 = 4,
  IncomingAttack                    = 5,
  IncomingAttackFaction             = 6,
  FleetBattle                       = 7,
  StationBattle                     = 8,
  StationVictory                    = 9,
  Victory                           = 10,
  Defeat                            = 11,
  StationDefeat                     = 12,
  Tournament                        = 14,
  ArmadaCreated                     = 15,
  ArmadaCanceled                    = 16,
  ArmadaIncomingAttack              = 17,
  ArmadaBattleWon                   = 18,
  ArmadaBattleLost                  = 19,
  DiplomacyUpdated                  = 20,
  JoinedTakeover                    = 21,
  CompetitorJoinedTakeover          = 22,
  AbandonedTerritory                = 23,
  TakeoverVictory                   = 24,
  TakeoverDefeat                    = 25,
  TreasuryProgress                  = 26,
  TreasuryFull                      = 27,
  Achievement                       = 28,
  AssaultVictory                    = 29,
  AssaultDefeat                     = 30,
  ChallengeComplete                 = 31,
  ChallengeFailed                   = 32,
  StrikeHit                         = 33,
  StrikeDefeat                      = 34,
  WarchestProgress                  = 35,
  WarchestFull                      = 36,
  PartialVictory                    = 37,
  ArenaTimeLeft                     = 38,
  ChainedEventScored                = 39,
  FleetPresetApplied                = 40,
  SurgeWarmUpEnded                  = 41,
  SurgeHostileGroupDefeated         = 42,
  SurgeTimeLeft                     = 43,
  QueueForLeaseActivated            = 44,
  QueueForLeaseExpired              = 45,
  PermanentQueuePurchased           = 46,
  OutpostStartedOrEnded             = 47,
  CrossAllianceArmadaVictory        = 48,
  CrossAllianceArmadaDefeat         = 49,
  CrossAllianceArmadaPartialVictory = 50,
  FactionWeeklyEventsProgress       = 51,
  FactionWeeklyEventsComplete       = 52,
  ArmadaPlayerBlocked               = 53,
  ArmadaPlayerUnblocked             = 54,
  DynamicCrisisUpdate               = 55,
  DynamicCrisisFailed               = 56,
  DynamicCrisisCompleted            = 57,
  GalacticAnomalySystemEntered      = 58,
};

struct Toast : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.HUD", "Toast">;

  ToastState State()
  { return Get<"State", ToastState>(); }
  il2cpp::CallResult<il2cpp::ArrayObject*> TryTextParameters()
  { return TryCall<"get_TextParameters", il2cpp::ArrayObject*>(); }
  LocaleTextContext* TextLocaleTextContext()
  { return Get<"TextLocaleTextContext", LocaleTextContext*>(); }
  // A different type per toast state: BattleResultHeader, EventModel, ArmadaCreatedData, ...
  il2cpp::Object* Data()
  { return Get<"Data", il2cpp::Object*>(); }
};

// Queues toast banners for display.
struct ToastObserver : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.HUD", "ToastObserver">;
};

struct TournamentManager : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Tournaments", "TournamentManager">;

  // Reset for each event popup and incremented once for each tier included in this reward.
  int32_t ClaimedMilestoneCount()
  { return Field<"_totalClaimedMilestoneAmount", int32_t>(); }
};

struct GenericRewardContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.SharedFeatures", "GenericRewardContext">;

  enum class DataStatus : int32_t { Unknown = -1, Loading, Done, Error };

  bool CompletingClaim()
  {
    const auto status  = TryCall<"get_FetchStatus", DataStatus()>();
    const auto claimed = TryCall<"get_IsClaimed", bool()>();
    return status && status.value == DataStatus::Loading && claimed && claimed.value;
  }

  ServerManagedReference* ClaimData()
  { return Get<"ClaimData", ServerManagedReference*>(); }
  TournamentManager* TournamentOwner()
  {
    auto* owner = Get<"Owner", ServerManagedReference*>();
    return owner ? owner->As<TournamentManager>() : nullptr;
  }
};

struct AnimatedRewardsScreenViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Missions.UI", "AnimatedRewardsScreenViewController">;

  GenericRewardContext* CanvasContext()
  { return Get<"CanvasContext", GenericRewardContext*>(); }
  unity::RectTransform* RewardsViewport()
  {
    auto* list = Field<"_rewardsList", BaseListContainer*>();
    if (!unity::Alive(list))
      return nullptr;
    if (auto* smart = list->As<SmartScrollerBase>())
      return smart->Field<"_viewport", unity::RectTransform*>();
    auto* component = list->As<unity::Component>();
    auto* rect = component ? component->transform() : nullptr;
    return rect ? rect->As<unity::RectTransform>() : nullptr;
  }
  TextLocalizer* Subtitle()
  { return Field<"_subTitleTextLocalizer", TextLocalizer*>(); }
  bool IsActive()
  { return Call<"IsActive", bool>(); }
  void GoBackToLastSection()
  { Call<"GoBackToLastSection">(); }
};

// The -/+ stepper on upgrade and quantity screens.
struct ElementSelectorViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.UI", "ElementSelectorViewController">;

  void PressDecrement()
  {
    if (auto* button = Field<"_decrementButton", unity::Button*>())
      button->Press();
  }
  void PressIncrement()
  {
    if (auto* button = Field<"_incrementButton", unity::Button*>())
      button->Press();
  }
};

struct ArtifactHallDetailsViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ArtifactHall", "ArtifactHallDetailsViewController">;

  void PressLeftArrow()
  {
    if (auto* listener = Field<"_leftArrowButton", SemaphoreButtonListener*>())
      listener->Press();
  }
  void PressRightArrow()
  {
    if (auto* listener = Field<"_rightArrowButton", SemaphoreButtonListener*>())
      listener->Press();
  }
};

// The cargo bar's "X of Y" label. Its fields are declared on LegacyProgressBar and Widget`1; lookups walk the
// parents.
struct ProgressData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "IProgressData">;
};

struct LegacyComparableProgressBar : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Stats", "LegacyComparableProgressBar">;

  TextLocalizer* currentValue_X_of_Y()
  { return Field<"_currentValue_X_of_Y", TextLocalizer*>(); }
  ProgressData* context()
  { return Field<"m_context", ProgressData*>(); }
  bool snapToValue()
  { return Field<"_snapToValue", bool>(); }
  void SetSnapToValue(bool value)
  { SetField<"_snapToValue">(value); }
  static bool CargoFieldsAvailable()
  {
    static const bool available =
        Class::HasField<"_currentValue_X_of_Y", TextLocalizer*>() && Class::HasField<"m_context", ProgressData*>()
        && Class::HasField<"_snapToValue", bool>() && TextLocalizer::Class::HasField<"m_identifier", Il2CppString*>();
    return available;
  }
};

// Digit.Client.UI.MessageUtility: static helpers that open the game's message popups. Only hooked.
using MessageUtility = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "MessageUtility">;

#pragma once

// Digit.Client.UI.MessageBox bindings for the Settings editor. The caller owns each context and its lifetime.
#include "settings.h"
#include <utility>

namespace settings_native_dialog
{
constexpr int32_t kMessageBoxPriority = 5; // Both stock show paths use UIPriority.Error.

struct View : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "MessageBoxViewController">;

  il2cpp::CallResult<MessageBoxContext*> TryContext()
  { return TryCall<"get_CanvasContext", MessageBoxContext*>(); }
  TextLocalizer* title()
  { return Field<"_title", TextLocalizer*>(); }
  TextLocalizer* text()
  { return Field<"_text", TextLocalizer*>(); }
  unity::RectTransform* Viewport()
  { return Field<"_viewport", unity::RectTransform*>(); }
  unity::GridLayoutGroup* buttonContainer()
  { return Field<"_buttonContainer", unity::GridLayoutGroup*>(); }
  unity::GameObject* primaryButtonPrefab()
  { return Field<"_greenButtonPrefab", unity::GameObject*>(); }
  unity::GameObject* secondaryButtonPrefab()
  { return Field<"_blueButtonPrefab", unity::GameObject*>(); }
  GenericButtonWidget* leftButton()
  { return Field<"_button1", GenericButtonWidget*>(); }
  GenericButtonWidget* rightButton()
  { return Field<"_button2", GenericButtonWidget*>(); }
  GenericButtonWidget* ExitButton()
  { return Field<"_exitButton", GenericButtonWidget*>(); }
};

inline bool Visible(View* view, MessageBoxContext* expected)
{
  if (!expected || !unity::Alive(view) || !CanvasController::OnScreen(view))
    return false;
  const auto context = view->TryContext();
  return context && context.value == expected;
}

inline bool Foreground(View* view, MessageBoxContext* expected)
{
  if (!Visible(view, expected))
    return false;
  const auto canvas  = CanvasController::TryOf(view);
  const auto top     = ScreenManager::TryGetTopCanvas(kMessageBoxPriority, true);
  const auto context = view->TryContext();
  return canvas && canvas.value && top && top.value == canvas.value && context && context.value == expected;
}

inline bool CanPresentOverlay()
{
  const auto top = ScreenManager::TryGetTopCanvas(kMessageBoxPriority, true);
  return top && !top.value;
}

inline il2cpp::GcHandle FindShowing(MessageBoxContext* expected)
{
  if (!expected)
    return {};
  using Ref = settings_binding::ReferenceObject;
  auto list = il2cpp::GcHandle::Strong(GameMessageBox::Field<"_messageBoxViewControllers", Ref*>());
  if (!list)
    return {};
  auto*      views = list.Get<il2cpp::Object>();
  const auto count = views->TryCall<"get_Count", int32_t>();
  if (!count || count.value < 0)
    return {};
  il2cpp::GcHandle found;
  for (int32_t i = 0; i < count.value; ++i) {
    const auto item = views->TryCall<"get_Item", View*(int32_t)>(i);
    if (!item)
      return {};
    auto view = il2cpp::GcHandle::Strong(item.value);
    if (item.value && !view)
      return {};
    if (Visible(view.Get<View>(), expected)) {
      if (found)
        return {};
      found = std::move(view);
    }
  }
  return found;
}

namespace detail
{
  struct ScriptableObject : il2cpp::Object {
    using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "ScriptableObject">;
  };
  enum class ButtonLayout : int32_t { Custom = 3 };

  inline il2cpp::GcHandle MakeText(std::string_view text)
  {
    auto value    = il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(il2cpp::NewString(text)));
    auto category = il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(il2cpp::NewString("")));
    auto result   = il2cpp::GcHandle::Strong(il2cpp::Allocate<LocaleTextContext>());
    if (!value || !category || !result
        || !result.Get<LocaleTextContext>()->TryCall<".ctor", void(Il2CppString*, Il2CppString*)>(
            reinterpret_cast<Il2CppString*>(value.Get()), reinterpret_cast<Il2CppString*>(category.Get())))
      return {};
    return result;
  }

  // Request the stock two-button grid. These placeholders cannot run a settings
  // action while the box loads. The renderer gives each opening its own buttons.
  inline il2cpp::GcHandle MakeButton(std::string_view label, GenericButtonContext::Appearance appearance)
  {
    auto  text    = MakeText(label);
    auto  button  = il2cpp::GcHandle::Strong(il2cpp::New<GenericButtonContext>());
    auto* context = button.Get<GenericButtonContext>();
    if (!context || !context->TrySetMainText(text.Get<LocaleTextContext>()))
      return {};
    context->SetAppearance(appearance);
    context->SetInteractable(false);
    return button;
  }
} // namespace detail

inline il2cpp::GcHandle MakeContext(std::string_view title, std::string_view body)
{
  using Layout  = detail::ButtonLayout;
  auto  caption = detail::MakeText(title);
  auto  content = detail::MakeText(body);
  auto  left    = detail::MakeButton("CANCEL", GenericButtonContext::Appearance::Secondary);
  auto  right   = detail::MakeButton("", GenericButtonContext::Appearance::Primary);
  auto* type    = MessageBoxContext::Class::TypeObject();
  if (!caption || !content || !left || !right || !type)
    return {};
  using Scriptable   = detail::ScriptableObject;
  const auto created = Scriptable::Class::TryCall<"CreateInstance", Scriptable*(Il2CppReflectionType*)>(type);
  auto       root =
      created && created.value ? il2cpp::GcHandle::Strong(created.value->As<MessageBoxContext>()) : il2cpp::GcHandle{};
  auto* context = root.Get<MessageBoxContext>();
  if (!context)
    return {};
  context->SetField<"TitleContext">(caption.Get<LocaleTextContext>());
  context->SetField<"DescriptionContext">(content.Get<LocaleTextContext>());
  context->SetField<"ButtonMode">(Layout::Custom);
  context->SetField<"CustomButtonLeftKey">(left.Get<GenericButtonContext>());
  context->SetField<"CustomButtonRightKey">(right.Get<GenericButtonContext>());
  context->SetField<"ShowExitButton">(true);
  if (context->Field<"TitleContext", LocaleTextContext*>() == caption.Get()
      && context->Field<"DescriptionContext", LocaleTextContext*>() == content.Get()
      && context->Field<"ButtonMode", Layout>() == Layout::Custom && context->Field<"ShowExitButton", bool>()
      && context->Field<"CustomButtonLeftKey", GenericButtonContext*>() == left.Get()
      && context->Field<"CustomButtonRightKey", GenericButtonContext*>() == right.Get())
    return root;
  unity::Destroy(context);
  return {};
}

enum class ShowResult { Refused, Submitted, Indeterminate };

// An asynchronously loaded host may retain its context after the managed call returns.
inline ShowResult Show(MessageBoxContext* context)
{
  if (!unity::Alive(context))
    return ShowResult::Refused;
  const auto open   = GameMessageBox::TryCall<"get_IsMessageBoxVisible", bool()>();
  const auto ready  = GameMessageBox::TryCall<"CanShow", bool()>();
  const auto method = GameMessageBox::StaticMethod<void(MessageBoxContext*)>("Show");
  if (!open || open.value || !ready || !ready.value || !method)
    return ShowResult::Refused;
  return il2cpp::detail::TryInvoke<void>(method.Info(), nullptr, context) ? ShowResult::Submitted
                                                                          : ShowResult::Indeterminate;
}

// Verify the recycled view's current context immediately before invoking its X on Unity's game thread.
inline bool PressExit(View* view, MessageBoxContext* expected)
{
  using Delegate    = settings_binding::ReferenceDelegate;
  auto view_root    = il2cpp::GcHandle::Strong(view);
  auto context_root = il2cpp::GcHandle::Strong(expected);
  if (!view_root || !context_root || !unity::Alive(view))
    return false;
  auto exit = il2cpp::GcHandle::Strong(view->ExitButton());
  // Stock X runs OnExit synchronously before hiding the canvas. Our contexts never install it.
  if (!unity::Alive(exit.Get()) || !unity::ActiveAndEnabled(exit.Get<GenericButtonWidget>())
      || !MessageBoxContext::Class::HasField<"OnExit", Delegate*>() || expected->Field<"OnExit", Delegate*>()
      || !Visible(view, expected))
    return false;
  return static_cast<bool>(view->TryCall<"OnExitButtonClickEventHandler", void()>());
}
} // namespace settings_native_dialog

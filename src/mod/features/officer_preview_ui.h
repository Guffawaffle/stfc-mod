#pragma once

// Main-thread-only officer model controls. Forget before reload; it revokes callbacks and drops roots without UI calls.

#include "features/officer_preview_state.h"
#include "game/officer_showcase.h"
#include "settings/native_boolean_callback.h"

#include <il2cpp/il2cpp.h>
#include <unity/ui.h>

#include <memory>
#include <string_view>
#include <utility>
#include <vector>

namespace officer_preview
{
class OfficerPreviewUi
{
public:
  using Reset = void (*)(OfficerShowcaseViewController*);

  OfficerPreviewUi()                                   = default;
  OfficerPreviewUi(const OfficerPreviewUi&)            = delete;
  OfficerPreviewUi& operator=(const OfficerPreviewUi&) = delete;

  UiAcquireResult Ensure(OfficerShowcaseViewController* owner, Reset reset)
  {
    if (!reset) {
      SetVisible(false);
      return UiAcquireResult::kFailed;
    }
    if (!owner || !unity::Alive(owner)) {
      SetVisible(false);
      return UiAcquireResult::kNotReady;
    }
    if (owner_.Get() == owner && ready()) {
      binding_->reset = reset;
      return UiAcquireResult::kReady;
    }
    DestroyOwned();
    auto owner_root = il2cpp::GcHandle::Strong(owner);
    auto donor      = il2cpp::GcHandle::Strong(owner->FontDonor());
    auto font       = il2cpp::GcHandle::Strong(donor ? donor.Get<unity::TMP_Text>()->font() : nullptr);
    auto parent     = il2cpp::GcHandle::Strong(unity::CanvasRoot(owner->transform()));
    if (!unity::Alive(donor.Get()) || !unity::Alive(font.Get()) || !unity::Alive(parent.Get()))
      return UiAcquireResult::kNotReady;

    ProvisionalObject root;
    auto*             root_rect =
        unity::CreateUiObject("CommunityMod_OfficerPreviewControls", parent.Get<unity::Transform>(), root.object);
    auto* object = root.object.Get<unity::GameObject>();
    if (!root_rect || !object || root_rect->parent() != parent.Get() || !Exclude(object))
      return UiAcquireResult::kFailed;
    root_rect->Place({0, 1}, {0, 1}, {0, 1}, {0, 0}, {0, 0});

    ProvisionalObject reset_root;
    auto*             reset_rect   = unity::CreateUiObject("OfficerPreview_ResetView", root_rect, reset_root.object);
    auto*             reset_object = reset_root.object.Get<unity::GameObject>();
    auto              image =
        il2cpp::GcHandle::Strong(reset_rect && reset_object ? reset_object->AddComponent<unity::Image>() : nullptr);
    auto button = il2cpp::GcHandle::Strong(image ? reset_object->AddComponent<unity::Button>() : nullptr);
    if (!reset_rect || reset_rect->parent() != root_rect || !button || !Exclude(reset_object)
        || !image.Get<unity::Image>()->TryCall<"set_raycastTarget", void(bool)>(true)
        || !button.Get<unity::Button>()->TryCall<"set_targetGraphic">(image.Get<unity::Image>())
        || !button.Get<unity::Button>()->TryCall<"set_transition", void(int32_t)>(int32_t{0}))
      return UiAcquireResult::kFailed;
    reset_rect->Place({0, 1}, {0, 1}, {0, 1}, {130, 32}, {24, -76});
    image.Get<unity::Image>()->SetColor({.08f, .20f, .27f, .96f});

    auto reset_text = MakeText("OfficerPreview_ResetLabel", reset_rect, font.Get<il2cpp::Object>(), "Reset officer", 18,
                               {130, 32}, {0, 0}, unity::TMP_Text::Alignment::Center);
    auto hint       = MakeText("OfficerPreview_DragHint", root_rect, font.Get<il2cpp::Object>(),
                               "Left-drag: look | Wheel: zoom | Right-drag: turn officer", 16, {600, 32}, {170, -76},
                               unity::TMP_Text::Alignment::Left);
    if (!reset_text || !hint)
      return UiAcquireResult::kFailed;

    auto registration = std::make_unique<CallbackBinding>();
    // The harmless native method supplies signature metadata only; every executable callback entry is replaced.
    if (!registration->callback.Initialize(
            OfficerShowcaseViewController::Class::Method<void()>("UpdateLocalization").Info(), DispatchReset))
      return UiAcquireResult::kFailed;
    auto* binding = registration.get();
    // Unity may retain this MethodInfo after a view is retired. Keep the schema stable and revoke its state.
    Bindings().push_back(std::move(registration));
    auto listener = il2cpp::GcHandle::Strong(
        il2cpp::NewClosedDelegate(unity::UnityAction::Class::Raw(), owner, il2cpp::Method(binding->callback.method())));
    auto event = il2cpp::GcHandle::Strong(button.Get<unity::Button>()->onClick());
    if (!listener || !event || !event.Get<unity::ButtonClickedEvent>()->AddListener(listener.Get<unity::UnityAction>())
        || !reset_object->TryCall<"SetActive", void(bool)>(true))
      return UiAcquireResult::kFailed;
    auto callback_owner = il2cpp::GcHandle::Weak(owner);
    if (!callback_owner)
      return UiAcquireResult::kFailed;

    owner_               = std::move(owner_root);
    font_                = std::move(font);
    root_                = std::move(root.object);
    button_              = std::move(button);
    reset_text_          = std::move(reset_text);
    hint_                = std::move(hint);
    listener_            = std::move(listener);
    binding_             = binding;
    binding_->owner      = std::move(callback_owner);
    binding_->reset      = reset;
    binding_->active     = true;
    reset_root.published = true;
    root.published       = true;
    return UiAcquireResult::kReady;
  }

  void SetVisible(bool visible)
  {
    if (!binding_)
      return;
    binding_->visible = false;
    auto* root        = root_.Get<unity::GameObject>();
    if (!unity::Alive(root)) {
      Forget();
      return;
    }
    if (shown_ == visible || root->TryCall<"SetActive", void(bool)>(visible)) {
      shown_            = visible;
      binding_->visible = visible;
    }
  }

  void Forget()
  {
    Revoke();
    binding_ = nullptr;
    listener_.Reset();
    hint_.Reset();
    reset_text_.Reset();
    button_.Reset();
    root_.Reset();
    font_.Reset();
    owner_.Reset();
    shown_ = false;
  }

  bool ready() const
  {
    return binding_ && binding_->active && unity::Alive(owner_.Get()) && unity::Alive(root_.Get())
           && unity::Alive(button_.Get()) && unity::Alive(reset_text_.Get()) && unity::Alive(hint_.Get());
  }

  OfficerShowcaseViewController* owner() const
  { return owner_.Get<OfficerShowcaseViewController>(); }

private:
  struct ProvisionalObject {
    il2cpp::GcHandle object;
    bool             published = false;
    ~ProvisionalObject()
    {
      if (!published && unity::Alive(object.Get()))
        unity::Destroy(object.Get());
    }
  };
  struct CallbackBinding {
    mod_settings::NativeCallback<void> callback;
    il2cpp::GcHandle                   owner;
    Reset                              reset  = nullptr;
    bool                               active = false, visible = false;
  };

  static std::vector<std::unique_ptr<CallbackBinding>>& Bindings()
  {
    static auto* bindings = new std::vector<std::unique_ptr<CallbackBinding>>;
    return *bindings;
  }

  static void DispatchReset(Il2CppObject* target, const MethodInfo* method)
  {
    for (const auto& binding : Bindings()) {
      if (binding->callback.method() != method || !binding->active || !binding->visible || !binding->reset)
        continue;
      auto owner = il2cpp::GcHandle::Strong(binding->owner.Get());
      if (owner.Get() == target && unity::Alive(owner.Get())
          && owner.Get<OfficerShowcaseViewController>()->isActiveAndEnabled())
        binding->reset(owner.Get<OfficerShowcaseViewController>());
      return;
    }
  }

  static bool Exclude(unity::GameObject* object)
  {
    auto* layout = object ? object->AddComponent<unity::LayoutElement>() : nullptr;
    return layout && layout->ExcludeFromLayout();
  }

  static il2cpp::GcHandle MakeText(std::string_view name, unity::RectTransform* parent, il2cpp::Object* font,
                                   std::string_view text, float size, unity::Vector2 extent, unity::Vector2 position,
                                   unity::TMP_Text::Alignment alignment)
  {
    ProvisionalObject root;
    auto*             rect   = unity::CreateUiObject(name, parent, root.object);
    auto*             object = root.object.Get<unity::GameObject>();
    auto  label = il2cpp::GcHandle::Strong(rect && object ? object->AddComponent<unity::TextMeshProUGUI>() : nullptr);
    auto* value = label.Get<unity::TextMeshProUGUI>();
    if (!rect || rect->parent() != parent || !value || !Exclude(object) || !value->TryCall<"set_font">(font)
        || !value->TryCall<"set_fontSize", void(float)>(size) || !value->TryCall<"set_alignment">(alignment)
        || !value->TryCall<"set_raycastTarget", void(bool)>(false)
        || !value->TryCall<"set_enableWordWrapping", void(bool)>(false)
        || !value->TryCall<"set_enableAutoSizing", void(bool)>(false)
        || !value->TryCall<"set_richText", void(bool)>(false) || !value->TryCall<"set_text">(il2cpp::NewString(text)))
      return {};
    rect->Place({0, 1}, {0, 1}, {0, 1}, extent, position);
    value->SetColor({.86f, .94f, .98f, 1});
    value->SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
    if (!object->TryCall<"SetActive", void(bool)>(true))
      return {};
    root.published = true;
    return label;
  }

  void Revoke()
  {
    if (binding_) {
      binding_->active  = false;
      binding_->visible = false;
      binding_->reset   = nullptr;
      binding_->owner.Reset();
    }
  }

  void DestroyOwned()
  {
    Revoke();
    if (auto* root = root_.Get<unity::GameObject>(); unity::Alive(root)) {
      root->SetActive(false);
      unity::Destroy(root);
    }
    Forget();
  }

  il2cpp::GcHandle owner_, font_, root_, button_, reset_text_, hint_, listener_;
  CallbackBinding* binding_ = nullptr;
  bool             shown_   = false;
};
} // namespace officer_preview

#pragma once

#include "features/settings_dialog.h"
#include <il2cpp/il2cpp.h>
#include <unity/ui.h>

// Shared by the event tracker and the Bulk Claim dropdowns.
class DropdownControls
{
protected:
  using Align = unity::TMP_Text::Alignment;
  static constexpr unity::Color blue{0.11f, 0.39f, 0.61f, 1}, edge{0.44f, 0.73f, 0.92f, 1};
  il2cpp::GcHandle              root_, font_;

  static void Destroy(il2cpp::GcHandle& handle)
  {
    if (auto* object = handle.Get<unity::GameObject>(); unity::Alive(object)) {
      object->SetActive(false);
      unity::Destroy(object);
    }
    handle.Reset();
  }

  static unity::RectTransform* Part(unity::RectTransform* parent, il2cpp::GcHandle& handle, std::string_view name,
                                    float x, float y, float w, float h, unity::Color color)
  {
    auto* rect = unity::CreateUiObject(name, parent, handle);
    auto* bg   = rect ? AddDialogImage(handle.Get<unity::GameObject>(), color) : nullptr;
    if (!bg)
      return nullptr;
    rect->Place({0, 1}, {0, 1}, {0, 1}, {w, h}, {x, -y});
    bg->SetRaycastTarget(true);
    return rect;
  }

  bool Text(unity::RectTransform* parent, std::string_view value, float x, float y, float w, float h, float size,
            Align align, unity::Color color = {1, 1, 1, 1}, bool wrap = false)
  {
    const auto bounds = parent->rect();
    auto*      text   = AddDialogText(parent, "Label", font_.Get<il2cpp::Object>(), size, {w, h},
                                      {x + (w - bounds.width) / 2, (bounds.height - h) / 2 - y}, align);
    if (!text)
      return false;
    text->SetEnableWordWrapping(wrap);
    text->SetEnableAutoSizing(false);
    text->SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
    text->SetColor(color);
    text->SetText(value);
    return true;
  }

  static il2cpp::GcHandle Button(unity::GameObject* object)
  {
    auto* toggle = object->AddComponent<unity::Toggle>();
    auto* image  = object->GetComponent<unity::Image>();
    if (!toggle || !image)
      return {};
    toggle->SetTargetGraphic(image);
    toggle->SetIsOn(false);
    const auto state = toggle->TryCall<"get_isOn", bool()>();
    return state && !state.value ? il2cpp::GcHandle::Strong(toggle) : il2cpp::GcHandle{};
  }
};

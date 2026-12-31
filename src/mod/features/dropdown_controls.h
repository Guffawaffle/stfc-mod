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
            Align align, unity::Color color = {1, 1, 1, 1}, bool wrap = false, il2cpp::GcHandle* label = nullptr)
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
    if (label) {
      auto* transform = text->transform();
      auto* rect      = transform ? transform->As<unity::RectTransform>() : nullptr;
      if (!rect)
        return false;
      rect->Place({0, .5f}, {1, .5f}, {.5f, .5f}, {w - bounds.width, h}, {0, (bounds.height - h) / 2 - y});
      *label = il2cpp::GcHandle::Strong(text);
    }
    return !label || *label;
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

// Borrow only artwork. The native widget and its callbacks stay with its owner.
struct DropdownArt {
  unity::Sprite *face{}, *tab{}, *icon{};
  explicit       operator bool() const
  { return unity::Alive(face) && unity::Alive(tab) && unity::Alive(icon); }
};

// Both menus live on their screen's own canvas. The opener and list are
// siblings so that interacting with the list never toggles the opener.
class DropdownMenu : protected DropdownControls
{
protected:
  il2cpp::GcHandle panel_, opener_, arrow_;

  bool native_arrow_{};

  static bool Paint(unity::RectTransform* rect, unity::Sprite* sprite, bool sliced = false, bool raycast = true)
  {
    auto* object = rect ? rect->gameObject() : nullptr;
    auto* image  = object ? object->GetComponent<unity::Image>() : nullptr;
    if (!image)
      return false;
    image->SetRaycastTarget(raycast);
    image->SetSprite(sprite);
    image->SetType(sliced ? unity::Image::Type::Sliced : unity::Image::Type::Simple);
    return true;
  }

  bool NativeChevron(unity::RectTransform* parent, float width, float header, const DropdownArt& art)
  {
    il2cpp::GcHandle handle;
    auto*            tab = Part(parent, handle, "Tab", (width - 78) / 2, header - 25, 78, 43, {1, 1, 1, 1});
    if (!Paint(tab, art.tab))
      return false;
    auto* icon = Part(tab, arrow_, "Chevron", 33.75f, 12, 10.5f, 19, {.63f, .83f, .90f, 1});
    if (!Paint(icon, art.icon, false, false))
      return false;
    icon->Place({.5f, .5f}, {.5f, .5f}, {.5f, .5f}, {10.5f, 19}, {});
    tab->Place({.5f, 1}, {.5f, 1}, {.5f, .5f}, {78, 43}, {0, 3.5f - header});
    PointUp(false);
    arrow_.Get<unity::GameObject>()->SetActive(true);
    handle.Get<unity::GameObject>()->SetActive(true);
    return true;
  }

  // The chevron is drawn with two strokes so it works with the card font in every locale.
  bool Chevron(unity::RectTransform* parent, float width, float header)
  {
    auto* tab = Part(parent, arrow_, "Chevron", (width - 58) / 2, header - 12, 58, 24, blue);
    if (!tab)
      return false;
    tab->Place({0.5f, 1}, {0.5f, 1}, {0.5f, 0.5f}, {58, 24}, {0, -header});
    for (float side : {-1.f, 1.f}) {
      auto* bar       = AddDialogPart(tab, "Stroke", {12, 2}, {side * 5, 0});
      auto* image     = AddDialogImage(bar, {0.72f, 0.90f, 1, 1});
      auto* transform = bar ? bar->transform() : nullptr;
      if (!image || !transform)
        return false;
      image->SetRaycastTarget(false);
      transform->SetLocalEulerAngles({0, 0, side * 32});
    }
    arrow_.Get<unity::GameObject>()->SetActive(true);
    return true;
  }

  void PointUp(bool up)
  {
    if (auto* tab = arrow_.Get<unity::GameObject>(); unity::Alive(tab)) {
      if (auto* stroke = tab->transform())
        stroke->SetLocalEulerAngles({0, 0, native_arrow_ ? (up ? -90.f : 90.f) : (up ? 180.f : 0.f)});
    }
  }

  bool CreateOpener(unity::RectTransform* parent, il2cpp::Object* font, std::string_view name, std::string_view title,
                    float width, float header, float anchor, float x, float top, float size, DropdownArt art = {},
                    il2cpp::GcHandle* label = nullptr)
  {
    native_arrow_ = static_cast<bool>(art);
    font_        = il2cpp::GcHandle::Strong(font);
    auto* rect    = Part(parent, root_, name, 0, 0, width, header, native_arrow_ ? unity::Color{1, 1, 1, 1} : edge);
    auto* object = root_.Get<unity::GameObject>();
    auto* layout = rect ? object->AddComponent<unity::LayoutElement>() : nullptr;
    if (!font_ || !layout || !layout->ExcludeFromLayout())
      return false;
    rect->Place({anchor, 1}, {anchor, 1}, {anchor, 1}, {width, header}, {x, -top});
    opener_ = Button(object);
    if (!opener_)
      return false;
    il2cpp::GcHandle fill;
    auto*            face = native_arrow_ ? rect : Part(rect, fill, "Header", 2, 2, width - 4, header - 4, blue);
    if (!face || (native_arrow_ && !Paint(face, art.face, true))
        || !Text(face, title, native_arrow_ ? 2.f : 0.f, native_arrow_ ? 0.f : -2.f, width - 4, header - 4, size,
                 Align::Center, {1, 1, 1, 1}, false, label))
      return false;
    if (label && !native_arrow_)
      face->Place({0, 0}, {1, 1}, {.5f, .5f}, {-4, -4}, {});
    if (!(native_arrow_ ? NativeChevron(rect, width, header, art) : Chevron(rect, width, header)))
      return false;
    if (fill)
      fill.Get<unity::GameObject>()->SetActive(true);
    object->SetActive(true);
    return true;
  }

  void Collapse()
  {
    if (auto* button = opener_.Get<unity::Toggle>(); unity::Alive(button))
      button->SetIsOn(false);
    PointUp(false);
    Destroy(panel_);
  }

  void DestroyOpener()
  {
    Destroy(root_);
    arrow_.Reset();
    opener_.Reset();
    font_.Reset();
  }

public:
  bool Exists() const
  { return unity::Alive(root_.Get()) && unity::Alive(opener_.Get()); }
  bool Open() const
  { return static_cast<bool>(panel_); }
  bool Expanded() const
  {
    auto* button = opener_.Get<unity::Toggle>();
    return unity::Alive(button) && button->isOn();
  }
};

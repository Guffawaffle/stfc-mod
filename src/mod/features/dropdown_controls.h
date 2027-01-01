#pragma once

#include "features/dropdown_style.h"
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
            Align align, unity::Color color = {1, 1, 1, 1}, bool wrap = false, il2cpp::GcHandle* label = nullptr,
            bool rich = false)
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
    if (rich)
      text->SetRichText(true);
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

// Three fixed sizes, kept independently of the stores. No screen objects or
// callbacks in this cache. Like the tracker, avoid static GC teardown on exit.
class DropdownArt
{
  il2cpp::GcHandle texture_, sprite_;

  unity::Sprite* Load(dropdown_style::Shape shape)
  {
    auto* texture = texture_.Get<unity::Texture2D>();
    if (!unity::Alive(texture)) {
      sprite_.Reset();
      texture_ = il2cpp::GcHandle::Strong(
          unity::Texture2D::FromRgba32(shape.width, shape.height, dropdown_style::Pixels(shape)));
      texture = texture_.Get<unity::Texture2D>();
      if (!unity::Alive(texture))
        return nullptr;
    }
    auto* sprite = sprite_.Get<unity::Sprite>();
    if (!unity::Alive(sprite)) {
      const unity::Rect rect{0, 0, float(shape.width), float(shape.height)};
      sprite_ = il2cpp::GcHandle::Strong(unity::Sprite::Create(texture, rect, {.5f, .5f}));
      sprite  = sprite_.Get<unity::Sprite>();
    }
    return unity::Alive(sprite) ? sprite : nullptr;
  }

public:
  static unity::Sprite* Face(float width)
  {
    static auto& small = *new DropdownArt;
    static auto& large = *new DropdownArt;
    if (width == dropdown_style::compact.width)
      return small.Load(dropdown_style::compact);
    return width == dropdown_style::wide.width ? large.Load(dropdown_style::wide) : nullptr;
  }

  static unity::Sprite* Tab()
  {
    static auto& tab = *new DropdownArt;
    return tab.Load(dropdown_style::tab);
  }
};

// Both menus live on their screen's own canvas. The opener and list are
// siblings so that interacting with the list never toggles the opener.
class DropdownMenu : protected DropdownControls
{
protected:
  il2cpp::GcHandle panel_, opener_, arrow_;

  enum class Finish { Plain, Blue };
  bool painted_{};

  static bool Paint(unity::RectTransform* rect, unity::Sprite* sprite)
  {
    auto* object = rect ? rect->gameObject() : nullptr;
    auto* image  = object ? object->GetComponent<unity::Image>() : nullptr;
    if (!image || !sprite)
      return false;
    image->SetSprite(sprite);
    image->SetType(unity::Image::Type::Simple);
    return true;
  }

  // Draw both opener and split-button chevrons independently of the card font.
  static bool DrawChevron(unity::RectTransform* tab, bool up)
  {
    for (float side : {-1.f, 1.f}) {
      auto* bar       = AddDialogPart(tab, "Stroke", {12, 2}, {side * 5, 0});
      auto* image     = AddDialogImage(bar, {0.72f, 0.90f, 1, 1});
      auto* transform = bar ? bar->transform() : nullptr;
      if (!image || !transform)
        return false;
      image->SetRaycastTarget(false);
      transform->SetLocalEulerAngles({0, 0, side * (up ? -32 : 32)});
    }
    return true;
  }

  bool Chevron(unity::RectTransform* parent, float width, float header, unity::Sprite* sprite)
  {
    // Only the narrow tab extends the face's hit area. Rotate the passive
    // arrow alone so the highlight on the tab always stays at the top.
    il2cpp::GcHandle handle;
    const float      w    = sprite ? dropdown_style::tab.width : 58;
    const float      h    = dropdown_style::tab.height;
    const float      drop = sprite ? dropdown_style::drop : h / 2;
    auto*            tab =
        Part(parent, handle, "Tab", (width - w) / 2, header - h + drop, w, h, sprite ? unity::Color{1, 1, 1, 1} : blue);
    if (!tab || (sprite && !Paint(tab, sprite)))
      return false;
    tab->Place({.5f, 1}, {.5f, 1}, {.5f, .5f}, {w, h}, {0, h / 2 - header - drop});
    auto* arrow = unity::CreateUiObject("Chevron", tab, arrow_);
    if (!arrow)
      return false;
    arrow->Place({.5f, .5f}, {.5f, .5f}, {.5f, .5f}, {20, 10}, {});
    if (!DrawChevron(arrow, false))
      return false;
    arrow_.Get<unity::GameObject>()->SetActive(true);
    handle.Get<unity::GameObject>()->SetActive(true);
    return true;
  }

  void PointUp(bool up)
  {
    if (auto* tab = arrow_.Get<unity::GameObject>(); unity::Alive(tab)) {
      if (auto* stroke = tab->transform())
        stroke->SetLocalEulerAngles({0, 0, up ? 180.f : 0.f});
    }
  }

  bool CreateOpener(unity::RectTransform* parent, il2cpp::Object* font, std::string_view name, std::string_view title,
                    float width, float header, float anchor, float x, float top, float size,
                    Finish finish = Finish::Plain, il2cpp::GcHandle* label = nullptr)
  {
    auto* background = finish == Finish::Blue ? DropdownArt::Face(width) : nullptr;
    auto* tab        = background ? DropdownArt::Tab() : nullptr;
    painted_         = background && tab;
    font_        = il2cpp::GcHandle::Strong(font);
    auto* rect       = Part(parent, root_, name, 0, 0, width, header, painted_ ? unity::Color{1, 1, 1, 1} : edge);
    auto* object = root_.Get<unity::GameObject>();
    auto* layout = rect ? object->AddComponent<unity::LayoutElement>() : nullptr;
    if (!font_ || !layout || !layout->ExcludeFromLayout())
      return false;
    rect->Place({anchor, 1}, {anchor, 1}, {anchor, 1}, {width, header}, {x, -top});
    opener_ = Button(object);
    if (!opener_)
      return false;
    il2cpp::GcHandle fill;
    auto*            face = painted_ ? rect : Part(rect, fill, "Header", 2, 2, width - 4, header - 4, blue);
    if (!face || (painted_ && !Paint(face, background))
        || !Text(face, title, painted_ ? 2.f : 0.f, painted_ ? 0.f : -2.f, width - 4, header - 4, size, Align::Center,
                 {1, 1, 1, 1}, false, label))
      return false;
    if (label && !painted_)
      face->Place({0, 0}, {1, 1}, {.5f, .5f}, {-4, -4}, {});
    if (!Chevron(rect, width, header, tab))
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
  bool Painted() const
  { return painted_; }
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

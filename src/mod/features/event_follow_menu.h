#pragma once

#include "features/checkbox.h"
#include "features/event_follow.h"
#include "features/settings_dialog.h"

#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/ui.h>

#include <algorithm>
#include <string_view>

namespace event_follow
{
class FollowControls
{
protected:
  using Align                         = unity::TMP_Text::Alignment;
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

class DetailButton : private FollowControls
{
  il2cpp::GcHandle toggle_;

public:
  bool Clicked() const
  {
    auto* toggle = toggle_.Get<unity::Toggle>();
    return unity::Alive(toggle) && toggle->isOn();
  }

  void Clear()
  {
    Destroy(root_);
    toggle_.Reset();
    font_.Reset();
  }

  bool Place(DetailPosition position)
  {
    auto* root = root_.Get<unity::GameObject>();
    auto* rect = unity::Alive(root) ? root->GetComponent<unity::RectTransform>() : nullptr;
    if (!rect || !unity::Alive(toggle_.Get()))
      return false;
    rect->Place({0, 1}, {0, 1}, {0, .5f}, {position.width, position.height}, {position.x, -position.y});
    return true;
  }

  bool Create(unity::RectTransform* parent, unity::TMP_FontAsset* font, DetailPosition position, bool followed,
              bool enabled)
  {
    constexpr float w = DetailPosition::width, h = DetailPosition::height;
    font_        = il2cpp::GcHandle::Strong(font);
    auto* rect   = Part(parent, root_, "CommunityMod_DetailFollow", 0, 0, w, h, edge);
    auto* root   = root_.Get<unity::GameObject>();
    auto* layout = rect ? root->AddComponent<unity::LayoutElement>() : nullptr;
    if (!font_ || !layout || !layout->ExcludeFromLayout())
      return false;
    il2cpp::GcHandle fill;
    auto* face = Part(rect, fill, "Action", 2, 2, w - 4, h - 4, enabled ? blue : unity::Color{.15f, .21f, .25f, 1});
    toggle_    = Button(root);
    if (!face || !Place(position) || !toggle_.Get<unity::Toggle>()->TryCall<"set_interactable", void(bool)>(enabled)
        || !Text(face, followed ? "UNFOLLOW" : "FOLLOW", 0, -2, w - 4, h - 4, 25, Align::Center))
      return false;
    fill.Get<unity::GameObject>()->SetActive(true);
    root->SetActive(true);
    return true;
  }
};

// The Favors layout on the Events canvas. Only the rows belong to the ScrollRect.
// The header, bulk actions and status stay put even during a drag.
class Menu : private FollowControls
{
  static constexpr float width = 576, header = 50, list_top = 72, row_height = 88, footer = 44;
  struct Control {
    il2cpp::GcHandle toggle;
    Click            click;
    bool             initial;
  };
  il2cpp::GcHandle     panel_, opener_, arrow_, content_;
  std::vector<Control> controls_;

  bool ButtonAt(unity::RectTransform* panel, Action action, std::string_view label, bool enabled, float x, float y,
                float w, float h)
  {
    const bool         clear = action == Action::AskClear || action == Action::Clear;
    const unity::Color color = !enabled ? unity::Color{0.15f, 0.21f, 0.25f, 1}
                               : clear  ? unity::Color{0.44f, 0.20f, 0.22f, 1}
                                        : blue;
    il2cpp::GcHandle   child;
    auto*              rect = Part(panel, child, "Action", x, y, w, h, color);
    if (!rect
        || !Text(rect, label, 2, 0, w - 4, h, 18, Align::Center, enabled ? unity::Color{1, 1, 1, 1} : kDialogTextColor))
      return false;
    auto* object = child.Get<unity::GameObject>();
    if (enabled) {
      auto control = Button(object);
      if (!control)
        return false;
      controls_.push_back({std::move(control), {action}, false});
    }
    object->SetActive(true);
    return true;
  }

  bool Row(unity::RectTransform* content, const Item& item, size_t index, const Choices& choices)
  {
    const bool       checked = choices.Selected(item.id);
    constexpr float  h       = row_height - 2;
    constexpr float  w       = width - 4;
    il2cpp::GcHandle child;
    auto*            row = Part(content, child, "Event", 2, row_height * static_cast<float>(index), w, h,
                                checked ? unity::Color{0.07f, 0.33f, 0.37f, 1} : unity::Color{0.11f, 0.18f, 0.22f, 1});
    const bool       milestone = item.track == Track::Milestones;
    const unity::Color type      = item.track == Track::Leaderboard && item.solo ? unity::Color{0.36f, 0.90f, 0.83f, 1}
                                   : !milestone                                  ? unity::Color{0.82f, 0.72f, 1, 1}
                                   : item.solo                                   ? unity::Color{0.49f, 0.87f, 1, 1}
                                                                                 : unity::Color{1, 0.81f, 0.46f, 1};
    if (!row || !Text(row, item.Label(), 0, 0, 72, h, milestone ? 22 : 18, Align::Center, type)
        || !Text(row, MenuTitle(item), 76, 4, w - 186, 50, 20, Align::Left, {1, 1, 1, 1}, true)
        || !Text(row, item.progress, 76, 54, w - 186, 24, 18, Align::Left,
                 checked ? unity::Color{0.55f, 1, 0.72f, 1} : kDialogTextColor))
      return false;

    if (checked) {
      const auto origin = choices.Origin(item.id);
      const auto source = origin == Source::Manual ? "Manual"
                          : origin == Source::Sms  ? "All SMS"
                          : origin == Source::Ams  ? "All AMS"
                                                   : "Add All";
      if (!Text(row, source, w - 104, 52, 94, 22, 16, Align::Center, kDialogTextColor))
        return false;
    }
    const char* failure = nullptr;
    auto* toggle    = CreateModCheckbox(row, "Track", "Follow", font_.Get<il2cpp::Object>(), 40, checked, failure, 2);
    auto* transform = toggle ? toggle->transform() : nullptr;
    auto* box       = transform ? transform->As<unity::RectTransform>() : nullptr;
    if (!box)
      return false;
    auto       control = il2cpp::GcHandle::Strong(toggle);
    const auto state   = toggle->TryCall<"get_isOn", bool()>();
    if (!control || !state || state.value != checked)
      return false;
    const float lift = checked ? 10.f : 0.f;
    box->Place({1, 0.5f}, {1, 0.5f}, {1, 0.5f}, {94, 40}, {-10, lift});
    // Keep the whole row clickable. The checkbox owns the hit area so a drag cancels the click.
    auto* hit   = AddDialogPart(box, "RowHit", {w, h}, {57 - w / 2, -lift});
    auto* image = AddDialogImage(hit, {0, 0, 0, 0});
    if (!image)
      return false;
    image->SetRaycastTarget(true);
    controls_.push_back({std::move(control), {Action::Toggle, index}, checked});
    child.Get<unity::GameObject>()->SetActive(true);
    return true;
  }

  // The game's input module already scales wheel deltas by platform. Match native vertical lists.
  bool List(unity::RectTransform* panel, const Preview& preview, const Choices& choices, float height, float offset)
  {
    il2cpp::GcHandle viewport, body;
    auto*            view   = Part(panel, viewport, "Viewport", 0, list_top, width, height, {0.16f, 0.32f, 0.39f, 1});
    auto*            object = viewport.Get<unity::GameObject>();
    if (!view || !object->AddComponent<unity::RectMask2D>())
      return false;
    auto* scroll  = object->AddComponent<unity::ScrollRect>();
    auto* content = unity::CreateUiObject("Rows", view, body);
    if (!scroll || !content)
      return false;
    const auto full = std::max(height, row_height * static_cast<float>(preview.items.size()));
    content->Place({0, 1}, {0, 1}, {0, 1}, {width, full}, {0, std::clamp(offset, 0.f, full - height)});
    content_ = il2cpp::GcHandle::Strong(content);
    if (!content_ || !scroll->TryCall<"set_viewport", void(unity::RectTransform*)>(view)
        || !scroll->TryCall<"set_content", void(unity::RectTransform*)>(content)
        || !scroll->TryCall<"set_horizontal", void(bool)>(false) || !scroll->TryCall<"set_vertical", void(bool)>(true)
        || !scroll->TryCall<"set_movementType", void(int32_t)>(2)
        || !scroll->TryCall<"set_scrollSensitivity", void(float)>(1.f))
      return false;
    for (size_t i = 0; i < preview.items.size(); ++i) {
      const auto& item = preview.items[i];
      if (!Row(content, item, i, choices))
        return false;
    }
    body.Get<unity::GameObject>()->SetActive(true);
    object->SetActive(true);
    return true;
  }

  // The chevron is drawn with two strokes so it works with the card font in every locale.
  bool Chevron(unity::RectTransform* parent)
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
        stroke->SetLocalEulerAngles({0, 0, up ? 180.f : 0.f});
    }
  }

  static float Top(float canvas_width)
  { return canvas_width >= 1260 + width ? 12.f : 84.f; }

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

  void Close()
  {
    if (auto* button = opener_.Get<unity::Toggle>(); unity::Alive(button))
      button->SetIsOn(false);
    PointUp(false);
    Destroy(panel_);
    content_.Reset();
    controls_.clear();
  }
  void Clear()
  {
    Close();
    Destroy(root_);
    arrow_.Reset();
    opener_.Reset();
    font_.Reset();
  }

  bool Create(unity::RectTransform* parent, il2cpp::Object* font)
  {
    const auto bounds = parent->rect();
    if (!(bounds.width >= width + 32 && bounds.height >= 680))
      return false;
    font_        = il2cpp::GcHandle::Strong(font);
    auto* rect   = Part(parent, root_, "CommunityMod_EventFollows", 0, 0, width, header, edge);
    auto* object = root_.Get<unity::GameObject>();
    auto* layout = rect ? object->AddComponent<unity::LayoutElement>() : nullptr;
    if (!font_ || !layout || !layout->ExcludeFromLayout())
      return false;
    rect->Place({1, 1}, {1, 1}, {1, 1}, {width, header}, {-16, -Top(bounds.width)});
    il2cpp::GcHandle fill;
    auto*            face = Part(rect, fill, "Header", 2, 2, width - 4, header - 4, blue);
    opener_               = Button(object);
    if (!opener_ || !face || !Text(face, "FOLLOW EVENTS", 0, -2, width - 4, header - 4, 25, Align::Center)
        || !Chevron(rect))
      return false;
    fill.Get<unity::GameObject>()->SetActive(true);
    object->SetActive(true);
    return true;
  }

  Click Read() const
  {
    for (const auto& control : controls_) {
      auto* toggle = control.toggle.Get<unity::Toggle>();
      if (!unity::Alive(toggle))
        return {Action::Close};
      const auto state = toggle->TryCall<"get_isOn", bool()>();
      if (!state)
        return {Action::Close};
      if (state.value != control.initial)
        return control.click;
    }
    return {};
  }

  bool Show(const Preview& preview, const Choices& choices, std::string_view status, bool confirm_clear = false)
  {
    auto*       rows   = content_.Get<unity::RectTransform>();
    const float offset = unity::Alive(rows) ? rows->anchoredPosition().y : 0;
    Destroy(panel_);
    content_.Reset();
    controls_.clear();
    auto* object = root_.Get<unity::GameObject>();
    auto* parent = unity::Alive(object) ? object->GetComponent<unity::RectTransform>() : nullptr;
    auto* canvas = parent ? parent->parent() : nullptr;
    auto* host   = unity::Alive(canvas) ? canvas->As<unity::RectTransform>() : nullptr;
    if (!host || !unity::Alive(font_.Get()))
      return false;
    const auto bounds = host->rect();
    const auto top    = Top(bounds.width);
    const auto space  = bounds.height - top - header - list_top - footer - 12;
    if (!(space >= row_height && bounds.width >= width + 32))
      return false;
    parent->Place({1, 1}, {1, 1}, {1, 1}, {width, header}, {-16, -top});
    const auto  height = std::min(space, row_height * static_cast<float>(preview.items.size()));
    const float bottom = list_top + height;
    // Leave the header and chevron above the panel. Blank areas cannot collapse the drawer.
    auto* panel =
        Part(host, panel_, "CommunityMod_EventList", 0, 0, width, bottom + footer, {0.045f, 0.105f, 0.14f, 1});
    auto* layout = panel ? panel_.Get<unity::GameObject>()->AddComponent<unity::LayoutElement>() : nullptr;
    if (!layout || !layout->ExcludeFromLayout())
      return false;
    panel->Place({1, 1}, {1, 1}, {1, 1}, {width, bottom + footer}, {-16, -top - header});
    parent->TryCall<"SetAsLastSibling", void()>();
    const auto add = [&](Action action, std::string_view label, float x) {
      const auto count = preview.Plan(action, choices).add.size();
      return ButtonAt(panel, action, fmt::format("{} ({})", label, count), count > 0, x, 19, 182, 43);
    };
    if (!add(Action::Solo, "Add All SMS", 8) || !add(Action::Alliance, "Add All AMS", 197)
        || !add(Action::All, "Add All", 386) || (height > 0 && !List(panel, preview, choices, height, offset)))
      return false;
    const auto total = choices.ids.size();
    if (confirm_clear) {
      // Put Cancel under the original click so a double click cannot confirm the reset.
      if (!Text(panel, fmt::format("Forget all {} saved follows?", total), 12, bottom, 263, footer, 18, Align::Left,
                kDialogWarningColor)
          || !ButtonAt(panel, Action::Clear, "Clear All", total > 0, 278, bottom + 5, 144, 34)
          || !ButtonAt(panel, Action::Cancel, "Cancel", true, 428, bottom + 5, 140, 34))
        return false;
    } else {
      auto note = status.empty() ? fmt::format("{} listed", preview.items.size()) : std::string(status);
      if (status.empty() && preview.unavailable)
        note += fmt::format("  ·  {} unavailable", preview.unavailable);
      const auto bulk = choices.bulk.size();
      if (!Text(panel, note, 12, bottom, 259, footer, 18, Align::Left, kDialogTextColor)
          || !ButtonAt(panel, Action::ClearBulk, fmt::format("Clear Bulk ({})", bulk), bulk > 0, 278, bottom + 5, 144,
                       34)
          || !ButtonAt(panel, Action::AskClear, fmt::format("Clear All ({})", total), total > 0, 428, bottom + 5, 140,
                       34))
        return false;
    }
    panel_.Get<unity::GameObject>()->SetActive(true);
    PointUp(true);
    return true;
  }
};
} // namespace event_follow

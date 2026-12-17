#pragma once

#include "features/navigation_hud.h"

#include <il2cpp/il2cpp.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <span>
#include <string>
#include <utility>

namespace event_tracker
{
struct Row {
  std::string title;
  std::string progress;
};

// The frame owner supplies current rows. Only the drawer, font and our own UI live here.
class Hud
{
public:
  void Show(std::span<const Row> rows)
  {
    if (rows.empty())
      return Clear();
    const auto now       = Clock::now();
    const auto last_page = (rows.size() - 1) / lines_.size();
    auto       page      = std::min(page_, last_page);
    if (next_ && rows.size() == count_) {
      auto* toggle = next_.Get<unity::Toggle>();
      if (!unity::Alive(toggle))
        return Retry(now);
      const auto pressed = toggle->TryCall<"get_isOn", bool()>();
      if (!pressed)
        return Retry(now);
      if (pressed.value) {
        if (!toggle->TryCall<"set_isOn", void(bool)>(false))
          return Retry(now);
        page = page == last_page ? 0 : page + 1;
      }
    }
    const auto first = page * lines_.size();
    const auto shown = rows.subspan(first, std::min(rows.size() - first, lines_.size()));
    if (now < next_layout_ && (!root_ || (rows.size() == count_ && page == page_ && Matches(shown))))
      return;

    if (rows.size() != count_ || now >= next_owners_) {
      auto navigation = navigation_hud::FindNavigation();
      auto drawer     = navigation_hud::FindAllianceDrawer();
      auto anchor     = navigation_hud::FindDrawerAnchor(drawer.Get<HudAllianceAndNewsViewController>());
      if (!navigation || !unity::Alive(anchor.parent.Get()))
        return Retry(now);
      if (rows.size() != count_ || navigation.Get() != navigation_.Get() || anchor.parent.Get() != parent_.Get()) {
        Clear();
        navigation_ = std::move(navigation);
        parent_     = std::move(anchor.parent);
        if (!Create(rows.size()))
          return Retry(now);
      }
      next_owners_ = now + std::chrono::seconds(2);
    }
    next_layout_ = now + std::chrono::milliseconds(250);
    if (!navigation_hud::Active(navigation_.Get<HudNavigationViewController>()) || !Place())
      return Retry(now);

    // Keep Next in place on the final partial page and clear any unused labels.
    const Row empty;
    for (size_t i = 0; i < std::min(count_, lines_.size()); ++i) {
      auto&       line = lines_[i];
      const auto& row  = i < shown.size() ? shown[i] : empty;
      if (!Write(line.title, line.shown.title, row.title) || !Write(line.progress, line.shown.progress, row.progress))
        return Retry(now);
    }
    if (next_ && (range_.empty() || page_ != page)) {
      const auto caption = std::to_string(first + 1) + "–" + std::to_string(first + shown.size()) + " of "
                           + std::to_string(count_) + "    Next >";
      if (!Write(footer_, range_, caption))
        return Retry(now);
    }
    page_ = page;
    if (!visible_) {
      root_.Get<unity::GameObject>()->SetActive(true);
      visible_ = true;
    }
  }

  void Clear()
  {
    if (auto* panel = root_.Get<unity::GameObject>(); unity::Alive(panel)) {
      panel->SetActive(false);
      unity::Destroy(panel);
    }
    Reset();
  }

  // In-process reload owns scene destruction. Drop handles without invoking any Unity objects.
  void Reset()
  { *this = Hud{}; }

private:
  using Clock                   = std::chrono::steady_clock;
  static constexpr float kWidth = 360, kHeight = 48, kFooterHeight = 36;

  struct Line {
    il2cpp::GcHandle title, progress;
    Row              shown;
  };

  void Retry(Clock::time_point now)
  {
    Clear();
    next_layout_ = now + std::chrono::seconds(1);
  }

  bool Matches(std::span<const Row> rows) const
  {
    return std::equal(rows.begin(), rows.end(), lines_.begin(), [](const Row& row, const Line& line) {
      return row.title == line.shown.title && row.progress == line.shown.progress;
    });
  }

  static bool Write(const il2cpp::GcHandle& label, std::string& shown, const std::string& text)
  {
    auto* target = label.Get<unity::TextMeshProUGUI>();
    if (!unity::Alive(target))
      return false;
    if (shown == text)
      return true;
    auto* value = il2cpp::NewString(text);
    if (!value || !target->TryCall<"set_text", void(Il2CppString*)>(value))
      return false;
    shown = text;
    return true;
  }

  // The drawer and its timer and buff panels share the same canvas scale. Both panels use
  // their top edge as pivot, anchored against the bottom of the drawer.
  bool Place()
  {
    auto* parent = parent_.Get<unity::Transform>();
    auto* rect   = rect_.Get<unity::RectTransform>();
    if (!unity::Alive(parent) || !unity::Alive(root_.Get()) || !unity::Alive(rect) || rect->parent() != parent)
      return false;
    float y = -40;
    for (auto name : {"CommunityMod_AnomalyTimer", "CommunityMod_HyperthermicDecay"}) {
      auto* other = parent->Find(name);
      if (!unity::Alive(other))
        continue;
      auto* object = other->gameObject();
      if (!unity::Alive(object) || !object->activeSelf())
        continue;
      auto* panel = other->As<unity::RectTransform>();
      if (!panel)
        return false;
      const auto top    = panel->TryCall<"get_anchoredPosition", unity::Vector2>();
      const auto height = panel->rect().height;
      if (!top || !std::isfinite(top.value.y) || !std::isfinite(height) || height <= 0)
        return false;
      y = std::min(y, top.value.y - height - 8);
    }
    if (y != top_) {
      const auto height = kHeight * static_cast<float>(std::min(count_, lines_.size())) + 8;
      rect->Place({1, 0}, {1, 0}, {1, 1}, {kWidth, height + (next_ ? kFooterHeight : 0)}, {-4, y});
      top_ = y;
    }
    return true;
  }

  il2cpp::GcHandle FindFont() const
  {
    auto  names = navigation_hud::FindSystemNames(navigation_.Get<HudNavigationViewController>());
    auto* list  = names.Get<il2cpp::List<unity::Component*>>();
    if (!list)
      return {};
    const auto count = list->TryCall<"get_Count", int32_t>();
    for (int32_t i = 0; count && i < count.value; ++i) {
      auto  item   = list->TryCall<"get_Item", unity::Component*>(i);
      auto  owner  = navigation_hud::SystemNameObject(item ? item.value : nullptr);
      auto* object = owner.Get<unity::GameObject>();
      auto* text   = unity::Alive(object) ? object->GetComponent<unity::TextMeshProUGUI>() : nullptr;
      auto* font   = unity::Alive(text) ? text->font() : nullptr;
      if (unity::Alive(font))
        return il2cpp::GcHandle::Strong(font);
    }
    return {};
  }

  enum class Kind { Event, Progress, Footer };
  static il2cpp::GcHandle Label(unity::RectTransform* parent, il2cpp::Object* font, float y, Kind kind)
  {
    const auto       name = kind == Kind::Footer ? "Range" : kind == Kind::Event ? "Event" : "Progress";
    il2cpp::GcHandle child;
    auto*            rect  = unity::CreateUiObject(name, parent, child);
    auto*            owner = child.Get<unity::GameObject>();
    auto*            text  = rect && owner ? owner->AddComponent<unity::TextMeshProUGUI>() : nullptr;
    if (!text || !text->TryCall<"set_raycastTarget", void(bool)>(false))
      return {};
    rect->Place({0, 1}, {1, 1}, {0.5f, 1}, {-20, 22}, {0, y});
    text->SetFont(font);
    text->SetFontSize(18);
    text->SetAlignment(kind == Kind::Footer ? unity::TMP_Text::Alignment::Center : unity::TMP_Text::Alignment::Right);
    text->SetColor(kind == Kind::Progress ? unity::Color{1, 0.88f, 0.60f, 1} : unity::Color{1, 1, 1, 1});
    text->SetEnableWordWrapping(false);
    text->SetEnableAutoSizing(false);
    text->SetRichText(false);
    text->SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
    owner->SetActive(true);
    return il2cpp::GcHandle::Strong(text);
  }

  bool CreateFooter(unity::RectTransform* parent, il2cpp::Object* font)
  {
    // Only the small tinted button accepts pointer input. Its caption and the rest of the panel pass clicks through.
    il2cpp::GcHandle child;
    auto*            rect  = unity::CreateUiObject("Next", parent, child);
    auto*            owner = child.Get<unity::GameObject>();
    auto*            image = rect && owner ? owner->AddComponent<unity::Image>() : nullptr;
    if (!image || !image->TryCall<"set_raycastTarget", void(bool)>(true))
      return false;
    rect->Place({1, 0}, {1, 0}, {1, 0}, {216, 30}, {-6, 5});
    image->SetColor({0.10f, 0.31f, 0.43f, 0.96f});
    auto* toggle = owner->AddComponent<unity::Toggle>();
    if (!toggle || !toggle->TryCall<"set_isOn", void(bool)>(false))
      return false;
    toggle->SetTargetGraphic(image);
    next_   = il2cpp::GcHandle::Strong(toggle);
    footer_ = Label(rect, font, -4, Kind::Footer);
    if (!next_ || !footer_)
      return false;
    owner->SetActive(true);
    return true;
  }

  bool Create(size_t count)
  {
    auto font = FindFont();
    if (!font)
      return false;
    auto* rect   = unity::CreateUiObject("CommunityMod_EventTracker", parent_.Get<unity::Transform>(), root_);
    rect_        = il2cpp::GcHandle::Strong(rect);
    auto* panel  = root_.Get<unity::GameObject>();
    auto* layout = panel && rect_ ? panel->AddComponent<unity::LayoutElement>() : nullptr;
    if (!layout || !layout->ExcludeFromLayout())
      return false;
    auto* background = panel->AddComponent<unity::Image>();
    if (!background || !background->TryCall<"set_raycastTarget", void(bool)>(false))
      return false;
    background->SetColor({0.03f, 0.08f, 0.12f, 0.82f});
    for (size_t i = 0; i < std::min(count, lines_.size()); ++i) {
      const float y    = -6 - static_cast<float>(i) * kHeight;
      auto&       line = lines_[i];
      line.title       = Label(rect, font.Get<il2cpp::Object>(), y, Kind::Event);
      line.progress    = Label(rect, font.Get<il2cpp::Object>(), y - 22, Kind::Progress);
      if (!line.title || !line.progress)
        return false;
    }
    if (count > lines_.size() && !CreateFooter(rect, font.Get<il2cpp::Object>()))
      return false;
    count_ = count;
    return true;
  }

  il2cpp::GcHandle    navigation_, parent_, root_, rect_, next_, footer_;
  std::array<Line, 3> lines_{};
  std::string         range_;
  size_t              count_ = 0, page_ = 0;
  float               top_     = 0;
  bool                visible_ = false;
  Clock::time_point   next_layout_{}, next_owners_{};
};
} // namespace event_tracker

#pragma once
#include "features/bulk_history.h"
#include "features/dropdown_controls.h"
#include <cmath>
#include <spdlog/fmt/fmt.h>

namespace bulk_copy
{
struct Report {
  Comparison  lists;
  std::string status, title;
  bool        can_copy{};
};

enum class Action { None, Open, Close, Available, Changes, Unseen, Back, Next, Refresh, Backup };

// Use the tracker's panel and typography. Bound the number of Unity objects
// even if a player has years of old IDs. Row labels are never interactive.
class Menu : private DropdownControls
{
  struct Control {
    il2cpp::GcHandle button;
    Action           action;
  };
  std::vector<Control>   controls_;
  Report                 report_;
  Action                 tab_ = Action::Available;
  size_t                 page_{};
  static constexpr float width = 674, row_height = 80;

  bool Add(unity::RectTransform* panel, const MethodInfo* callback, Action action, std::string_view caption, float x,
           float y, float w, bool enabled = true)
  {
    il2cpp::GcHandle part;
    const bool       active = tab_ == action;
    auto*            rect   = Part(panel, part, "Action", x, y, w, 36,
                                   active    ? unity::Color{.09f, .24f, .31f, 1}
                                   : enabled ? blue
                                             : unity::Color{.12f, .19f, .23f, 1});
    if (!rect
        || !Text(rect, caption, 0, 0, w, 36, 18, Align::Center, enabled ? unity::Color{1, 1, 1, 1} : kDialogTextColor))
      return false;
    auto* obj = part.Get<unity::GameObject>();
    if (active) {
      il2cpp::GcHandle line;
      if (!Part(rect, line, "Underline", 0, 33, w, 3, edge))
        return false;
      line.Get<unity::GameObject>()->SetActive(true);
    } else if (enabled) {
      auto* button = obj->AddComponent<unity::Button>();
      auto* image  = obj->GetComponent<unity::Image>();
      auto  fn = il2cpp::GcHandle::Strong(button ? unity::UnityAction::New(button, il2cpp::Method(callback)) : nullptr);
      auto* clicks = button ? button->onClick() : nullptr;
      if (!fn || !clicks || !button->TryCall<"set_targetGraphic">(image)
          || !clicks->AddListener(fn.Get<unity::UnityAction>()))
        return false;
      controls_.push_back({il2cpp::GcHandle::Weak(button), action});
    }
    obj->SetActive(true);
    return true;
  }

  bool Row(unity::RectTransform* panel, const ClaimRow& row, float y)
  {
    il2cpp::GcHandle part;
    auto*            rect = Part(panel, part, "Claim", 10, y, width - 20, row_height - 2,
                                 row.changed ? unity::Color{.19f, .20f, .21f, 1} : unity::Color{.085f, .17f, .22f, 1});
    if (!rect
        || !Text(rect, row.label.name.empty() ? "Name unavailable" : row.label.name, 10, 1, 422, 26, 20, Align::Left)
        || !Text(rect, row.state, 434, 1, 210, 26, 18, Align::Right, row.changed ? kDialogWarningColor : edge)
        || !Text(
            rect,
            fmt::format("{}   ·   ID {}", row.label.category.empty() ? "Category unknown" : row.label.category, row.id),
            10, 27, 634, 22, 17, Align::Left, kDialogTextColor)
        || !Text(rect, row.detail, 10, 49, 634, 26, 17, Align::Left,
                 row.changed ? kDialogWarningColor : kDialogTextColor))
      return false;
    part.Get<unity::GameObject>()->SetActive(true);
    return true;
  }

public:
  bool Open() const
  { return bool(root_); }
  void Close()
  {
    Destroy(root_);
    *this = {};
  }

  Action Read(Il2CppObject* button) const
  {
    for (auto& c : controls_)
      if (button && c.button.Get() == button && unity::ActiveAndEnabled(c.button.Get<unity::Button>()))
        return c.action;
    return Action::None;
  }

  void Set(Report report)
  { report_ = std::move(report); }
  void Error(std::string text)
  { report_.status = std::move(text); }

  bool Draw(unity::Transform* anchor, il2cpp::Object* font, const MethodInfo* callback, Action action)
  {
    controls_.clear();
    Destroy(root_);
    if (action == Action::Available || action == Action::Unseen || action == Action::Changes) {
      page_ = 0;
      tab_  = action;
    } else if (action == Action::Back && page_)
      --page_;
    else if (action == Action::Next)
      ++page_;
    auto* canvas = unity::RootCanvasOf(anchor);
    auto* parent = canvas ? canvas->transform()->As<unity::RectTransform>() : nullptr;
    if (!parent || !font || !callback)
      return false;
    const auto bounds = parent->rect();
    const auto pos    = parent->InverseTransformPoint(anchor->TransformPoint({0, 0, 0}));
    if (!(bounds.width >= width + 16 && bounds.height >= 252) || !std::isfinite(pos.x) || !std::isfinite(pos.y))
      return false;
    const auto& lists = report_.lists;
    auto&  rows = tab_ == Action::Available ? lists.available : tab_ == Action::Unseen ? lists.unseen : lists.changes;
    float  top  = std::clamp(bounds.y + bounds.height - pos.y + 23.f, 8.f, bounds.height - 244);
    size_t capacity = size_t(std::clamp((bounds.height - top - 164.f) / row_height, 1.f, 7.f));
    page_           = std::min(page_, rows.empty() ? 0 : (rows.size() - 1) / capacity);
    size_t first = page_ * capacity, end = std::min(rows.size(), first + capacity);
    float  bottom = 90 + row_height * float(std::clamp(rows.size(), size_t(1), capacity));
    float  left   = std::clamp(pos.x - bounds.x - 55.f, 8.f, bounds.width - width - 8.f);
    font_         = il2cpp::GcHandle::Strong(font);
    auto* panel =
        Part(parent, root_, "CommunityMod_BulkClaims", left, top, width, bottom + 66, {.045f, .105f, .14f, 1});
    auto* layout = panel ? root_.Get<unity::GameObject>()->AddComponent<unity::LayoutElement>() : nullptr;
    if (!font_ || !layout || !layout->ExcludeFromLayout()
        || !Text(panel, report_.title, 12, 3, 332, 36, 23, Align::Left)
        || !Add(panel, callback, Action::Refresh, "Refresh", 454, 5, 106)
        || !Add(panel, callback, Action::Close, "Close", 566, 5, 98)
        || !Add(panel, callback, Action::Available, fmt::format("In store ({})", lists.available.size()), 10, 47, 177)
        || !Add(panel, callback, Action::Changes, fmt::format("Changes ({})", lists.changes.size()), 193, 47, 170)
        || !Add(panel, callback, Action::Unseen, fmt::format("Tracked but not seen ({})", lists.unseen.size()), 369, 47,
                295))
      return false;
    for (auto i = first; i < end; ++i)
      if (!Row(panel, rows[i], 90 + float(i - first) * row_height))
        return false;
    if (rows.empty()
        && !Text(panel,
                 tab_ == Action::Available ? "No offers loaded. Visit a category and refresh."
                                           : "No entries in this list.",
                 10, 90, width - 20, row_height, 19, Align::Center))
      return false;
    if (!Text(panel, report_.status, 12, bottom, 646, 24, 16, Align::Left, kDialogTextColor)
        || !Add(panel, callback, Action::Backup, "Backup & restore", 10, bottom + 25, 212, report_.can_copy)
        || !Text(panel, fmt::format("{}-{} of {}", rows.empty() ? 0 : first + 1, end, rows.size()), 246, bottom + 25,
                 184, 36, 18, Align::Center)
        || !Add(panel, callback, Action::Back, "Previous", 442, bottom + 25, 114, first != 0)
        || !Add(panel, callback, Action::Next, "Next", 562, bottom + 25, 102, end < rows.size()))
      return false;
    root_.Get<unity::GameObject>()->SetActive(true);
    return true;
  }
};
} // namespace bulk_copy

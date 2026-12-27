#pragma once
#include "features/bulk_history.h"
#include "features/dropdown_controls.h"
#include "features/store_input.h"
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
class Menu : public DropdownMenu
{
  struct Control {
    il2cpp::GcHandle button;
    Action           action;
  };
  std::vector<Control> controls_;
  Report               report_;
  Action               tab_ = Action::Available;
  size_t               page_{};
  using Layout                 = store_input::ClaimLayout;
  static constexpr float width = Layout::panel_width, row_height = Layout::row_height;

  bool Add(unity::RectTransform* panel, Action action, std::string_view caption, float x, float y, float w,
           bool enabled = true)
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
      auto button = Button(obj);
      if (!button)
        return false;
      controls_.push_back({std::move(button), action});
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
  bool Create(unity::RectTransform* parent, il2cpp::Object* font)
  {
    const auto bounds = parent->rect();
    auto       layout = store_input::ClaimList(bounds.width, bounds.height);
    return layout
           && CreateOpener(parent, font, "CommunityMod_ClaimList", "CLAIM LIST", layout->button_width, 48, .5f,
                           layout->center - bounds.width / 2, 8, layout->button_width < 200 ? 20.f : 24.f);
  }

  void Close()
  {
    Collapse();
    controls_.clear();
    report_ = {};
    tab_    = Action::Available;
    page_   = 0;
  }

  void Clear()
  {
    Close();
    DestroyOpener();
  }

  Action Read() const
  {
    for (auto& c : controls_) {
      auto* toggle = c.button.Get<unity::Toggle>();
      if (!unity::Alive(toggle))
        return Action::Close;
      const auto state = toggle->TryCall<"get_isOn", bool()>();
      if (!state)
        return Action::Close;
      if (state.value)
        return c.action;
    }
    return Action::None;
  }

  void Set(Report report)
  { report_ = std::move(report); }
  void Error(std::string text)
  { report_.status = std::move(text); }

  bool Draw(unity::RectTransform* parent, Action action)
  {
    controls_.clear();
    Destroy(panel_);
    if (action == Action::Available || action == Action::Unseen || action == Action::Changes) {
      page_ = 0;
      tab_  = action;
    } else if (action == Action::Back && page_)
      --page_;
    else if (action == Action::Next)
      ++page_;
    if (!parent || !unity::Alive(font_.Get()))
      return false;
    const auto bounds = parent->rect();
    const auto layout = store_input::ClaimList(bounds.width, bounds.height);
    if (!layout)
      return false;
    auto&       lists    = report_.lists;
    const auto& rows     = tab_ == Action::Available ? lists.available
                           : tab_ == Action::Unseen  ? lists.unseen
                                                     : lists.changes;
    const auto  capacity = layout->rows;
    page_                = std::min(page_, rows.empty() ? 0 : (rows.size() - 1) / capacity);
    size_t first = page_ * capacity, end = std::min(rows.size(), first + capacity);
    float  bottom = 90 + row_height * float(std::clamp(rows.size(), size_t(1), capacity));

    auto* panel   = Part(parent, panel_, "CommunityMod_BulkClaims", layout->left, Layout::top, width, bottom + 66,
                         {.045f, .105f, .14f, 1});
    auto* element = panel ? panel_.Get<unity::GameObject>()->AddComponent<unity::LayoutElement>() : nullptr;
    if (!element || !element->ExcludeFromLayout() || !Text(panel, report_.title, 12, 3, 332, 36, 23, Align::Left)
        || !Add(panel, Action::Refresh, "Refresh", 454, 5, 106) || !Add(panel, Action::Close, "Close", 566, 5, 98)
        || !Add(panel, Action::Available, fmt::format("In store ({})", lists.available.size()), 10, 47, 177)
        || !Add(panel, Action::Changes, fmt::format("Changes ({})", lists.changes.size()), 193, 47, 170)
        || !Add(panel, Action::Unseen, fmt::format("Tracked but not seen ({})", lists.unseen.size()), 369, 47, 295))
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
        || !Add(panel, Action::Backup, "Backup & restore", 10, bottom + 25, 212, report_.can_copy)
        || !Text(panel, fmt::format("{}-{} of {}", rows.empty() ? 0 : first + 1, end, rows.size()), 246, bottom + 25,
                 184, 36, 18, Align::Center)
        || !Add(panel, Action::Back, "Previous", 442, bottom + 25, 114, first != 0)
        || !Add(panel, Action::Next, "Next", 562, bottom + 25, 102, end < rows.size()))
      return false;
    panel_.Get<unity::GameObject>()->SetActive(true);
    PointUp(true);
    return true;
  }
};
} // namespace bulk_copy

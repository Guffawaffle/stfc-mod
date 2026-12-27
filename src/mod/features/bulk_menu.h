#pragma once
#include "features/bulk_view.h"
#include "features/claim_search.h"
#include "features/dropdown_controls.h"
#include "features/store_input.h"
#include <chrono>
#include <spdlog/fmt/fmt.h>

namespace bulk_copy
{
struct Report {
  Comparison                     lists;
  std::string                    status, title;
  bool                           can_copy{};
  bool                           waiting{};
  std::map<int64_t, std::string> efficiency;
};

enum class Action {
  None,
  Open,
  Close,
  Selected,
  Available,
  Changes,
  Unseen,
  Back,
  Next,
  Refresh,
  Backup,
  Current,
  All,
  Search,
  ClearSearch,
  Details,
  TabChanged
};

// Use the tracker's panel and typography. Bound the number of Unity objects
// even if a player has years of old IDs. Row labels are never interactive.
class Menu : public DropdownMenu
{
  struct Control {
    il2cpp::GcHandle button;
    Action           action;
  };
  std::vector<Control>                  controls_;
  Report                                report_;
  Action                                tab_ = Action::Selected;
  il2cpp::GcHandle                      search_, body_;
  ClaimFilter                           filter_;
  bool                                  details_{}, focused_{};
  std::string                           pending_;
  std::chrono::steady_clock::time_point redraw_at_{};
  size_t                                page_{};
  using Layout                 = store_input::ClaimLayout;
  static constexpr float width = Layout::panel_width;

  bool Add(unity::RectTransform* panel, Action action, std::string_view caption, float x, float y, float w,
           bool enabled = true)
  {
    il2cpp::GcHandle part;
    const bool active = tab_ == action || (action == Action::Current && filter_.Current())
                        || (action == Action::All && !filter_.Current()) || (action == Action::Details && details_);
    auto*      rect   = Part(panel, part, "Action", x, y, w, 36,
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
    }
    if (enabled && (!active || action == Action::Details)) {
      auto button = Button(obj);
      if (!button)
        return false;
      controls_.push_back({std::move(button), action});
    }

    obj->SetActive(true);
    return true;
  }

  bool Row(unity::RectTransform* panel, const ClaimRow& row, float y, float height)
  {
    il2cpp::GcHandle part;
    auto*            rect = Part(panel, part, "Claim", 10, y, width - 20, height - 2,
                                 row.changed ? unity::Color{.19f, .20f, .21f, 1} : unity::Color{.085f, .17f, .22f, 1});
    if (!rect
        || !Text(rect, row.label.name.empty() ? "Name unavailable" : row.label.name, 10, 2, 422, 28, 20, Align::Left)
        || !Text(rect, row.state, 434, 2, 210, 28, 18, Align::Right, row.changed ? kDialogWarningColor : edge))
      return false;
    auto category = NameKey(row.label.category) == filter_.tab.category && !filter_.tab.title.empty()
                        ? filter_.tab.title
                        : CategoryTitle(row.label.category);
    auto note     = row.detail.substr(details_ || row.changed ? 0 : row.name_note_size);
    if (note.empty() || !filter_.Current())
      note = category + (note.empty() ? "" : "   ·   " + note);
    if (!Text(rect, note, 10, 30, 634, 26, 17, Align::Left, row.changed ? kDialogWarningColor : kDialogTextColor))
      return false;
    if (details_) {
      auto line = fmt::format("ID {}", row.id);
      if (auto found = report_.efficiency.find(row.id); found != report_.efficiency.end())
        line += "   ·   " + found->second;
      else {
        if (row.facts.store_id > 0)
          line += fmt::format("   ·   Store ID {}", row.facts.store_id);
        if (!row.facts.type.empty())
          line += "   ·   " + row.facts.type;
        if (row.facts.standing)
          line += fmt::format("   ·   Standing index {}", *row.facts.standing);
      }
      if (!Text(rect, line, 10, 56, 634, 25, 16, Align::Left, edge))
        return false;
    }
    part.Get<unity::GameObject>()->SetActive(true);
    return true;
  }

  // Preserve the input, caret and focus when results change. The disposable
  // body is a transparent transform with no hit target over the search field.
  unity::RectTransform* Prepare(unity::RectTransform* host, float left, float height)
  {
    auto* root = panel_.Get<unity::GameObject>();
    if (!panel_) {
      auto* panel =
          Part(host, panel_, "CommunityMod_BulkClaims", left, Layout::top, width, height, {.045f, .105f, .14f, 1});
      root         = panel_.Get<unity::GameObject>();
      auto* layout = panel ? root->AddComponent<unity::LayoutElement>() : nullptr;
      if (!layout || !layout->ExcludeFromLayout())
        return nullptr;
      auto* field     = CreateClaimSearch(panel, font_.Get<il2cpp::Object>());
      auto* fieldRect = field ? field->transform()->As<unity::RectTransform>() : nullptr;
      if (!fieldRect)
        return nullptr;
      fieldRect->Place({0, 1}, {0, 1}, {0, 1}, {428, 38}, {10, -47});
      search_ = il2cpp::GcHandle::Strong(field);
    }
    auto* panel = unity::Alive(root) ? root->GetComponent<unity::RectTransform>() : nullptr;
    auto* input = Search();
    if (!panel || !input || !input->gameObject())
      return nullptr;
    input->gameObject()->SetActive(!report_.waiting);
    panel->Place({0, 1}, {0, 1}, {0, 1}, {width, height}, {left, -Layout::top});
    Destroy(body_);
    auto* body = unity::CreateUiObject("Results", panel, body_);
    if (body)
      body->Place({0, 1}, {0, 1}, {0, 1}, {width, height}, {});
    return body;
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
    search_.Reset();
    body_.Reset();
    controls_.clear();
    report_  = {};
    tab_     = Action::Selected;
    page_    = 0;
    filter_  = {};
    details_ = focused_ = false;
    pending_.clear();
  }

  void Clear()
  {
    Close();
    DestroyOpener();
  }

  bool SelectTab(StoreTab tab)
  {
    if (filter_.tab == tab)
      return false;
    filter_.tab = std::move(tab);
    page_       = 0;
    return true;
  }

  unity::TMP_InputField* Search() const
  {
    auto* field = search_.Get<unity::TMP_InputField>();
    return unity::Alive(field) ? field : nullptr;
  }

  Action Read()
  {
    auto* field = Search();
    if (!field)
      return Action::Close;
    const auto now   = std::chrono::steady_clock::now();
    bool       focus = !report_.waiting && field->isFocused();
    if (focus || focused_) {
      auto text = field->text();
      if (pending_ != text) {
        pending_   = std::move(text);
        redraw_at_ = now + std::chrono::milliseconds(120);
      }
      focused_ = focus;
    }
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
    if (filter_.query != pending_ && (!focus || now >= redraw_at_))
      return Action::Search;
    return Action::None;
  }

  void Set(Report report)
  { report_ = std::move(report); }
  bool SetEfficiency(std::map<int64_t, std::string> lines)
  {
    report_.efficiency = std::move(lines);
    return details_ && !report_.efficiency.empty();
  }
  void Error(std::string text)
  { report_.status = std::move(text); }

  bool Draw(unity::RectTransform* parent, Action action)
  {
    controls_.clear();
    if (action == Action::ClearSearch) {
      if (auto* field = Search())
        field->SetText("");
      pending_.clear();
    }
    if (filter_.query != pending_) {
      filter_.query = pending_;
      page_         = 0;
    }
    if (action == Action::Available || action == Action::Selected || action == Action::Unseen
        || action == Action::Changes) {
      page_ = 0;
      tab_  = action;
    } else if (action == Action::Current || action == Action::All) {
      filter_.all = action == Action::All;
      page_       = 0;
    } else if (action == Action::Details) {
      details_ = !details_;
      page_    = 0;
    } else if (action == Action::Back && page_)
      --page_;
    else if (action == Action::Next)
      ++page_;
    if (!parent || !unity::Alive(font_.Get()))
      return false;
    const auto bounds = parent->rect();
    const auto layout = store_input::ClaimList(bounds.width, bounds.height, details_);
    if (!layout)
      return false;
    if (report_.waiting) {
      auto* panel = Prepare(parent, layout->left, 126);
      if (!panel || !Text(panel, report_.title, 12, 3, 410, 36, 22, Align::Left)
          || !Add(panel, Action::Refresh, "Refresh", 454, 5, 106) || !Add(panel, Action::Close, "Close", 566, 5, 98)
          || !Text(panel, report_.status, 12, 45, width - 24, 35, 19, Align::Left)
          || !Text(panel, "Checking again automatically. Your backup is unchanged.", 12, 80, width - 24, 32, 17,
                   Align::Left))
        return false;
      body_.Get<unity::GameObject>()->SetActive(true);
      panel_.Get<unity::GameObject>()->SetActive(true);
      PointUp(true);
      return true;
    }
    const VisibleClaims lists(report_.lists, filter_);
    const auto&         rows     = tab_ == Action::Available ? lists.available
                                   : tab_ == Action::Unseen  ? lists.unseen
                                   : tab_ == Action::Changes ? lists.changes
                                                             : lists.selected;
    const auto          capacity = layout->rows;
    page_                        = std::min(page_, rows.empty() ? 0 : (rows.size() - 1) / capacity);
    size_t first = page_ * capacity, end = std::min(rows.size(), first + capacity);
    float  bottom = Layout::list_top + layout->row_height * float(std::clamp(rows.size(), size_t(1), capacity));
    auto*  panel  = Prepare(parent, layout->left, bottom + Layout::footer);
    auto&  title  = filter_.Current() ? filter_.tab.title : report_.title;
    if (!panel || !Text(panel, title, 12, 3, 232, 36, 22, Align::Left)
        || !Add(panel, Action::Current, "Current", 252, 5, 106, !filter_.tab.category.empty())
        || !Add(panel, Action::All, "All", 364, 5, 84) || !Add(panel, Action::Refresh, "Refresh", 454, 5, 106)
        || !Add(panel, Action::Close, "Close", 566, 5, 98)
        || !Add(panel, Action::ClearSearch, "Clear", 444, 48, 96, !filter_.query.empty())
        || !Add(panel, Action::Details, "Details", 546, 48, 118)
        || !Add(panel, Action::Selected, fmt::format("Selected ({})", lists.selected.size()), 10, 91, 138)
        || !Add(panel, Action::Available, fmt::format("In store ({})", lists.available.size()), 154, 91, 132)
        || !Add(panel, Action::Changes, fmt::format("Changes ({})", lists.changes.size()), 292, 91, 134)
        || !Add(panel, Action::Unseen, fmt::format("Tracked but not seen ({})", lists.unseen.size()), 432, 91, 232))
      return false;
    for (auto i = first; i < end; ++i)
      if (!Row(panel, *rows[i], Layout::list_top + float(i - first) * layout->row_height, layout->row_height))
        return false;
    if (rows.empty()) {
      auto message = !filter_.query.empty()      ? "No matches in this list. Try In store or clear the search."
                     : tab_ == Action::Selected  ? "Nothing selected here. See In store for available claims."
                     : tab_ == Action::Available ? "No offers loaded. Visit a category and refresh."
                                                 : "No entries in this list.";
      if (!Text(panel, message, 10, Layout::list_top, width - 20, layout->row_height, 18, Align::Center))
        return false;
    }
    auto status = report_.status;
    if (report_.can_copy && lists.changes.size() < report_.lists.changes.size())
      status = fmt::format("{} changes across this store. Choose All and clear search to review.",
                           report_.lists.changes.size());
    if (!Text(panel, status, 12, bottom, 646, 24, 16, Align::Left, kDialogTextColor)
        || !Add(panel, Action::Backup, "Backup & restore", 10, bottom + 25, 212, report_.can_copy)
        || !Text(panel, fmt::format("{}-{} of {}", rows.empty() ? 0 : first + 1, end, rows.size()), 246, bottom + 25,
                 184, 36, 18, Align::Center)
        || !Add(panel, Action::Back, "Previous", 442, bottom + 25, 114, first != 0)
        || !Add(panel, Action::Next, "Next", 562, bottom + 25, 102, end < rows.size()))
      return false;
    body_.Get<unity::GameObject>()->SetActive(true);
    panel_.Get<unity::GameObject>()->SetActive(true);
    PointUp(true);
    return true;
  }
};
} // namespace bulk_copy

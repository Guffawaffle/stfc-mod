#pragma once
#include "features/bulk_review.h"
#include "features/bulk_view.h"
#include "features/checkbox.h"
#include "features/claim_search.h"
#include "features/dropdown_controls.h"
#include "features/store_input.h"
#include "game/card_details.h"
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
  review::Items                  review_items;
  size_t                         selected_count{};
  size_t                         waiting_for_offer{};
  bool                           can_review{};
  bool                           batch_allowed{};
  std::map<int64_t, std::string> comparisons;
  review::Items                  remembered;
  std::string                    error;
  bool                           save_only{};
  bool                           can_choose{};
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
  Review,
  ExitReview,
  RestoreChoice,
  LeaveChoice,
  Compare,
  Keep,
  Remove,
  Later,
  Once,
  Always,
  Leave,
  ApplyReview,
  TabChanged
};

// Use the tracker's panel and typography. Bound the number of Unity objects
// even if a player has years of old IDs. Row labels are never interactive.
class Menu : public DropdownMenu
{
  struct Control {
    il2cpp::GcHandle button;
    Action           action;
    int64_t          id{};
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
  size_t                                review_page_{};
  bool                                  reviewing_{}, review_on_open_{}, customized_{};
  review::Draft                         draft_, visible_;
  review::Items                         comparisons_;
  review::Items                         deferred_;
  bool                                  comparing_{};
  std::map<int64_t, bool>               remember_;
  std::map<int64_t, il2cpp::GcHandle>   boxes_;
  int64_t                               notice_id_{};
  bool                                  single_{};
  size_t                                alerts_{};
  float                                 panel_top_ = store_input::ClaimLayout::top;
  il2cpp::GcHandle                      alert_, receipt_;
  std::chrono::steady_clock::time_point expires_{};
  using Layout                 = store_input::ClaimLayout;
  static constexpr float width = Layout::panel_width;

  bool Add(unity::RectTransform* panel, Action action, std::string_view caption, float x, float y, float w,
           bool enabled = true, int64_t id = 0, bool chosen = false)
  {
    il2cpp::GcHandle part;
    const bool active = chosen || tab_ == action || (action == Action::Current && filter_.Current())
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
    if (enabled && (!active || action == Action::Details || id)) {
      auto button = Button(obj);
      if (!button)
        return false;
      controls_.push_back({std::move(button), action, id});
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
    auto notice  = report_.review_items.find(row.id);
    bool warning = notice != report_.review_items.end() && !notice->second.warning.empty();
    if (warning)
      note = notice->second.warning;
    else if (details_ && report_.comparisons.contains(row.id))
      note = report_.comparisons.at(row.id);
    if (!Text(rect, note, 10, 30, 634, 26, 17, Align::Left,
              row.changed || warning ? kDialogWarningColor : kDialogTextColor))
      return false;
    if (details_) {
      auto line = fmt::format("ID {}", row.id);
      if (auto found = report_.efficiency.find(row.id); found != report_.efficiency.end())
        line += "   ·   " + found->second;
      else if (warning)
        line = notice->second.price + "  ·  " + line;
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
          Part(host, panel_, "CommunityMod_BulkClaims", left, panel_top_, width, height, {.045f, .105f, .14f, 1});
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
    input->gameObject()->SetActive(!report_.waiting && !reviewing_);
    panel->Place({0, 1}, {0, 1}, {0, 1}, {width, height}, {left, -panel_top_});
    Destroy(body_);
    auto* body = unity::CreateUiObject("Results", panel, body_);
    if (body)
      body->Place({0, 1}, {0, 1}, {0, 1}, {width, height}, {});
    return body;
  }

  void ResetReview()
  {
    single_ = false;
    report_.review_items.merge(deferred_);
    deferred_.clear();
    comparing_ = false;
    comparisons_.clear();
    boxes_.clear();
    remember_.clear();
    review_error_.clear();
    review_on_open_ = false;
    customized_     = false;
    visible_.clear();
    reviewing_   = false;
    review_page_ = 0;
    draft_.clear();
    notice_id_ = 0;
  }

  // Resolve art only for the visible page. The label always stands on its own.
  static void Icon(unity::RectTransform* parent, int64_t id, float y)
  {
    if (id <= 0)
      return;
    card_details::Roots roots;
    auto                key = card_details::ResourceIcon(
        id, roots, reward_upgrade_progress::ExistingService<reward_upgrade_progress::ResourcesService>(roots));
    if (key.empty())
      return;
    il2cpp::GcHandle part;
    auto*            rect     = Part(parent, part, "Resource", 12, y, 28, 28, {1, 1, 1, 1});
    auto*            object   = part.Get<unity::GameObject>();
    auto*            image    = rect ? object->GetComponent<unity::Image>() : nullptr;
    auto*            selector = image ? object->AddComponent<ImageSelector>() : nullptr;
    if (!selector || !selector->TryCall<"set_Identifier", void(Il2CppString*)>(il2cpp::NewString(key)))
      return Destroy(part);
    image->SetRaycastTarget(false);
    image->SetPreserveAspect(true);
    object->SetActive(true);
    if (selector->Target() != image)
      Destroy(part);
  }

  bool ComparisonRow(unity::RectTransform* rect, const review::Item& item)
  {
    const auto& delta    = item.delta;
    const bool  possible = item.possible_offer != 0;
    auto        line     = [&](const review::Line& value, float y) {
      Icon(rect, value.icon, y);
      return Text(rect, value.label, 48, y, 330, 28, 18, Align::Left, kDialogTextColor)
             && Text(rect, value.previous, 380, y, 124, 28, 20, Align::Center)
             && Text(rect, value.current, 514, y, 128, 28, 20, Align::Center, value.worse ? kDialogWarningColor : edge);
    };
    if (!Text(rect, fmt::format("{}  ·  ×{}", item.label.name, item.quantity), 12, 2, 364, 30, 20, Align::Left)
        || !Text(rect, delta.alternate ? "Alternate" : "Previous", 380, 2, 124, 30, 17, Align::Center, kDialogTextColor)
        || !Text(rect, possible ? "Possible match" : "Current", 514, 2, 128, 30, 17, Align::Center, edge)
        || !line(delta.cost, 34) || !line(delta.reward, 64))
      return false;
    const bool  enabled = report_.can_review && ValidNotice(item.signature);
    if (!enabled)
      return Text(rect,
                  possible ? "To switch, select this offer in the store and press Confirm."
                           : "Still loading. Your selections are unchanged.",
                  12, 98, 504, 36, 17, Align::Left, kDialogTextColor)
             && Add(rect, Action::Later, "Later", 522, 98, 120, true, item.id);
    const char* error{};
    auto        on = remember_.try_emplace(item.id, true).first->second;
    auto* box = CreateModCheckbox(rect, "Remember", "Remember my choice", font_.Get<il2cpp::Object>(), 40, on, error);
    auto* transform = box ? box->transform() : nullptr;
    if (!transform)
      return false;
    transform->As<unity::RectTransform>()->Place({0, 1}, {0, 1}, {0, 1}, {240, 40}, {12, -96});
    boxes_[item.id] = il2cpp::GcHandle::Strong(box);
    auto keep       = possible ? "Dismiss" : item.off ? "Keep off" : fmt::format("Keep ×{}", item.quantity);
    return boxes_.at(item.id) && Add(rect, Action::Keep, keep, 262, 98, item.selected ? 124 : 252, enabled, item.id)
           && (!item.selected
               || Add(rect, Action::Remove, "Remove", 394, 98, 120,
                      enabled && review::Quote(item.terms, item.quantity).is_array(), item.id))
           && Add(rect, Action::Later, "Later", 522, 98, 120, true, item.id);
  }

  // Keep the same dropdown canvas and shortcut ownership. Only the visible
  // page owns buttons. No in-game setting is touched by these choices.
  bool ChoiceRow(unity::RectTransform* rect, const review::Item& item)
  {
    const auto target = report_.title == "Faction claims" ? "Bulk Claim" : "Bulk Refine";
    auto       status = fmt::format("Missing from {}  ·  ×{}", target, item.quantity);
    auto       detail = item.replacement       ? (item.delta.rewards_changed ? "Replacement · Same cost, higher rewards"
                                                                             : "Replacement · Same cost and rewards")
                        : item.warning.empty() ? "Restore your saved quantity"
                                               : item.warning;
    bool       allow  = report_.can_choose && draft_.empty();
    if (!allow)
      detail = draft_.empty() ? "Finish editing or refresh the store to continue." : "Finish your other choices first.";
    return rect && Text(rect, item.label.name, 12, 2, 630, 31, 21, Align::Left)
           && Text(rect, status, 12, 32, 630, 29, 19, Align::Left, kDialogWarningColor)
           && Text(rect, detail, 12, 61, 630, 28, 18, Align::Left, kDialogTextColor)
           && Add(rect, Action::Once, fmt::format("Restore ×{}", item.quantity), 12, 96, 186, allow, item.id)
           && Add(rect, Action::Always, "Always Restore", 206, 96, 226,
                  allow && review::CompatibleTerms(item.terms, item.terms, item.quantity), item.id)
           && Add(rect, Action::Leave, "Leave off", 440, 96, 202, allow, item.id);
  }
  bool DrawReview(unity::RectTransform* parent, float left, float height, Action action)
  {
    auto&           items       = comparing_ ? comparisons_ : report_.review_items;
    const bool      choices = !comparing_ && !items.empty()
                              && std::ranges::all_of(items, [](const auto& pair) { return pair.second.Individual(); });
    auto            lost = choices ? 0 : std::ranges::count_if(items, [](auto& pair) { return pair.second.missing; });
    const bool      showSummary = (choices || lost || !report_.can_review) && height >= panel_top_ + 88 + 148 + 74 + 8;
    const float     top = showSummary ? 88 : 50, step = size_t(lost) == items.size() ? 132 : 148;
    const float     footer   = lost ? 74 : 48;
    const size_t    capacity = size_t(std::clamp((height - panel_top_ - top - footer - 8) / step, 1.f, 4.f));
    if (action == Action::Back && review_page_)
      --review_page_;
    if (action == Action::Next)
      ++review_page_;
    if (items.empty())
      return false;
    review_page_       = std::min(review_page_, (items.size() - 1) / capacity);
    const size_t first = review_page_ * capacity, end = std::min(items.size(), first + capacity);
    const float  bottom = top + step * float(end - first);
    const bool   paging  = first != 0 || end < items.size();
    auto*        panel   = Prepare(parent, left, bottom + (lost || paging || !review_error_.empty() ? footer : 6));
    auto count = std::ranges::count_if(draft_, [](auto& pair) { return pair.second == review::Decision::Restore; });
    auto         heading = report_.title;
    if (items.size() == 1) {
      const auto& category = items.begin()->second.label.category;
      heading              = NameKey(category) == filter_.tab.category ? filter_.tab.title : CategoryTitle(category);
    }
    const auto title = fmt::format("{}  ·  {}", heading,
                                   choices               ? "Missing selections"
                                   : !report_.can_review ? "Preview only"
                                   : comparing_          ? "Compare"
                                                         : "Review");
    const auto summary =
        choices               ? "Always Restore adds it now and if lost again. Nothing is claimed."
        : !report_.can_review ? "Some choices are still loading. You can compare offers now."
        : !draft_.empty()
            ? fmt::format("{} selected now  ·  {} after review", report_.selected_count, report_.selected_count + count)
        : report_.waiting_for_offer
            ? fmt::format("{} missing here  ·  {} waiting for offers to return", lost, report_.waiting_for_offer)
            : fmt::format("{} missing  ·  {} selected now", lost, report_.selected_count);
    if (!panel || !Text(panel, title, 14, 4, 414, 38, 23, Align::Left)
        || !Add(panel, Action::ExitReview, "Claim List", 438, 6, 126) || !Add(panel, Action::Close, "Close", 570, 6, 94)
        || (showSummary && !Text(panel, summary, 14, 45, 650, 34, 18, Align::Left, kDialogWarningColor)))
      return false;
    std::vector<const review::Item*> order;
    for (bool missing : {true, false})
      for (auto& [id, item] : items)
        if (item.missing == missing)
          order.push_back(&item);
    for (size_t i = first; i < end; ++i) {
      const auto&      item = *order[i];
      const float      y    = top + float(i - first) * step;
      il2cpp::GcHandle part;
      auto*            rect    = Part(panel, part, "ReviewChoice", 10, y, width - 20, step - 5, {.085f, .17f, .22f, 1});
      if (choices || (!comparing_ && item.replacement)) {
        if (!ChoiceRow(rect, item))
          return false;
        part.Get<unity::GameObject>()->SetActive(true);
        continue;
      }
      if (!item.missing) {
        if (!rect || !ComparisonRow(rect, item))
          return false;
        part.Get<unity::GameObject>()->SetActive(true);
        continue;
      }
      const auto       it      = draft_.find(item.id);
      bool             restore = it != draft_.end() && it->second == review::Decision::Restore;
      bool             leave   = it != draft_.end() && it->second == review::Decision::LeaveOff;
      auto             category =
          NameKey(item.label.category) == filter_.tab.category ? filter_.tab.title : CategoryTitle(item.label.category);
      if (item.label.category == "factions #2113010081")
        category = "Augment";
      auto caption = fmt::format("{}  ·  {}", category, item.price);
      auto warning = item.warning.empty()
                         ? item.reason.empty() ? "Exact offer found. Your saved quantity is missing." : item.reason
                         : item.warning;
      if (!rect || !Text(rect, item.label.name, 12, 2, 480, 28, 20, Align::Left)
          || !Text(rect, "Missing", 496, 2, 146, 28, 17, Align::Right, kDialogWarningColor)
          || !Text(rect, caption, 12, 30, 630, 25, 17, Align::Left, kDialogTextColor)
          || !Text(rect, warning, 12, 55, 630, 26, 17, Align::Left,
                   item.warning.empty() ? kDialogTextColor : kDialogWarningColor))
        return false;
      if (!Add(rect, Action::RestoreChoice, fmt::format("{} x{}", restore ? "Restoring" : "Restore", item.quantity), 12,
               84, 160, report_.can_review && item.recoverable, item.id, restore)
          || !Add(rect, Action::LeaveChoice, leave ? "Leaving off" : "Leave off", 180, 84, 142, report_.can_review,
                  item.id, leave)
          || !Text(rect, item.reason.empty() ? fmt::format("Offer #{}", item.id) : item.reason, 332, 84, 308, 36, 16,
                   Align::Right, kDialogTextColor))
        return false;
      part.Get<unity::GameObject>()->SetActive(true);
    }
    visible_         = customized_ || !report_.can_review || !report_.batch_allowed
                           ? review::Draft{}
                           : review::VisibleRestores(order, first, end);
    const bool quick = draft_.empty() && !visible_.empty();
    auto note  = quick ? fmt::format("{}-{} of {}  ·  {} selected after restore  ·  Nothing claimed.", first + 1, end,
                                     items.size(), report_.selected_count + visible_.size())
                       : fmt::format("{}-{} of {}   ·   {} decisions   ·   Nothing will be claimed.", first + 1, end,
                                     items.size(), draft_.size());
    auto apply = quick ? fmt::format("Restore shown ({})", visible_.size()) : "Review choices";
    if (!lost) {
      if (paging
          && (!Add(panel, Action::Back, "Previous", 442, bottom + 2, 114, first != 0)
              || !Add(panel, Action::Next, "Next", 562, bottom + 2, 102, end < items.size())))
        return false;
      if (!review_error_.empty()
          && !Text(panel, review_error_, 12, bottom, paging ? 420 : 640, 40, 17, Align::Left, kDialogWarningColor))
        return false;
    } else if (!Text(panel, review_error_.empty() ? note : review_error_, 12, bottom, 650, 26, 16, Align::Left,
                     review_error_.empty() ? kDialogTextColor : kDialogWarningColor)
               || !Add(panel, Action::Back, "Previous", 10, bottom + 29, 112, first != 0)
               || !Add(panel, Action::Next, "Next", 128, bottom + 29, 98, end < items.size())
               || !Add(panel, Action::ExitReview, "Cancel", 332, bottom + 29, 116)
               || !Add(panel, Action::ApplyReview, apply, 454, bottom + 29, 210,
                       report_.can_review && (quick || !draft_.empty())))
      return false;
    body_.Get<unity::GameObject>()->SetActive(true);
    panel_.Get<unity::GameObject>()->SetActive(true);
    PointUp(true);
    return true;
  }
  std::string review_error_;

public:
  // A verified save gets a short receipt on the existing opener. Leave
  // errors in the dialog so the player can read them at their own pace.
  bool Saved(const std::string& message)
  {
    if (!Exists())
      return false;
    auto* parent = root_.Get<unity::GameObject>()->GetComponent<unity::RectTransform>();
    if (!parent)
      return false;
    Destroy(receipt_);
    const auto w    = parent->rect().width - 4;
    auto*      mark = Part(parent, receipt_, "SelectionSaved", 2, 2, w, 40, {.04f, .33f, .31f, 1});
    if (!mark || !Text(mark, message, 0, 0, w, 40, 19, Align::Center)) {
      Destroy(receipt_);
      return false;
    }
    receipt_.Get<unity::GameObject>()->SetActive(true);
    expires_ = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    return true;
  }
  void ExpireReceipt()
  {
    if (receipt_ && std::chrono::steady_clock::now() >= expires_) {
      Destroy(receipt_);
      if (auto* mark = alert_.Get<unity::GameObject>(); unity::Alive(mark))
        mark->SetActive(true);
    }
  }

  il2cpp::Object* Font() const
  { return font_.Get<il2cpp::Object>(); }
  bool Single() const
  { return single_; }
  bool HasAlerts() const
  { return alerts_ != 0; }
  void Expand()
  {
    if (Exists())
      opener_.Get<unity::Toggle>()->SetIsOn(true);
  }
  std::string alert_category_;
  void        Alert(size_t count, std::string category = {})
  {
    if (alerts_ == count && category == alert_category_)
      return;
    alerts_ = 0;
    alert_category_ = std::move(category);
    Destroy(alert_);
    if (!count || !Exists())
      return;
    auto* parent = root_.Get<unity::GameObject>()->GetComponent<unity::RectTransform>();
    if (!parent)
      return;
    auto  w    = parent->rect().width - 4;
    auto* mark = Part(parent, alert_, "ReviewNotice", 2, 2, w, 40, {.18f, .15f, .10f, 1});
    auto  caption = fmt::format("REVIEW {}", count);
    if (!alert_category_.empty() && alert_category_.size() <= 10 && w >= 200)
      caption = fmt::format("{}  ·  {}", alert_category_, caption);
    if (!mark || !Text(mark, caption, 0, 0, w, 40, caption.size() > 10 ? 17 : 21, Align::Center, {1, .71f, .24f, 1}))
      return Destroy(alert_);
    alerts_ = count;
    alert_.Get<unity::GameObject>()->SetActive(!receipt_);
  }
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
    ResetReview();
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
    alerts_ = 0;
    alert_.Reset();
    receipt_.Reset();
    DestroyOpener();
  }

  bool SelectTab(StoreTab tab)
  {
    if (filter_.tab == tab)
      return false;
    ResetReview();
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
    bool       focus = !reviewing_ && !report_.waiting && field->isFocused();
    if (focus || focused_) {
      review_on_open_ = false;
      auto text       = field->text();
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
      if (state.value) {
        review_on_open_ = false;
        // Sample the native checkboxes only when an action is taken, including paging.
        for (auto& [id, handle] : boxes_) {
          auto* box = handle.Get<unity::Toggle>();
          if (!unity::Alive(box))
            return Action::Close;
          auto checked = box->TryCall<"get_isOn", bool()>();
          if (!checked)
            return Action::Close;
          remember_[id] = checked.value;
        }
        if (reviewing_ && (c.action == Action::Once || c.action == Action::Always || c.action == Action::Leave)) {
          notice_id_ = c.id;
          review_error_.clear();
        }
        if (reviewing_ && (c.action == Action::Keep || c.action == Action::Remove || c.action == Action::Later))
          notice_id_ = c.id;
        if (c.id && reviewing_ && (c.action == Action::RestoreChoice || c.action == Action::LeaveChoice)) {
          review_error_.clear();
          customized_   = true;
          auto decision = c.action == Action::RestoreChoice ? review::Decision::Restore : review::Decision::LeaveOff;
          if (auto it = draft_.find(c.id); it != draft_.end() && it->second == decision)
            draft_.erase(it);
          else
            draft_[c.id] = decision;
        }
        return c.action;
      }
    }
    if (filter_.query != pending_ && (!focus || now >= redraw_at_))
      return Action::Search;
    return Action::None;
  }

  void Set(Report report, bool opening = false)
  {
    ResetReview();
    if (report.save_only) {
      filter_.all = true;
      tab_        = Action::Selected;
    }
    review_on_open_ = opening;
    report_         = std::move(report);
  }
  bool SetFindings(std::map<int64_t, std::string> lines, review::Items items,
                   std::map<int64_t, std::string> comparisons, review::Items remembered, int64_t target, int64_t offer,
                   bool direct)
  {
    report_.remembered   = std::move(remembered);
    report_.comparisons  = std::move(comparisons);
    report_.efficiency   = std::move(lines);
    report_.review_items = std::move(items);
    const bool opening   = std::exchange(review_on_open_, false);
    if (target) {
      if (!review::FocusOffer(report_.review_items, deferred_, target, offer)) {
        report_.error = "This offer changed again. Check the store before continuing.";
        return true;
      }
      // A card click can never include another choice in a quick restore.
      single_ = reviewing_ = true;
    } else if (direct) {
      // The opener's count and its contents agree even during a partial read.
      auto& rows = report_.review_items;
      for (auto it = rows.begin(); it != rows.end();) {
        if (review::Indicators::Show(it->second, report_.can_choose))
          ++it;
        else
          deferred_.insert(rows.extract(it++));
      }
      single_    = rows.size() == 1;
      reviewing_ = !rows.empty();
      if (!reviewing_)
        ResetReview();
    } else if (opening && report_.can_review
               && std::ranges::any_of(report_.review_items, [](const auto& row) { return row.second.recoverable; }))
      reviewing_ = true;
    return !report_.review_items.empty() || (details_ && (!report_.efficiency.empty() || !report_.comparisons.empty()));
  }
  const review::Draft& ChoicesToApply() const
  { return draft_.empty() ? visible_ : draft_; }
  const review::Items& ItemsToReview() const
  { return report_.review_items; }
  review::Items AllNotices() const
  {
    auto result = report_.review_items;
    result.insert(deferred_.begin(), deferred_.end());
    return result;
  }
  const review::Item* Choice() const
  {
    auto it = report_.review_items.find(notice_id_);
    return reviewing_ && !comparing_ && report_.can_choose && draft_.empty() && it != report_.review_items.end()
                   && it->second.Individual()
               ? &it->second
               : nullptr;
  }
  const review::Item* Notice() const
  {
    const auto& items = comparing_ ? comparisons_ : report_.review_items;
    const auto  it    = items.find(notice_id_);
    return reviewing_ && it != items.end() && !it->second.missing ? &it->second : nullptr;
  }
  bool Remember() const
  { return remember_.contains(notice_id_) && remember_.at(notice_id_); }
  void FinishNotice(bool later)
  {
    auto& items = comparing_ ? comparisons_ : report_.review_items;
    if (!Notice())
      return;
    if (later && !comparing_)
      deferred_.insert(items.extract(notice_id_));
    else {
      if (!later) {
        report_.comparisons[notice_id_] = items.at(notice_id_).warning;
        report_.remembered[notice_id_]  = std::move(items.at(notice_id_));
      }
      items.erase(notice_id_);
    }
    notice_id_ = 0;
    review_error_.clear();
    if (items.empty())
      ResetReview();
  }
  bool IsQuickRestore() const
  { return draft_.empty(); }
  bool CanReview() const
  { return reviewing_ && report_.can_review; }
  void Error(std::string text)
  {
    if (reviewing_)
      review_error_ = std::move(text);
    else
      report_.error = std::move(text);
  }

  bool Draw(unity::RectTransform* parent, Action action)
  {
    controls_.clear();
    boxes_.clear();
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
    } else if (!reviewing_ && action == Action::Back && page_)
      --page_;
    else if (!reviewing_ && action == Action::Next)
      ++page_;
    if (!parent || !unity::Alive(font_.Get()))
      return false;
    const auto bounds = parent->rect();
    // Leave the native combat banner clear without losing the last row on short screens.
    panel_top_        = bounds.height >= 520 ? 174.f : Layout::top;
    const auto layout = store_input::ClaimList(bounds.width, bounds.height - (panel_top_ - Layout::top), details_);
    if (!layout)
      return false;
    if (action == Action::Review)
      reviewing_ = true;
    if (action == Action::Compare && !report_.remembered.empty()) {
      reviewing_ = comparing_ = true;
      comparisons_            = report_.remembered;
    }
    if (action == Action::ExitReview)
      ResetReview();
    if (reviewing_)
      return DrawReview(parent, layout->left, bounds.height, action);
    if (report_.waiting) {
      auto* panel = Prepare(parent, layout->left, 126);
      if (!panel || !Text(panel, report_.title, 12, 3, 410, 36, 22, Align::Left)
          || !Add(panel, Action::Refresh, "Refresh", 454, 5, 106) || !Add(panel, Action::Close, "Close", 566, 5, 98)
          || !Text(panel, report_.status, 12, 45, width - 24, 35, 19, Align::Left)
          || !Text(panel, "Your backup is unchanged.", 12, 80, width - 24, 32, 17, Align::Left))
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
        || (!report_.save_only
            && (!Add(panel, Action::Available, fmt::format("In store ({})", lists.available.size()), 154, 91, 132)
                || !Add(panel, Action::Changes, fmt::format("Changes ({})", lists.changes.size()), 292, 91, 134)
                || !Add(panel, Action::Unseen, fmt::format("Tracked but not seen ({})", lists.unseen.size()), 432, 91,
                        232))))
      return false;
    for (auto i = first; i < end; ++i)
      if (!Row(panel, *rows[i], Layout::list_top + float(i - first) * layout->row_height, layout->row_height))
        return false;
    if (rows.empty()) {
      auto message = report_.save_only           ? "No matching selections. Clear the search or refresh."
                     : !filter_.query.empty()    ? "No matches in this list. Try In store or clear the search."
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
    bool reviewable = !report_.review_items.empty();
    if (reviewable && report_.can_review && report_.batch_allowed) {
      auto ready = std::ranges::count_if(report_.review_items, [](auto& row) { return row.second.recoverable; });
      status     = fmt::format("{} ready to restore  ·  {} waiting for offers  ·  All categories", ready,
                               report_.waiting_for_offer);
    }
    if (!report_.error.empty())
      status = report_.error;
    if (!Text(panel, status, 12, bottom, 646, 24, 16, Align::Left,
              reviewable || !report_.error.empty() ? kDialogWarningColor : kDialogTextColor)
        || !Add(panel, Action::Backup, "Save local copy", 10, bottom + 25, 212, report_.can_copy)
        || !(details_ && !report_.remembered.empty()
                 ? Add(panel, Action::Compare, fmt::format("Compare ({})", report_.remembered.size()), 228, bottom + 25,
                       208)
             : reviewable ? Add(panel, Action::Review, fmt::format("Store review ({})", report_.review_items.size()),
                                228, bottom + 25, 208)
                          : Text(panel, fmt::format("{}-{} of {}", rows.empty() ? 0 : first + 1, end, rows.size()), 246,
                                 bottom + 25, 184, 36, 18, Align::Center))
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

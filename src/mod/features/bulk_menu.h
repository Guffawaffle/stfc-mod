#pragma once
#include "features/bulk_mirror.h"
#include "features/bulk_review.h"
#include "features/bulk_view.h"
#include "features/checkbox.h"
#include "features/dropdown_controls.h"
#include "features/store_input.h"
#include "game/card_details.h"
#include <chrono>
#include <spdlog/fmt/fmt.h>

namespace bulk_copy
{
struct Report {
  std::string                    status, title;
  bool                           can_copy{};
  review::Items                  review_items;
  size_t                         waiting_for_offer{};
  bool                           can_review{};
  bool                           batch_allowed{};
  std::string                    error;
  bool                           can_choose{};
  std::optional<History>         batch_history;
  bool                           incoming{};
};

enum class Action {
  None,
  Open,
  Close,
  Back,
  Next,
  Refresh,
  Backup,
  Mirror,
  ReviewMirror,
  Keep,
  Remove,
  Later,
  Once,
  Always,
  Leave,
  SelectShown,
  SelectAll,
  ClearDraft,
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
  il2cpp::GcHandle                      body_;
  StoreTab                              tab_;
  size_t                                review_page_{};
  review::Draft                         visible_, draft_;
  review::Items                         deferred_;
  std::optional<mirror::Preview>        mirror_;
  std::map<int64_t, bool>               remember_;
  std::map<int64_t, il2cpp::GcHandle>   boxes_;
  int64_t                               notice_id_{};
  bool                                  single_{};
  size_t                                alerts_{};
  store_input::ClaimLayout              layout_{};
  il2cpp::GcHandle                      host_;
  std::chrono::steady_clock::time_point measure_{};
  il2cpp::GcHandle                      caption_;
  float                                 button_width_{};
  std::chrono::steady_clock::time_point expires_{};
  using Layout                 = store_input::ClaimLayout;
  static constexpr float width = Layout::panel_width;

  bool Add(unity::RectTransform* panel, Action action, std::string_view caption, float x, float y, float w,
           bool enabled = true, int64_t id = 0, bool queued = false)
  {
    il2cpp::GcHandle part;
    auto*            rect = Part(panel, part, "Action", x, y, w, 36,
                                 queued    ? unity::Color{.05f, .39f, .29f, 1}
                                 : enabled ? blue
                                           : unity::Color{.12f, .19f, .23f, 1});
    if (!rect
        || !Text(rect, caption, 0, 0, w, 36, 18, Align::Center, enabled ? unity::Color{1, 1, 1, 1} : kDialogTextColor))
      return false;
    auto* obj = part.Get<unity::GameObject>();
    if (enabled) {
      auto button = Button(obj);
      if (!button)
        return false;
      controls_.push_back({std::move(button), action, id});
    }

    obj->SetActive(true);
    return true;
  }

  unity::RectTransform* Prepare(unity::RectTransform* host, float left, float height)
  {
    auto* root = panel_.Get<unity::GameObject>();
    if (!panel_) {
      auto* panel =
          Part(host, panel_, "CommunityMod_BulkClaims", left, layout_.top, width, height, {.045f, .105f, .14f, 1});
      root         = panel_.Get<unity::GameObject>();
      auto* layout = panel ? root->AddComponent<unity::LayoutElement>() : nullptr;
      if (!layout || !layout->ExcludeFromLayout())
        return nullptr;
    }
    auto* panel = unity::Alive(root) ? root->GetComponent<unity::RectTransform>() : nullptr;
    if (!panel)
      return nullptr;
    panel->Place({.5f, 1}, {.5f, 1}, {0, 1}, {width, height}, {left, -layout_.top});
    Destroy(body_);
    auto* body = unity::CreateUiObject("Results", panel, body_);
    if (body)
      body->Place({0, 1}, {0, 1}, {0, 1}, {width, height}, {});
    return body;
  }

  // Capture edits before a decision or a passive redraw replaces the checkboxes.
  bool SampleRemember()
  {
    for (auto& [id, handle] : boxes_) {
      auto* box = handle.Get<unity::Toggle>();
      if (!unity::Alive(box))
        return false;
      auto checked = box->TryCall<"get_isOn", bool()>();
      if (!checked)
        return false;
      remember_[id] = checked.value;
    }
    return true;
  }

  void ResetReview()
  {
    single_ = false;
    deferred_.clear();
    boxes_.clear();
    remember_.clear();
    review_error_.clear();
    visible_.clear();
    draft_.clear();
    mirror_.reset();
    review_page_ = 0;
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
    const bool enabled = draft_.empty() && review::CanRespond(item, report_.can_review);
    if (!enabled)
      return Text(rect,
                  !draft_.empty() ? "Finish the queued choices first."
                  : possible      ? "To switch, select this offer in the store and press Confirm."
                                  : report_.status,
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

  std::string Category(const review::Item& item) const
  {
    auto category = review::LevelCategory(item.Target().category);
    if (NameKey(std::string(category)) == tab_.category && !tab_.title.empty())
      return tab_.title;
    if (category == "factions #2113010081")
      return "Augment";
    return CategoryTitle(std::string(category));
  }

  bool ChoiceRow(unity::RectTransform* rect, const review::Item& item)
  {
    auto        title  = item.label.name;
    auto        status = review::MissingStatus(item, report_.title == "Faction claims" ? "Bulk Claim" : "Bulk Refine");
    auto detail = item.replacement
                      ? (item.delta.rewards_changed ? "Same cost, higher rewards" : "Same cost and rewards")
                  : item.changed_offer && item.warning.empty() ? "Offer changed. Review this choice individually."
                  : item.warning.empty()                       ? item.price
                                                               : item.warning;
    if (item.level) {
      const auto& change = *item.level;
      const auto  name   = review::ParseLevel(title).name;
      if (change.research_max) {
        title  = fmt::format("{}  ·  ×{}", name, item.quantity);
        detail = fmt::format("Research {}/{} → {}/{}  ·  {}", change.from, change.research_max, change.to,
                             change.research_max, change.returns);
      } else {
        title  = fmt::format("{}  ·  Tier {} → {}  ·  ×{}", name, change.from, change.to, item.quantity);
        detail = change.returns;
      }
      Icon(rect, change.resource, 32);
      status = fmt::format("Cost   {} → {}    ({:+.1f}%)", review::Amount(change.previous),
                           review::Amount(change.current), 100.0 * (double(change.current) / change.previous - 1));
    }
    const float x = item.level ? 48.f : 12.f;
    if (!Text(rect, title, 12, 2, 478, 30, 20, Align::Left)
        || !Text(rect, Category(item), 494, 2, 148, 30, 17, Align::Right, edge)
        || !Text(rect, status, x, 32, 642 - x, 28, 19, Align::Left, kDialogWarningColor)
        || !Text(rect, detail, 12, 61, 630, 28, 18, Align::Left, kDialogTextColor))
      return false;
    if (!report_.can_choose || (!draft_.empty() && !review::Original(item)))
      return Text(rect, draft_.empty() ? report_.status : "Finish the queued choices first.", 12, 96, 492, 36, 18,
                  Align::Left)
             && Add(rect, Action::Later, "Later", 522, 96, 120, true, item.id);
    const bool canRemember = review::CompatibleTerms(item.terms, item.terms, item.quantity);
    auto       button      = [&](Action action, review::Decision choice, std::string label, float x, float w) {
      const bool queued = draft_.contains(item.id) && draft_.at(item.id) == choice;
      if (queued)
        label = choice == review::Decision::Always ? fmt::format("Undo Always ×{}", item.quantity) : "Undo " + label;
      return Add(rect, action, label, x, 96, w, true, item.id, queued);
    };
    return button(Action::Once, review::Decision::Restore, SelectCaption(item.quantity), 12, canRemember ? 196 : 420)
           && (!canRemember
               || button(Action::Always, review::Decision::Always, SelectCaption(item.quantity, true), 216, 216))
           && button(Action::Leave, review::Decision::LeaveOff, "Leave off", 440, 202);
  }

  bool DrawMirror(unity::RectTransform* parent, Action action)
  {
    const auto& changes = *mirror_;
    const auto& rows    = changes.rows;
    const auto  count   = layout_.rows * 2;
    if (action == Action::Back && review_page_)
      --review_page_;
    if (action == Action::Next)
      ++review_page_;
    review_page_      = std::min(review_page_, (rows.size() - 1) / count);
    auto        first = review_page_ * count, end = std::min(rows.size(), first + count);
    const float step = Layout::card / 2, y = Layout::header + float(end - first) * step;
    auto*       panel = Prepare(parent, layout_.left, y + Layout::footer);
    auto        title = fmt::format("Mirror   ·   {} additions   ·   {} changes   ·   {} removals", changes.added,
                                    changes.changed, changes.removed.size());
    if (!panel || !Text(panel, title, 12, 5, 540, 36, 18, Align::Left)
        || !Add(panel, Action::Close, "Cancel", 558, 5, 106))
      return false;
    for (size_t i = first; i < end; ++i) {
      const auto& row    = rows[i];
      float       top    = Layout::header + float(i - first) * step;
      auto        change = !row.after    ? fmt::format("Remove ×{}", row.before)
                           : !row.before ? fmt::format("Add ×{}", row.after)
                                         : fmt::format("×{} → ×{}", row.before, row.after);
      auto        detail = fmt::format("{}   ·   #{}", CategoryTitle(row.label.category), row.id);
      if (!Text(panel, row.label.name, 12, top, 460, 34, 19, Align::Left)
          || !Text(panel, detail, 12, top + 33, 460, 27, 16, Align::Left, kDialogTextColor)
          || !Text(panel, change, 478, top, 176, 48, 20, Align::Right, row.after ? edge : kDialogWarningColor))
        return false;
    }
    if (!review_error_.empty()) {
      if (!Text(panel, review_error_, 12, y, 650, 40, 17, Align::Left, kDialogWarningColor))
        return false;
    } else if (!Add(panel, Action::ReviewMirror, "Review mirror", 10, y + 2, 179)
               || !Text(panel, fmt::format("{}–{} of {}", first + 1, end, rows.size()), 196, y, 230, 40, 18,
                        Align::Center)
               || !Add(panel, Action::Back, "Previous", 442, y + 2, 114, first != 0)
               || !Add(panel, Action::Next, "Next", 562, y + 2, 102, end < rows.size()))
      return false;
    body_.Get<unity::GameObject>()->SetActive(true);
    panel_.Get<unity::GameObject>()->SetActive(true);
    PointUp(true);
    return true;
  }

  bool DrawReview(unity::RectTransform* parent, const Layout& layout, Action action)
  {
    const auto&     items = report_.review_items;
    constexpr float top = Layout::header, step = Layout::card, footer = Layout::footer;
    const auto      capacity = layout.rows;
    if (action == Action::Back && review_page_)
      --review_page_;
    if (action == Action::Next)
      ++review_page_;
    review_page_      = std::min(review_page_, (items.size() - 1) / capacity);
    const auto  first = review_page_ * capacity, end = std::min(items.size(), first + capacity);
    const float bottom = top + step * float(end - first);
    const bool  paging = first || end < items.size();
    auto*       panel  = Prepare(parent, layout.left, bottom + footer);
    auto        title  = fmt::format("{}  ·  {}–{} of {}", report_.title, first + 1, end, items.size());
    bool        incoming = report_.incoming && draft_.empty();
    if (incoming)
      title = report_.title;
    if (!panel || !Text(panel, title, 14, 4, incoming ? 176 : 287, 38, 19, Align::Left)
        || (incoming && !Add(panel, Action::Mirror, "Mirror", 194, 6, 106)))
      return false;
    if (!draft_.empty()) {
      if (!Add(panel, Action::ClearDraft, "Clear", 304, 6, 90)
          || !Add(panel, Action::ApplyReview, fmt::format("Review ({})", draft_.size()), 400, 6, 150)
          || !Add(panel, Action::Close, "Discard", 556, 6, 108))
        return false;
    } else if ((report_.can_copy && !Add(panel, Action::Backup, "Save copy", 308, 6, 124))
               || !Add(panel, Action::Refresh, "Refresh", 438, 6, 126)
               || !Add(panel, Action::Close, "Close", 570, 6, 94))
      return false;
    std::vector<const review::Item*> order;
    for (bool choice : {true, false})
      for (const auto& [id, item] : items)
        if (item.Individual() == choice)
          order.push_back(&item);
    for (size_t i = first; i < end; ++i) {
      const auto&      item = *order[i];
      il2cpp::GcHandle part;
      auto*            rect = Part(panel, part, "ReviewChoice", 10, top + float(i - first) * step, width - 20, step - 5,
                                   {.085f, .17f, .22f, 1});
      if (!rect)
        return false;
      if (!item.guidance.empty()) {
        if (!Text(rect, item.label.name, 12, 2, 478, 30, 20, Align::Left)
            || !Text(rect, Category(item), 494, 2, 148, 30, 17, Align::Right, edge)
            || !Text(rect, item.warning, 12, 34, 630, 30, 19, Align::Left, kDialogWarningColor)
            || !Text(rect, item.guidance, 12, 83, 494, 44, 18, Align::Left)
            || !Add(rect, Action::Later, "Later", 522, 86, 120, true, item.id))
          return false;
      } else if (!(item.Individual() ? ChoiceRow(rect, item) : ComparisonRow(rect, item)))
        return false;
      part.Get<unity::GameObject>()->SetActive(true);
    }
    const bool batch = report_.batch_history.has_value() && review_error_.empty();
    visible_         = batch && end - first > 1 ? review::VisibleRestores(order, first, end) : review::Draft{};
    if (paging
        && (!Add(panel, Action::Back, "Previous", 442, bottom + 2, 114, first != 0)
            || !Add(panel, Action::Next, "Next", 562, bottom + 2, 102, end < items.size())))
      return false;
    const bool all = batch && std::ranges::any_of(items, [&](const auto& entry) {
                       return !draft_.contains(entry.first) && review::VerifiedMissing(entry.second);
                     });
    if (all || !visible_.empty()) {
      if ((all && !Add(panel, Action::SelectAll, "Select all verified missing", 10, bottom + 2, 254))
          || (!visible_.empty() && !Add(panel, Action::SelectShown, "Select shown", 270, bottom + 2, 164)))
        return false;
    } else {
      auto hint = review_error_.empty()
                      ? paging ? fmt::format("{}–{} of {}  ·  Nothing will be claimed.", first + 1, end, items.size())
                               : "Only selections change. Nothing will be claimed."
                      : review_error_;
      if (!Text(panel, hint, 12, bottom, paging ? 420 : 642, 40, 17, Align::Left,
                review_error_.empty() ? kDialogTextColor : kDialogWarningColor))
        return false;
    }
    body_.Get<unity::GameObject>()->SetActive(true);
    panel_.Get<unity::GameObject>()->SetActive(true);
    PointUp(true);
    return true;
  }
  std::string review_error_;

public:
  bool Caption(std::string_view text, float size, unity::Color color)
  {
    auto* label = caption_.Get<unity::TMP_Text>();
    if (!unity::Alive(label))
      return false;
    label->SetFontSize(size);
    label->SetColor(color);
    label->SetText(text);
    return true;
  }

  void ShowTitle()
  {
    if (!alerts_) {
      Caption("CLAIM GUARD", button_width_ < 200 ? 20.f : 24.f, {1, 1, 1, 1});
      return;
    }
    auto caption = fmt::format("REVIEW {}", alerts_);
    if (!alert_category_.empty() && alert_category_.size() <= 10 && button_width_ >= 200)
      caption = fmt::format("{}  ·  {}", alert_category_, caption);
    Caption(caption, caption.size() > 10 ? 17.f : 21.f, {1, .88f, .56f, 1});
  }

  // Preserve the face and chevron while a receipt temporarily replaces the title.
  bool Saved(const std::string& message)
  {
    if (!Exists() || !Caption(message, button_width_ < 180 && message.size() > 12 ? 16.f : 19.f, {.78f, 1, .89f, 1}))
      return false;
    expires_ = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    return true;
  }
  void ExpireReceipt()
  {
    if (expires_ != decltype(expires_){} && std::chrono::steady_clock::now() >= expires_) {
      expires_ = {};
      ShowTitle();
    }
  }

  il2cpp::Object* Font() const
  { return font_.Get<il2cpp::Object>(); }
  bool Single() const
  { return single_; }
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
    alerts_ = count;
    alert_category_ = std::move(category);
    if (expires_ == decltype(expires_){})
      ShowTitle();
  }
  bool Create(unity::RectTransform* parent, il2cpp::Object* font, DropdownArt art)
  {
    const auto bounds = parent->rect();
    auto       layout = store_input::ClaimList(bounds.width, bounds.height);
    if (!layout)
      return false;
    host_         = il2cpp::GcHandle::Strong(parent);
    layout_       = layout->Relative(bounds.width);
    button_width_ = layout_.button_width;
    return host_
           && CreateOpener(parent, font, "CommunityMod_ClaimList", "CLAIM GUARD", button_width_, art ? 56.f : 48.f, .5f,
                           layout_.center, art ? 3.f : 8.f, button_width_ < 200 ? 20.f : 24.f, art, &caption_);
  }

  bool Position(const Layout& layout)
  {
    if (layout == layout_)
      return true;
    auto* root = root_.Get<unity::GameObject>();
    auto* rect = unity::Alive(root) ? root->GetComponent<unity::RectTransform>() : nullptr;
    if (!rect)
      return false;
    layout_       = layout;
    button_width_ = layout.button_width;
    rect->SetSizeDelta({button_width_, native_arrow_ ? 56.f : 48.f});
    rect->SetAnchoredPosition({layout.center, native_arrow_ ? -3.f : -8.f});
    if (expires_ == decltype(expires_){})
      ShowTitle();
    return true;
  }

  bool Reflow()
  {
    const auto now = std::chrono::steady_clock::now();
    if (now < measure_)
      return true;
    measure_     = now + std::chrono::milliseconds(400);
    auto* parent = host_.Get<unity::RectTransform>();
    if (!unity::Alive(parent))
      return false;
    const auto bounds = parent->rect();
    auto       layout = store_input::ClaimList(bounds.width, bounds.height);
    if (!layout)
      return false;
    const auto next = layout->Relative(bounds.width);
    if (next == layout_)
      return true;
    return Open() ? Draw(parent, Action::None) : Position(next);
  }

  void Close()
  {
    Collapse();
    body_.Reset();
    controls_.clear();
    ResetReview();
    report_  = {};
    tab_     = {};
  }

  void Clear()
  {
    Close();
    alerts_ = 0;
    alert_category_.clear();
    caption_.Reset();
    host_.Reset();
    expires_ = {};
    DestroyOpener();
  }

  bool SelectTab(StoreTab tab)
  {
    if (tab_ == tab)
      return false;
    tab_ = std::move(tab);
    return true;
  }

  Action Read()
  {
    for (auto& c : controls_) {
      auto* toggle = c.button.Get<unity::Toggle>();
      if (!unity::Alive(toggle))
        return Action::Close;
      const auto state = toggle->TryCall<"get_isOn", bool()>();
      if (!state)
        return Action::Close;
      if (state.value) {
        if (!SampleRemember())
          return Action::Close;
        notice_id_ = c.id;
        review_error_.clear();
        return c.action;
      }
    }
    return Action::None;
  }

  void Set(Report report)
  {
    ResetReview();
    report_ = std::move(report);
  }
  void SetFindings(review::Items items, int64_t target, int64_t offer)
  {
    std::erase_if(
        items, [&](const auto& row) { return !review::Indicators::Show(row.first, row.second, report_.can_choose); });
    if (target && !review::FocusOffer(items, deferred_, target, offer)) {
      report_.error = "This offer changed again. Refresh to check the store.";
      return;
    }
    single_              = items.size() == 1;
    report_.review_items = std::move(items);
  }
  const review::Draft& ChoicesToApply() const
  { return draft_; }
  const std::optional<History>& BatchHistory() const
  { return report_.batch_history; }
  void NoticeSaved(const History& before, const History& after)
  {
    if (report_.batch_history && *report_.batch_history == before)
      report_.batch_history = after;
  }
  bool Queued() const
  { return !draft_.empty() || mirror_.has_value(); }
  const std::optional<mirror::Preview>& Mirror() const
  { return mirror_; }
  void PreviewMirror(mirror::Preview preview)
  {
    review_page_ = 0;
    mirror_      = std::move(preview);
  }
  void Stage(Action action)
  {
    if (!report_.batch_history)
      return;
    if (action == Action::ClearDraft)
      draft_.clear();
    else if (action == Action::SelectAll)
      review::SelectVerified(draft_, report_.review_items);
    else if (action == Action::SelectShown)
      draft_.insert(visible_.begin(), visible_.end());
    else if (auto* item = Choice(); item && review::Original(*item))
      review::ToggleDecision(draft_, item->id,
                             action == Action::Once     ? review::Decision::Restore
                             : action == Action::Always ? review::Decision::Always
                                                        : review::Decision::LeaveOff);
  }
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
    return report_.can_choose && it != report_.review_items.end() && it->second.Individual() ? &it->second : nullptr;
  }
  const review::Item* Notice() const
  {
    const auto& items = report_.review_items;
    auto        it    = items.find(notice_id_);
    return it != items.end() && review::CanRespond(it->second, report_.can_review) ? &it->second : nullptr;
  }
  bool Remember() const
  { return remember_.contains(notice_id_) && remember_.at(notice_id_); }
  void FinishNotice(bool later)
  {
    auto& items = report_.review_items;
    if (!items.contains(notice_id_))
      return;
    if (later)
      deferred_.insert(items.extract(notice_id_));
    else
      items.erase(notice_id_);
    notice_id_ = 0;
    review_error_.clear();
    single_ = items.size() <= 1;
  }
  void Error(std::string text)
  {
    if (!mirror_ && report_.review_items.empty())
      report_.error = std::move(text);
    else
      review_error_ = std::move(text);
  }
  bool Draw(unity::RectTransform* parent, Action action)
  {
    if ((action == Action::None || action == Action::TabChanged) && !SampleRemember())
      return false;
    controls_.clear();
    boxes_.clear();
    if (!parent || !unity::Alive(font_.Get()))
      return false;
    const auto bounds = parent->rect();
    auto       layout = store_input::ClaimList(bounds.width, bounds.height);
    if (!layout)
      return false;
    if (!Position(layout->Relative(bounds.width)))
      return false;
    if (mirror_)
      return DrawMirror(parent, action);
    if (!report_.review_items.empty())
      return DrawReview(parent, layout_, action);
    auto*      panel  = Prepare(parent, layout_.left, 98);
    const auto& status = report_.error.empty() ? report_.status : report_.error;
    if (!panel || !Text(panel, report_.title, 12, 3, 166, 38, 19, Align::Left)
        || (report_.incoming && !Add(panel, Action::Mirror, "Mirror", 180, 5, 98))
        || (report_.can_copy && !Add(panel, Action::Backup, "Save local copy", 286, 5, 162))
        || !Add(panel, Action::Refresh, "Refresh", 454, 5, 106) || !Add(panel, Action::Close, "Close", 566, 5, 98)
        || !Text(panel, status, 12, 46, width - 24, 42, 18, Align::Left,
                 report_.error.empty() ? kDialogTextColor : kDialogWarningColor))
      return false;
    body_.Get<unity::GameObject>()->SetActive(true);
    panel_.Get<unity::GameObject>()->SetActive(true);
    PointUp(true);
    return true;
  }
};
} // namespace bulk_copy

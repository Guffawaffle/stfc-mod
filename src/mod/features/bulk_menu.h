#pragma once
#include "features/bulk_mirror.h"
#include "features/bulk_review.h"
#include "features/bulk_view.h"
#include "features/checkbox.h"
#include "features/dropdown_controls.h"
#include "features/store_input.h"
#include "game/card_details.h"
#include <chrono>
#include <ctime>
#include <spdlog/fmt/chrono.h>
#include <spdlog/fmt/fmt.h>

namespace bulk_copy
{
inline std::tm ClaimTime(int64_t saved)
{
  auto    time = static_cast<std::time_t>(saved);
  std::tm local{};
#if _WIN32
  if (::localtime_s(&local, &time) == 0)
#else
  if (::localtime_r(&time, &local))
#endif
    return local;
  return fmt::gmtime(time);
}

struct Report {
  std::string                    status, title;
  bool                           can_copy{};
  review::Items                  review_items;
  bool                           only_absent{};
  Ids                             absent, unlisted;
  Choices                        parked;
  std::string                    undo;
  bool                           can_review{};
  bool                           batch_allowed{};
  std::string                    error;
  bool                           can_choose{};
  std::optional<History>         batch_history;
  bool                           overview{};
  size_t                         selected{}, saved{};
  bool                           cleared{}, postponed{};
  ListState                      list{ListState::Empty};
  std::optional<Snapshot>        snapshot;
  std::optional<SelectionPreview> preview;
  bool                            backup_only{};
  review::AwayNotes               away_notes;
  review::Items                   pending_items;
  bool                            WithoutUndo(const review::Item& item) const
  { return can_choose && !batch_history && item.Individual(); }
};

enum class Action {
  None,
  Open,
  Close,
  Back,
  Next,
  Refresh,
  SaveList,
  NotNow,
  Home,
  Backup,
  Summary,
  Details,
  AskRemove,
  CancelRemove,
  Options,
  Once,
  Park,
  ShowLater,
  Undo,
  KeepList,
  ReviewChanges,
  FilterAll,
  FilterRemove,
  FilterQuantity,
  FilterAdd,
  Import,
  Export,
  Keep,
  Remove,
  Later,
  Price,
  Forever,
  Leave,
  TabChanged
};

// The toolbar list and the card popup share decision controls and the
// same input owner. Only the toolbar has pages, groups and backup tools.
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
  TabTitles                             titles_;
  size_t                                review_page_{};
  bool                                  backup_{}, details_{};
  // Zero is the verified group. Real offer IDs are strictly positive.
  std::optional<int64_t>                options_, removing_;
  Action                                retry_{Action::Refresh};
  int64_t                               retry_id_{};
  enum class Status { Checking, Quiet, Failed };
  Status                                status_{Status::Checking};
  review::Items                           deferred_;
  std::optional<store_input::OfferBounds> anchor_;
  std::optional<mirror::Preview>        mirror_;
  mirror::Preview::Filter               filter_{};
  bool                                  home_{}, busy_{};
  std::string                           message_;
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
    const bool       link      = action == Action::Close || action == Action::Backup || action == Action::Undo
                                 || action == Action::Summary || action == Action::Next || action == Action::ShowLater;
    const bool       secondary = action == Action::AskRemove || action == Action::Details || action == Action::NotNow
                                 || action == Action::CancelRemove || action == Action::Once || action == Action::Price;
    auto             color     = !enabled                  ? unity::Color{.12f, .19f, .23f, 1}
                                 : action == Action::Leave ? unity::Color{.55f, .17f, .15f, 1}
                                 : queued                  ? unity::Color{.05f, .39f, .29f, 1}
                                 : link                    ? unity::Color{.045f, .105f, .14f, .04f}
                                 : secondary               ? unity::Color{.10f, .23f, .31f, 1}
                                                           : blue;
    auto*            rect      = Part(panel, part, "Action", x, y, w, 36, color);
    if (!rect)
      return false;
    if (action == Action::Options) {
      if (!DrawChevron(rect, options_ == id))
        return false;
    } else if (!Text(rect, caption, 0, 0, w, 36, action == Action::Close ? 26 : 18, Align::Center,
                     !enabled ? kDialogTextColor
                     : link   ? edge
                              : unity::Color{1, 1, 1, 1}))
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

  unity::RectTransform* Prepare(unity::RectTransform* host, float left, float height, float w = width)
  {
    left += (width - w) / 2;
    auto* root = panel_.Get<unity::GameObject>();
    if (!panel_) {
      auto* panel  = Part(host, panel_, anchor_ ? "CommunityMod_OfferDecision" : "CommunityMod_BulkClaims", left,
                          layout_.top, w, height, {.045f, .105f, .14f, 1});
      root         = panel_.Get<unity::GameObject>();
      auto* layout = panel ? root->AddComponent<unity::LayoutElement>() : nullptr;
      if (!layout || !layout->ExcludeFromLayout())
        return nullptr;
    }
    auto* panel = unity::Alive(root) ? root->GetComponent<unity::RectTransform>() : nullptr;
    if (!panel)
      return nullptr;
    if (anchor_) {
      const auto bounds = host->rect();
      auto       pos    = anchor_->Place(bounds.width, bounds.height, w, height);
      if (!pos)
        return nullptr;
      panel->Place({0, 1}, {0, 1}, {0, 1}, {w, height}, {pos->x, -pos->y});
    } else
      panel->Place({.5f, 1}, {.5f, 1}, {0, 1}, {w, height}, {left, -layout_.top});
    Destroy(body_);
    auto* body = unity::CreateUiObject("Results", panel, body_);
    if (body)
      body->Place({0, 1}, {0, 1}, {0, 1}, {w, height}, {});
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
    backup_ = details_ = false;
    options_.reset();
    removing_.reset();
    retry_                         = Action::Refresh;
    retry_id_                      = 0;
    mirror_.reset();
    home_ = busy_ = false;
    message_.clear();
    review_page_ = 0;
    notice_id_ = 0;
  }

public:
  // The claim list and shared material summary both work without art.
  static void Icon(unity::RectTransform* parent, int64_t id, float y, float size = 28)
  {
    if (id <= 0)
      return;
    card_details::Roots roots;
    auto                key = card_details::ResourceIcon(
        id, roots, reward_upgrade_progress::ExistingService<reward_upgrade_progress::ResourcesService>(roots));
    if (key.empty())
      return;
    il2cpp::GcHandle part;
    auto*            rect     = Part(parent, part, "Resource", 12, y, size, size, {1, 1, 1, 1});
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

private:
  std::string ReviewName(const review::Item& item) const
  {
    auto name = item.level ? std::string(review::ParseLevel(item.label.name).name) : item.Target().name;
    if (name.empty())
      return fmt::format("Offer {}", item.id);
    if (item.namesake)
      return fmt::format("#{} · {}", item.id, name);
    return name;
  }

  bool OfferHeading(unity::RectTransform* rect, const review::Item& item, std::string_view name, float w, float inset)
  {
    const auto  title = Category(review::TabKey(item.Target()));
    const float space = title.size() <= 10 ? 108.f : 178.f;
    return Text(rect, name, inset, 1, w - inset - space - 20, 28, 19, Align::Left)
           && Text(rect, title, w - space - 12, 1, space, 28, 17, Align::Right, kDialogTextColor);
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
    if (!OfferHeading(rect, item, fmt::format("{} ×{}", ReviewName(item), item.quantity), width - 20, 12)
        || !Text(rect, delta.alternate ? "Alternate" : "Previous", 380, 25, 124, 21, 16, Align::Center,
                 kDialogTextColor)
        || !Text(rect, possible && !item.variant ? "Possible match" : "Current", 514, 25, 128, 21, 16, Align::Center,
                 edge)
        || !line(delta.cost, 44) || !line(delta.reward, 69))
      return false;
    if (item.variant && report_.can_choose)
      return Add(rect, Action::Forever, fmt::format("Always Keep Both ×{}", item.quantity), 12, 98, 246, true, item.id)
             && Add(rect, Action::Once, fmt::format("Add Once ×{}", item.quantity), 266, 98, 248, true, item.id)
             && Add(rect, Action::Later, "Later", 522, 98, 120, true, item.id);
    const bool enabled = review::CanRespond(item, report_.can_review);
    if (!enabled)
      return Text(rect, possible ? "To switch, select this offer in the store and press Confirm." : report_.status, 12,
                  98, 504, 36, 17, Align::Left, kDialogTextColor)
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

  std::string Category(std::string_view key) const
  {
    auto category = review::LevelCategory(key);
    if (auto it = titles_.find(NameKey(std::string(category))); it != titles_.end() && !it->second.empty())
      return it->second;
    if (NameKey(std::string(category)) == tab_.category && !tab_.title.empty())
      return tab_.title;
    if (category == "factions #2113010081")
      return "Augment";
    if (category.starts_with("factions #"))
      return "Faction Store";
    return CategoryTitle(std::string(category));
  }

  // The store font doesn't always include a checkmark. Draw one without adding a click target.
  static bool CreateCheck(unity::RectTransform* parent, il2cpp::GcHandle& mark)
  {
    auto* rect   = unity::CreateUiObject("Verified", parent, mark);
    auto  stroke = [rect](unity::Vector2 center, float length, float angle) {
      auto* bar       = AddDialogPart(rect, "Stroke", {length, 2.6f}, center);
      auto* image     = AddDialogImage(bar, {.65f, 1, .83f, 1});
      auto* transform = bar ? bar->transform() : nullptr;
      if (!image || !transform || !transform->TrySetLocalEulerAngles({0, 0, angle}))
        return false;
      image->SetRaycastTarget(false);
      return true;
    };
    if (!rect || !mark || !stroke({-4, -1.25f}, 8, -45) || !stroke({2.5f, .25f}, 13, 45)) {
      Destroy(mark);
      return false;
    }
    rect->Place({0, .5f}, {0, .5f}, {.5f, .5f}, {18, 16}, {22, 0});
    return true;
  }

  bool Header(unity::RectTransform* panel, float w, std::string_view title, bool back = false, bool verified = false,
              std::string_view pages = {})
  {
    il2cpp::GcHandle band, mark;
    auto*            strip = panel ? Part(panel, band, "Title", 0, 0, w, 46, {.095f, .225f, .29f, 1}) : nullptr;
    if (!strip)
      return false;
    const bool show = verified && CreateCheck(strip, mark);
    if (show)
      mark.Get<unity::GameObject>()->SetActive(true);
    band.Get<unity::GameObject>()->SetActive(true);
    const float inset = show ? 24.f : 0.f;
    const float end   = w - (pages.empty() ? 50 : 185);
    return Text(panel, title, 14 + inset, 6, end - (back ? 100 : 20) - inset, 36, 21, Align::Left)
           && (pages.empty() || Add(panel, Action::Next, pages, end, 5, 132))
           && (!back || Add(panel, Action::Summary, "Back", end - 80, 5, 76))
           && Add(panel, Action::Close, "×", w - 46, 6, 36);
  }

  bool Failure(unity::RectTransform* parent, std::string_view reason)
  {
    auto*      panel = Prepare(parent, layout_.left, 152, 414);
    const bool file  = retry_ == Action::Import;
    return Header(panel, 414, "Claim Guard")
           && Text(panel, reason, 14, 45, 386, 54, 18, Align::Left, kDialogWarningColor, true)
           && Add(panel, retry_, file ? "Choose Another File" : "Try Again", 14, 104, 226, true, retry_id_)
           && Add(panel, Action::Close, "Cancel", 248, 104, 152) && ShowBody();
  }

  struct RowText {
    std::string claim, reason, price;
    bool        quiet{};
  };

  RowText DescribeChoice(const review::Item& item) const
  {
    RowText row{fmt::format("{} ×{}", ReviewName(item), item.quantity)};
    if (removing_ == item.id)
      row.reason = item.unavailable ? "Remove this saved choice?" : "Remove from saved list?";
    else if (item.unsupported)
      row.reason = item.reason;
    else if (item.unavailable) {
      row.reason = item.reason.empty() ? "Not in store" : "Not in store · " + item.reason;
      row.quiet  = true;
    } else if (item.level) {
      const auto& level = *item.level;
      row.price         = review::Amount(level.current);
      row.reason = fmt::format("{} {} → {}  ·  Cost {} → {}", level.research_max ? "Research" : "Tier", level.from,
                               level.to, review::Amount(level.previous), row.price);
    } else if (item.upgrade) {
      row.price  = review::Amount(item.upgrade->price.current);
      row.reason = review::UpgradeSummary(*item.upgrade);
    } else {
      const auto quote = review::Quote(item.terms, item.quantity);
      if (quote.is_array() && quote.empty())
        row.price = "Free";
      else if (quote.is_array() && quote.size() == 1)
        row.price = review::Amount(quote.front().at("amount64").get<int64_t>());
      const auto& cost = item.delta.cost;
      if (cost.icon && cost.previous != cost.current) {
        row.reason = fmt::format("{} {} → {}", cost.label, cost.previous, cost.current);
        if (item.delta.rewards_changed)
          row.reason += " · Rewards changed";
      } else if (!item.warning.empty())
        row.reason = item.warning;
      else if (item.changed_offer)
        row.reason = "Offer changed";
      else
        row.reason = report_.title == "Refinery" ? "Missing from Bulk Refine" : "Missing from Bulk Claim";
      if (item.replacement)
        row.reason = "Replacement · " + row.reason;
      if (!item.warning.empty() && !cost.icon && !row.price.empty() && cost.current != "Same")
        row.reason += " · Now " + row.price;
    }
    return row;
  }

  // A group uses the same split button as one offer. Zero never identifies a native bundle.
  bool ChoiceRow(unity::RectTransform* rect, const review::Item* item, size_t matches, float w, float h)
  {
    const int64_t id    = item ? item->id : 0;
    const bool    group = !item;
    const bool    menu  = options_ == id;
    auto          row =
        item ? DescribeChoice(*item) : RowText{fmt::format("{} missing selections", matches), "Same price and rewards"};
    // With a single card of headroom, place the two alternatives side by side
    // so expanding the arrow never covers the reason or the next row.
    const bool  renamed = item && item->renamed_exchange;
    const bool  compact = menu && h < (renamed ? 190 : 174);
    const float y       = compact ? h - 82 : menu ? h - 118 : h - 44;
    const auto  icon    = item && removing_ != id ? (item->level ? item->level->resource : item->delta.cost.icon) : 0;
    if (icon)
      Icon(rect, icon, (y - 28) / 2);
    const float inset = icon ? 48 : 14;
    // Keep both names visible without letting a long saved name displace the cost.
    const float reason = !renamed ? 27 : compact ? 43 : 48;
    if (renamed
        && !Text(rect, fmt::format("Saved as {}", item->label.name), inset, 25, w - inset - 14, reason - 25,
                 compact ? 15 : 17, Align::Left, kDialogTextColor))
      return false;
    if (!Text(rect, row.reason, inset, reason, w - inset - 14, y - reason - 1, renamed && compact ? 15 : 17,
              Align::Left, row.quiet ? kDialogTextColor : kDialogWarningColor, true))
      return false;
    if (item ? !OfferHeading(rect, *item, row.claim, w, inset)
             : !Text(rect, row.claim, inset, 1, w - inset - 14, 28, 19, Align::Left))
      return false;
    const float left = (w - 36) * .58f, right = w - 36 - left;
    if (removing_ == id)
      return Add(rect, Action::Leave, item && item->unavailable ? "Remove saved choice" : "Remove Selection", 14, y,
                 left, true, id)
             && Add(rect, Action::CancelRemove, "Cancel", 22 + left, y, right, true, id);
    if (item && item->unavailable)
      return Add(rect, Action::Park, "Keep for Later", 14, y, left, true, id)
             && Add(rect, Action::AskRemove, "Remove saved choice", 22 + left, y, right, true, id);
    if (item && item->unsupported)
      return Add(rect, Action::Refresh, "Check Again", 14, y, left, true, id)
             && (!report_.batch_history || Add(rect, Action::AskRemove, "Remove", 22 + left, y, right, true, id));
    if (!report_.can_choose)
      return Text(rect, report_.status, 14, y, w - 172, 36, 17, Align::Left, kDialogTextColor)
             && Add(rect, Action::Refresh, "Check Again", w - 150, y, 136);
    if (!Add(rect, Action::Forever, group ? fmt::format("Always Keep {}", matches) : "Always Keep", 14, y, left - 46,
             true, id)
        || !Add(rect, Action::Options, "", 14 + left - 44, y, 44, true, id)
        || !Add(rect, group ? Action::Details : Action::AskRemove, group ? "Details" : "Remove", 22 + left, y, right,
                true, id))
      return false;
    if (!menu)
      return true;
    auto price = row.price.empty() ? "At This Price" : "At This Price   ·   " + row.price;
    if (!Add(rect, Action::Price, price, 14, y + 38, left, true, id))
      return false;
    if (compact)
      return Add(rect, Action::Once, "Add Back Once", 22 + left, y + 38, right, true, id);
    if (item && item->level
        && !Text(rect, item->level->returns, 22 + left, y + 38, right, 74, 16, Align::Center, kDialogTextColor, true))
      return false;
    return Add(rect, Action::Once, "Add Back Once", 14, y + 76, left, true, id);
  }

  bool ShowBody()
  {
    body_.Get<unity::GameObject>()->SetActive(true);
    panel_.Get<unity::GameObject>()->SetActive(true);
    PointUp(!anchor_);
    return true;
  }

  bool DrawHome(unity::RectTransform* parent, const Layout& layout)
  {
    constexpr float w = 396;
    const bool      clear =
        (report_.backup_only || report_.batch_history) && report_.review_items.empty() && deferred_.empty();
    const bool safe   = clear && (report_.backup_only || report_.list != ListState::Review);
    const bool save   = safe && report_.can_copy && !report_.backup_only;
    if (backup_) {
      const bool compare = CanImport();
      const bool both    = compare && report_.can_copy;
      auto*      panel   = Prepare(parent, layout.left, save ? 216 : 146, w);
      if (!Header(panel, w, "Manage Backup", true))
        return false;
      auto info = message_;
      if (info.empty())
        info = report_.backup_only
                   ? fmt::format("Export saves your {} active selections. Import lets you compare.", report_.selected)
                   : fmt::format("{} saved on this PC  ·  {} selected in game", report_.saved, report_.selected);
      if (!Text(panel, info, 14, 46, w - 28, 43, 18, Align::Left, edge, true))
        return false;
      if (!busy_
          && ((report_.can_copy && !Add(panel, Action::Export, "Export", 14, 94, both ? 180 : w - 28))
              || (compare && !Add(panel, Action::Import, "Import", both ? 202 : 14, 94, both ? 180 : w - 28))
              || (save
                  && !Add(panel, Action::SaveList, report_.saved ? "Replace Saved Selections" : "Keep My Selections",
                          14, 142, w - 28))))
        return false;
      return ShowBody();
    }
    if (save && !report_.postponed && (report_.list == ListState::First || report_.list == ListState::Partial)) {
      auto* panel = Prepare(parent, layout.left, 214, w);
      return Header(panel, w, "Keep your selections?")
             && Text(panel, "Claim Guard remembers them if the game forgets.", 14, 46, w - 28, 56, 19, Align::Left,
                     kDialogTextColor, true)
             && Add(panel, Action::SaveList, "Keep My Selections", 14, 110, 238)
             && Add(panel, Action::NotNow, "Later", 260, 110, 122)
             && (report_.undo.empty() || Add(panel, Action::Undo, "Undo", 14, 163, 100))
             && Add(panel, Action::Backup, "Manage Backup  ›", 192, 163, 190) && ShowBody();
    }
    const bool  healthy = safe && report_.list == ListState::Saved;
    std::string title   = report_.cleared ? "No selections saved" : "No selections saved yet";
    std::string detail  = report_.cleared ? "" : "Choose your claims in the game to get started.";
    if (report_.backup_only && !report_.unlisted.empty()) {
      title  = fmt::format("{} selected in game", report_.selected);
      detail = report_.unlisted.size() == 1
                   ? "1 older selection is still saved on this PC."
                   : fmt::format("{} older selections are still saved on this PC.", report_.unlisted.size());
    } else if (report_.postponed && save && !healthy) {
      title  = "Save your selections";
      detail = "Choose Manage Backup to save your current list.";
    } else if (healthy) {
      title  = fmt::format("{} selection{} saved", report_.saved, report_.saved == 1 ? "" : "s");
      detail = "Your saved selections match the game.";
    } else if (!safe) {
      title  = "Check your selections";
      detail = "Check your choices in the game and confirm any changes.";
    }
    auto* panel = Prepare(parent, layout.left, 159, w);
    return Header(panel, w, title, false, healthy)
           && (detail.empty()
               || Text(panel, detail, 14, 44, w - 28, 56, 18, Align::Left, healthy ? edge : kDialogTextColor, true))
           && (!report_.undo.empty() ? Add(panel, Action::Undo, "Undo", 14, 110, 100)
               : !message_.empty()   ? Text(panel, message_, 14, 110, 174, 36, 16, Align::Left, kDialogTextColor)
                                     : true)
           && (safe ? Add(panel, Action::Backup, "Manage Backup  ›", 192, 110, 190)
                    : Add(panel, Action::Refresh, "Check Again", 222, 110, 160))
           && ShowBody();
  }

  bool DrawComparison(unity::RectTransform* parent, Action action)
  {
    using Filter        = mirror::Preview::Filter;
    const auto& changes = *mirror_;
    const auto& rows    = changes.rows;
    if (action == Action::FilterAll || action == Action::FilterRemove || action == Action::FilterQuantity
        || action == Action::FilterAdd) {
      filter_      = action == Action::FilterRemove     ? Filter::Remove
                     : action == Action::FilterQuantity ? Filter::Quantity
                     : action == Action::FilterAdd      ? Filter::Add
                                                        : Filter::All;
      review_page_ = 0;
    }
    const auto missing = changes.unverified.size();
    const auto outcome =
        missing ? ImportOutcome{fmt::format("Couldn’t verify {} offer{}.", missing, missing == 1 ? "" : "s"),
                                "Check the marked offers in the store, then import the file again."}
                : DescribeImport(changes);
    const auto [begin, limit] = changes.Range(filter_);
    // Fit one row and the full decision even at the smallest supported height.
    constexpr float top = 130, step = 64;
    const auto      count = size_t((Layout::header + layout_.rows * Layout::card - top) / step);
    if (action == Action::Back && review_page_)
      --review_page_;
    if (action == Action::Next)
      ++review_page_;
    const auto total  = limit - begin;
    review_page_      = std::min(review_page_, total ? (total - 1) / count : 0);
    const auto  first = begin + review_page_ * count, end = std::min(limit, first + count);
    const float y     = rows.empty() ? 110 : top + float(std::min(count, total)) * step;
    auto*       panel = Prepare(parent, layout_.left, y + Layout::footer);
    auto        title =
        fmt::format("Review backup   ·   {} here   ·   {} in file", report_.selected, changes.source.entries.size());
    auto        date  = fmt::format("Imported file   ·   {:%b %d, %Y  %H:%M}", ClaimTime(changes.source.saved));
    if (!panel || !Text(panel, title, 12, 4, 360, 28, 17, Align::Left, edge)
        || !Text(panel, date, 374, 4, 288, 28, 16, Align::Right, kDialogTextColor)
        || !Text(panel, outcome.headline, 12, 32, 650, 32, 22, Align::Left))
      return false;
    if (outcome.mixed) {
      auto tab = [&](Action key, Filter filter, std::string_view name, size_t n, float x, float w) {
        return Add(panel, key, fmt::format("{} ({})", name, n), x, 66, w, n != 0, 0, filter == filter_);
      };
      if (!tab(Action::FilterAll, Filter::All, "All", rows.size(), 10, 118)
          || !tab(Action::FilterRemove, Filter::Remove, "Remove", changes.removed.size(), 134, 164)
          || !tab(Action::FilterQuantity, Filter::Quantity, "Quantities", changes.changed, 304, 201)
          || !tab(Action::FilterAdd, Filter::Add, "Add", changes.added, 511, 153))
        return false;
    } else if (!Text(panel, outcome.detail, 12, 66, 650, 34, 18, Align::Left, kDialogTextColor))
      return false;
    if (rows.empty())
      return Add(panel, Action::Close, outcome.review, 468, y, 196) && ShowBody();
    if (!Text(panel, "Here", 430, 103, 110, 26, 16, Align::Right, kDialogTextColor)
        || !Text(panel, "In file", 548, 103, 110, 26, 16, Align::Right, kDialogTextColor))
      return false;
    auto quantity = [](uint32_t q) { return q ? fmt::format("×{}", q) : std::string("—"); };
    for (size_t i = first; i < end; ++i) {
      const auto& row        = rows[i];
      float       line       = top + float(i - first) * step;
      const bool  unverified = changes.unverified.contains(row.id);
      const auto  name       = row.label.name.empty() ? fmt::format("Offer {}", row.id) : row.label.name;
      auto        detail = unverified ? std::string("Couldn’t verify offer or quantity") : Category(row.label.category);
      if (!row.label.name.empty() && (row.namesake || unverified))
        detail = fmt::format("Offer {}   ·   {}", row.id, detail);
      if (!Text(panel, name, 12, line, 412, 33, 19, Align::Left)
          || !Text(panel, detail, 12, line + 33, 412, 27, 16, Align::Left,
                   unverified ? kDialogWarningColor : kDialogTextColor)
          || !Text(panel, quantity(row.before), 430, line, 110, 33, 19, Align::Right)
          || !Text(panel, quantity(row.after), 548, line, 110, 33, 19, Align::Right,
                   row.after ? edge : kDialogWarningColor))
        return false;
    }
    if (!review_error_.empty()) {
      if (!Text(panel, review_error_, 12, y, 530, 40, 17, Align::Left, kDialogWarningColor, true)
          || !Add(panel, Action::Home, "Back", 558, y + 2, 106))
        return false;
    } else {
      if (!Add(panel, Action::KeepList, "Cancel", 10, y + 2, 152))
        return false;
      if (report_.backup_only || !changes.CanReplace()) {
        const auto reason = missing ? "Compare only" : "Compare only while the store updates.";
        if (!Text(panel, reason, 170, y, 214, 40, 16, Align::Center, kDialogTextColor, true))
          return false;
      } else if (!Add(panel, Action::ReviewChanges, "Replace Saved List", 170, y + 2, 214))
        return false;
      if (total > count
          && (!Add(panel, Action::Back, "Previous", 394, y + 2, 96, first != begin)
              || !Text(panel, fmt::format("{} / {}", review_page_ + 1, (total + count - 1) / count), 492, y, 92, 40, 16,
                       Align::Center)
              || !Add(panel, Action::Next, "Next", 586, y + 2, 78, end < limit)))
        return false;
    }
    return ShowBody();
  }

  static bool Basic(const review::Item* item)
  { return !item || item->pending_check || item->LocalOnly() || (item->Individual() && !item->variant); }

  static bool Wide(const review::Item* item)
  { return !Basic(item) || (item && item->renamed_exchange); }

  bool DrawItem(unity::RectTransform* rect, const review::Item* item, size_t matches, float w, float h)
  {
    if (item && item->pending_check)
      return OfferHeading(rect, *item, fmt::format("×{} · {}", item->quantity, ReviewName(*item)), w, 14)
             && Text(rect, "Saved on this PC. The store hasn’t confirmed this offer yet.", 14, 28, w - 28, h - 30, 17,
                     Align::Left, kDialogTextColor, true);
    if (Basic(item))
      return ChoiceRow(rect, item, matches, w, h);
    if (item->guidance.empty())
      return ComparisonRow(rect, *item);
    return Text(rect, item->warning, 12, 34, 630, 30, 19, Align::Left, kDialogWarningColor)
           && OfferHeading(rect, *item, ReviewName(*item), w, 12)
           && Text(rect, item->guidance, 12, 83, 494, 44, 18, Align::Left)
           && Add(rect, item->forget_only ? Action::Remove : Action::Later, item->forget_only ? "Forget" : "Later", 522,
                  86, 120, true, item->id);
  }

  bool DrawOffer(unity::RectTransform* parent)
  {
    if (report_.review_items.size() != 1) {
      const bool checking = report_.status == "Checking selections…";
      auto*      panel    = Prepare(parent, 0, 112, 420);
      return Header(panel, 420, "Offer review")
             && Text(panel, checking ? "Checking this offer…" : report_.status, 14, 48, 392, 54, 18, Align::Left,
                     kDialogTextColor, true)
             && ShowBody();
    }
    const auto& item  = report_.review_items.begin()->second;
    const float w     = Wide(&item) ? width : 540.f;
    const float h     = !Basic(&item) ? Layout::card : options_ == item.id ? 196.f : 120.f;
    auto*       panel = Prepare(parent, 0, Layout::header + h, w);
    auto        title = std::string(review::TileCaption(item));
    if (report_.WithoutUndo(item))
      title += " · No Undo";
    if (!Header(panel, w, title))
      return false;
    il2cpp::GcHandle row;
    auto* rect = Part(panel, row, "OfferChoice", 10, Layout::header, w - 20, h - 4, {.075f, .165f, .215f, 1});
    if (!rect || !DrawItem(rect, &item, 1, w - 20, h - 4))
      return false;
    row.Get<unity::GameObject>()->SetActive(true);
    return ShowBody();
  }

  bool DrawReview(unity::RectTransform* parent, const Layout& layout, Action action)
  {
    const auto& items = report_.review_items;
    const auto matches = Matches();
    // Only group multiple verified, unchanged offers. Keep every discrepancy on the same list.
    const bool                       group = matches.size() > 1;
    std::vector<const review::Item*> rows;
    if (group && !details_)
      rows.push_back(nullptr);
    for (const auto& [id, item] : items)
      if (details_ ? matches.contains(id) : !group || !matches.contains(id))
        rows.push_back(&item);
    const size_t pages = std::max<size_t>(1, (rows.size() + layout.rows - 1) / layout.rows);
    review_page_       = action == Action::Next ? (review_page_ + 1) % pages : std::min(review_page_, pages - 1);
    const size_t begin = review_page_ * layout.rows, end = std::min(rows.size(), begin + layout.rows);
    const bool   wide    = std::any_of(rows.begin() + begin, rows.begin() + end, Wide);
    const float  w       = wide ? width : 540;
    const size_t waiting = deferred_.size();
    const float  footer  = Layout::footer;
    const float  budget  = layout.rows * Layout::card;
    // Leave room for a store heading and a two-line explanation.
    auto height = [&](const review::Item* item) {
      if (item && item->pending_check)
        return 80.f;
      if (!Basic(item))
        return Layout::card;
      return options_ == (item ? item->id : 0) ? 196.f : 120.f;
    };
    float used = 0;
    for (auto i = begin; i < end; ++i)
      used += height(rows[i]);
    const float trim    = std::max(0.f, used - budget);
    const float receipt = !report_.undo.empty() && used + 44 <= budget ? 44.f : 0.f;
    auto*       panel   = Prepare(parent, layout.left, Layout::header + used - trim + receipt + footer, w);
    const auto  title   = details_ ? fmt::format("{} unchanged selections", matches.size())
                                   : fmt::format("{}   ·   {} saved", report_.title, report_.saved);
    const auto  pager   = pages > 1 ? fmt::format("{} / {}   ›", review_page_ + 1, pages) : std::string{};
    if (!Header(panel, w, title, details_, false, pager))
      return false;
    float y = Layout::header;
    for (auto i = begin; i < end; ++i) {
      const auto*      item = rows[i];
      const float      step = height(item) - (options_ == (item ? item->id : 0) ? trim : 0);
      il2cpp::GcHandle part;
      auto*            rect = Part(panel, part, "ReviewChoice", 10, y, w - 20, step - 4, {.075f, .165f, .215f, 1});
      if (!rect || !DrawItem(rect, item, matches.size(), w - 20, step - 4))
        return false;
      part.Get<unity::GameObject>()->SetActive(true);
      y += step;
    }
    if (receipt) {
      if (!Text(panel, report_.undo, 14, y, w - 110, 40, 17, Align::Left, {.65f, 1, .83f, 1})
          || !Add(panel, Action::Undo, "Undo", w - 90, y, 76))
        return false;
      y += receipt;
    }
    const bool no_undo = std::any_of(rows.begin() + begin, rows.begin() + end,
                                     [&](auto* item) { return item && report_.WithoutUndo(*item); });
    const auto selected =
        no_undo ? "No Undo available"
                : fmt::format("{} in {}", report_.selected, report_.title == "Refinery" ? "Bulk Refine" : "Bulk Claim");
    const bool shortUndo = !receipt && !report_.undo.empty();
    return (shortUndo ? Add(panel, Action::Undo, "Undo", 14, y + 4, 110)
                      : Text(panel, selected, 14, y, w - 370, 44, 16, Align::Left, kDialogTextColor))
           && (!waiting
               || Add(panel, Action::ShowLater, fmt::format("{} saved for later  ›", waiting), w - 356, y + 4, 164))
           && (report_.can_copy || CanImport() ? Add(panel, Action::Backup, "Manage Backup  ›", w - 188, y + 4, 178)
                                               : Add(panel, Action::Refresh, "Check Again", w - 188, y + 4, 178))
           && ShowBody();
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

  float TitleSize() const
  { return button_width_ < 200 ? 14.f : 22.f; }

  void ShowTitle()
  {
    if (status_ == Status::Failed) {
      const bool small = button_width_ < 200;
      Caption(small ? "GUARD ERROR" : "CLAIM GUARD · ERROR", small ? 15.f : 17.f, kDialogWarningColor);
    } else if (alerts_ && status_ != Status::Checking) {
      Caption(fmt::format("CLAIM GUARD ({})", alerts_), TitleSize(), {1, .88f, .56f, 1});
    } else
      Caption("CLAIM GUARD", TitleSize(), {1, 1, 1, 1});
  }

  void Checking()
  {
    status_ = Status::Checking;
    if (expires_ == decltype(expires_){})
      ShowTitle();
  }
  void Checked()
  {
    status_ = Status::Quiet;
    if (expires_ == decltype(expires_){})
      ShowTitle();
  }
  void CheckFailed()
  {
    status_  = Status::Failed;
    expires_ = {};
    ShowTitle();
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
  // The toolbar toggle stays off during card review. Changing tabs or
  // losing the source card ends the session rather than promoting it to a list.
  bool Anchor(store_input::OfferBounds bounds)
  {
    if (anchor_ == bounds)
      return true;
    anchor_ = bounds;
    if (!Open())
      return true;
    auto* host   = host_.Get<unity::RectTransform>();
    auto* object = panel_.Get<unity::GameObject>();
    auto* panel  = unity::Alive(object) ? object->GetComponent<unity::RectTransform>() : nullptr;
    if (!panel || !unity::Alive(host))
      return false;
    auto canvas = host->rect(), r = panel->rect();
    auto pos = bounds.Place(canvas.width, canvas.height, r.width, r.height);
    if (!pos)
      return false;
    panel->SetAnchoredPosition({pos->x, -pos->y});
    return true;
  }
  void Alert(size_t count)
  {
    if (alerts_ == count)
      return;
    alerts_ = count;
    if (expires_ == decltype(expires_){})
      ShowTitle();
  }
  bool Create(unity::RectTransform* parent, il2cpp::Object* font)
  {
    const auto bounds = parent->rect();
    auto       layout = store_input::ClaimList(bounds.width, bounds.height);
    if (!layout)
      return false;
    host_         = il2cpp::GcHandle::Strong(parent);
    layout_       = layout->Relative(bounds.width);
    button_width_ = layout_.button_width;
    if (!host_
        || !CreateOpener(parent, font, "CommunityMod_ClaimList", "CLAIM GUARD", button_width_,
                         dropdown_style::wide.height, .5f, layout_.center, dropdown_style::top, TitleSize(),
                         Finish::Blue, &caption_))
      return false;
    ShowTitle();
    return true;
  }

  bool Position(const Layout& layout)
  {
    if (layout == layout_)
      return true;
    auto* root = root_.Get<unity::GameObject>();
    auto* rect = unity::Alive(root) ? root->GetComponent<unity::RectTransform>() : nullptr;
    if (!rect)
      return false;
    if (painted_ && button_width_ != layout.button_width)
      Paint(rect, DropdownArt::Face(layout.button_width));
    layout_       = layout;
    button_width_ = layout.button_width;
    rect->SetSizeDelta({button_width_, dropdown_style::wide.height});
    rect->SetAnchoredPosition({layout.center, -dropdown_style::top});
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

  void Close(bool opening_toolbar = false)
  {
    if (opening_toolbar)
      Destroy(panel_);
    else
      Collapse();
    anchor_.reset();
    body_.Reset();
    controls_.clear();
    ResetReview();
    report_  = {};
    tab_     = {};
    titles_.clear();
  }

  void Clear()
  {
    Close();
    alerts_ = 0;
    status_ = Status::Checking;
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
        if (!review_error_.empty() || !report_.error.empty()) {
          review_error_.clear();
          report_.error.clear();
          Checked();
        }
        return c.action;
      }
    }
    return Action::None;
  }

  void Set(Report report)
  {
    ResetReview();
    home_   = report.overview;
    if (!report.error.empty())
      CheckFailed();
    else if (!report.overview)
      Checking();
    report_ = std::move(report);
  }
  void SetFindings(review::Items items, int64_t target, int64_t offer, const Scope& scope, auto resolve)
  {
    review::PrepareRows(items, report_.can_choose, anchor_ ? review::Items{} : std::move(report_.pending_items));
    if (anchor_) {
      auto* item = review::OfferFor(items, target, offer);
      if (!item) {
        report_.status = target ? "This offer changed. Check the highlighted card again."
                                : "More than one saved choice matches. Review them in Claim Guard.";
        return;
      }
      single_ = true;
      report_.review_items.insert(items.extract(target));
      return;
    }
    if (report_.batch_history)
      review::AddUnavailable(items, *report_.batch_history, report_.absent, scope.client, report_.away_notes);
    std::map<std::string, size_t> tabs;
    for (const auto& [_, item] : items)
      ++tabs[review::TabKey(item.Target())];
    titles_ = tabs.empty() ? TabTitles{} : resolve(tabs);
    review::MarkNamesakes(items);
    review::DeferUnavailable(items, deferred_, report_.parked);
    if (!items.empty() || !deferred_.empty())
      home_ = false;
    single_              = items.size() == 1;
    report_.review_items = std::move(items);
  }
  const std::optional<History>& BatchHistory() const
  { return report_.batch_history; }
  const Ids& Absent() const
  { return report_.absent; }
  const Ids& Unlisted() const
  { return report_.unlisted; }
  bool BackupOnly() const
  { return report_.backup_only; }
  bool CanImport() const
  {
    if (report_.backup_only)
      return true;
    if (!report_.batch_history || (report_.list == ListState::Review && !report_.only_absent))
      return false;
    auto quiet = [](const auto& p) { return p.second.unavailable; };
    return std::ranges::all_of(report_.review_items, quiet) && std::ranges::all_of(deferred_, quiet);
  }
  void NoticeSaved(const History& before, const History& after)
  {
    report_.undo.clear();
    if (report_.batch_history && *report_.batch_history == before)
      report_.batch_history = after;
  }
  bool Queued() const
  { return busy_ || mirror_.has_value(); }
  const std::optional<mirror::Preview>& Mirror() const
  { return mirror_; }
  void FileStatus(std::string text, bool busy = false)
  {
    busy_ = busy;
    report_.error.clear();
    message_ = std::move(text);
  }
  void PreviewMirror(mirror::Preview preview)
  {
    // A saved name helps identify an unavailable ID. It never proves compatibility.
    if (report_.batch_history && !preview.unverified.empty())
      for (auto& row : preview.rows)
        if (row.label.name.empty() && preview.unverified.contains(row.id))
          if (auto it = report_.batch_history->find(row.id); it != report_.batch_history->end())
            row.label = it->second.label;
    preview.MarkNamesakes();
    filter_      = mirror::Preview::Filter::All;
    review_page_ = 0;
    mirror_      = std::move(preview);
  }
  void ListSaved(History history)
  {
    report_.undo.clear();
    report_.list = ListState::Saved;
    report_.batch_history = std::move(history);
    report_.saved         = report_.selected;
    backup_               = false;
    FileStatus("Saved on this PC");
    Checked();
  }
  const std::optional<Snapshot>& ManualCopy() const
  { return report_.snapshot; }
  review::Draft Matches() const
  {
    review::Draft matches;
    if (report_.batch_history && report_.can_choose && report_.review_items.size() > 1)
      review::SelectVerified(matches, report_.review_items);
    return matches;
  }
  const review::Items& ItemsToReview() const
  { return report_.review_items; }
  bool GroupChoice() const
  { return !anchor_ && !notice_id_ && !details_ && report_.can_choose && report_.batch_history.has_value(); }
  review::Items AllNotices() const
  {
    auto result = report_.review_items;
    result.insert(deferred_.begin(), deferred_.end());
    return result;
  }
  const review::Item* Choice() const
  {
    auto it = report_.review_items.find(notice_id_);
    return report_.can_choose && it != report_.review_items.end() && (it->second.Individual() || it->second.LocalOnly())
               ? &it->second
               : nullptr;
  }
  const review::Item* Notice(bool removing = false) const
  {
    const auto& items = report_.review_items;
    auto        it    = items.find(notice_id_);
    if (removing && report_.can_review && it != items.end() && it->second.forget_only)
      return &it->second;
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
    details_ = false;
    removing_.reset();
    if (items.empty() && deferred_.empty())
      home_ = true;
  }
  void Error(std::string text, Action retry = Action::Refresh)
  {
    retry_    = retry;
    retry_id_ = notice_id_;
    CheckFailed();
    if (!mirror_ && (home_ || report_.review_items.empty()))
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
    if (action == Action::Options)
      options_ = options_ == notice_id_ ? std::nullopt : std::optional{notice_id_};
    else if (action != Action::None)
      options_.reset();
    if (action == Action::AskRemove)
      removing_ = notice_id_;
    else if (action != Action::None)
      removing_.reset();
    if (anchor_) {
      if (!report_.error.empty() || !review_error_.empty())
        return Failure(parent, !report_.error.empty() ? report_.error : review_error_);
      return DrawOffer(parent);
    }
    if (action == Action::Backup)
      backup_ = true;
    if (action == Action::Summary || action == Action::Home) {
      home_    = report_.overview && report_.review_items.empty() && deferred_.empty();
      details_ = backup_ = false;
      review_page_ = 0;
      mirror_.reset();
      message_.clear();
    }
    if (action == Action::Details) {
      details_ = true;
      review_page_ = 0;
    }
    if (action == Action::ShowLater) {
      report_.review_items.merge(deferred_);
      details_ = home_ = false;
      review_page_     = 0;
    }
    if (!report_.error.empty())
      return Failure(parent, report_.error);
    if (!mirror_ && !review_error_.empty())
      return Failure(parent, review_error_);
    if (mirror_)
      return DrawComparison(parent, action);
    if (home_ || backup_)
      return DrawHome(parent, layout_);
    if (!report_.review_items.empty() || !deferred_.empty())
      return DrawReview(parent, layout_, action);
    if (report_.preview) {
      auto* panel = Prepare(parent, layout_.left, 116, 396);
      return Header(panel, 396, report_.preview->title)
             && Text(panel, report_.preview->detail, 14, 48, 368, 60, 18, Align::Left, kDialogTextColor, true)
             && ShowBody();
    }
    auto*      panel    = Prepare(parent, layout_.left, 106, 396);
    const bool checking = report_.status == "Checking selections…";
    return Header(panel, 396, "Claim Guard")
           && Text(panel, checking ? "Checking selections…" : "Waiting for the store…", 14, 52, 232, 36, 18,
                   Align::Left, kDialogTextColor)
           && (checking || Add(panel, Action::Refresh, "Try Again", 250, 52, 132)) && ShowBody();
  }
};
} // namespace bulk_copy

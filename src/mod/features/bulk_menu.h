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
  size_t                         waiting_for_offer{};
  bool                           can_review{};
  bool                           batch_allowed{};
  std::string                    error;
  bool                           can_choose{};
  std::optional<History>         batch_history;
  bool                           overview{};
  size_t                         selected{}, saved{};
  std::string                    waiting_name;
  bool                           cleared{}, postponed{};
  ListState                      list{ListState::Empty};
  std::optional<Snapshot>        snapshot;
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
  RestoreMatches,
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
  bool                                  backup_{}, details_{}, removing_{};
  Action                                retry_{Action::Refresh};
  int64_t                               retry_id_{};
  enum class Status { Checking, Quiet, Verified, Failed };
  Status                                status_{Status::Checking};
  review::Items                         deferred_, hidden_;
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
  il2cpp::GcHandle                      caption_, verified_mark_;
  float                                 button_width_{};
  std::chrono::steady_clock::time_point expires_{};
  using Layout                 = store_input::ClaimLayout;
  static constexpr float width = Layout::panel_width;

  bool Add(unity::RectTransform* panel, Action action, std::string_view caption, float x, float y, float w,
           bool enabled = true, int64_t id = 0, bool queued = false)
  {
    il2cpp::GcHandle part;
    const bool       link      = action == Action::Close || action == Action::Backup || action == Action::AskRemove
                                 || action == Action::Summary || action == Action::Next;
    const bool       secondary = action == Action::Forever || action == Action::Details || action == Action::NotNow
                                 || action == Action::CancelRemove;
    auto             color     = !enabled    ? unity::Color{.12f, .19f, .23f, 1}
                                 : queued    ? unity::Color{.05f, .39f, .29f, 1}
                                 : link      ? unity::Color{.045f, .105f, .14f, .04f}
                                 : secondary ? unity::Color{.10f, .23f, .31f, 1}
                                             : blue;
    auto*            rect      = Part(panel, part, "Action", x, y, w, 36, color);
    if (!rect
        || !Text(rect, caption, 0, 0, w, 36, action == Action::Close ? 26 : 18, Align::Center,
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
      auto* panel =
          Part(host, panel_, "CommunityMod_BulkClaims", left, layout_.top, w, height, {.045f, .105f, .14f, 1});
      root         = panel_.Get<unity::GameObject>();
      auto* layout = panel ? root->AddComponent<unity::LayoutElement>() : nullptr;
      if (!layout || !layout->ExcludeFromLayout())
        return nullptr;
    }
    auto* panel = unity::Alive(root) ? root->GetComponent<unity::RectTransform>() : nullptr;
    if (!panel)
      return nullptr;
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
    hidden_.clear();
    boxes_.clear();
    remember_.clear();
    review_error_.clear();
    backup_ = details_ = removing_ = false;
    retry_                         = Action::Refresh;
    retry_id_                      = 0;
    mirror_.reset();
    home_ = busy_ = false;
    message_.clear();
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
    if (NameKey(std::string(category)) == tab_.category && !tab_.title.empty())
      return tab_.title;
    if (category == "factions #2113010081")
      return "Augment";
    return CategoryTitle(std::string(category));
  }

  // The store font doesn't always include a checkmark. Draw one without adding a click target.
  static bool CreateCheck(unity::RectTransform* parent, il2cpp::GcHandle& mark, float anchor, unity::Vector2 offset)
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
    rect->Place({anchor, .5f}, {anchor, .5f}, {.5f, .5f}, {18, 16}, offset);
    return true;
  }

  bool Header(unity::RectTransform* panel, float w, std::string_view title, bool back = false, bool verified = false)
  {
    il2cpp::GcHandle band, mark;
    auto*            strip = panel ? Part(panel, band, "Title", 0, 0, w, 46, {.095f, .225f, .29f, 1}) : nullptr;
    if (!strip)
      return false;
    const bool show = verified && CreateCheck(strip, mark, 0, {22, 0});
    if (show)
      mark.Get<unity::GameObject>()->SetActive(true);
    band.Get<unity::GameObject>()->SetActive(true);
    const float inset = show ? 24.f : 0.f;
    return Text(panel, title, 14 + inset, 6, w - (back ? 150 : 70) - inset, 36, 21, Align::Left)
           && (!back || Add(panel, Action::Summary, "Back", w - 130, 6, 76))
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

  bool ChoiceRow(unity::RectTransform* parent, const review::Item& item, bool back, size_t count)
  {
    const bool  compact = layout_.rows == 1;
    const float w       = compact ? width : 436;
    const bool  changed = item.level || item.changed_offer || item.replacement || !item.warning.empty();
    auto*       panel   = Prepare(parent, layout_.left, compact ? 240 : 368, w);
    const auto  title   = changed ? "This offer has changed" : "A saved selection is missing";
    if (!Header(panel, w, title, back))
      return false;
    const auto name = item.level ? std::string(review::ParseLevel(item.label.name).name) : item.Target().name;
    if (!Text(panel, fmt::format("{}  ×{}", name, item.quantity), 14, 45, w - 28, 33, 20, Align::Left, edge)
        || !Text(panel, Category(item.Target().category), 14, 76, w - (count > 1 ? 156 : 28), 24, 17, Align::Left,
                 kDialogTextColor)
        || (count > 1 && !removing_
            && !Add(panel, Action::Next, fmt::format("{} / {}   ›", review_page_ + 1, count), w - 142, 64, 128)))
      return false;
    std::string detail = item.warning;
    std::string price  = item.price;
    int64_t     icon{};
    if (item.level) {
      const auto& change = *item.level;
      icon               = change.resource;
      const auto kind    = change.research_max ? "Research" : "Tier";
      price  = fmt::format("{} {}    {}    →    {} {}    {}", kind, change.from, review::Amount(change.previous), kind,
                           change.to, review::Amount(change.current));
      detail = change.returns;
    } else {
      const auto quote = review::Quote(item.terms, item.quantity);
      if (quote.is_array() && quote.empty())
        price = "No cost";
      else if (quote.is_array() && quote.size() == 1) {
        auto& line = quote.front();
        if (line.value("type", "") == "resource")
          Number(line.value("id", ""), icon);
        price =
            fmt::format("Cost now   {}  {}", review::Amount(line.at("amount64").get<int64_t>()), review::Unit(line));
        const auto& cost = item.delta.cost;
        if (cost.icon && cost.icon == icon && cost.previous != cost.current)
          price = fmt::format("{}    {}  →  {}", cost.label, cost.previous, cost.current);
      }
      if (detail.empty())
        detail = item.same_terms ? "Same price and rewards" : "Check the offer in the store.";
    }
    if (removing_)
      return Text(panel, "Remove this selection from your saved list?", 14, 101, w - 28, 62, 19, Align::Left,
                  kDialogWarningColor, true)
             && Add(panel, Action::Leave, "Remove Selection", 14, 177, 218, true, item.id)
             && Add(panel, Action::CancelRemove, "Cancel", 240, 177, w - 254) && ShowBody();
    if (item.level && !compact) {
      const auto& level = *item.level;
      auto        kind  = level.research_max ? "Research" : "Tier";
      Icon(panel, icon, 135);
      if (!Text(panel, fmt::format("Old cost · {} {}", kind, level.from), 30, 103, 176, 28, 17, Align::Center,
                kDialogTextColor)
          || !Text(panel, fmt::format("New cost · {} {}", kind, level.to), 230, 103, 186, 28, 17, Align::Center,
                   kDialogTextColor)
          || !Text(panel, review::Amount(level.previous), 42, 131, 152, 36, 25, Align::Center)
          || !Text(panel, "→", 199, 131, 38, 36, 22, Align::Center, kDialogTextColor)
          || !Text(panel, review::Amount(level.current), 237, 131, 174, 36, 25, Align::Center, kDialogWarningColor))
        return false;
    } else {
      if (icon)
        Icon(panel, icon, 106);
      const float x = icon ? 48 : 14;
      if (!Text(panel, price, x, 101, w - x - 14, compact ? 36 : 60, 19, Align::Left,
                changed ? kDialogWarningColor : edge, true))
        return false;
    }
    const float y = compact ? 189 : 216;
    if (!Text(panel, detail, 14, y - 50, w - 28, 46, 17, Align::Left, kDialogTextColor, true))
      return false;
    if (!report_.can_choose)
      return Text(panel, "Waiting for the store…", 14, y, w - 28, 36, 18, Align::Left) && ShowBody();
    const float button = compact ? 210 : w - 28;
    return Add(panel, Action::Price, changed ? "Keep at This Price" : "Keep Selection", 14, y, button, true, item.id)
           && Add(panel, Action::Forever, "Always Keep", compact ? 232 : 14, compact ? y : y + 48, button, true,
                  item.id)
           && Add(panel, Action::AskRemove, "Remove Selection", compact ? 450 : 14, compact ? y : y + 96, button, true,
                  item.id)
           && ShowBody();
  }

  bool ShowBody()
  {
    body_.Get<unity::GameObject>()->SetActive(true);
    panel_.Get<unity::GameObject>()->SetActive(true);
    PointUp(true);
    return true;
  }

  bool DrawHome(unity::RectTransform* parent, const Layout& layout)
  {
    constexpr float w    = 396;
    const bool      safe = report_.batch_history && report_.list != ListState::Review && !report_.waiting_for_offer
                           && report_.review_items.empty() && hidden_.empty() && deferred_.empty();
    const bool      save = safe && report_.can_copy;
    if (backup_) {
      auto* panel = Prepare(parent, layout.left, 216, w);
      if (!Header(panel, w, "Manage Backup", true))
        return false;
      auto info = !message_.empty()
                      ? message_
                      : fmt::format("{} selection{} saved on this PC", report_.saved, report_.saved == 1 ? "" : "s");
      if (!Text(panel, info, 14, 46, w - 28, 43, 18, Align::Left, edge, true))
        return false;
      if (!busy_
          && (!Add(panel, Action::Export, "Export", 14, 94, 180, save)
              || !Add(panel, Action::Import, "Import", 202, 94, 180, safe)
              || !Add(panel, Action::SaveList, report_.saved ? "Replace Saved Selections" : "Keep My Selections", 14,
                      142, w - 28, save)))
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
             && Add(panel, Action::Backup, "Manage Backup  ›", 192, 163, 190) && ShowBody();
    }
    const bool  healthy = safe && report_.list == ListState::Saved;
    const auto  waiting = report_.waiting_for_offer;
    std::string title   = report_.cleared ? "No selections saved" : "No selections saved yet";
    std::string detail  = report_.cleared ? "" : "Choose your claims in the game to get started.";
    if (report_.postponed && save && !healthy) {
      title  = "Save your selections";
      detail = "Choose Manage Backup to save your current list.";
    } else if (healthy) {
      title  = fmt::format("{} selection{} saved", report_.selected, report_.selected == 1 ? "" : "s");
      detail = "Your saved selections match the game.";
    } else if (waiting) {
      title  = waiting == 1 && !report_.waiting_name.empty()
                   ? report_.waiting_name
                   : fmt::format("{} unavailable offer{}", waiting, waiting == 1 ? "" : "s");
      detail = waiting == 1 ? "This offer is unavailable. Kept for later." : "These offers are saved for later.";
    } else if (!safe) {
      title  = "Check your selections";
      detail = "Check your choices in the game and confirm any changes.";
    }
    auto* panel = Prepare(parent, layout.left, 159, w);
    return Header(panel, w, title, false, healthy)
           && (detail.empty()
               || Text(panel, detail, 14, 44, w - 28, 56, 18, Align::Left, healthy ? edge : kDialogTextColor, true))
           && (healthy && !message_.empty() ? Text(panel, message_, 14, 110, 174, 36, 16, Align::Left, kDialogTextColor)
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
    const auto outcome        = DescribeImport(changes);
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
      const auto& row  = rows[i];
      float       line = top + float(i - first) * step;
      auto        detail = Category(row.label.category);
      if (row.namesake)
        detail = fmt::format("Offer {}   ·   {}", row.id, detail);
      if (!Text(panel, row.label.name, 12, line, 412, 33, 19, Align::Left)
          || !Text(panel, detail, 12, line + 33, 412, 27, 16, Align::Left, kDialogTextColor)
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
      if (!Add(panel, Action::KeepList, "Cancel", 10, y + 2, 152)
          || !Add(panel, Action::ReviewChanges, "Replace Saved List", 170, y + 2, 214))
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

  bool DrawReview(unity::RectTransform* parent, const Layout& layout, Action action)
  {
    const auto& items = report_.review_items;
    const auto matches = Matches();
    std::vector<const review::Item*> order;
    bool                             allMissing = true;
    for (const auto& [id, item] : items) {
      allMissing &= item.Individual();
      if (!matches.contains(id))
        order.push_back(&item);
    }
    const auto waiting = hidden_.empty() ? report_.waiting_for_offer : 0;
    const bool summary = items.size() + waiting > 1;
    if (summary && (!details_ || order.empty())) {
      constexpr float w     = 488;
      const auto      total = items.size() + waiting;
      auto            title = allMissing ? fmt::format("{} saved selections are missing", total)
                                         : fmt::format("{} selections to review", items.size());
      const float     step  = layout.rows == 1 ? 62 : 72;
      const auto      rows  = !matches.empty() + !order.empty() + (waiting != 0);
      auto*           panel = Prepare(parent, layout.left, 56 + rows * step, w);
      if (!Header(panel, w, title))
        return false;
      float y     = 46;
      auto  group = [&](size_t n, const char* label, const char* detail, Action key, const char* verb) {
        if (!n)
          return true;
        auto       line = fmt::format("{} {} offer{}", n, label, n == 1 ? "" : "s");
        const bool ok   = Text(panel, line, 14, y, 303, 29, 20, Align::Left)
                          && Text(panel, detail, 14, y + 29, 303, 27, 17, Align::Left, kDialogTextColor)
                          && (key == Action::None || Add(panel, key, fmt::format("{} {}", verb, n), 321, y + 10, 153));
        y += step;
        return ok;
      };
      const bool changed = std::ranges::all_of(
          order, [](const auto* i) { return i->level || i->replacement || i->changed_offer || !i->warning.empty(); });
      return group(matches.size(), "unchanged", "Ready to add back", Action::RestoreMatches, "Keep")
             && group(order.size(), changed ? "changed" : "other", "Review each offer", Action::Details, "Review")
             && group(waiting, "unavailable", "Kept for later", Action::None, "") && ShowBody();
    }
    if (order.empty())
      return false;
    if (action == Action::Next)
      review_page_ = (review_page_ + 1) % order.size();
    review_page_     = std::min(review_page_, order.size() - 1);
    const auto& item = *order[review_page_];
    if (item.Individual())
      return ChoiceRow(parent, item, summary, order.size());
    auto* panel = Prepare(parent, layout.left, 202);
    if (!Header(panel, width, "Check this offer", summary)
        || (order.size() > 1
            && !Add(panel, Action::Next, fmt::format("{} / {}   ›", review_page_ + 1, order.size()), 404, 6, 132)))
      return false;
    il2cpp::GcHandle part;
    auto*            rect = Part(panel, part, "ReviewChoice", 10, 50, width - 20, 142, {.085f, .17f, .22f, 1});
    if (!rect)
      return false;
    if (!item.guidance.empty()) {
      const auto title = item.label.name.empty() ? fmt::format("Offer {}", item.id) : item.label.name;
      if (!Text(rect, title, 12, 2, 478, 30, 20, Align::Left)
          || !Text(rect, Category(item.Target().category), 494, 2, 148, 30, 17, Align::Right, edge)
          || !Text(rect, item.warning, 12, 34, 630, 30, 19, Align::Left, kDialogWarningColor)
          || !Text(rect, item.guidance, 12, 83, 494, 44, 18, Align::Left)
          || !Add(rect, item.interrupted ? Action::Remove : Action::Later, item.interrupted ? "Forget" : "Later", 522,
                  86, 120, true, item.id))
        return false;
    } else if (!ComparisonRow(rect, item))
      return false;
    part.Get<unity::GameObject>()->SetActive(true);
    return ShowBody();
  }
  std::string review_error_;

public:
  bool Caption(std::string_view text, float size, unity::Color color, bool verified = false)
  {
    auto* label = caption_.Get<unity::TMP_Text>();
    if (!unity::Alive(label))
      return false;
    if (auto* mark = verified_mark_.Get<unity::GameObject>(); unity::Alive(mark))
      mark->SetActive(verified);
    label->SetFontSize(size);
    label->SetColor(color);
    label->SetText(text);
    return true;
  }

  void ShowTitle()
  {
    const bool small = button_width_ < 200;
    if (status_ == Status::Failed)
      Caption(small ? "GUARD ERROR" : "CLAIM GUARD · ERROR", small ? 15.f : 17.f, kDialogWarningColor);
    else if (status_ == Status::Checking)
      Caption(small ? "CHECKING…" : "CLAIM GUARD · CHECKING", small ? 16.f : 15.f, {1, 1, 1, 1});
    else if (alerts_) {
      const auto title = small          ? fmt::format("{} TO REVIEW", alerts_)
                         : alerts_ == 1 ? "CLAIM GUARD · REVIEW"
                                        : fmt::format("CLAIM GUARD · {} TO REVIEW", alerts_);
      Caption(title, small ? 15.f : alerts_ < 10 ? 16.f : 14.f, {1, .88f, .56f, 1});
    } else if (status_ == Status::Verified)
      Caption("CLAIM GUARD", small ? 14.f : 22.f, {.78f, 1, .89f, 1}, true);
    else
      Caption("CLAIM GUARD", small ? 18.f : 23.f, {1, 1, 1, 1});
  }

  void Checking()
  {
    status_ = Status::Checking;
    if (expires_ == decltype(expires_){})
      ShowTitle();
  }
  void Checked(bool verified, bool failed = false)
  {
    status_ = failed ? Status::Failed : verified ? Status::Verified : Status::Quiet;
    if (failed)
      expires_ = {};
    if (expires_ == decltype(expires_){})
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
  void Expand()
  {
    if (Exists())
      opener_.Get<unity::Toggle>()->SetIsOn(true);
  }
  void Alert(size_t count)
  {
    if (alerts_ == count)
      return;
    alerts_ = count;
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
    if (!host_
        || !CreateOpener(parent, font, "CommunityMod_ClaimList", "CLAIM GUARD", button_width_, art ? 56.f : 48.f, .5f,
                         layout_.center, art ? 3.f : 8.f, button_width_ < 200 ? 20.f : 24.f, art, &caption_))
      return false;
    if (auto* rect = root_.Get<unity::GameObject>()->GetComponent<unity::RectTransform>())
      CreateCheck(rect, verified_mark_, .1f, {0, 2});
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
    status_ = Status::Checking;
    verified_mark_.Reset();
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
          Checked(false);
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
      Checked(false, true);
    else if (!report.overview)
      Checking();
    report_ = std::move(report);
  }
  void SetFindings(review::Items items, int64_t target, int64_t offer)
  {
    std::erase_if(
        items, [&](const auto& row) { return !review::Indicators::Show(row.first, row.second, report_.can_choose); });
    if (target || !items.empty())
      home_ = false;
    if (target && !review::FocusOffer(items, hidden_, target, offer)) {
      Error("This offer changed. Check it again.");
      return;
    }
    single_              = items.size() == 1;
    report_.review_items = std::move(items);
  }
  const std::optional<History>& BatchHistory() const
  { return report_.batch_history; }
  void NoticeSaved(const History& before, const History& after)
  {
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
    preview.MarkNamesakes();
    filter_      = mirror::Preview::Filter::All;
    review_page_ = 0;
    mirror_      = std::move(preview);
  }
  void ListSaved(History history)
  {
    report_.list = ListState::Saved;
    report_.batch_history = std::move(history);
    report_.saved         = report_.selected;
    backup_               = false;
    FileStatus("Saved on this PC");
    Checked(true);
  }
  const std::optional<Snapshot>& ManualCopy() const
  { return report_.snapshot; }
  review::Draft Matches() const
  {
    review::Draft matches;
    if (report_.batch_history && report_.can_choose && (!single_ || (hidden_.empty() && report_.waiting_for_offer)))
      review::SelectVerified(matches, report_.review_items);
    return matches;
  }
  const review::Items& ItemsToReview() const
  { return report_.review_items; }
  review::Items AllNotices() const
  {
    auto result = report_.review_items;
    result.insert(deferred_.begin(), deferred_.end());
    result.insert(hidden_.begin(), hidden_.end());
    return result;
  }
  const review::Item* Choice() const
  {
    auto it = report_.review_items.find(notice_id_);
    return report_.can_choose && it != report_.review_items.end() && it->second.Individual() ? &it->second : nullptr;
  }
  const review::Item* Notice(bool removing = false) const
  {
    const auto& items = report_.review_items;
    auto        it    = items.find(notice_id_);
    if (removing && report_.can_review && it != items.end() && it->second.interrupted)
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
    details_ = removing_ = false;
    if (items.empty())
      home_ = true;
  }
  void Error(std::string text, Action retry = Action::Refresh)
  {
    retry_    = retry;
    retry_id_ = notice_id_;
    Checked(false, true);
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
    if (action == Action::Backup)
      backup_ = true;
    if (action == Action::Summary || action == Action::Home) {
      if (!hidden_.empty()) {
        report_.review_items.merge(hidden_);
        single_ = report_.review_items.size() == 1;
      }
      home_    = report_.review_items.empty();
      details_ = removing_ = backup_ = false;
      review_page_ = 0;
      mirror_.reset();
      message_.clear();
    }
    if (action == Action::Details)
      details_ = true;
    if (action == Action::AskRemove || action == Action::CancelRemove)
      removing_ = action == Action::AskRemove;
    if (!report_.error.empty())
      return Failure(parent, report_.error);
    if (!mirror_ && !review_error_.empty())
      return Failure(parent, review_error_);
    if (mirror_)
      return DrawComparison(parent, action);
    if (home_)
      return DrawHome(parent, layout_);
    if (!report_.review_items.empty())
      return DrawReview(parent, layout_, action);
    auto*      panel    = Prepare(parent, layout_.left, 106, 396);
    const bool checking = report_.status == "Checking selections…";
    return Header(panel, 396, "Claim Guard")
           && Text(panel, checking ? "Checking selections…" : "Waiting for the store…", 14, 52, 232, 36, 18,
                   Align::Left, kDialogTextColor)
           && (checking || Add(panel, Action::Refresh, "Try Again", 250, 52, 132)) && ShowBody();
  }
};
} // namespace bulk_copy

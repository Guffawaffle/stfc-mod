#pragma once

#include "features/event_follow.h"
#include "features/event_tracker_background.h"
#include "features/event_tracker_fold.h"
#include "features/event_tracker_style.h"
#include "features/navigation_hud.h"
#include "game/navigation.h"

#include <il2cpp/il2cpp.h>
#include <spdlog/fmt/fmt.h>
#include <spdlog/spdlog.h>
#include <unity/input.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace mod_settings
{
struct TrackerAppearance;
}

namespace event_tracker
{
using Row = event_follow::HudRow;
using event_follow::RowAction;

struct RowClick {
  const Row* row    = nullptr;
  RowAction  action = RowAction::None;
};

constexpr unity::Color TrackerRgb(uint32_t value, float alpha = 1)
{ return {(value >> 16) / 255.f, ((value >> 8) & 255) / 255.f, (value & 255) / 255.f, alpha}; }

struct Palette {
  unity::Color background, border, divider, badge, next, footer;
  unity::Color description, solo, alliance, other, count, progress, ready, urgent;
};

constexpr Palette Colors(EventTrackerSkin skin, EventTrackerStyle style)
{
  const bool detailed = style == EventTrackerStyle::kDetailed;
  if (skin == EventTrackerSkin::kPicard || (skin == EventTrackerSkin::kGreen && style == EventTrackerStyle::kPhD)) {
    const auto frame = PhDColors(skin);
    const auto light = TrackerRgb(frame.edge);
    return {.background  = TrackerRgb(frame.background.front(), .92f),
            .border      = TrackerRgb(frame.bar),
            .divider     = TrackerRgb(frame.edge, .26f),
            .badge       = TrackerRgb(frame.tab_edge),
            .next        = TrackerRgb(frame.panel),
            .footer      = light,
            .description = light,
            .solo        = light,
            .alliance    = TrackerRgb(0xcbb8ff),
            .other       = TrackerRgb(0xc5d1c8),
            .count       = TrackerRgb(0xeef3ef),
            .progress    = TrackerRgb(0xc5d1c8),
            .ready       = TrackerRgb(0x5fe08a),
            .urgent      = TrackerRgb(frame.accent)};
  }
  if (skin == EventTrackerSkin::kGreen) {
    // Green palette. Keep bright green for deadlines and ready rewards, amber for passes and urgency.
    constexpr unity::Color green{0.094f, 0.961f, 0.384f, 1}, text{0.933f, 0.953f, 0.937f, 1};
    constexpr unity::Color sage{0.576f, 0.737f, 0.627f, 1}, amber{1, 0.761f, 0.4f, 1};
    if (style == EventTrackerStyle::kPhDClassic)
      return {.background  = {0.055f, 0.094f, 0.071f, .92f},
              .border      = {0.27f, 0.627f, .388f, 1},
              .divider     = TrackerRgb(0x93bc9f, .26f),
              .badge       = {.122f, .153f, .133f, 1},
              .next        = {.224f, .294f, .184f, 1},
              .footer      = sage,
              .description = sage,
              .solo        = sage,
              .alliance    = sage,
              .other       = sage,
              .count       = text,
              .progress    = {.773f, .82f, .784f, 1},
              .ready       = TrackerRgb(0x5fe08a),
              .urgent      = amber};
    return {.background  = {0.055f, 0.094f, 0.071f, 0.96f},
            .border      = {0.275f, 0.459f, 0.337f, 1},
            .divider     = {0.275f, 0.459f, 0.337f, 0.49f},
            .badge       = {0.020f, 0.043f, 0.024f, 0.9f},
            .next        = {0.094f, 0.302f, 0.169f, 1},
            .footer      = green,
            .description = sage,
            .solo        = sage,
            .alliance    = {0.616f, 0.898f, 0.706f, 1},
            .other       = sage,
            .count       = text,
            .progress    = {0.773f, 0.82f, 0.784f, 1},
            .ready       = {0.447f, 1, 0.624f, 1},
            .urgent      = amber};
  }
  if (skin == EventTrackerSkin::kMjHat) {
    constexpr unity::Color copper{1, 0.59f, 0.24f, 1}, violet{0.78f, 0.63f, 1, 1}, bone{0.98f, 0.93f, 0.88f, 1};
    return {.background  = {0.10f, 0.05f, 0.15f, 0.96f},
            .border      = {0.47f, 0.24f, 0.62f, 0.69f},
            .divider     = {0.72f, 0.45f, 0.88f, 0.53f},
            .badge       = {0.03f, 0.02f, 0.08f, 0.80f},
            .next        = {0.36f, 0.19f, 0.50f, 1},
            .footer      = violet,
            .description = violet,
            .solo        = copper,
            .alliance    = {0.88f, 0.73f, 1, 1},
            .other       = violet,
            .count       = detailed ? copper : bone,
            .progress    = bone,
            .ready       = {0.71f, 1, 0.38f, 1},
            .urgent      = copper};
  }
  constexpr unity::Color cool{0.76f, 0.87f, 0.93f, 1}, amber{1, 0.81f, 0.46f, 1};
  return {.background = detailed ? unity::Color{0.07f, 0.21f, 0.27f, 0.96f}
                                 : unity::Color{0.03f, 0.09f, 0.14f, style == EventTrackerStyle::kSlim ? 0.85f : 0.92f},
          .border     = {0.48f, 0.71f, 0.83f, 0.53f},
          .divider    = {0.48f, 0.72f, 0.83f, 0.36f},
          .badge      = {0.02f, 0.07f, 0.11f, 0.80f},
          .next       = {0.10f, 0.38f, 0.55f, 1},
          .footer     = {0.96f, 0.99f, 1, 1},
          .description = cool,
          .solo        = {0.49f, 0.87f, 1, 1},
          .alliance    = amber,
          .other       = {0.82f, 0.72f, 1, 1},
          .count       = {0.96f, 0.99f, 1, 1},
          .progress    = cool,
          .ready       = {0.55f, 1, 0.72f, 1},
          .urgent      = amber};
}

struct GroupColors {
  unity::Color ink, rim, fill;
};

constexpr GroupColors GroupLabelColors(EventTrackerSkin skin, const Palette& palette, std::string_view type,
                                       EventTrackerStyle style = EventTrackerStyle::kCompact)
{
  const bool card     = IsPhD(style);
  const bool solo     = type == "SMS" || type == "TICKET" || type == "SLB" || type == "XSLB";
  const bool alliance = type == "AMS" || type == "ALB" || type == "XALB";
  if (skin == EventTrackerSkin::kGreen || (card && skin == EventTrackerSkin::kPicard)) {
    // Green event colors. Use lighter ink than the swatch outline for plain text and stripes.
    constexpr auto rgb = [](uint32_t value) { return TrackerRgb(value); };
    if (card) {
      const auto flag = FlagColors(type, style);
      return {rgb(flag.bright), rgb(flag.deep), rgb(flag.tint)};
    }
    if (type == "SLB" || type == "XSLB")
      return {rgb(0x5CE5D4), rgb(0x2BBCA7), rgb(0x0B3841)};
    if (solo)
      return {rgb(0x71D6FF), rgb(0x319FCF), rgb(0x1E5A6E)};
    if (alliance)
      return {rgb(0xC4ACFF), rgb(0x886AD9), rgb(0x412E74)};
    if (type == "BP" || type == "PASS")
      return {rgb(0xD3DFD7), rgb(0x6B7A71), rgb(0x303C35)};
    return {rgb(0x9AE1AF), rgb(0x579869), rgb(0x234532)};
  }
  const auto ink = solo ? palette.solo : alliance ? palette.alliance : palette.other;
  const auto mix = [ink, bg = palette.background](float weight) {
    return unity::Color{std::lerp(bg.r, ink.r, weight), std::lerp(bg.g, ink.g, weight), std::lerp(bg.b, ink.b, weight),
                        1};
  };
  return {ink, mix(0.67f), mix(0.30f)};
}

// The frame owner supplies current rows. The live panel borrows the drawer's geometry only.
class Hud
{
public:
  static constexpr auto kLayoutInterval = std::chrono::milliseconds(250);

  // The preview owns its sample and controls. It never looks up the drawer or polls row gestures.
  bool Preview(unity::Transform* parent, il2cpp::Object* font, const mod_settings::TrackerAppearance& draft,
               bool advance);

private:
  static bool ReadToggle(const il2cpp::GcHandle& handle, bool& pressed)
  {
    pressed = false;
    if (!handle)
      return true;
    auto* toggle = handle.Get<unity::Toggle>();
    if (!unity::Alive(toggle))
      return false;
    const auto on = toggle->TryCall<"get_isOn", bool()>();
    if (!on)
      return false;
    pressed = on.value;
    return !pressed || toggle->TryCall<"set_isOn", void(bool)>(false);
  }

public:
  bool ReadControls(bool& pressed)
  {
    pressed = false;
    if (!root_)
      return true;
    const auto now = Clock::now();
    if (animating_)
      return PaintFold(now);
    bool fold = false;
    if (!ReadToggle(fold_.collapsed ? open_ : close_, fold))
      return false;
    if (fold) {
      CancelDetails();
      fold_.Toggle(now);
      return PaintFold(now);
    }
    return fold_.collapsed || ReadToggle(next_, pressed);
  }

  void Show(const event_follow::MapView& view, size_t limit, EventTrackerNext position, EventTrackerStyle style,
            EventTrackerSkin skin, bool artwork, int32_t opacity, bool border, EventTrackerLabels labels,
            EventTrackerStrip strip, bool rounded, bool phd_filled, CardProgress progress, bool keep_on_target,
            int32_t section, bool diagnostics)
  {
    ApplyCardDesign(style, labels, strip, rounded);
    position                        = NextPosition(style, position);
    const std::span<const Row> rows = view.rows;
    if (rows.empty())
      return Clear();
    const auto now = Clock::now();
    if (!visible_ && now < next_layout_)
      return;
    const bool crest    = skin == EventTrackerSkin::kMjHat && artwork;
    const bool filled   = style == Style::kPhD && phd_filled;
    const bool restyle  = style_ != style || skin_ != skin || crest_ != crest || filled_ != filled
                          || (IsGrouped(style) && labels_ != labels)
                          || (IsCardStyle(style) && (strip_ != strip || rounded_ != rounded)) || position_ != position;
    // Target visibility changes which bounds to use, not who owns the HUD.
    const bool refresh    = now >= owners_.refresh || section != owners_.section;
    const bool was_folded = fold_.collapsed;
    bool       advance    = false;
    if (visible_ && !ReadControls(advance))
      return Retry(now);
    const bool   folded = fold_.collapsed && !animating_;
    bool         layout = restyle || (was_folded && !fold_.collapsed) || (IsCardStyle(style) && progress_ != progress);
    const size_t selected = advance ? page_.Next(count_) : page_.selected;
    if (visible_ && !restyle && !refresh && now < next_layout_) {
      if (folded && badge_count_ == rows.size())
        return;
      if (!folded && !layout && count_ == rows.size() && selected == page_.selected && opacity == opacity_
          && limit == requested_ && timed_groups_ == view.timed_groups && border == show_border_
          && Matches(rows.subspan(page_.first, page_.count)))
        return;
    }

    const bool targeting = TargetVisible(section);
    const bool changed   = targeting != owners_.targeting;
    if (changed && diagnostics)
      spdlog::info("[EventTracker] targeting={} keep={} folded={}", targeting, keep_on_target, fold_.collapsed);
    owners_.targeting = targeting;
    if (targeting && !keep_on_target)
      return WaitForSpace(now);
    bool rebuild = restyle || !root_;
    if (refresh || !unity::Alive(owners_.host.Get()) || !unity::Alive(owners_.parent.Get())) {
      if (section != owners_.section) {
        owners_.pin     = {};
        owners_.section = section;
      }
      auto current = navigation_hud::FindAllianceDrawer();
      auto anchor  = navigation_hud::FindDrawerAnchor(current.Get<HudAllianceAndNewsViewController>());
      if (unity::Alive(anchor.parent.Get<unity::Transform>())) {
        if (anchor.parent.Get() != owners_.parent.Get())
          owners_.pin = {};
        owners_.parent = std::move(anchor.parent);
      } else if (!visible_) {
        return Retry(now);
      }
      auto* host = TrackerHost(current.Get<HudAllianceAndNewsViewController>());
      if (!host && !visible_)
        return Retry(now);
      if (host && host != owners_.host.Get()) {
        owners_.host = il2cpp::GcHandle::Strong(host);
        owners_.pin  = {};
        rebuild      = true;
        if (diagnostics)
          spdlog::info("[EventTracker] HUD host={}", il2cpp::ToUtf8(unity::TryName(host).value));
      }
      if (!visible_ || rebuild)
        owners_.commander = {};
      if (auto* commander = ScreenManager::RegisteredController<HudCommander, HudCommanderContext>())
        owners_.commander = il2cpp::GcHandle::Strong(commander);
      owners_.refresh = now + std::chrono::seconds(2);
    }
    auto* host  = owners_.host.Get<unity::RectTransform>();
    auto* owner = unity::Alive(host) ? host->gameObject() : nullptr;
    if (!unity::Alive(owner) || !owner->activeInHierarchy())
      return Retry(now);

    const auto        box = host->rect();
    const HudViewport viewport{section, unity::Screen::width(), unity::Screen::height(), box.width, box.height};
    const auto bounds = targeting ? owners_.pin.ForTarget(viewport, keep_on_target) : MeasurePin(host, box, viewport);
    if (targeting && !bounds)
      return WaitForSpace(now);
    if (!bounds)
      return Retry(now);
    if (bounds->available < kFoldHeight)
      return WaitForSpace(now);
    if (!rebuild && !Attached(host))
      rebuild = true;

    // Leave the row snapshot intact while the tab is closed. The first opening
    // frame must fit the current list before fading the content back in.
    const auto page = folded && !rebuild ? Page{}
                                         : FitPage(style, limit, rows.size(), bounds->available, selected,
                                                   [&](size_t i) { return rows[i].group_end; });
    if (!page.count) {
      if (rebuild || (!folded && !was_folded))
        return WaitForSpace(now);
      // The tab still fits, but a row with its own timer may be taller.
      // Cancel an opening gesture rather than losing the control.
      if (!folded) {
        fold_ = {.collapsed = true};
        if (!PaintFold(now))
          return Retry(now);
      }
      next_layout_ = now + kLayoutInterval;
      if (!WriteBadge(rows.size()) || !PlaceRoot(*bounds))
        return Retry(now);
      if (!visible_)
        root_.Get<unity::GameObject>()->SetActive(true);
      visible_ = true;
      return;
    }

    if (rebuild) {
      // A different host or a new design invalidates the whole hierarchy.
      auto owners = std::move(owners_);
      Clear();
      owners_   = std::move(owners);
      style_    = style;
      skin_     = skin;
      labels_   = labels;
      strip_    = strip;
      rounded_  = rounded;
      filled_   = filled;
      crest_    = crest;
      position_ = position;
      colors_   = Colors(skin, style);
    }
    const auto pool    = PlanPool(style, lines_.size(), rows.size(), page.capacity);
    const bool recount = count_ != rows.size();
    if (rebuild || pool.lines > lines_.size() || pool.paged != bool(next_)) {
      if (diagnostics)
        spdlog::info("[EventTracker] pool rebuild={} slots={}->{} paged={}", rebuild, lines_.size(), pool.lines,
                     pool.paged);
      if (!Create(rows.size(), page.capacity))
        return Retry(now);
      layout = true;
    }
    layout |= crest_ && recount;
    count_ = rows.size();
    if (!WriteBadge(count_))
      return Retry(now);
    const auto first = page.first;
    const auto shown = rows.subspan(first, page.count);
    layout |= first != page_.first || page.count != page_.count || !wrap_budget_.Fits(bounds->available);
    available_    = bounds->available;
    requested_    = limit;
    timed_groups_ = view.timed_groups;
    progress_     = progress;
    next_layout_  = now + kLayoutInterval;
    if ((opacity != opacity_ || border != show_border_) && !SetBackground(opacity, border))
      return Retry(now);

    // TMP initializes its font metrics on activation. Finish layout in this frame before Unity draws the panel.
    if (!visible_) {
      auto* panel = root_.Get<unity::GameObject>();
      if (!unity::Alive(panel))
        return Retry(now);
      panel->SetActive(true);
    }

    for (size_t i = 0; i < lines_.size(); ++i) {
      auto& line = lines_[i];
      if (i >= shown.size() || !line.shown.SameEvent(shown[i]))
        line.details.Disarm();
      if (layout) {
        auto* object = line.object.Get<unity::GameObject>();
        if (!unity::Alive(object))
          return Retry(now);
        object->SetActive(i < shown.size());
      }
      if (i < shown.size()) {
        const auto group =
            IsGrouped(style) ? event_follow::GroupAt(shown, i, IsCardStyle(style)) : event_follow::GroupLine{};
        if (line.group != group) {
          line.group             = group;
          layout                 = true;
          line.countdown.seconds = -1;
        }
        if (!Update(line, shown[i], now, layout))
          return Retry(now);
      }
    }
    if (!Place(layout, shown.size(), *bounds, diagnostics))
      return Retry(now);
    if ((!visible_ || recount || first != page_.first || page.count != page_.count) && !WriteRange(page))
      return Retry(now);
    page_    = page;
    visible_ = true;
  }

  bool Visible() const
  { return visible_; }

  // A normal pointer goes straight through the rows to the map. Let Unity arbitrate the
  // modified click so a popup or a drag over the tracker cannot act on the row underneath.
  RowClick TakeRowClick()
  {
    if (!visible_ || fold_.collapsed || animating_)
      return {};
    unity::Key::Poll();
    const auto held = RowModifier();
    if ((held == RowAction::None && !gesture_.pending) || unity::Key::IsInputFocused()) {
      CancelDetails();
      return {};
    }
    const bool down    = unity::Input::GetMouseButtonDown(0);
    const bool up      = unity::Input::GetMouseButtonUp(0);
    const bool arm     = !up && (down || !unity::Input::GetMouseButton(0));
    const bool changed = gesture_.active != held;
    const auto action  = gesture_.Read(held, up);
    const auto now     = Clock::now();
    RowClick   clicked;
    const auto count = page_.count;
    for (auto& line : std::span(lines_).first(count)) {
      if (line.details.armed && line.details.Consume() && line.shown.Supports(action, now))
        clicked = {&line.shown, action};
      // Never repurpose a target while the button is down, including a modifier change mid-drag.
      const bool eligible = line.shown.Supports(held, now);
      if (changed || !eligible)
        line.details.Disarm();
      if (eligible && arm && !line.details.armed)
        line.details.Arm(line.object.Get<unity::GameObject>());
    }
    return clicked;
  }

  // A shortcut hides Next as well as the labels, but keeps the current page.
  void Conceal(bool waiting_for_space = false)
  {
    // A real screen transition can replace the entire HUD. An unavailable
    // pin only needs another bounds check, even while the panel is hidden.
    if (!waiting_for_space)
      owners_.refresh = {};
    if (!visible_)
      return;
    auto* panel = root_.Get<unity::GameObject>();
    if (!unity::Alive(panel))
      return Clear();
    CancelDetails();
    panel->SetActive(false);
    next_layout_ = {};
    visible_ = false;
  }

  void Clear()
  {
    if (auto* panel = root_.Get<unity::GameObject>(); unity::Alive(panel)) {
      panel->SetActive(false);
      unity::Destroy(panel);
    }
    // Map overlays and drawer rebuilds discard every UI handle, but not the session's page.
    const auto page = page_;
    const auto collapsed = fold_.collapsed;
    Reset();
    page_ = page;
    fold_.collapsed = collapsed;
  }

  // In-process reload owns scene destruction. Drop handles without invoking any Unity objects.
  void Reset()
  { *this = Hud{}; }

private:
  using Clock = std::chrono::steady_clock;

  using Style  = EventTrackerStyle;
  using Align  = unity::TMP_Text::Alignment;
  using Reward = event_follow::FinalReward;
  static constexpr unity::Color white{0.96f, 0.99f, 1, 1};

  bool GreenBand() const
  { return style_ == Style::kCards && skin_ == EventTrackerSkin::kGreen && strip_ == EventTrackerStrip::kBand; }

  bool PhD() const
  { return IsPhD(style_); }

  float Width() const
  { return PhD() ? kPhDBody : kWidth; }

  static unity::Canvas* DrawerCanvas(unity::Transform* parent)
  {
    // Ask Unity for the nearest canvas, including inactive parents as the original walk does.
    auto* type = unity::Canvas::Class::TypeObject();
    if (!type)
      return nullptr;
    const auto canvas = parent->TryCall<"GetComponentInParent", unity::Canvas*>(type, true);
    return canvas && canvas.value ? canvas.value : parent->FindInParents<unity::Canvas>();
  }

  struct Label {
    il2cpp::GcHandle handle;

    bool Write(std::string_view text, unity::Color color = white) const
    {
      auto* target = handle.Get<unity::TextMeshProUGUI>();
      if (!unity::Alive(target))
        return false;
      auto* value = il2cpp::NewString(text);
      if (!value || !target->TryCall<"set_text", void(Il2CppString*)>(value))
        return false;
      target->SetColor(color);
      return true;
    }

    bool Place(Cell cell) const
    {
      auto* text      = handle.Get<unity::TextMeshProUGUI>();
      auto* transform = unity::Alive(text) ? text->transform() : nullptr;
      auto* rect      = unity::Alive(transform) ? transform->As<unity::RectTransform>() : nullptr;
      if (!rect)
        return false;
      rect->Place({0, 1}, {0, 1}, {0, 1}, {cell.width, cell.height}, {cell.x, -cell.y});
      return true;
    }
  };

  static RowAction RowModifier()
  {
    using K = unity::KeyCode;
    using unity::Key::ModifierHeld;
    const bool alt = ModifierHeld(K::LeftAlt) || ModifierHeld(K::RightAlt);
#if __APPLE__
    const bool     primary = ModifierHeld(K::LeftCommand) || ModifierHeld(K::RightCommand);
    constexpr auto left = K::LeftControl, right = K::RightControl;
#else
    const bool     primary = ModifierHeld(K::LeftControl) || ModifierHeld(K::RightControl);
    constexpr auto left = K::LeftWindows, right = K::RightWindows;
#endif
    if (!primary && !alt)
      return RowAction::None;
    const bool extra = ModifierHeld(left) || ModifierHeld(right) || ModifierHeld(K::LeftShift)
                       || ModifierHeld(K::RightShift) || ModifierHeld(K::AltGr);
    return event_follow::RowShortcut(primary, alt, extra);
  }

  struct DetailsTarget {
    il2cpp::GcHandle object, toggle;
    bool             armed = false;

    void Arm(unity::GameObject* row)
    {
      // Build once on demand. A missing optional control must leave the tracker usable.
      if (!object && unity::Alive(row)) {
        auto* parent = row->transform();
        auto* rect   = unity::Alive(parent) ? unity::CreateUiObject("EventDetails", parent, object) : nullptr;
        auto* owner  = object.Get<unity::GameObject>();
        if (!rect || !owner)
          return;
        rect->Place({0, 0}, {1, 1}, {0.5f, 0.5f}, {}, {});
        // Only the hit target changes while a shortcut is held. Keep the skin and opacity intact.
        auto* image = navigation_hud::AddPanelImage(owner, unity::Color{}, nullptr);
        if (!image || !image->TryCall<"set_raycastTarget", void(bool)>(true))
          return;
        auto* control = owner->AddComponent<unity::Toggle>();
        if (!control)
          return;
        control->SetTargetGraphic(image);
        toggle = il2cpp::GcHandle::Strong(control);
      }
      auto* owner   = object.Get<unity::GameObject>();
      auto* control = toggle.Get<unity::Toggle>();
      if (unity::Alive(owner) && unity::Alive(control) && control->TryCall<"set_isOn", void(bool)>(false)) {
        owner->SetActive(true);
        armed = true;
      }
    }

    bool Consume()
    {
      auto* control = toggle.Get<unity::Toggle>();
      if (!unity::Alive(control))
        return false;
      const auto pressed = control->TryCall<"get_isOn", bool()>();
      return pressed && pressed.value && control->TryCall<"set_isOn", void(bool)>(false);
    }

    void Disarm()
    {
      if (armed) {
        if (auto* owner = object.Get<unity::GameObject>(); unity::Alive(owner))
          owner->SetActive(false);
        armed = false;
      }
    }
  };

  struct CardMarks {
    il2cpp::GcHandle                       clock, rule, clock_image, fill;
    il2cpp::GcHandle                       remaining, marker, used, used_image;
    Cell                                   clock_slot{};
    bool                                   has_band = false;
    Cell                                   active{};
    std::array<il2cpp::GcHandle, kMaxPips> pips;
    PipProgress                            progress{};
  };

  struct Line {
    il2cpp::GcHandle        object, badge;
    il2cpp::GcHandle        divider, rail, upper_left, upper_right, lower_left, lower_right;
    il2cpp::GcHandle        rail_image, tag_edge, tag_fill;
    event_follow::GroupLine group{};
    CardMarks               card;
    float                   count_width = 0;
    DetailsTarget           details;
    Label                   type, title, count, points, timer;
    Row                     shown;
    std::string             time;
    event_follow::Countdown countdown{event_follow::TimerKind::None, -1};
    bool                    wrap = false;
  };

  void CancelDetails()
  {
    for (auto& line : lines_)
      line.details.Disarm();
    gesture_ = {};
  }

  void WaitForSpace(Clock::time_point now)
  {
    Conceal(true);
    next_layout_ = now + kLayoutInterval;
  }

  void Retry(Clock::time_point now)
  {
    Clear();
    next_layout_ = now + std::chrono::seconds(1);
  }

  bool Matches(std::span<const Row> rows) const
  {
    return std::equal(rows.begin(), rows.end(), lines_.begin(),
                      [](const Row& row, const Line& line) { return row == line.shown; });
  }

  static std::string_view Description(std::string_view type)
  {
    if (type == "SLB")
      return "Solo leaderboard";
    if (type == "ALB")
      return "Alliance leaderboard";
    if (type == "XSLB")
      return "Cross-server solo";
    if (type == "XALB")
      return "Cross-server alliance";
    if (type == "SMS")
      return "Solo milestone";
    if (type == "AMS")
      return "Alliance milestone";
    if (type == "PASS")
      return "Battle Pass";
    if (type == "BP")
      return "Season Pass task";
    if (type == "TRACK")
      return "Progression";
    if (type == "DAILY")
      return "Daily goal";
    if (type == "AT")
      return "Alliance Tournament";
    return "Milestone";
  }

  std::string Progress(const Row& row) const
  {
    if (row.reward == Reward::Ready)
      return PhD() ? "Ready to claim" : "Ready to Claim";
    if (style_ == Style::kSlim)
      return {};
    if (event_leaderboard::IsBoard(row.type))
      return row.progress;
    if (row.reward == Reward::Claimed)
      return "Complete";
    if (row.type == "DAILY" || row.type == "AT") {
      if (row.reached >= row.total)
        return row.type == "DAILY" ? "Goal reached" : "Target reached";
      if (IsGrouped(style_))
        return fmt::format("{} left", fmt::group_digits(row.points_to_next));
      if (row.type == "DAILY")
        return fmt::format("{} remaining", fmt::group_digits(row.points_to_next));
      return fmt::format("{} {} left", fmt::group_digits(row.points_to_next), row.points_to_next == 1 ? "pt" : "pts");
    }
    if (row.reached == row.total)
      return "All milestones reached";
    return fmt::format("{} {} to next{}", fmt::group_digits(row.points_to_next), row.points_to_next == 1 ? "pt" : "pts",
                       style_ == Style::kDetailed ? " milestone" : "");
  }

  // The first card attaches to the header. Only subsequent cards have a curved top.
  bool HasCardTop(const Line& line) const
  { return style_ == Style::kPhD && line.group.first && !line.group.divider && &line != lines_.data(); }

  bool WriteType(Line& line, std::string_view type) const
  {
    if (IsGrouped(style_)) {
      const auto colors = GroupLabelColors(skin_, colors_, type, style_);
      auto*      rail   = line.rail_image.Get<unity::Image>();
      if (!unity::Alive(rail))
        return false;
      const auto solid = TrackerRgb(FlagColors(type).solid);
      rail->SetColor(filled_ ? solid : colors.rim);
      if (PhD() && line.group.first) {
        auto* label = line.type.handle.Get<unity::TextMeshProUGUI>();
        if (!unity::Alive(label))
          return false;
        // The same pooled heading may show a shorter flag on the next page.
        label->TryCall<"set_fontSizeMax">((type == "TICKET" ? 15.5f : 19.f) * kPhDScale);
      }
      const bool text = labels_ == EventTrackerLabels::kText;
      if (!text) {
        auto* edge = line.tag_edge.Get<unity::Image>();
        auto* fill = line.tag_fill.Get<unity::Image>();
        if (!unity::Alive(edge) || !unity::Alive(fill))
          return false;
        const bool stripe = labels_ == EventTrackerLabels::kStripe;
        auto       tint   = stripe ? colors.ink : colors.rim;
        auto       base   = colors.fill;
        if (stripe)
          base.a = PhD() ? .26f : .65f;
        if (style_ == Style::kPhD) {
          // Clear rounded masks when a pooled row moves.
          const bool top    = HasCardTop(line);
          auto*      corner = top ? FoldSprite(filled_ ? FoldArt::FilledLabel : FoldArt::ThinEdge) : nullptr;
          auto*      face   = top ? FoldSprite(filled_ ? FoldArt::FilledLine : FoldArt::ThinLabel) : nullptr;
          edge->SetSprite(corner);
          fill->SetSprite(face);
          if (filled_) {
            tint = solid;
            base = face ? solid : unity::Color{0, 0, 0, 0};
          }
        }
        // Pooled rows can switch from a group heading to a continuation on the next page.
        if (!line.group.first)
          tint.a = base.a = 0;
        edge->SetColor(tint);
        fill->SetColor(base);
      }
      return line.type.Write(line.group.first ? type : std::string_view{""}, text    ? colors.ink
                                                                             : PhD() ? colors_.count
                                                                                     : white);
    }
    const bool detailed = style_ == Style::kDetailed;
    if (event_leaderboard::IsBoard(type))
      return line.type.Write(detailed ? Description(type) : type, GroupLabelColors(skin_, colors_, type).ink);
    const auto color = skin_ == EventTrackerSkin::kGreen && (type == "BP" || type == "PASS") ? colors_.urgent
                       : detailed || type == "—"                                             ? colors_.description
                       : type == "SMS"                                                       ? colors_.solo
                       : type == "AMS"                                                       ? colors_.alliance
                                                                                             : colors_.other;
    return line.type.Write(detailed ? Description(type) : type, color);
  }

  bool UpdateProgress(Line& line, const Row& row, bool changed, bool& layout)
  {
    auto pips = !IsCardStyle(style_) ? PipProgress{}
                : row.placement      ? progress_.For(*row.placement)
                                     : progress_.For(row.type, row.reached, row.total, row.milestone_span);
    if (PhD() && row.reward == Reward::Ready) {
      pips.earned = pips.count;
      pips.span   = 0;
    }
    // A bar/count switch needs a new text width even when the task score hasn't changed.
    const bool format_changed = pips.count != line.card.progress.count;
    layout |= format_changed || pips.earned != line.card.progress.earned;
    if (pips.count > 1 && progress_.pips == EventTrackerPips::kProportional)
      layout |= row.milestone_spans != line.shown.milestone_spans || pips.span != line.card.progress.span;
    line.card.progress = pips;
    if (changed || format_changed) {
      const bool  ready   = row.reward == Reward::Ready;
      const bool  grouped = IsGrouped(style_);
      std::string count;
      if (row.placement)
        count = row.placement->position.value_or(0) > 0 ? std::format("#{}", *row.placement->position) : "—";
      else if (!(ready && style_ == Style::kSlim) && !pips.count)
        count = grouped ? fmt::format("{}/{}", fmt::group_digits(row.reached), fmt::group_digits(row.total))
                        : std::format("{}/{}", row.reached, row.total);
      if (!line.count.Write(count, ready ? colors_.ready : colors_.count))
        return false;
      if (pips.count) {
        line.count_width = kPipWidth;
      } else if (grouped) {
        // Measure once per fraction change. Clock ticks reuse this width.
        const float measured = line.count.handle.Get<unity::TextMeshProUGUI>()->preferredWidth();
        const float width    = std::isfinite(measured) && measured > 0 ? std::ceil(measured) : 44;
        layout |= line.count_width != width;
        line.count_width = width;
      }
    }
    // A full layout already places the active fill. A score change alone moves only that fill.
    if (!layout && pips.count
        && (row.points_to_next != line.shown.points_to_next || row.milestone_span != line.shown.milestone_span
            || row.placement != line.shown.placement))
      return PlaceMark(line.card.fill, PipFill(line.card.active, pips.span, Remaining(row)));
    return true;
  }

  bool Update(Line& line, const Row& row, Clock::time_point now, bool& layout)
  {
    const bool ready      = row.reward == Reward::Ready;
    const bool board      = event_leaderboard::IsBoard(row.type);
    const bool daily      = row.type == "DAILY";
    const bool task       = daily || row.type == "AT";
    const bool grouped    = IsGrouped(style_);
    const bool cards      = IsCardStyle(style_);
    const bool changed    = line.countdown.seconds < 0 || line.shown.reward != row.reward || row.type != line.shown.type
                            || row.group_type != line.shown.group_type || (task && row.total != line.shown.total);
    const bool slim_ready = ready && style_ == Style::kSlim;
    if (changed || row.title != line.shown.title) {
      if (!WriteType(line, grouped ? row.group_type : row.type)
          || !line.title.Write(row.title, skin_ == EventTrackerSkin::kGreen || skin_ == EventTrackerSkin::kPicard
                                              ? colors_.count
                                              : white))
        return false;
      // Measure localized titles once, after activation, never on a clock tick.
      auto* title = line.title.handle.Get<unity::TextMeshProUGUI>();
      line.wrap =
          title->preferredWidth() > Arrange(style_, false, ready, task ? row.total : 0, false, 44, strip_).title.width;
      layout      = true;
    }
    // Only a new position can resize the rank column. A new comparison can still change the bar or text.
    const auto place         = [](const Row& r) { return r.placement ? r.placement->position.value_or(0) : 0; };
    const bool score_changed = changed || row.reached != line.shown.reached || row.total != line.shown.total
                               || (board && place(row) != place(line.shown));
    if (!UpdateProgress(line, row, score_changed, layout))
      return false;
    if ((score_changed || row.points_to_next != line.shown.points_to_next
         || (board && row.progress != line.shown.progress))
        && !line.points.Write(Progress(row), ready ? colors_.ready : colors_.progress))
      return false;
    const auto timer =
        slim_ready || (grouped && !line.group.timer) ? event_follow::Countdown{} : event_follow::CountdownFor(row, now);
    if (timer != line.countdown) {
      auto       time    = event_follow::CountdownText(timer, style_ == Style::kDetailed);
      const auto normal  = skin_ == EventTrackerSkin::kGreen ? colors_.footer : white;
      const bool urgent  = timer.seconds < 3600;
      const bool recolor = line.countdown.seconds < 0 || (line.countdown.seconds < 3600) != urgent;
      if (recolor || line.time != time) {
        auto ink = urgent ? colors_.urgent : normal;
        if (cards && !PhD() && !time.empty() && (recolor || line.time.empty())) {
          auto* background = line.card.clock_image.Get<unity::Image>();
          if (!unity::Alive(background))
            return false;
          if (GreenBand()) {
            // Swap the cached art only when the timer appears or crosses the last-hour threshold.
            auto* band = TabSprite(urgent);
            background->SetSprite(band);
            layout |= line.card.has_band != (band != nullptr);
            line.card.has_band = band != nullptr;
          }
          background->SetColor(line.card.has_band ? unity::Color{1, 1, 1, 1}
                               : urgent           ? colors_.urgent
                                                  : colors_.description);
        }
        if (cards) {
          ink = PhD() ? TrackerRgb(0x050b06) : unity::Color{0.02f, 0.07f, 0.05f, 1};
          layout |= time.empty() != line.time.empty();
        }
        if (!line.timer.Write(time, ink))
          return false;
      }
      // Only the moving marks need placement during the final day or when a deadline moves back out of it.
      if (PhD() && !layout && !time.empty() && (timer.seconds < kPhDDay || line.countdown.seconds < kPhDDay)
          && !PlacePhD(line, timer.seconds, false))
        return false;
      line.countdown = timer;
      line.time      = std::move(time);
    }
    if (line.shown != row)
      line.shown = row;
    return true;
  }

  static int64_t Remaining(const Row& row)
  { return row.placement ? row.placement->gap.value_or(0) : row.points_to_next; }

  static bool PlaceMark(const il2cpp::GcHandle& handle, Cell cell)
  {
    auto* rect = handle.Get<unity::RectTransform>();
    if (!unity::Alive(rect))
      return false;
    rect->Place({0, 1}, {0, 1}, {0, 1}, {cell.width, cell.height}, {cell.x, -cell.y});
    return true;
  }

  bool PlacePhD(Line& line, int64_t seconds, bool place_clock) const
  {
    const auto& card = line.card;
    const auto  band = ArrangePhDBand(card.clock_slot, seconds, filled_);
    if (place_clock
        && (!PlaceMark(card.rule, band.frame) || !PlaceMark(card.clock, band.time) || !line.timer.Place(band.time)))
      return false;
    return PlaceMark(card.remaining, band.remaining) && PlaceMark(card.marker, band.marker)
           && PlaceMark(card.used, band.used);
  }

  bool PlaceGroup(Line& line, const Layout& cells, bool ends_card)
  {
    const auto& group = line.group;
    if (IsCardStyle(style_)) {
      const Cell clock = line.time.empty() ? Cell{} : cells.timer;
      const auto rail =
          TypeRail(cells, group.first, group.last, labels_ == EventTrackerLabels::kStripe, skin_,
                   clock.height ? strip_ : EventTrackerStrip::kLine, !ends_card, line.shown.type, style_, filled_);
      if (!PlaceMark(line.rail, rail))
        return false;
      if (PhD()) {
        line.card.clock_slot = clock;
        if (!PlacePhD(line, line.countdown.seconds, true))
          return false;
      } else {
        // If the colored sprite is unavailable, keep just the tinted timer behind the text.
        const auto tab = GreenBand() && !line.card.has_band ? GreenBandClock(clock) : CardTab(clock, strip_);
        if (!PlaceMark(line.card.clock, tab) || (!GreenBand() && !PlaceMark(line.card.rule, CardRule(clock, strip_))))
          return false;
      }
      const auto pips  = ArrangePips(cells.count, line.card.progress, progress_.pips, line.shown.milestone_spans);
      line.card.active = {};
      for (int32_t i = 0; i < kMaxPips; ++i) {
        auto* pip       = line.card.pips[i].Get<unity::Image>();
        auto* transform = unity::Alive(pip) ? pip->transform() : nullptr;
        auto* rect      = unity::Alive(transform) ? transform->As<unity::RectTransform>() : nullptr;
        if (!rect)
          return false;
        const auto cell = pips[i];
        if (i == line.card.progress.earned)
          line.card.active = cell;
        rect->Place({0, 1}, {0, 1}, {0, 1}, {cell.width, cell.height}, {cell.x, -cell.y});
        if (cell.width) {
          const auto lit = line.shown.reward == Reward::Ready ? colors_.ready : colors_.description;
          pip->SetColor(i < line.card.progress.earned ? lit : colors_.divider);
        }
      }
      return PlaceMark(line.card.fill, PipFill(line.card.active, line.card.progress.span, Remaining(line.shown)));
    }
    const auto marks =
        ArrangeGroupLines(cells, group.first, group.last, group.divider, labels_ == EventTrackerLabels::kStripe);
    return PlaceMark(line.divider, marks.divider) && PlaceMark(line.rail, marks.rail)
           && PlaceMark(line.upper_left, marks.upper_left) && PlaceMark(line.upper_right, marks.upper_right)
           && PlaceMark(line.lower_left, marks.lower_left) && PlaceMark(line.lower_right, marks.lower_right);
  }

  static bool TargetVisible(int32_t section)
  {
    if (section != int32_t(SectionID::Navigation_System) && section != int32_t(SectionID::Navigation_Galaxy))
      return false;
    auto* navigation = NavigationSectionManager::Instance();
    auto* manager    = unity::Alive(navigation) ? navigation->NavigationManager() : nullptr;
    if (!unity::Alive(manager))
      return false;
    const auto visible = manager->TryObjectViewerVisible();
    return visible && visible.value;
  }

  // Stay on a scaled HUD canvas with its own input routing, outside the animated Claim contents.
  static unity::RectTransform* TrackerHost(HudAllianceAndNewsViewController* drawer)
  {
    auto* strip  = ScreenManager::RegisteredController<HudResources, HudResourcesContext>();
    auto* canvas = CanvasController::Of(strip);
    if (!unity::Alive(canvas))
      canvas = CanvasController::Of(drawer);
    auto* host = unity::Alive(canvas) ? canvas->transform() : nullptr;
    return unity::Alive(host) ? host->As<unity::RectTransform>() : nullptr;
  }

  std::optional<HudBounds> MeasurePin(unity::RectTransform* host, unity::Rect box, HudViewport viewport)
  {
    auto& pin    = owners_.pin;
    auto* parent = owners_.parent.Get<unity::Transform>();
    auto* drawer = unity::Alive(parent) ? parent->As<unity::RectTransform>() : nullptr;
    if (!drawer)
      return {};
    // Pin the expanded drawer's bottom right once per viewport. Following it every frame
    // would slide the tracker off screen as the player closes Claim.
    if (!pin.Matches(viewport)) {
      const auto rect    = drawer->rect();
      auto       convert = [&](float x) -> std::optional<unity::Vector3> {
        const auto world =
            drawer->TryCall<"TransformPoint", unity::Vector3(unity::Vector3)>(unity::Vector3{x, rect.y, 0});
        if (!world)
          return {};
        const auto local = host->TryCall<"InverseTransformPoint", unity::Vector3(unity::Vector3)>(world.value);
        if (!local)
          return {};
        return local.value;
      };
      const auto left = convert(rect.x);
      const auto edge = convert(rect.x + rect.width);
      if (!left || !edge || !(rect.width > 0 && box.width > 0 && box.height > 0))
        return {};
      const float scale  = (edge->x - left->x) / rect.width;
      const float right  = edge->x - (box.x + box.width);
      const float bottom = edge->y - (box.y + box.height);
      if (!(scale > 0) || !std::isfinite(scale) || !std::isfinite(right) || !std::isfinite(bottom))
        return {};
      pin = {viewport, TrackerPin::DrawerRight(right, scale), bottom, scale, {}};
    }
    const auto measured = Measure(parent);
    if (measured && (measured->measured || !pin.bounds || !pin.bounds->measured))
      pin.bounds = measured;
    return pin.bounds;
  }

  // The drawer and the controls can have different parents and scales. Compare the
  // button tops to the tracker's top anchor in the drawer's local coordinates.
  std::optional<HudBounds> Measure(unity::Transform* parent) const
  {
    auto* anchor = parent->As<unity::RectTransform>();
    if (!anchor)
      return {};
    float y = -40;
    for (auto lookup : {navigation_hud::AnomalyPanel, navigation_hud::SystemBuffPanel}) {
      auto* panel = lookup(parent);
      if (!panel)
        continue;
      const auto top    = panel->TryCall<"get_anchoredPosition", unity::Vector2>();
      const auto height = panel->rect().height;
      if (!top || !std::isfinite(top.value.y) || !std::isfinite(height) || height <= 0)
        return {};
      y = std::min(y, top.value.y - height - 8);
    }

    const auto           drawer = anchor->TryCall<"get_rect", unity::Rect>();
    std::optional<float> commander;
    auto*                controls = owners_.commander.Get<HudCommander>();
    if (drawer && std::isfinite(drawer.value.y) && unity::Alive(controls) && unity::ActiveAndEnabled(controls)) {
      for (auto* button : {controls->commanderButton(), controls->abilityButton()}) {
        auto* object    = unity::Alive(button) ? button->gameObject() : nullptr;
        auto* transform = unity::Alive(object) && object->activeInHierarchy() ? button->transform() : nullptr;
        auto* rect      = unity::Alive(transform) ? transform->As<unity::RectTransform>() : nullptr;
        if (!rect)
          continue;
        const auto box = rect->rect();
        if (!(box.height > 0 && box.width > 0))
          continue;
        // A failed conversion must not turn into a valid point at the origin.
        const unity::Vector3 edge{box.x + box.width / 2, box.y + box.height, 0};
        const auto           world = transform->TryCall<"TransformPoint", unity::Vector3(unity::Vector3)>(edge);
        if (!world)
          continue;
        const auto local = parent->TryCall<"InverseTransformPoint", unity::Vector3(unity::Vector3)>(world.value);
        if (!local)
          continue;
        const auto top = local.value.y - drawer.value.y;
        if (std::isfinite(top) && (!commander || top > *commander))
          commander = top;
      }
    }
    if (commander)
      return HudBounds{y, AvailableHeight(0, y, commander), true};
    auto*       canvas = DrawerCanvas(parent);
    const float scale  = unity::Alive(canvas) ? canvas->scaleFactor() : 0;
    const float height = scale > 0 ? unity::Screen::height() / scale : 0;
    if (!std::isfinite(height) || height <= 0)
      return {};
    return HudBounds{y, AvailableHeight(height, y, {}), false};
  }

  bool Attached(unity::Transform* host) const
  {
    auto* rect = rect_.Get<unity::RectTransform>();
    return unity::Alive(root_.Get()) && unity::Alive(rect) && rect->parent() == host;
  }

  // The anchor and scale can move without changing any row geometry.
  bool PlaceRoot(const HudBounds& bounds, bool resize = false)
  {
    const auto&          pin = owners_.pin;
    const unity::Vector2 offset{pin.right - kDrawerInset * pin.scale, pin.bottom + bounds.top * pin.scale};
    if (resize || offset.x != offset_.x || offset.y != offset_.y || pin.scale != scale_) {
      auto* rect = rect_.Get<unity::RectTransform>();
      if (!unity::Alive(rect))
        return false;
      rect->Place({1, 1}, {1, 1}, {1, 1}, {Width(), panel_height_}, offset);
      rect->SetLocalScale({pin.scale, pin.scale, 1});
      offset_ = offset;
      scale_  = pin.scale;
    }
    return true;
  }

  bool Place(bool layout, size_t shown, const HudBounds& bounds, bool diagnostics)
  {
    if (layout) {
      float height;
      if (!PlaceRows(shown, height) || height > available_ + .01f)
        return false;
    }
    if (!PlaceRoot(bounds, layout))
      return false;
    const float height = panel_height_;
    if (diagnostics && (!visible_ || (layout && (last_height_ != height || last_budget_ != available_)))) {
      spdlog::info("[EventTracker] layout source={} available={:.1f} height={:.1f} rows={}/{} limit={} next={} "
                   "offset=({:.1f},{:.1f}) scale={:.3f}",
                   bounds.measured ? "commander" : "canvas", available_, height, shown, count_, requested_,
                   !next_                                ? "none"
                   : position_ == EventTrackerNext::kTop ? "top"
                                                         : "bottom",
                   offset_.x, offset_.y, scale_);
      last_height_ = height;
      last_budget_ = available_;
    }
    return true;
  }

  bool PlaceRows(size_t shown, float& height, float fixed_height = 0)
  {
    wrap_budget_            = {};
    const auto  paging      = Paging(style_, bool(next_), position_);
    float       offset      = kPadding + paging.before;
    const float normal      = Arrange(style_, false, false, 0, false, 44, strip_).height;
    float       remaining   = normal * shown;
    float       group_count = 0;
    if (IsGrouped(style_)) {
      for (const auto& line : std::span(lines_).first(shown)) {
        group_count = std::max(group_count, line.count_width);
        if (line.group.timer)
          remaining += ClockSpace(style_);
      }
    }
    if (auto* hat = hat_.Get<unity::RectTransform>(); unity::Alive(hat)) {
      // A single Grouped row can lose its clock while its reward is still visible.
      const float side = count_ == 1 ? normal + 2 * kPadding : CrestSize();
      hat->Place({0, 1}, {0, 1}, {1, 1}, {side, side}, {4, IsCardStyle(style_) ? -kPadding : 0.f});
    }
    size_t card     = 0;
    float  card_top = offset;
    for (size_t i = 0; i < shown; ++i) {
      auto&       line   = lines_[i];
      const bool  ready  = line.shown.reward == Reward::Ready;
      const auto  target = line.shown.type == "DAILY" || line.shown.type == "AT" ? line.shown.total : 0;
      const auto  single = Arrange(style_, false, ready, target, line.group.timer, group_count, strip_);
      const auto  tall   = Arrange(style_, true, ready, target, line.group.timer, group_count, strip_);
      remaining -= single.height;
      const bool wrap =
          line.wrap && wrap_budget_.Take(offset + tall.height + remaining + paging.after + kPadding, available_);
      auto       cells     = wrap ? tall : single;
      const auto timer     = GreenBand() ? GreenBandLabel(cells.timer) : cells.timer;
      auto       type      = IsGrouped(style_) ? ArrangeGroupTag(labels_, style_, filled_).text : cells.type;
      if (filled_ && HasCardTop(line))
        InsetFilledHeading(cells, type);
      auto*      object    = line.object.Get<unity::GameObject>();
      auto*      transform = unity::Alive(object) ? object->transform() : nullptr;
      auto*      row       = unity::Alive(transform) ? transform->As<unity::RectTransform>() : nullptr;
      const bool rank      = line.shown.placement && line.card.progress.count;
      const auto count     = rank ? LeaderboardRank(cells.count, style_, filled_) : cells.count;
      if (style_ == Style::kPhD) {
        auto* label = line.count.handle.Get<unity::TextMeshProUGUI>();
        if (!unity::Alive(label))
          return false;
        label->SetAlignment(rank ? Align::Center : Align::Right);
      }
      if (!row || !line.type.Place(type) || !line.title.Place(cells.title) || !line.count.Place(count)
          || !line.points.Place(cells.points) || (!PhD() && !line.timer.Place(timer)))
        return false;
      if (style_ == Style::kDetailed) {
        auto* badge = line.badge.Get<unity::RectTransform>();
        if (!unity::Alive(badge))
          return false;
        const auto& c = cells.count;
        badge->Place({0, 1}, {0, 1}, {0, 1}, {c.width, c.height}, {c.x, -c.y});
      }
      // A shared countdown belongs to the whole group. Leave it outside the row's modified-click hit area.
      const float row_height = IsGrouped(style_) && line.group.timer ? cells.height - ClockSpace(style_) : cells.height;
      const bool  ends_card  = IsCardStyle(style_) && (line.group.timer || i + 1 == shown);
      if (IsGrouped(style_) && !PlaceGroup(line, cells, ends_card))
        return false;
      row->Place({0, 1}, {0, 1}, {0, 1}, {Width(), row_height}, {0, -offset});
      offset += cells.height;
      if (ends_card) {
        const float gap    = PhD() ? kPhDGap : kCardGap;
        const float bottom = offset - (line.group.timer ? gap : 0);
        Cell        surface{0, card_top, kWidth, bottom - card_top};
        if (PhD()) {
          surface.width = kPhDBody;
          if (line.group.timer && !line.time.empty())
            surface.height -= cells.timer.height;
        }
        if (!panels_[card++].PlaceCard(surface))
          return false;
        card_top = offset;
      }
    }
    // The preview reserves a fixed frame. Keep the bottom pager's card on the same edge as its button.
    height = fixed_height > 0 ? fixed_height : offset + kPadding + paging.after;
    if (IsCardStyle(style_)) {
      if (!PhD() && next_
          && !panels_[card++].PlaceCard({0, paging.before ? 0.f : height - paging.after, Width(), kFooterHeight}))
        return false;
      // Reused page slots must not paint behind a shorter page or across its new gaps.
      while (card < panels_.size())
        if (!panels_[card++].PlaceCard({}))
          return false;
    }
    panel_height_ = height;
    return PaintFold(Clock::now());
  }

  static il2cpp::GcHandle NavigationFont(HudNavigationViewController* navigation)
  {
    if (!navigation_hud::Active(navigation))
      return {};
    auto  names = navigation_hud::FindSystemNames(navigation);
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

  static bool AddLabel(Label& label, std::string_view name, unity::RectTransform* parent, il2cpp::Object* font,
                       float size, Align align, bool title = false)
  {
    il2cpp::GcHandle child;
    auto*            rect  = unity::CreateUiObject(name, parent, child);
    auto*            owner = child.Get<unity::GameObject>();
    auto*            text  = rect && owner ? owner->AddComponent<unity::TextMeshProUGUI>() : nullptr;
    if (!text || !text->TryCall<"set_raycastTarget", void(bool)>(false))
      return false;
    text->SetFont(font);
    text->SetFontSize(size);
    text->SetAlignment(align);
    text->SetEnableWordWrapping(title);
    const bool fit = text->TryCall<"set_fontSizeMin">(title ? 14.0f : 11.0f) && text->TryCall<"set_fontSizeMax">(size);
    text->SetEnableAutoSizing(fit);
    text->SetRichText(false);
    text->SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
    owner->SetActive(true);
    label.handle = il2cpp::GcHandle::Strong(text);
    return bool(label.handle);
  }

  static bool Decoration(unity::RectTransform* parent, std::string_view name, unity::Color color, unity::Sprite* sprite,
                         Cell cell, il2cpp::GcHandle* saved = nullptr, il2cpp::GcHandle* tint = nullptr)
  {
    il2cpp::GcHandle child;
    auto*            rect  = unity::CreateUiObject(name, parent, child);
    auto*            owner = child.Get<unity::GameObject>();
    auto*            image = rect && owner ? navigation_hud::AddPanelImage(owner, color, sprite) : nullptr;
    if (!image)
      return false;
    rect->Place({0, 1}, {0, 1}, {0, 1}, {cell.width, cell.height}, {cell.x, -cell.y});
    owner->SetActive(true);
    if (tint) {
      *tint = il2cpp::GcHandle::Strong(image);
      if (!*tint)
        return false;
    }
    if (saved) {
      *saved = il2cpp::GcHandle::Strong(rect);
      return bool(*saved);
    }
    return true;
  }

  bool CreateLine(Line& line, unity::RectTransform* parent, il2cpp::Object* font, unity::Sprite* sprite,
                  unity::Sprite* tab, bool divider)
  {
    auto* rect = unity::CreateUiObject("TrackedEvent", parent, line.object);
    if (!rect || !line.object)
      return false;
    const bool detailed = style_ == Style::kDetailed;
    const bool slim     = style_ == Style::kSlim;
    const bool grouped  = IsGrouped(style_);
    if (grouped) {
      auto accent = colors_.footer;
      accent.a *= 0.72f;
      if (!Decoration(rect, "TypeLine", colors_.border, nullptr, {}, &line.rail, &line.rail_image))
        return false;
      if (IsCardStyle(style_)) {
        const auto palette = PhDColors(skin_);
        if (!Decoration(rect, "CountdownTab", PhD() ? TrackerRgb(palette.timer) : colors_.description, nullptr, {},
                        &line.card.clock, &line.card.clock_image))
          return false;
        if (PhD()) {
          // If the frame sprite cannot load, leave the bar and timer readable.
          il2cpp::GcHandle frame;
          if (!Decoration(rect, "CountdownElbow", tab ? unity::Color{1, 1, 1, 1} : unity::Color{}, nullptr, {},
                          &line.card.rule, &frame)
              || !Decoration(rect, "TimeRemaining", TrackerRgb(palette.bar), nullptr, {}, &line.card.remaining)
              || !Decoration(rect, "TimeMarker", TrackerRgb(palette.accent), nullptr, {}, &line.card.marker)
              || !Decoration(rect, "TimeElapsed", TrackerRgb(palette.elapsed, 0), nullptr, {}, &line.card.used,
                             &line.card.used_image))
            return false;
          if (tab)
            frame.Get<unity::Image>()->SetSprite(tab);
        } else if (!GreenBand()) {
          if (!Decoration(rect, "CountdownStrip", colors_.border, nullptr, {}, &line.card.rule))
            return false;
          if (tab)
            line.card.clock_image.Get<unity::Image>()->SetSprite(tab);
        }
        for (auto& pip : line.card.pips)
          if (!Decoration(rect, "MilestonePip", colors_.divider, nullptr, {}, nullptr, &pip))
            return false;
        if (!Decoration(rect, "MilestoneFill", colors_.description, nullptr, {}, &line.card.fill))
          return false;
      } else if (!Decoration(rect, "Divider", colors_.divider, nullptr, {}, &line.divider)
                 || !Decoration(rect, "ClockUpperLeft", accent, nullptr, {}, &line.upper_left)
                 || !Decoration(rect, "ClockUpperRight", accent, nullptr, {}, &line.upper_right)
                 || !Decoration(rect, "ClockLowerLeft", colors_.border, nullptr, {}, &line.lower_left)
                 || !Decoration(rect, "ClockLowerRight", colors_.border, nullptr, {}, &line.lower_right))
        return false;
      if (labels_ != EventTrackerLabels::kText) {
        const auto tag   = ArrangeGroupTag(labels_, style_, filled_);
        auto*      shape = labels_ == EventTrackerLabels::kBadge ? sprite : nullptr;
        if (!Decoration(rect, "TypeEdge", {}, shape, tag.edge, nullptr, &line.tag_edge)
            || !Decoration(rect, "TypeFill", {}, shape, tag.fill, nullptr, &line.tag_fill))
          return false;
      }
    } else if (divider && !Decoration(rect, "Divider", colors_.divider, nullptr, {10, 0, kWidth - 20, 1}))
      return false;
    if (detailed && !Decoration(rect, "Badge", colors_.badge, sprite, Arrange(style_, false, false).count, &line.badge))
      return false;
    if (PhD())
      return AddLabel(line.type, "Type", rect, font, 19 * kPhDScale, Align::Center)
             && AddLabel(line.title, "Event", rect, font, 21 * kPhDScale, Align::Left, true)
             && AddLabel(line.count, "Milestones", rect, font, 20 * kPhDScale, Align::Right)
             && AddLabel(line.points, "Progress", rect, font, 20 * kPhDScale, Align::Left)
             && AddLabel(line.timer, "Remaining", rect, font, 17 * kPhDScale, Align::Midline);
    const auto timer_align = GreenBand() ? Align::Midline : grouped ? Align::Center : Align::Right;
    return AddLabel(line.type, "Type", rect, font, slim || grouped ? 14 : 16, detailed ? Align::Left : Align::Center)
           && AddLabel(line.title, "Event", rect, font,
                       slim      ? 16
                       : grouped ? 17
                                 : 18,
                       Align::Left, true)
           && AddLabel(line.count, "Milestones", rect, font, slim ? 15 : 17, grouped ? Align::Right : Align::Center)
           && AddLabel(line.points, "Progress", rect, font, slim ? 15 : 16, slim ? Align::Right : Align::Left)
           && AddLabel(line.timer, "Remaining", rect, font, slim ? 15 : kTimerFontSize, timer_align);
  }

  bool WriteBadge(size_t count)
  {
    if (badge_count_ == count)
      return true;
    if (!badge_.Write(std::to_string(count), {1, 1, 1, 1}))
      return false;
    badge_count_ = count;
    return true;
  }

  bool WriteRange(const Page& page)
  {
    if (PhD())
      return footer_.Write(HeaderText(page, count_), TrackerRgb(0xeef3ef));
    return !next_
           || footer_.Write(std::format("{}–{} of {}", page.first + 1, page.first + page.count, count_),
                            colors_.footer);
  }

  unity::Sprite* FoldSprite(FoldArt piece) const;

  static bool HitArea(unity::GameObject* owner, unity::Image* image, il2cpp::GcHandle& handle)
  {
    if (!image || !image->TryCall<"set_raycastTarget", void(bool)>(true))
      return false;
    auto* toggle = owner->AddComponent<unity::Toggle>();
    if (!toggle || !toggle->TryCall<"set_isOn", void(bool)>(false))
      return false;
    toggle->SetTargetGraphic(image);
    handle = il2cpp::GcHandle::Strong(toggle);
    return bool(handle);
  }

  // Plain images keep the same pixel geometry on the HUD and in the scaled preview.
  bool FoldImage(unity::RectTransform* parent, std::string_view name, FoldArt piece, Cell cell)
  {
    auto*            sprite = FoldSprite(piece);
    il2cpp::GcHandle image;
    if (!sprite || !Decoration(parent, name, {1, 1, 1, 1}, nullptr, cell, nullptr, &image))
      return false;
    image.Get<unity::Image>()->SetSprite(sprite);
    return true;
  }

  bool PhDHeader(unity::RectTransform* parent, il2cpp::Object* font, bool paged)
  {
    const auto art     = paged ? FoldArt::HeaderNext : FoldArt::Header;
    const bool drawn   = FoldImage(parent, "Header", art, FoldCell(Width(), 0, 0, 408, 45));
    const auto palette = PhDColors(skin_);
    if (!drawn && !Decoration(parent, "HeaderBar", TrackerRgb(palette.bar), nullptr, FoldCell(Width(), 0, 0, 391, 25)))
      return false;
    const float range_end = paged ? kPhDNextX - 8 : 387;
    if (!AddLabel(footer_, "Range", parent, font, 19 * kPhDScale, Align::Left)
        || !footer_.Place(FoldCell(Width(), 69, 0, range_end - 69, 25)))
      return false;
    if (!paged)
      return true;
    il2cpp::GcHandle child;
    auto*            rect  = unity::CreateUiObject("Next", parent, child);
    auto*            owner = child.Get<unity::GameObject>();
    const auto       tint  = drawn ? unity::Color{0, 0, 0, 0} : TrackerRgb(palette.timer);
    auto*            image = rect && owner ? navigation_hud::AddPanelImage(owner, tint, nullptr) : nullptr;
    if (!HitArea(owner, image, next_))
      return false;
    constexpr auto target = kPhDNext;
    rect->Place({0, 1}, {0, 1}, {0, 1}, {target.width, target.height}, {target.x, -target.y});
    constexpr float inset = (target.width - 65 * kPhDScale) / 2; // Caption, gap and chevron.
    Label           label;
    if (!AddLabel(label, "Caption", rect, font, 17 * kPhDScale, Align::Center)
        || !label.Place({inset, 0, 50 * kPhDScale, target.height}) || !label.Write("NEXT", TrackerRgb(0x050b06)))
      return false;
    FoldImage(rect, "Chevron", FoldArt::Chevron,
              {inset + 55 * kPhDScale, 5.5f * kPhDScale, 10 * kPhDScale, 14 * kPhDScale});
    owner->SetActive(true);
    return true;
  }

  bool CreateFooter(unity::RectTransform* parent, il2cpp::Object* font, unity::Sprite* sprite)
  {
    // Next always accepts pointer input independently of the modified row clicks.
    if (!AddLabel(footer_, "Range", parent, font, 16, Align::Left))
      return false;
    auto* transform = footer_.handle.Get<unity::TextMeshProUGUI>()->transform();
    auto* range     = unity::Alive(transform) ? transform->As<unity::RectTransform>() : nullptr;
    if (!range)
      return false;
    const bool           top = position_ == EventTrackerNext::kTop;
    const unity::Vector2 left{0, top ? 1.f : 0.f}, right{1, left.y};
    const float          inset = top ? -6.f : 6.f;
    range->Place(left, left, left, {205, 30}, {12, inset});
    il2cpp::GcHandle child;
    auto*            rect  = unity::CreateUiObject("Next", parent, child);
    auto*            owner = child.Get<unity::GameObject>();
    auto*            image = rect && owner ? navigation_hud::AddPanelImage(owner, colors_.next, sprite) : nullptr;
    if (!HitArea(owner, image, next_))
      return false;
    rect->Place(right, right, right, {112, 30}, {-8, inset});
    Label caption;
    if (!AddLabel(caption, "Caption", rect, font, 17, Align::Center) || !caption.Place({0, 0, 112, 30})
        || !caption.Write("NEXT  >"))
      return false;
    owner->SetActive(true);
    return true;
  }

  using PanelSprites = std::array<unity::Sprite*, 3>;
  PanelSprites   PanelArtwork(bool border) const;
  unity::Sprite* TabSprite(bool urgent) const;

  struct Panel {
    il2cpp::GcHandle                rect;
    std::array<il2cpp::GcHandle, 3> images;

    // PhD layers a glow and right edge over the gradient. Other panels stretch
    // just the middle piece between fixed top and bottom curves.
    il2cpp::GcHandle glow;

    bool Build(unity::RectTransform* surface, bool phd)
    {
      constexpr std::string_view names[]{"Bottom", "Middle", "Top"};
      for (size_t i = 0; i < images.size(); ++i) {
        il2cpp::GcHandle handle;
        if (!Decoration(surface, names[i], {}, nullptr, {}, &handle, &images[i]))
          return false;
        auto* part = handle.Get<unity::RectTransform>();
        if (phd) {
          if (i == 0)
            part->Place({0, 0}, {1, 1}, {.5f, .5f}, {}, {});
          else if (i == 1)
            glow = std::move(handle);
          else
            part->Place({1, 0}, {1, 1}, {1, .5f}, {2, 0}, {});
        } else if (i == 1)
          part->Place({0, 0}, {1, 1}, {.5f, .5f}, {0, -2 * kCardCap}, {});
        else {
          const float y = i == 0 ? 0.f : 1.f;
          part->Place({0, y}, {1, y}, {.5f, y}, {0, kCardCap}, {});
        }
      }
      return true;
    }

    bool PlaceCard(Cell cell) const
    {
      auto* surface = rect.Get<unity::RectTransform>();
      auto* owner   = unity::Alive(surface) ? surface->gameObject() : nullptr;
      if (!unity::Alive(owner))
        return false;
      if (glow && cell.height > 0) {
        auto* light = glow.Get<unity::RectTransform>();
        if (!unity::Alive(light))
          return false;
        const float radius = std::min(kPhDGlow * kPhDScale, cell.height - 8 * kPhDScale);
        light->Place({0, 0}, {1, 0}, {.5f, 0}, {0, radius}, {});
      }
      owner->SetActive(cell.height > 0);
      return !cell.height || PlaceMark(rect, cell);
    }
  };

  // Keep text, separators, badges and Next at full contrast.
  bool SetBackground(int32_t percent, bool show_border)
  {
    const float factor = BackgroundFactor(percent);
    const bool  change = opacity_ < 0 || show_border_ != show_border;
    const auto  art    = change ? PanelArtwork(show_border) : PanelSprites{};
    if (change)
      has_art_ = art.front() != nullptr;
    auto tint = has_art_ ? unity::Color{1, 1, 1, 1} : colors_.background;
    tint.a *= factor;
    for (const auto& panel : panels_) {
      for (size_t i = 0; i < panel.images.size(); ++i) {
        auto* image = panel.images[i].Get<unity::Image>();
        if (!unity::Alive(image))
          return false;
        if (change)
          image->SetSprite(art[i]);
        image->SetColor(PhD() && !has_art_ && i > 0 ? unity::Color{0, 0, 0, 0} : tint);
      }
    }
    // The card background ends above the clock. Tint the elapsed section separately, including unused page slots.
    if (PhD() && opacity_ != percent) {
      const auto elapsed = TrackerRgb(PhDColors(skin_).elapsed, PhDElapsedAlpha(percent));
      for (const auto& line : lines_) {
        auto* image = line.card.used_image.Get<unity::Image>();
        if (!unity::Alive(image))
          return false;
        image->SetColor(elapsed);
      }
    }
    if (auto* trim = trim_.Get<unity::Image>(); unity::Alive(trim)) {
      auto copper = colors_.urgent;
      copper.a *= show_border ? factor : 0.f;
      trim->SetColor(copper);
    }
    opacity_     = percent;
    show_border_ = show_border;
    return true;
  }

  static unity::Sprite* MjHatSprite();

  float CrestSize() const
  { return style_ == Style::kDetailed ? 100.f : style_ == Style::kSlim ? 62.f : 80.f; }

  // The skin is optional. A missing sprite must never take the tracker down with it.
  void CreateMjHat(unity::RectTransform* panel)
  {
    const float      top = IsCardStyle(style_) ? -kPadding : 0.f;
    il2cpp::GcHandle child;
    auto*            rect  = unity::CreateUiObject("CopperTrim", panel, child);
    auto*            owner = child.Get<unity::GameObject>();
    if (rect && owner) {
      trim_ = il2cpp::GcHandle::Strong(navigation_hud::AddPanelImage(owner, colors_.urgent, nullptr));
      if (trim_) {
        const float left = IsCardStyle(style_) && rounded_ ? kCardRadius : 0.f;
        rect->Place({0, 1}, {0, 1}, {0, 1}, {120 - left, 2}, {left, top});
        owner->SetActive(true);
      }
    }
    if (!crest_)
      return;
    auto* sprite = MjHatSprite();
    if (!unity::Alive(sprite))
      return;
    rect        = unity::CreateUiObject("MJ_Hat", panel, child);
    owner       = child.Get<unity::GameObject>();
    auto* image = rect && owner ? owner->AddComponent<unity::Image>() : nullptr;
    if (!image || !image->TryCall<"set_raycastTarget", void(bool)>(false)
        || !image->TryCall<"set_sprite", void(unity::Sprite*)>(sprite))
      return;
    hat_ = il2cpp::GcHandle::Strong(rect);
    owner->SetActive(true);
  }

  bool Create(size_t count, size_t per_page)
  {
    // Station and Haven can have the upper-right drawer without a navigation canvas or a system name.
    auto  navigation = navigation_hud::FindNavigation();
    auto* nav        = navigation.Get<HudNavigationViewController>();
    auto  font       = NavigationFont(nav);
    if (!font) {
      auto* parent = owners_.parent.Get<unity::Transform>();
      auto* object = unity::Alive(parent) ? parent->gameObject() : nullptr;
      auto* label  = unity::Alive(object) ? object->GetComponentInChildren<unity::TextMeshProUGUI>() : nullptr;
      auto* asset  = unity::Alive(label) ? label->font() : nullptr;
      if (unity::Alive(asset))
        font = il2cpp::GcHandle::Strong(asset);
    }
    if (!font)
      return false;
    return CreatePanel(owners_.host.Get<unity::Transform>(), font.Get<il2cpp::Object>(),
                       navigation_hud::NativeBackgroundSprite(nav), count, per_page);
  }

  bool PaintFold(Clock::time_point now)
  {
    auto* mask      = clip_.Get<unity::RectTransform>();
    auto* content   = content_.Get<unity::RectTransform>();
    auto* tab       = tab_.Get<unity::RectTransform>();
    auto* expanded  = expanded_group_.Get<unity::CanvasGroup>();
    auto* collapsed = tab_group_.Get<unity::CanvasGroup>();
    if (!unity::Alive(mask) || !unity::Alive(content) || !unity::Alive(tab) || !unity::Alive(expanded)
        || !unity::Alive(collapsed))
      return false;
    const float amount = fold_.Amount(now);
    const auto  frame  = ArrangeFold(amount, Width(), panel_height_, crest_ ? CrestSize() : 0);
    const auto  area   = frame.clip;
    if (!PlaceMark(clip_, area))
      return false;
    content->Place({0, 1}, {0, 1}, {0, 1}, {Width(), panel_height_}, {-area.x, area.y});
    tab->SetLocalScale({frame.tab_scale, frame.tab_scale, 1});
    const bool moving = fold_.Moving(now);
    if (moving != animating_ || !moving) {
      // Neither side owns clicks during the transition. In particular, hidden rows cannot intercept map clicks.
      if (!expanded->SetHidden(moving || fold_.collapsed) || !collapsed->SetHidden(moving || !fold_.collapsed))
        return false;
    }
    animating_ = moving;
    return !moving || (expanded->SetAlpha(frame.panel_alpha) && collapsed->SetAlpha(frame.tab_alpha));
  }

  bool CreateFold(unity::RectTransform* root, il2cpp::Object* font, size_t count)
  {
    il2cpp::GcHandle viewport, body, button, target;
    auto*            clip = unity::CreateUiObject("TrackerClip", root, viewport);
    auto*            view = viewport.Get<unity::GameObject>();
    if (!clip || !view || !view->AddComponent<unity::RectMask2D>())
      return false;
    auto* content = unity::CreateUiObject("TrackerPages", clip, body);
    auto* tab     = unity::CreateUiObject("OpenTracker", root, button);
    auto* owner   = button.Get<unity::GameObject>();
    if (!content || !tab || !owner)
      return false;
    clip_           = il2cpp::GcHandle::Strong(clip);
    content_        = il2cpp::GcHandle::Strong(content);
    tab_            = il2cpp::GcHandle::Strong(tab);
    expanded_group_ = il2cpp::GcHandle::Strong(view->AddComponent<unity::CanvasGroup>());
    tab_group_      = il2cpp::GcHandle::Strong(owner->AddComponent<unity::CanvasGroup>());
    if (!clip_ || !content_ || !tab_ || !expanded_group_ || !tab_group_)
      return false;
    const auto closed = FoldTab(Width());
    tab->Place({0, 1}, {0, 1}, {.5f, .5f}, {closed.width, closed.height},
               {closed.x + closed.width / 2, -closed.y - closed.height / 2});
    const Cell list{0, -9 * kPhDScale, closed.width, 97 * kPhDScale};
    if (!FoldImage(tab, "List", FoldArt::Tab, list)
        && !Decoration(tab, "TabBar", TrackerRgb(PhDColors(skin_).bar), nullptr, list))
      return false;
    if (!HitArea(owner, navigation_hud::AddPanelImage(owner, {0, 0, 0, 0}, nullptr), open_)
        || !AddLabel(badge_, "TrackedCount", tab, font, 23 * kPhDScale, Align::Center)
        || !badge_.Place({14 * kPhDScale, -9 * kPhDScale, 32 * kPhDScale, 32 * kPhDScale})
        || !WriteBadge(count)
        // The badge protrudes above the tab. Route clicks on that strip to its parent toggle too.
        || !badge_.handle.Get<unity::TextMeshProUGUI>()->TryCall<"set_raycastTarget", void(bool)>(true))
      return false;
    // The gradient sits behind the header, its orange cap and the first card.
    if (!FoldImage(content, "ArrowPanel", FoldArt::Panel, FoldCell(Width(), 225, -7, 219, 108))) {
      Label arrow;
      if (!AddLabel(arrow, "Arrow", content, font, 30 * kPhDScale, Align::Center) || !arrow.Place(FoldHit(Width()))
          || !arrow.Write(">"))
        return false;
    }
    auto* collapse = unity::CreateUiObject("CollapseTracker", content, target);
    auto* hit      = target.Get<unity::GameObject>();
    if (!collapse || !hit || !HitArea(hit, navigation_hud::AddPanelImage(hit, {0, 0, 0, 0}, nullptr), close_))
      return false;
    const auto cell = FoldHit(Width());
    collapse->Place({0, 1}, {0, 1}, {0, 1}, {cell.width, cell.height}, {cell.x, -cell.y});
    hit->SetActive(true);
    body.Get<unity::GameObject>()->SetActive(true);
    view->SetActive(true);
    owner->SetActive(true);
    return true;
  }

  // Stretch the containers over the same content rectangle so newly appended
  // cards always paint behind the rows, and the pager stays above them.
  bool AddLayer(std::string_view name, il2cpp::GcHandle& layer)
  {
    auto*            parent = content_.Get<unity::RectTransform>();
    il2cpp::GcHandle child;
    auto*            rect = unity::Alive(parent) ? unity::CreateUiObject(name, parent, child) : nullptr;
    if (!rect || !child)
      return false;
    rect->Place({0, 0}, {1, 1}, {.5f, .5f}, {}, {});
    child.Get<unity::GameObject>()->SetActive(true);
    layer = il2cpp::GcHandle::Strong(rect);
    return bool(layer);
  }

  bool CreatePanel(unity::Transform* parent, il2cpp::Object* font, unity::Sprite* sprite, size_t count, size_t per_page)
  {
    const bool fresh = !root_;
    const bool cards = IsCardStyle(style_);
    const auto pool  = PlanPool(style_, lines_.size(), count, per_page);
    if (fresh) {
      auto* rect   = unity::CreateUiObject("CommunityMod_EventTracker", parent, root_);
      rect_        = il2cpp::GcHandle::Strong(rect);
      auto* panel  = root_.Get<unity::GameObject>();
      auto* layout = panel && rect_ ? panel->AddComponent<unity::LayoutElement>() : nullptr;
      if (!layout || !layout->ExcludeFromLayout() || !CreateFold(rect, font, count)
          || (cards && !AddLayer("Cards", cards_)))
        return false;
    }

    const auto old_panels = panels_.size();
    if (pool.panels > old_panels) {
      auto* base = (cards ? cards_ : content_).Get<unity::RectTransform>();
      if (!unity::Alive(base))
        return false;
      panels_.resize(pool.panels);
      for (auto& backdrop : std::span(panels_).subspan(old_panels)) {
        il2cpp::GcHandle child;
        auto*            surface = cards ? unity::CreateUiObject("DeadlineCard", base, child) : base;
        if (!surface)
          return false;
        if (cards) {
          backdrop.rect = il2cpp::GcHandle::Strong(surface);
          if (!backdrop.rect)
            return false;
        }
        if (!backdrop.Build(surface, PhD()))
          return false;
      }
    }
    if (fresh) {
      if (skin_ == EventTrackerSkin::kMjHat)
        CreateMjHat(content_.Get<unity::RectTransform>());
      if (!AddLayer("Rows", rows_))
        return false;
    }
    if (pool.lines > lines_.size()) {
      auto* rows = rows_.Get<unity::RectTransform>();
      if (!unity::Alive(rows))
        return false;
      auto*      tab       = cards && !GreenBand() ? TabSprite(false) : nullptr;
      const auto old_lines = lines_.size();
      lines_.resize(pool.lines);
      for (size_t i = old_lines; i < lines_.size(); ++i)
        if (!CreateLine(lines_[i], rows, font, sprite, tab, i > 0))
          return false;
    }
    // New images need the current art and opacity even when the settings did not change.
    opacity_ = -1;
    if (fresh || pool.paged != bool(next_)) {
      if (auto* rect = pager_.Get<unity::RectTransform>(); unity::Alive(rect)) {
        auto* owner = rect->gameObject();
        if (!unity::Alive(owner))
          return false;
        owner->SetActive(false);
        unity::Destroy(owner);
      }
      pager_  = {};
      footer_ = {};
      next_   = {};
      if (PhD() || pool.paged) {
        if (!AddLayer("Pager", pager_))
          return false;
        auto* pager = pager_.Get<unity::RectTransform>();
        if (PhD() ? !PhDHeader(pager, font, pool.paged) : !CreateFooter(pager, font, sprite))
          return false;
      }
    }
    count_ = count;
    return true;
  }

  struct Owners {
    il2cpp::GcHandle  parent, host, commander;
    TrackerPin        pin;
    int32_t           section   = 0;
    bool              targeting = false;
    Clock::time_point refresh{};
  } owners_;
  il2cpp::GcHandle         root_, rect_, next_, trim_, hat_;
  il2cpp::GcHandle         cards_, rows_, pager_;
  WrapBudget               wrap_budget_;
  Label                    badge_;
  size_t                   badge_count_ = 0;
  il2cpp::GcHandle         clip_, content_, tab_, expanded_group_, tab_group_, open_, close_;
  FoldState                fold_;
  bool                     animating_    = false;
  float                    panel_height_ = 0;
  std::vector<Panel>       panels_;
  bool                     has_art_     = false;
  int32_t                  opacity_     = -1;
  bool                     show_border_ = false;
  Label                    footer_;
  std::vector<Line>        lines_;
  Style                    style_   = Style::kCompact;
  EventTrackerSkin         skin_    = EventTrackerSkin::kDefault;
  EventTrackerLabels       labels_  = EventTrackerLabels::kText;
  EventTrackerStrip        strip_   = EventTrackerStrip::kLine;
  CardProgress             progress_;
  bool                     rounded_ = true;
  bool                     filled_  = false;
  bool                     crest_   = false;
  Palette                  colors_{};
  Page                     page_;
  EventTrackerNext         position_    = EventTrackerNext::kBottom;
  float                    last_height_ = 0, last_budget_ = 0;
  size_t                   count_ = 0, requested_ = 0, timed_groups_ = 0;
  unity::Vector2           offset_{};
  float                    scale_ = 0, available_ = 0;
  bool                     visible_ = false;
  event_follow::RowGesture gesture_;
  Clock::time_point        next_layout_{};
};
} // namespace event_tracker

// A local Settings draft and a sample of the actual tracker. Only the dialog owner's Apply changes settings.
#include "features/settings_tracker_editor.h"

#include "config.h"
#include "features/event_tracker_hud.h"
#include "features/settings_dialog.h"
#include "game/settings_values.h"
#include "game/ui.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <string>

#if (defined(_WIN32) && defined(_M_X64)) || defined(__APPLE__)

namespace
{
constexpr float kControlX = -213, kControlWidth = 310, kButtonGap = 8;
constexpr float kSampleX = 163, kSampleWidth = 410, kSampleHeight = 448;
using TrackerControls          = mod_settings::TrackerControls;
using TrackerTab               = TrackerControls::Tab;
constexpr auto kTrackerButtons =
    std::to_array<std::string_view>({"Text", "Badge", "Stripe", "Line", "Band", "Square", "Rounded", "Thin", "Filled",
                                     "Equal", "Proportional", "Bar", "Count", "Border", "Artwork", "Bottom", "Top"});

SettingsValueSlider* AddTrackerSlider(unity::Transform* body, const char* name, int32_t value, int32_t maximum)
{
  auto* root = AddDialogPart(body, name, {288, 32}, {kControlX, -252});
  if (!root || !AddDialogImage(root, {0, 0, 0, 0}))
    return nullptr;
  root->SetActive(false);
  auto* track = AddDialogPart(root->transform(), "Track", {288, 6}, {});
  if (!track || !AddDialogImage(track, {0.07f, 0.13f, 0.17f, 1}))
    return nullptr;
  // Slider drives the anchors of the fill and handle relative to their parents.
  auto* fill = AddDialogPart(track->transform(), "Fill", {}, {});
  auto* knob = AddDialogPart(root->transform(), "Handle", {14, 0}, {});
  if (!fill || !knob || !AddDialogImage(fill, {0.23f, 0.73f, 0.93f, 1})
      || !AddDialogImage(knob, {0.80f, 0.95f, 1.f, 1}))
    return nullptr;
  auto* slider = root->AddComponent<SettingsValueSlider>();
  auto* bar    = fill->GetComponent<unity::RectTransform>();
  auto* handle = knob->GetComponent<unity::RectTransform>();
  if (!slider || !bar || !handle || !slider->TryCall<"set_fillRect", void(unity::RectTransform*)>(bar)
      || !slider->TryCall<"set_handleRect", void(unity::RectTransform*)>(handle)
      || !slider->TryCall<"set_maxValue", void(float)>(float(maximum))
      || !slider->TryCall<"set_wholeNumbers", void(bool)>(true)
      || !slider->TryCall<"SetValueWithoutNotify", void(float)>(float(value)))
    return nullptr;
  root->SetActive(true);
  return slider;
}
} // namespace

bool event_tracker::Hud::Preview(unity::Transform* parent, il2cpp::Object* font,
                                 const mod_settings::TrackerAppearance& settings, bool advance)
{
  auto draft = settings;
  draft.next_position = NextPosition(draft.style, draft.next_position);
  ApplyCardDesign(draft.style, draft.labels, draft.strip, draft.rounded);
  if (!unity::Alive(parent) || !unity::Alive(font))
    return false;
  const bool         crest = draft.skin == EventTrackerSkin::kMjHat && draft.artwork;
  const bool         filled = draft.style == Style::kPhD && draft.phd_filled;
  const CardProgress progress{draft.pips, draft.daily_progress, draft.at_progress};
  const bool         restyle = !root_ || style_ != draft.style || skin_ != draft.skin || labels_ != draft.labels
                               || strip_ != draft.strip || rounded_ != draft.rounded || crest_ != crest
                               || position_ != draft.next_position || filled_ != filled;
  const size_t       limit   = draft.rows;
  if (!restyle && requested_ == limit && !advance) {
    if (IsCardStyle(style_) && progress_ != progress) {
      // Reuse the same sample objects and frozen clocks even when a bar becomes a fraction.
      progress_   = progress;
      bool layout = true;
      for (auto& line : std::span(lines_).first(page_.count))
        if (!UpdateProgress(line, line.shown, false, layout))
          return false;
      float height = 0;
      if (!PlaceRows(page_.count, height, available_))
        return false;
    }
    return (opacity_ == draft.opacity && show_border_ == draft.border) || SetBackground(draft.opacity, draft.border);
  }

  // Keep the same countdown when switching options.
  constexpr Clock::time_point now{};
  const auto sample = [&](std::string_view type, const char* title, int reached, int total, int left, int minutes,
                          event_milestones::Spans costs = {}) {
    Row row;
    row.type             = type;
    row.title            = title;
    row.reached          = reached;
    row.total            = total;
    row.points_to_next   = left;
    row.milestone_spans  = costs;
    row.milestone_span   = reached < total && total <= kMaxPips ? costs[reached] : 0;
    row.reward           = total > 0 && reached == total ? Reward::Ready : Reward::Pending;
    row.scoring_deadline = now + std::chrono::minutes(minutes);
    if (type == "SLB") {
      row.placement = event_leaderboard::Placement{26, 520'600, 490'000};
      row.progress  = event_leaderboard::Progress(*row.placement);
    }
    if (IsGrouped(draft.style))
      row.Group(minutes, now);
    return row;
  };
  // The same score fills three quarters of the last BP segment with either width setting.
  const std::array rows{sample("BP", "TC Trailblazer", 3, 4, 3000, 342, {2000, 4000, 6000, 12'000}),
                        sample("SMS", "Command Mobilization", 3, 4, 520600, 342, {64000, 130000, 260000, 520600}),
                        sample("SMS", "Winter Trivia", 0, 1, 100, 342, {200}),
                        sample("SLB", "Squadron Race", 0, 0, 0, 342),
                        sample("DAILY", "Q's Gauntlet", 75, 125, 50, 680),
                        sample("AT", "G6 UC Ore", 1304, 5216, 3912, 740),
                        sample("SMS", "Ticketed Event: Ore Miner", 4, 4, 0, 1440, {1, 2, 3, 6}),
                        sample("AMS", "Alliance Rally", 2, 4, 500, 1440, {200, 300, 500, 900}),
                        sample("SMS", "Hostile Hunt", 1, 3, 200, 1680, {100, 200, 300}),
                        sample("SMS", "Ship Research", 1, 2, 40, 1680, {25, 50}),
                        sample("SLB", "Explorer Race", 0, 0, 0, 1680),
                        sample("AMS", "Joint Operations", 3, 5, 60, 2160, {10, 20, 50, 80, 100}),
                        sample("SMS", "Crystal Miner", 2, 3, 160, 2160, {50, 100, 200}),
                        sample("SMS", "Officer Training", 0, 2, 15, 2880, {20, 40})};
  const auto       page = draft.SamplePage(rows.size(), kSampleHeight - 12, page_, requested_, advance,
                                           [&](size_t i) { return rows[i].group_end; });
  if (!page.count)
    return false;
  if (restyle || page.capacity != lines_.size())
    Clear();
  style_     = draft.style;
  skin_      = draft.skin;
  labels_    = draft.labels;
  strip_     = draft.strip;
  progress_  = progress;
  rounded_   = draft.rounded;
  filled_    = filled;
  crest_     = crest;
  colors_    = Colors(skin_, style_);
  // Keep the frame, zoom and Next target stable. Titles may wrap only within that frame.
  available_ = page.tallest;
  requested_ = limit;
  position_  = draft.next_position;

  if (!root_) {
    if (!CreatePanel(parent, font, nullptr, rows.size(), page.capacity))
      return false;
    root_.Get<unity::GameObject>()->SetActive(true);
  }
  if (!SetBackground(draft.opacity, draft.border) || !WriteRange(page))
    return false;
  const auto shown  = std::span(rows).subspan(page.first, page.count);
  bool layout = true;
  for (size_t i = 0; i < lines_.size(); ++i) {
    auto& line = lines_[i];
    auto* object = line.object.Get<unity::GameObject>();
    if (!unity::Alive(object))
      return false;
    object->SetActive(i < shown.size());
    if (i >= shown.size())
      continue;
    if (IsGrouped(style_))
      line.group = event_follow::GroupAt(shown, i, IsCardStyle(style_));
    line.countdown.seconds = -1;
    if (!Update(line, shown[i], now, layout))
      return false;
  }
  page_        = page;
  float height = 0;
  if (!PlaceRows(shown.size(), height, available_))
    return false;
  const float left  = crest ? CrestSize() - 4 : 0;
  const float right = kFoldWidth;
  const float scale = std::min(
      {1.f, (kSampleWidth - 12) / (Width() + left + right), (kSampleHeight - 12) / std::max(height, kFoldHeight)});
  auto*       rect  = rect_.Get<unity::RectTransform>();
  rect->Place({.5f, .5f}, {.5f, .5f}, {.5f, .5f}, {Width(), height},
              {(left - right) * scale / 2, (std::max(height, kFoldHeight) - height) * scale / 2});
  rect->SetLocalScale({scale, scale, 1.f});
  return true;
}

void SettingsTrackerEditor::Configure(ModDialog& dialog, std::shared_ptr<mod_settings::TrackerAppearance> draft)
{
  draft_         = std::move(draft);
  dialog.height  = 490;
  dialog.buttons = {{"Cancel", "CANCEL"}, {"Save", "APPLY", true}};
  dialog.build   = [this](unity::Transform* body, il2cpp::Object* font) { return Build(body, font); };
}

namespace
{
using TrackerAlign  = unity::TMP_Text::Alignment;
using TrackerButton = GenericButtonContext::Appearance;

unity::TMP_Text* TrackerLabel(unity::Transform* parent, il2cpp::Object* font, std::string_view title, float y,
                              float width = kControlWidth, TrackerAlign align = TrackerAlign::Left, float size = 20)
{
  auto* text =
      AddDialogText(parent, title, font, size, {width, 26}, {kControlX + (width - kControlWidth) / 2, -y}, align);
  if (text)
    text->SetText(title);
  return text;
}

// Child images are decorative. Button clicks always go through the native dialog owner.
unity::Image* TrackerMark(unity::Transform* parent, unity::Vector2 size, unity::Vector2 position, unity::Color color)
{
  auto* image = AddDialogImage(AddDialogPart(parent, "TrackerMark", size, position), color);
  if (image)
    image->SetRaycastTarget(false);
  return image;
}

std::array<unity::Color, 3> TrackerSwatch(size_t index)
{
  const auto skin = EventTrackerSkin(index);
  const auto p    = event_tracker::Colors(skin, EventTrackerStyle::kCards);
  if (skin == EventTrackerSkin::kGreen)
    return {p.footer, p.description, p.border};
  if (skin == EventTrackerSkin::kPicard)
    return {p.border, p.description, p.urgent};
  return {p.solo, p.other, skin == EventTrackerSkin::kMjHat ? p.progress : p.urgent};
}

bool AddTrackerSwatch(unity::Transform* parent, float x, size_t index, std::array<il2cpp::GcHandle, 3>* save = nullptr)
{
  if (!parent)
    return false;
  const auto colors = TrackerSwatch(index);
  for (size_t i = 0; i < colors.size(); ++i) {
    auto* mark = TrackerMark(parent, {7, 15}, {x + 10 * i, 0}, colors[i]);
    auto* rect = mark ? mark->transform() : nullptr;
    if (!rect)
      return false;
    rect->SetLocalEulerAngles({0, 0, -12});
    if (save) {
      (*save)[i] = il2cpp::GcHandle::Strong(mark);
      if (!(*save)[i])
        return false;
    }
  }
  return true;
}

bool ShowTrackerPart(const il2cpp::GcHandle& handle, bool active)
{
  auto* object = handle.Get<unity::GameObject>();
  if (!unity::Alive(object))
    return false;
  object->SetActive(active);
  return true;
}
} // namespace

bool SettingsTrackerEditor::PickerView::Build(unity::Transform* body, il2cpp::Object* font, bool skin)
{
  const std::string key = skin ? "Skin" : "Style";
  const float       y   = skin ? 124 : 53;
  if (!TrackerLabel(body, font, key, y - 35))
    return false;
  counter =
      il2cpp::GcHandle::Strong(TrackerLabel(body, font, "Position", y - 35, kControlWidth, TrackerAlign::Right, 17));
  if (!counter || !AddDialogButton(body, {key + "Prev", "<"}, {44, 36}, {kControlX - 133, -y})
      || !AddDialogButton(body, {key + "Next", ">"}, {44, 36}, {kControlX + 133, -y}))
    return false;
  button = il2cpp::GcHandle::Strong(AddDialogButton(body, {key, key, true}, {204, 36}, {kControlX, -y}));
  if (!button)
    return false;
  for (float side : {-1.f, 1.f}) {
    auto* stroke = TrackerMark(body, {8, 1.8f}, {kControlX + 82 + side * 3, -y}, {1, 1, 1, 1});
    auto* rect   = stroke ? stroke->transform() : nullptr;
    if (!rect)
      return false;
    rect->SetLocalEulerAngles({0, 0, side * 40});
  }
  if (!skin)
    return true;
  auto* chips = AddDialogPart(body, "CurrentSkin", {32, 20}, {kControlX - 78, -y});
  return chips && AddTrackerSwatch(chips->transform(), -10, 0, &swatches);
}

bool SettingsTrackerEditor::PickerView::List(unity::Transform* body, bool skin)
{
  const std::span<const std::string_view> names  = skin ? std::span<const std::string_view>(TrackerControls::skins)
                                                        : std::span<const std::string_view>(TrackerControls::styles);
  const float                             height = 44 * names.size() + 10;
  auto* list  = AddDialogPart(body, skin ? "SkinList" : "StyleList", {kControlWidth, height},
                              {kControlX, -(skin ? 147.f : 76.f) - height / 2});
  auto* image = AddDialogImage(list, {.04f, .10f, .13f, 1});
  if (!image)
    return false;
  image->SetRaycastTarget(true);
  menu         = il2cpp::GcHandle::Strong(list);
  auto* parent = list->transform();
  if (!parent || !menu)
    return false;
  for (size_t i = 0; i < names.size(); ++i) {
    const std::string name(names[i]);
    const float       y      = height / 2 - 27 - 44 * i;
    auto*             choice = AddDialogButton(parent, {name, name}, {296, 40}, {0, y});
    if (!choice)
      return false;
    options.push_back(il2cpp::GcHandle::Strong(choice));
    if (!options.back())
      return false;
    if (skin) {
      auto* chips = AddDialogPart(parent, "SkinColors", {32, 20}, {-119, y});
      if (!chips || !AddTrackerSwatch(chips->transform(), -10, i))
        return false;
    }
  }
  return ShowTrackerPart(menu, false);
}

bool SettingsTrackerEditor::PickerView::Show(std::span<const std::string_view> names, size_t selected, bool open)
{
  auto* label    = button.Get<GenericButtonWidget>();
  auto* position = counter.Get<unity::TMP_Text>();
  if (selected >= names.size() || !unity::Alive(label) || !unity::Alive(position) || !ShowTrackerPart(menu, open))
    return false;
  SetDialogButtonText(label, names[selected]);
  position->SetText(std::format("{} / {}", selected + 1, names.size()));
  if (swatches[0]) {
    const auto colors = TrackerSwatch(selected);
    for (size_t i = 0; i < colors.size(); ++i) {
      auto* chip = swatches[i].Get<unity::Image>();
      if (!unity::Alive(chip))
        return false;
      chip->SetColor(colors[i]);
    }
  }
  if (open) {
    for (size_t i = 0; i < options.size(); ++i) {
      auto* option = options[i].Get<GenericButtonWidget>();
      if (!unity::Alive(option))
        return false;
      option->OverrideAppearance(i == selected ? TrackerButton::Primary : TrackerButton::Secondary);
    }
  }
  return true;
}

bool SettingsTrackerEditor::BuildChoices(unity::Transform* parent, il2cpp::Object* font, TrackerTab tab)
{
  const auto row = [&](size_t first, size_t last, float y, std::string_view heading = {}) {
    const size_t skip  = heading.empty() ? 0 : 1;
    const float  pitch = (kControlWidth + kButtonGap) / (last - first + skip);
    const float  width = pitch - kButtonGap;
    if (skip && !TrackerLabel(parent, font, heading, y, width))
      return false;
    for (size_t i = first; i < last; ++i) {
      const std::string id(kTrackerButtons[i]);
      const float       x      = kControlX - (kControlWidth - width) / 2 + (skip + i - first) * pitch;
      auto*             button = AddDialogButton(parent, {id, id}, {width, 36}, {x, -y});
      buttons_[i]              = il2cpp::GcHandle::Strong(button);
      if (!buttons_[i])
        return false;
      if (first == kPips) {
        constexpr float bar = event_tracker::kPipWidth;
        const auto      cells =
            event_tracker::ArrangePips({x - bar / 2, 0, bar, 9}, {4, 0, 1}, EventTrackerPips(i - first), {1, 2, 3, 6});
        for (const auto& cell : cells)
          if (cell.width && !TrackerMark(parent, {cell.width, 5}, {cell.x + cell.width / 2, -y + 24}, kDialogTextColor))
            return false;
      }
    }
    return true;
  };
  if (tab == TrackerTab::Pages) {
    rows_label_  = il2cpp::GcHandle::Strong(TrackerLabel(parent, font, "Events per HUD page", 211));
    rows_slider_ = il2cpp::GcHandle::Strong(
        AddTrackerSlider(parent, "RowsSlider", draft_->rows, Config::Ui::kMaxEventTrackerRows));
    auto* position = AddDialogPart(parent, "NextPosition", {kModDialogWidth, 0}, {});
    position_row_  = il2cpp::GcHandle::Strong(position);
    parent         = position ? position->transform() : nullptr;
    return rows_label_ && rows_slider_ && position_row_ && parent
           && TrackerLabel(parent, font, "Next button position", 306) && row(kPosition, kButtons, 344);
  }
  if (tab == TrackerTab::Layout) {
    auto* labels = AddDialogPart(parent, "LabelOptions", {kModDialogWidth, 0}, {});
    auto* rail   = AddDialogPart(parent, "RailOptions", {kModDialogWidth, 0}, {});
    auto* cards = AddDialogPart(parent, "CardLayout", {kModDialogWidth, 0}, {});
    label_row_   = il2cpp::GcHandle::Strong(labels);
    rail_row_    = il2cpp::GcHandle::Strong(rail);
    parent       = labels ? labels->transform() : nullptr;
    if (!label_row_ || !parent || !TrackerLabel(parent, font, "Labels", 211) || !row(0, kStrip, 246))
      return false;
    parent = rail ? rail->transform() : nullptr;
    if (!rail_row_ || !parent || !TrackerLabel(parent, font, "Event type rail", 211) || !row(kRail, kPips, 246))
      return false;
    card_rows_  = il2cpp::GcHandle::Strong(cards);
    parent      = cards ? cards->transform() : nullptr;
    return card_rows_ && parent && row(kStrip, kCorners, 298, "Time strip") && row(kCorners, kRail, 350, "Corners");
  }
  if (!TrackerLabel(parent, font, "All events", 211) || !row(kProgress, kBorder, 246))
    return false;
  auto* widths      = AddDialogPart(parent, "MilestoneWidths", {kModDialogWidth, 0}, {});
  milestone_widths_ = il2cpp::GcHandle::Strong(widths);
  parent            = widths ? widths->transform() : nullptr;
  return milestone_widths_ && parent && TrackerLabel(parent, font, "Milestone segments", 290)
         && row(kPips, kProgress, 344);
}

bool SettingsTrackerEditor::BuildPanel(unity::Transform* parent, il2cpp::Object* font)
{
  opacity_ = il2cpp::GcHandle::Strong(TrackerLabel(parent, font, "Background opacity", 211));
  slider_  = il2cpp::GcHandle::Strong(AddTrackerSlider(parent, "OpacitySlider", draft_->opacity, 100));
  if (!opacity_ || !slider_)
    return false;
  for (size_t i = kBorder; i <= kArtwork; ++i) {
    const float y = i == kBorder ? 307 : 370;
    if (i == kArtwork) {
      auto* art    = AddDialogPart(parent, "ArtworkRow", {kModDialogWidth, 0}, {});
      artwork_row_ = il2cpp::GcHandle::Strong(art);
      parent       = art ? art->transform() : nullptr;
      if (!artwork_row_ || !parent)
        return false;
    }
    if (!TrackerLabel(parent, font, i == kBorder ? "Border" : "Skin artwork", y, 194))
      return false;
    buttons_[i]   = il2cpp::GcHandle::Strong(
        AddDialogButton(parent, {std::string(kTrackerButtons[i]), "OFF"}, {102, 38}, {kControlX + 104, -y}));
    if (!buttons_[i] || !TrackerMark(parent, {kControlWidth, 1}, {kControlX, -y - 30}, {.33f, .52f, .56f, .6f}))
      return false;
  }
  return true;
}

bool SettingsTrackerEditor::Build(unity::Transform* body, il2cpp::Object* font)
{
  static_assert(kTrackerButtons.size() == kButtons);
  status_ = il2cpp::GcHandle::Strong(
      AddDialogText(body, "PreviewStatus", font, 18, {kControlWidth, 44}, {kControlX, -464}, TrackerAlign::Left));
  auto* caption =
      AddDialogText(body, "SampleTitle", font, 20, {kSampleWidth, 28}, {kSampleX, -18}, TrackerAlign::Center);
  auto* sample = AddDialogPart(body, "TrackerPreview", {kSampleWidth, kSampleHeight}, {kSampleX, -262});
  if (!sample || !caption || !status_ || !AddDialogImage(sample, {0.08f, 0.16f, 0.22f, 1}))
    return false;
  caption->SetText("HUD preview  ·  Sample events");
  sample_  = il2cpp::GcHandle::Strong(sample->transform());
  font_    = il2cpp::GcHandle::Strong(font);
  preview_ = std::make_shared<event_tracker::Hud>();
  constexpr float pitch = (kControlWidth + kButtonGap) / TrackerControls::tabs.size();
  for (size_t i = 0; i < pages_.size(); ++i) {
    const std::string name(TrackerControls::tabs[i]);
    const float       x    = kControlX + (i + .5f) * pitch - (kControlWidth + kButtonGap) / 2;
    auto&             page = pages_[i];
    page.tab   = il2cpp::GcHandle::Strong(AddDialogButton(body, {name, name}, {pitch - kButtonGap, 38}, {x, -171}));
    auto* view = AddDialogPart(body, name + "Options", {kModDialogWidth, 0}, {});
    if (!page.tab || !view)
      return false;
    page.content = il2cpp::GcHandle::Strong(view);
    auto* parent = view->transform();
    if (!page.content || !parent
        || !(TrackerTab(i) == TrackerTab::Panel ? BuildPanel(parent, font) : BuildChoices(parent, font, TrackerTab(i))))
      return false;
  }

  // A click outside the list dismisses it without changing a control underneath.
  // The two pinned pickers and their lists draw above this hit target.
  auto* shield = AddDialogPart(body, "PickerBackdrop", {kModDialogWidth, 490}, {0, -245});
  auto* image  = AddDialogImage(shield, {0, 0, 0, 0});
  auto* toggle = image ? shield->AddComponent<unity::Toggle>() : nullptr;
  if (!toggle)
    return false;
  image->SetRaycastTarget(true);
  toggle->SetTargetGraphic(image);
  backdrop_ = il2cpp::GcHandle::Strong(toggle);
  return backdrop_ && style_.Build(body, font, false) && skin_.Build(body, font, true) && style_.List(body, false)
         && skin_.List(body, true) && Refresh();
}

bool SettingsTrackerEditor::OnCurrentTab(size_t index) const
{
  if (index >= kPosition)
    return controls_.tab == TrackerTab::Pages;
  const auto tab = index < kPips ? TrackerTab::Layout : index < kBorder ? TrackerTab::Progress : TrackerTab::Panel;
  return controls_.tab == tab;
}

bool SettingsTrackerEditor::Enabled(size_t index) const
{
  if (index >= kPosition)
    return draft_->style != EventTrackerStyle::kPhD;
  if (index < kStrip)
    return draft_->style == EventTrackerStyle::kGrouped || draft_->style == EventTrackerStyle::kCards;
  if (index < kRail)
    return draft_->style == EventTrackerStyle::kCards;
  if (index < kPips)
    return draft_->style == EventTrackerStyle::kPhD;
  if (index < kProgress)
    return draft_->ShowMilestoneWidths();
  if (index < kBorder)
    return event_tracker::IsCardStyle(draft_->style);
  return index != kArtwork || draft_->HasArtwork();
}

bool SettingsTrackerEditor::Click(std::string_view id)
{
  const auto it = std::ranges::find(kTrackerButtons, id);
  if (it == kTrackerButtons.end())
    return controls_.Navigate(*draft_, id) && Refresh();
  const size_t i = it - kTrackerButtons.begin();
  if (controls_.picker != TrackerControls::Picker::None || !OnCurrentTab(i) || !Enabled(i))
    return true;
  if (i < kStrip)
    draft_->labels = static_cast<EventTrackerLabels>(i);
  else if (i < kCorners)
    draft_->strip = static_cast<EventTrackerStrip>(i - kStrip);
  else if (i < kRail)
    draft_->rounded = i == kCorners + 1;
  else if (i < kPips)
    draft_->phd_filled = i == kRail + 1;
  else if (i < kProgress)
    draft_->pips = static_cast<EventTrackerPips>(i - kPips);
  else if (i < kBorder)
    draft_->SetProgress(static_cast<EventTrackerTaskProgress>(i - kProgress));
  else if (i == kBorder)
    draft_->border = !draft_->border;
  else if (i == kArtwork)
    draft_->artwork = !draft_->artwork;
  else
    draft_->next_position = EventTrackerNext(i - kPosition);
  return Refresh();
}

bool SettingsTrackerEditor::Refresh()
{
  auto* toggle = backdrop_.Get<unity::Toggle>();
  if (!unity::Alive(toggle))
    return false;
  controls_.SelectVisibleTab(*draft_);
  const auto  visible = [&](TrackerTab tab) { return TrackerControls::Visible(*draft_, tab); };
  const int   tabs    = 2 + int(visible(TrackerTab::Layout)) + int(visible(TrackerTab::Progress));
  const float pitch   = (kControlWidth + kButtonGap) / tabs;
  int         slot    = 0;
  for (size_t i = 0; i < pages_.size(); ++i) {
    auto*      tab    = pages_[i].tab.Get<GenericButtonWidget>();
    auto*      widget = pages_[i].tab.Get<unity::Component>();
    auto*      object = unity::Alive(widget) ? widget->gameObject() : nullptr;
    const bool active = TrackerTab(i) == controls_.tab;
    if (!unity::Alive(tab) || !unity::Alive(object) || !ShowTrackerPart(pages_[i].content, active))
      return false;
    const bool show = visible(TrackerTab(i));
    object->SetActive(show);
    if (!show)
      continue;
    auto* rect = object->GetComponent<unity::RectTransform>();
    if (!unity::Alive(rect))
      return false;
    const float x = kControlX + (slot++ + .5f) * pitch - (kControlWidth + kButtonGap) / 2;
    rect->Place({.5f, .5f}, {.5f, .5f}, {.5f, .5f}, {(pitch - kButtonGap) * 60 / 38, 60}, {x, -171});
    tab->OverrideAppearance(active ? TrackerButton::Primary : TrackerButton::Secondary);
  }
  if (!ShowTrackerPart(label_row_, Enabled(0)) || !ShowTrackerPart(rail_row_, Enabled(kRail))
      || !ShowTrackerPart(card_rows_, Enabled(kStrip)) || !ShowTrackerPart(milestone_widths_, Enabled(kPips))
      || !ShowTrackerPart(artwork_row_, Enabled(kArtwork)) || !ShowTrackerPart(position_row_, Enabled(kPosition)))
    return false;
  const auto picker = controls_.picker;
  auto*      shield = toggle->gameObject();
  if (!unity::Alive(shield))
    return false;
  shield->SetActive(picker != TrackerControls::Picker::None);
  if ((picker != TrackerControls::Picker::None && !toggle->TryCall<"set_isOn", void(bool)>(false))
      || !style_.Show(TrackerControls::styles, size_t(draft_->style), picker == TrackerControls::Picker::Style)
      || !skin_.Show(TrackerControls::skins, size_t(draft_->skin), picker == TrackerControls::Picker::Skin))
    return false;
  const auto progress = draft_->SharedProgress();
  for (size_t i = 0; i < buttons_.size(); ++i) {
    if (!OnCurrentTab(i) || !Enabled(i))
      continue;
    auto* button = buttons_[i].Get<GenericButtonWidget>();
    if (!unity::Alive(button))
      return false;
    const bool selected = i == size_t(draft_->labels) || (i < kProgress && i == kPips + size_t(draft_->pips))
                          || i == kStrip + size_t(draft_->strip) || i == kCorners + size_t(draft_->rounded)
                          || i == kRail + size_t(draft_->phd_filled) || (progress && i == kProgress + size_t(*progress))
                          || (i == kBorder && draft_->border) || (i == kArtwork && draft_->artwork)
                          || i == kPosition + size_t(draft_->next_position);
    button->OverrideAppearance(selected ? TrackerButton::Primary : TrackerButton::Secondary);
    if (i == kBorder || i == kArtwork)
      SetDialogButtonText(button, selected ? "ON" : "OFF");
  }
  return Paint();
}

bool SettingsTrackerEditor::DismissPicker()
{ return controls_.Dismiss() && Refresh(); }

bool SettingsTrackerEditor::ReadControls()
{
  if (controls_.picker != TrackerControls::Picker::None) {
    auto* toggle = backdrop_.Get<unity::Toggle>();
    if (!unity::Alive(toggle))
      return false;
    const auto pressed = toggle->TryCall<"get_isOn", bool()>();
    return pressed && (!pressed.value || DismissPicker());
  }
  bool advance = false;
  if (!preview_ || !preview_->ReadControls(advance))
    return false;
  const bool pages = controls_.tab == TrackerTab::Pages;
  if (!pages && controls_.tab != TrackerTab::Panel)
    return !advance || Paint(true);
  auto* slider = (pages ? rows_slider_ : slider_).Get<SettingsValueSlider>();
  if (!unity::Alive(slider))
    return false;
  const auto value = slider->TryCall<"get_value", float()>();
  const int  maximum = pages ? Config::Ui::kMaxEventTrackerRows : 100;
  if (!value || !std::isfinite(value.value) || value.value < 0 || value.value > maximum)
    return false;
  const int selected = int(std::round(value.value));
  auto&     current  = pages ? draft_->rows : draft_->opacity;
  if (selected == current && !advance)
    return true;
  current = selected;
  return Paint(advance);
}

bool SettingsTrackerEditor::Paint(bool advance)
{
  auto* caption = opacity_.Get<unity::TMP_Text>();
  auto* rows    = rows_label_.Get<unity::TMP_Text>();
  if (!unity::Alive(caption) || !unity::Alive(rows))
    return false;
  if (auto* status = status_.Get<unity::TMP_Text>(); !showing_error_ && unity::Alive(status))
    status->SetText(Hint());
  caption->SetText(std::format("Background opacity  {}%", draft_->opacity));
  rows->SetText(std::format("Events per HUD page  {}", draft_->rows ? std::to_string(draft_->rows) : "Auto"));
  return preview_->Preview(sample_.Get<unity::Transform>(), font_.Get<il2cpp::Object>(), *draft_, advance);
}

std::string_view SettingsTrackerEditor::Hint() const
{
  if (controls_.tab == TrackerTab::Layout && draft_->style == EventTrackerStyle::kPhD)
    return "Filled colors the whole type column.\nThin keeps a stripe beside each label.";
  if (controls_.tab == TrackerTab::Pages && draft_->style == EventTrackerStyle::kPhD)
    return "PhD keeps Next in the header.\nClick the arrow to fold the sample.";
  if (controls_.tab == TrackerTab::Pages)
    return draft_->rows ? "Sample scaled to your limit.\nFewer entries may fit on the HUD."
                        : "Auto fits the preview here and the\nspace above Fleet Commander in game.";
  if (controls_.tab != TrackerTab::Progress) {
    if (draft_->style == EventTrackerStyle::kPhD)
      return "The bar drains over the final 24 hours.";
    return "Apply to use this look on the HUD.";
  }
  if (!draft_->SharedProgress())
    return "Mixed settings. Pick Bar or Count\nto use one mode for all events.";
  return "The gap to #1 can lag.\nCheck standings for updates.";
}

void SettingsTrackerEditor::Status(std::string_view error)
{
  showing_error_ = !error.empty();
  if (auto* status = status_.Get<unity::TMP_Text>(); unity::Alive(status)) {
    status->SetText(showing_error_ ? error : Hint());
    status->SetColor(showing_error_ ? kDialogWarningColor : kDialogTextColor);
  }
  if (auto* apply = ModDialogButtonOf("Save"); unity::Alive(apply))
    apply->OverrideInteractable(error.empty());
}
#endif

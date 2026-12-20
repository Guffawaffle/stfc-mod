// A local Settings draft and a sample of the actual tracker. Only the dialog owner's Apply changes settings.
#include "features/settings_tracker_editor.h"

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
constexpr auto  kTrackerButtons = std::to_array<std::string_view>(
    {"Compact", "Detailed", "Slim", "Grouped", "Cards", "Default", "MJ_Hat", "PhD", "Text", "Badge", "Stripe", "Line",
     "Band", "Square", "Rounded", "Border", "Artwork"});

SettingsValueSlider* AddTrackerOpacity(unity::Transform* body, int32_t percent)
{
  auto* root = AddDialogPart(body, "OpacitySlider", {288, 32}, {kControlX, -380});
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
      || !slider->TryCall<"set_maxValue", void(float)>(100.f) || !slider->TryCall<"set_wholeNumbers", void(bool)>(true)
      || !slider->TryCall<"SetValueWithoutNotify", void(float)>(float(percent)))
    return nullptr;
  root->SetActive(true);
  return slider;
}
} // namespace

bool event_tracker::Hud::Preview(unity::Transform* parent, il2cpp::Object* font,
                                 const mod_settings::TrackerAppearance& draft)
{
  if (!unity::Alive(parent) || !unity::Alive(font))
    return false;
  const bool crest = draft.skin == EventTrackerSkin::kMjHat && draft.artwork;
  if (root_ && style_ == draft.style && skin_ == draft.skin && labels_ == draft.labels && strip_ == draft.strip
      && rounded_ == draft.rounded && crest_ == crest)
    return SetBackground(draft.opacity, draft.border);

  Clear();
  style_     = draft.style;
  skin_      = draft.skin;
  labels_    = draft.labels;
  strip_     = draft.strip;
  rounded_   = draft.rounded;
  crest_     = crest;
  colors_    = Colors(skin_, style_);
  available_ = kSampleHeight - 12;

  // Freeze the clocks so switching options compares identical rows, even with an empty live tracker.
  const auto now    = Clock::now();
  const auto sample = [&](std::string_view type, const char* title, int reached, int total, int left, int minutes,
                          int span = 0) {
    Row row;
    row.type             = type;
    row.title            = title;
    row.reached          = reached;
    row.total            = total;
    row.points_to_next   = left;
    row.milestone_span   = span;
    row.reward           = reached == total ? Reward::Ready : Reward::Pending;
    row.scoring_deadline = now + std::chrono::minutes(minutes);
    if (IsGrouped(style_))
      row.Group(minutes, now);
    return row;
  };
  const std::array rows{sample("BP", "TC Trailblazer", 3, 4, 3000, 342, 12'000),
                        sample("SMS", "Command Mobilization", 3, 4, 520600, 342, 520600),
                        sample("SMS", "Winter Trivia", 0, 1, 100, 342, 200),
                        sample("AMS", "Mission Key Hunter", 2, 4, 121, 342, 200),
                        sample("DAILY", "Q's Gauntlet", 75, 125, 50, 680),
                        sample("AT", "G6 UC Ore", 1304, 5216, 3912, 740),
                        sample("SMS", "Ticketed Event: Ore Miner", 4, 4, 0, 1440)};
  if (!CreatePanel(parent, font, nullptr, rows.size(), rows.size()) || !SetBackground(draft.opacity, draft.border))
    return false;
  root_.Get<unity::GameObject>()->SetActive(true);
  bool layout = true;
  for (size_t i = 0; i < rows.size(); ++i) {
    auto& line = lines_[i];
    line.object.Get<unity::GameObject>()->SetActive(true);
    if (IsGrouped(style_))
      line.group = event_follow::GroupAt(rows, i, style_ == Style::kCards);
    if (!Update(line, rows[i], now, layout))
      return false;
  }
  float height = 0;
  if (!PlaceRows(rows.size(), height))
    return false;
  const float extra = crest ? CrestSize() - 4 : 0;
  const float scale = std::min({1.f, (kSampleWidth - 12) / (kWidth + extra), available_ / height});
  auto*       rect  = rect_.Get<unity::RectTransform>();
  rect->Place({.5f, .5f}, {.5f, .5f}, {.5f, .5f}, {kWidth, height}, {extra * scale / 2, 0});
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

bool SettingsTrackerEditor::Build(unity::Transform* body, il2cpp::Object* font)
{
  using Align        = unity::TMP_Text::Alignment;
  const auto heading = [&](std::string_view name, float y, float width = kControlWidth) {
    auto* text =
        AddDialogText(body, name, font, 20, {width, 26}, {kControlX + (width - kControlWidth) / 2, -y}, Align::Left);
    if (text)
      text->SetText(name);
    return text;
  };
  if (!heading("Style", 16) || !heading("Skin", 125) || !heading("Labels · Grouped & Cards", 193))
    return false;
  opacity_ = il2cpp::GcHandle::Strong(heading("Background opacity", 347));
  slider_  = il2cpp::GcHandle::Strong(AddTrackerOpacity(body, draft_->opacity));
  status_  = il2cpp::GcHandle::Strong(
      AddDialogText(body, "PreviewStatus", font, 18, {kControlWidth, 44}, {kControlX, -464}, Align::Left));
  auto* caption = AddDialogText(body, "SampleTitle", font, 20, {kSampleWidth, 28}, {kSampleX, -18}, Align::Center);
  auto* sample  = AddDialogPart(body, "TrackerPreview", {kSampleWidth, kSampleHeight}, {kSampleX, -262});
  if (!sample || !caption || !opacity_ || !slider_ || !status_ || !AddDialogImage(sample, {0.08f, 0.16f, 0.22f, 1}))
    return false;
  caption->SetText("HUD preview  ·  Sample events");
  sample_        = il2cpp::GcHandle::Strong(sample->transform());
  font_          = il2cpp::GcHandle::Strong(font);
  preview_       = std::make_shared<event_tracker::Hud>();
  const auto row = [&](size_t first, size_t count, float y, std::string_view title = {}) {
    const size_t skip  = title.empty() ? 0 : 1;
    const float  pitch = (kControlWidth + kButtonGap) / (count + skip);
    const float  width = pitch - kButtonGap;
    if (skip && !heading(title, y, width))
      return false;
    for (size_t i = 0; i < count; ++i) {
      const std::string id(kTrackerButtons[first + i]);
      const float       x      = kControlX - (kControlWidth - width) / 2 + (skip + i) * pitch;
      auto*             button = AddDialogButton(body, {id, id}, {width, 36.f}, {x, -y});
      buttons_[first + i]      = il2cpp::GcHandle::Strong(button);
      if (!buttons_[first + i])
        return false;
    }
    return true;
  };
  static_assert(kTrackerButtons.size() == kArtwork + 1);
  return row(0, 2, 49) && row(2, kSkin - 2, 90) && row(kSkin, kLabels - kSkin, 158)
         && row(kLabels, kStrip - kLabels, 226) && row(kStrip, kCorners - kStrip, 270, "Time strip")
         && row(kCorners, kBorder - kCorners, 311, "Corners") && row(kBorder, 2, 419) && Refresh();
}

bool SettingsTrackerEditor::Enabled(size_t index) const
{
  if (index >= kLabels && index < kStrip)
    return event_tracker::IsGrouped(draft_->style);
  if (index >= kStrip && index < kBorder)
    return draft_->style == EventTrackerStyle::kCards;
  return index != kArtwork || draft_->skin == EventTrackerSkin::kMjHat;
}

bool SettingsTrackerEditor::Click(std::string_view id)
{
  const auto it = std::ranges::find(kTrackerButtons, id);
  if (it == kTrackerButtons.end())
    return false;
  const size_t i = it - kTrackerButtons.begin();
  if (!Enabled(i))
    return true;
  if (i < kSkin)
    draft_->style = static_cast<EventTrackerStyle>(i);
  else if (i < kLabels)
    draft_->skin = static_cast<EventTrackerSkin>(i - kSkin);
  else if (i < kStrip)
    draft_->labels = static_cast<EventTrackerLabels>(i - kLabels);
  else if (i < kCorners)
    draft_->strip = static_cast<EventTrackerStrip>(i - kStrip);
  else if (i < kBorder)
    draft_->rounded = i == kCorners + 1;
  else if (i == kBorder)
    draft_->border = !draft_->border;
  else if (i == kArtwork)
    draft_->artwork = !draft_->artwork;
  return Refresh();
}

bool SettingsTrackerEditor::Refresh()
{
  for (size_t i = 0; i < buttons_.size(); ++i) {
    auto* button = buttons_[i].Get<GenericButtonWidget>();
    if (!unity::Alive(button))
      return false;
    const bool enabled  = Enabled(i);
    const bool selected = i == size_t(draft_->style) || i == kSkin + size_t(draft_->skin)
                          || i == kLabels + size_t(draft_->labels) || i == kStrip + size_t(draft_->strip)
                          || i == kCorners + size_t(draft_->rounded) || (i == kBorder && draft_->border)
                          || (i == kArtwork && draft_->artwork);
    using Appearance    = GenericButtonContext::Appearance;
    button->OverrideAppearance(enabled && selected ? Appearance::Primary : Appearance::Secondary);
    button->OverrideInteractable(enabled);
    if (i >= kBorder)
      SetDialogButtonText(button, std::format("{} {}", kTrackerButtons[i], enabled && selected ? "ON" : "OFF"));
  }
  return Paint();
}

bool SettingsTrackerEditor::ReadOpacity()
{
  auto* slider = slider_.Get<SettingsValueSlider>();
  if (!unity::Alive(slider))
    return false;
  const auto value = slider->TryCall<"get_value", float()>();
  if (!value || !std::isfinite(value.value) || value.value < 0 || value.value > 100)
    return false;
  const int percent = int(std::round(value.value));
  if (percent == draft_->opacity)
    return true;
  draft_->opacity = percent;
  return Paint();
}

bool SettingsTrackerEditor::Paint()
{
  auto* caption = opacity_.Get<unity::TMP_Text>();
  if (!unity::Alive(caption))
    return false;
  caption->SetText(std::format("Background opacity  {}%", draft_->opacity));
  return preview_->Preview(sample_.Get<unity::Transform>(), font_.Get<il2cpp::Object>(), *draft_);
}

void SettingsTrackerEditor::Status(std::string_view error)
{
  if (auto* status = status_.Get<unity::TMP_Text>(); unity::Alive(status)) {
    status->SetText(error.empty() ? "Apply to use this look on the HUD." : error);
    status->SetColor(error.empty() ? kDialogTextColor : kDialogWarningColor);
  }
  if (auto* apply = ModDialogButtonOf("Save"); unity::Alive(apply))
    apply->OverrideInteractable(error.empty());
}
#endif

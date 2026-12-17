// Show the current event's progress above the reward buttons (ui.show_event_milestones).
#include "features/event_milestones.h"
#include "config.h"
#include "features/features.h"
#include "game/server.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace
{
namespace milestones           = event_milestones;
constexpr auto kMilestoneLabel = "STFCModEventMilestones";

// The native footer starts 145 canvas units above the screen bottom for both button layouts.
constexpr float kMilestoneFooterTop = 145;
constexpr float kMilestoneRowHeight = 52;

struct MilestoneRow {
  il2cpp::GcHandle screen;
  il2cpp::GcHandle label;
  il2cpp::GcHandle viewport;
  float            original_bottom = 0;

  void Restore()
  {
    if (!viewport)
      return;
    auto*      list = viewport.Get<unity::RectTransform>();
    const auto live = unity::TryAlive(list);
    if (!live)
      return;
    if (live.value) {
      const auto bottom = list->TryCall<"get_offsetMin", unity::Vector2>();
      if (!bottom || !std::isfinite(bottom.value.x) || !std::isfinite(bottom.value.y))
        return;
      // Keep any intervening native layout change and the current horizontal inset.
      if (std::abs(bottom.value.y - (original_bottom + kMilestoneRowHeight)) < 0.01f
          && !list->TryCall<"set_offsetMin", void(unity::Vector2)>(unity::Vector2{bottom.value.x, original_bottom}))
        return;
    }
    viewport.Reset();
  }

  bool Reserve(unity::RectTransform* list)
  {
    if (viewport || !unity::Alive(list) || !(list->rect().height > kMilestoneRowHeight))
      return false;
    const auto bottom = list->TryCall<"get_offsetMin", unity::Vector2>();
    if (!bottom || !std::isfinite(bottom.value.x) || !std::isfinite(bottom.value.y))
      return false;
    viewport        = il2cpp::GcHandle::Strong(list);
    original_bottom = bottom.value.y;
    return viewport
           && list->TryCall<"set_offsetMin", void(unity::Vector2)>(
               unity::Vector2{bottom.value.x, original_bottom + kMilestoneRowHeight});
  }
};

// Keep one label per open screen. A failed name lookup must never create a second one.
auto& milestone_rows = *new std::vector<MilestoneRow>;

void ClearMilestoneRow(AnimatedRewardsScreenViewController* screen, bool release)
{
  for (auto& row : milestone_rows) {
    const bool current = row.screen.Get() == screen;
    if (!current && row.label) {
      const auto live = unity::TryAlive(row.screen.Get());
      if (!live || live.value)
        continue;
    }
    if (auto* object = row.label.Get<unity::GameObject>()) {
      if (!object->TryCall<"SetActive">(false) || release || !current) {
        unity::Destroy(object);
        row.label.Reset();
      }
    }
    // Keep failed restores for a retry. Never take a second inset while the first is pending.
    row.Restore();
  }
  std::erase_if(milestone_rows, [](const MilestoneRow& row) { return !row.viewport && !row.label; });
}

MilestoneRow* RowForMilestones(AnimatedRewardsScreenViewController* screen)
{
  for (auto& row : milestone_rows)
    if (row.screen.Get() == screen)
      return row.viewport ? nullptr : &row;
  auto owner = il2cpp::GcHandle::Weak(screen);
  if (!owner)
    return nullptr;
  return &milestone_rows.emplace_back(MilestoneRow{std::move(owner), {}, {}});
}

std::optional<milestones::Progress> ReadMilestones(GenericRewardContext* context, bool log)
{
  // Claim All carries a list. Only a single event with its own TournamentManager claim is unambiguous.
  auto* data  = context ? context->ClaimData() : nullptr;
  auto* event = data ? data->As<EventModel>() : nullptr;
  auto* owner = event ? context->TournamentOwner() : nullptr;
  if (!unity::Alive(owner) || !event->HasVisibleMilestones())
    return {};

  auto*      rank    = event->LocalRank();
  auto*      tiers   = event->Tiers();
  const auto score   = rank ? rank->TryScore() : il2cpp::CallResult<double>{};
  const auto count   = tiers ? tiers->Count() : 0;
  const auto claimed = owner->ClaimedMilestoneCount();
  if (log)
    spdlog::info("[EventMilestones] tiers={} claimed={} score_available={}", count, claimed, score.succeeded);
  if (!score || count < 2 || claimed < 1 || claimed > count)
    return {};

  std::vector<int64_t> thresholds;
  thresholds.reserve(count);
  for (int32_t i = 0; i < count; ++i) {
    auto* item = (*tiers)[i];
    auto* tier = item ? item->As<EventReward>() : nullptr;
    if (!tier)
      return {};
    const auto high = tier->TryHighScore();
    // The native claim skips missing reward lists, which would make a range inferred from the count unsafe.
    if (!high || (score.value >= high.value && !tier->HasRewardList()))
      return {};
    thresholds.push_back(high.value);
  }
  return milestones::Resolve(thresholds, score.value, claimed);
}

std::string MilestoneText(const milestones::Progress& progress)
{
  const auto milestone = progress.first == progress.reached
                             ? fmt::format("Milestone {} of {}", progress.reached, progress.total)
                             : fmt::format("Milestones {}–{} of {}", progress.first, progress.reached, progress.total);
  const auto status    = progress.reached == progress.total
                             ? "All milestones reached"
                             : fmt::format("{} {} to next milestone", fmt::group_digits(progress.points_to_next),
                                           progress.points_to_next == 1 ? "point" : "points");
  return fmt::format("<b><color=#FFE098>{}</color></b>  ·  {}", milestone, status);
}

bool ShowMilestones(unity::Transform* parent, MilestoneRow& row, unity::TMP_Text* subtitle,
                    const milestones::Progress& progress)
{
  auto* object = row.label.Get<unity::GameObject>();
  auto* label  = object ? object->GetComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!object) {
    auto* rect   = unity::CreateUiObject(kMilestoneLabel, parent, row.label);
    object       = row.label.Get<unity::GameObject>();
    auto* layout = rect && object ? object->AddComponent<unity::LayoutElement>() : nullptr;
    if (layout && layout->ExcludeFromLayout() && rect->parent() == parent)
      label = object->AddComponent<unity::TextMeshProUGUI>();
    if (!label || !label->TryCall<"set_raycastTarget">(false))
      return false;
    // Keep progress above the button bar, independent of both the animated title and the Next counter.
    rect->Place({0.05f, 0}, {0.95f, 0}, {0.5f, 0.5f}, {0, 40}, {0, kMilestoneFooterTop + kMilestoneRowHeight / 2});
    if (auto* font = subtitle ? subtitle->font() : nullptr)
      label->SetFont(font);
    label->SetFontSize(30);
    label->SetRichText(true);
    if (label->TryCall<"set_fontSizeMin">(18.0f) && label->TryCall<"set_fontSizeMax">(30.0f))
      label->SetEnableAutoSizing(true);
    label->SetAlignment(unity::TMP_Text::Alignment::Center);
    label->SetColor({1, 1, 1, 1});
    label->SetEnableWordWrapping(false);
  }
  return label && label->TryCall<"set_text">(il2cpp::NewString(MilestoneText(progress)))
         && object->TryCall<"SetActive">(true);
}

void AnimatedRewardsScreenViewController_SetNextRewardVisuals_Hook(auto                                 original,
                                                                   AnimatedRewardsScreenViewController* _this)
{
  original(_this);
  // This runs for the first reward and each subsequent event, including the last Collect-only page.
  // Clear a reused page before any early return. The native Remaining value counts other events.
  ClearMilestoneRow(_this, false);
  const auto& config = Config::Get();
  const bool  log    = config.diagnostics.event_milestones;
  if (!config.ui.show_event_milestones) {
    if (log)
      spdlog::info("[EventMilestones] skipped display disabled");
    return;
  }
  auto*      component = _this->As<unity::Component>();
  auto*      parent    = component ? component->transform() : nullptr;
  const auto progress  = ReadMilestones(_this->CanvasContext(), log);
  if (!progress || !parent) {
    if (log)
      spdlog::info("[EventMilestones] skipped progress_available={} screen_available={}", progress.has_value(),
                   parent != nullptr);
    return;
  }
  auto*      localizer = _this->Subtitle();
  auto*      target    = unity::Alive(localizer) ? localizer->Target() : nullptr;
  auto*      subtitle  = unity::Alive(target) ? target->As<unity::TMP_Text>() : nullptr;
  auto*      list      = _this->RewardsViewport();
  auto*      row       = list && list != parent ? RowForMilestones(_this) : nullptr;
  const bool shown     = row && row->Reserve(list) && ShowMilestones(parent, *row, subtitle, *progress);
  if (!shown && row)
    ClearMilestoneRow(_this, true);
  if (log)
    spdlog::info("[EventMilestones] first={} reached={} total={} points_to_next={} shown={}", progress->first,
                 progress->reached, progress->total, progress->points_to_next, shown);
}

void AnimatedRewardsScreenViewController_OnAboutToReleaseCanvasContext_Hook(auto original,
                                                                            AnimatedRewardsScreenViewController* _this)
{
  ClearMilestoneRow(_this, true);
  original(_this);
}

bool InstallEventMilestones()
{
  using Screen       = AnimatedRewardsScreenViewController;
  const auto method  = Screen::Class::Method<void()>("SetNextRewardVisuals");
  const auto release = Screen::Class::Method<void()>("OnAboutToReleaseCanvasContext");
  if (!method || method.Info()->klass != Screen::Class::Raw() || !release
      || release.Info()->klass != Screen::Class::Raw())
    return false;
  il2cpp::HookSet hooks("EventMilestones");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(method), AnimatedRewardsScreenViewController_SetNextRewardVisuals_Hook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(release),
                  AnimatedRewardsScreenViewController_OnAboutToReleaseCanvasContext_Hook);
  return hooks.Commit();
}
} // namespace

const Feature kEventMilestones{"EventMilestones", &Config::Patches::eventmilestonehooks, InstallEventMilestones};

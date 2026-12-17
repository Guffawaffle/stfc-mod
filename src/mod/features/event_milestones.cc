// Event progress on Milestone Achieved (ui.show_event_milestones) and event groups (ui.show_event_bucket_summaries).
#include "features/event_milestones.h"
#include "config.h"
#include "features/features.h"
#include "game/inventory.h"
#include "game/server.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <thread>
#include <unordered_set>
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

std::optional<milestones::Standing> ReadStanding(EventModel* event, std::optional<int32_t> claimed, bool log)
{
  auto*      rank  = event->LocalRank();
  auto*      tiers = event->Tiers();
  const auto score = rank ? rank->TryScore() : il2cpp::CallResult<double>{};
  const auto count = tiers ? tiers->Count() : 0;
  if (log && claimed)
    spdlog::info("[EventMilestones] tiers={} claimed={} score_available={}", count, *claimed, score.succeeded);
  if (!score || count < 2 || (claimed && (*claimed < 1 || *claimed > count)))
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
    if (!high || (claimed && score.value >= high.value && !tier->HasRewardList()))
      return {};
    thresholds.push_back(high.value);
  }
  return milestones::Measure(thresholds, score.value);
}

std::optional<milestones::Progress> ReadMilestones(GenericRewardContext* context, bool log)
{
  // Claim All carries a list. Only a single event with its own TournamentManager claim is unambiguous.
  auto* data  = context ? context->ClaimData() : nullptr;
  auto* event = data ? data->As<EventModel>() : nullptr;
  auto* owner = event ? context->TournamentOwner() : nullptr;
  if (!unity::Alive(owner) || !event->HasVisibleMilestones())
    return {};
  const auto claimed  = owner->ClaimedMilestoneCount();
  const auto standing = ReadStanding(event, claimed, log);
  return standing ? milestones::Resolve(*standing, claimed) : std::nullopt;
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

// --- Event group summaries ---

using MilestoneCard = TournamentSelectionCarouselWidget;

// Only log a numeric key for relating two observations of the same event and round.
void LogMilestoneScore(EventModel* event, EventSchedule* schedule, const std::string& id, const char* source)
{
  auto*      rank  = event->LocalRank();
  const auto start = schedule->TryStartTime();
  const auto score = rank ? rank->TryScore() : il2cpp::CallResult<double>{};
  if (!start || !start.value.data || !score || !std::isfinite(score.value) || score.value < 0 || id.empty())
    return;
  const auto token = std::hash<std::string>{}(id) ^ start.value.data;
  spdlog::info("[EventMilestones] source={} event={:016x} score={}", source, token, score.value);
}

struct BucketSummary {
  int32_t claimable      = 0;
  int32_t unfinished     = 0;
  bool    progress_known = true;

  std::string Hint() const
  {
    if (claimable)
      return fmt::format("{} to claim", claimable);
    if (progress_known && unfinished)
      return fmt::format("{} with milestones left", unfinished);
    return {};
  }
};

std::optional<BucketSummary> SummarizeEvents(TournamentGroup::Events* events, bool log)
{
  const auto count = events ? events->Count() : 0;
  if (count <= 0)
    return {};
  BucketSummary                   summary;
  std::unordered_set<std::string> seen;
  for (int32_t i = 0; i < count; ++i) {
    auto* item     = (*events)[i];
    auto* event    = item ? item->As<EventModel>() : nullptr;
    auto* schedule = event ? event->Schedule() : nullptr;
    if (!schedule)
      return {};
    const auto id = event->ConfigId();
    if (id.empty() || !seen.insert(id).second)
      return {};

    // The game's Claim button can still be available after scoring closes. Count events, never tiers.
    const auto ready = MilestoneCard::TryClaimable(event);
    if (!ready)
      return {};
    if (ready.value)
      ++summary.claimable;
    const auto joined = schedule->TryJoined();
    if (!joined) {
      summary.progress_known = false;
      continue;
    }
    if (!joined.value)
      continue;
    const auto eligible = event->TryScoringMilestones();
    if (!eligible) {
      summary.progress_known = false;
      continue;
    }
    if (!eligible.value)
      continue;
    if (log)
      LogMilestoneScore(event, schedule, id, "group");
    // Single-step events are outside the multi-step milestone summary.
    auto* tiers = event->Tiers();
    if (tiers && tiers->Count() == 1)
      continue;
    const auto progress = ReadStanding(event, std::nullopt, false);
    if (!progress)
      summary.progress_known = false;
    else if (progress->reached < progress->total)
      ++summary.unfinished;
  }
  return summary;
}

bool SetCardProgressText(il2cpp::Object* label, const std::string& text)
{
  auto* value = il2cpp::NewString(text);
  return value && label->TryCall<"set_text", void(Il2CppString*)>(value);
}

// Only extend the native event count. Leave the localized source, button state, timers and card layout alone.
struct MilestoneCardText {
  il2cpp::GcHandle card;
  il2cpp::GcHandle label;
  std::string      native;
  std::string      displayed;

  bool Restore() const
  {
    auto*      target = label.Get<il2cpp::Object>();
    const auto live   = unity::TryAlive(target);
    if (!live || !live.value)
      return live.succeeded;
    const auto current = target->TryCall<"get_text", Il2CppString*>();
    // Never undo a newer native write, including on a recycled card.
    return current && (il2cpp::ToUtf8(current.value) != displayed || SetCardProgressText(target, native));
  }
};

auto& milestone_card_texts = *new std::vector<MilestoneCardText>;

bool ClearCardMilestones(MilestoneCard* card)
{
  bool cleared = true;
  std::erase_if(milestone_card_texts, [&](const MilestoneCardText& text) {
    auto* owner = text.card.Get<MilestoneCard>();
    if (owner != card) {
      const auto live = unity::TryAlive(owner);
      return live && !live.value;
    }
    cleared = text.Restore();
    return cleared;
  });
  return cleared;
}

bool ShowCardMilestones(MilestoneCard* card, const std::string& progress)
{
  auto* label = card->EventCountText();
  if (!label)
    return false;
  auto* rect = label->Get<"rectTransform", unity::RectTransform*>();
  if (!unity::Alive(rect))
    return false;
  const auto bounds = rect->rect();
  const auto count  = label->TryCall<"get_text", Il2CppString*>();
  if (!count || !count.value || !std::isfinite(bounds.width) || !std::isfinite(bounds.height) || bounds.width <= 0
      || bounds.height <= 0)
    return false;
  auto native = il2cpp::ToUtf8(count.value);
  if (native.empty())
    return false;
  auto              displayed = fmt::format("{}  ·  {}", native, progress);
  MilestoneCardText text{il2cpp::GcHandle::Weak(card), il2cpp::GcHandle::Weak(label), std::move(native),
                         std::move(displayed)};
  if (!text.card || !text.label)
    return false;
  const auto& owned = milestone_card_texts.emplace_back(std::move(text));
  if (SetCardProgressText(label, owned.displayed)) {
    const auto width  = label->TryCall<"get_preferredWidth", float()>();
    const auto height = label->TryCall<"get_preferredHeight", float()>();
    if (width && height && width.value > 0 && width.value <= bounds.width && height.value > 0
        && height.value <= bounds.height)
      return true;
  }
  ClearCardMilestones(card);
  return false;
}

void TournamentSelectionCarouselWidget_SetWidgetData_Hook(auto original, MilestoneCard* _this)
{
  const bool cleared = ClearCardMilestones(_this);
  original(_this);
  const auto& config = Config::Get();
  if (!cleared || !config.ui.show_event_bucket_summaries)
    return;
  auto* bucket = _this->EventsBucket();
  if (!bucket) {
    if (config.diagnostics.event_milestones)
      spdlog::info("[EventBucketSummaries] skipped non-group or unavailable Events context");
    return;
  }
  auto*      events  = bucket->DirectEvents();
  const auto summary = SummarizeEvents(events, config.diagnostics.event_milestones);
  const auto hint    = summary ? summary->Hint() : std::string{};
  const bool shown   = !hint.empty() && ShowCardMilestones(_this, hint);
  if (config.diagnostics.event_milestones)
    spdlog::info("[EventBucketSummaries] count={} claimable={} unfinished={} shown={}", events ? events->Count() : 0,
                 summary ? summary->claimable : -1, summary && summary->progress_known ? summary->unfinished : -1,
                 shown);
}

void TournamentSelectionCarouselWidget_OnAboutToReleaseContext_Hook(auto original, MilestoneCard* _this)
{
  ClearCardMilestones(_this);
  original(_this);
}

// The client batches notifications on its own tick. Never refresh an event or retain a managed model here.
std::thread::id milestone_game_thread;

void TournamentsEventContainer_AddToScoreChanged_Hook(auto original, TournamentsEventContainer* _this,
                                                      ServerManagedReference* tournament)
{
  original(_this, tournament);
  if (std::this_thread::get_id() != milestone_game_thread || !Config::Get().diagnostics.event_milestones)
    return;
  auto* sections = Hub::Sections();
  if (!sections)
    return;
  const auto changing = sections->TryIsSectionChangeInProgress();
  if (!changing || changing.value || !Hub::IsInSystemOrGalaxyOrStarbase(sections->CurrentSection()))
    return;
  auto* event    = tournament ? tournament->As<EventModel>() : nullptr;
  auto* schedule = event ? event->Schedule() : nullptr;
  if (schedule && event->HasVisibleMilestones())
    LogMilestoneScore(event, schedule, event->ConfigId(), "play");
}

bool InstallEventScoreDiagnostics()
{
  using Container   = TournamentsEventContainer;
  const auto method = Container::Class::Method<void(ServerManagedReference*)>("AddToScoreChanged");
  if (!method || method.Info()->klass != Container::Class::Raw())
    return false;
  milestone_game_thread = std::this_thread::get_id();
  il2cpp::HookSet hooks("EventScoreDiagnostics");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(method), TournamentsEventContainer_AddToScoreChanged_Hook);
  return hooks.Commit();
}

bool InstallEventBucketSummaries()
{
  const auto method  = MilestoneCard::Class::Method<void()>("SetWidgetData");
  const auto release = MilestoneCard::Class::Method<void()>("OnAboutToReleaseContext");
  if (!method || method.Info()->klass != MilestoneCard::Class::Raw() || !release
      || release.Info()->klass != MilestoneCard::Class::Raw())
    return false;
  il2cpp::HookSet hooks("EventBucketSummaries");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(method), TournamentSelectionCarouselWidget_SetWidgetData_Hook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(release), TournamentSelectionCarouselWidget_OnAboutToReleaseContext_Hook);
  return hooks.Commit();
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
const Feature kEventBucketSummaries{"EventBucketSummaries", &Config::Patches::eventmilestonehooks,
                                    InstallEventBucketSummaries};
const Feature kEventScoreDiagnostics{"EventScoreDiagnostics", &Config::Patches::eventmilestonehooks,
                                     InstallEventScoreDiagnostics};

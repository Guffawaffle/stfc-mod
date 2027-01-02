// Event progress on Milestone Achieved, groups and the map (ui.show_event_milestones, show_event_bucket_summaries,
// show_event_tracker, event_tracker_style, event_tracker_skin, event_tracker_labels, event_tracker_artwork,
// event_tracker_strip, event_tracker_rounded, event_tracker_pips,
// event_tracker_daily_progress, event_tracker_at_progress,
// event_tracker_background_opacity, event_tracker_border, event_tracker_rows, event_tracker_next_position,
// event_tracker_soonest_first, event_tracker_days, event_tracker_hide_completed, event_tracker_alliance_task
// event_tracker_keep_on_target and shortcuts.toggle_event_tracker).
#include "features/event_milestones.h"
#include "config.h"
#include "embedded_mj_hat.h"
#include "features/checkbox.h"
#include "features/event_follow_menu.h"
#include "features/event_meta.h"
#include "features/event_refresh.h"
#include "features/event_score_log.h"
#include "features/event_scores.h"
#include "features/event_tracker_hud.h"
#include "features/event_tracker_startup.h"
#include "features/features.h"
#include "features/idle_search.h"
#include "frame.h"
#include "game/daily_goal_scroll.h"
#include "game/event_leaderboard.h"
#include "game/event_list.h"
#include "game/event_names.h"
#include "game/event_tooltip.h"
#include "game/event_tracker_cache.h"
#include "game/event_tracker_loading.h"
#include "game/hyperthermic_decay.h"
#include "game/inventory.h"
#include "game/missions.h"
#include "game/server.h"
#include "game/ui.h"
#include "mod_state.h"
#include "shortcuts.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <map>
#include <ratio>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{
// Plain sprites keep the same geometry in the Settings and HUD canvases. Reuse
// the small source textures across all rows, pages and opacity changes.
template <size_t N> struct TrackerArt {
  il2cpp::GcHandle                texture;
  std::array<il2cpp::GcHandle, N> pieces;

  std::array<unity::Sprite*, N> Load(int width, int height, const std::array<unity::Rect, N>& areas, auto pixels)
  {
    auto* source = texture.Get<unity::Texture2D>();
    if (!unity::Alive(source)) {
      pieces  = {};
      texture = il2cpp::GcHandle::Strong(unity::Texture2D::FromRgba32(width, height, pixels()));
      source  = texture.Get<unity::Texture2D>();
      if (!unity::Alive(source)) {
        spdlog::warn("[EventTracker] Could not create the {}x{} background texture", width, height);
        return {};
      }
      // A repeating texture can bleed the bright top edge onto the bottom at fractional HUD scales.
      enum class TextureWrapMode : int32_t { Clamp = 1 };
      if (!source->TryCall<"set_wrapMode">(TextureWrapMode::Clamp))
        spdlog::warn("[EventTracker] Could not clamp the {}x{} texture edges", width, height);
    }
    std::array<unity::Sprite*, N> sprites{};
    for (size_t i = 0; i < N; ++i) {
      if (!unity::Alive(pieces[i].Get()))
        pieces[i] = il2cpp::GcHandle::Strong(unity::Sprite::Create(source, areas[i], {0.5f, 0.5f}));
      sprites[i] = pieces[i].template Get<unity::Sprite>();
      if (!unity::Alive(sprites[i])) {
        spdlog::warn("[EventTracker] Could not create background sprite {} of {}", i + 1, N);
        return {};
      }
    }
    return sprites;
  }
};
} // namespace

event_tracker::Hud::PanelSprites event_tracker::Hud::PanelArtwork(bool border) const
{
  const bool   rounded = style_ == Style::kCards && rounded_;
  static auto& cache   = *new std::map<std::tuple<EventTrackerSkin, Style, bool, bool>, TrackerArt<3>>;
  auto&        art     = cache[{skin_, style_, border, rounded}];
  if (PhD()) {
    constexpr std::array<unity::Rect, 3> layers{{
        {kPhDBaseX, 1, 1, kPhDGlow},
        {kPhDGlowX, 1, kPhDBody, kPhDGlow},
        {kPhDEdgeX, 1, 1, kPhDGlow},
    }};
    return art.Load(kPhDArtWidth, kPhDArtHeight, layers, [=, this] { return PhDPanelPixels(skin_, border); });
  }
  constexpr std::array<unity::Rect, 3> areas{{
      {0, 0, kPanelPixels, kCardCap},
      {0, kCardCap, kPanelPixels, kPanelSampleHeight - 2 * kCardCap},
      {0, kPanelSampleHeight - kCardCap, kPanelPixels, kCardCap},
  }};
  return art.Load(kPanelPixels, kPanelSampleHeight, areas,
                  [&] { return BackgroundPixels(colors_.background, colors_.border, rounded, border); });
}

unity::Sprite* event_tracker::Hud::TabSprite(bool urgent) const
{
  if (PhD()) {
    static auto& frames = *new std::map<std::pair<EventTrackerSkin, PhDFoot>, TrackerArt<1>>;
    const auto   foot   = style_ == Style::kPhDClassic ? PhDFoot::Classic : filled_ ? PhDFoot::Filled : PhDFoot::Thin;
    return frames[{skin_, foot}].Load(kPhDWidth, kPhDElbow, {{{0, 0, kPhDWidth, kPhDElbow}}},
                                      [this, foot] { return PhDFramePixels(skin_, foot); })[0];
  }
  static auto& cache = *new std::map<std::tuple<EventTrackerStrip, bool, bool, bool>, TrackerArt<1>>;
  const auto   width = TabWidth(strip_);
  auto&        art   = cache[{strip_, rounded_, GreenBand(), urgent}];
  return art.Load(width, int(kCardClock), {{{0, 0, float(width), kCardClock}}}, [&] {
    if (!GreenBand())
      return TabPixels(strip_, rounded_);
    return GreenBandPixels(rounded_, colors_.description, colors_.border,
                           urgent ? colors_.urgent : colors_.description);
  })[0];
}

unity::Sprite* event_tracker::Hud::FoldSprite(FoldArt piece) const
{
  static auto& cache   = *new std::map<std::tuple<EventTrackerSkin, FoldArt, bool>, TrackerArt<1>>;
  const bool   classic = style_ == Style::kPhDClassic && (piece == FoldArt::Header || piece == FoldArt::HeaderNext);
  auto&        art     = cache[{skin_, piece, classic}];
  const auto   size  = FoldSize(piece);
  return art.Load(2 * size.width, 2 * size.height, {{{0, 0, 2.f * size.width, 2.f * size.height}}},
                  [this, piece, classic] { return FoldPixels(piece, skin_, classic); })[0];
}

unity::Sprite* event_tracker::Hud::MjHatSprite()
{
  // Share one embedded image and decoded sprite between Settings and the HUD, even across panel rebuilds.
  static auto& crest = *new unity::ImageAsset;
  return crest.Load(g_embeddedMjHat, g_embeddedMjHat_SIZE) ? crest.Sprite() : nullptr;
}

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

// Confine borrowed objects and failed reads to this delivery. A later notification for the
// same event starts fresh even if it occurs in the same frame.
struct EventRead {
  explicit EventRead(EventModel* model)
      : event(model)
  {
  }
  EventRead(const EventRead&) = delete;
  EventModel* const event;
  bool              rejected_score = false;

  std::optional<int64_t> NativeId()
  {
    return native_id.Read([&]() -> std::optional<int64_t> {
      const auto value = event->TryEventId();
      if (!value || !value.value)
        return {};
      return value.value;
    });
  }

  const std::string& Id()
  {
    return id.Read([&] { return event->ConfigId(); });
  }
  EventSchedule* Schedule()
  {
    return schedule.Read([&] { return event->Schedule(); });
  }
  auto Start()
  {
    return start.Read([&] { return FromSchedule(&EventSchedule::TryStartTime); });
  }
  auto End()
  {
    return end.Read([&] { return FromSchedule(&EventSchedule::TryEndTime); });
  }
  auto Joined()
  {
    return joined.Read([&] { return FromSchedule(&EventSchedule::TryJoined); });
  }
  auto Eligible()
  {
    return eligible.Read([&] { return event->TryScoringMilestones(); });
  }
  auto Score()
  {
    return score.Read([&] {
      auto* rank = event->LocalRank();
      return rank ? rank->TryScore() : il2cpp::CallResult<double>{};
    });
  }
  auto Tiers()
  {
    return tiers.Read([&] { return event->Tiers(); });
  }
  int32_t TierCount()
  {
    return count.Read([&] { return Tiers() ? Tiers()->Count() : 0; });
  }
  const std::optional<milestones::Standing>& Standing();

private:
  template <typename T> T FromSchedule(T (EventSchedule::*getter)())
  {
    auto* value = Schedule();
    return value ? (value->*getter)() : T{};
  }

  game_data::Field<std::string>                                 id;
  game_data::Field<std::optional<int64_t>>                      native_id;
  game_data::Field<EventSchedule*>                              schedule;
  game_data::Field<il2cpp::CallResult<EventSchedule::DateTime>> start, end;
  game_data::Field<il2cpp::CallResult<bool>>                    joined, eligible;
  game_data::Field<il2cpp::CallResult<double>>                  score;
  game_data::Field<il2cpp::List<ServerManagedReference*>*>      tiers;
  game_data::Field<int32_t>                                     count;
  game_data::Field<std::optional<milestones::Standing>>         standing;
};

std::optional<milestones::Standing> ReadStanding(EventRead& read, std::optional<int32_t> claimed, bool log)
{
  const auto score = read.Score();
  auto*      tiers = read.Tiers();
  const auto count = read.TierCount();
  if (log && claimed)
    spdlog::info("[EventMilestones] tiers={} claimed={} score_available={}", count, *claimed, score.succeeded);
  if (!score || count < 1 || (claimed && (*claimed < 1 || *claimed > count)))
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

const std::optional<milestones::Standing>& EventRead::Standing()
{
  return standing.Read([&] { return ReadStanding(*this, std::nullopt, false); });
}

std::optional<milestones::Standing> ReadTrackedStanding(EventModel* event)
{ return EventRead(event).Standing(); }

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

void ObserveTrackerRewards(GenericRewardContext* context);
std::optional<milestones::Progress> ObserveRewardPage(GenericRewardContext* context, const Config& config);

void AnimatedRewardsScreenViewController_SetNextRewardVisuals_Hook(auto                                 original,
                                                                   AnimatedRewardsScreenViewController* _this)
{
  original(_this);
  if (ModSessionSuspended())
    return;
  // This runs for the first reward and each subsequent event, including the last Collect-only page.
  // Clear a reused page before any early return. The native Remaining value counts other events.
  ClearMilestoneRow(_this, false);
  const auto& config = Config::Get();
  const auto  progress = config.ui.show_event_tracker || config.ui.show_event_milestones
                             ? ObserveRewardPage(_this->CanvasContext(), config)
                             : std::nullopt;
  const bool log = config.diagnostics.event_milestones;
  if (!config.ui.show_event_milestones) {
    if (log)
      spdlog::info("[EventMilestones] skipped display disabled");
    return;
  }
  auto*      component = _this->As<unity::Component>();
  auto*      parent    = component ? component->transform() : nullptr;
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
  if (!ModSessionSuspended()) {
    if (Config::Get().ui.show_event_tracker)
      ObserveTrackerRewards(_this->CanvasContext());
    ClearMilestoneRow(_this, true);
  }
  original(_this);
}

// --- Event group summaries ---

using MilestoneCard = TournamentSelectionCarouselWidget;

using ScoreSource = game_data::Source<event_scores::Score>;
ScoreSource            milestone_scores;
event_scores::ScoreLog milestone_log;

void PublishScore(ScoreSource::Batch& batch, EventRead& read, event_scores::Origin origin)
{
  batch.Publish([&]() -> std::optional<event_scores::Score> {
    if (read.rejected_score || !read.Schedule())
      return {};
    if (origin == event_scores::Origin::Group) {
      const auto joined = read.Joined();
      if (!joined || !joined.value)
        return {};
    }
    const auto eligible = read.Eligible();
    if (!eligible || !eligible.value)
      return {};
    const auto start = read.Start(), end = read.End();
    if (!start || !end || start.value.Ticks() <= 0 || end.value.Ticks() <= start.value.Ticks() || read.Id().empty())
      return {};
    const auto score = read.Score();
    if (!score || !std::isfinite(score.value) || score.value < 0)
      return {};
    return event_scores::Score{read.Id(), start.value.Ticks(), end.value.Ticks(), read.NativeId(), score.value, origin};
  });
}

// A notification may arrive while the player is on another screen.
const char* ScoreOrigin(event_scores::Origin origin)
{
  if (origin == event_scores::Origin::Group)
    return "group";
  if (origin == event_scores::Origin::Cache)
    return "cache";
  if (auto* sections = Hub::Sections()) {
    const auto changing = sections->TryIsSectionChangeInProgress();
    if (changing && !changing.value && Hub::IsInSystemOrGalaxyOrStarbase(sections->CurrentSection()))
      return "play";
  }
  return "notification";
}

void LogMilestoneScore(const event_scores::Score& score)
{
  milestone_log.Observe(score, [&](std::optional<double> previous) {
    spdlog::info("[EventMilestones] source={} event={:016x} score={} previous={}", ScoreOrigin(score.origin),
                 event_follow::LogToken(score.id, score.start), score.points,
                 previous ? fmt::format("{}", *previous) : "?");
  });
}

void LogPlacementChange(const std::string& id, int64_t start, const event_leaderboard::Placement& before,
                        const event_leaderboard::Placement& after, const char* source)
{
  const auto delta = event_scores::PlacementDelta(before, after);
  if (!delta.empty())
    spdlog::info("[EventTracker] source={} event={:016x} type={} {}", source, event_follow::LogToken(id, start),
                 event_leaderboard::Tag(after.kind), delta);
}

// Cards and cache corrections replace the local placement without touching the response comparison.
void LogLocalPlacement(const event_follow::MapView& map, const event_follow::Round& round,
                       const event_leaderboard::Placement& next, const char* source)
{
  if (!Config::Get().diagnostics.event_milestones || !round.row.placement || *round.row.placement == next)
    return;
  const auto now     = event_follow::Clock::now();
  const auto display = [&](const auto& place) {
    return map.DisplayPlacement(round.id, round.start, round.row.end, round.row.details_id, place, now);
  };
  LogPlacementChange(round.id, round.start, display(*round.row.placement), display(next), source);
}

// A score notification can clear a standings override. A standings response can replace it.
// Compare across the entire callback so the intermediate passive gap is never reported as a change.
struct TrackedPlacement {
  int64_t                     start, end, details_id;
  event_leaderboard::Placement place;

  static std::optional<TrackedPlacement> Read(const auto& tracker, const std::string& id)
  {
    const auto it = std::ranges::find(tracker.events, id, &event_follow::Round::id);
    if (it == tracker.events.end() || !it->row.placement)
      return {};
    const auto& row = it->row;
    return TrackedPlacement{it->start, row.end, row.details_id,
                            tracker.map.DisplayPlacement(id, it->start, row.end, row.details_id, *row.placement,
                                                         event_follow::Clock::now())};
  }

  void Report(const auto& tracker, const std::string& id, const char* source) const
  {
    const auto next = Read(tracker, id);
    if (next && next->start == start && next->end == end && next->details_id == details_id)
      LogPlacementChange(id, start, place, next->place, source);
  }
};

bool GroupEventFollowed(const std::string& id);

struct BucketSummary {
  int32_t tracked        = 0;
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

enum class FollowSource { Direct, Group, Notification, Details };

bool UpdateFollow(EventRead& read, MilestoneCard* card = nullptr, bool requested = false,
                  const event_leaderboard::Placement* observed = nullptr, FollowSource source = FollowSource::Direct);

// The game's Claim button can still be available after scoring closes. Count events, never tiers.
bool IncludeInSummary(BucketSummary& summary, EventRead& read)
{
  const auto ready = MilestoneCard::TryClaimable(read.event);
  if (!ready)
    return false;
  if (ready.value)
    ++summary.claimable;
  const auto joined = read.Joined();
  if (!joined)
    summary.progress_known = false;
  else if (joined.value) {
    const auto eligible = read.Eligible();
    if (!eligible)
      summary.progress_known = false;
    else if (eligible.value && read.TierCount() != 1) {
      const auto& progress = read.Standing();
      if (!progress)
        summary.progress_known = false;
      else if (progress->reached < progress->total)
        ++summary.unfinished;
    }
  }
  return true;
}

// Invalid members suppress the group hint, but do not prevent delivery to other consumers.
std::optional<BucketSummary> ObserveGroup(TournamentGroup::Events* events, bool tracking, bool summarize,
                                          ScoreSource::Batch& batch)
{
  const auto count = events ? events->Count() : 0;
  if (count <= 0)
    return {};
  BucketSummary                   summary;
  std::unordered_set<std::string> seen;
  for (int32_t i = 0; i < count; ++i) {
    auto* item  = (*events)[i];
    auto* event = item ? item->As<EventModel>() : nullptr;
    if (!event) {
      summarize = false;
      continue;
    }
    EventRead read(event);
    if (tracking)
      UpdateFollow(read, nullptr, false, nullptr, FollowSource::Group);
    if (summarize && GroupEventFollowed(read.Id()))
      ++summary.tracked;
    if (summarize)
      summarize =
          read.Schedule() && !read.Id().empty() && seen.insert(read.Id()).second && IncludeInSummary(summary, read);
    PublishScore(batch, read, event_scores::Origin::Group);
  }
  return summarize ? std::optional{summary} : std::nullopt;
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

// --- Session event tracker ---

// Only keep values copied from the game. The event list and notifications own the managed models.
using EventClock  = event_follow::Clock;
using FinalReward = event_follow::FinalReward;

struct TrackerClaim {
  il2cpp::GcHandle                      context;
  std::vector<event_follow::FinalClaim> finals;
};

// A section change can recycle every widget. Carry only the clicked row's values across frames.
struct RowNavigation {
  event_follow::HudRow                     row;
  std::optional<SectionID>                 origin;
  EventClock::time_point                   expires;
  EventClock::time_point                   next_check{};
  bool                                     entered = false;
  std::optional<event_meta::TabNavigation> tabs{};
};

event_follow::MapFilter TrackerFilter(const Config::Ui& ui)
{
  return {ui.event_tracker_soonest_first, ui.event_tracker_days, ui.event_tracker_hide_completed,
          event_tracker::IsGrouped(ui.event_tracker_style)};
}

struct EventTracker {
  event_meta::BindAttempts section_attempts;
  // A choice belongs to a configuration. A score belongs only to a live round.
  event_follow::Choices            choices;
  event_follow::LastSeen           last_seen;
  uint64_t                         pending_dates = 0;
  int                              date_attempts = 0;
  uint64_t                         pending_save = 0;
  std::vector<event_follow::Round> events;
  std::vector<TrackerClaim>        claims;
  event_refresh::Claims            service_claims;
  event_follow::MapView            map;
  event_follow::TimerLog           timers;
  event_tracker::Hud               hud;
  std::optional<RowNavigation>     navigation;
  UiScaleContext                   foreground{};
  EventClock::time_point           next_foreground{};
  bool                             showing            = false;
  bool                             hidden_by_shortcut = false;
  bool                             round_expired      = false;
  event_refresh::Queue             progress;
  event_refresh::Visit             visit;

  bool OnHud()
  {
    // Check section changes immediately. Inspect exclusive canvases at the panel's layout cadence.
    auto*      sections = Hub::Sections();
    const auto changing = sections ? sections->TryIsSectionChangeInProgress() : il2cpp::CallResult<bool>{};
    if (!changing || changing.value) {
      next_foreground = {};
      return false;
    }
    const auto now = EventClock::now();
    if (now >= next_foreground || static_cast<int32_t>(sections->CurrentSection()) != foreground.section) {
      foreground      = CurrentUiScaleContext();
      next_foreground = now + event_tracker::Hud::kLayoutInterval;
    }
    return foreground.group == UiScaleGroup::Hud;
  }

  bool Wants(const std::string& id) const
  { return choices.Selected(id); }

  bool CanAdd() const
  { return choices.ids.size() < mod_state::StateWriter::MaximumEventFollows; }

  // Only explicit input changes the saved list. Rapid clicks compose against the latest desired value.
  void Remember(const std::string& id, bool checked)
  {
    if (Wants(id) == checked)
      return;
    choices.SetManual(id, checked);
    Save();
  }

  void Save()
  {
    last_seen.Sync(choices.ids, event_follow::Today(), false);
    pending_save = mod_state::QueueEventFollows(choices.ids, choices.bulk, last_seen);
    if (pending_save)
      date_attempts = 0;
    if (!pending_save && Config::Get().diagnostics.event_milestones)
      spdlog::warn("[EventTracker] Follow change is session-only because the state writer declined it");
  }

  // Only validated game observations count. Cached rows, HUD filters and redraws never extend a pick's lifetime.
  void Seen(const std::string& id)
  {
    if (last_seen.Observe(id, event_follow::Today()))
      date_attempts = 2;
  }

  // Submit one cumulative snapshot per changed frame. Retry a declined or failed write only once.
  void FlushDates()
  {
    if (!date_attempts)
      return;
    if (date_attempts == 1 && pending_dates) {
      const auto status = mod_state::Status(mod_state::Group::EventLastSeen);
      if (status.revision == pending_dates && status.outcome == mod_state::SaveOutcome::Pending)
        return;
      if (status.outcome != mod_state::SaveOutcome::Failed) {
        date_attempts = 0;
        return;
      }
    }
    --date_attempts;
    pending_dates = mod_state::QueueEventLastSeen(choices.ids, last_seen);
    if (!pending_dates && !date_attempts && Config::Get().diagnostics.event_milestones)
      spdlog::warn("[EventTracker] Could not queue last seen dates");
  }

  void ObserveSave()
  {
    if (!pending_save)
      return;
    const auto status = mod_state::Status(mod_state::Group::EventFollows);
    if (status.revision == pending_save && status.outcome == mod_state::SaveOutcome::Pending)
      return;
    if ((status.revision != pending_save || status.outcome != mod_state::SaveOutcome::Saved)
        && Config::Get().diagnostics.event_milestones)
      spdlog::warn("[EventTracker] Follow changes are active this session but could not be saved");
    pending_save = 0;
  }

  // Startup can rebuild the display before the diagnostics run. Give each its own invalidation.
  void InvalidateRounds()
  {
    map.Invalidate();
    timers.Invalidate();
  }

  bool SetRound(event_follow::Round item, event_follow::ScheduleReading reading = {}, bool snapshot = false,
                const char* source = "restore")
  {
    item.reading = reading;
    for (auto& other : events) {
      if (other.id != item.id)
        continue;
      if (other.start > item.start)
        return false;
      if (other.start == item.start && (other.row.placement || item.row.placement)
          && (other.row.placement.has_value() != item.row.placement.has_value() || other.row.end != item.row.end
              || other.row.type != item.row.type || other.ConflictsWith(item.start, item.row.details_id)))
        return false;
      if (other.start == item.start && other.row.end == item.row.end && other.row.details_id == item.row.details_id) {
        if (snapshot)
          item.retry_progress = other.retry_progress;
        if (source && item.row.placement)
          LogLocalPlacement(map, other, *item.row.placement, source);
      }
      Seen(item.id);
      other = std::move(item);
      return true;
    }
    const auto order = [&](const auto& id) { return std::find(choices.ids.begin(), choices.ids.end(), id); };
    const auto index = order(item.id);
    auto       pos   = std::find_if(events.begin(), events.end(), [&](const auto& e) { return order(e.id) > index; });
    Seen(item.id);
    events.insert(pos, std::move(item));
    return true;
  }

  void Expire()
  {
    const auto now = EventClock::now();
    if (std::erase_if(events, [now](const auto& e) { return e.Expired(now); })) {
      round_expired = true;
      InvalidateRounds();
    }
  }

  void Retire(const std::string& id, int64_t start, int64_t end, const event_follow::Observation& observation)
  {
    for (auto& event : events) {
      if (event.id != id || event.start != start)
        continue;
      // Hide immediately. Late notifications still need this exact occurrence until schedule expiry.
      if (observation.Retire(event, end, EventClock::now()))
        Seen(id);
      InvalidateRounds();
      return;
    }
  }

  void Hide()
  {
    if (showing)
      hud.Clear();
    showing = false;
  }
};
auto&           event_tracker_state = *new EventTracker;

bool GroupEventFollowed(const std::string& id)
{ return event_tracker_state.Wants(id); }
std::thread::id milestone_game_thread;

FinalReward TrackerReward(EventModel* event, const milestones::Standing& progress)
{
  if (progress.reached != progress.total)
    return FinalReward::Pending;
  const auto ready   = MilestoneCard::TryClaimable(event);
  const auto claimed = event->TryAllMilestonesClaimed();
  return event_follow::ResolveFinalReward(ready ? std::optional{ready.value} : std::nullopt,
                                          claimed ? std::optional{claimed.value} : std::nullopt);
}

std::string TrackerProgress(const milestones::Standing& progress, FinalReward reward)
{
  if (reward == FinalReward::Ready)
    return "Ready to Claim";
  const auto prefix =
      fmt::format("{} {}/{}", progress.reached == 1 ? "Milestone" : "Milestones", progress.reached, progress.total);
  if (reward == FinalReward::Claimed)
    return prefix + "  ·  Complete";
  if (progress.reached == progress.total)
    return prefix;
  return fmt::format("{}  ·  {} {} to next", prefix, fmt::group_digits(progress.points_to_next),
                     progress.points_to_next == 1 ? "pt" : "pts");
}

std::optional<EventClock::time_point> EventExpiry(int64_t start, int64_t end, int64_t now,
                                                  EventClock::time_point current = EventClock::now())
{
  if (start <= 0 || now < start || end <= now)
    return {};
  using Ticks          = std::chrono::duration<int64_t, std::ratio<1, 10000000>>;
  const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(Ticks(end - now));
  if (remaining > std::chrono::duration_cast<std::chrono::milliseconds>(EventClock::time_point::max() - current))
    return {};
  return current + remaining;
}

// A final reward may still be available after scoring closes. The scoring deadline always determines sort order.
event_follow::Observation TrackerObservation(EventModel* event, EventSchedule* schedule, milestones::Standing standing,
                                             int64_t start, int64_t end, int64_t now, EventClock::time_point current,
                                             const event_follow::Round* previous, bool snapshot = false)
{
  event_follow::Observation result{standing, TrackerReward(event, standing), {}};
  if (end <= start)
    return result;
  result.deadlines.scoring = EventExpiry(start, end, now, current);
  const auto expiry        = schedule->TryExpireTime();
  result.deadlines.reading = {now, expiry ? expiry.value.Ticks() : -1};
  if (expiry && expiry.value.Ticks() > end)
    result.deadlines.expiry = EventExpiry(start, expiry.value.Ticks(), now, current);
  if (previous)
    result.Reconcile(*previous, start, end, current, !expiry, snapshot);
  return result;
}

int64_t DetailsId(EventModel* event, int32_t category)
{
  if (!event_follow::DetailsCategory(category))
    return 0;
  const auto id = event->TryEventId();
  return id ? id.value : 0;
}

std::string_view CardTrackLabel(EventModel* event, int32_t category)
{
  if (category == 0) {
    if (const auto kind = event_leaderboard::Board(event))
      return event_leaderboard::Tag(*kind);
  }
  const auto track = event_follow::EventTrack(category);
  if (track != event_follow::Track::Milestones)
    return event_follow::TrackLabel(track, false);
  const auto solo     = event_list::TrySolo(event);
  const auto alliance = event_list::TryAlliance(event);
  return solo && alliance && solo.value != alliance.value ? event_follow::TrackLabel(track, solo.value) : "—";
}

// Rank-only rounds end at scoring close. Never infer a completion or claim from an empty milestone list.
event_follow::Item LeaderboardItem(EventModel* event, event_leaderboard::Kind kind, const std::string& id,
                                   int64_t start, int64_t end, EventClock::time_point expires, std::string title,
                                   int64_t details_id, const event_leaderboard::Placement* observed = nullptr)
{
  const auto place = observed     ? *observed
                     : details_id ? event_leaderboard::ReadWithLeader(event, kind)
                                  : event_leaderboard::Read(event, kind);
  return {id,
          start,
          event_leaderboard::Solo(kind),
          false,
          std::move(title),
          {},
          expires,
          event_follow::Track::Leaderboard,
          end,
          FinalReward::Pending,
          {},
          {expires, {}, {}},
          false,
          details_id,
          place};
}

void ApplyTrackedProgress(event_follow::Round& round, int64_t end, int64_t details_id,
                          const event_follow::Observation& observation, EventClock::time_point expires)
{
  auto& tracker                             = event_tracker_state;
  const auto& [progress, reward, deadlines] = observation;
  tracker.Seen(round.id);
  if (round.reading.expire_ticks != deadlines.reading.expire_ticks)
    tracker.timers.Invalidate();
  round.reading = deadlines.reading;
  // The caption can stay unchanged when the final tier count or schedule expiry becomes available.
  auto row = event_follow::MakeRow(round.row.title, round.row.type, TrackerProgress(progress, reward), end, reward,
                                   progress, deadlines, details_id);
  if (round.row != row || round.expires != expires) {
    round.row     = std::move(row);
    round.expires = expires;
    tracker.InvalidateRounds();
  }
}

// Individual cards can start a round. Notifications and reward screens only refresh exact matches.
bool UpdateFollow(EventRead& read, MilestoneCard* card, bool requested, const event_leaderboard::Placement* observed,
                  FollowSource source)
{
  auto& tracker = event_tracker_state;
  auto*       event   = read.event;
  const auto& id      = read.Id();
  const bool  manual  = card || source == FollowSource::Details;
  if (id.empty() || (!manual && !tracker.Wants(id)))
    return false;
  auto* schedule = read.Schedule();
  if (!schedule)
    return false;
  const auto start = read.Start();
  if (!start || start.value.Ticks() <= 0)
    return false;

  tracker.Expire();
  auto found = std::find_if(tracker.events.begin(), tracker.events.end(),
                            [&](const auto& e) { return e.id == id && e.start == start.value.Ticks(); });
  if (manual && !requested) {
    if (found == tracker.events.end())
      return true;
    tracker.events.erase(found);
    tracker.InvalidateRounds();
    return true;
  }
  // A score or a nested card whose title is still loading can date a pick without creating a blank HUD row.
  const bool unbound       = found == tracker.events.end();
  std::string title;
  if (unbound && manual)
    title = card ? card->EventTitle() : EventTrackerTitle(event_tracker_cache::Existing().TitleTemplate(false), event);
  const bool sighting_only = unbound && title.empty();
  if (sighting_only
      && !event_follow::NeedsUnboundSighting(tracker.last_seen, tracker.events, id, start.value.Ticks(),
                                             event_follow::Today()))
    return false;

  // Check a known signed ID even if a later field is unavailable. This is the
  // same decision for the HUD and for every subscriber.
  const auto category   = event_list::Category(event);
  const auto details_id = !sighting_only && event_follow::DetailsCategory(category) ? read.NativeId().value_or(0) : 0;
  if (!unbound && found->ConflictsWith(start.value.Ticks(), details_id)) {
    read.rejected_score = true;
    return false;
  }
  const auto joined   = read.Joined();
  const auto eligible = read.Eligible();
  if (!joined || !eligible)
    return false;
  const auto leaderboard = !eligible.value ? event_leaderboard::Board(event) : std::nullopt;
  if (sighting_only && (!joined.value || (!eligible.value && !leaderboard)))
    return false;
  const auto now     = hyperthermic_decay_binding::TryServerTicks();
  const auto current = EventClock::now();
  const auto end     = read.End();
  if (!now || !end || now.value <= 0)
    return false;
  if (sighting_only) {
    if (event_follow::ActiveMilestoneSighting(category, start.value.Ticks(), end.value.Ticks(), now.value)
        && (leaderboard || read.Standing()))
      tracker.Seen(id);
    return false;
  }
  // A nested individual card can be the very same model as the bucket member.
  const bool snapshot = !unbound && (manual || source == FollowSource::Group);
  if (snapshot && found->row.end != end.value.Ticks()) {
    read.rejected_score = true;
    return false;
  }
  if (leaderboard) {
    if (snapshot && !joined.value)
      return false;
    if (!unbound
        && (!found->row.placement || found->row.placement->kind != *leaderboard || found->row.end != end.value.Ticks()))
      return false;
    const auto expires = EventExpiry(start.value.Ticks(), end.value.Ticks(), now.value, current);
    if (!joined.value || !expires) {
      tracker.map.ForgetComparison(id, start.value.Ticks(), end.value.Ticks(), details_id);
      if (!unbound) {
        tracker.events.erase(found);
        tracker.InvalidateRounds();
      }
      return false;
    }
    if (!tracker.Wants(id) && !tracker.CanAdd())
      return false;
    const auto item = LeaderboardItem(event, *leaderboard, id, start.value.Ticks(), end.value.Ticks(), *expires,
                                      unbound ? title : found->row.title, details_id, observed);
    if (!unbound && found->KeepPlacement(*item.placement, snapshot))
      return true;
    // The two callbacks that can also change a standings override report the combined result.
    const char* origin = observed || source == FollowSource::Notification ? nullptr
                         : card                                           ? "card"
                         : source == FollowSource::Details                ? "details"
                         : source == FollowSource::Group                  ? "group"
                                                                          : "direct";
    if (!tracker.SetRound({id, item.start, item.expires, item.Row()}, {}, snapshot, origin))
      return false;
    tracker.InvalidateRounds();
    return true;
  }
  if (!unbound && found->row.placement)
    return false;
  const auto& standing = read.Standing();
  if (!standing || (snapshot && !eligible.value))
    return false;
  if (snapshot && found->BehindInGroup(*standing))
    read.rejected_score = true;
  const auto observation =
      TrackerObservation(event, schedule, *standing, start.value.Ticks(), end.value.Ticks(), now.value, current,
                         found != tracker.events.end() ? &*found : nullptr, snapshot);
  const auto& [progress, reward, deadlines] = observation;
  const auto expires = deadlines.VisibleUntil(reward);
  if (snapshot && !joined.value && reward != FinalReward::Ready && reward != FinalReward::Claimed)
    return false;
  if (!expires || !eligible.value || (!joined.value && reward != FinalReward::Ready)) {
    tracker.Retire(id, start.value.Ticks(), end.value.Ticks(), observation);
    return false;
  }
  if (found != tracker.events.end()) {
    if (!snapshot)
      found->retry_progress = false;
    ApplyTrackedProgress(*found, end.value.Ticks(), details_id, observation, *expires);
    return true;
  }

  // A completed task is a valid manual pick while its round is active. Ignore Results and stale cards.
  if (!tracker.Wants(id) && (!joined.value || !deadlines.scoring || !tracker.CanAdd()))
    return false;
  const auto type = CardTrackLabel(event, category);
  auto row = event_follow::MakeRow(std::string(event_follow::DisplayTitle(title, type)), type,
                                   TrackerProgress(progress, reward), end.value.Ticks(), reward, progress, deadlines,
                                   details_id);
  if (!tracker.SetRound({id, start.value.Ticks(), *expires, std::move(row)}, deadlines.reading))
    return false;
  tracker.InvalidateRounds();
  return true;
}

bool UpdateFollow(EventModel* event, MilestoneCard* card = nullptr, bool requested = false,
                  const event_leaderboard::Placement* observed = nullptr)
{
  if (!event)
    return false;
  EventRead read(event);
  return UpdateFollow(read, card, requested, observed);
}

void VisitRewardModels(ServerManagedReference* data, auto visit)
{
  if (!data)
    return;
  if (auto* event = data->As<EventModel>()) {
    visit(event);
  } else if (auto* list = event_list::ClaimList(data)) {
    const auto count = list->Count();
    for (int32_t i = 0; i < count; ++i) {
      auto* item = (*list)[i];
      if (auto* member = item ? item->As<EventModel>() : nullptr)
        visit(member);
    }
  }
}

void VisitTrackerRewards(GenericRewardContext* context, auto visit)
{
  // A reward popup can supply a saved event before the tracker has built its first row.
  if (context && !event_tracker_state.choices.ids.empty() && unity::Alive(context->TournamentOwner()))
    VisitRewardModels(context->ClaimData(), visit);
}

// Opening or dismissing a popup can refresh scores but does not confirm collection.
void ObserveTrackerRewards(GenericRewardContext* context)
{
  VisitTrackerRewards(context, [](EventModel* event) { UpdateFollow(event); });
}

std::optional<milestones::Progress> ObserveRewardPage(GenericRewardContext* context, const Config& config)
{
  if (config.ui.show_event_tracker)
    ObserveTrackerRewards(context);
  auto&      claims  = event_tracker_state.service_claims;
  const bool capture = config.ui.show_event_tracker && claims.AwaitingPage();
  if (!config.ui.show_event_milestones && !capture)
    return {};

  // Claim All carries a list. Only a single event with its own TournamentManager claim is unambiguous.
  auto* data  = context ? context->ClaimData() : nullptr;
  auto* event = data ? data->As<EventModel>() : nullptr;
  auto* owner = event ? context->TournamentOwner() : nullptr;
  if (!unity::Alive(owner) || !event->HasVisibleMilestones())
    return {};
  const auto claimed = owner->ClaimedMilestoneCount();
  EventRead  read(event);
  const auto standing = ReadStanding(read, claimed, config.diagnostics.event_milestones);
  const auto page     = standing ? milestones::Resolve(*standing, claimed) : std::nullopt;
  if (capture && page && page->reached == page->total) {
    const auto key   = read.NativeId();
    const auto start = read.Start();
    const auto end   = read.End();
    if (key && start && end)
      claims.RecordPage(*key, read.Id(), start.value.Ticks(), end.value.Ticks(),
                        CardTrackLabel(event, event_list::Category(event)), *page);
  }
  // Single-tier events can be followed, but only multi-step rewards need a progress label.
  return page && page->total > 1 ? page : std::nullopt;
}

void LogTrackerClaim(const event_follow::Round& round, const char* source, const char* result)
{
  if (Config::Get().diagnostics.event_milestones)
    spdlog::info("[EventTracker] claim source={} event={:016x} type={} result={}", source,
                 event_follow::LogToken(round.id, round.start), round.row.type, result);
}

bool ConfirmTrackerClaim(event_follow::Round& round, const event_follow::FinalClaim& request, const char* source)
{
  if (!request.Confirm(round, EventClock::now()))
    return false;
  event_tracker_state.Seen(round.id);
  round.row.progress = TrackerProgress({request.total, request.total, 0}, FinalReward::Claimed);
  event_tracker_state.InvalidateRounds();
  LogTrackerClaim(round, source, "confirmed");
  return true;
}

// A service success can outlive the popup. Recheck the identity and final score
// before using either the cached collection state or the matching reward page.
bool CheckTrackerClaim(event_follow::Round& round, const event_refresh::Claims::Request& request)
{
  using event_tracker_cache::Lookup;
  if (!event_tracker_state.Wants(round.id))
    return true;
  const auto* source = request.retry ? "service-retry" : "service";
  auto* event = event_tracker_cache::Existing().FindRound(round.id, round.start, round.row.end, round.row.details_id,
                                                          request.retry ? Lookup::Scoring : Lookup::Details);
  if (!event || CardTrackLabel(event, event_list::Category(event)) != round.row.type) {
    LogTrackerClaim(round, source, "no-match");
    return false;
  }
  const auto standing = ReadTrackedStanding(event);
  if (!standing || !event_follow::FinalClaim::AtFinal(*standing, request.claim.total)) {
    LogTrackerClaim(round, source, "no-final-score");
    return false;
  }
  const auto reward = TrackerReward(event, *standing);
  if (!request.Confirms(reward)) {
    LogTrackerClaim(round, source, reward == FinalReward::Ready ? "ready" : "unknown");
    return false;
  }
  return ConfirmTrackerClaim(round, request.claim, reward == FinalReward::Claimed ? source : "service-page");
}

void ObserveTrackerClaim(GenericRewardContext* context, GenericRewardContext::DataStatus status)
{
  using Status         = GenericRewardContext::DataStatus;
  auto&        tracker = event_tracker_state;
  TrackerClaim pending;
  std::erase_if(tracker.claims, [](const auto& entry) { return !entry.context.Get(); });
  const auto prior =
      std::ranges::find_if(tracker.claims, [&](const auto& entry) { return entry.context.Get() == context; });
  // A reset, error or new request on the same popup invalidates the previous selection.
  if (prior != tracker.claims.end()) {
    if (status == Status::Done)
      pending = std::move(*prior);
    tracker.claims.erase(prior);
  }
  const bool loading = status == Status::Loading;
  if (!loading && (pending.finals.empty() || !context->CompletingClaim()))
    return;

  VisitTrackerRewards(context, [&](EventModel* event) {
    // Next can submit a claim before drawing the new page or delivering its last score notification.
    // A failed clock refresh need not discard an existing Ready. Capture checks the request's own
    // score below, and confirmation still checks the exact round and its deadline.
    if (loading)
      UpdateFollow(event);
    auto* schedule = event->Schedule();
    if (!schedule)
      return;
    const auto start = schedule->TryStartTime();
    const auto id    = event->ConfigId();
    if (!start || start.value.Ticks() <= 0 || id.empty())
      return;
    auto round = std::ranges::find_if(tracker.events, [&](const auto& e) {
      return e.id == id && e.start == start.value.Ticks() && e.row.reward == FinalReward::Ready;
    });
    if (round == tracker.events.end())
      return;
    if (round->row.details_id) {
      const auto native_id = event->TryEventId();
      if (!native_id || native_id.value != round->row.details_id)
        return;
    }
    if (loading) {
      const auto standing = ReadTrackedStanding(event);
      if (!standing)
        return;
      if (auto claim = event_follow::FinalClaim::Capture(*round, *standing))
        pending.finals.push_back(std::move(*claim));
      return;
    }
    for (const auto& request : pending.finals) {
      if (ConfirmTrackerClaim(*round, request, "popup"))
        break;
    }
  });
  if (loading && !pending.finals.empty()) {
    pending.context = il2cpp::GcHandle::Weak(context);
    if (pending.context)
      tracker.claims.push_back(std::move(pending));
  }
}

void GenericRewardContext_set_FetchStatus_Hook(auto original, GenericRewardContext* _this,
                                               GenericRewardContext::DataStatus status)
{
  // The success callback sets IsClaimed before Done. The setter can notify observers that immediately
  // reset ClaimData or reuse the popup for Next, so read the transition before forwarding it.
  if (std::this_thread::get_id() == milestone_game_thread && !ModSessionSuspended()
      && Config::Get().ui.show_event_tracker && !event_tracker_state.events.empty())
    ObserveTrackerClaim(_this, status);
  original(_this, status);
}

bool EventTrackerAvailable()
{
  return FrameDeliveryAvailable()
         && std::ranges::any_of(FeatureInstallations(), [](const FeatureInstallation& feature) {
              return feature.frame_ready && feature.name && std::string_view(feature.name) == kEventTracker.name;
            });
}

// The native card's interaction trigger belongs to Info. Keep that path and its action button untouched.
bool FollowToggleMatches(unity::Toggle* toggle, bool expected)
{
  const auto checked = toggle->TryCall<"get_isOn", bool()>();
  return checked && checked.value == expected;
}

struct SectionBinding {
  il2cpp::GcHandle model;
  int64_t          end;
};

struct FollowBox {
  il2cpp::GcHandle   card;
  il2cpp::GcHandle   toggle;
  TournamentViewTabs tab;
  std::string        id;
  int64_t            start;
  bool               checked;
  bool               enabled;
  bool               daily = false;
  std::optional<SectionBinding> section{};

  void Hide() const
  {
    auto* control = toggle.Get<unity::Toggle>();
    if (auto* root = unity::Alive(control) ? control->gameObject() : nullptr)
      root->SetActive(false);
  }

  void Sync(unity::Toggle* control, bool value)
  {
    control->SetIsOn(value);
    if (FollowToggleMatches(control, value)) {
      checked = value;
      return;
    }
    // A failed programmatic reset must never look like a player's click on the next frame.
    if (auto* root = control->gameObject())
      root->SetActive(false);
    toggle.Reset();
  }
};
IdleSearch follow_search;
auto& follow_boxes    = *new std::vector<FollowBox>;
auto& daily_list_seen = *new il2cpp::GcHandle;

void ClearFollowBoxes(Il2CppObject* card = nullptr)
{
  std::erase_if(follow_boxes, [card](const FollowBox& box) {
    auto* owner = box.card.Get();
    if (card && owner && owner != card)
      return false;
    box.Hide();
    return true;
  });
  // The game can reuse and refill the same IList next time Daily Goals opens.
  if (daily_list_seen && std::ranges::none_of(follow_boxes, &FollowBox::daily))
    daily_list_seen.Reset();
}

EventModel* FollowCardEvent(MilestoneCard* card, TournamentViewTabs tab)
{
  auto* event = card->ListedEvent(tab);
  if (!event)
    return nullptr;
  const auto track = event_follow::EventTrack(event_list::Category(event));
  if (!event_follow::MatchesEventTab(track, tab == TournamentViewTabs::MetaEvents))
    return nullptr;
  if (tab != TournamentViewTabs::BattlePass)
    return event;
  if (!event_follow::SeasonTask(track))
    return nullptr;
  // Results can reuse an active task's config ID and score strip.
  auto* schedule = event->Schedule();
  if (!schedule)
    return nullptr;
  const auto start = schedule->TryStartTime();
  const auto end   = schedule->TryEndTime();
  const auto now   = hyperthermic_decay_binding::TryServerTicks();
  return start && end && now && EventExpiry(start.value.Ticks(), end.value.Ticks(), now.value) ? event : nullptr;
}

struct FollowStrip {
  unity::RectTransform*          rect;
  unity::TMP_FontAsset*          font;
  float                          height;
  event_follow::CardFollowLayout layout;
};

std::optional<FollowStrip> MeasureFollowStrip(il2cpp::Object* label, bool leaderboard)
{
  if (!label)
    return {};
  auto* rect = label->Get<"rectTransform", unity::RectTransform*>();
  auto* font = label->Get<"font", unity::TMP_FontAsset*>();
  if (!unity::Alive(rect) || !unity::Alive(font))
    return {};
  const auto width  = label->TryCall<"get_preferredWidth", float()>();
  const auto bounds = rect->rect();
  if (Config::Get().diagnostics.event_milestones)
    spdlog::info("[EventTracker] strip={}x{} score_width={} leaderboard={}", bounds.width, bounds.height,
                 width ? width.value : -1, leaderboard);
  const auto layout = event_follow::FitCardFollow(bounds.width, bounds.height, width ? width.value : -1, leaderboard);
  if (!layout)
    return {};
  return FollowStrip{rect, font, bounds.height, *layout};
}

// Both entry points permit manual picks of completed milestones while scoring is still open.
bool CanStartFollow(EventRead& read, bool leaderboard)
{
  const auto joined   = read.Joined();
  const auto eligible = read.Eligible();
  if (!joined || !joined.value || !eligible || (!eligible.value && !leaderboard))
    return false;
  const auto start = read.Start();
  const auto end   = read.End();
  const auto now   = hyperthermic_decay_binding::TryServerTicks();
  return start && end && now && EventExpiry(start.value.Ticks(), end.value.Ticks(), now.value)
         && (!eligible.value || read.Standing());
}

void ShowFollowBox(MilestoneCard* card, EventModel* event, TournamentViewTabs tab)
{
  auto& tracker  = event_tracker_state;
  EventRead   read(event);
  const auto& id = read.Id();
  if (!mod_state::StateWriter::ValidEventId(id))
    return;
  const auto start = read.Start();
  if (!start || start.value.Ticks() <= 0)
    return;
  const bool followed    = tracker.Wants(id);
  const auto eligible    = read.Eligible();
  const bool leaderboard = eligible && !eligible.value && event_leaderboard::Board(event).has_value();
  // A saved pick can also be removed through Follow Events or details. Restore its
  // live round even when the native score leaves no room for a card control.
  const bool available = followed ? UpdateFollow(read, card, true) : CanStartFollow(read, leaderboard);
  if (!available)
    return;
  // Rank cards hide the progress bar. If the full points value is long, try the rank line above it.
  auto strip = MeasureFollowStrip(leaderboard ? card->PlayerScoreText() : card->PointsText(), leaderboard);
  if (!strip && leaderboard)
    strip = MeasureFollowStrip(card->PlayerRankText(), true);
  if (!strip)
    return;
  const auto [rect, font, height, layout] = *strip;
  const char* failure                     = nullptr;
  // A pooled card reuses its child by name. Keep each label layout on its own inactive child between binds.
  const char* name = !layout.labeled                               ? "CommunityMod_EventFollowBox"
                     : layout.Width() < event_follow::kFollowWidth ? "CommunityMod_EventFollowCompact"
                                                                   : "CommunityMod_EventFollow";
  // The square in this font sits two units below the score's visual center.
  auto* toggle =
      CreateModCheckbox(rect, name, layout.labeled ? "Follow" : "", font, 40, followed, failure, 2, layout.gap);
  auto* root = toggle ? toggle->gameObject() : nullptr;
  if (!root)
    return;
  auto*      box     = root->GetComponent<unity::RectTransform>();
  auto       owner   = il2cpp::GcHandle::Weak(card);
  auto       control = il2cpp::GcHandle::Weak(toggle);
  const bool enabled = followed || tracker.CanAdd();
  if (!box || !owner || !control || !FollowToggleMatches(toggle, followed)
      || !toggle->TryCall<"set_interactable", void(bool)>(enabled)) {
    root->SetActive(false);
    return;
  }
  box->Place({1, 0.5f}, {1, 0.5f}, {1, 0.5f}, {layout.Width(), height}, {-event_follow::kFollowInset, 0});
  follow_search.Wake();
  follow_boxes.push_back({std::move(owner), std::move(control), tab, id, start.value.Ticks(), followed, enabled});
  root->SetActive(true);
  if (Config::Get().diagnostics.event_milestones)
    spdlog::info("[EventTracker] placed follow checkbox checked={}", followed);
}

// --- Individual Daily Goals ---

// Read the same fraction the game supplies to the mission progress bar. A daily is a single
// objective. A new round needs the title template from Daily Goals or the existing mission manager.
bool UpdateDaily(EventModel* event, LocaleTextContext* title_template = nullptr, bool requested = false)
{
  auto&      tracker = event_tracker_state;
  const auto id      = event_follow::DailyKey(event->ConfigId());
  if (!mod_state::StateWriter::ValidEventId(id) || (!requested && !tracker.Wants(id)))
    return false;
  auto* schedule = event->Schedule();
  if (!schedule)
    return false;
  const auto start = schedule->TryStartTime();
  const auto end   = schedule->TryEndTime();
  const auto now   = hyperthermic_decay_binding::TryServerTicks();
  if (!start || !end || !now)
    return false;
  const auto expiry = EventExpiry(start.value.Ticks(), end.value.Ticks(), now.value);
  if (!expiry)
    return false;

  const auto found = std::ranges::find_if(tracker.events, [&](const auto& round) {
    return round.id == id && round.start == start.value.Ticks() && round.daily_event.has_value();
  });
  const bool known = found != tracker.events.end();
  const bool unbound = !known && !title_template;
  if (unbound
      && !event_follow::NeedsUnboundSighting(tracker.last_seen, tracker.events, id, start.value.Ticks(),
                                             event_follow::Today()))
    return false;
  const auto current = event->TryCurrentValue();
  const auto maximum = event->TryMaxValue();
  const auto key     = event->TryEventId();
  const auto claimed = event->TryDailyClaimedIndex();
  const auto ready   = event->TryDailyClaimable();
  if (!current || !maximum || !key || !claimed || !ready)
    return false;
  const auto standing = event_follow::DailyStanding(current.value, maximum.value);
  if (!standing || (known && (found->daily_event != key.value || found->row.total != standing->total)))
    return false;
  if (unbound) {
    if (event_list::Category(event) == 1)
      tracker.Seen(id);
    return false;
  }
  // A recycled widget can carry an older score after a final notification.
  if (known
      && (found->row.reward == FinalReward::Claimed
          || (found->row.reward == FinalReward::Ready && standing->reached < found->row.reached))) {
    tracker.Seen(id);
    return true;
  }
  auto title = known ? found->row.title : EventTrackerTitle(title_template, event);
  if (title.empty()) {
    tracker.Seen(id);
    return false;
  }
  const bool pending = known && found->daily_requested;
  const auto prior   = known ? found->row.reward : FinalReward::Pending;
  const auto reward  = event_follow::DailyReward(standing->reached == standing->total, ready.value,
                                                 claimed.value == 0 && !pending, prior);
  auto       row =
      event_follow::MakeRow(std::move(title), "DAILY", {}, end.value.Ticks(), reward, *standing, {expiry, expiry});
  if (!tracker.SetRound({id, start.value.Ticks(), *expiry, std::move(row), key.value, pending}))
    return false;
  tracker.map.Invalidate();
  return true;
}

// The full list can include goals that have no visible widget yet. Read it once per list,
// retaining neither a strong reference nor the game's mutable collection.
void RestoreDailyList(MissionDailyWidget* widget, LocaleTextContext* title_template)
{
  const auto& choices = event_tracker_state.choices;
  if (std::ranges::none_of(choices.ids, [](const auto& id) { return id.starts_with("daily:"); }))
    return;
  auto* data = MissionViewController::DailyListFor(widget);
  if (!data || daily_list_seen.Get() == data)
    return;
  auto*      goals = event_list::ClaimList(data);
  const auto count = goals ? goals->Count() : 0;
  if (count <= 0)
    return;
  daily_list_seen = il2cpp::GcHandle::Weak(data);
  for (int32_t i = 0; i < count; ++i) {
    auto* item  = (*goals)[i];
    auto* event = item ? item->As<EventModel>() : nullptr;
    if (event && event->DailyGoal())
      UpdateDaily(event, title_template);
  }
}

void ShowDailyFollowBox(MissionDailyWidget* widget)
{
  auto* event  = widget->Goal();
  auto* locale = event ? widget->TitleTemplate() : nullptr;
  if (!locale)
    return;
  RestoreDailyList(widget, locale);
  const auto id       = event_follow::DailyKey(event->ConfigId());
  auto*      schedule = event->Schedule();
  if (!schedule || !mod_state::StateWriter::ValidEventId(id))
    return;
  const auto start = schedule->TryStartTime();
  if (!start || start.value.Ticks() <= 0)
    return;
  auto&      tracker  = event_tracker_state;
  const bool followed = tracker.Wants(id);
  if (followed && !UpdateDaily(event, locale))
    return;

  auto* label = widget->AwardLabel();
  auto* rect  = unity::Alive(label) ? label->Get<"rectTransform", unity::RectTransform*>() : nullptr;
  auto* font  = unity::Alive(label) ? label->Get<"font", unity::TMP_FontAsset*>() : nullptr;
  if (!unity::Alive(rect) || !unity::Alive(font))
    return;
  const char* failure = nullptr;
  auto*       toggle  = CreateModCheckbox(rect, "CommunityMod_DailyFollow", "Follow", font, 40, followed, failure, 2);
  auto*       root    = toggle ? toggle->gameObject() : nullptr;
  if (!root)
    return;
  auto*      box     = root->GetComponent<unity::RectTransform>();
  auto       owner   = il2cpp::GcHandle::Weak(widget);
  auto       control = il2cpp::GcHandle::Weak(toggle);
  const bool enabled = followed || tracker.CanAdd();
  if (!box || !owner || !control || !FollowToggleMatches(toggle, followed)
      || !toggle->TryCall<"set_interactable", void(bool)>(enabled)) {
    root->SetActive(false);
    return;
  }
  // Use the empty space below the point award, between the reward preview and Go/Claim.
  box->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}, {94, 32}, {0, -32});
  follow_search.Wake();
  follow_boxes.push_back({std::move(owner), std::move(control), TournamentViewTabs::Unavailable, id,
                          start.value.Ticks(), followed, enabled, true});
  root->SetActive(true);
  if (Config::Get().diagnostics.event_milestones)
    spdlog::info("[DailyGoalTracker] placed follow checkbox checked={}", followed);
}

bool ChangeDailyFollow(const FollowBox& box, bool checked)
{
  auto* widget   = box.card.Get<MissionDailyWidget>();
  auto* event    = unity::Alive(widget) && widget->isActiveAndEnabled() ? widget->Goal() : nullptr;
  auto* schedule = event ? event->Schedule() : nullptr;
  if (!schedule || event_follow::DailyKey(event->ConfigId()) != box.id)
    return false;
  const auto start = schedule->TryStartTime();
  if (!start || start.value.Ticks() != box.start)
    return false;
  if (checked)
    return UpdateDaily(event, widget->TitleTemplate(), true);
  auto& tracker = event_tracker_state;
  std::erase_if(tracker.events, [&](const auto& e) { return e.id == box.id && e.start == box.start; });
  tracker.map.Invalidate();
  return true;
}

bool ChangeCardFollow(const FollowBox& box, bool checked)
{
  auto*      card     = box.card.Get<MilestoneCard>();
  auto*      event    = unity::Alive(card) && card->isActiveAndEnabled() ? FollowCardEvent(card, box.tab) : nullptr;
  auto*      schedule = event ? event->Schedule() : nullptr;
  const auto start    = schedule ? schedule->TryStartTime() : il2cpp::CallResult<EventSchedule::DateTime>{};
  return start && start.value.Ticks() == box.start && event->ConfigId() == box.id && UpdateFollow(event, card, checked);
}

// --- Follow on the full event details screen ---

std::optional<event_follow::DetailPosition> MeasureDetailHeader(unity::RectTransform* canvas, il2cpp::Object* label)
{
  auto*      rect  = label->Get<"rectTransform", unity::RectTransform*>();
  const auto width = label->TryCall<"get_preferredWidth", float()>();
  if (!unity::Alive(rect) || !width)
    return {};
  const auto bounds = canvas->rect();
  const auto area   = rect->rect();
  const auto point  = [&](float x) {
    return canvas->InverseTransformPoint(rect->TransformPoint({area.x + x, area.y + area.height / 2, 0}));
  };
  const auto left = point(0);
  return event_follow::PlaceDetail(bounds.width, bounds.height, left.x - bounds.x, bounds.y + bounds.height - left.y,
                                   point(width.value).x - left.x);
}

struct DetailFollow {
  event_follow::DetailButton button;
  event_follow::DetailRound  round{};
  il2cpp::GcHandle           owner, model;
  bool                       followed = false, enabled = false;
  EventClock::time_point     next_scan{};

  std::string_view last_failure;

  void ResetButton()
  {
    button.Clear();
    owner.Reset();
    model.Reset();
  }

  bool Clear(std::string_view reason = {})
  {
    if (!reason.empty() && reason != last_failure && Config::Get().diagnostics.event_milestones)
      spdlog::info("[EventTracker] details unavailable={}", reason);
    last_failure = reason;
    ResetButton();
    return false;
  }

  // Resolve the active controller again on a click. A stale button must never edit a replacement event.
  bool Frame()
  {
    const auto now     = EventClock::now();
    const bool clicked = owner && button.Clicked();
    if (!clicked && now < next_scan)
      return false;
    next_scan          = now + std::chrono::milliseconds(180);
    const auto section = Hub::CurrentSection();
    if (section != SectionID::Tournament_Detail && section != SectionID::Tournament_Detail_ServerClash)
      return Clear();
    auto*      sections = Hub::Sections();
    const auto changing = sections ? sections->TryIsSectionChangeInProgress() : il2cpp::CallResult<bool>{};
    if (!changing || changing.value)
      return Clear();
    const auto top  = ScreenManager::TryGetTopCanvas(0, true);
    auto*      root = top && unity::Alive(top.value) && top.value->Visible() ? top.value->gameObject() : nullptr;
    if (!unity::Alive(root))
      return Clear("canvas");
    const auto dialog = ScreenManager::TryGetTopCanvas(2, true);
    if (!dialog || dialog.value)
      return Clear("dialog");
    using namespace event_tracker_cache;
    const auto view =
        section == SectionID::Tournament_Detail ? ReadDetail<DetailView>(root) : ReadDetail<ClashView>(root);
    if (!view.event || !unity::Alive(view.title) || !event_follow::DetailsCategory(event_list::Category(view.event)))
      return Clear(!view.event ? "model" : "category or title");

    EventRead  read(view.event);
    const auto start = read.Start();
    const auto end   = read.End();
    const auto ticks = hyperthermic_decay_binding::TryServerTicks();
    if (!start || !end || !ticks || !mod_state::StateWriter::ValidEventId(read.Id()))
      return Clear("schedule");
    auto&                     tracker = event_tracker_state;
    event_follow::DetailRound current{read.Id(), start.value.Ticks(), end.value.Ticks(), read.NativeId().value_or(0)};
    if (!current.Current(view.selected, ticks.value, tracker.events))
      return Clear("round");

    auto* canvas = root->GetComponent<unity::RectTransform>();
    auto* label  = view.title->Target();
    auto* font   = unity::Alive(label) ? label->Get<"font", unity::TMP_FontAsset*>() : nullptr;
    if (!unity::Alive(canvas) || !unity::Alive(font))
      return Clear("title");
    const auto position = MeasureDetailHeader(canvas, label);
    if (!position)
      return Clear("layout");

    const bool saved     = tracker.Wants(current.id);
    const bool available = saved || tracker.CanAdd();
    const bool same = owner.Get() == view.owner && model.Get() == view.event && current == round && saved == followed
                      && available == enabled;
    if (same && !clicked && button.Place(*position))
      return false;
    const auto eligible    = read.Eligible();
    const bool leaderboard = eligible && !eligible.value && event_leaderboard::Board(view.event).has_value();
    if (!saved && !CanStartFollow(read, leaderboard))
      return Clear("eligibility");
    // A saved choice can reach details before any card has restored its HUD row.
    if (!same && saved && !UpdateFollow(read, nullptr, true, nullptr, FollowSource::Details))
      return Clear("restore");
    ResetButton();
    const bool changed =
        same && clicked && available && UpdateFollow(read, nullptr, !saved, nullptr, FollowSource::Details);
    if (changed)
      tracker.Remember(current.id, !saved);
    owner    = il2cpp::GcHandle::Weak(view.owner);
    model    = il2cpp::GcHandle::Weak(view.event);
    round    = std::move(current);
    followed = tracker.Wants(round.id);
    enabled  = followed || tracker.CanAdd();
    if (!owner || !model || !button.Create(canvas, font, *position, followed, enabled)) {
      Clear("button");
      return changed;
    }
    last_failure = {};
    if (Config::Get().diagnostics.event_milestones)
      spdlog::info("[EventTracker] details follow={} enabled={} changed={}", followed, enabled, changed);
    return changed;
  }
};
auto& detail_follow = *new DetailFollow;

// --- Boldly Go category follows ---

std::optional<event_meta::Section> ObjectiveSection(EventModel* goal)
{
  if (!goal || event_follow::EventTrack(event_list::Category(goal)) != event_follow::Track::Objective)
    return {};
  const auto day     = goal->TryCall<"get_Day", uint32_t()>();
  const auto section = goal->TryCall<"get_Section", uint32_t()>();
  if (!day || !section || !day.value || !section.value || !std::in_range<int32_t>(day.value)
      || !std::in_range<int32_t>(section.value))
    return {};
  return event_meta::Section{day.value, section.value};
}

// Read all steps from the parent's own list, including completed steps and rows outside the viewport.
using RequestedSections = std::map<event_meta::Section, std::string>;

event_follow::Preview ReadMetaSections(EventModel* parent, bool report, const RequestedSections& requested = {},
                                       bool snapshot = true)
{
  using namespace event_tracker_cache;
  event_follow::Preview result;
  if (!parent || event_follow::EventTrack(event_list::Category(parent)) != event_follow::Track::Meta)
    return {{}, 1};
  auto  cache = Existing();
  auto* group = cache.MetaEvent(parent);
  if (!group)
    return {{}, 1};
  auto*      goals    = group->Get<"Objectives", TournamentGroup::Events*>();
  const auto unlocked = group->TryCall<"get_UnlockedDays", int32_t()>();
  const auto ticks    = hyperthermic_decay_binding::TryServerTicks();
  EventRead  round(parent);
  const auto start  = round.Start();
  const auto end    = round.End();
  const auto joined = round.Joined();
  if (!goals || !unlocked || !ticks || !start || !end || !joined || !mod_state::StateWriter::ValidEventId(round.Id()))
    return {{}, 1};
  if (!joined.value || unlocked.value <= 0)
    return result;
  const auto expiry = EventExpiry(start.value.Ticks(), end.value.Ticks(), ticks.value);
  if (!expiry)
    return result;

  struct Category {
    std::vector<event_meta::Step> steps;
    EventModel*                   first      = nullptr;
    bool                          incomplete = false;
  };
  std::map<event_meta::Section, Category> sections;
  const auto                              count = goals->Count();
  if (count <= 0)
    return {{}, 1};
  for (int32_t i = 0; i < count; ++i) {
    auto*      item    = (*goals)[i];
    auto*      goal    = item ? item->As<EventModel>() : nullptr;
    const auto section = ObjectiveSection(goal);
    if (!section)
      return {{}, 1};
    if ((!requested.empty() && !requested.contains(*section))
        || !event_follow::AvailableObjective(section->day, unlocked.value))
      continue;
    auto&       group_steps = sections[*section];
    EventRead   step(goal);
    const auto  eligible = step.Eligible();
    const auto& status   = step.Standing();
    if (!eligible || !eligible.value || !status || !mod_state::StateWriter::ValidEventId(step.Id())) {
      group_steps.incomplete = true;
      continue;
    }
    if (!group_steps.first)
      group_steps.first = goal;
    group_steps.steps.push_back({step.Id(), *status, TrackerReward(goal, *status)});
  }
  std::optional<LocaleTextContext*> locale;
  for (auto& [section, category] : sections) {
    const auto id = section.Key(round.Id());
    if (category.incomplete || !mod_state::StateWriter::ValidEventId(id)) {
      ++result.unavailable;
      continue;
    }
    const auto measured = event_meta::Measure(std::move(category.steps));
    if (!measured) {
      ++result.unavailable;
      continue;
    }
    const auto  request = requested.find(section);
    std::string title   = request != requested.end() ? request->second : std::string{};
    if (title.empty()) {
      if (!locale)
        locale = SectionTemplate();
      auto label =
          SectionTitle(*locale, parent, static_cast<int32_t>(section.day), static_cast<int32_t>(section.number));
      if (report)
        spdlog::info("[EventTracker] Boldly Go day={} category={} steps={} completed={} tab_title={}", section.day,
                     section.number, measured->standing.total, measured->standing.reached, !label.empty());
      if (label.empty())
        label = EventTrackerTitle(cache.TitleTemplate(false), category.first);
      if (label.empty())
        label = fmt::format("Category {}", section.number);
      title = fmt::format("Day {} · {}", section.day, label);
    }
    const auto& [status, reward] = *measured;
    event_follow::Item item{id,
                            start.value.Ticks(),
                            true,
                            status.reached == status.total,
                            std::move(title),
                            {},
                            *expiry,
                            event_follow::Track::Objective,
                            end.value.Ticks(),
                            reward,
                            status,
                            {expiry, expiry}};
    const auto&        events   = event_tracker_state.events;
    const auto         previous = std::ranges::find(events, id, &event_follow::Round::id);
    if (previous != events.end())
      event_meta::Reconcile(item, *previous, EventClock::now(), snapshot);
    item.progress = TrackerProgress(item.standing, item.reward);
    result.items.push_back(std::move(item));
  }
  if (report)
    spdlog::info("[EventTracker] Boldly Go unlocked={} objectives={} categories={}", unlocked.value, count,
                 result.items.size());
  return result;
}

std::optional<event_follow::Item> ReadSavedSection(const std::string& id)
{
  const auto pick = event_meta::Parse(id);
  if (!pick)
    return {};
  auto* parent = event_tracker_cache::Existing().Find(pick->parent);
  if (!parent || parent->ConfigId() != pick->parent)
    return {};
  auto items = ReadMetaSections(parent, false, {{pick->section, {}}}).items;
  if (items.size() != 1 || items.front().id != id)
    return {};
  return std::move(items.front());
}

// The game can notify one step or merge several at once. Scan each followed parent's objectives
// once per settled batch. No network request or synthetic score notification is needed.
void RefreshMetaSections(EventTracker& tracker)
{
  std::map<std::string, RequestedSections> parents;
  for (const auto& round : tracker.events) {
    if (!round.id.starts_with("meta:") || !tracker.Wants(round.id))
      continue;
    if (auto pick = event_meta::Parse(round.id))
      parents[pick->parent].emplace(pick->section, round.row.title);
  }
  if (parents.empty())
    return;
  auto cache = event_tracker_cache::Existing();
  for (const auto& [id, requested] : parents) {
    auto* parent = cache.Find(id);
    if (!parent || parent->ConfigId() != id)
      continue;
    const auto values = ReadMetaSections(parent, false, requested, false);
    for (const auto& item : values.items) {
      auto round = std::ranges::find(tracker.events, item.id, &event_follow::Round::id);
      if (round == tracker.events.end() || !event_meta::SameRound(*round, item))
        continue;
      auto row             = item.Row();
      row.scoring_deadline = round->row.scoring_deadline;
      row.schedule_expiry  = round->row.schedule_expiry;
      if (round->row != row) {
        round->row = std::move(row);
        tracker.InvalidateRounds();
      }
    }
  }
}

using MetaList = event_tracker_cache::MetaList;

struct ActiveSection {
  EventModel*         parent;
  event_meta::Section section;
};

std::optional<ActiveSection> ActiveMetaSection(MetaList* list)
{
  if (!unity::Alive(list) || !list->isActiveAndEnabled())
    return {};
  auto* context = list->Context();
  if (!context)
    return {};
  const auto locked = context->TryCall<"IsLockedDaySelected", bool()>();
  auto*      group  = context->Field<"MetaEvent", event_tracker_cache::MetaEventCategory*>();
  if (!group || !locked || locked.value)
    return {};
  const auto section = ObjectiveSection(list->FirstObjective());
  const auto day     = context->TryCall<"get_LastDaySelected", int32_t()>();
  const auto number  = context->TryCall<"get_LastSectionSelected", int32_t()>();
  auto*      parent  = group->Get<"EventModel", EventModel*>();
  if (!parent || !section || !day || !number || !std::cmp_equal(section->day, day.value)
      || !std::cmp_equal(section->number, number.value))
    return {};
  return ActiveSection{parent, *section};
}

bool ChangeSectionFollow(const FollowBox& box, bool checked)
{
  auto* list = box.card.Get<MetaList>();
  if (Hub::CurrentSection() != SectionID::MetaEvent || !unity::Alive(list) || !CanvasController::Shows(list))
    return false;
  const auto current = ActiveMetaSection(list);
  if (!current || current->parent != box.section->model.Get()
      || current->section.Key(current->parent->ConfigId()) != box.id)
    return false;
  auto items = ReadMetaSections(current->parent, false, {{current->section, {}}}).items;
  if (items.size() != 1)
    return false;
  const auto& item = items.front();
  if (item.id != box.id || item.start != box.start || item.end != box.section->end)
    return false;
  auto& tracker = event_tracker_state;
  if (checked) {
    if (!tracker.SetRound({item.id, item.start, item.expires, item.Row()}, item.deadlines.reading))
      return false;
  } else
    std::erase_if(tracker.events, [&](const auto& event) { return event.id == item.id && event.start == item.start; });
  tracker.InvalidateRounds();
  if (Config::Get().diagnostics.event_milestones)
    spdlog::info("[EventTracker] Boldly Go day={} category={} follow={} pips={}/{}", current->section.day,
                 current->section.number, checked, item.standing.reached, item.standing.total);
  return true;
}

struct SectionHeader {
  unity::RectTransform* rect = nullptr;
  unity::TMP_FontAsset* font = nullptr;
  float                 x = 0, y = 0;
};

// Position one checkbox just beyond the category tabs. It belongs to the canvas, outside the
// tab buttons and list scroller, so neither changing tabs nor claiming a reward toggles Follow.
SectionHeader MeasureSectionHeader(unity::GameObject* root)
{
  SectionHeader header;
  auto*         rect = root->GetComponent<unity::RectTransform>();
  if (!unity::Alive(rect))
    return {};
  const auto bounds = rect->rect();
  for (auto* tab : il2cpp::Items(root->GetComponentsInChildren<event_tracker_cache::MetaTab>(false))) {
    auto* context = unity::Alive(tab) && tab->isActiveAndEnabled() ? tab->Context() : nullptr;
    if (!context || context->Field<"_section", int32_t>() <= 0)
      continue;
    auto* transform = tab->Get<"transform", unity::Transform*>();
    auto* button    = unity::Alive(transform) ? transform->As<unity::RectTransform>() : nullptr;
    if (!button)
      continue;
    const auto area = button->rect();
    const auto edge =
        rect->InverseTransformPoint(button->TransformPoint({area.x + area.width, area.y + area.height / 2, 0}));
    auto* label = tab->Label();
    if (unity::Alive(label))
      header.font = label->Get<"font", unity::TMP_FontAsset*>();
    if (edge.x - bounds.x > header.x) {
      header.x = edge.x - bounds.x;
      header.y = edge.y - bounds.y;
    }
  }
  header.x += 24;
  if (header.x > 24 && header.x + event_follow::kFollowWidth + 8 <= bounds.width && header.y >= 18
      && header.y + 18 <= bounds.height && unity::Alive(header.font))
    header.rect = rect;
  return header;
}

void ShowSectionFollow(MetaList* list, const ActiveSection& selected, const SectionHeader& header)
{
  auto& tracker = event_tracker_state;
  auto  items =
      ReadMetaSections(selected.parent, Config::Get().diagnostics.event_milestones, {{selected.section, {}}}).items;
  if (items.size() != 1)
    return;
  const auto& item     = items.front();
  const bool  followed = tracker.Wants(item.id);
  const bool  enabled  = followed || tracker.CanAdd();
  auto        owner    = il2cpp::GcHandle::Weak(list);
  auto        model    = il2cpp::GcHandle::Weak(selected.parent);
  if (!owner || !model)
    return;
  const char* failure = nullptr;
  auto*       toggle =
      CreateModCheckbox(header.rect, "CommunityMod_MetaFollow", "Follow", header.font, 40, followed, failure, 2);
  auto* root = toggle ? toggle->gameObject() : nullptr;
  if (!root)
    return;
  auto* box     = root->GetComponent<unity::RectTransform>();
  auto  control = il2cpp::GcHandle::Weak(toggle);
  if (!box || !control || !FollowToggleMatches(toggle, followed)
      || !toggle->TryCall<"set_interactable", void(bool)>(enabled)
      || (followed && !tracker.SetRound({item.id, item.start, item.expires, item.Row()}, item.deadlines.reading))) {
    root->SetActive(false);
    return;
  }
  if (followed)
    tracker.InvalidateRounds();
  box->Place({0, 0}, {0, 0}, {0, 0.5f}, {event_follow::kFollowWidth, 36}, {header.x, header.y});
  follow_search.Wake();
  follow_boxes.push_back({std::move(owner), std::move(control), TournamentViewTabs::Unavailable, item.id, item.start,
                          followed, enabled, false, SectionBinding{std::move(model), item.end}});
  root->SetActive(true);
  tracker.section_attempts = {};
  if (Config::Get().diagnostics.event_milestones)
    spdlog::info("[EventTracker] Boldly Go placed Follow day={} category={} checked={}", selected.section.day,
                 selected.section.number, followed);
}

// Tabs can change without releasing the list. Only inspect the visible detail canvas, and read
// scores when the selection changes, never on the layout timer.
EventClock::time_point next_section_scan{};
void                   RefreshSectionFollow()
{
  const auto now = EventClock::now();
  if (now < next_section_scan)
    return;
  next_section_scan     = now + std::chrono::milliseconds(180);
  const bool detail     = Hub::CurrentSection() == SectionID::MetaEvent;
  const auto is_section = [](const auto& box) { return box.section.has_value(); };
  static int last_state = -1;
  auto&      attempts   = event_tracker_state.section_attempts;
  if (!detail && std::ranges::none_of(follow_boxes, is_section)) {
    attempts   = {};
    last_state = -1;
    return;
  }
  MetaList*                    list = nullptr;
  std::optional<ActiveSection> selected;
  SectionHeader                header;
  if (detail) {
    const auto top  = ScreenManager::TryGetTopCanvas(0, true);
    auto*      root = top && unity::Alive(top.value) ? top.value->gameObject() : nullptr;
    if (unity::Alive(root)) {
      for (auto* view : il2cpp::Items(root->GetComponentsInChildren<MetaList>(false))) {
        if (!unity::Alive(view) || !view->isActiveAndEnabled())
          continue;
        list     = view;
        selected = ActiveMetaSection(list);
        if (selected) {
          header = MeasureSectionHeader(root);
          break;
        }
      }
    }
  }
  const int state = !detail ? -1 : !list ? 0 : !selected ? 1 : !header.rect ? 2 : 3;
  if (state != last_state && Config::Get().diagnostics.event_milestones)
    spdlog::info("[EventTracker] Boldly Go list={} selection={} header={} x={} y={}", list != nullptr,
                 selected.has_value(), header.rect != nullptr, header.x, header.y);
  last_state          = state;
  const auto existing = std::ranges::find_if(follow_boxes, is_section);
  if (existing != follow_boxes.end()) {
    auto* toggle = existing->toggle.Get<unity::Toggle>();
    if (selected && header.rect && list == existing->card.Get() && existing->section->model.Get() == selected->parent
        && selected->section.Key(selected->parent->ConfigId()) == existing->id && unity::Alive(toggle)) {
      auto* object = toggle->gameObject();
      auto* box    = unity::Alive(object) ? object->GetComponent<unity::RectTransform>() : nullptr;
      if (unity::Alive(box) && box->parent() == header.rect) {
        box->Place({0, 0}, {0, 0}, {0, 0.5f}, {event_follow::kFollowWidth, 36}, {header.x, header.y});
        return;
      }
    }
    existing->Hide();
    follow_boxes.erase(existing);
  }
  if (!selected || !header.rect)
    attempts = {};
  else if (attempts.Take(selected->section.Key(selected->parent->ConfigId())))
    ShowSectionFollow(list, *selected, header);
}

// Observe only our controls. Read a game's event model on a user change, never to refresh a score on a timer.
bool ReadFollowBoxes()
{
  if (follow_boxes.empty())
    return false;
  const auto now = IdleSearch::Clock::now();
  if (!follow_search.Due(now))
    return false;
  follow_search.Miss(now);
  bool changed = false;
  for (auto& box : follow_boxes) {
    auto* toggle = box.toggle.Get<unity::Toggle>();
    if (!unity::Alive(toggle) || !unity::ActiveAndEnabled(toggle))
      continue;
    follow_search.Wake();
    // Expiry or a score notification can remove a follow while the card stays on screen.
    const auto& events   = event_tracker_state.events;
    const bool  followed = std::any_of(events.begin(), events.end(), [&](const auto& event) {
      return event.start == box.start && event.id == box.id;
    });
    if (box.checked != followed) {
      box.Sync(toggle, followed);
      continue;
    }
    const bool enabled = followed || event_tracker_state.CanAdd();
    if (box.enabled != enabled && toggle->TryCall<"set_interactable", void(bool)>(enabled))
      box.enabled = enabled;
    const auto checked = toggle->TryCall<"get_isOn", bool()>();
    if (!checked || checked.value == box.checked)
      continue;
    if (enabled
        && (box.section ? ChangeSectionFollow(box, checked.value)
            : box.daily ? ChangeDailyFollow(box, checked.value)
                        : ChangeCardFollow(box, checked.value))) {
      box.checked = checked.value;
      event_tracker_state.Remember(box.id, box.checked);
      changed = true;
    } else
      box.Sync(toggle, box.checked);
    if (Config::Get().diagnostics.event_milestones)
      spdlog::info("[EventTracker] checkbox={} following={}", box.checked, event_tracker_state.events.size());
  }
  return changed;
}

// --- First-level Events, Season Passes and Boldly Go tabs ---

std::optional<event_follow::Preview> ReadEventTab(MilestoneCard* source, event_list::Cards* cards,
                                                  TournamentViewTabs tab, bool report)
{
  const auto now     = hyperthermic_decay_binding::TryServerTicks();
  const auto current = EventClock::now();
  if (!cards || !now || now.value <= 0) {
    if (report)
      spdlog::info("[EventTracker] Events list available={} clock={}", cards != nullptr, now.succeeded);
    return {};
  }
  event_follow::Preview                        preview;
  int                                          groups = 0, members = 0, standalone = 0, names_missing = 0;
  const bool                                   season = tab == TournamentViewTabs::BattlePass;
  std::vector<std::pair<std::string, int64_t>> retired;

  // Count the types supplied on this tab without logging event names, identifiers or scores.
  std::map<std::tuple<int32_t, int32_t, bool, bool>, int> mix;
  auto inspect = [&](EventModel* event, bool grouped, int32_t category, event_follow::Track track) {
    auto* schedule = event->Schedule();
    if (!schedule) {
      ++preview.unavailable;
      return;
    }
    if (category == 1 || category == 2) // Daily objectives and the chest track have their own menu.
      return;
    if (season && !event_follow::SeasonTask(track))
      return;
    const auto joined = schedule->TryJoined();
    if (!joined) {
      ++preview.unavailable;
      return;
    }
    const auto scoring = event->TryScoringMilestones();
    if (!scoring) {
      ++preview.unavailable;
      return;
    }
    const auto leaderboard = !scoring.value ? event_leaderboard::Board(event) : std::nullopt;
    if (!scoring.value && !leaderboard)
      return;
    const auto start = schedule->TryStartTime();
    const auto end   = schedule->TryEndTime();
    const auto id    = event->ConfigId();
    if (!start || !end || start.value.Ticks() <= 0 || !mod_state::StateWriter::ValidEventId(id)) {
      ++preview.unavailable;
      return;
    }
    const bool active = joined.value && end.value.Ticks() > now.value;
    if (leaderboard && !active) {
      // A stale unjoined group member cannot retire a still-scoring live board.
      if (grouped && end.value.Ticks() > now.value)
        return;
      // The drawer can be the only new observation after a round closes. Keep the saved preference.
      auto&      tracker    = event_tracker_state;
      const auto details_id = DetailsId(event, category);
      if (std::erase_if(tracker.events, [&](const auto& e) {
            return e.row.placement && e.id == id && e.start == start.value.Ticks() && e.row.end == end.value.Ticks()
                   && e.row.details_id == details_id;
          })) {
        tracker.map.ForgetComparison(id, start.value.Ticks(), end.value.Ticks(), details_id);
        tracker.InvalidateRounds();
        retired.emplace_back(id, start.value.Ticks());
      }
      return;
    }
    if (start.value.Ticks() > now.value || (!active && !event_tracker_state.Wants(id)))
      return;
    const auto& events = event_tracker_state.events;
    const auto  prior  = std::find_if(events.begin(), events.end(), [&](const auto& other) { return other.id == id; });
    if (prior != events.end() && prior->start > start.value.Ticks())
      return;
    const auto details_id = DetailsId(event, category);
    if (prior != events.end()
        && (prior->ConflictsWith(start.value.Ticks(), details_id)
            || (prior->start == start.value.Ticks() && prior->row.end != end.value.Ticks()))) {
      ++preview.unavailable;
      return;
    }
    if (leaderboard) {
      const auto expires = EventExpiry(start.value.Ticks(), end.value.Ticks(), now.value, current);
      if (!expires)
        return;
      auto title = EventTrackerTitle(source, event);
      if (title.empty()) {
        event_tracker_state.Seen(id);
        ++names_missing;
        ++preview.unavailable;
        return;
      }
      auto item = LeaderboardItem(event, *leaderboard, id, start.value.Ticks(), end.value.Ticks(), *expires,
                                  std::move(title), details_id);
      if (prior != events.end() && prior->start == item.start && prior->row.type == item.Label()
          && prior->KeepPlacement(*item.placement, true))
        item.placement = prior->row.placement;
      item.DescribeLeaderboard(event_tracker_state.map, current);
      preview.Include(std::move(item));
      return;
    }
    const auto standing = ReadTrackedStanding(event);
    const auto solo     = event_list::TrySolo(event);
    const auto alliance = event_list::TryAlliance(event);
    if (!standing || !solo || !alliance || solo.value == alliance.value) {
      ++preview.unavailable;
      return;
    }
    const auto observation = TrackerObservation(event, schedule, *standing, start.value.Ticks(), end.value.Ticks(),
                                                now.value, current, prior != events.end() ? &*prior : nullptr, true);
    const auto& [progress, reward, deadlines] = observation;
    const bool complete = progress.reached == progress.total;
    const auto expires  = deadlines.VisibleUntil(reward);
    if (!expires || (!joined.value && reward != FinalReward::Ready)) {
      // This tab may be the first evidence of a claim after scoring closed. Never retire a newer occurrence.
      if (reward == FinalReward::Claimed) {
        event_tracker_state.Retire(id, start.value.Ticks(), end.value.Ticks(), observation);
        retired.emplace_back(id, start.value.Ticks());
      }
      return;
    }
    auto title = EventTrackerTitle(source, event);
    if (title.empty()) {
      event_tracker_state.Seen(id);
      ++names_missing;
      ++preview.unavailable;
      return;
    }
    const auto before = preview.items.size();
    preview.Include({id, start.value.Ticks(), solo.value, complete, std::move(title), TrackerProgress(progress, reward),
                     *expires, track, end.value.Ticks(), reward, progress, deadlines, !active, details_id});
    if (report && preview.items.size() > before)
      ++mix[{category, event_list::Term(schedule), grouped, solo.value}];
  };

  auto include = [&](EventModel* event, bool grouped) {
    const auto category = event ? event_list::Category(event) : -1;
    const auto track    = event_follow::EventTrack(category);
    if (track == event_follow::Track::Unknown) {
      ++preview.unavailable;
      return;
    }
    if (!event_follow::MatchesEventTab(track, tab == TournamentViewTabs::MetaEvents))
      return;
    inspect(event, grouped, category, track);
    if (track == event_follow::Track::Meta) {
      auto sections = ReadMetaSections(event, report);
      preview.unavailable += sections.unavailable;
      for (auto& item : sections.items)
        preview.Include(std::move(item));
    }
  };
  const auto count = cards->Count();
  for (int32_t i = 0; i < count; ++i) {
    auto* context = (*cards)[i];
    if (!context)
      return {};
    if (auto* group = context->Bucket()) {
      ++groups;
      if (auto* meta = group->As<event_tracker_cache::MetaEventCategory>()) {
        include(meta->Get<"EventModel", EventModel*>(), false);
        continue;
      }
      auto* events = group->DirectEvents();
      if (!events) {
        ++preview.unavailable;
        continue;
      }
      const auto size = events->Count();
      for (int32_t j = 0; j < size; ++j) {
        auto* item = (*events)[j];
        ++members;
        include(item ? item->As<EventModel>() : nullptr, true);
      }
    } else if (auto* event = context->IndividualEvent()) {
      ++standalone;
      include(event, false);
    }
  }
  // A stale copy from another group must not restore a collected round, regardless of scan order.
  for (const auto& [id, start] : retired)
    std::erase_if(preview.items, [&](const auto& item) { return item.id == id && item.start == start; });
  preview.Finish();
  if (report)
    spdlog::info("[EventTracker] {} cards={} groups={} members={} standalone={} listed={} solo={} unavailable={} "
                 "missing_titles={}",
                 tab == TournamentViewTabs::MetaEvents ? "Boldly Go"
                 : season                              ? "Season Passes"
                                                       : "Events",
                 count, groups, members, standalone, preview.items.size(),
                 std::count_if(preview.items.begin(), preview.items.end(), [](const auto& x) { return x.solo; }),
                 preview.unavailable, names_missing);
  for (const auto& [key, total] : mix) {
    const auto [category, term, grouped, solo] = key;
    spdlog::info("[EventTracker] Candidates category={} term={} grouped={} solo={} count={}", category, term, grouped,
                 solo, total);
  }
  return preview;
}

struct EventsTab {
  IdleSearch                    search;
  TournamentViewTabs            tab         = TournamentViewTabs::Unavailable;
  TournamentViewTabs            visible_tab = TournamentViewTabs::Unavailable;
  std::vector<il2cpp::GcHandle> sources;
  il2cpp::GcHandle              canvas;
  event_follow::Menu            menu;
  event_follow::Preview         shown;
  int                           layout_attempts = 0;
  event_follow::Restore         restore;

  void Release(MilestoneCard* card)
  {
    std::erase_if(sources, [card](const auto& handle) { return !handle.Get() || handle.Get() == card; });
  }

  TournamentViewTabs Bind(MilestoneCard* card)
  {
    search.Wake();
    const auto next = event_list::RootTab(card->EventsHub());
    if (next == TournamentViewTabs::Unavailable)
      return next;
    // Switching tabs can reuse the same canvas. Discard the old controls and read the new list once.
    if (tab != next) {
      Clear();
      sources.clear();
      tab = next;
    }
    layout_attempts = 0;
    restore.Bind(event_tracker_state.choices);
    sources.push_back(il2cpp::GcHandle::Weak(card));
    return tab;
  }

  void Clear()
  {
    menu.Clear();
    shown   = {};
    restore = {};
    canvas.Reset();
  }

  // Retry an unavailable initial list once per new batch of root cards, never on a timer.
  void Frame()
  {
    using event_follow::Action;
    using event_follow::Click;
    visible_tab = TournamentViewTabs::Unavailable;
    if (sources.empty() && !canvas)
      return;
    const auto now = IdleSearch::Clock::now();
    if (!canvas && !search.Due(now))
      return;
    auto* owner = canvas.Get<CanvasController>();
    if (!unity::Alive(owner) || !owner->isActiveAndEnabled() || !owner->Visible()) {
      if (canvas)
        Clear();
      owner = nullptr;
    }
    bool expanded = false;
    if (owner) {
      auto* context = owner->Get<"Context", ServerManagedReference*>();
      if (sources.empty() || !context || event_list::RootTab(context->As<TournamentShopContext>()) != tab)
        return Clear();
      visible_tab = tab;
      if (!menu.Exists())
        return Clear();
      expanded = menu.Expanded();
      if (!expanded) {
        if (menu.Open()) {
          menu.Close();
          shown = {};
        }
        if (!restore.Pending())
          return;
      }
    }
    const auto click = menu.Open() ? menu.Read() : Click{};
    if (click.action == Action::Close)
      return menu.Close();
    if (click.action == Action::AskClear || click.action == Action::Cancel) {
      if (!menu.Show(shown, event_tracker_state.choices, {}, click.action == Action::AskClear))
        menu.Close();
      return;
    }
    if (menu.Open() && click.action == Action::None)
      return;

    std::erase_if(sources, [](const auto& h) { return !unity::Alive(h.Get()); });
    MilestoneCard*     source = nullptr;
    event_list::Cards* cards  = nullptr;
    for (const auto& weak : sources) {
      auto* card = weak.Get<MilestoneCard>();
      if (!card || !card->isActiveAndEnabled() || event_list::RootTab(card->EventsHub()) != tab)
        continue;
      auto* view = CanvasController::Of(card);
      if (!unity::Alive(view) || !view->Visible() || (owner && view != owner))
        continue;
      visible_tab = tab;
      if (!owner && !canvas) {
        auto* label     = card->EventsBucket() ? card->EventCountText() : card->PointsText();
        auto* font      = label ? label->Get<"font", unity::TMP_FontAsset*>() : nullptr;
        auto* transform = view->transform();
        auto* rect      = unity::Alive(transform) ? transform->As<unity::RectTransform>() : nullptr;
        if (!unity::Alive(font) || !rect)
          continue;
        if (!menu.Create(rect, font)) {
          Clear();
          if (++layout_attempts >= 12) {
            if (Config::Get().diagnostics.event_milestones)
              spdlog::info("[EventTracker] Events menu unavailable on {}x{} canvas", rect->rect().width,
                           rect->rect().height);
            sources.clear();
          }
          return;
        }
        canvas = il2cpp::GcHandle::Weak(view);
      }
      if (view != canvas.Get())
        continue;
      source = card;
      // A pooled card may briefly retain the previous list's context. Try another bound source.
      cards = event_list::RootCards(card, tab);
      if (cards)
        break;
    }
    if (!source) {
      search.Miss(now);
      return Clear();
    }
    search.Wake();

    auto& tracker = event_tracker_state;
    auto  current = ReadEventTab(source, cards, tab, Config::Get().diagnostics.event_milestones);
    restore.Observe(current ? &*current : nullptr);
    std::string_view note;
    if (!current) {
      if (expanded) {
        shown = {};
        if (!menu.Show(shown, tracker.choices, "Reopen when events load"))
          menu.Close();
      }
      return;
    }
    const bool edit = click.action != Action::None && click.action != Action::Close;
    bool       changed = false;
    if (edit) {
      if (Apply(shown, *current, click, mod_state::StateWriter::MaximumEventFollows, tracker.choices)) {
        current->PruneUnselected(tracker.choices);
        std::erase_if(tracker.events, [&](const auto& e) { return !tracker.Wants(e.id); });
        changed = true;
      } else
        note = "List changed or full";
    }
    for (const auto& item : current->items)
      if (tracker.Wants(item.id))
        tracker.SetRound({item.id, item.start, item.expires, item.Row()}, item.deadlines.reading, true, "drawer");
    if (changed)
      tracker.Save();
    tracker.InvalidateRounds();
    if (expanded) {
      shown = std::move(*current);
      if (!menu.Show(shown, tracker.choices, note))
        menu.Close();
    }
  }
};
auto& events_tab = *new EventsTab;

// A saved ID is a preference. Only the game's current model can supply a tracked round.
// Only last-seen dates may change during restore. Never refresh, join or claim.
struct TrackerStartup {
  event_tracker_startup::Gate gate;
  EventClock::time_point      began{};
  bool                        events_seen = false, season_seen = false, daily_seen = false;
  bool                        waiting_logged = false;
  size_t                      cursor         = 0;
  struct Counts {
    int  existing = 0, absent = 0, invalid = 0, names = 0, unavailable = 0;
    int  events = 0, passes = 0, daily = 0;
    bool retry_reward = false;
  } counts;

  void Inspect(event_tracker_cache::Cache& cache, const std::string& saved)
  {
    auto&      tracker  = event_tracker_state;
    const bool daily    = saved.starts_with("daily:");
    const auto previous = std::ranges::find(tracker.events, saved, &event_follow::Round::id);
    const bool retry    = previous != tracker.events.end();
    if (retry && (daily || previous->row.reward != FinalReward::Unknown)) {
      ++counts.existing;
      return;
    }
    // A client can install the event tracker even when its optional daily observers failed.
    if (daily && !std::ranges::any_of(FeatureInstallations(), [](const FeatureInstallation& feature) {
          return feature.state == InstallState::kInstalled && feature.name
                 && std::string_view(feature.name) == kDailyGoalTracker.name;
        })) {
      ++counts.invalid;
      return;
    }
    if (saved.starts_with("meta:")) {
      auto item = ReadSavedSection(saved);
      if (!item || (retry && !event_meta::SameRound(*previous, *item))) {
        ++counts.absent;
        return;
      }
      counts.retry_reward |= item->reward == FinalReward::Unknown;
      if (tracker.SetRound({saved, item->start, item->expires, item->Row()}, item->deadlines.reading)) {
        tracker.InvalidateRounds();
        ++counts.events;
      }
      return;
    }
    const auto config = daily ? saved.substr(6) : saved;
    auto*      event  = cache.Find(config);
    if (!event) {
      ++counts.absent;
      return;
    }
    const auto category = event_list::Category(event);
    if (event->ConfigId() != config || category < 0 || category == 2 || category == event_follow::kAllianceTaskCategory
        || daily != event->DailyGoal() || daily != (category == 1)) {
      ++counts.invalid;
      return;
    }
    auto* locale = retry ? nullptr : cache.TitleTemplate(daily);
    if (daily) {
      if (UpdateDaily(event, locale))
        ++counts.daily;
      else
        ++counts.unavailable;
      return;
    }
    auto* schedule = event->Schedule();
    if (!schedule) {
      ++counts.unavailable;
      return;
    }
    const auto start   = schedule->TryStartTime();
    const auto end     = schedule->TryEndTime();
    const auto joined  = schedule->TryJoined();
    const auto scoring = event->TryScoringMilestones();
    const auto now     = hyperthermic_decay_binding::TryServerTicks();
    if (!start || !end || !joined || !scoring || !now || start.value.Ticks() <= 0 || start.value.Ticks() > now.value
        || end.value.Ticks() <= start.value.Ticks()) {
      ++counts.invalid;
      return;
    }
    if (!scoring.value) {
      const auto expires = EventExpiry(start.value.Ticks(), end.value.Ticks(), now.value);
      const auto board   = !retry && expires && joined.value ? event_leaderboard::Board(event) : std::nullopt;
      if (!board) {
        ++counts.invalid;
        return;
      }
      auto title = locale ? EventTrackerTitle(locale, event) : std::string{};
      if (title.empty()) {
        tracker.Seen(saved);
        ++counts.names;
        return;
      }
      const auto item = LeaderboardItem(event, *board, saved, start.value.Ticks(), end.value.Ticks(), *expires,
                                        std::move(title), DetailsId(event, category));
      if (!tracker.SetRound({saved, item.start, item.expires, item.Row()})) {
        ++counts.invalid;
        return;
      }
      tracker.InvalidateRounds();
      ++counts.events;
      return;
    }
    const auto standing = ReadTrackedStanding(event);
    if (!standing) {
      ++counts.unavailable;
      return;
    }
    // A score can arrive before the claim flags. Only resolve the same completed round on a retry.
    const auto details_id = DetailsId(event, category);
    if (retry
        && (previous->start != start.value.Ticks() || previous->row.end != end.value.Ticks()
            || previous->ConflictsWith(start.value.Ticks(), details_id) || previous->row.total != standing->total
            || standing->reached != standing->total)) {
      ++counts.invalid;
      return;
    }
    const auto [progress, reward, deadlines] =
        TrackerObservation(event, schedule, *standing, start.value.Ticks(), end.value.Ticks(), now.value,
                           EventClock::now(), retry ? &*previous : nullptr);
    const auto expires = deadlines.VisibleUntil(reward);
    if (!expires || (!joined.value && reward != FinalReward::Ready)) {
      ++counts.invalid;
      return;
    }
    counts.retry_reward |= reward == FinalReward::Unknown;
    if (retry) {
      ++counts.existing;
      if (reward == FinalReward::Ready || reward == FinalReward::Claimed) {
        tracker.Seen(saved);
        previous->row.reward           = reward;
        previous->row.progress         = TrackerProgress(progress, reward);
        previous->row.milestone_spans  = progress.milestone_spans;
        previous->row.scoring_deadline = deadlines.scoring;
        previous->row.schedule_expiry  = deadlines.expiry;
        previous->reading              = deadlines.reading;
        previous->expires              = *expires;
        tracker.InvalidateRounds();
      }
      return;
    }
    auto title = locale ? EventTrackerTitle(locale, event) : std::string{};
    if (title.empty()) {
      tracker.Seen(saved);
      ++counts.names;
      return;
    }
    const auto type = CardTrackLabel(event, category);
    auto row = event_follow::MakeRow(std::string(event_follow::DisplayTitle(title, type)), type,
                                     TrackerProgress(progress, reward), end.value.Ticks(), reward, progress, deadlines,
                                     details_id);
    if (!tracker.SetRound({saved, start.value.Ticks(), *expires, std::move(row)}, deadlines.reading)) {
      ++counts.invalid;
      return;
    }
    tracker.InvalidateRounds();
    if (type == "BP" || type == "PASS")
      ++counts.passes;
    else
      ++counts.events;
  }

  void Frame()
  {
    auto&       tracker = event_tracker_state;
    const auto& picks   = tracker.choices.ids;
    // A known round ended during this session. Give the game's replacement data the same
    // bounded opportunity to arrive as at login. Only revisit unresolved final rewards.
    if (tracker.round_expired) {
      tracker.round_expired = false;
      gate                  = {};
      cursor                = 0;
    }
    if (gate.done || picks.empty())
      return;
    const auto now = EventClock::now();
    if (began == EventClock::time_point{}) {
      began = now;
      spdlog::info("[TrackerStartup] waiting for HUD saved={} daily={}", picks.size(),
                   std::ranges::count_if(picks, [](const auto& id) { return id.starts_with("daily:"); }));
    }
    if (cursor == 0 && !gate.Due(now))
      return;
    const bool hud     = tracker.OnHud();
    const bool clear   = hud && event_tracker_loading::Clear();
    const auto section = tracker.foreground.section;
    if (cursor && (!clear || section != gate.section)) {
      cursor = 0;
      gate.since.reset();
      return;
    }
    if (!cursor) {
      if (!gate.Ready(now, clear, section)) {
        if (!waiting_logged && now - began >= std::chrono::seconds(20)) {
          waiting_logged = true;
          spdlog::info("[TrackerStartup] waiting hud={} clear={} section={}", hud, clear, section);
        }
        return;
      }
      counts = {};
    }
    auto cache = event_tracker_cache::Existing();
    // Limit work per frame even if every saved follow is still live.
    const auto limit = std::min(picks.size(), cursor + 4);
    while (cursor < limit)
      Inspect(cache, picks[cursor++]);
    if (cursor < picks.size())
      return;
    cursor = 0;
    gate.Finish(now, counts.absent || counts.unavailable || counts.names || counts.invalid || counts.retry_reward);
    const auto& ui = Config::Get().ui;
    tracker.map.Update(tracker.events, TrackerFilter(ui), now);
    const auto claimed =
        std::ranges::count_if(tracker.events, [](const auto& r) { return r.row.reward == FinalReward::Claimed; });
    spdlog::info(
        "[TrackerStartup] pass={} ms={} manager={} saved={} existing={} added_events={} added_pass={} added_daily={} "
        "missing={} excluded={} names_missing={} data_missing={} claimed={} visible={} tabs_seen={}/{}/{}",
        gate.attempts, std::chrono::duration_cast<std::chrono::milliseconds>(now - began).count(),
        cache.manager != nullptr, picks.size(), counts.existing, counts.events, counts.passes, counts.daily,
        counts.absent, counts.invalid, counts.names, counts.unavailable, claimed, tracker.map.rows.size(), events_seen,
        season_seen, daily_seen);
  }
};
TrackerStartup tracker_startup;

std::string_view ShowTaskTooltip(EventModel* task, const event_follow::HudRow& row)
{
  const auto value   = task->TryCurrentValue();
  const auto maximum = task->TryMaxValue();
  if (!value || !maximum)
    return "progress";
  const auto standing = row.TaskTooltipStanding(value.value, maximum.value);
  if (!standing)
    return "progress";
  const auto show = row.IsDaily() ? event_tooltip::ShowDaily : event_tooltip::ShowAllianceTask;
  return show(task, standing->reached, standing->total).reason;
}

// --- Alliance Tournament task ---

struct TrackerAllianceTask {
  EventClock::time_point   next{};
  bool                     refresh = true;
  std::string_view         status;

  static std::optional<int64_t> Deadline(event_tracker_cache::AllianceGamesManager* manager, int64_t ticks,
                                         int64_t task_end)
  {
    auto* game     = manager->Tournament();
    auto* schedule = game ? game->Schedule() : nullptr;
    if (!schedule)
      return {};
    const auto start = schedule->TryStartTime();
    const auto end   = schedule->TryEndTime();
    const auto hours = game->TryHoursPerCycle();
    if (!start || !end || !hours)
      return {};
    return event_follow::AllianceDeadline(start.value.Ticks(), hours.value, ticks,
                                          std::min(task_end, end.value.Ticks()));
  }

  void Report(std::string_view value)
  {
    if (Config::Get().diagnostics.event_milestones && status != value)
      spdlog::info("[EventTracker] Alliance Tournament task={}", value);
    status = value;
  }

  // The HUD polls the active ID once a second. A replacement task can reuse the old card's
  // ConfigId, so resolve the registered task again on the click, never the selected tile.
  static std::string_view Shortcut(const event_follow::HudRow& row, event_follow::RowAction action)
  {
    const auto& active = event_tracker_state.map.alliance;
    const auto  ticks  = hyperthermic_decay_binding::TryServerTicks();
    if (!active || !ticks || !active->Matches(row, ticks.value))
      return "round";
    auto*      manager = event_tracker_cache::AllianceGamesManager::Existing();
    const auto id      = unity::Alive(manager) ? manager->ActiveTaskId() : il2cpp::CallResult<int64_t>{};
    if (!id || id.value != row.details_id)
      return "inactive";
    auto* task = manager->RegisteredTask(id.value);
    auto* schedule =
        task && event_list::Category(task) == event_follow::kAllianceTaskCategory ? task->Schedule() : nullptr;
    if (!schedule || task->ConfigId() != row.id)
      return "task";
    const auto start = schedule->TryStartTime();
    const auto end   = schedule->TryEndTime();
    if (!start || !end || start.value.Ticks() != row.start || end.value.Ticks() != row.end)
      return "round";
    if (action == event_follow::RowAction::Scoring)
      return ShowTaskTooltip(task, row);

    // Open the task board with the same flags as the native tab. Never press a task button.
    const auto disabled = manager->FeatureDisabled();
    auto*      sections = Hub::Sections();
    if (action != event_follow::RowAction::Open || !disabled || disabled.value || !sections)
      return "unavailable";
    const auto changing = sections->TryIsSectionChangeInProgress();
    if (!changing || changing.value)
      return "busy";
    return sections->TriggerSectionChange(SectionID::Alliance_Games_TaskList, nullptr) ? "requested" : "unavailable";
  }

  // Each score notification carries a borrowed model. A late score cannot select a different task.
  void ObserveScore(EventRead& read)
  {
    auto* event = read.event;
    auto& map = event_tracker_state.map;
    if (!map.alliance || event_list::Category(event) != event_follow::kAllianceTaskCategory)
      return;
    const auto id = read.NativeId();
    if (!id || *id != map.alliance->event_id)
      return;
    auto* schedule = read.Schedule();
    if (!schedule)
      return;
    const auto start   = read.Start();
    const auto end     = read.End();
    const auto current = event->TryCurrentValue();
    const auto maximum = event->TryMaxValue();
    if (!start || !end || !current || !maximum)
      return;
    const auto score = event_follow::TaskStanding(current.value, maximum.value);
    if (score && map.alliance->UpdateScore(*id, read.Id(), start.value.Ticks(), end.value.Ticks(), *score))
      map.Invalidate();
  }

  void Frame(bool enabled, bool on_hud)
  {
    auto& map = event_tracker_state.map;
    if (!enabled) {
      if (map.alliance || !status.empty() || next != EventClock::time_point{}) {
        map.ClearAllianceTask();
        *this = {};
      }
      return;
    }
    const auto now = EventClock::now();
    if (!on_hud) {
      refresh = true;
      next    = {};
      return;
    }
    if (now < next)
      return;
    next = now + std::chrono::seconds(1);
    if (!event_tracker_loading::Clear())
      return;

    // Only check the cached active ID on a steady HUD. Resolve the list on a change or HUD return.
    auto*      manager = event_tracker_cache::AllianceGamesManager::Existing();
    const auto id      = unity::Alive(manager) ? manager->ActiveTaskId() : il2cpp::CallResult<int64_t>{};
    if (!id || id.value == -1) {
      map.ClearAllianceTask();
      return Report(id ? "none" : "waiting for manager");
    }
    if (map.alliance && (map.alliance->event_id != id.value || map.alliance->round.expires <= now))
      map.ClearAllianceTask();
    if (map.alliance && map.alliance->deadline && !refresh)
      return;
    refresh        = false;
    auto* task     = manager->RegisteredTask(id.value);
    auto* schedule =
        task && event_list::Category(task) == event_follow::kAllianceTaskCategory ? task->Schedule() : nullptr;
    if (!schedule) {
      map.ClearAllianceTask();
      next = now + std::chrono::seconds(5);
      return Report("waiting for active task");
    }
    const auto start   = schedule->TryStartTime();
    const auto end     = schedule->TryEndTime();
    const auto ticks   = hyperthermic_decay_binding::TryServerTicks();
    const auto current = task->TryCurrentValue();
    const auto maximum = task->TryMaxValue();
    const auto expires =
        start && end && ticks ? EventExpiry(start.value.Ticks(), end.value.Ticks(), ticks.value, now) : std::nullopt;
    const auto score  = current && maximum ? event_follow::TaskStanding(current.value, maximum.value) : std::nullopt;
    auto       config = task->ConfigId();
    if (!expires || !score || config.empty()) {
      map.ClearAllianceTask();
      next = now + std::chrono::seconds(5);
      return Report("waiting for progress");
    }
    // If the board is still loading, keep the score without presenting the event end as a task reset.
    const auto deadline = Deadline(manager, ticks.value, end.value.Ticks());
    const auto reset    = deadline ? EventExpiry(start.value.Ticks(), *deadline, ticks.value, now) : std::nullopt;
    if (!reset)
      next = now + std::chrono::seconds(5);
    if (map.alliance && map.alliance->round.id == config && map.alliance->round.start == start.value.Ticks()
        && map.alliance->round.row.end == end.value.Ticks() && map.alliance->round.row.total == score->total) {
      auto& active = *map.alliance;
      if (active.deadline != deadline) {
        active.deadline                   = deadline;
        active.round.expires              = reset.value_or(*expires);
        active.round.row.scoring_deadline = reset;
        map.Invalidate();
      }
      if (active.UpdateScore(id.value, config, start.value.Ticks(), end.value.Ticks(), *score))
        map.Invalidate();
      return;
    }
    map.ClearAllianceTask();
    auto cache = event_tracker_cache::Existing();
    auto title = EventTrackerTitle(cache.TitleTemplate(false), task);
    if (title.empty()) {
      next = now + std::chrono::seconds(5);
      return Report("waiting for title");
    }
    auto row =
        event_follow::MakeRow(std::move(title), "AT", {}, end.value.Ticks(), FinalReward::Pending, *score, {reset, {}});
    map.alliance = event_follow::AllianceTask{
        id.value, {std::move(config), start.value.Ticks(), reset.value_or(*expires), std::move(row)}, deadline};
    map.Invalidate();
    Report("following");
  }
};
TrackerAllianceTask tracker_alliance;

std::string_view OpenTrackedEvent(const event_follow::HudRow& row)
{
  auto  cache = event_tracker_cache::Existing();
  auto* event = cache.FindRound(row.id, row.start, row.end, row.details_id, event_tracker_cache::Lookup::Details);
  if (!event)
    return "round";
  // Pass tasks have individual details. The parent pass and reward tracks use other screens.
  const auto category = event_list::Category(event);
  if (!event_follow::DetailsCategory(category) || CardTrackLabel(event, category) != row.type)
    return "category";
  auto*      schedule = event->Schedule();
  const auto joined   = schedule ? schedule->TryJoined() : il2cpp::CallResult<bool>{};
  const auto scoring  = event->TryScoringMilestones();
  const auto now      = hyperthermic_decay_binding::TryServerTicks();
  if (!joined || !joined.value || !scoring || (!scoring.value && !event_leaderboard::IsBoard(row.type)) || !now
      || now.value < row.start || now.value >= row.end)
    return "inactive";
  return cache.OpenDetails(row.details_id) ? "requested" : "unavailable";
}

// A recurring goal can keep its ConfigId across resets. Revalidate the exact occurrence
// against the live model both at click time and once the destination list is ready.
EventModel* CurrentDaily(const event_follow::HudRow& row)
{
  if (!row.IsDaily() || !row.details_id)
    return nullptr;
  const auto now = hyperthermic_decay_binding::TryServerTicks();
  if (!now || now.value < row.start || now.value >= row.end)
    return nullptr;
  auto* goal = event_tracker_cache::Existing().FindRound(row.id.substr(6), row.start, row.end, row.details_id,
                                                         event_tracker_cache::Lookup::Daily);
  return goal && event_list::Category(goal) == 1 ? goal : nullptr;
}

std::string_view DailyShortcut(const event_follow::HudRow& row, event_follow::RowAction action)
{
  auto* goal = CurrentDaily(row);
  if (!goal)
    return "round";
  if (action == event_follow::RowAction::Scoring)
    return ShowTaskTooltip(goal, row);
  auto* sections = Hub::Sections();
  if (!sections || action != event_follow::RowAction::Open)
    return "section";
  auto& pending = event_tracker_state.navigation;
  pending       = RowNavigation{row, sections->CurrentSection(), EventClock::now() + std::chrono::seconds(5)};
  if (!sections->TriggerSectionChange(SectionID::Missions_DailyGoals, nullptr, false, false, true)) {
    pending.reset();
    return "unavailable";
  }
  return "requested";
}

std::string_view AwaitDestination(RowNavigation& request, SectionID target)
{
  const auto now = EventClock::now();
  if (now >= request.expires)
    return "timeout";
  if (!event_tracker_state.Wants(request.row.id) || !request.row.Supports(event_follow::RowAction::Open, now))
    return "expired";
  auto*      sections = Hub::Sections();
  const auto changing = sections ? sections->TryIsSectionChangeInProgress() : il2cpp::CallResult<bool>{};
  if (!changing)
    return "section";
  if (changing.value) {
    // Once navigation starts, returning to the origin means it was cancelled.
    request.origin.reset();
    return request.entered ? "left" : "pending";
  }
  const auto section = sections->CurrentSection();
  if (section != target)
    return !request.entered && section == request.origin ? "pending" : "left";
  request.entered = true;
  if (now < request.next_check)
    return "pending";
  request.next_check = now + std::chrono::milliseconds(100);
  if (!event_tracker_loading::Clear())
    return "pending";

  return "ready";
}

// The tracker stores a category key, not a native event. Resolve the parent against the displayed
// round, then use its own unlocked objectives. Do not guess a tournament ID from a category number.
std::string_view MetaShortcut(const event_follow::HudRow& row, event_follow::RowAction action)
{
  using namespace event_tracker_cache;
  auto&      pending = event_tracker_state.navigation;
  const auto pick    = event_meta::Parse(row.id);
  if ((row.type == "GOAL") != pick.has_value() || !row.Supports(action, EventClock::now()))
    return "key";
  auto  cache  = Existing();
  auto* parent = cache.FindRound(pick ? pick->parent : row.id, row.start, row.end, row.details_id, Lookup::Scoring);
  if (!parent || event_follow::EventTrack(event_list::Category(parent)) != event_follow::Track::Meta)
    return "round";
  auto*      group    = cache.MetaEvent(parent);
  auto*      schedule = parent->Schedule();
  const auto joined   = schedule ? schedule->TryJoined() : il2cpp::CallResult<bool>{};
  const auto now      = hyperthermic_decay_binding::TryServerTicks();
  const auto id       = parent->TryEventId();
  if (!group || !joined || !joined.value || !now || now.value < row.start || now.value >= row.end || !id || !id.value)
    return "inactive";
  std::vector<EventModel*> goals;
  if (pick) {
    const auto unlocked = group->TryCall<"get_UnlockedDays", int32_t()>();
    auto*      list     = group->Get<"Objectives", TournamentGroup::Events*>();
    if (!unlocked || !event_follow::AvailableObjective(pick->section.day, unlocked.value) || !list)
      return "locked";
    const auto count = list->Count();
    for (int32_t i = 0; i < count; ++i) {
      auto* item = (*list)[i];
      auto* goal = item ? item->As<EventModel>() : nullptr;
      if (ObjectiveSection(goal) == pick->section)
        goals.push_back(goal);
    }
    if (goals.empty() || !std::cmp_equal(goals.size(), row.total))
      return "objectives";
  }
  if (action == event_follow::RowAction::Scoring)
    return event_tooltip::ShowMeta(cache, parent, goals, row.title, row.progress).reason;

  auto*      sections = Hub::Sections();
  const auto changing = sections ? sections->TryIsSectionChangeInProgress() : il2cpp::CallResult<bool>{};
  if (!changing || changing.value)
    return "busy";
  if (cache.FindById(id.value) != parent)
    return "round";
  const auto origin = sections->CurrentSection();
  // TournamentManager.GoToTournamentDetails dispatches MetaEventCategory to its own screen.
  if (!cache.OpenDetails(id.value))
    return "unavailable";
  if (pick) {
    pending                 = RowNavigation{row, origin, EventClock::now() + std::chrono::seconds(5)};
    pending->row.details_id = id.value;
    pending->tabs           = event_meta::TabNavigation{pick->section};
  }
  return "requested";
}

std::string_view SelectMetaCategory(RowNavigation& request)
{
  using namespace event_tracker_cache;
  // The shortcut fires on release. A new press gives control back to the player, even
  // between the throttled checks while the game is rebuilding its category tabs.
  if (unity::Input::PointerAvailable() && unity::Input::GetMouseButtonDown(0))
    return "changed";
  const auto state = AwaitDestination(request, SectionID::MetaEvent);
  if (state != "ready")
    return state;
  const auto top  = ScreenManager::TryGetTopCanvas(0, true);
  auto*      root = top && unity::Alive(top.value) ? top.value->gameObject() : nullptr;
  if (!unity::Alive(root))
    return "pending";
  if (!request.tabs)
    return "key";
  auto& nav = *request.tabs;
  for (auto* view : il2cpp::Items(root->GetComponentsInChildren<MetaView>(false))) {
    auto* list    = unity::Alive(view) && unity::ActiveAndEnabled(view) ? view->Objectives() : nullptr;
    auto* context = unity::Alive(list) ? list->Context() : nullptr;
    auto* group   = context ? context->Field<"MetaEvent", MetaEventCategory*>() : nullptr;
    auto* parent  = group ? group->Get<"EventModel", EventModel*>() : nullptr;
    if (!parent)
      continue;
    const auto& row = request.row;
    const auto  id  = parent->TryEventId();
    if (!id || id.value != row.details_id || nav.wanted.Key(parent->ConfigId()) != row.id)
      return "different event";
    const auto unlocked = group->TryCall<"get_UnlockedDays", int32_t()>();
    if (!unlocked || !event_follow::AvailableObjective(nav.wanted.day, unlocked.value))
      return "locked";
    const auto day     = context->TryCall<"get_LastDaySelected", int32_t()>();
    const auto section = context->TryCall<"get_LastSectionSelected", int32_t()>();
    if (!day || !section || day.value < 1 || section.value < 0)
      return "pending";
    using Step          = event_meta::TabNavigation::Step;
    const auto selected = ActiveMetaSection(list);
    const auto step     = nav.Next({static_cast<uint32_t>(day.value), static_cast<uint32_t>(section.value)},
                                   selected && selected->section == nav.wanted);
    if (step == Step::Done)
      return "selected";
    if (step == Step::Cancel)
      return "changed";
    if (step == Step::Wait)
      return "pending";
    const bool change_day = step == Step::Day;
    const auto target     = nav.wanted;
    const auto [bar, index] =
        view->FindTab(change_day, id.value, static_cast<int32_t>(target.day), static_cast<int32_t>(target.number));
    if (!bar)
      return "pending";
    // A listener can change the view and then throw. Record the attempt before dispatch
    // and never retry a failed call or touch the navigation reference after it.
    (change_day ? nav.sent_day : nav.sent_section) = true;
    return bar->TryCall<"RequestSelect", void(int32_t, bool)>(index, false) ? "pending" : "unavailable";
  }
  return "pending";
}

std::string_view ScrollToDaily(RowNavigation& request)
{
  const auto state = AwaitDestination(request, SectionID::Missions_DailyGoals);
  if (state != "ready")
    return state;

  MissionDailyWidget* witness = nullptr;
  for (auto& box : follow_boxes) {
    if (!box.daily)
      continue;
    auto* widget = box.card.Get<MissionDailyWidget>();
    if (unity::Alive(widget) && widget->isActiveAndEnabled() && CanvasController::Shows(widget) && widget->Goal()
        && MissionViewController::DailyListFor(widget)) {
      witness = widget;
      break;
    }
  }
  if (!witness)
    return "pending";
  auto* goal = CurrentDaily(request.row);
  return goal ? daily_goal_scroll::Try(witness, goal) : "round";
}

void LogEventTimers(EventTracker& tracker, EventClock::time_point now)
{
  using event_follow::TimerKind;
  tracker.timers.Update(
      tracker.events, now,
      [now](uint64_t token, const event_follow::TimerLog::Sample& sample, const event_follow::Round& round) {
        const char* state    = sample.reward == FinalReward::Ready     ? "ready"
                               : sample.reward == FinalReward::Claimed ? "claimed"
                               : sample.reward == FinalReward::Pending ? "pending"
                                                                       : "unknown";
        const char* selected = sample.selected == TimerKind::Scoring ? "scoring" : "none";
        const auto  seconds  = [now](const auto& deadline) {
          return deadline ? event_follow::SecondsUntil(deadline, now) : -1;
        };
        spdlog::info("[EventTracker] clock event={:016x} type={} tiers={}/{} reward={} sample_server_ticks={} "
                     "end_ticks={} expire_ticks={} scoring_s={} expiry_s={} retained={} selected={}",
                     token, round.row.type, sample.reached, sample.total, state, round.reading.server_ticks, sample.end,
                     sample.expiry, seconds(round.row.scoring_deadline), seconds(round.row.schedule_expiry),
                     sample.retained, selected);
      });
}

// Use the section and visible owner already checked by OnHud and EventsTab::Frame.
// A bound tile (or the last cached tab) alone is not evidence of a visit.
std::string_view TrackerScreen(const EventTracker& tracker)
{
  if (tracker.next_foreground == EventClock::time_point{} || tracker.foreground.group == UiScaleGroup::None)
    return "unknown";
  switch (static_cast<SectionID>(tracker.foreground.section)) {
    case SectionID::Tournament_Group_Selection:
      return "hub";
    case SectionID::Tournament_Selection:
      return "selection";
    case SectionID::MetaEvent:
    case SectionID::Tournament_Detail:
    case SectionID::Tournament_Detail_ServerClash:
      return "detail";
    case SectionID::Tournament_Leaderboard:
      return "leaderboard";
    case SectionID::Tournament_Store_Bucket_Content:
      return "event_store";
    default:
      return tracker.foreground.group == UiScaleGroup::Hud ? "map" : "other";
  }
}

void ObserveTrackerVisit(EventTracker& tracker, EventClock::time_point now)
{
  const auto tab   = events_tab.visible_tab == TournamentViewTabs::MetaEvents   ? "meta"
                     : events_tab.visible_tab == TournamentViewTabs::Events     ? "events"
                     : events_tab.visible_tab == TournamentViewTabs::BattlePass ? "season"
                                                                                : "unknown";
  auto&      visit = tracker.visit;
  if (visit.Observe(TrackerScreen(tracker), tab, now))
    spdlog::info("[EventTracker] view={} tab={} visit={} since_exit_ms={}", visit.screen, visit.tab, visit.number,
                 visit.SinceExit(now));
}

// One update can merge hundreds of models. Wait for the game to finish the batch and populate
// its participant cache, then look up only followed alliance milestones and leaderboards by their native IDs.
void RefreshMergedProgress(EventTracker& tracker, unsigned frames)
{
  ScoreSource::Batch batch(milestone_scores);
  unsigned           ams = 0, boards = 0, ams_changed = 0, boards_changed = 0, gaps = 0;
  const auto now = EventClock::now();
  if (std::ranges::none_of(tracker.events, [now](const auto& round) { return round.WatchesOtherScores(now); }))
    return;
  auto       cache = event_tracker_cache::Existing();
  const auto ticks = hyperthermic_decay_binding::TryServerTicks();
  // Zero native frames means this is the single retry, never a new wake.
  const bool retry  = frames == 0;
  unsigned   missed = 0;
  for (auto& round : tracker.events) {
    auto& row = round.row;
    const bool pending = std::exchange(round.retry_progress, false);
    if ((retry && !pending) || !round.WatchesOtherScores(now) || !tracker.Wants(round.id))
      continue;
    const auto miss = [&] {
      ++missed;
      if (!retry)
        tracker.progress.Miss(round, now);
    };
    if (!cache.manager || !ticks || ticks.value <= 0) {
      miss();
      continue;
    }
    if (ticks.value < round.start || ticks.value >= row.end)
      continue;
    // Only spend the fallback configuration lookup on the final attempt. FindRound
    // still checks the native ID and both deadlines before accepting the result.
    using event_tracker_cache::Lookup;
    auto* event =
        cache.FindRound(round.id, round.start, row.end, row.details_id, retry ? Lookup::Scoring : Lookup::Details);
    if (!event || CardTrackLabel(event, event_list::Category(event)) != row.type) {
      miss();
      continue;
    }
    auto*      schedule = event->Schedule();
    const auto joined   = schedule ? schedule->TryJoined() : il2cpp::CallResult<bool>{};
    const auto scoring  = event->TryScoringMilestones();
    if (!joined || !scoring) {
      miss();
      continue;
    }
    if (!joined.value || scoring.value != (row.type == "AMS"))
      continue;
    if (row.placement) {
      const auto place = event_leaderboard::ReadWithLeader(event, row.placement->kind);
      ++boards;
      if (place.gap)
        ++gaps;
      if (!place.position || !place.score) {
        miss();
      } else if (row.placement != place) {
        ++boards_changed;
        LogLocalPlacement(tracker.map, round, place, "cache");
        row.placement = place;
        row.progress  = event_leaderboard::Progress(place);
        tracker.map.Invalidate();
      }
      continue;
    }
    EventRead   read(event);
    const auto& standing = read.Standing();
    if (!standing) {
      miss();
      continue;
    }
    const auto observation =
        TrackerObservation(event, schedule, *standing, round.start, row.end, ticks.value, now, &round);
    const auto expires = observation.deadlines.VisibleUntil(observation.reward);
    ++ams;
    if (expires && observation.ChangesProgress(row)) {
      ++ams_changed;
      ApplyTrackedProgress(round, row.end, row.details_id, observation, *expires);
      batch.Publish([&] {
        return std::optional{event_scores::Score{round.id, round.start, row.end, row.details_id, read.Score().value,
                                                 event_scores::Origin::Cache}};
      });
    }
  }
  // A cache check is not evidence of a new score or a server request.
  if (Config::Get().diagnostics.event_milestones)
    spdlog::info(
        "[EventTracker] recheck frames={} ams={} ams_changed={} boards={} boards_changed={} cached_gaps={} retry={} "
        "missed={}",
        frames, ams, ams_changed, boards, boards_changed, gaps, retry, missed);
}

void EventTrackerFrame()
{
  auto& tracker = event_tracker_state;
  tracker.ObserveSave();
  const auto& config = Config::Get();
  if (!config.diagnostics.event_milestones)
    milestone_log.Reset();
  const bool enabled = config.ui.show_event_tracker;
  if (!enabled || tracker.events.empty()) {
    tracker.claims.clear();
    tracker.service_claims = {};
    tracker.progress       = {};
    tracker.visit          = {};
  } else if (tracker.progress.Pending()) {
    const auto now = EventClock::now();
    if (const auto frames = tracker.progress.Take(now, tracker.events)) {
      RefreshMetaSections(tracker);
      RefreshMergedProgress(tracker, frames);
    } else if (tracker.progress.TakeRetry(now))
      RefreshMergedProgress(tracker, 0);
  }
  if (tracker.service_claims.Pending())
    tracker.service_claims.Refresh(tracker.events, EventClock::now(), CheckTrackerClaim);
  if (tracker.navigation) {
    const bool tabs   = tracker.navigation->tabs.has_value();
    const auto result = !enabled ? "disabled"
                        : tabs   ? SelectMetaCategory(*tracker.navigation)
                                 : ScrollToDaily(*tracker.navigation);
    if (result != "pending") {
      tracker.navigation.reset();
      spdlog::info("[EventTracker] {}={}", tabs ? "category" : "daily scroll", result);
    }
  }
  const bool auto_task = enabled && Config::Get().ui.event_tracker_alliance_task;
  const bool task_hud  = auto_task && tracker.OnHud();
  tracker_alliance.Frame(auto_task, task_hud);
  if (!enabled) {
    tracker.hidden_by_shortcut = false;
    tracker.section_attempts   = {};
    tracker.map.comparisons.clear();
    daily_list_seen.Reset();
    if (detail_follow.owner)
      detail_follow.Clear();
  }
  if (enabled) {
    tracker_startup.Frame();
    RefreshSectionFollow();
  } else if (tracker_startup.began != EventClock::time_point{})
    tracker_startup = {};
  const bool detail_changed = enabled && detail_follow.Frame();
  tracker.FlushDates();
  const bool log_timers = enabled && Config::Get().diagnostics.event_timers;
  if (!log_timers || tracker.events.empty())
    tracker.timers.Reset();
  if (tracker.events.empty() && !tracker.map.alliance && follow_boxes.empty() && events_tab.sources.empty()
      && !events_tab.canvas)
    return tracker.Hide();
  if (!enabled) {
    events_tab.Clear();
    events_tab.sources.clear();
    ClearFollowBoxes();
    if (!tracker.events.empty()) {
      tracker.events.clear();
      tracker.map = {};
    }
    return tracker.Hide();
  }
  tracker.Expire();
  events_tab.Frame();
  // The drawer leaves other cards accessible. Mirror a card edit before the next drawer click.
  if ((ReadFollowBoxes() || detail_changed) && events_tab.menu.Open()) {
    events_tab.shown.PruneUnselected(tracker.choices);
    if (!events_tab.menu.Show(events_tab.shown, tracker.choices, {}))
      events_tab.menu.Close();
  }
  const auto now = EventClock::now();
  if (log_timers && !tracker.events.empty())
    LogEventTimers(tracker, now);
  if (tracker.events.empty() && !tracker.map.alliance)
    return tracker.Hide();
  const auto& ui = Config::Get().ui;
  tracker.map.Update(tracker.events, TrackerFilter(ui), now);
  const bool observe = !tracker.events.empty() && Config::Get().diagnostics.event_milestones;
  const bool on_hud  = auto_task ? task_hud : ((!tracker.map.rows.empty() || observe) && tracker.OnHud());
  if (observe)
    ObserveTrackerVisit(tracker, now);
  else if (!tracker.visit.screen.empty())
    tracker.visit = {};
  if (tracker.map.rows.empty())
    return tracker.Hide();
  // Section transitions briefly report no HUD. Keep our inactive panel, then
  // resolve the native host again before showing it on the next screen.
  if (!on_hud || tracker.hidden_by_shortcut)
    return tracker.hud.Conceal();
  tracker.hud.Show(tracker.map, ui.event_tracker_rows, ui.event_tracker_next_position, ui.event_tracker_style,
                   ui.event_tracker_skin, ui.event_tracker_artwork, ui.event_tracker_background_opacity,
                   ui.event_tracker_border, ui.event_tracker_labels, ui.event_tracker_strip, ui.event_tracker_rounded,
                   ui.event_tracker_phd_filled,
                   {ui.event_tracker_pips, ui.event_tracker_daily_progress, ui.event_tracker_at_progress},
                   ui.event_tracker_keep_on_target, tracker.foreground.section, observe);
  tracker.showing = true;
  const auto [row, action] = tracker.hud.TakeRowClick();
  // A dialog may have appeared since the HUD's last layout pass.
  if (!row || !event_tracker_loading::Clear() || CurrentUiScaleContext().group != UiScaleGroup::Hud)
    return;
  tracker.navigation.reset();
  if (row->type == "META" || row->type == "GOAL") {
    const auto clicked = *row;
    const auto result  = MetaShortcut(clicked, action);
    spdlog::info("[EventTracker] {} {}={}", clicked.type, action == event_follow::RowAction::Open ? "open" : "tooltip",
                 result);
  } else if (row->type == "AT") {
    const auto result = TrackerAllianceTask::Shortcut(*row, action);
    spdlog::info("[EventTracker] AT {}={}", action == event_follow::RowAction::Open ? "open" : "tooltip", result);
  } else if (row->IsDaily()) {
    const auto result = DailyShortcut(*row, action);
    spdlog::info("[EventTracker] daily {}={}", action == event_follow::RowAction::Open ? "open" : "tooltip", result);
  } else if (action == event_follow::RowAction::Open) {
    const auto type   = row->type;
    const auto result = OpenTrackedEvent(*row);
    spdlog::info("[EventTracker] open={} type={}", result, type);
  } else if (action == event_follow::RowAction::Scoring) {
    const auto              result = event_tooltip::Show(row->id, row->start, row->end, row->details_id);
    static std::string_view last;
    if (last != result.reason) {
      last = result.reason;
      spdlog::info("[EventTracker] tooltip={} objectives={} tabs_seen={}/{}/{}", last, result.objectives,
                   tracker_startup.events_seen, tracker_startup.season_seen, tracker_startup.daily_seen);
    }
  }
}

void ResetEventTracker()
{
  tracker_alliance = {};
  tracker_startup = {};
  daily_list_seen.Reset();
  events_tab = EventsTab{};
  detail_follow                        = {};
  next_section_scan = {};
  event_tracker_state.section_attempts = {};
  follow_boxes.clear();
  event_tracker_state.hud.Reset();
  event_tracker_state.navigation.reset();
  event_tracker_state.claims.clear();
  event_tracker_state.service_claims = {};
  event_tracker_state.events.clear();
  event_tracker_state.timers.Reset();
  event_tracker_state.map                = {};
  event_tracker_state.foreground         = {};
  event_tracker_state.next_foreground    = {};
  event_tracker_state.showing            = false;
  event_tracker_state.hidden_by_shortcut = false;
  event_tracker_state.round_expired      = false;
  event_tracker_state.progress           = {};
  event_tracker_state.visit              = {};
}

void TournamentSelectionCarouselWidget_SetWidgetData_Hook(auto original, MilestoneCard* _this)
{
  if (ModSessionSuspended())
    return original(_this);
  events_tab.Release(_this);
  ClearFollowBoxes(_this);
  const bool cleared = ClearCardMilestones(_this);
  original(_this);
  const auto& config = Config::Get();
  if (!cleared || ModSessionSuspended())
    return;
  if (config.ui.show_event_tracker && EventTrackerAvailable()) {
    const auto tab = events_tab.Bind(_this);
    tracker_startup.events_seen |= tab == TournamentViewTabs::Events;
    tracker_startup.season_seen |= tab == TournamentViewTabs::BattlePass;
    if (auto* event = FollowCardEvent(_this, tab)) {
      ShowFollowBox(_this, event, tab);
      return;
    }
  }
  const bool tracking = config.ui.show_event_tracker && !event_tracker_state.choices.ids.empty();
  ScoreSource::Batch batch(milestone_scores);
  if (!config.ui.show_event_bucket_summaries && !tracking && !batch.Active())
    return;
  auto* bucket = _this->EventsBucket();
  if (!bucket) {
    if (config.diagnostics.event_milestones)
      spdlog::info("[EventBucketSummaries] skipped non-group or unavailable Events context");
    return;
  }
  auto* events = bucket->DirectEvents();
  const auto summary = ObserveGroup(events, tracking, config.ui.show_event_bucket_summaries, batch);
  if (!config.ui.show_event_bucket_summaries)
    return;
  const auto hint    = summary ? summary->Hint() : std::string{};
  // Count saved Follow choices even when a HUD filter or page hides the row.
  // If both hints do not fit, retain the original claim/progress hint.
  bool shown = false;
  if (summary && summary->tracked > 0) {
    const auto tracked = fmt::format("{} tracked", summary->tracked);
    shown              = ShowCardMilestones(_this, hint.empty() ? tracked : fmt::format("{}  ·  {}", hint, tracked));
  }
  if (!shown && summary && !hint.empty() && (!summary->tracked || ClearCardMilestones(_this)))
    shown = ShowCardMilestones(_this, hint);
  if (config.diagnostics.event_milestones)
    spdlog::info("[EventBucketSummaries] count={} claimable={} unfinished={} tracked={} shown={}",
                 events ? events->Count() : 0, summary ? summary->claimable : -1,
                 summary && summary->progress_known ? summary->unfinished : -1, summary ? summary->tracked : -1, shown);
}

void TournamentSelectionCarouselWidget_OnAboutToReleaseContext_Hook(auto original, MilestoneCard* _this)
{
  if (ModSessionSuspended())
    return original(_this);
  events_tab.Release(_this);
  ClearFollowBoxes(_this);
  ClearCardMilestones(_this);
  original(_this);
}

void EventModel_MergeVolatileStateFrom_Hook(auto original, EventModel* _this, EventModel* incoming)
{
  original(_this, incoming);
  if (incoming && std::this_thread::get_id() == milestone_game_thread && !ModSessionSuspended()) {
    event_tracker_state.progress.dirty = true;
    auto& attempts                     = event_tracker_state.section_attempts;
    if (_this && attempts.Waiting() && Config::Get().ui.show_event_tracker)
      attempts.Wake(event_follow::EventTrack(event_list::Category(_this)));
  }
}

// A full standings response can supersede the cached leader, even before Follow is checked.
void EventModel_MergeFrom_Hook(auto original, EventModel* _this, int64_t alliance_id, Il2CppString* user_id,
                               int64_t ranking_id, ServerManagedReference* ranks,
                               event_leaderboard::RankingFetchType source)
{
  original(_this, alliance_id, user_id, ranking_id, ranks, source);
  if (std::this_thread::get_id() != milestone_game_thread || ModSessionSuspended()
      || !Config::Get().ui.show_event_tracker || !EventTrackerAvailable())
    return;
  auto* event = _this;
  if (!event_leaderboard::IsStandings(source))
    return;
  const auto board = event_leaderboard::Board(event);
  if (!board || !ranking_id || DetailsId(event, 0) != ranking_id)
    return;
  const auto model_id = event->TryCall<"get_Id", int64_t()>();
  if (!model_id || model_id.value != ranking_id)
    return;
  const auto id = event->ConfigId();
  if (!mod_state::StateWriter::ValidEventId(id))
    return;
  auto& tracker  = event_tracker_state;
  auto* schedule = event->Schedule();
  if (!schedule)
    return;
  const auto start = schedule->TryStartTime(), end = schedule->TryEndTime();
  const auto joined = schedule->TryJoined();
  const auto now    = hyperthermic_decay_binding::TryServerTicks();
  if (!start || !end || !joined || !now)
    return;
  const auto current  = EventClock::now();
  const auto expires  = EventExpiry(start.value.Ticks(), end.value.Ticks(), now.value, current);
  const bool followed = tracker.Wants(id);
  if (!joined.value || !expires) {
    if (followed)
      UpdateFollow(event);
    return;
  }
  // Use one passive snapshot for both the tracked row and the response comparison.
  const auto before =
      followed && Config::Get().diagnostics.event_milestones ? TrackedPlacement::Read(tracker, id) : std::nullopt;
  const auto local = event_leaderboard::ReadWithLeader(event, *board);
  if (followed)
    UpdateFollow(event, nullptr, false, &local);
  const auto gaps = event_leaderboard::ReadGaps(event, ranks, source, local);
  tracker.map.ObserveStandings(id, start.value.Ticks(), end.value.Ticks(), ranking_id, local, gaps, current, *expires);
  if (before)
    before->Report(tracker, id, "standings");
  if (Config::Get().diagnostics.event_milestones && followed)
    spdlog::info("[EventTracker] standings type={} cached_gap={} response_gap={}", event_leaderboard::Tag(*board),
                 local.gap.has_value(), gaps.leader.has_value());
}

// The client batches notifications on its own tick. Never refresh an event or retain a managed model here.
void TournamentsEventContainer_AddToScoreChanged_Hook(auto original, TournamentsEventContainer* _this,
                                                      ServerManagedReference* tournament)
{
  original(_this, tournament);
  if (std::this_thread::get_id() != milestone_game_thread || ModSessionSuspended())
    return;
  const auto& config   = Config::Get();
  const bool  tracking = config.ui.show_event_tracker && !event_tracker_state.choices.ids.empty();
  const bool  alliance = config.ui.show_event_tracker && config.ui.event_tracker_alliance_task
                         && event_tracker_state.map.alliance.has_value();
  auto& map = event_tracker_state.map;
  if (!map.comparisons.empty())
    map.ExpireComparisons(EventClock::now());
  const bool comparing = config.ui.show_event_tracker && !map.comparisons.empty();
  ScoreSource::Batch batch(milestone_scores);
  auto&              attempts  = event_tracker_state.section_attempts;
  const bool         binding   = config.ui.show_event_tracker && attempts.Waiting();
  const bool         observing = tracking || alliance || comparing || batch.Active();
  if (!observing && !binding)
    return;
  auto* event = tournament ? tournament->As<EventModel>() : nullptr;
  if (!event)
    return;
  if (binding || tracking) {
    const auto track = event_follow::EventTrack(event_list::Category(event));
    if (binding)
      attempts.Wake(track);
    if (tracking && event_meta::IsMetaUpdate(track))
      event_tracker_state.progress.dirty = true;
  }
  if (!observing)
    return;
  EventRead  read(event);
  const auto before = tracking && config.diagnostics.event_milestones
                          ? TrackedPlacement::Read(event_tracker_state, read.Id())
                          : std::nullopt;
  if (comparing && map.comparisons.contains(read.Id()) && read.Schedule()) {
    const auto start = read.Start(), end = read.End();
    if (start && end)
      map.ForgetComparison(read.Id(), start.value.Ticks(), end.value.Ticks(), read.NativeId().value_or(0));
  }
  if (alliance)
    tracker_alliance.ObserveScore(read);
  if (tracking) {
    if (event->DailyGoal())
      UpdateDaily(event);
    else
      UpdateFollow(read, nullptr, false, nullptr, FollowSource::Notification);
  }
  if (before)
    before->Report(event_tracker_state, read.Id(), "notification");
  PublishScore(batch, read, event_scores::Origin::Notification);
}

void MissionDailyWidget_SetWidgetData_Hook(auto original, MissionDailyWidget* _this)
{
  if (ModSessionSuspended())
    return original(_this);
  ClearFollowBoxes(_this);
  original(_this);
  if (!ModSessionSuspended() && Config::Get().ui.show_event_tracker && EventTrackerAvailable()) {
    tracker_startup.daily_seen = true;
    ShowDailyFollowBox(_this);
  }
}

void MissionDailyWidget_ClearWidgetData_Hook(auto original, MissionDailyWidget* _this)
{
  if (!ModSessionSuspended())
    ClearFollowBoxes(_this);
  original(_this);
}

void MissionDailyWidget_OnAboutToReleaseContext_Hook(auto original, MissionDailyWidget* _this)
{
  if (!ModSessionSuspended())
    ClearFollowBoxes(_this);
  original(_this);
}

// Claimability can change in a different batch from the score. Both use the game's supplied model.
void TournamentsEventContainer_AddToClaimableTournamentReward_Hook(auto original, TournamentsEventContainer* _this,
                                                                   ServerManagedReference* tournament)
{
  original(_this, tournament);
  if (std::this_thread::get_id() != milestone_game_thread || ModSessionSuspended()
      || !Config::Get().ui.show_event_tracker || event_tracker_state.choices.ids.empty())
    return;
  auto* event = tournament ? tournament->As<EventModel>() : nullptr;
  if (event && event->DailyGoal())
    UpdateDaily(event);
}

// The success notification carries only a hash of the configuration. Recurring
// events reuse it, so associate the outgoing request with a specific round first.
void ObserveTrackerRequest(ServerManagedReference* data)
{
  auto& tracker = event_tracker_state;
  if (!data || std::this_thread::get_id() != milestone_game_thread || ModSessionSuspended()
      || !Config::Get().ui.show_event_tracker || tracker.events.empty())
    return;
  const auto now = EventClock::now();
  tracker.service_claims.Prune(tracker.events, now);
  VisitRewardModels(data, [&](EventModel* event) {
    if (!event)
      return;
    const auto key = event->TryEventId();
    if (!key)
      return;
    if (!event->DailyGoal()) {
      tracker.service_claims.Begin(
          tracker.events, key.value, now, [&](const auto& round) -> std::optional<milestones::Standing> {
            auto* schedule = event->Schedule();
            if (!schedule || event->ConfigId() != round.id)
              return {};
            const auto start = schedule->TryStartTime();
            const auto end   = schedule->TryEndTime();
            if (!start || !end || start.value.Ticks() != round.start || end.value.Ticks() != round.row.end)
              return {};
            const auto  standing = ReadTrackedStanding(event);
            const auto* result   = !standing                                                       ? "unreadable"
                                   : event_follow::FinalClaim::AtFinal(*standing, round.row.total) ? "submitted"
                                                                                                   : "partial";
            LogTrackerClaim(round, "service", result);
            return standing;
          });
      return;
    }
    auto* schedule = event->Schedule();
    if (!schedule)
      return;
    const auto start  = schedule->TryStartTime();
    const auto value  = event->TryCurrentValue();
    const auto target = event->TryMaxValue();
    if (!start || !value || !target)
      return;
    const auto standing = event_follow::DailyStanding(value.value, target.value);
    if (standing)
      event_follow::BeginDaily(tracker.events, event_follow::DailyKey(event->ConfigId()), start.value.Ticks(),
                               key.value, *standing, now);
  });
}

void TournamentService_ClaimTournamentReward_Hook(auto original, TournamentService* _this,
                                                  ServerManagedReference* event, ServerManagedReference* callbacks)
{
  ObserveTrackerRequest(event);
  original(_this, event, callbacks);
}

void TournamentService_ClaimTournamentsReward_Hook(auto original, TournamentService* _this,
                                                   ServerManagedReference* events, ServerManagedReference* callbacks)
{
  ObserveTrackerRequest(events);
  original(_this, events, callbacks);
}

// Both single and bulk reward success callbacks post this notification. The Claim All
// button itself calls MarkClaimed optimistically, before the request has succeeded.
void TournamentsEventContainer_AddToClaimedRewardEvent_Hook(auto original, TournamentsEventContainer* _this,
                                                            int64_t event_id)
{
  original(_this, event_id);
  auto& tracker = event_tracker_state;
  if (std::this_thread::get_id() != milestone_game_thread || ModSessionSuspended()
      || !Config::Get().ui.show_event_tracker)
    return;
  const auto now = EventClock::now();
  if (const auto* daily = event_follow::ConfirmDaily(tracker.events, event_id, now)) {
    tracker.Seen(daily->id);
    tracker.map.Invalidate();
  } else
    tracker.service_claims.Success(event_id, now);
}

bool InstallDailyGoalTracker()
{
  using Row          = MissionDailyWidget::Class;
  using Container    = TournamentsEventContainer::Class;
  const auto bind    = Row::Method<void()>("SetWidgetData");
  const auto clear   = Row::Method<void()>("ClearWidgetData");
  const auto release = Row::Method<void()>("OnAboutToReleaseContext");
  const auto ready   = Container::Method<void(ServerManagedReference*)>("AddToClaimableTournamentReward");
  const auto claimed = Container::Method<void(int64_t)>("AddToClaimedRewardEvent");
  if (!bind || bind.Info()->klass != Row::Raw() || !clear || clear.Info()->klass != Row::Raw() || !release
      || release.Info()->klass != Row::Raw() || !ready || ready.Info()->klass != Container::Raw() || !claimed
      || claimed.Info()->klass != Container::Raw())
    return false;
  using Service     = TournamentService::Class;
  using Claim       = void(ServerManagedReference*, ServerManagedReference*);
  const auto single = Service::Method<Claim>("ClaimTournamentReward");
  const auto bulk   = Service::Method<Claim>("ClaimTournamentsReward");
  if (!single || single.Info()->klass != Service::Raw() || !bulk || bulk.Info()->klass != Service::Raw())
    return false;
  il2cpp::HookSet hooks("DailyGoalTracker");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(single), TournamentService_ClaimTournamentReward_Hook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(bulk), TournamentService_ClaimTournamentsReward_Hook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(bind), MissionDailyWidget_SetWidgetData_Hook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(clear), MissionDailyWidget_ClearWidgetData_Hook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(release), MissionDailyWidget_OnAboutToReleaseContext_Hook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(ready), TournamentsEventContainer_AddToClaimableTournamentReward_Hook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(claimed), TournamentsEventContainer_AddToClaimedRewardEvent_Hook);
  return hooks.Commit();
}

bool event_cards_ready = false;
bool InstallEventTracker()
{
  // Following requires card refresh and release to be installed so recycled cards can clear their indicators.
  if (!event_cards_ready)
    return false;
  using Container   = TournamentsEventContainer;
  const auto method = Container::Class::Method<void(ServerManagedReference*)>("AddToScoreChanged");
  if (!method || method.Info()->klass != Container::Class::Raw() || !EnsureReloadGuards())
    return false;
  mod_state::PrepareAsync();
  if (const auto state = mod_state::Read()) {
    auto& tracker     = event_tracker_state;
    auto& choices     = tracker.choices;
    choices.ids   = mod_state::ReadEventFollows(*state);
    choices.bulk  = mod_state::ReadEventFollowSources(*state, choices.ids);
    tracker.last_seen = mod_state::ReadEventLastSeen(*state, choices.ids);
    if (tracker.last_seen.Sync(choices.ids, event_follow::Today(), true)) {
      tracker.date_attempts = 2;
      tracker.FlushDates();
    }
  }
  milestone_game_thread = std::this_thread::get_id();
  il2cpp::HookSet hooks("EventTracker");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(method), TournamentsEventContainer_AddToScoreChanged_Hook);
  return hooks.Commit();
}

// Keep score notifications and manual event reads working independently of the batch callback.
bool InstallEventTrackerProgress()
{
  const auto method = EventModel::Class::Method<void(EventModel*)>("MergeVolatileStateFrom");
  if (!method || method.Info()->klass != EventModel::Class::Raw())
    return false;
  il2cpp::HookSet hooks("EventTrackerProgress");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(method), EventModel_MergeVolatileStateFrom_Hook);
  return hooks.Commit();
}

// A missing standings callback must not disable the tracker or local placement.
bool InstallEventTrackerStandings()
{
  const auto method = EventModel::Class::Method<event_leaderboard::MergeRanks>("MergeFrom");
  if (!method || method.Info()->klass != EventModel::Class::Raw())
    return false;
  il2cpp::HookSet hooks("EventTrackerStandings");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(method), EventModel_MergeFrom_Hook);
  return hooks.Commit();
}

// Keep the existing score and popup observers available if this optional transition changes in a new client.
bool InstallEventTrackerClaims()
{
  using Context     = GenericRewardContext;
  const auto method = Context::Class::Method<void(Context::DataStatus)>("set_FetchStatus");
  if (!method || method.Info()->klass != Context::Class::Raw())
    return false;
  il2cpp::HookSet hooks("EventTrackerClaims");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(method), GenericRewardContext_set_FetchStatus_Hook);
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
  event_cards_ready = hooks.Commit();
  if (event_cards_ready)
    event_scores::Subscribe({LogMilestoneScore, [] { return Config::Get().diagnostics.event_milestones; }});
  return event_cards_ready;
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

bool event_scores::Subscribe(game_data::Source<Score>::Listener listener)
{ return milestone_scores.Subscribe(listener); }

bool EventTrackerShortcut()
{
  if (!Shortcut::IsDownWhen(Action::kToggleEventTracker, [](unity::KeyCode) {
        const auto& tracker = event_tracker_state;
        if ((!tracker.hud.Visible() && !tracker.hidden_by_shortcut) || !Config::Get().ui.show_event_tracker
            || !EventTrackerAvailable())
          return false;
        // The foreground context excludes transitions, exclusive dialogs and unknown sections.
        return CurrentUiScaleContext().group == UiScaleGroup::Hud;
      }))
    return false;
  auto& hidden = event_tracker_state.hidden_by_shortcut;
  hidden       = !hidden;
  return true;
}

const Feature kEventMilestones{
    "EventMilestones", &Config::Patches::eventmilestonehooks, InstallEventMilestones,
    nullptr,           InstallRequirement::kOptional,         [] { milestone_rows.clear(); }};
const Feature kEventBucketSummaries{"EventBucketSummaries",
                                    &Config::Patches::eventmilestonehooks,
                                    InstallEventBucketSummaries,
                                    nullptr,
                                    InstallRequirement::kOptional,
                                    [] {
                                      milestone_scores.Reset();
                                      milestone_log.Reset();
                                      milestone_card_texts.clear();
                                    }};
const Feature kEventTracker{"EventTracker",    &Config::Patches::eventmilestonehooks, InstallEventTracker,
                            EventTrackerFrame, InstallRequirement::kOptional,         ResetEventTracker};
const Feature kEventTrackerProgress{"EventTrackerProgress", &Config::Patches::eventmilestonehooks,
                                    InstallEventTrackerProgress};
const Feature kEventTrackerStandings{"EventTrackerStandings", &Config::Patches::eventmilestonehooks,
                                     InstallEventTrackerStandings};
const Feature kEventTrackerClaims{"EventTrackerClaims", &Config::Patches::eventmilestonehooks,
                                  InstallEventTrackerClaims};
const Feature kDailyGoalTracker{"DailyGoalTracker", &Config::Patches::eventmilestonehooks, InstallDailyGoalTracker};

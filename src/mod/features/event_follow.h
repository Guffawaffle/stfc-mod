#pragma once

#include "event_follow_sources.h"
#include "event_leaderboard.h"
#include "event_milestones.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace event_follow
{
// A pass has a participation flag too. It should never be selected just because it is solo.
enum class Track { Milestones, Leaderboard, Pass, PassEvent, Progression, Meta, Objective, Unknown };

inline constexpr float kFollowInset = 4;

// Keep the square at its normal size even when the 58-unit label won't fit.
struct CardFollowLayout {
  float           gap     = 12;
  bool            labeled = true;
  constexpr float Width() const
  { return labeled ? 24 + gap + 58 : 24; }
};

inline constexpr float kFollowWidth = CardFollowLayout{}.Width();

// The leaderboard footer is left aligned. A centered milestone score needs clearance on both sides.
constexpr std::optional<CardFollowLayout> FitCardFollow(float width, float height, float text_width, bool leaderboard)
{
  if (!(height >= 26 && text_width > 0))
    return {};
  const float room = (width - text_width) / (leaderboard ? 1 : 2) - kFollowInset - 2;
  if (room >= kFollowWidth)
    return CardFollowLayout{};
  // Rank cards have a second line for a full control. Milestones have just one strip.
  if (!leaderboard) {
    constexpr CardFollowLayout compact{4}, square{0, false};
    if (room >= compact.Width())
      return compact;
    if (room >= square.Width())
      return square;
  }
  return {};
}

// EventCategories.Values from the client. A failed read must not look like Standard (zero).
inline Track EventTrack(int32_t category)
{
  switch (category) {
    case 5:  // BattlePassSeason
    case 25: // PlcBpSeason
      return Track::Pass;
    case 6:  // BattlePassEvent
    case 26: // PlcBpEvent
      return Track::PassEvent;
    case 20: // MetaEventCategory
      return Track::Meta;
    case 21: // MetaEventObjective
      return Track::Objective;
    case 27: // ProgressionReward
      return Track::Progression;
    default:
      return category < 0 ? Track::Unknown : Track::Milestones;
  }
}

// Only these categories route to the individual tournament details screen.
inline bool DetailsCategory(int32_t category)
{ return category == 0 || EventTrack(category) == Track::PassEvent; }

struct DetailPosition {
  float                  x, y; // Left edge and vertical center, measured from the top left of the canvas.
  static constexpr float width = 170, height = 48;
};

// Leave room for the frequency label on the right. On narrow canvases put the button below the title.
inline std::optional<DetailPosition> PlaceDetail(float width, float height, float left, float center, float title_width)
{
  constexpr float gap = 28, frequency = 320;
  if (!(left >= 0 && left + DetailPosition::width + gap <= width && center >= DetailPosition::height / 2 && center <= 80
        && title_width > 0 && height >= 2 * center + DetailPosition::height + 12))
    return {};
  const float x = left + title_width + gap;
  if (x + DetailPosition::width + gap + frequency <= width)
    return DetailPosition{x, center};
  return DetailPosition{left, 2 * center + 12 + DetailPosition::height / 2};
}

// A tab can already be selected while the previous carousel is still bound.
// Standalone objectives are never picks. Only their parent can supply its unlocked categories.
constexpr bool MatchesEventTab(Track track, bool boldly_go)
{ return track != Track::Objective && (track == Track::Meta) == boldly_go; }

// Season Passes mixes ordinary milestones and pass tasks with the reward tracks themselves.
inline bool SeasonTask(Track track)
{ return track == Track::Milestones || track == Track::PassEvent; }

inline std::string_view TrackLabel(Track track, bool solo)
{
  switch (track) {
    case Track::Pass:
      return "PASS";
    case Track::PassEvent:
      return "BP";
    case Track::Meta:
      return "META";
    case Track::Objective:
      return "GOAL";
    case Track::Progression:
      return "TRACK";
    case Track::Leaderboard:
      return solo ? "SLB" : "ALB";
    case Track::Milestones:
      return solo ? "SMS" : "AMS";
    default:
      return "—";
  }
}

// Only expose goals from an unlocked day of their own Boldly Go event.
constexpr bool AvailableObjective(uint32_t day, int32_t unlocked)
{ return day > 0 && unlocked > 0 && day <= static_cast<uint32_t>(unlocked); }

inline std::string_view DisplayTitle(std::string_view title, std::string_view type)
{
  if (type != "SMS" && type != "AMS" && !event_leaderboard::IsBoard(type))
    return title;
  if (title.size() > type.size() + 3 && title.ends_with(type)
      && title.substr(0, title.size() - type.size()).ends_with(" - "))
    title.remove_suffix(type.size() + 3);
  return title;
}

// Reaching the score target and receiving the last reward are separate game observations.
enum class FinalReward { Pending, Unknown, Ready, Claimed };

inline FinalReward ResolveFinalReward(std::optional<bool> ready, std::optional<bool> claimed)
{
  if (ready == true)
    return claimed == true ? FinalReward::Unknown : FinalReward::Ready;
  return claimed == true ? FinalReward::Claimed : FinalReward::Unknown;
}

using Clock = std::chrono::steady_clock;
// Keep the native sample with the live round for diagnostics. The HUD uses steady deadlines.
struct ScheduleReading {
  int64_t server_ticks = 0, expire_ticks = -1;
};

struct Deadlines {
  std::optional<Clock::time_point> scoring, expiry;
  ScheduleReading                  reading{};

  // Schedule expiry bounds the lifetime of a Ready row. The game can stop accepting claims earlier.
  std::optional<Clock::time_point> VisibleUntil(FinalReward reward) const
  { return reward == FinalReward::Ready && expiry ? expiry : scoring; }
};

struct MapRow {
  std::string                      title, progress;
  int64_t                          end     = 0; // Native deadline, so equal times stay tied across separate card reads.
  FinalReward                      reward  = FinalReward::Pending;
  std::string_view                 type    = "—"; // TrackLabel literals only.
  int32_t                          reached = 0, total = 0;
  int64_t                          points_to_next = 0;
  std::optional<Clock::time_point> scoring_deadline{}, schedule_expiry{};
  int64_t                          details_id = 0; // Signed native EventId for this row's shortcuts. Never persisted.
  int64_t                          milestone_span = 0;
  event_milestones::Spans          milestone_spans{};
  std::optional<event_leaderboard::Placement> placement{};
  bool                             operator==(const MapRow&) const = default;
};

inline MapRow MakeRow(std::string title, std::string_view type, std::string progress, int64_t end, FinalReward reward,
                      event_milestones::Standing standing, Deadlines deadlines, int64_t details_id = 0)
{
  return {std::move(title),
          std::move(progress),
          end,
          reward,
          type,
          standing.reached,
          standing.total,
          standing.points_to_next,
          deadlines.scoring,
          deadlines.expiry,
          details_id,
          standing.milestone_span,
          standing.milestone_spans};
}

enum class TimerKind { None, Scoring, Reset };

struct Countdown {
  TimerKind kind                               = TimerKind::None;
  int64_t   seconds                            = 0;
  bool      operator==(const Countdown&) const = default;
};

inline int64_t SecondsUntil(std::optional<Clock::time_point> deadline, Clock::time_point now)
{
  if (!deadline || *deadline <= now)
    return 0;
  return std::chrono::ceil<std::chrono::seconds>(*deadline - now).count();
}

// Keep Ready visible after scoring without presenting the schedule expiry as a claim deadline.
inline Countdown CountdownFor(const MapRow& row, Clock::time_point now)
{
  const bool reset = row.type == "DAILY" || row.type == "AT";
  if (const auto scoring = SecondsUntil(row.scoring_deadline, now))
    return {reset ? TimerKind::Reset : TimerKind::Scoring, scoring};
  return {};
}

inline std::string FormatRemaining(int64_t seconds)
{
  if (seconds <= 0)
    return {};
  if (seconds >= 86400)
    return std::format("{}d {:02}h", seconds / 86400, seconds / 3600 % 24);
  if (seconds >= 3600)
    return std::format("{}h {:02}m", seconds / 3600, seconds / 60 % 60);
  if (seconds >= 60)
    return std::format("{}m {:02}s", seconds / 60, seconds % 60);
  return std::format("{}s", seconds);
}

inline std::string CountdownText(Countdown timer, bool detailed)
{
  auto text = FormatRemaining(timer.seconds);
  if (detailed && !text.empty())
    text.insert(0, timer.kind == TimerKind::Reset ? "Resets in " : "Ends in ");
  return text;
}

struct Round {
  std::string            id;
  int64_t                start;
  Clock::time_point      expires;
  MapRow                 row;
  std::optional<int64_t> daily_event{}; // Signed notification key, never the saved choice or the round identity.
  bool                   daily_requested = false;
  ScheduleReading        reading{};
  bool                   retry_progress = false;

  // A group can still hold the snapshot from before a direct score update. This
  // comparison is only for group reads. Authoritative corrections may go down.
  bool BehindInGroup(const event_milestones::Standing& incoming) const
  {
    return incoming.reached < row.reached
           || (incoming.reached == row.reached && incoming.points_to_next > row.points_to_next);
  }

  // Rank and leader can move at a fixed score. Only a direct complete
  // read can replace an existing placement in that case.
  bool KeepPlacement(const event_leaderboard::Placement& incoming, bool snapshot) const
  {
    if (!row.placement)
      return false;
    if (!incoming.position || !incoming.score)
      return retry_progress || row.placement->position || row.placement->score;
    return snapshot && row.placement->score
           && (*incoming.score < *row.placement->score
               || (*incoming.score == *row.placement->score && row.placement->position));
  }

  // Once known, a round's signed ID must survive refreshes after scoring ends.
  bool ConflictsWith(int64_t observed_start, int64_t observed_id) const
  { return start == observed_start && row.details_id && row.details_id != observed_id; }

  // Scores from other players can change without a local score notification.
  bool WatchesOtherScores(Clock::time_point now) const
  {
    return (row.type == "AMS" || event_leaderboard::IsBoard(row.type)) && row.details_id && row.scoring_deadline
           && *row.scoring_deadline > now && expires > now && row.reward != FinalReward::Claimed;
  }

  // Keep the round until schedule expiry for late scores without displaying unfinished rows past scoring.
  bool Expired(Clock::time_point now) const
  { return expires <= now && (!row.schedule_expiry || *row.schedule_expiry <= now); }
};

inline constexpr int32_t kAllianceTaskCategory = 19; // EventCategories.AllianceGameTask

// The section and its controller can be reused for a different event, even with the same ConfigId.
struct DetailRound {
  std::string id;
  int64_t     start, end, native_id;

  bool operator==(const DetailRound&) const = default;

  bool Current(int64_t selected, int64_t now, std::span<const Round> rounds) const
  {
    if (!native_id || (selected && native_id != selected) || start <= 0 || now < start || now >= end)
      return false;
    const auto prior = std::ranges::find(rounds, id, &Round::id);
    return prior == rounds.end() || prior->start < start
           || (prior->start == start && prior->row.end == end && !prior->ConflictsWith(start, native_id));
  }
};

// Daily goals use a separate key. Chest tracks and automatic Alliance Tasks do not have saved picks.
inline bool ActiveMilestoneSighting(int32_t category, int64_t start, int64_t end, int64_t now)
{
  return category >= 0 && category != 1 && category != 2 && category != kAllianceTaskCategory && start > 0
         && start <= now && now < end;
}

// A score can arrive after startup stopped looking. Only validate an unbound model if it can
// advance a saved pick. A delayed notification from an older round must never do that.
inline bool NeedsUnboundSighting(const LastSeen& seen, std::span<const Round> rounds, const std::string& id,
                                 int64_t start, Day today)
{
  const auto date = seen.dates.find(id);
  return date != seen.dates.end() && date->second.Due(today)
         && std::ranges::none_of(rounds, [&](const Round& r) { return r.id == id && r.start > start; });
}

// Correlate diagnostic lines without printing event IDs. Never use this token to match live rounds.
inline uint64_t LogToken(const std::string& id, int64_t start)
{ return std::hash<std::string>{}(id) ^ static_cast<uint64_t>(start); }

// Diagnostics only. Compare native deadlines, never the continuously changing seconds left.
// Wake at scoring end even when there is no new score or schedule notification.
struct TimerLog {
  struct Sample {
    int64_t     end, expiry;
    int32_t     reached, total;
    FinalReward reward;
    TimerKind   selected;
    bool        retained;
    bool        operator==(const Sample&) const = default;
  };

  std::unordered_map<uint64_t, Sample> last;
  Clock::time_point                    next{};

  void Invalidate()
  { next = Clock::time_point::min(); }

  void Reset()
  {
    if (!last.empty())
      last.clear();
    Invalidate();
  }

  void Update(std::span<const Round> rounds, Clock::time_point now, auto report)
  {
    if (now < next)
      return;
    next = Clock::time_point::max();
    std::unordered_map<uint64_t, Sample> current;
    for (const auto& round : rounds) {
      const auto& row = round.row;
      if (!round.reading.server_ticks)
        continue; // Only milestone schedules have a native reading. Daily and AT use task resets.
      const auto token    = LogToken(round.id, round.start);
      const auto selected = CountdownFor(row, now).kind;
      if (selected == TimerKind::Scoring)
        next = std::min(next, *row.scoring_deadline);
      const Sample sample{row.end,
                          round.reading.expire_ticks,
                          row.reached,
                          row.total,
                          row.reward,
                          selected,
                          round.reading.expire_ticks < 0 && row.schedule_expiry.has_value()};
      current.emplace(token, sample);
      const auto old = last.find(token);
      if (old == last.end() || old->second != sample)
        report(token, sample, round);
    }
    last.swap(current);
  }
};

// Alliance Tournament tasks report whole units directly. Neither the task description nor the points
// award determines the fraction (e.g. three trials can be worth 75 units).
inline std::optional<event_milestones::Standing> TaskStanding(double value, double target)
{
  if (!(value >= 0 && value <= target && target > 0 && target < 0x1p31) || std::floor(value) != value
      || std::floor(target) != target)
    return {};
  const auto current = static_cast<int32_t>(value);
  const auto maximum = static_cast<int32_t>(target);
  return event_milestones::Standing{current, maximum, maximum - current};
}

// Daily Goals can award partial points for a single action. Display earned whole points without
// rounding up to the goal or relaxing validation of the target and the original score.
inline std::optional<event_milestones::Standing> DailyStanding(double value, double target)
{
  if (!(value >= 0 && value <= target))
    return {};
  return TaskStanding(std::floor(value), target);
}

inline std::string DailyKey(std::string_view config)
{ return config.empty() ? std::string{} : std::string("daily:").append(config); }

// The game can mark bulk selections locally before success. Don't hide a known Ready
// objective on that speculative update. Only a successful claim notification confirms it.
inline FinalReward DailyReward(bool reached, bool claimable, bool collected, FinalReward prior)
{
  if (prior == FinalReward::Claimed)
    return prior;
  if (reached && claimable)
    return FinalReward::Ready;
  if (prior == FinalReward::Ready)
    return prior;
  if (reached && collected)
    return FinalReward::Claimed;
  return reached ? FinalReward::Unknown : FinalReward::Pending;
}

inline void BeginDaily(std::span<Round> events, const std::string& id, int64_t start, int64_t event_id,
                       event_milestones::Standing requested, Clock::time_point now)
{
  if (requested.total <= 0 || requested.reached != requested.total)
    return;
  for (auto& round : events) {
    if (round.daily_event == event_id && round.id == id && round.start == start && !round.Expired(now)
        && round.row.total == requested.total && round.row.reward != FinalReward::Claimed)
      round.daily_requested = true;
  }
}

inline Round* ConfirmDaily(std::span<Round> events, int64_t event_id, Clock::time_point now)
{
  Round* match = nullptr;
  for (auto& round : events) {
    if (round.daily_event != event_id || round.Expired(now))
      continue;
    if (match)
      return nullptr;
    match = &round;
  }
  if (!match || !match->daily_requested)
    return nullptr;
  // The request verified the final fraction. A late score or missing clock can leave
  // the cached row one update behind when the success notification arrives.
  match->row.reached        = match->row.total;
  match->row.points_to_next = 0;
  match->row.milestone_span = 0;
  match->daily_requested    = false;
  match->row.reward         = FinalReward::Claimed;
  return match;
}

// A claim can finish after the next score or even the next round. Only a final reward in the
// original request can complete a follow. The saved selection is independent of this occurrence.
struct FinalClaim {
  std::string id;
  int64_t     start;
  int32_t     total;
  int64_t     details_id;

  static bool AtFinal(const event_milestones::Standing& standing, int32_t expected)
  { return expected > 0 && standing.total == expected && standing.reached == expected; }

  static std::optional<FinalClaim> Capture(const Round& round, const event_milestones::Standing& requested)
  {
    if (round.row.reward != FinalReward::Ready || !AtFinal(requested, round.row.total))
      return {};
    return FinalClaim{round.id, round.start, requested.total, round.row.details_id};
  }

  bool Matches(const Round& round, Clock::time_point now) const
  {
    return round.id == id && round.start == start && round.row.total == total && round.row.reward == FinalReward::Ready
           && round.row.details_id == details_id && !round.Expired(now);
  }

  bool Confirm(Round& round, Clock::time_point now) const
  {
    if (!Matches(round, now))
      return false;
    round.row.reward = FinalReward::Claimed;
    round.expires    = round.row.scoring_deadline.value_or(now);
    return true;
  }
};

struct Observation {
  event_milestones::Standing standing;
  FinalReward                reward;
  Deadlines                  deadlines;

  // Recomputing the steady deadlines alone is not a progress change.
  bool ChangesProgress(const MapRow& row) const
  {
    return reward != row.reward || standing.reached != row.reached || standing.total != row.total
           || standing.points_to_next != row.points_to_next || standing.milestone_span != row.milestone_span
           || standing.milestone_spans != row.milestone_spans;
  }

  // A card can report collection after scoring ends. Only the first confirmation of a live
  // Ready round counts as a sighting. Replaying an old Claimed card must not renew the pick.
  bool Retire(Round& round, int64_t end, Clock::time_point now) const
  {
    const bool collected       = round.row.reward == FinalReward::Ready && reward == FinalReward::Claimed
                                 && round.row.end == end && round.expires > now && deadlines.expiry > now;
    round.expires              = now;
    round.reading              = deadlines.reading;
    round.row.end              = end;
    round.row.scoring_deadline = deadlines.scoring;
    round.row.schedule_expiry  = deadlines.expiry;
    round.row.reward           = reward;
    round.row.reached          = standing.reached;
    round.row.total            = standing.total;
    round.row.points_to_next   = standing.points_to_next;
    round.row.milestone_span   = standing.milestone_span;
    round.row.milestone_spans  = standing.milestone_spans;
    return collected;
  }

  // Both card and drawer reads can be older than a score or claim notification for the same round.
  void Reconcile(const Round& previous, int64_t start, int64_t end, Clock::time_point now, bool expiry_unavailable,
                 bool snapshot = false)
  {
    if (previous.start != start || previous.Expired(now))
      return;
    const auto& row = previous.row;
    if (expiry_unavailable && row.end == end && row.schedule_expiry && *row.schedule_expiry > now)
      deadlines.expiry = row.schedule_expiry;
    if ((snapshot && row.end == end && previous.BehindInGroup(standing)) || row.reward == FinalReward::Claimed
        || (row.reward == FinalReward::Ready && (reward == FinalReward::Unknown || reward == FinalReward::Pending))) {
      reward   = row.reward;
      standing = {row.reached, row.total, row.points_to_next, row.milestone_span, row.milestone_spans};
    }
  }
};

struct MapFilter {
  bool    soonest_first;
  int32_t days;
  bool    hide_completed;
  bool    grouped                            = false;
  bool    operator==(const MapFilter&) const = default;
};

enum class RowAction { None, Scoring, Open };

inline RowAction RowShortcut(bool primary, bool alt, bool other)
{
  if (other || primary == alt)
    return RowAction::None;
  return alt ? RowAction::Open : RowAction::Scoring;
}

// Unity can deliver the Toggle on the release frame or one frame later. Keep the
// original gesture for that second read, even if the player released the modifier.
struct RowGesture {
  RowAction active  = RowAction::None;
  bool      pending = false;

  RowAction Read(RowAction held, bool up)
  {
    const auto previous = active;
    const bool delayed  = pending;
    pending             = up && held != RowAction::None && held == previous;
    active              = held;
    return delayed || pending ? previous : RowAction::None;
  }
};

// Sorting, filtering and paging can all move a title. Carry the round with the displayed row.
struct HudRow : MapRow {
  std::string id;
  int64_t     start = 0;
  int64_t          group_end = 0;
  std::string_view group_type{};

  bool operator==(const HudRow&) const = default;

  // The HUD owns this copy. Keep the native type and event identity for click routing and bulk selection.
  void Group(int64_t deadline, Clock::time_point now)
  {
    group_end                         = scoring_deadline && *scoring_deadline > now ? deadline : 0;
    group_type                        = type;
    constexpr std::string_view prefix = "Ticketed Event: ";
    if (type == "SMS" && title.starts_with(prefix)
        && title.find_first_not_of(" \t", prefix.size()) != std::string::npos) {
      group_type = "TICKET";
      title.erase(0, prefix.size());
    }
  }

  auto GroupOrder() const
  {
    // A native deadline is shared across observations. Two rounded countdowns can look identical for an hour.
    const auto rank = group_type == "BP"                       ? 0
                      : group_type == "PASS"                   ? 1
                      : group_type == "SMS"                    ? 2
                      : group_type == "AMS"                    ? 3
                      : event_leaderboard::IsBoard(group_type) ? 4
                      : group_type == "TICKET"                 ? 5
                                                               : 6;
    return std::tuple{group_end == 0, group_end, rank, group_type};
  }

  bool HasEvent() const
  {
    // A GOAL is a category under a parent event. Resolve its parent separately on click.
    return start > 0 && end > start && !id.empty() && !id.starts_with("daily:") && type != "DAILY"
           && !id.starts_with("meta:") && type != "GOAL";
  }

  bool IsDaily() const
  { return start > 0 && end > start && type == "DAILY" && id.starts_with("daily:") && id.size() > 6; }

  // Match the progress rules used to build this row, including fractional Daily Goal scores.
  std::optional<event_milestones::Standing> TaskTooltipStanding(double value, double maximum) const
  {
    const auto standing = IsDaily() ? DailyStanding(value, maximum) : TaskStanding(value, maximum);
    if (!standing || standing->total != total)
      return {};
    return standing;
  }

  bool SameEvent(const HudRow& other) const
  {
    return start == other.start && end == other.end && id == other.id && type == other.type
           && details_id == other.details_id && (type != "AT" || scoring_deadline == other.scoring_deadline);
  }

  bool Supports(RowAction action, Clock::time_point now) const
  {
    if (type == "META" || type == "GOAL") {
      const bool key = type == "META" ? HasEvent() : start > 0 && end > start && id.starts_with("meta:");
      return key && action != RowAction::None && scoring_deadline && *scoring_deadline > now;
    }
    if (IsDaily())
      return action != RowAction::None && details_id != 0 && scoring_deadline && *scoring_deadline > now;
    if (!HasEvent())
      return false;
    // The task can be active before the board supplies its refresh timer.
    if (type == "AT")
      return action != RowAction::None && details_id != 0 && details_id != -1
             && (!scoring_deadline || *scoring_deadline > now);
    if (action == RowAction::Open)
      return details_id != 0 && (type == "SMS" || type == "AMS" || type == "BP" || event_leaderboard::IsBoard(type))
             && scoring_deadline && *scoring_deadline > now;
    return action == RowAction::Scoring;
  }
};

// A label spans consecutive rows of one type, even across a clock. Timers follow deadlines
// independently. Every page repeats its opening label and closes its last timed group.
struct GroupLine {
  bool first, last, divider, timer;
  bool operator==(const GroupLine&) const = default;
};

inline GroupLine GroupAt(std::span<const HudRow> page, size_t index, bool cards = false)
{
  const auto& row   = page[index];
  const bool  above = index && page[index - 1].group_end == row.group_end;
  const bool  below = index + 1 < page.size() && page[index + 1].group_end == row.group_end;
  const bool  first = !index || page[index - 1].group_type != row.group_type;
  const bool  last  = index + 1 == page.size() || page[index + 1].group_type != row.group_type;
  // A card has its own heading, even when the preceding deadline ends with the same type.
  return {first || (cards && !above), last || (cards && !below), above, !below && row.group_end > 0};
}

// AllianceGamesSectionContext.CreateTaskRefreshTimer counts whole cycles from the parent tournament start.
// Work in server DateTime ticks. Stop at the actual scoring end if the last cycle is shorter.
inline std::optional<int64_t> AllianceDeadline(int64_t start, int64_t hours, int64_t now, int64_t end)
{
  constexpr int64_t ticks_per_hour = 36'000'000'000;
  if (start <= 0 || now < start || now >= end || hours <= 0
      || hours > std::numeric_limits<int64_t>::max() / ticks_per_hour)
    return {};
  const auto period = hours * ticks_per_hour;
  return now + std::min(period - (now - start) % period, end - now);
}

// The game owns this single slot. Never add the task ID to Choices, even for the first HUD row.
struct AllianceTask {
  int64_t event_id;
  Round   round;
  std::optional<int64_t> deadline{}; // Keep row.end intact for score notifications and scoring tooltips.

  bool Matches(const HudRow& row, int64_t ticks) const
  {
    return row.type == "AT" && event_id == row.details_id && round.id == row.id && round.start == row.start
           && round.row.end == row.end && round.row.total == row.total && ticks >= row.start && ticks < row.end
           && (!deadline || ticks < *deadline);
  }

  bool UpdateScore(int64_t key, std::string_view config, int64_t start, int64_t end, event_milestones::Standing score)
  {
    auto& row = round.row;
    if (key != event_id || config != round.id || start != round.start || end != row.end || score.total != row.total
        || score.reached <= row.reached)
      return false;
    row.reached        = score.reached;
    row.points_to_next = score.points_to_next;
    return true;
  }
};

// Build a display copy only when the inputs change or a round enters the time window.
// The drawer and card checkboxes always operate on the full set of follows.
struct MapView {
  // A standings response supersedes the passive gap until the event changes or ends.
  struct Comparison {
    int64_t                     start, end, details_id;
    event_leaderboard::Placement placement;
    event_leaderboard::Gaps      gaps;
    Clock::time_point           until;

    bool SameRound(int64_t first, int64_t last, int64_t native_id) const
    { return start == first && end == last && details_id == native_id; }

    bool Matches(int64_t first, int64_t last, int64_t native_id,
                 const std::optional<event_leaderboard::Placement>& local, Clock::time_point now) const
    { return until > now && SameRound(first, last, native_id) && placement == local; }
  };
  std::unordered_map<std::string, Comparison> comparisons;
  std::vector<HudRow>         rows;
  size_t                      timed_groups = 0;
  std::optional<AllianceTask> alliance;
  MapFilter                   filter{};
  Clock::time_point           next_change{};

  void Invalidate()
  { next_change = Clock::time_point::min(); }

  // Saved IDs recur. A delayed notification for a previous round must not evict this one.
  void ForgetComparison(const std::string& id, int64_t start, int64_t end, int64_t details_id)
  {
    const auto it = comparisons.find(id);
    if (it != comparisons.end() && it->second.SameRound(start, end, details_id)) {
      comparisons.erase(it);
      Invalidate();
    }
  }

  // A leaderboard opened without following has no HUD row to evict its sample. Retire those
  // samples on the next native score or standings update, without scanning on frame ticks.
  void ExpireComparisons(Clock::time_point now)
  {
    std::erase_if(comparisons, [now](const auto& entry) { return entry.second.until <= now; });
  }

  void ObserveStandings(const std::string& id, int64_t start, int64_t end, int64_t details_id,
                        event_leaderboard::Placement placement, event_leaderboard::Gaps gaps, Clock::time_point now,
                        Clock::time_point expires)
  {
    ExpireComparisons(now);
    if (!details_id || expires <= now)
      return;
    if (!gaps.leader)
      return ForgetComparison(id, start, end, details_id);
    const auto it = comparisons.find(id);
    if (it != comparisons.end() && it->second.start >= start && !it->second.SameRound(start, end, details_id))
      return;
    comparisons.insert_or_assign(id, Comparison{start, end, details_id, placement, gaps, expires});
    Invalidate();
  }

  void ClearAllianceTask()
  {
    if (alliance) {
      alliance.reset();
      Invalidate();
    }
  }

  // The drawer and diagnostics must see the same verified override as the HUD without evicting it.
  event_leaderboard::Placement DisplayPlacement(const std::string& id, int64_t start, int64_t end, int64_t details_id,
                                                event_leaderboard::Placement local, Clock::time_point now) const
  {
    const auto it = comparisons.find(id);
    if (it != comparisons.end() && it->second.Matches(start, end, details_id, local, now))
      local.gap = it->second.gaps.leader;
    return local;
  }

  const Comparison* ComparisonFor(const Round& event, Clock::time_point now)
  {
    const auto it = comparisons.find(event.id);
    if (it == comparisons.end())
      return nullptr;
    if (it->second.Matches(event.start, event.row.end, event.row.details_id, event.row.placement, now))
      return &it->second;
    if (it->second.start <= event.start)
      comparisons.erase(it);
    return nullptr;
  }

  void Update(std::span<const Round> events, MapFilter options, Clock::time_point now)
  {
    if (options == filter && now < next_change)
      return;
    filter      = options;
    next_change = Clock::time_point::max();
    rows.clear();
    timed_groups      = 0;
    const auto append = [&](const Round& event, int64_t details_id) {
      // Discard an outdated comparison even for a row outside the time filter.
      const auto* comparison = comparisons.empty() ? nullptr : ComparisonFor(event, now);
      if (event.expires <= now || (filter.hide_completed && event.row.reward == FinalReward::Claimed))
        return;
      if (filter.days > 0 && event.row.reward != FinalReward::Ready
          && !(event.row.type == "AT" && !event.row.scoring_deadline)) {
        const auto show_at = event.expires - std::chrono::days(filter.days);
        if (now < show_at) {
          next_change = std::min(next_change, show_at);
          return;
        }
      }
      next_change = std::min(next_change, event.expires);
      rows.push_back({event.row, event.id, event.start});
      rows.back().details_id = details_id;
      if (comparison) {
        auto& place          = *rows.back().placement;
        place.gap            = comparison->gaps.leader;
        rows.back().progress = event_leaderboard::Progress(place);
        next_change          = std::min(next_change, comparison->until);
      }
      if (filter.grouped) {
        const auto deadline = event.row.type == "AT" && alliance ? alliance->deadline.value_or(0) : event.row.end;
        rows.back().Group(deadline, now);
        // An unclaimed row can outlive scoring. Move it out of its countdown group without waiting for a score.
        if (rows.back().group_end)
          next_change = std::min(next_change, *event.row.scoring_deadline);
      }
    };
    for (const auto& event : events) {
      if (alliance && alliance->round.expires > now && event.id == alliance->round.id
          && event.start == alliance->round.start)
        continue;
      append(event, event.daily_event.value_or(event.row.details_id));
    }
    if (alliance)
      append(alliance->round, alliance->event_id);
    if (filter.grouped) {
      std::stable_sort(rows.begin(), rows.end(),
                       [](const auto& a, const auto& b) { return a.GroupOrder() < b.GroupOrder(); });
      int64_t previous = 0;
      for (const auto& row : rows) {
        if (row.group_end && row.group_end != previous)
          ++timed_groups;
        previous = row.group_end;
      }
    } else if (filter.soonest_first) {
      const auto deadline = [&](const HudRow& row) {
        return row.type == "AT" && alliance ? alliance->deadline.value_or(std::numeric_limits<int64_t>::max())
                                            : row.end;
      };
      std::stable_sort(rows.begin(), rows.end(),
                       [&](const auto& a, const auto& b) { return deadline(a) < deadline(b); });
    }
  }
};

// A preview owns values only. Never keep a borrowed card, event, or carousel list between frames.
struct Item {
  std::string                           id;
  int64_t                               start;
  bool                                  solo, complete;
  std::string                           title, progress;
  std::chrono::steady_clock::time_point expires;
  Track                                 track  = Track::Milestones;
  int64_t                               end    = 0;
  FinalReward                           reward = FinalReward::Pending;
  event_milestones::Standing            standing{};
  Deadlines                             deadlines{};
  bool                                  remove_only = false;
  int64_t                               details_id  = 0;
  std::optional<event_leaderboard::Placement> placement{};

  std::string_view Label() const
  { return placement ? event_leaderboard::Tag(placement->kind) : TrackLabel(track, solo); }

  // Use the same verified gap as the HUD without changing the underlying passive sample.
  void DescribeLeaderboard(const MapView& map, Clock::time_point now)
  {
    if (!placement)
      return;
    const auto display = map.DisplayPlacement(id, start, end, details_id, *placement, now);
    progress           = event_leaderboard::Progress(display);
    if (display.position && *display.position > 0)
      progress = "#" + std::to_string(*display.position) + "  " + progress;
  }

  MapRow Row() const
  {
    auto result = MakeRow(std::string(DisplayTitle(title, Label())), Label(), progress, end, reward, standing,
                          deadlines, details_id);
    if (placement) {
      result.placement = placement;
      result.progress  = event_leaderboard::Progress(*placement);
    }
    return result;
  }

  bool SameRound(const Item& other) const
  {
    return id == other.id && start == other.start && solo == other.solo && track == other.track
           && details_id == other.details_id
           && (track != Track::Objective || (end == other.end && standing.total == other.standing.total))
           && (track != Track::Leaderboard || (end == other.end && Label() == other.Label()));
  }

  bool ReplacesReadyRound(const Item& older) const
  { return older.reward == FinalReward::Ready && older.start > 0 && older.end > older.start && start >= older.end; }
};

inline std::string_view MenuTitle(const Item& item)
{ return DisplayTitle(item.title, item.Label()); }

enum class Action { None, Close, Solo, Alliance, All, ClearBulk, AskClear, Cancel, Clear, Toggle };
struct Click {
  Action action = Action::None;
  size_t index  = 0;
};

struct Choices {
  std::vector<std::string> ids;
  Sources                  bulk;

  bool Selected(const std::string& id) const
  { return std::find(ids.begin(), ids.end(), id) != ids.end(); }

  Source Origin(const std::string& id) const
  {
    const auto it = bulk.find(id);
    return it == bulk.end() ? Source::Manual : it->second;
  }

  // A card click and a drawer click have identical ownership. Unchecking also drops any bulk tag.
  void SetManual(const std::string& id, bool on)
  {
    bulk.erase(id);
    if (!on)
      std::erase(ids, id);
    else if (!Selected(id))
      ids.push_back(id);
  }
};

struct Preview {
  std::vector<Item> items;
  size_t            unavailable = 0;

  void Include(Item item)
  {
    auto other = std::find_if(items.begin(), items.end(), [&](const auto& x) { return x.id == item.id; });
    if (other == items.end())
      items.push_back(std::move(item));
    // A previous round can remain claimable after its replacement starts. Show the new round in either order.
    else if (item.ReplacesReadyRound(*other))
      *other = std::move(item);
    else if (other->ReplacesReadyRound(item))
      return;
    // During scoring, a collected round stays in the drawer. A stale copy must not discard that confirmation.
    else if (other->SameRound(item) && other->end == item.end && other->reward != item.reward
             && (other->reward == FinalReward::Claimed || item.reward == FinalReward::Claimed)) {
      if (item.reward == FinalReward::Claimed)
        *other = std::move(item);
    } else if (!other->SameRound(item) || other->complete != item.complete || other->title != item.title
               || other->progress != item.progress || other->end != item.end || other->reward != item.reward
               || other->placement != item.placement)
      other->start = 0; // Conflicting observations of the same persistent key. Suppress both.
    else {
      // Identical progress text can hide conflicting tier costs. Keep the fill only if its own span is known.
      if (other->standing.milestone_span != item.standing.milestone_span)
        other->standing.milestone_span = 0;
      if (other->standing.milestone_spans != item.standing.milestone_spans)
        other->standing.milestone_spans = {};
    }
  }

  void Finish()
  {
    unavailable += std::erase_if(items, [](const auto& x) { return !x.start; });
  }

  // A claim window can outlive scoring. Keep active completed tasks available for the next round.
  void PruneUnselected(const Choices& saved)
  {
    std::erase_if(items, [&](const auto& item) { return item.remove_only && !saved.Selected(item.id); });
  }

  struct Changes {
    std::vector<std::string> add, remove;
    Source                   source = Source::Manual;

    bool Empty() const
    { return add.empty() && remove.empty(); }
  };

  Changes Plan(Action action, const Choices& saved) const
  {
    Changes result;
    if (action == Action::Clear) {
      result.remove = saved.ids;
      return result;
    }
    if (action == Action::ClearBulk) {
      for (const auto& id : saved.ids)
        if (saved.Origin(id) != Source::Manual)
          result.remove.push_back(id);
      return result;
    }
    if (action != Action::Solo && action != Action::Alliance && action != Action::All)
      return result;
    result.source = action == Action::Solo ? Source::Sms : action == Action::Alliance ? Source::Ams : Source::All;
    for (const auto& item : items) {
      const bool matches =
          action == Action::All || (item.track == Track::Milestones && item.solo == (action == Action::Solo));
      // Completed tasks can be picked by hand for next time. Bulk buttons only add unfinished tasks.
      if (matches && !item.complete && !saved.Selected(item.id))
        result.add.push_back(item.id);
    }
    return result;
  }
};

// A collapsed drawer can retry a failed list read on a new card bind, never on a frame timer.
struct Restore {
  enum class State { Waiting, Pending, Ready };
  State state = State::Waiting;

  void Bind(const Choices& saved)
  {
    if (state == State::Waiting && !saved.ids.empty())
      state = State::Pending;
  }
  bool Pending() const
  { return state == State::Pending; }
  void Observe(const Preview* list)
  { state = list && !list->unavailable && !list->items.empty() ? State::Ready : State::Waiting; }
};

// A click applies to the displayed rounds only. A changing list or a full store never causes a partial bulk edit.
inline bool Apply(const Preview& shown, const Preview& live, Click click, size_t limit, Choices& choices)
{
  if (click.action == Action::Toggle) {
    if (click.index >= shown.items.size())
      return false;
    const auto& item = shown.items[click.index];
    auto match = std::find_if(live.items.begin(), live.items.end(), [&](const auto& x) { return x.SameRound(item); });
    if (match == live.items.end())
      return false;
    const bool on = !choices.Selected(item.id);
    if (on && (match->remove_only || match->complete != item.complete || choices.ids.size() >= limit))
      return false;
    choices.SetManual(item.id, on);
    return true;
  }
  if (!std::equal(shown.items.begin(), shown.items.end(), live.items.begin(), live.items.end(),
                  [](const auto& a, const auto& b) { return a.SameRound(b) && a.complete == b.complete; }))
    return false;
  const auto plan = shown.Plan(click.action, choices);
  if (plan.Empty() || choices.ids.size() - plan.remove.size() + plan.add.size() > limit)
    return false;
  for (const auto& id : plan.remove)
    choices.SetManual(id, false);
  for (const auto& id : plan.add) {
    choices.ids.push_back(id);
    choices.bulk[id] = plan.source;
  }
  return true;
}
} // namespace event_follow

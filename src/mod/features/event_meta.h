#pragma once

#include "event_follow.h"

#include <algorithm>
#include <charconv>
#include <compare>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace event_meta
{
// Config IDs persist across rounds. Keep both tab coordinates, even when two days have the same label.
struct Section {
  uint32_t day, number;
  auto     operator<=>(const Section&) const = default;

  std::string Key(const std::string& parent) const
  { return std::format("meta:{}:{}:{}", day, number, parent); }
};

struct Pick {
  Section     section;
  std::string parent;
};

inline std::optional<Pick> Parse(std::string_view id)
{
  if (!id.starts_with("meta:"))
    return {};
  id.remove_prefix(5);
  Section section{};
  for (auto* value : {&section.day, &section.number}) {
    const auto end = id.find(':');
    if (end == std::string_view::npos || !end || id.front() == '0')
      return {};
    const auto result = std::from_chars(id.data(), id.data() + end, *value);
    if (result.ec != std::errc{} || result.ptr != id.data() + end || !std::in_range<int32_t>(*value))
      return {};
    id.remove_prefix(end + 1);
  }
  if (id.empty())
    return {};
  return Pick{section, std::string(id)};
}

// Day changes replace the section tabs. Ask for each change once, then wait for the
// objective list to confirm it. Never keep forcing a tab after the player has navigated away.
struct TabNavigation {
  enum class Step { Day, Section, Wait, Done, Cancel };
  Section wanted;
  bool    sent_day = false, sent_section = false;

  Step Next(Section visible, bool confirmed) const
  {
    if (visible.day != wanted.day)
      return sent_section ? Step::Cancel : sent_day ? Step::Wait : Step::Day;
    if (visible.number != wanted.number)
      return sent_section ? Step::Wait : Step::Section;
    return confirmed ? Step::Done : Step::Wait;
  }
};

inline bool IsMetaUpdate(event_follow::Track track)
{ return track == event_follow::Track::Meta || track == event_follow::Track::Objective; }

// Missing scores or a failed UI bind should not keep reading a whole event every layout tick.
struct BindAttempts {
  std::string id;
  unsigned    attempts = 0;

  // The very first checkbox can be waiting for data before the player has any saved choices.
  bool Waiting() const
  { return attempts != 0; }

  void Wake(event_follow::Track track)
  {
    if (IsMetaUpdate(track))
      attempts = 0;
  }

  bool Take(const std::string& selected)
  {
    if (selected != id) {
      id       = selected;
      attempts = 0;
    }
    if (attempts >= 3)
      return false;
    ++attempts;
    return true;
  }
};

inline bool SameRound(const event_follow::Round& previous, const event_follow::Item& item)
{
  return previous.id == item.id && previous.start == item.start && previous.row.end == item.end
         && previous.row.total == item.standing.total;
}

// The native score and reward flags can settle on different frames. Preserve known rewards
// on the same round, using the ordinary tracker rules for snapshots versus authoritative updates.
inline void Reconcile(event_follow::Item& item, const event_follow::Round& previous,
                      event_follow::Clock::time_point now, bool snapshot)
{
  if (!SameRound(previous, item))
    return;
  event_follow::Observation observation{item.standing, item.reward, item.deadlines};
  observation.Reconcile(previous, item.start, item.end, now, false, snapshot);
  item.standing = observation.standing;
  item.reward   = observation.reward;
  item.complete = item.standing.reached == item.standing.total;
}

struct Step {
  std::string                id;
  event_milestones::Standing standing;
  event_follow::FinalReward  reward;
};

struct Progress {
  event_milestones::Standing standing{};
  event_follow::FinalReward  reward = event_follow::FinalReward::Pending;
};

// A section is a list of single-target objectives. The game sorts actionable objectives first, so
// count completed objectives independently of display order. Never add cumulative scores together.
inline std::optional<Progress> Measure(std::vector<Step> steps)
{
  using event_follow::FinalReward;
  if (steps.empty() || !std::in_range<int32_t>(steps.size()))
    return {};
  std::ranges::sort(steps, {}, &Step::id);
  for (size_t i = 0; i < steps.size(); ++i) {
    const auto& s = steps[i].standing;
    if (steps[i].id.empty() || (i && steps[i - 1].id == steps[i].id) || s.total != 1 || s.milestone_spans[0] <= 0
        || (s.reached != 0 && s.reached != 1) || (s.reached == 1) != (s.points_to_next == 0) || s.points_to_next < 0
        || s.points_to_next > s.milestone_spans[0])
      return {};
  }
  std::stable_sort(steps.begin(), steps.end(), [](const auto& a, const auto& b) {
    return a.standing.milestone_spans[0] < b.standing.milestone_spans[0];
  });
  Progress result;
  auto&    out       = result.standing;
  out.total          = static_cast<int32_t>(steps.size());
  int64_t previous   = 0;
  bool    cumulative = true;
  std::optional<int64_t> unfinished_score;
  for (size_t i = 0; i < steps.size(); ++i) {
    const auto& step   = steps[i].standing;
    const auto  target = step.milestone_spans[0];
    if (target <= previous || (step.reached && out.points_to_next))
      cumulative = false;
    if (!step.reached) {
      const auto score = target - step.points_to_next;
      if (unfinished_score && *unfinished_score != score)
        cumulative = false;
      unfinished_score = score;
    }
    if (steps.size() <= out.milestone_spans.size())
      out.milestone_spans[i] = target - previous;
    if (step.reached)
      ++out.reached;
    else if (!out.points_to_next) {
      out.points_to_next = step.points_to_next;
      out.milestone_span = target - previous;
      if (out.points_to_next > out.milestone_span)
        cumulative = false;
    }
    previous = target;
  }
  // Independent targets can have equal thresholds or finish out of order. Count their pips without
  // inventing a shared progress scale.
  if (!cumulative) {
    out.milestone_spans = {};
    out.milestone_span  = 0;
  }
  if (out.reached == out.total) {
    result.reward = FinalReward::Claimed;
    for (const auto& step : steps) {
      if (step.reward == FinalReward::Ready) {
        result.reward = FinalReward::Ready;
        break;
      }
      if (step.reward != FinalReward::Claimed)
        result.reward = FinalReward::Unknown;
    }
  }
  return result;
}
} // namespace event_meta

#pragma once

#include "event_list.h"

#include <solo_leaderboard.h>

namespace solo_leaderboard
{
enum class RankingFetchType : int32_t { Unknown = 0, TopPlayers = 1, PeerPlayers = 2 };
using MergeRanks = void(int64_t, Il2CppString*, int64_t, ServerManagedReference*, RankingFetchType);

inline bool AbsoluteSolo(EventModel* event)
{
  if (!event)
    return false;
  // IsRankProgression identifies PlacementType.Position. Relative placements use a separate progression.
  const auto ranked = event->TryCall<"get_IsRankProgression", bool()>();
  if (!ranked || !ranked.value || event_list::Category(event) != 0)
    return false;
  const auto solo       = event_list::TrySolo(event);
  const auto alliance   = event_list::TryAlliance(event);
  const auto milestones = event->TryCall<"get_IsMilestoneProgression", bool()>();
  if (!solo || !solo.value || !alliance || alliance.value || !milestones || milestones.value)
    return false;
  const auto chained = event->TryCall<"get_IsChainedEvent", bool()>();
  if (!chained || !chained.value)
    return chained.succeeded;
  const auto active = event->TryCall<"get_IsActiveChainedEvent", bool()>();
  const auto done   = event->TryCall<"get_IsChainedEventCompleted", bool()>();
  return active && active.value && done && !done.value;
}

inline std::optional<int32_t> Position(EventRank* rank)
{
  // The game shows Position. Rank can be zero even for a placed player.
  const auto pos = rank->TryCall<"get_Position", int32_t()>();
  if (!pos || pos.value < 0)
    return {};
  return pos.value;
}

inline std::optional<int64_t> Score(EventRank* rank)
{
  const auto score = rank->TryScore();
  return score ? WholePoints(score.value) : std::nullopt;
}

inline Placement Read(EventModel* event)
{
  auto* local = event ? event->LocalRank() : nullptr;
  return local ? Placement{Position(local), Score(local)} : Placement{};
}

// Only the ranks delivered to MergeFrom can establish a gap. An empty refresh can leave older lists intact.
inline Gaps ReadGaps(EventModel* event, il2cpp::Object* list, RankingFetchType source, const Placement& local)
{
  if (!list || !local.position || *local.position <= 1 || !local.score
      || (source != RankingFetchType::TopPlayers && source != RankingFetchType::PeerPlayers))
    return {};
  const auto count = list->TryCall<"get_Count", int32_t()>();
  if (!count || count.value <= 0)
    return {};
  const auto self = event->TryCall<"GetSpecificLocalPlayer", EventRank*(RankingFetchType)>(source);
  if (!self || !self.value)
    return {};
  return Compare(local, count.value, [&](int32_t index) -> Participant {
    const auto item = list->TryCall<"get_Item", ServerManagedReference*(int32_t)>(index);
    auto*      rank = item && item.value ? item.value->As<EventRank>() : nullptr;
    if (!rank)
      return {};
    const auto pos  = Position(rank);
    const bool mine = rank == self.value;
    return {pos, mine || pos == 1 || pos == *local.position - 1 ? Score(rank) : std::nullopt, mine};
  });
}
} // namespace solo_leaderboard

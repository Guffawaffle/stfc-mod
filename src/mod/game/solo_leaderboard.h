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

// Only the ranks delivered to MergeFrom can establish a gap. An empty refresh can leave older lists intact.
inline Placement Read(EventModel* event, il2cpp::Object* list = nullptr,
                      RankingFetchType source = RankingFetchType::Unknown)
{
  auto* local = event ? event->LocalRank() : nullptr;
  if (!local)
    return {};
  Placement result{Position(local), Score(local)};
  if (!list || !result.position || *result.position <= 1 || !result.score
      || (source != RankingFetchType::TopPlayers && source != RankingFetchType::PeerPlayers))
    return result;
  const auto count = list->TryCall<"get_Count", int32_t()>();
  if (!count || count.value <= 0)
    return result;
  const auto self = event->TryCall<"GetSpecificLocalPlayer", EventRank*(RankingFetchType)>(source);
  if (!self || !self.value)
    return result;
  result.gap = Gap(result, count.value, [&](int32_t index) -> Participant {
    const auto item = list->TryCall<"get_Item", ServerManagedReference*(int32_t)>(index);
    auto*      rank = item && item.value ? item.value->As<EventRank>() : nullptr;
    if (!rank)
      return {};
    const auto pos  = Position(rank);
    const bool mine = rank == self.value;
    return {pos, mine || pos == *result.position - 1 ? Score(rank) : std::nullopt, mine};
  });
  return result;
}
} // namespace solo_leaderboard

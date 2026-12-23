#pragma once

#include "event_list.h"

#include <event_leaderboard.h>

namespace event_leaderboard
{
using MergeRanks = void(int64_t, Il2CppString*, int64_t, ServerManagedReference*, RankingFetchType);

struct EventMetadata : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Models", "EventMetadata">;
};

// Only absolute position boards use the rank and gap display. The model distinguishes
// solo from alliance participation, while its event metadata identifies the server pool.
inline std::optional<Kind> Board(EventModel* event)
{
  if (!event || event_list::Category(event) != 0)
    return {};
  const auto ranked = event->TryCall<"get_IsRankProgression", bool()>();
  if (!ranked || !ranked.value)
    return {};
  const auto milestones = event->TryCall<"get_IsMilestoneProgression", bool()>();
  const auto chained    = event->TryCall<"get_IsChainedEvent", bool()>();
  if (!milestones || milestones.value || !chained)
    return {};
  if (chained.value) {
    const auto active = event->TryCall<"get_IsActiveChainedEvent", bool()>();
    const auto done   = event->TryCall<"get_IsChainedEventCompleted", bool()>();
    if (!active || !active.value || !done || done.value)
      return {};
  }
  const auto solo     = event_list::TrySolo(event);
  const auto alliance = event_list::TryAlliance(event);
  const auto metadata = event->TryCall<"get_MetaData", EventMetadata*()>();
  if (!solo || !alliance || !metadata || !metadata.value)
    return {};
  const auto cross = metadata.value->TryCall<"get_IsCrossServer", bool()>();
  return cross ? Classify(solo.value, alliance.value, cross.value) : std::nullopt;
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

// LocalPlayer is the leaderboard participant, distinct from the alliance member contribution list.
inline Placement Read(EventModel* event, Kind kind)
{
  auto* local = event ? event->LocalRank() : nullptr;
  return local ? Placement{Position(local), Score(local), {}, kind} : Placement{{}, {}, {}, kind};
}

// TopPlayer resolves the event's own leader even before the full standings have been opened.
// The game can fill that slot lazily. Reading it gives a snapshot with no guarantee of freshness.
inline Placement ReadWithLeader(EventModel* event, Kind kind)
{
  auto* local = event ? event->LocalRank() : nullptr;
  if (!local)
    return {{}, {}, {}, kind};
  Placement place{Position(local), Score(local), {}, kind};
  if (!CanCompare(place))
    return place;
  const auto top    = event->TryCall<"get_TopPlayer", ServerManagedReference*()>();
  auto*      leader = top && top.value ? top.value->As<EventRank>() : nullptr;
  if (!leader || leader == local)
    return place;
  const auto id        = [](EventRank* rank) { return il2cpp::ToUtf8(rank->Get<"Id", Il2CppString*>()); };
  const auto local_id  = id(local);
  const auto leader_id = id(leader);
  if (local_id.empty() || leader_id.empty() || local_id == leader_id)
    return place;
  place.gap = LeaderGap(place, {Position(leader), Score(leader)});
  return place;
}

// For a standings response use only the rows delivered to MergeFrom. An empty refresh can leave older lists intact.
inline Gaps ReadGaps(EventModel* event, il2cpp::Object* list, RankingFetchType source, const Placement& local)
{
  if (!event || !list || !CanCompare(local) || !IsStandings(source))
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
    return {pos, mine || pos == 1 ? Score(rank) : std::nullopt, mine};
  });
}
} // namespace event_leaderboard

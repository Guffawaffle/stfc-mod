#pragma once

#include "game_data.h"

#include <cstdint>
#include <optional>
#include <string>
#include <tuple>

namespace event_scores
{
// Points are absolute. Match the entire round before comparing scores. A group may
// repeat or lag a notification. Cache observations cover changes to followed AMS rows.
enum class Origin { Notification, Group, Cache };

struct Score {
  std::string            id;
  int64_t                start;
  int64_t                end;
  std::optional<int64_t> native_id;
  double                 points;
  Origin                 origin;

  // Earliest end sorts first so bounded diagnostics can retire old rounds.
  using RoundKey = std::tuple<int64_t, int64_t, std::string, std::optional<int64_t>>;
  RoundKey Key() const
  { return {end, start, id, native_id}; }
};

// Register during feature installation. Active readers receive owned snapshots in
// order after the current game-thread traversal. Copy values needed after return.
// For example, event_scores::Subscribe({OnScore, IsEnabled}).
bool Subscribe(game_data::Source<Score>::Listener listener);
} // namespace event_scores

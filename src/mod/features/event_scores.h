#pragma once

#include "game_data.h"

#include <cstdint>
#include <string>

namespace event_scores
{
// Points are absolute. Match both id and start before comparing scores. A group may
// repeat or lag a notification. Cache observations cover changes to followed AMS rows.
enum class Origin { Notification, Group, Cache };

struct Score {
  std::string id;
  int64_t     start;
  double      points;
  Origin      origin;
};

// Register during feature installation. The existing tournament hooks deliver the same
// snapshot to every active reader on the game thread. Copy values needed after return.
// For example, event_scores::Subscribe({OnScore, IsEnabled}).
bool Subscribe(game_data::Source<Score>::Listener listener);
} // namespace event_scores

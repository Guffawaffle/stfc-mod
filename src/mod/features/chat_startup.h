#pragma once

namespace ChatStartup
{
// A false sample restarts the grace period. Completion stays latched so closing chat manually never opens it again.
struct Gate {
  bool   completed   = false;
  double ready_since = -1;

  // Suppress this login's request even if Streamer Mode is turned off after the station loads.
  bool WantsOpen(bool configured, bool streaming, bool keep_closed)
  {
    if (configured && streaming && keep_closed)
      completed = true;
    return configured && !completed;
  }

  bool Tick(bool ready, bool already_open, double now)
  {
    if (completed)
      return false;
    if (already_open) {
      completed = true;
      return false;
    }
    if (!ready) {
      ready_since = -1;
      return false;
    }
    if (ready_since < 0)
      ready_since = now;
    if (now - ready_since < 3.0)
      return false;
    completed = true;
    return true;
  }
};
} // namespace ChatStartup

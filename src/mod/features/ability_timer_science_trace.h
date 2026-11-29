#pragma once

// Temporary science-build recorder. Call only on the game thread; the writer receives owned scalars only.
#include "../diagnostics/capture.h"

#include <string>

namespace ability_timer_science
{
// Starts one local capture for at most 45 minutes. No network activity or configuration changes.
void Init(std::string client);
bool Recording();
void Submit(diagnostics::Event event);
// Marks a game-session reset without stopping, restarting, or extending the capture.
void Reset();
} // namespace ability_timer_science

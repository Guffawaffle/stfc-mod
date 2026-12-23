#pragma once

// Compile the existing production frame owner with game/UI boundaries replaced.
// The regression must reach quit progress through the real suspended branch.
#include "frame_callbacks.h"
#include "hook_activity.h"
#include "installation.h"
#include "reload.h"
#include <cassert>

namespace frame_fixture
{
inline FrameCallbacks* services = nullptr;
inline bool            ready = true, indeterminate = false;
inline unsigned        native_calls = 0, gameplay_calls = 0, status_calls = 0, reload_polls = 0, failures = 0;
} // namespace frame_fixture

namespace il2cpp
{
inline bool HookStateIndeterminate() noexcept
{ return frame_fixture::indeterminate; }
} // namespace il2cpp

namespace
{
struct ScreenManager {
};
struct FrameFixtureOwner {
  InstallState State() const
  { return frame_fixture::ready ? InstallState::kInstalled : InstallState::kInstalling; }
} features_owner;
struct FrameFixtureAnchor {
  bool Installed() const
  { return true; }
} frame_result;
reload::Gate  reload_gate;
unsigned      reload_call_depth         = 0;
bool          reload_navigation_pending = false;
std::uint64_t reload_generation         = 0;
enum class SectionID { Navigation_System, Navigation_Galaxy };
struct Hub {
  static SectionID CurrentSection()
  { return SectionID::Navigation_System; }
};
struct Shortcut {
  static bool CaptureBlocksShortcuts()
  { return false; }
  static void UpdateCapture(bool, bool) {}
};
namespace unity
{
  struct Key {
    static void Poll() {}
  };
  struct Time {
    static int32_t frameCount()
    { return 0; }
  };
  struct Application {
    static bool isFocused()
    { return true; }
  };
  struct Input {
    static bool anyKey()
    { return false; }
  };
} // namespace unity
template <typename Work> void RunGuarded(const char*, Work&& work) noexcept
{
  try {
    work();
  } catch (...) {
    ++frame_fixture::failures;
  }
}
void ResumeAfterReload(ScreenManager*)
{ ++frame_fixture::reload_polls; } // Login/reentry deliberately never become ready.
bool ContinueFrameDispatch() noexcept
{ return !reload_gate.suspended; }
FrameCallbacks& FrameServices()
{ return *frame_fixture::services; }
bool HandleShortcuts()
{
  ++frame_fixture::gameplay_calls;
  return false;
}

#include "../src/mod/screen_manager_update.inc"

void FrameFixtureOriginal(ScreenManager*)
{ ++frame_fixture::native_calls; }
void DispatchFixtureFrame()
{
  ScreenManager screen;
  ScreenManager_Update_Hook(FrameFixtureOriginal, &screen);
}
} // namespace

namespace frame_fixture
{
inline void Reset(FrameCallbacks& callbacks)
{
  services      = &callbacks;
  ready         = true;
  indeterminate = false;
  native_calls = gameplay_calls = status_calls = reload_polls = failures = 0;
  reload_gate                                                            = {};
  reload_gate.Begin();
  reload_call_depth         = 0;
  reload_navigation_pending = false;
  Config::reloads           = 0;
}
inline void CheckSuspended()
{ assert(reload_gate.suspended && gameplay_calls == 0 && status_calls == 0 && Config::reloads == 0 && failures == 0); }
} // namespace frame_fixture

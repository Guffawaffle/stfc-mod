// Temporary ability-timer science capture; no gameplay settings or game bindings are owned here.
#include "ability_timer_science_trace.h"
#include "../build_identity.h"
#include "../file.h"
#include "../version.h"

#include <spdlog/spdlog.h>

#include <chrono>
#include <exception>
#include <filesystem>
#include <string_view>
#include <utility>

namespace ability_timer_science
{
namespace
{
  using AbilityTraceClock = std::chrono::steady_clock;

  struct AbilityTraceState {
    // Intentionally process-lifetime: Service teardown joins a writer, so it must never run on a game frame or
    // during native module static destruction. The worker closes the bounded capture at its own deadline.
    diagnostics::Service*         service     = nullptr;
    bool                          initialized = false;
    diagnostics::State            reported    = diagnostics::State::kUnavailable;
    AbilityTraceClock::time_point next_status{}, next_counters{};
  };

  AbilityTraceState& AbilityTrace()
  {
    static auto* state = new AbilityTraceState;
    return *state;
  }

  std::string AbilityTracePathText(const std::filesystem::path& path)
  {
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
  }

  std::string AbilityTracePlatform()
  {
#if _WIN32
    return "windows-x86_64";
#elif __APPLE__ && (__aarch64__ || __arm64__)
    return "macos-arm64";
#elif __APPLE__ && __x86_64__
    return "macos-x86_64";
#else
    return "unknown";
#endif
  }

  std::string AbilityTraceSource()
  {
    constexpr std::string_view source = STFC_SOURCE_STATE_ID;
    constexpr std::string_view base   = STFC_BASE_COMMIT;
    if (source != "unknown")
      return std::string(source);
    if (base != "unknown")
      return "git:" + std::string(base);
    if (std::string_view(VERSION_COMMIT_HASH).empty())
      return "unknown";
    // Ordinary CI stamps the compiled commit prefix. Its exact SHA remains in the producing run's receipt.
    return "git-prefix:" + std::string(VERSION_COMMIT_HASH);
  }

  std::string AbilityTraceBuild()
  {
#if _WIN32
    const auto invocation = build_identity::CompiledInvocation();
#else
    const auto invocation = std::string_view(STFC_BUILD_INVOCATION_ID);
#endif
    return std::string(build_identity::DisplayVersion()) + ";invocation=" + std::string(invocation)
           + ";" STFC_IDENTITY_COMMENT_STR;
  }

  void AbilityTracePollStatus()
  {
    auto&      state = AbilityTrace();
    const auto now   = AbilityTraceClock::now();
    if (!state.service || now < state.next_status)
      return;
    state.next_status = now + std::chrono::seconds(1);
    const auto status = state.service->GetStatus(0);
    if (status.state != state.reported) {
      state.reported = status.state;
      if (status.state == diagnostics::State::kRecording) {
        spdlog::info("[AbilityTimerScience] Recording locally in {} for at most 45 minutes",
                     AbilityTracePathText(status.directory));
      } else if (status.state == diagnostics::State::kFailed) {
        spdlog::warn("[AbilityTimerScience] Capture failed: {}", status.error);
      } else if (status.state == diagnostics::State::kOff) {
        spdlog::info("[AbilityTimerScience] Capture complete: written={} flushed={} dropped_busy={} dropped_full={} "
                     "dropped_invalid={} dropped_failed={}",
                     status.written, status.flushed, status.dropped_busy, status.dropped_full, status.dropped_invalid,
                     status.dropped_failed);
      }
    }
    if (status.state == diagnostics::State::kRecording && now >= state.next_counters) {
      state.next_counters = now + std::chrono::minutes(1);
      state.service->TrySubmit(0, {"recorder_status",
                                   {{"accepted", status.accepted},
                                    {"written", status.written},
                                    {"flushed", status.flushed},
                                    {"dropped_busy", status.dropped_busy},
                                    {"dropped_full", status.dropped_full},
                                    {"dropped_invalid", status.dropped_invalid},
                                    {"dropped_failed", status.dropped_failed},
                                    {"pending_events", status.pending_events}}});
    }
  }
} // namespace

void Init(std::string client)
{
  auto& state = AbilityTrace();
  if (state.initialized)
    return;
  state.initialized = true;
  try {
    diagnostics::Options options;
    // File::Path keeps only a relative input's filename. Form the science subtree after resolving the mod root.
    options.destination = std::filesystem::absolute(File::Path("science")).parent_path() / "science" / "ability-timers";
    options.storage.file_bytes     = 2 * 1024 * 1024;
    options.storage.recorder_bytes = options.storage.total_bytes = 16 * 1024 * 1024;
    options.storage.min_free_bytes                               = 32 * 1024 * 1024;
    options.queue.recorder_bytes = options.queue.total_bytes = 256 * 1024;
    options.queue.total_events                               = options.queue.recorder_events;
    options.queue.event_bytes                                = 16 * 1024;
    diagnostics::Identity identity{AbilityTraceSource(), AbilityTraceBuild(), std::move(client),
                                   AbilityTracePlatform()};
    state.service = new diagnostics::Service({{"ability-timers", "Ability timer science", 1, true, true, {}}},
                                             std::move(identity), options);
    if (!state.service->Start(0, std::chrono::minutes(45))) {
      const auto status = state.service->GetStatus(0);
      spdlog::warn("[AbilityTimerScience] Could not start capture: {}", status.error);
      return;
    }
    spdlog::info("[AbilityTimerScience] Requested local capture under {}; no uploads",
                 AbilityTracePathText(options.destination / "captures-v1"));
  } catch (const std::exception& error) {
    spdlog::warn("[AbilityTimerScience] Could not initialize capture: {}", error.what());
  }
}

bool Recording()
{
  AbilityTracePollStatus();
  const auto* service = AbilityTrace().service;
  return service && service->IsRecording(0);
}

void Submit(diagnostics::Event event)
{
  if (auto* service = AbilityTrace().service)
    service->TrySubmit(0, std::move(event));
}

void Reset()
{
  if (auto* service = AbilityTrace().service)
    service->Mark(0, "game_session_reset");
}
} // namespace ability_timer_science

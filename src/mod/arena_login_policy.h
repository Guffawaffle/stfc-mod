#pragma once

#include <chrono>
#include <cstdint>
#include <string_view>

namespace arena_login
{
using Clock = std::chrono::steady_clock;
using Time  = Clock::time_point;

inline constexpr auto kTransferWindow = std::chrono::seconds(10);
inline constexpr auto kRetryDelay     = std::chrono::seconds(5);

// Accept the game's bare route or a complete HTTPS URL with that exact path.
// Never retain the URL, query, error message or transaction ID in the guard.
constexpr bool IsSync(std::string_view url) noexcept
{
  if (url == "/sync")
    return true;
  constexpr std::string_view scheme = "https://";
  if (!url.starts_with(scheme))
    return false;
  url.remove_prefix(scheme.size());
  const auto slash = url.find('/');
  if (slash == 0 || slash > 253 || url.substr(slash) != "/sync")
    return false;

  auto host = url.substr(0, slash);
  for (;;) {
    const auto dot   = host.find('.');
    const auto label = host.substr(0, dot);
    if (label.empty() || label.size() > 63 || label.front() == '-' || label.back() == '-'
        || label.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") != label.npos)
      return false;
    if (dot == host.npos)
      return true;
    host.remove_prefix(dot + 1);
  }
}

struct Failure {
  std::int32_t mode = -1, state = -1, type = -1, http = 0, code = 0;
  bool         sync = false, duplicate = false;

  constexpr bool Qualifies() const noexcept
  {
    // HelpRetry, LoginError.NetworkError, GSError.NETWORK. Both DUPLICATE_REQUEST
    // and TOO_MANY_REQUESTS use 429. Require the exact duplicate marker and no HTTP status.
    return mode == 0 && state == 1 && type == 1 && http == -1 && code == 429 && sync && duplicate;
  }
};

enum class Decision { Idle, Waiting, Cancel, WouldRetry, Retry };

// One opportunity per verified Arena-to-home reload, on the game thread.
struct Guard {
  bool          enabled = false, returning = false, pending = false, popup_seen = false;
  std::uint64_t generation = 0;
  Time          started{}, opened{}, last_tick{};

  void Cancel() noexcept
  {
    pending   = false;
    returning = false;
  }

  void Begin(std::uint64_t id, Time now, bool returning_from_arena) noexcept
  {
    Cancel();
    if (id <= generation)
      return;
    popup_seen = false;
    generation = id;
    started    = now;
    returning  = returning_from_arena;
  }

  void Ready() noexcept
  { Cancel(); }

  // Reserve the first dialog before calling the game. Native Open can
  // synchronously display another dialog before the first call returns.
  void EnterPopup() noexcept
  {
    if (popup_seen)
      Cancel();
    popup_seen = true;
  }

  // The caller verifies the current login owner, active popup and primary OnRetry binding.
  // The first popup consumes eligibility, including a mismatch or replacement.
  bool Open(std::uint64_t id, Time now, const Failure& failure, bool verified_owner) noexcept
  {
    pending   = returning && generation == id && now >= started && now - started <= std::chrono::seconds(30)
                && failure.Qualifies() && verified_owner;
    returning = false;
    opened = last_tick = now;
    return pending;
  }

  Decision Tick(std::uint64_t id, Time now, bool same_dialog, bool user_busy) noexcept
  {
    if (!pending)
      return Decision::Idle;
    if (id != generation || now < last_tick || now - last_tick > std::chrono::seconds(1) || !same_dialog || user_busy) {
      Cancel();
      return Decision::Cancel;
    }
    last_tick = now;
    if (now - opened < kRetryDelay)
      return Decision::Waiting;
    Cancel(); // Native Retry can synchronously open another popup.
    return enabled ? Decision::Retry : Decision::WouldRetry;
  }
};
} // namespace arena_login

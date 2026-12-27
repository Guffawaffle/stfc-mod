#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace system_alerts
{
// A slot can be mined repeatedly by the same fleet. Identify each occupation,
// not each callback or each visit to the system.
struct Occupation {
  int64_t slot;
  int64_t since;
  bool    operator==(const Occupation&) const = default;
};

class Depletions
{
public:
  using Clock = std::chrono::steady_clock;

  bool Accept(int64_t fleet, std::optional<Occupation> visit, Clock::time_point now)
  {
    if (fleet <= 0)
      return false;
    for (auto& entry : recent_) {
      if (entry.fleet != fleet)
        continue;
      if (visit && entry.visit) {
        if (visit == entry.visit)
          return false;
      } else if (now - entry.at < std::chrono::seconds(2)) {
        if (visit)
          entry.visit = visit;
        return false;
      }
      entry = {fleet, visit, now};
      return true;
    }
    recent_[next_] = {fleet, visit, now};
    next_          = (next_ + 1) % recent_.size();
    return true;
  }

private:
  struct Entry {
    int64_t                   fleet{};
    std::optional<Occupation> visit;
    Clock::time_point         at{};
  };
  std::array<Entry, 10> recent_{};
  std::size_t           next_{};
};

// Only the native start event reaches this gate. A status snapshot on its own
// must never trigger an alert. Keep a short history across reconnects.
class WaveStarts
{
public:
  bool Accept(int64_t challenge, int32_t wave)
  {
    if (challenge <= 0 || wave < 0 || wave > 1)
      return false;
    for (const auto prior : seen_)
      if (prior == challenge)
        return false;
    seen_[next_] = challenge;
    next_        = (next_ + 1) % seen_.size();
    return true;
  }

private:
  std::array<int64_t, 8> seen_{};
  std::size_t            next_{};
};
} // namespace system_alerts

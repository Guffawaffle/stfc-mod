#pragma once

#include <chrono>
#include <cstdint>
#include <string_view>

namespace error_notice
{
// Only informational errors with a known category and meaning. Codes are local to each category.
// In particular, a number alone cannot distinguish two different uses of 429.
constexpr bool Informational(std::string_view category, int32_t code)
{
  if (category == "activated_abilities")
    return code == 1 || code == 7 || code == 11 || code == 15 || code == 20 || code == 21 || code == 22;
  if (category == "mirror_universe")
    return code == 4 || code == 5;
  if (category == "course")
    return code == 2 || code == 22 || code == 23; // Ship not deployed or too late to cancel.
  if (category == "deployment")
    return code == 4 || code == 7; // Ship missing from system or quick recall on cooldown.
  return (category == "armadas" && code == 21) || (category == "alliance" && code == 18);
}

constexpr bool Navigation(std::string_view category, std::string_view title, std::string_view description)
{
  return category == "navigation" && title == "network_button_error_dialog_title"
         && (description == "navigation_error_7" || description == "navigation_error_8");
}

using Clock = std::chrono::steady_clock;
struct RefreshGate {
  static constexpr auto kCooldown = std::chrono::seconds(60);
  Clock::time_point     next{};

  int64_t Remaining(Clock::time_point now) const
  { return now < next ? std::chrono::ceil<std::chrono::seconds>(next - now).count() : 0; }

  // Reserve before calling into the game, including a call that might reenter or throw after dispatch.
  bool Reserve(Clock::time_point now)
  {
    if (now < next)
      return false;
    next = now + kCooldown;
    return true;
  }
};
} // namespace error_notice

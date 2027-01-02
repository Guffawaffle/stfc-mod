#pragma once

#include "features/system_buffs.h"

#include <unity/ui.h>

#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace hyperthermic_decay_hud
{
// A caption has only one icon's width, including the gap to its neighbor.
// The map font uses proportional digits, so the character count alone cannot
// tell us whether a value like 59m59s fits.
struct TimerCaption {
  std::optional<int64_t> seconds;
  std::string            text;

  static void Configure(unity::TMP_Text& label, float max_size = 16.f)
  {
    label.SetEnableWordWrapping(false);
    const bool fit = label.TryCall<"set_fontSizeMin">(11.f) && label.TryCall<"set_fontSizeMax">(max_size);
    label.SetEnableAutoSizing(fit);
    if (!fit)
      label.SetFontSize(12.f);
    label.SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
  }

  void Write(unity::TMP_Text& label, int64_t remaining, std::string_view separator = {})
  {
    if (seconds == remaining)
      return;
    auto next = system_buffs::Countdown(remaining, separator);
    if (next != text) {
      // A failed write must retry on the next sample, even if the rounded
      // minute or hour stays the same.
      auto* value = il2cpp::NewString(next);
      if (!value || !label.TryCall<"set_text", void(Il2CppString*)>(value))
        return;
      text = std::move(next);
    }
    seconds = remaining;
  }
};
} // namespace hyperthermic_decay_hud

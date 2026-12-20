#pragma once

#include "game/diplomacy.h"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>

namespace diplomacy
{
struct Marker {
  AllianceDiplomacyStatus status;
  // Standalone status and alliance tag entries in the alliances category.
  std::array<uint32_t, 2> keys;
  std::string_view        native_token;
};

inline constexpr std::array<Marker, 6> kMarkers{{
    {AllianceDiplomacyStatus::Ally, {0x0AB12102, 0x5482F565}, "<color=#b580ff>\xE2\x87\xA0</color>"},
    {AllianceDiplomacyStatus::Friendly, {0x7D1A837A, 0x194BF657}, "<color=#b580ff>\xE2\x87\x9E</color>"},
    {AllianceDiplomacyStatus::Civil, {0xF8587308, 0xA6FECE03}, "<color=#6ce8d0>\xE2\x86\xB7</color>"},
    {AllianceDiplomacyStatus::Caution, {0x16549ACA, 0xFE17968F}, "<color=#fbdb50>\xE2\x86\xB6</color>"},
    {AllianceDiplomacyStatus::Unfriendly, {0x3F6CF4AD, 0x8F013641}, "<color=#ff8080>\xE2\x86\xB8</color>"},
    {AllianceDiplomacyStatus::Enemy, {0x3D409DE1, 0x1D8A76B1}, "<color=#ff8080>\xE2\x87\x9F</color>"},
}};

inline constexpr auto MarkerFor(AllianceDiplomacyStatus status)
{ return std::ranges::find(kMarkers, status, &Marker::status); }

using Tags = std::array<std::string, kMarkers.size()>;

inline constexpr std::string_view kBadgeTagStart = "<sprite=\"STFC_DIPLOMACY_";
enum class BadgeText { None, Native, Sprite };

// Both native labels and translated legends put the glyph immediately after its color tag.
// Look only at rich-text starts. Plain TMP updates should never touch the widget registry.
template <typename Char> BadgeText ClassifyBadgeText(const Char* text, size_t length)
{
  constexpr size_t              glyph   = kMarkers.front().native_token.find('>') + 1;
  constexpr std::u16string_view symbols = u"\u21e0\u21de\u21b7\u21b6\u21b8\u21df";
  if (length <= glyph)
    return BadgeText::None;
  const auto* end    = text + length;
  auto        result = BadgeText::None;
  while ((text = std::find(text, end - glyph, u'<')) != end - glyph) {
    if (text[1] == u'c' && text[glyph - 1] == u'>' && symbols.contains(static_cast<char16_t>(text[glyph])))
      result = BadgeText::Native;
    // A mixed label still needs stale sprites removed when returning to native icons.
    if (text[1] == u's' && static_cast<size_t>(end - text) >= kBadgeTagStart.size()
        && std::equal(kBadgeTagStart.begin(), kBadgeTagStart.end(), text))
      return BadgeText::Sprite;
    ++text;
  }
  return result;
}

// In alliances.diplomacy_subtitle each color span covers both a symbol and its translated name.
// Keep the opening color tag with the symbol so a swap never consumes the name or the closing tag.
inline Tags LegendTokens(const Tags* sprites = nullptr)
{
  Tags tokens;
  for (size_t i = 0; i < kMarkers.size(); ++i) {
    const auto native = kMarkers[i].native_token;
    if (sprites) {
      tokens[i] = native.substr(0, native.find('>') + 1);
      tokens[i] += (*sprites)[i];
    } else {
      tokens[i] = native.substr(0, native.find("</color>"));
    }
  }
  return tokens;
}

inline bool RewriteLegend(std::string& text, const Tags& from, const Tags& to)
{
  // Pooled TMP labels have no localization key. Require the complete legend, in any language/order.
  for (const auto& token : from) {
    const auto pos = text.find(token);
    if (pos == std::string::npos || std::string_view{text}.substr(pos + token.size()).starts_with("</color>"))
      return false;
  }
  for (size_t i = 0; i < from.size(); ++i)
    text.replace(text.find(from[i]), from[i].size(), to[i]);
  return true;
}
} // namespace diplomacy

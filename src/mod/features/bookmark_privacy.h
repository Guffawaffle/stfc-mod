#pragma once

#include <string>
#include <string_view>

namespace streamer_mode
{
// The message may already have been masked on an earlier frame. A failed
// presentation refresh still needs another attempt until the row catches up.
inline bool BookmarkRowReady(bool changed, bool healthy, auto refresh)
{ return (!changed && healthy) || refresh(); }

// Location bookmarks without a custom name get a localized system title. In either
// case only replace the displayed link label, never the target or surrounding text.
inline std::string MaskBookmark(std::string_view text, std::string_view name)
{
  std::string result;
  constexpr std::string_view close = "</link>";
  while (!text.empty()) {
    const auto link = text.find("<link=");
    if (link == text.npos)
      break;
    const auto start = text.find('>', link);
    if (start == text.npos)
      break;
    const auto end = text.find(close, start + 1);
    if (end == text.npos)
      break;
    result += text.substr(0, start + 1);
    auto label  = text.substr(start + 1, end - start - 1);
    bool masked = false;
    while (!label.empty()) {
      if (label.front() == '<') {
        const auto tag = label.find('>');
        if (tag == label.npos)
          break;
        result += label.substr(0, tag + 1);
        label.remove_prefix(tag + 1);
        continue;
      }
      auto visible = label.substr(0, label.find('<'));
      label.remove_prefix(visible.size());
      if (masked || visible.find_first_not_of(" \t\r\n") == visible.npos) {
        result += visible;
        continue;
      }
      const auto pos = name.empty() ? visible.npos : visible.find(name);
      if (pos != visible.npos) {
        result += visible.substr(0, pos);
        result += "Hidden";
        result += visible.substr(pos + name.size());
        masked = true;
      } else if (name.empty()) {
        // Preserve a trailing coordinate pair on a generated title.
        const auto coords = visible.find_last_of("([");
        result += "Hidden";
        if (coords != visible.npos && coords > 0 && visible[coords - 1] == ' '
            && visible.find_first_of("0123456789", coords) != visible.npos
            && visible.find_first_not_of("0123456789XxYy:., -()[]", coords) == visible.npos)
          result += visible.substr(coords - 1);
        masked = true;
      } else {
        result += visible;
      }
    }
    result += label;
    result += close;
    text.remove_prefix(end + close.size());
  }
  result += text;
  return result;
}
} // namespace streamer_mode

#pragma once

#include <string>
#include <string_view>

namespace streamer_mode
{
// The message may already have been masked on an earlier frame. A failed
// presentation refresh still needs another attempt until the row catches up.
inline bool BookmarkRowReady(bool changed, bool healthy, auto refresh)
{ return (!changed && healthy) || refresh(); }

// A successful widget refresh is insufficient when the model write failed.
// The cover belongs to the pooled presentation and stays until both agree.
inline bool PresentBookmark(bool hide, auto cover, auto update, auto verify, auto reveal)
{
  if (hide && !cover())
    return false;
  if (!update() || (hide && !verify()))
    return false;
  return reveal();
}

// Match visible bytes across formatting runs, then replay the original tags.
// Keep link destinations and any text outside the location link intact.
inline std::string MaskBookmark(std::string_view text, std::string_view name)
{
  const auto                 original = text;
  std::string result;
  constexpr std::string_view close = "</link>";
  while (!text.empty()) {
    const auto link = text.find("<link=");
    if (link == text.npos)
      break;
    const auto start = text.find('>', link);
    if (start == text.npos)
      return std::string(original);
    const auto end = text.find(close, start + 1);
    if (end == text.npos)
      return std::string(original);
    const auto  label = text.substr(start + 1, end - start - 1);
    std::string visible;
    for (size_t i = 0; i < label.size(); ++i) {
      if (label[i] != '<') {
        visible += label[i];
        continue;
      }
      i = label.find('>', i);
      if (i == label.npos)
        return std::string(original);
    }
    const auto first = visible.find_first_not_of(" \t\r\n");
    if (first == visible.npos)
      return std::string(original);

    // Generated labels may use either "(x, y)" or "X:... Y:...".
    size_t last = visible.size();
    for (auto marker : {" (", " [", " X:", " x:"}) {
      const auto pos = visible.rfind(marker);
      if (pos != visible.npos && pos > first && visible.find_first_of("0123456789", pos) != visible.npos
          && visible.find_first_not_of("0123456789XxYy:., -()[]", pos) == visible.npos
          && (name.empty() || name.find(visible.substr(pos)) == name.npos))
        last = pos;
    }
    result += text.substr(0, start + 1);
    size_t pos = 0;
    for (size_t i = 0; i < label.size(); ++i) {
      if (label[i] == '<') {
        const auto tag = label.find('>', i);
        result += label.substr(i, tag - i + 1);
        i = tag;
        continue;
      }
      if (pos == first)
        result += "Hidden";
      if (pos < first || pos >= last)
        result += label[i];
      ++pos;
    }
    result += close;
    text.remove_prefix(end + close.size());
  }
  result += text;
  return result;
}
} // namespace streamer_mode

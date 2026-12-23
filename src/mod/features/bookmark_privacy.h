#pragma once

#include <optional>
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

// An inconclusive Unity read is not proof that a protected row was destroyed.
inline bool UpdateBookmarkOwner(std::optional<bool> alive, auto uncertain, auto bind, auto retired)
{
  if (!alive) {
    uncertain();
    return false;
  }
  return *alive ? bind() : retired();
}

inline bool BookmarkCoordinates(std::string_view suffix)
{
  if (suffix.size() < 5)
    return false;
  const bool wrapped =
      (suffix.front() == '(' && suffix.back() == ')') || (suffix.front() == '[' && suffix.back() == ']');
  if (wrapped) {
    suffix.remove_prefix(1);
    suffix.remove_suffix(1);
  }
  const auto number = [](std::string_view s) {
    const auto first = s.find_first_not_of(' ');
    if (first == s.npos)
      return false;
    s = s.substr(first, s.find_last_not_of(' ') - first + 1);
    if (s.front() == '-')
      s.remove_prefix(1);
    return !s.empty() && s.find_first_not_of("0123456789") == s.npos;
  };
  if (suffix.starts_with("X:") || suffix.starts_with("x:")) {
    const auto y = suffix.find_first_of("Yy");
    return y != suffix.npos && y > 2 && suffix.substr(y + 1).starts_with(':') && number(suffix.substr(2, y - 2))
           && number(suffix.substr(y + 2));
  }
  const auto comma = suffix.find(',');
  return wrapped && comma != suffix.npos && number(suffix.substr(0, comma)) && number(suffix.substr(comma + 1));
}

// Match visible bytes across formatting runs, then replay the original tags.
// Keep link destinations and any text outside the location link intact.
inline std::optional<std::string> MaskBookmark(std::string_view text, std::string_view name)
{
  std::string result;
  constexpr std::string_view close = "</link>";
  while (!text.empty()) {
    const auto link = text.find("<link=");
    if (link == text.npos)
      break;
    const auto start = text.find('>', link);
    if (start == text.npos)
      return std::nullopt;
    const auto end = text.find(close, start + 1);
    if (end == text.npos)
      return std::nullopt;
    const auto  label = text.substr(start + 1, end - start - 1);
    std::string visible;
    for (size_t i = 0; i < label.size(); ++i) {
      if (label[i] != '<') {
        visible += label[i];
        continue;
      }
      i = label.find('>', i);
      if (i == label.npos)
        return std::nullopt;
    }
    const auto first = visible.find_first_not_of(" \t\r\n");
    if (first == visible.npos)
      return std::nullopt;

    // Generated labels may use either "(x, y)" or "X:... Y:...".
    const auto named = name.empty() ? first : visible.find(name);
    size_t last = visible.size();
    for (auto marker : {" (", " [", " X:", " x:"}) {
      const auto pos = visible.rfind(marker);
      if (pos != visible.npos && pos > first && named != visible.npos && pos >= named + name.size()
          && BookmarkCoordinates(std::string_view(visible).substr(pos + 1))) {
        last = pos;
        break;
      }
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
  if (result.empty())
    return std::nullopt;
  result += text;
  return result;
}
} // namespace streamer_mode

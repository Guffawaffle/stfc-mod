#pragma once

#include <string>
#include <string_view>

namespace streamer_mode
{
// Keep TMP link targets and formatting intact. The label may contain a multibyte name.
inline std::string MaskBookmark(std::string_view text, std::string_view name)
{
  if (name.empty())
    return std::string(text);
  std::string result;
  while (!text.empty()) {
    if (text.front() == '<') {
      if (const auto end = text.find('>'); end != std::string_view::npos) {
        result += text.substr(0, end + 1);
        text.remove_prefix(end + 1);
        continue;
      }
    }
    if (text.starts_with(name)) {
      result += "Hidden";
      text.remove_prefix(name.size());
    } else {
      result += text.front();
      text.remove_prefix(1);
    }
  }
  return result;
}
} // namespace streamer_mode

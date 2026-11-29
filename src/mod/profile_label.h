#pragma once

// Advisory text only. Neither a document comment nor a display name selects a profile or changes its paths.
#include <string>
#include <string_view>

namespace profile_label
{
inline std::string SingleLine(std::string_view text)
{
  constexpr char hex[] = "0123456789abcdef";
  std::string    result;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const auto ch = static_cast<unsigned char>(text[i]);
    if (ch == '\\')
      result += "\\\\";
    else if (ch < 32 || ch == 127) {
      result += "\\x";
      result += hex[ch >> 4];
      result += hex[ch & 15];
    } else if (text.substr(i, 3) == "\xe2\x80\xa8" || text.substr(i, 3) == "\xe2\x80\xa9") {
      result += text[i + 2] == '\xa8' ? "\\u2028" : "\\u2029";
      i += 2;
    } else
      result += text[i];
  }
  return result;
}

inline constexpr std::string_view kBegin = "# STFC profile label (display only)";
inline constexpr std::string_view kEnd   = "# End STFC profile label";

inline std::string Header(std::string_view name, std::string_view id)
{
  if (id.empty())
    return {};
  return std::string(kBegin) + "\n# Name: " + SingleLine(name) + "\n# ID: " + SingleLine(id) + "\n" + std::string(kEnd)
         + "\n\n";
}

inline std::string WithHeader(std::string_view original, std::string_view header)
{
  if (header.empty())
    return std::string(original);
  const auto bom  = original.starts_with("\xef\xbb\xbf") ? 3u : 0u;
  auto       body = original.substr(bom);
  // Replace only the complete four-comment block we own. Unrecognized or edited
  // text stays byte-identical after the new label, including any user settings.
  std::size_t position = 0;
  const auto  line     = [&]() {
    const auto end   = body.find('\n', position);
    auto       value = body.substr(position, end == body.npos ? body.size() - position : end - position);
    position         = end == body.npos ? body.size() : end + 1;
    if (value.ends_with('\r'))
      value.remove_suffix(1);
    return value;
  };
  if (line() == kBegin && line().starts_with("# Name: ") && line().starts_with("# ID: ") && line() == kEnd) {
    if (body.substr(position).starts_with("\r\n"))
      position += 2;
    else if (body.substr(position).starts_with('\n'))
      ++position;
    body.remove_prefix(position);
  }
  return std::string(original.substr(0, bom)) + std::string(header) + std::string(body);
}
} // namespace profile_label

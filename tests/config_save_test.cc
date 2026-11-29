#include "config_save.h"
#include "config_save_fixture.h"
#include "profile_label.h"

#include <cassert>
#include <fstream>
#include <iostream>

#if _WIN32
#include <Windows.h>
#endif

void ProfileLabelCases(const std::filesystem::path& root)
{
  constexpr std::string_view id     = "0123456789abcdef0123456789abcdef";
  const auto                 name   = std::string("Quasel \xc3\xa9 # \\\r\n\t\x7f") + "\xe2\x80\xa8\xe2\x80\xa9";
  const auto                 header = profile_label::Header(name, id);
  assert(header.find("# Name: Quasel \xc3\xa9 # \\\\\\x0d\\x0a\\x09\\x7f\\u2028\\u2029\n") != std::string::npos);
  assert(profile_label::Header(name, {}).empty());

  // Labels are comments, never profile routing or TOML settings. Preserve even
  // an external editor's BOM, CRLF, spacing, unknown keys and multiline strings.
  const std::string body     = "# user's unrelated comment\r\n[unrelated.plugin]\r\n"
                               "unknown   = 'preserve exactly' # inline comment\r\n"
                               "multiline = '''first\r\nsecond'''\r\n";
  const std::string original = std::string("\xef\xbb\xbf") + body;
  const auto        labeled  = profile_label::WithHeader(original, header);
  assert(labeled == std::string("\xef\xbb\xbf") + header + body);
  assert(profile_label::WithHeader(labeled, header) == labeled);
  assert(profile_label::WithHeader(original, {}) == original);
  const auto renamed_header = profile_label::Header("Renamed \xce\xa9", id);
  const auto renamed        = profile_label::WithHeader(labeled, renamed_header);
  assert(renamed == std::string("\xef\xbb\xbf") + renamed_header + body);
  assert(toml::parse(renamed)["unrelated"]["plugin"]["unknown"].value<std::string>() == "preserve exactly");

  std::string crlf_header;
  for (const char ch : header) {
    if (ch == '\n')
      crlf_header += '\r';
    crlf_header += ch;
  }
  assert(profile_label::WithHeader(crlf_header + body, renamed_header) == renamed_header + body);
  const std::string edited = "# STFC profile label (display only)\n# Name: user-edited label\n[keep]\nvalue = 7\n";
  assert(profile_label::WithHeader(edited, header) == header + edited);

  const auto path = root / "profile.toml";
  assert(ReplaceConfigText(path, original));
  assert(ReplaceConfigText(path, labeled, original));
  assert(ReadConfigText(path) == labeled);
  const auto external = labeled + "\r\n[external]\r\nkeep = true\r\n";
  assert(ReplaceConfigText(path, external, labeled));
  assert(!ReplaceConfigText(path, renamed, labeled));
  assert(ReadConfigText(path) == external);
}

int main()
{
  ConfigSaveFixtureDirectory fixture;
  const auto&                root = fixture.Root();
  ProfileLabelCases(root);
  const auto        path  = root / "settings.toml";
  const std::string value = "quotes: \"'\\\n[unexpected]\nenabled = true\nUnicode: \xc3\xa9";
  toml::table       config{{"value", value}, {"enabled", false}};
  SaveConfigDocument(config, path, "# generated\n");
  auto parsed = toml::parse_file(path.string());
  assert(parsed["value"].value<std::string>() == value);
  assert(parsed.size() == 2);
  config.insert_or_assign("enabled", true);
  SaveConfigDocument(config, path);
  assert(toml::parse_file(path.string())["enabled"].value<bool>() == true);

  bool failed = false;
  try {
    SaveConfigDocument(config, path, "invalid = [\n");
  } catch (const std::exception&) {
    failed = true;
  }
  assert(failed);
  assert(toml::parse_file(path.string())["value"].value<std::string>() == value);

  const auto directory = root / "occupied";
  std::filesystem::create_directory(directory);
  failed = false;
  try {
    SaveConfigDocument(config, directory);
  } catch (const std::exception&) {
    failed = true;
  }
  assert(failed && std::filesystem::is_directory(directory));
#if _WIN32
  // A real sharing violation must leave the previous readable document intact.
  auto handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  assert(handle != INVALID_HANDLE_VALUE);
  failed = false;
  config.insert_or_assign("enabled", false);
  try {
    SaveConfigDocument(config, path);
  } catch (const std::exception&) {
    failed = true;
  }
  std::string startupError;
  assert(!SaveStartupConfigDocument(config, path, {}, startupError));
  assert(!startupError.empty());
  CloseHandle(handle);
  assert(failed);
  assert(toml::parse_file(path.string())["enabled"].value<bool>() == true);
  assert(SaveStartupConfigDocument(config, path, {}, startupError) && startupError.empty());
  assert(toml::parse_file(path.string())["enabled"].value<bool>() == false);
#else
  const auto mode = std::filesystem::perms::owner_read | std::filesystem::perms::owner_write;
  std::filesystem::permissions(path, mode);
  const auto link = root / "linked.toml";
  std::filesystem::create_symlink(path, link);
  config.insert_or_assign("enabled", false);
  SaveConfigDocument(config, link);
  assert(std::filesystem::is_symlink(link));
  assert(toml::parse_file(path.string())["enabled"].value<bool>() == false);
  assert(std::filesystem::status(path).permissions() == mode);
#endif
  for (const auto& entry : std::filesystem::directory_iterator(root)) {
    assert(entry.path().filename().string().find(".tmp-") == std::string::npos);
  }
  std::cout << "Config save fixtures passed\n";
}

// Owns the mod's file names and their directory, the command-line flags that change them, and moving files left by
// older releases.

#include "file.h"
#include "arguments.h"
#include "profile_label.h"
#include "profile_launch.h"

#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/spdlog.h>

#include <fstream>
#include <stdexcept>

#if __APPLE__
std::filesystem::path MacLibraryDirectory(); // file_macos.mm
#endif

namespace
{
constexpr std::string_view kDefaultConfig  = "community_patch_settings.toml";
constexpr std::string_view kDefaultVars    = "community_patch_runtime.vars";
constexpr std::string_view kDefaultLog     = "community_patch.log";
constexpr std::string_view kDefaultBattles = "patch_battlelogs_sent.json";
constexpr std::string_view kDefaultBattleAcks = "community_patch_battlelogs.json";

// Names used by older releases; "path" is their typo.
constexpr std::string_view kLegacyVars   = "community_path_runtime.vars";
constexpr std::string_view kLegacyParsed = "community_patch_settings_parsed.toml";

std::string           config_name, vars_name, log_name, battles_name, battle_acks_name, profile, profile_display_name;
const std::string     default_config{kDefaultConfig};
std::filesystem::path profile_path;
std::filesystem::path admitted_directory;
#ifdef _MODDBG
bool debug = true;
#else
bool debug = false;
#endif
bool trace = false;

std::string ToUtf8(const std::filesystem::path& path)
{
  const auto text = path.u8string();
  return {text.begin(), text.end()};
}

// Where the mod's files live: beside the -ccm profile, the macOS preferences folder, or the working directory.
std::filesystem::path Directory([[maybe_unused]] bool legacy = false)
{
  if (!admitted_directory.empty())
    return admitted_directory;
  if (!profile_path.empty())
    return profile_path.parent_path();
#if __APPLE__
  return MacLibraryDirectory() / "Preferences" / (legacy ? "com.tashcan.startrekpatch" : "com.stfcmod.startrekpatch");
#else
  return {};
#endif
}

// Settings used to live in com.tashcan.startrekpatch. Move that folder over once and leave a symlink and a note
// behind for anyone who still looks there.
void MigrateMacPreferences()
{
#if __APPLE__
  namespace fs         = std::filesystem;
  const auto file_path = File::Path(config_name);
  const auto new_dir   = file_path.parent_path();
  if (fs::exists(file_path) || fs::exists(new_dir))
    return;

  const auto old_dir  = Directory(true);
  const auto old_path = old_dir / config_name;
  if (!fs::is_regular_file(old_path))
    return;

  spdlog::info("moving settings from {} to {}", ToUtf8(old_dir), ToUtf8(new_dir));
  try {
    fs::rename(old_dir, new_dir);
    fs::create_directories(old_dir);
    fs::create_symlink(file_path, old_path);

    std::ofstream info(old_dir / "update-info.txt");
    info << "Your config has been moved!\n\n";
    info << "You can now find your config at " << file_path << "\n\n";
    info << "A symlink has been placed for your convenience, but it is generally recommended, that you use the new "
            "path and delete this directory going forward.";
  } catch (const std::exception& error) {
    spdlog::warn("could not move settings from {}: {}", ToUtf8(old_dir), error.what());
  }
#endif
}
} // namespace

namespace File
{
void Init()
{
  const auto& args        = ProcessArguments();
  bool        custom_seen = false;
  for (size_t i = 1; i < args.size(); ++i) {
    if (args[i] == "-debug")
      debug = true;
    else if (args[i] == "-trace")
      trace = true;
    else if (args[i] == "-ccm" && i + 1 < args.size()) {
      const auto& operand = args[++i];
      // Frozen launches use the first operand, including an empty one. Keep scanning later flags without
      // allowing another -ccm to replace that choice or interpreting its operand as a debug/trace flag.
      if (!custom_seen) {
        profile_path = FromUtf8(operand);
        custom_seen  = true;
      }
    }
  }

#if STFC_PROFILES_HOST
  if (profile_launch::Requested()) {
    admitted_directory = profile_launch::Directory();
    if (admitted_directory.empty() || !admitted_directory.is_absolute())
      throw std::runtime_error("The admitted profile directory is unavailable or not absolute.");
    config_name          = ToUtf8(admitted_directory / "config.toml");
    vars_name            = ToUtf8(admitted_directory / "runtime.toml");
    log_name             = ToUtf8(admitted_directory / "logs" / "community-mod.log");
    battles_name         = ToUtf8(admitted_directory / "logs" / "battles.log");
    battle_acks_name     = ToUtf8(admitted_directory / "battle-acks.json");
    profile              = profile_launch::Id();
    profile_display_name = profile_launch::DisplayName();
    return;
  }
#endif

  if (profile_path.empty()) {
    config_name  = kDefaultConfig;
    vars_name    = kDefaultVars;
    log_name     = kDefaultLog;
    battles_name = kDefaultBattles;
    battle_acks_name = kDefaultBattleAcks;
    return;
  }

  profile             = ToUtf8(profile_path.stem());
  auto with_extension = [](const char* extension) {
    return ToUtf8(std::filesystem::path(profile_path).replace_extension(extension));
  };
  config_name  = with_extension(".toml");
  vars_name    = with_extension(".vars");
  log_name     = with_extension(".log");
  battles_name = with_extension(".json");
  battle_acks_name = with_extension(".battlelogs.json");
}

const std::string& Config()
{ return config_name; }

const std::string& Vars()
{ return vars_name; }

const std::string& Log()
{ return log_name; }

const std::string& Battles()
{ return battles_name; }

const std::string& BattleAcks()
{ return battle_acks_name; }

const std::string& DefaultConfig()
{ return default_config; }

const std::string& Profile()
{ return profile; }
const std::string& ProfileDisplayName()
{ return profile_display_name; }
std::string ProfileHeader()
{ return admitted_directory.empty() ? std::string{} : profile_label::Header(profile_display_name, profile); }

bool HasAdmittedProfile()
{ return !admitted_directory.empty(); }
bool HasCustomNames()
{ return !profile_path.empty() || !admitted_directory.empty(); }

bool Debug()
{ return debug; }

bool Trace()
{ return trace; }

std::filesystem::path Path(std::string_view name, bool create_dir)
{
  // A log may be the first file opened. Migrate the existing macOS preferences
  // before creating the destination directory, otherwise migration sees that
  // new directory and deliberately leaves the legacy settings behind.
  if (create_dir)
    MigrateMacPreferences();
  const auto input = FromUtf8(name);
  const auto path  = input.is_absolute() ? input : Directory() / input.filename();
  if (create_dir && !path.parent_path().empty()) {
    std::error_code ignored;
    std::filesystem::create_directories(path.parent_path(), ignored);
  }
  // A -ccm profile path is already complete; joining an absolute path replaces the directory.
  return path;
}

std::filesystem::path FromUtf8(std::string_view text)
{ return std::u8string(text.begin(), text.end()); }

SessionLog OpenSessionLog(const std::filesystem::path& preferred, const std::optional<std::filesystem::path>& fallback)
{
  SessionLog result;
  const auto open = [&](const std::filesystem::path& selected) {
    try {
      const auto backup = [&](int index) {
        auto path = selected;
        path += "." + std::to_string(index);
        return path;
      };
      std::filesystem::remove(backup(5));
      for (int index = 4; index >= 1; --index)
        if (std::filesystem::exists(backup(index)))
          std::filesystem::rename(backup(index), backup(index + 1));
      if (std::filesystem::exists(selected))
        std::filesystem::rename(selected, backup(1));
    } catch (const std::filesystem::filesystem_error& error) {
      if (!result.rotation_error.empty())
        result.rotation_error += "; ";
      result.rotation_error += error.what();
    }
    return spdlog::basic_logger_mt("default", selected.native(), false);
  };
  try {
    result.logger = open(preferred);
  } catch (const spdlog::spdlog_ex& error) {
    if (!fallback)
      throw;
    result.open_error = error.what();
    try {
      result.logger = open(*fallback);
    } catch (const spdlog::spdlog_ex& fallback_error) {
      result.open_error += "; previous location also failed: ";
      result.open_error += fallback_error.what();
      result.logger = std::make_shared<spdlog::logger>("default");
    }
  }
  return result;
}

void MigrateLegacyFiles()
{
  MigrateMacPreferences();

  std::error_code ignored;
  std::filesystem::remove(Path(kLegacyVars), ignored);
  if (std::filesystem::remove(Path(kLegacyParsed), ignored))
    spdlog::info("removed {}, which older releases wrote", kLegacyParsed);
}
} // namespace File

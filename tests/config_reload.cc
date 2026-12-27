// Real reloads against an isolated filesystem boundary, including readers that outlive a settings replacement.
#include "config.h"
#include "config_save.h"
#include "config_save_fixture.h"
#include "file.h"
#include "keyboard_layout_test_host.h"
#include "profile_label.h"
#include "runtime_config_no_host.h"

#include <spdlog/spdlog.h>
#include <toml++/toml.h>

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <iterator>
#include <latch>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace
{
const ConfigSaveFixtureDirectory fixture_directory;
const auto                       directory   = fixture_directory.Root();
const std::string                config_name = "settings.toml", vars_name = "runtime.vars";
bool                             fail_vars                 = false;
bool                             named_profile             = false;
bool                             check_capture_before_read = false;
std::size_t                      expected_capture_count    = 0;
bool                             clear_snapshot_at_read    = false;
std::size_t                      vars_path_attempts        = 0;

void Check(bool ok, const char* message)
{
  if (!ok)
    throw std::runtime_error(message);
}
void Write(std::string_view settings)
{
  std::ofstream file(directory / config_name);
  file.exceptions(std::ios::failbit | std::ios::badbit);
  file << settings;
}
runtime_config::ReloadValue Temporary(const toml::table& baseline, std::string section, std::string key,
                                      runtime_config::ReloadScalar value, std::uint64_t token)
{
  runtime_config::ReloadValue result{std::move(section), std::move(key), std::move(value)};
  result.disk_baseline = runtime_config::ReadReloadDiskValue(baseline, result.section, result.key);
  result.intent_token  = token;
  return result;
}
} // namespace

namespace File
{
const std::string& Config()
{ return config_name; }
const std::string& DefaultConfig()
{ return config_name; }
const std::string& Vars()
{ return vars_name; }
std::filesystem::path FromUtf8(std::string_view text)
{ return std::u8string(text.begin(), text.end()); }
std::string ProfileHeader()
{ return named_profile ? profile_label::Header("Quasel \xc3\xa9", "0123456789abcdef0123456789abcdef") : std::string{}; }
std::filesystem::path Path(std::string_view name, bool)
{
  if (name == config_name && check_capture_before_read) {
    Check(runtime_config_fixture::CaptureCount() == expected_capture_count,
          "reload must capture protected values before resolving the primary file");
    check_capture_before_read = false;
    if (clear_snapshot_at_read) {
      // Simulate an acknowledgement arriving after CaptureReload. The current
      // reload must retain its independently owned pre-read protection.
      runtime_config_fixture::SetReloadSnapshot({});
      clear_snapshot_at_read = false;
    }
  }
  if (name == vars_name) {
    ++vars_path_attempts;
    if (fail_vars)
      throw std::runtime_error("runtime vars directory is unavailable");
  }
  return directory / name;
}
void MigrateLegacyFiles() {}
} // namespace File

namespace unity::Key
{
void ClearNavigationMouse() noexcept {}
bool TextInputOwnsEnter()
{ return false; }
bool IsInputFocused()
{ return false; }
bool Pressed(KeyCode)
{ return false; }
bool ModifierHeld(KeyCode)
{ return false; }
bool Down(KeyCode)
{ return false; }
bool IsModified()
{ return false; }
} // namespace unity::Key

// Each mode runs in its own process so it exercises the first real Config::Get,
// not a reset or alternate implementation of its startup decisions.
int StartupPrimaryCase(bool malformed)
{
  std::filesystem::create_directories(directory);
  int result = 0;
  try {
    const std::string original = "# SYNTHETIC invalid settings: keep these bytes\n"
                                 "[unrelated.plugin]\nunknown = \"preserve me\"\n[broken";
    std::string       original_bytes;
    if (malformed) {
      Write(original);
      // Write uses the host's text mode. Capture the actual preexisting bytes,
      // including Windows CRLF, rather than comparing disk bytes with LF source.
      std::ifstream before(directory / config_name, std::ios::binary);
      Check(before.is_open(), "malformed fixture primary was not written");
      original_bytes.assign(std::istreambuf_iterator<char>{before}, std::istreambuf_iterator<char>{});
    } else
      Check(!std::filesystem::exists(directory / config_name), "missing-primary fixture was not empty");

    Check(Config::Get().patches.uiscalehooks && Config::Sync::Get()->resolver_cache_ttl == 300,
          "startup did not activate the expected defaults");
    std::ifstream primary(directory / config_name, std::ios::binary);
    Check(primary.is_open(), "startup primary settings are unavailable");
    const std::string actual(std::istreambuf_iterator<char>{primary}, std::istreambuf_iterator<char>{});
    if (malformed) {
      Check(actual == original_bytes, "startup overwrote malformed primary bytes, unknown keys or comments");
    } else {
      Check(!named_profile || actual.starts_with(File::ProfileHeader()),
            "new named-profile primary did not contain its advisory label");
      const auto generated = toml::parse(actual);
      Check(generated["sync"]["resolver_cache_ttl"].value<int>() == 300,
            "missing-primary creation did not produce the expected valid defaults");
      Check(!generated.contains("keyboard_mapping"), "generated primary must not contain runtime keyboard diagnostics");
    }
    const auto vars = toml::parse_file((directory / vars_name).string());
    Check(!named_profile || ReadConfigText(directory / vars_name).starts_with(File::ProfileHeader()),
          "startup runtime output did not contain its named-profile label");
    Check(vars["sync"]["resolver_cache_ttl"].value<int>() == 300,
          "startup runtime vars did not contain the active defaults");
    Check(vars["keyboard_mapping"]["status"].value<std::string>() == "physical"
              && vars["keyboard_mapping"]["generation"].value<std::string>() == "0",
          "startup runtime vars did not include initial physical keyboard diagnostics");
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    result = 1;
  }
  if (!result)
    std::cout << "Config startup primary preservation passed: " << (malformed ? "malformed" : "missing") << '\n';
  return result;
}

int StartupWatcherCase()
{
  try {
    Write("[patches]\nuiscalehooks = false\n[graphics]\nui_scale = 1.25\n[shortcuts]\nquit = 'F1'\n");
    const auto path         = directory / config_name;
    const auto initial_time = std::filesystem::file_time_type::clock::now() - std::chrono::seconds(10);
    std::filesystem::last_write_time(path, initial_time);
    Check(Config::Get().graphics.ui_scale == 1.25f && Shortcut::Describe(Action::kQuit) == "F1",
          "startup watcher fixture activates its initial file");
    Write("# External edit before the first frame must remain byte-identical\n"
          "[patches]\nuiscalehooks = true\n[graphics]\nui_scale = 1.5\n[shortcuts]\nquit = 'F2'\n");
    std::filesystem::last_write_time(path, initial_time + std::chrono::seconds(3));
    std::ifstream     input(path, std::ios::binary);
    const std::string edited(std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{});
    input.close();
    Config::ReloadIfChanged();
    Check(Config::Get().graphics.ui_scale == 1.25f, "first poll keeps the stable-file debounce");
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    Config::ReloadIfChanged();
    Check(Config::Get().graphics.ui_scale == 1.5f && Shortcut::Describe(Action::kQuit) == "F2"
              && !Config::Get().patches.uiscalehooks,
          "an edit after initial loading but before the first frame is eventually applied without another edit");
    std::ifstream after(path, std::ios::binary);
    Check(std::string(std::istreambuf_iterator<char>{after}, std::istreambuf_iterator<char>{}) == edited,
          "automatic activation must not rewrite the externally edited primary");
    std::cout << "Startup-to-first-frame config edit reload passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}

int StartupProfileCase()
{
  try {
    named_profile = true;
    Write("# Keep this primary text and unrelated settings\n[graphics]\nui_scale = 1.25\n"
          "[unrelated.plugin]\nunknown = 'preserve exactly'\n");
    const auto path     = directory / config_name;
    const auto original = ReadConfigText(path);
    Check(Config::Get().graphics.ui_scale == 1.25f, "named startup did not activate the existing settings");
    const auto labeled = ReadConfigText(path);
    Check(labeled == File::ProfileHeader() + original, "named startup reserialized primary bytes or lost its label");
    Check(ReadConfigText(directory / vars_name).starts_with(File::ProfileHeader()),
          "generated runtime output did not contain its named-profile label");
    const auto stamp = std::filesystem::last_write_time(path);
    Config::ReloadIfChanged();
    Config::ReloadIfChanged();
    Check(ReadConfigText(path) == labeled && std::filesystem::last_write_time(path) == stamp,
          "unchanged labeled primary was rewritten by the watcher");
    Check(Config::Reload(), "named explicit reload failed");
    Check(ReadConfigText(path) == labeled && ReadConfigText(directory / vars_name).starts_with(File::ProfileHeader()),
          "runtime regeneration removed its label or rewrote primary settings");
    std::cout << "Named profile primary preservation and runtime labels passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}

void ManualTemporaryReloadCases()
{
  const auto        startup_scale     = Config::Startup().graphics.ui_scale;
  const auto        activation_before = Config::ActivationGeneration();
  const std::string baseline_text     = "[control]\nsave_settings=false\n"
                                        "[graphics]\nui_scale_menu=0.8\nui_scale=1.25\nloader_image='base.png'\n"
                                        "[ui]\nshow_player_cargo=true\n[shortcuts]\nquit='F2'\n"
                                        "[sync]\nresolver_cache_ttl=234\n";
  const auto        baseline          = toml::parse(baseline_text);
  const std::string manual_text       = "[control]\nsave_settings=false\n"
                                        "[graphics]\nui_scale_menu=0.0\nui_scale=0.3\nloader_image=''\n"
                                        "[ui]\nshow_player_cargo=false\n[shortcuts]\nquit='NONE'\n"
                                        "[sync]\nresolver_cache_ttl=345\n";
  runtime_config_fixture::Reset();
  runtime_config_fixture::SetReloadSnapshot({
      Temporary(baseline, "graphics", "ui_scale_menu", 1.5, 101),
      Temporary(baseline, "ui", "show_player_cargo", false, 102),
      Temporary(baseline, "graphics", "loader_image", std::string("temporary.png"), 103),
      Temporary(baseline, "shortcuts", "quit", std::string("F8"), 104),
      {"graphics", "ui_scale", 2.25}, // An ordinary pending/failed save stays unconditional.
  });
  bool committed_after_activation = false;
  runtime_config_fixture::SetCommitObserver([&](const toml::table& raw) {
    committed_after_activation = Config::Get().graphics.ui_scale_menu == 1.5f
                                 && raw["graphics"]["ui_scale_menu"].value<double>() == .8
                                 && Config::Sync::Get()->resolver_cache_ttl == 234;
  });
  Write(baseline_text);
  Check(Config::Reload() && committed_after_activation && runtime_config_fixture::CommitCount() == 1,
        "raw reload acceptance commits only after the actual candidate has activated");
  Check(Config::ActivationGeneration() == activation_before + 1 && Config::Startup().graphics.ui_scale == startup_scale,
        "accepted activation advances identity while the startup snapshot stays immutable");
  runtime_config_fixture::SetCommitObserver({});
  Check(Config::Get().graphics.ui_scale_menu == 1.5f && !Config::Get().ui.show_player_cargo
            && Config::Get().graphics.loader_image == "temporary.png"
            && Shortcut::Read(Action::kQuit).alternatives == std::vector<std::string>{"F8"}
            && Config::Get().graphics.ui_scale == 2.25f,
        "unchanged file keys preserve temporary settings and ordinary protection together");
  Check(runtime_config_fixture::AcceptedRaw()["graphics"]["ui_scale_menu"].value<double>() == .8
            && runtime_config_fixture::AcceptedRaw()["graphics"]["loader_image"].value<std::string>() == "base.png",
        "the acceptance boundary retains raw file values rather than temporary effective overlays");

  const auto accepted_before             = runtime_config_fixture::AcceptedRaw();
  const auto commits_before              = runtime_config_fixture::CommitCount();
  const auto generation_before_rejection = Config::ActivationGeneration();
  Write(manual_text);
  fail_vars = true;
  Check(!Config::Reload(), "runtime output failure rejects a manually superseding candidate");
  Check(Config::ActivationGeneration() == generation_before_rejection,
        "rejected reload cannot invalidate editor activation identity");
  fail_vars = false;
  Check(runtime_config_fixture::CommitCount() == commits_before
            && runtime_config_fixture::AcceptedRaw() == accepted_before && Config::Get().graphics.ui_scale_menu == 1.5f,
        "failed output cannot retire temporary intentions or advance the accepted raw baseline");
  runtime_config_fixture::SetPrepareFailure(true);
  const auto output_before_prepare_failure = vars_path_attempts;
  Check(!Config::Reload() && vars_path_attempts == output_before_prepare_failure
            && runtime_config_fixture::CommitCount() == commits_before,
        "acceptance preparation failure occurs before output and activation");
  runtime_config_fixture::SetPrepareFailure(false);
  Write("[broken");
  const auto prepares_before_invalid = runtime_config_fixture::PrepareCount();
  Check(!Config::Reload() && runtime_config_fixture::PrepareCount() == prepares_before_invalid
            && runtime_config_fixture::CommitCount() == commits_before
            && runtime_config_fixture::AcceptedRaw() == accepted_before,
        "malformed input does not prepare or commit external adoption");
  Write(baseline_text);
  Check(Config::Reload() && Config::Get().graphics.ui_scale_menu == 1.5f,
        "a failed manual edit cannot remove protection from the following unrelated reload");

  Write(manual_text);
  const auto manual_bytes = ReadConfigText(directory / config_name);
  Check(Config::Reload() && Config::Get().graphics.ui_scale_menu == 0.0f && !Config::Get().ui.show_player_cargo
            && Config::Get().graphics.loader_image.empty() && Shortcut::Read(Action::kQuit).alternatives.empty()
            && Config::Get().graphics.ui_scale == 2.25f,
        "explicit zero/false/empty/NONE values replace temporary keys while ordinary pending protection remains");
  Check(ReadConfigText(directory / config_name) == manual_bytes
            && runtime_config_fixture::AcceptedRaw()["shortcuts"]["quit"].value<std::string>() == "NONE",
        "manual adoption leaves primary bytes intact and records the unmodified incoming TOML");
  Write(baseline_text);
  Check(Config::Reload() && Config::Get().graphics.ui_scale_menu == .8f && Config::Get().ui.show_player_cargo
            && Config::Get().graphics.loader_image == "base.png"
            && Shortcut::Read(Action::kQuit).alternatives == std::vector<std::string>{"F2"},
        "successfully superseded temporary intentions cannot revive when the file is changed back");

  runtime_config_fixture::SetReloadSnapshot({Temporary(baseline, "graphics", "ui_scale_menu", 1.75, 201),
                                             Temporary(baseline, "ui", "show_player_cargo", false, 202)});
  Write("[control]\nsave_settings=false\n[graphics]\nui_scale=1.25\n[ui]\nshow_player_cargo=true\n");
  Check(Config::Reload() && Config::Get().graphics.ui_scale_menu == 0.0f && !Config::Get().ui.show_player_cargo,
        "deleting one file key restores its parsed default without discarding another unchanged temporary value");

  runtime_config_fixture::SetReloadSnapshot({Temporary(baseline, "graphics", "ui_scale_menu", 1.5, 301)});
  runtime_config_fixture::SetCommitObserver([&](const toml::table& raw) {
    Config::Get().graphics.ui_scale_menu = 2.0f;
    runtime_config_fixture::SetReloadSnapshot({Temporary(raw, "graphics", "ui_scale_menu", 2.0, 302)});
  });
  Write(manual_text);
  Check(Config::Reload() && Config::Get().graphics.ui_scale_menu == 2.0f,
        "a newer owner intention can survive acceptance of an older captured intention");
  runtime_config_fixture::SetCommitObserver({});
  Check(Config::Reload() && Config::Get().graphics.ui_scale_menu == 2.0f,
        "committing an old plan cannot retire the newer intention's reload protection");

  // Exercise the actual watcher, not a direct Reload retry. Busy storage can
  // finish without changing the file timestamp (for example after a conflict).
  runtime_config_fixture::SetReloadSnapshot({});
  const auto previous_menu = Config::Get().graphics.ui_scale_menu;
  const auto watcher_path  = directory / config_name;
  Write("[control]\nsave_settings=false\n[graphics]\nui_scale_menu=0.65\n");
  const auto watcher_time = std::filesystem::file_time_type::clock::now() + std::chrono::seconds(5);
  std::filesystem::last_write_time(watcher_path, watcher_time);
  const auto watcher_bytes = ReadConfigText(watcher_path);
  const auto busy_prepares = runtime_config_fixture::PrepareCount();
  const auto busy_commits  = runtime_config_fixture::CommitCount();
  runtime_config_fixture::SetPrepareDeferred(true);
  const auto tick = [] {
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    Config::ReloadIfChanged();
  };
  for (int pass = 0; pass < 4 && runtime_config_fixture::PrepareCount() == busy_prepares; ++pass)
    tick();
  Check(runtime_config_fixture::PrepareCount() > busy_prepares && runtime_config_fixture::CommitCount() == busy_commits
            && Config::Get().graphics.ui_scale_menu == previous_menu,
        "a busy acceptance defers the actual watcher before activation and commit");
  runtime_config_fixture::SetPrepareDeferred(false);
  for (int pass = 0; pass < 4 && Config::Get().graphics.ui_scale_menu != .65f; ++pass)
    tick();
  Check(Config::Get().graphics.ui_scale_menu == .65f && runtime_config_fixture::CommitCount() > busy_commits
            && std::filesystem::last_write_time(watcher_path) == watcher_time
            && ReadConfigText(watcher_path) == watcher_bytes,
        "a transient busy watcher rejection retries without requiring another edit or timestamp change");
  runtime_config_fixture::Reset();

  const auto load_tracker = [&](const std::string& text, EventTrackerStyle style) {
    Write(text);
    Check(Config::Reload() && Config::Get().ui.event_tracker_style == style
              && Config::Get().ui.event_tracker_skin == EventTrackerSkin::kGreen,
          "legacy tracker values activate the expected style with Green");
    tick();
  };
  using Saves = std::vector<std::pair<std::string, std::string>>;
  load_tracker("[ui]\nevent_tracker_style='slim'\nevent_tracker_skin='PhD'\n", EventTrackerStyle::kSlim);
  Check(runtime_config_fixture::SavedSettings() == Saves{{"ui.event_tracker_skin", "green"}},
        "non-card users keep their style and only migrate the skin");
  runtime_config_fixture::Reset();
  load_tracker("[ui]\nevent_tracker_style='cards'\nevent_tracker_skin='phdx'\n", EventTrackerStyle::kPhD);
  Check(runtime_config_fixture::SavedSettings() == Saves{{"ui.event_tracker_style", "phd"}},
        "migrate the legacy card style before changing the skin");
  load_tracker("[ui]\nevent_tracker_style='phd'\nevent_tracker_skin='phdx'\n", EventTrackerStyle::kPhD);
  load_tracker("[ui]\nevent_tracker_style='phd'\nevent_tracker_skin='green'\n", EventTrackerStyle::kPhD);
  Check(runtime_config_fixture::SavedSettings()
            == Saves{{"ui.event_tracker_style", "phd"}, {"ui.event_tracker_skin", "green"}},
        "the second save only changes the skin and the migrated file needs no more edits");
  runtime_config_fixture::Reset();
  load_tracker("[control]\nsave_settings=false\n[ui]\nevent_tracker_skin='phd'\n", EventTrackerStyle::kPhD);
  Check(runtime_config_fixture::SavedSettings().empty(), "turning off saves keeps the fallback temporary");
  runtime_config_fixture::SetReloadSnapshot({{"ui", "event_tracker_style", std::string("slim")}});
  load_tracker("[ui]\nevent_tracker_style='cards'\nevent_tracker_skin='phd'\n", EventTrackerStyle::kSlim);
  Check(runtime_config_fixture::SavedSettings().empty(), "a temporary style cannot migrate a saved skin");
  runtime_config_fixture::Reset();
}

int main(int argc, char** argv)
{
  if (argc == 2
      && (std::string_view(argv[1]) == "startup-profile-invalid-primary"
          || std::string_view(argv[1]) == "startup-profile-missing-primary")) {
    spdlog::set_level(spdlog::level::off);
    named_profile = true;
    return StartupPrimaryCase(std::string_view(argv[1]) == "startup-profile-invalid-primary");
  }
  if (argc == 2 && std::string_view(argv[1]) == "startup-profile-label") {
    spdlog::set_level(spdlog::level::off);
    return StartupProfileCase();
  }
  if (argc == 2 && std::string_view(argv[1]) == "startup-before-first-poll") {
    spdlog::set_level(spdlog::level::off);
    return StartupWatcherCase();
  }
  const bool fail_startup_output = argc == 2 && std::string_view(argv[1]) == "startup-output-failure";
  const bool malformed_primary   = argc == 2 && std::string_view(argv[1]) == "startup-invalid-primary";
  const bool missing_primary     = argc == 2 && std::string_view(argv[1]) == "startup-missing-primary";
  if (argc != 1 && !fail_startup_output && !malformed_primary && !missing_primary) {
    std::cerr << "pass no arguments, startup-output-failure, startup-invalid-primary or startup-missing-primary\n";
    return 1;
  }
  spdlog::set_level(spdlog::level::off);
  if (malformed_primary || missing_primary)
    return StartupPrimaryCase(malformed_primary);
  std::filesystem::create_directories(directory);
  int result = 0;
  try {
    Write(R"(
      # SYNTHETIC primary settings: startup output must not rewrite this text.
      [patches]
      uiscalehooks = false
      abilitybuttonrecoveryhooks = false
      [shortcuts]
      quit = "F1"
      [sync]
      resolver_cache_ttl = 123
      [sync.targets.test]
      url = "https://example.invalid"
      token = "original"
      resources = true
      [unrelated.plugin]
      unknown = "preserve this key and comment"
    )");
    const auto read_primary = [] {
      std::ifstream file(directory / config_name, std::ios::binary);
      Check(file.is_open(), "could not read the synthetic primary settings");
      return std::string(std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{});
    };
    const auto primary_before = read_primary();
    fail_vars                 = fail_startup_output;
    Check(!Config::Get().patches.uiscalehooks && !Config::Get().patches.abilitybuttonrecoveryhooks
              && Shortcut::Describe(Action::kQuit) == "F1",
          "startup activation");
    fail_vars = false;
    Check(read_primary() == primary_before, "startup rewrote existing primary settings, unknown keys or comments");
    Check(!runtime_config_fixture::AcceptedRaw().contains("control")
              && runtime_config_fixture::AcceptedRaw()["sync"]["resolver_cache_ttl"].value<int>() == 123,
          "startup acceptance receives the raw primary rather than a generated effective/default table");
    if (fail_startup_output) {
      Check(!std::filesystem::exists(directory / vars_name),
            "startup output failure unexpectedly created a runtime-vars file");
      Config::ReloadIfChanged();
      const auto retried = toml::parse_file((directory / vars_name).string());
      Check(retried["sync"]["resolver_cache_ttl"].value<int>() == 123
                && retried["keyboard_mapping"]["status"].value<std::string>() == "physical",
            "startup vars failure must retry from the activated settings");
      Check(read_primary() == primary_before, "runtime vars retry rewrote the primary settings");
    }
    auto                              first   = Config::Sync::Get();
    std::weak_ptr<const Config::Sync> retired = first;
    std::latch                        captured(1);
    bool                              reader_ok = false;
    // This reader spans every reload below and must keep its original settings throughout.
    std::jthread reader([snapshot = std::move(first), &captured, &reader_ok](std::stop_token stop) {
      std::mutex                  mutex;
      std::condition_variable_any ready;
      std::unique_lock            lock(mutex);
      captured.count_down();
      ready.wait(lock, stop, [] { return false; });
      reader_ok = snapshot->resolver_cache_ttl == 123 && snapshot->options.resources
                  && snapshot->targets.at("test").token == "original";
    });
    captured.wait();
    bool reloads_ok = true;
    for (int i = 0; i < 20; ++i) {
      std::weak_ptr<const Config::Sync> previous = Config::Sync::Get();
      Write(std::format("[patches]\nuiscalehooks = true\n[shortcuts]\nquit = \"F2\"\n[sync]\nresolver_cache_ttl = {}\n"
                        "[local_export]\naccount = true\nfolder = 'PhD Data/{}'",
                        200 + i, i));
      reloads_ok &= Config::Reload();
      reloads_ok &= Config::Sync::Get()->resolver_cache_ttl == 200 + i;
      const auto sync = Config::Sync::Get();
      reloads_ok &=
          sync->local.account && sync->local.Directory(directory) == directory / "PhD Data" / std::to_string(i);
      if (i != 0)
        reloads_ok &= previous.expired();
    }
    const bool reader_retained = !retired.expired();
    reader.request_stop();
    reader.join();
    Check(reloads_ok, "reloads replace snapshots and reclaim unreferenced settings");
    Check(reader_retained && reader_ok && retired.expired(), "an old snapshot lives exactly as long as its reader");
    Check(!Config::Get().patches.uiscalehooks && !Config::Get().patches.abilitybuttonrecoveryhooks
              && Shortcut::Describe(Action::kQuit) == "F2",
          "reload activates bindings but preserves startup hook groups");
    const auto current  = Config::Sync::Get();
    const auto ui_scale = Config::Get().graphics.ui_scale;
    Write("[shortcuts]\nquit = \"F3\"\n[sync]\nresolver_cache_ttl = 999\n[graphics]\nui_scale = 2.0");
    fail_vars = true;
    Check(!Config::Reload(), "a filesystem preparation failure rejects the reload");
    fail_vars = false;
    Check(Config::Sync::Get() == current && Shortcut::Describe(Action::kQuit) == "F2"
              && Config::Get().graphics.ui_scale == ui_scale,
          "a rejected reload changes neither settings, snapshots nor bindings");
    Write("[broken");
    Check(!Config::Reload() && Config::Sync::Get() == current && Shortcut::Describe(Action::kQuit) == "F2",
          "invalid TOML preserves the current settings");

    // The native owner decides which intents are unacknowledged. This fixture
    // supplies that boundary deterministically and exercises the real reload
    // consumer without starting a writer, frame hook or game runtime.
    Write("# SYNTHETIC external edit; reload must not rewrite primary bytes\n"
          "[graphics]\nui_scale = 0.5\n[ui]\nshow_player_cargo = false\n"
          "[shortcuts]\nquit = \"F3\"\n[sync]\nresolver_cache_ttl = 777\n");
    const auto protected_primary = read_primary();
    runtime_config_fixture::SetReloadSnapshot({{"graphics", "ui_scale", 1.5}, {"ui", "show_player_cargo", true}});
    expected_capture_count    = runtime_config_fixture::CaptureCount() + 1;
    check_capture_before_read = true;
    clear_snapshot_at_read    = true;
    Check(Config::Reload(), "protected session values must allow an otherwise valid reload");
    Check(!check_capture_before_read && !clear_snapshot_at_read,
          "reload did not reach the expected primary read boundary");
    Check(Config::Get().graphics.ui_scale == 1.5f && Config::Get().ui.show_player_cargo,
          "completion during the read must not discard the pre-read protected values");
    Check(Config::Sync::Get()->resolver_cache_ttl == 777 && Shortcut::Describe(Action::kQuit) == "F3",
          "unrelated external keys must still activate alongside protected values");
    Check(read_primary() == protected_primary, "session overlay must not rewrite the primary file");

    // The next snapshot is empty: an acknowledgement observed before this read
    // allows an external value to flow. It does not alter a writer baseline.
    Check(Config::Reload(), "acknowledged values must allow the following reload");
    Check(Config::Get().graphics.ui_scale == 0.5f && !Config::Get().ui.show_player_cargo,
          "an empty protection snapshot must preserve false and external values");

    const auto acknowledged = Config::Sync::Get();
    Write("[graphics]\nui_scale = 2.5\n[shortcuts]\nquit = \"F4\"\n[sync]\nresolver_cache_ttl = 888\n");
    runtime_config_fixture::SetCaptureFailure(true);
    Check(!Config::Reload(), "protection acquisition failure must reject rather than erase session values");
    runtime_config_fixture::SetCaptureFailure(false);
    Check(Config::Sync::Get() == acknowledged && Config::Get().graphics.ui_scale == 0.5f
              && Shortcut::Describe(Action::kQuit) == "F3",
          "capture failure must leave all activated state and bindings unchanged");

    runtime_config_fixture::SetReloadSnapshot({{"ui", "show_player_cargo", true}});
    Write("ui = false\n[graphics]\nui_scale = 3.0\n[sync]\nresolver_cache_ttl = 999\n");
    Check(!Config::Reload() && Config::Sync::Get() == acknowledged && Config::Get().graphics.ui_scale == 0.5f
              && Shortcut::Describe(Action::kQuit) == "F3",
          "an incompatible section must reject the reload without overwriting or dropping protection");
    runtime_config_fixture::Reset();

    if (!fail_startup_output) {
      Write("# SYNTHETIC accepted keyboard settings\n[control]\nkeyboard_layout_mode = 'layout'\n"
            "[graphics]\nui_scale = 1.25\n[shortcuts]\nquit = 'F5'\n[sync]\nresolver_cache_ttl = 456\n");
      const auto keyboard_primary = read_primary();
      Check(Config::Reload(), "keyboard configuration must activate");
      auto vars = toml::parse_file((directory / vars_name).string());
      Check(vars["keyboard_mapping"]["status"].value<std::string>() == "pending",
            "accepted layout mode must publish pending diagnostics before a native query");
      const auto  before_parse        = keyboard_layout::ReadDiagnostics();
      const auto  writes_before_parse = vars_path_attempts;
      toml::table unaccepted_effective;
      const auto  unaccepted =
          Config::Parse(toml::parse("[control]\nkeyboard_layout_mode = 'physical'"), unaccepted_effective, false);
      Check(unaccepted->control.keyboard_layout_mode == "physical"
                && keyboard_layout::ReadDiagnostics().generation == before_parse.generation
                && vars_path_attempts == writes_before_parse && !unaccepted_effective.contains("keyboard_mapping"),
            "parsing a candidate must not change keyboard state or write diagnostic output");

      const auto tick = [] {
        // Exercise the production settings cadence without adding a second clock or vars owner.
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        Config::ReloadIfChanged();
      };
      keyboard_layout::fixture::PublishDiagnostics("US", "resolved", "layout_lookup");
      const auto writes_before_read = vars_path_attempts;
      (void)keyboard_layout::ReadDiagnostics();
      (void)keyboard_layout::DescribeChord(unity::KeyCode::A);
      Check(vars_path_attempts == writes_before_read, "input and diagnostic queries must not perform file I/O");
      tick();
      vars                           = toml::parse_file((directory / vars_name).string());
      const auto american_generation = vars["keyboard_mapping"]["generation"].value<std::string>();
      Check(vars["keyboard_mapping"]["layout"].value<std::string>() == "US"
                && vars["keyboard_mapping"]["status"].value<std::string>() == "resolved"
                && vars["keyboard_mapping"]["reason"].value<std::string>() == "layout_lookup",
            "the settings check must publish the completed native observation");
      const auto writes_while_quiet = vars_path_attempts;
      tick();
      Check(vars_path_attempts == writes_while_quiet, "unchanged generations must not rewrite runtime vars");

      keyboard_layout::fixture::PublishDiagnostics("German", "resolved", "layout_lookup");
      fail_vars = true;
      tick();
      fail_vars = false;
      vars      = toml::parse_file((directory / vars_name).string());
      Check(vars["keyboard_mapping"]["layout"].value<std::string>() == "US"
                && vars["keyboard_mapping"]["generation"].value<std::string>() == american_generation,
            "failed diagnostic output must preserve the last complete vars document");
      tick();
      vars = toml::parse_file((directory / vars_name).string());
      Check(vars["keyboard_mapping"]["layout"].value<std::string>() == "German"
                && std::stoull(vars["keyboard_mapping"]["generation"].value_or(std::string{}))
                       > std::stoull(american_generation.value_or(std::string{})),
            "failed writes must not acknowledge a resolved to resolved layout change");
      Check(vars["graphics"]["ui_scale"].value<double>() == 1.25
                && vars["sync"]["resolver_cache_ttl"].value<int>() == 456
                && vars["patches"]["uiscalehooks"].value<bool>() == false && read_primary() == keyboard_primary,
            "diagnostic refresh must preserve accepted effective settings and all primary bytes");

      Write("# SYNTHETIC rejected candidate\n[control]\nkeyboard_layout_mode = 'physical'\n"
            "[graphics]\nui_scale = 4.5\n[sync]\nresolver_cache_ttl = 999\n");
      const auto rejected_primary = read_primary();
      fail_vars                   = true;
      Check(!Config::Reload(), "failed vars output must still reject a configuration reload");
      fail_vars = false;
      keyboard_layout::fixture::PublishDiagnostics("French", "partial", "unresolved_keys_disabled");
      tick();
      vars = toml::parse_file((directory / vars_name).string());
      Check(vars["keyboard_mapping"]["layout"].value<std::string>() == "French"
                && vars["keyboard_mapping"]["status"].value<std::string>() == "partial"
                && vars["graphics"]["ui_scale"].value<double>() == 1.25
                && vars["sync"]["resolver_cache_ttl"].value<int>() == 456
                && Config::Get().control.keyboard_layout_mode == "layout" && read_primary() == rejected_primary,
            "diagnostic refresh must use accepted settings after a rejected reload without editing the primary");
    }
    ManualTemporaryReloadCases();
    // Accepted queue-policy transitions retire correlations even if no native queue callback ran while off.
    // This exercises production Config::Reload/Activate; only the reset sink is substituted.
    runtime_config_fixture::SetReloadSnapshot({});
    Write("[control]\nqueue_enabled = true\nkirshara_fixes = true\n");
    Check(Config::Reload(), "establish enabled queue policy");
    const auto queue_resets = runtime_config_fixture::QueueResetCount();
    Write("[control]\nqueue_enabled = false\nkirshara_fixes = true\n");
    Check(Config::Reload() && runtime_config_fixture::QueueResetCount() == queue_resets + 1,
          "accepted queue disable must retire correlations");
    Write("[control]\nqueue_enabled = false\nkirshara_fixes = true\n[graphics]\nui_scale = 1.5\n");
    Check(Config::Reload() && runtime_config_fixture::QueueResetCount() == queue_resets + 1,
          "unrelated accepted changes must not retire queue correlations");
    Write("[control]\nqueue_enabled = true\nkirshara_fixes = true\n");
    fail_vars = true;
    Check(!Config::Reload() && runtime_config_fixture::QueueResetCount() == queue_resets + 1,
          "rejected reload cannot reset correlations or activate a new queue policy");
    fail_vars = false;
    Check(Config::Reload() && runtime_config_fixture::QueueResetCount() == queue_resets + 2,
          "accepted queue re-enable retires old correlations");
    Write("[control]\nqueue_enabled = true\nkirshara_fixes = false\n");
    Check(Config::Reload() && runtime_config_fixture::QueueResetCount() == queue_resets + 3,
          "accepted protection disable retires correlations");
    Write("[control]\nqueue_enabled = true\nkirshara_fixes = true\n");
    Check(Config::Reload() && runtime_config_fixture::QueueResetCount() == queue_resets + 4,
          "accepted protection re-enable retires correlations");

    // Reload real TOML in the disposable fixture, without an uploader or a game account.
    const auto activate = [&](std::string_view extra) {
      Write(std::string("[sync]\nurl='https://legacy.invalid'\ntoken='legacy-secret'\nofficers=true\n") +
            std::string(extra));
      const auto saved = read_primary();
      Check(Config::Reload() && read_primary() == saved, "reading destination restrictions leaves the source unchanged");
      return Config::Sync::Get();
    };
    for (const auto value : {"true", "'false'", "0"}) {
      const auto paused = activate(std::string("[sync.targets.second]\nurl='https://second.invalid'\ntoken='other'\n"
                                               "[sync.targets.default]\nurl='https://paused.invalid'\ntoken='short'\npaused=")
                                   + value);
      Check(paused->targets.size() == 1 && paused->targets.contains("second"),
            "a paused or malformed default blocks legacy fallback without pausing other destinations");
      Check(activate(std::string("[sync.legacy]\npaused=") + value)->targets.empty(),
            "a legacy pause or malformed pause stays closed");
    }
    Check(activate("legacy=42")->targets.empty(), "a malformed legacy section cannot enable uploads");
    const auto limited = activate("[sync.legacy]\npaused=false\nofficers=false\nmissions=true");
    Check(!limited->options.officers && limited->options.missions && limited->targets.contains("default"),
          "legacy category restrictions override shared defaults");
    const auto active = activate("[sync.legacy]\npaused=true\n[sync.targets.default]\nurl='https://explicit.invalid'\n"
                                 "token='explicit'\npaused=false");
    Check(active->targets.at("default").token == "explicit", "an active explicit default still wins");
    const auto redacted = toml::parse_file((directory / vars_name).string());
    Check(redacted["sync"]["targets"]["default"]["token"].value<std::string>() == "",
          "generated settings do not contain destination tokens");
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    result = 1;
  }
  if (!result)
    std::cout << "config reload tests passed\n";
  return result;
}

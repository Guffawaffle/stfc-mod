#define CONFIG_RUNTIME_TEST "runtime_config_disk_fixture.h"
#include "../src/mod/runtime_config.cc"
#include "config_save.h"
#include "config_save_fixture.h"
#include "runtime_config.h"
#include "settings/persisted_setting.h"
#include <cassert>
#include <fstream>
#include <iostream>

namespace
{
std::mutex              disk_gate_mutex;
std::condition_variable disk_gate_cv;
bool                    disk_gate_armed = false, disk_gate_entered = false, disk_gate_released = false;
void                    ArmDiskGate()
{
  std::lock_guard lock(disk_gate_mutex);
  disk_gate_armed   = true;
  disk_gate_entered = disk_gate_released = false;
}
void AwaitDiskGate()
{
  std::unique_lock lock(disk_gate_mutex);
  assert(disk_gate_cv.wait_for(lock, std::chrono::seconds(5), [] { return disk_gate_entered; }));
}
void ReleaseDiskGate()
{
  std::lock_guard lock(disk_gate_mutex);
  disk_gate_released = true;
  disk_gate_cv.notify_all();
}
config_edit::Outcome FixtureDiskSave(config_edit::TomlEditor& editor, const std::filesystem::path& path,
                                     const config_edit::Request& request)
{
  {
    std::unique_lock lock(disk_gate_mutex);
    if (disk_gate_armed) {
      disk_gate_armed   = false;
      disk_gate_entered = true;
      disk_gate_cv.notify_all();
      if (!disk_gate_cv.wait_for(lock, std::chrono::seconds(5), [] { return disk_gate_released; }))
        throw std::runtime_error("fixture save gate timed out");
    }
  }
  return editor.Save(path, request); // Actual editor and checked filesystem commit.
}
} // namespace
#define CONFIG_EDIT_SAVE(editor, path, request) FixtureDiskSave(editor, path, request)
#include "../src/mod/runtime_config_writer.cc"

namespace
{
using namespace mod_settings;
unsigned                disk_quit_callbacks = 0;
template <class T> void Wait(ValueSetting<T>& setting, SaveState desired)
{
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (setting.save_status().state == SaveState::Pending) {
    assert(std::chrono::steady_clock::now() < deadline);
    std::this_thread::yield();
  }
  assert(setting.save_status().state == desired);
}
ValueDefinition<bool> Definition(bool& live)
{
  return PersistedDefinition<bool>({"preset-toggle", "Reorder officer presets",
                                    [&] { return ValueReadResult<bool>::Known(live, 1); },
                                    [&](bool value, std::uint64_t generation) {
                                      if (generation != 1)
                                        return ApplyResult::Rejected;
                                      live = value;
                                      return ApplyResult::Applied;
                                    }},
                                   {"ui", "allow_officer_preset_reordering", "fixture only", "", ApplyTiming::Live},
                                   false, std::chrono::milliseconds(20));
}
void ResetAdapter(config_edit::RuntimeConfigWriter& disk, const toml::table& raw)
{
  writer    = &disk;
  available = true;
  owner     = CurrentThreadToken();
  requested_settings.clear();
  unavailable_settings.clear();
  registered_settings.clear();
  accepted_raw_values.reset();
  accepted_raw_acknowledgements.reset();
  next_intent_token     = 0;
  protection_incomplete = persistence_unavailable = false;
  draining = stopped = resume = forcing = false;
  vote                                  = 0;
  Config::Get().control.save_settings   = true;
  const auto seed                       = runtime_config::PrepareReloadAcceptance(raw, runtime_config::CaptureReload());
  assert(seed && runtime_config::CommitReloadAcceptance(seed));
}
} // namespace

int main()
{
  ConfigSaveFixtureDirectory fixture;
  const auto                 path = fixture.Root() / "fixture.toml";
  const std::string          initial =
      "# preserve me\n[ui]\nallow_officer_preset_reordering = false # user comment\nother = 'untouched'\n";
  {
    std::ofstream file(path, std::ios::binary);
    file << initial;
  }
  {
    config_edit::RuntimeConfigWriter disk(path);
    ResetAdapter(disk, toml::parse_file(path.string()));
    // CONFIG_RUNTIME_TEST substitutes Config's native startup acquisition.
    // Seed its actual parsed startup value before idempotent UI registration.
    const auto parsed = toml::parse_file(path.string());
    bool       live   = parsed["ui"]["allow_officer_preset_reordering"].value<bool>().value();
    assert(disk.Register("ui", "allow_officer_preset_reordering", live));
    ValueSetting<bool> setting(Definition(live));
    assert(setting.Observe().state.value == false && ReadConfigText(path) == initial);
    ArmDiskGate();
    const auto changed = setting.SetFromUser(true, setting.Observe());
    assert(changed.outcome == Outcome::AppliedVerified && live);
    AwaitDiskGate();
    assert(setting.save_status().state == SaveState::Pending);
    assert(!runtime_config::CaptureReload().empty());
    ReleaseDiskGate();
    Wait(setting, SaveState::Saved);
    const auto saved = ReadConfigText(path);
    assert(saved.find("# preserve me") != std::string::npos && saved.find("# user comment") != std::string::npos);
    assert(saved.find("other = 'untouched'") != std::string::npos);
    assert(toml::parse(saved)["ui"]["allow_officer_preset_reordering"].value<bool>() == true);
    assert(runtime_config::CaptureReload().empty());

    // Preparing/canceling a reset does not touch the live preference or disk.
    {
      const auto cancelled = PrepareReset(setting);
      assert(cancelled.current());
    }
    assert(live && ReadConfigText(path) == saved);
    const auto stale_reset = PrepareReset(setting);
    setting.InvalidateSession();
    assert(!stale_reset.current() && !stale_reset.apply() && live && ReadConfigText(path) == saved);
    const auto reset = PrepareReset(setting);

    // A conflicting external edit must not be overwritten or turn a verified
    // reset into a false successful disk-save claim.
    ReplaceConfigText(path, "# external\n[ui]\nallow_officer_preset_reordering = 'external'\nother=42\n");
    assert(reset.current() && reset.apply() && !live);
    Wait(setting, SaveState::Conflict);
    assert(toml::parse(ReadConfigText(path))["ui"]["allow_officer_preset_reordering"].value<std::string>()
           == "external");
    assert(!runtime_config::CaptureReload().empty());
    // Restore the last acknowledged disk value explicitly, then retry the
    // same accepted intent. Registration never silently rebases a conflict.
    ReplaceConfigText(path, saved);
    assert(setting.RetrySave(setting.Observe()).outcome == Outcome::Unchanged);
    Wait(setting, SaveState::Saved);
    ArmDiskGate();
    assert(setting.SetFromUser(true, setting.Observe()).outcome == Outcome::AppliedVerified);
    AwaitDiskGate();
    assert(setting.save_status().state == SaveState::Pending);
    request_quit = [](int) { ++disk_quit_callbacks; };
    // Quit admission/drain runs through the actual adapter; the native quit
    // callback and separate state worker alone are controlled by the fixture.
    assert(!WantsQuit([] { return true; }));
    ReleaseDiskGate();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!stopped) {
      assert(std::chrono::steady_clock::now() < deadline);
      Update();
      std::this_thread::yield();
    }
    assert(disk_quit_callbacks == 1 && setting.save_status().state == SaveState::Saved);
    writer = nullptr;
  }
  // Recreate the disk owner and model from the saved file: reopening is not a
  // successful read from the previous owner's in-memory state.
  {
    config_edit::RuntimeConfigWriter disk(path);
    ResetAdapter(disk, toml::parse_file(path.string()));
    bool live = toml::parse_file(path.string())["ui"]["allow_officer_preset_reordering"].value<bool>().value();
    assert(live && disk.Register("ui", "allow_officer_preset_reordering", live));
    ValueSetting<bool> reopened(Definition(live));
    assert(reopened.Observe().state.value == true);
    assert(reopened.SetFromUser(false, reopened.Observe()).outcome == Outcome::AppliedVerified);
    Wait(reopened, SaveState::Saved);
    writer = nullptr;
  }
  assert(toml::parse(ReadConfigText(path))["ui"]["allow_officer_preset_reordering"].value<bool>() == false);
  {
    config_edit::RuntimeConfigWriter disk(path);
    ResetAdapter(disk, toml::parse_file(path.string()));
    assert(disk.Register("control", "save_settings", {})); // The existing file has no explicit save-mode key.
    assert(disk.Register("ui", "allow_officer_preset_reordering", false));
    ValueSetting<bool> mode(
        PersistedDefinition<bool>({"save-mode", "Save changes to TOML",
                                   [] { return ValueReadResult<bool>::Known(Config::Get().control.save_settings, 1); },
                                   [](bool value, std::uint64_t generation) {
                                     if (generation != 1)
                                       return ApplyResult::Rejected;
                                     Config::Get().control.save_settings = value;
                                     return ApplyResult::Applied;
                                   }},
                                  {"control", "save_settings", "fixture only", "", ApplyTiming::Live}, true));
    bool               live = false;
    ValueSetting<bool> temporary(Definition(live));
    assert(mode.SetFromUser(false, mode.Observe()).outcome == Outcome::AppliedVerified);
    Wait(mode, SaveState::Saved);
    const auto readonly_file = ReadConfigText(path);
    assert(toml::parse(readonly_file)["control"]["save_settings"].value<bool>() == false);
    assert(temporary.SetFromUser(true, temporary.Observe()).outcome == Outcome::AppliedVerified && live);
    assert(temporary.save_status().state == SaveState::SessionOnly && ReadConfigText(path) == readonly_file);
    assert(disk.GetStatus("ui", "allow_officer_preset_reordering").revision == 0);
    assert(runtime_config::CaptureReload().size() == 1
           && runtime_config::CaptureReload()[0].value == config_edit::Value{true});

    // The self-key saves either direction; reenabling alone never queues the temporary preference.
    assert(mode.SetFromUser(true, mode.Observe()).outcome == Outcome::AppliedVerified);
    Wait(mode, SaveState::Saved);
    const auto resumed_file = ReadConfigText(path);
    const auto resumed      = toml::parse(resumed_file);
    assert(resumed["control"]["save_settings"].value<bool>() == true);
    assert(resumed["ui"]["allow_officer_preset_reordering"].value<bool>() == false);
    assert(disk.GetStatus("ui", "allow_officer_preset_reordering").revision == 0
           && temporary.save_status().state == SaveState::SessionOnly);
    assert(runtime_config::CaptureReload().size() == 1);

    assert(temporary.RetrySave(temporary.Observe()).outcome == Outcome::Unchanged);
    Wait(temporary, SaveState::Saved);
    const auto explicitly_saved = ReadConfigText(path);
    assert(toml::parse(explicitly_saved)["ui"]["allow_officer_preset_reordering"].value<bool>() == true);
    assert(explicitly_saved.find("# preserve me") != std::string::npos
           && explicitly_saved.find("# user comment") != std::string::npos
           && explicitly_saved.find("other = 'untouched'") != std::string::npos);
    assert(runtime_config::CaptureReload().empty());
    writer = nullptr;
  }
  {
    const auto document = [](std::string_view first, bool include_first = true, int unrelated = 1) {
      return std::string("# manual reload fixture\n[control]\nsave_settings=false\n[ui]\n")
             + (include_first ? "manual='" + std::string(first) + "'\n" : "")
             + "neighbor='stay' # keep this comment\nunrelated=" + std::to_string(unrelated) + "\n";
    };
    ReplaceConfigText(path, document("base"));
    config_edit::RuntimeConfigWriter disk(path);
    ResetAdapter(disk, toml::parse_file(path.string()));
    std::string first = "base", second = "stay";
    const auto  definition = [](const char* key, std::string& live, const char* fallback) {
      return PersistedDefinition<std::string>({std::string("manual.") + key, key,
                                               [&live] { return ValueReadResult<std::string>::Known(live, 1); },
                                               [&live](std::string value, std::uint64_t generation) {
                                                 if (generation != 1)
                                                   return ApplyResult::Rejected;
                                                 live = std::move(value);
                                                 return ApplyResult::Applied;
                                               }},
                                              {"ui", key, "fixture only", "", ApplyTiming::Live}, fallback);
    };
    ValueSetting<std::string> first_setting(definition("manual", first, "base"));
    ValueSetting<std::string> second_setting(definition("neighbor", second, "stay"));
    const auto                reload = [&] {
      const auto snapshot = runtime_config::CaptureReload();
      const auto raw      = toml::parse_file(path.string());
      const auto plan     = runtime_config::PrepareReloadAcceptance(raw, snapshot);
      assert(plan);
      auto candidate = raw;
      runtime_config::ApplyReloadSnapshot(candidate, snapshot);
      // This fixture controls only the final activation. Config's real transaction is tested separately.
      first  = candidate["ui"]["manual"].value<std::string>().value_or("base");
      second = candidate["ui"]["neighbor"].value<std::string>().value_or("stay");
      assert(runtime_config::CommitReloadAcceptance(plan));
    };
    Config::Get().control.save_settings = false;
    assert(first_setting.SetFromUser("temporary", first_setting.Observe()).outcome == Outcome::AppliedVerified);
    assert(second_setting.SetFromUser("neighbor-temp", second_setting.Observe()).outcome == Outcome::AppliedVerified);
    ReplaceConfigText(path, document("base", true, 2));
    reload();
    assert(first == "temporary" && second == "neighbor-temp");
    ReplaceConfigText(path, document("from-file", true, 2));
    reload();
    assert(first == "from-file" && second == "neighbor-temp" && first_setting.save_status().state == SaveState::None
           && second_setting.save_status().state == SaveState::SessionOnly);
    Config::Get().control.save_settings = true;
    assert(first_setting.SetFromUser("after-file", first_setting.Observe()).outcome == Outcome::AppliedVerified);
    Wait(first_setting, SaveState::Saved);
    assert(toml::parse_file(path.string())["ui"]["manual"].value<std::string>() == "after-file");

    // Accepted raw still says from-file; our own later acknowledgement says after-file.
    // An explicit reversion to that older raw value must win over a newer temporary value.
    Config::Get().control.save_settings = false;
    assert(first_setting.SetFromUser("another-temp", first_setting.Observe()).outcome == Outcome::AppliedVerified);
    ReplaceConfigText(path, document("from-file", true, 3));
    reload();
    assert(first == "from-file" && second == "neighbor-temp" && first_setting.save_status().state == SaveState::None);

    Config::Get().control.save_settings = true;
    ArmDiskGate();
    assert(first_setting.SetFromUser("owned-pending", first_setting.Observe()).outcome == Outcome::AppliedVerified);
    AwaitDiskGate();
    Config::Get().control.save_settings = false;
    assert(first_setting.SetFromUser("latest-temp", first_setting.Observe()).outcome == Outcome::AppliedVerified);
    const auto before_completion = runtime_config::CaptureReload();
    auto       old_file          = toml::parse_file(path.string());
    assert(!runtime_config::PrepareReloadAcceptance(old_file, before_completion)); // Unchanged is not yet stable.
    ReleaseDiskGate();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (disk.GetStatus("ui", "manual").pending) {
      assert(std::chrono::steady_clock::now() < deadline);
      std::this_thread::yield();
    }
    runtime_config::ApplyReloadSnapshot(old_file, before_completion);
    assert(old_file["ui"]["manual"].value<std::string>() == "latest-temp");
    reload();
    assert(first == "latest-temp" && first_setting.save_status().state == SaveState::SessionOnly);

    ReplaceConfigText(path, document("", false, 4));
    reload();
    assert(first == "base" && second == "neighbor-temp" && first_setting.save_status().state == SaveState::None);
    Config::Get().control.save_settings = true;
    assert(first_setting.SetFromUser("after-deletion", first_setting.Observe()).outcome == Outcome::AppliedVerified);
    Wait(first_setting, SaveState::Saved);
    ReplaceConfigText(path, document("manual-final", true, 5));
    reload();
    assert(first == "manual-final" && first_setting.save_status().state == SaveState::None);
    ReplaceConfigText(path, document("manual-final", true, 6));
    reload();
    assert(first == "manual-final" && second == "neighbor-temp"); // No acknowledged old intent resurrects.
    assert(first_setting.SetFromUser("saved-final", first_setting.Observe()).outcome == Outcome::AppliedVerified);
    Wait(first_setting, SaveState::Saved);
    const auto final_file = ReadConfigText(path);
    assert(final_file.find("# keep this comment") != std::string::npos
           && toml::parse(final_file)["ui"]["manual"].value<std::string>() == "saved-final"
           && toml::parse(final_file)["ui"]["neighbor"].value<std::string>() == "stay");

    // Accept raw C while a failed ordinary B is protected, then replace B with
    // a saving-off intent D. The older ACK must not turn unchanged C into a new edit.
    reload();
    ArmDiskGate();
    assert(first_setting.SetFromUser("will-conflict", first_setting.Observe()).outcome == Outcome::AppliedVerified);
    AwaitDiskGate();
    ReplaceConfigText(path, document("manual-conflict", true, 7));
    ReleaseDiskGate();
    Wait(first_setting, SaveState::Conflict);
    reload();
    assert(first == "will-conflict");
    Config::Get().control.save_settings = false;
    assert(first_setting.SetFromUser("session-after-conflict", first_setting.Observe()).outcome
           == Outcome::AppliedVerified);
    ReplaceConfigText(path, document("manual-conflict", true, 8));
    reload();
    assert(first == "session-after-conflict" && second == "neighbor-temp");
    ReplaceConfigText(path, document("manual-wins-after-conflict", true, 8));
    reload();
    assert(first == "manual-wins-after-conflict" && first_setting.save_status().state == SaveState::None);

    // Capture while B owns the write, finish B, then manually restore A before
    // reading. Old ACK/owned candidates cannot suppress this explicit reversion.
    Config::Get().control.save_settings = true;
    ArmDiskGate();
    assert(first_setting.SetFromUser("race-owned", first_setting.Observe()).outcome == Outcome::AppliedVerified);
    AwaitDiskGate();
    Config::Get().control.save_settings = false;
    assert(first_setting.SetFromUser("race-temp", first_setting.Observe()).outcome == Outcome::AppliedVerified);
    const auto stale_capture = runtime_config::CaptureReload();
    ReleaseDiskGate();
    const auto race_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (disk.GetStatus("ui", "manual").pending) {
      assert(std::chrono::steady_clock::now() < race_deadline);
      std::this_thread::yield();
    }
    ReplaceConfigText(path, document("manual-wins-after-conflict", true, 9));
    const auto restored = toml::parse_file(path.string());
    assert(!runtime_config::PrepareReloadAcceptance(restored, stale_capture));
    reload();
    assert(first == "manual-wins-after-conflict" && second == "neighbor-temp");
    Config::Get().control.save_settings = true;
    assert(first_setting.SetFromUser("after-race", first_setting.Observe()).outcome == Outcome::AppliedVerified);
    Wait(first_setting, SaveState::Saved);
    assert(toml::parse_file(path.string())["ui"]["manual"].value<std::string>() == "after-race");

    // A successful ACK after repairing an unsupported raw node is newer than
    // that node. It must protect the next temporary edit from an unrelated reload.
    auto unsupported_file = document("unsupported", true, 10);
    unsupported_file.replace(unsupported_file.find("manual='unsupported'"), std::string_view("manual='unsupported'").size(),
                             "manual=['unsupported']");
    ReplaceConfigText(path, unsupported_file);
    assert(first_setting.SetFromUser("after-repair", first_setting.Observe()).outcome == Outcome::AppliedVerified);
    Wait(first_setting, SaveState::Failed);
    assert(disk.GetStatus("ui", "manual").outcome == config_edit::Outcome::Unsupported);
    reload(); // Failed ordinary intent protects the live scalar while raw keeps the array.
    assert(first == "after-repair");
    ReplaceConfigText(path, document("after-repair", true, 11));
    assert(first_setting.RetrySave(first_setting.Observe()).outcome == Outcome::Unchanged);
    Wait(first_setting, SaveState::Saved);
    assert(disk.GetStatus("ui", "manual").outcome == config_edit::Outcome::AlreadySaved);
    Config::Get().control.save_settings = false;
    assert(first_setting.SetFromUser("temporary-after-repair", first_setting.Observe()).outcome
           == Outcome::AppliedVerified);
    ReplaceConfigText(path, document("after-repair", true, 12));
    reload();
    assert(first == "temporary-after-repair" && second == "neighbor-temp"
           && first_setting.save_status().state == SaveState::SessionOnly);
    ReplaceConfigText(path, document("manual-after-repair", true, 12));
    reload();
    assert(first == "manual-after-repair" && first_setting.save_status().state == SaveState::None);
    writer = nullptr;
  }
  std::cout << "Settings persistence: production value model -> runtime adapter -> background worker -> preserving "
               "TOML edit -> checked replacement -> receipt -> reopen passed, including canceled/stale reset and "
               "reset conflict/retry and session-only mode/self-save/future explicit save; native UI/quit delivery "
               "simulated\n";
}

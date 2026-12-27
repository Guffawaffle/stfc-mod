#define CONFIG_RUNTIME_TEST "runtime_config_fixture.h"
#include "../src/mod/runtime_config.cc"
#include "runtime_config_frame_fixture.h"
#include <algorithm>
#include <cassert>
#include <iterator>
#include <string_view>
#include <thread>
#include <utility>

namespace
{
config_edit::RuntimeConfigWriter fixture;
unsigned                         resumes = 0;
void                             Reset()
{
  fixture                  = {};
  writer                   = &fixture;
  available                = true;
  owner                    = CurrentThreadToken();
  forcing                  = false;
  persistence_unavailable  = false;
  protection_incomplete    = false;
  reported_save_failure    = false;
  reported_status_sequence = 0;
  adapter_status_sequence  = 0;
  unavailable_settings.clear();
  requested_settings.clear();
  registered_settings.clear();
  accepted_raw_values = std::make_shared<const toml::table>();
  accepted_raw_acknowledgements.reset();
  next_intent_token       = 0;
  save_status_changed     = nullptr;
  fixture_update_callback = nullptr;
  draining = stopped = resume = false;
  vote                        = 0;
  resumes                     = 0;
  request_quit                = [](int) { ++resumes; };
  mod_state::draining         = false;
  mod_state::settled          = true;

  Config::Get().control.save_settings = true;
  Config::reads                       = 0;
}
} // namespace

void DeferredQuitDuringReload()
{
  const auto prepare = [](FrameCallbacks& callbacks) {
    Reset();
    frame_fixture::Reset(callbacks);
    assert(runtime_config::SetSaveStatusObserver([] { ++frame_fixture::status_calls; }));
    assert(callbacks.Register(fixture_update_callback, "RuntimeConfig"));
    assert(callbacks.Register([] { ++frame_fixture::gameplay_calls; }, "Gameplay"));
    fixture.work       = true;
    fixture.failures   = true; // Shutdown polling must not call the status UI.
    mod_state::settled = false;
  };
  {
    FrameCallbacks callbacks;
    prepare(callbacks);
    fixture.work       = false;
    fixture.finished   = true;
    mod_state::settled = true;
    available          = false;
    assert(!runtime_config::BeginSyncSave());
    available                           = true;
    Config::Get().control.save_settings = false;
    assert(!runtime_config::BeginSyncSave());
    Config::Get().control.save_settings = true;
    auto pending                        = runtime_config::BeginSyncSave();
    assert(pending && !runtime_config::BeginSyncSave());
    assert(!WantsQuit([] { return true; }));
    DispatchFixtureFrame();
    assert(!resumes && !runtime_config::BeginSyncSave());
    std::thread([token = std::move(pending)]() mutable { token.reset(); }).join();
    assert(!runtime_config::BeginSyncSave());
    request_quit = [](int) {
      ++resumes;
      assert(!WantsQuit([] { return false; }));
    };
    DispatchFixtureFrame();
    DispatchFixtureFrame();
    assert(resumes == 1 && !draining && !stopped && runtime_config::BeginSyncSave());
    frame_fixture::CheckSuspended();
  }
  {
    FrameCallbacks callbacks;
    prepare(callbacks);
    available = false;
    assert(!runtime_config::ActiveQuitVote());
    available = true;
    assert(runtime_config::ActiveQuitVote() == 0);
    assert(!WantsQuit([] {
      assert(!runtime_config::ActiveQuitVote());
      return false;
    }));
    assert(runtime_config::ActiveQuitVote() == 1);
    assert(!WantsQuit([] { return true; }));
    assert(!runtime_config::ActiveQuitVote());
    DispatchFixtureFrame();
    assert(resumes == 0);
    fixture.work = false;
    DispatchFixtureFrame();
    assert(resumes == 0); // Completed disk work is not native worker termination.
    fixture.finished = true;
    DispatchFixtureFrame();
    assert(resumes == 0); // The independent mod-state writer must settle too.
    mod_state::settled = true;
    reload_call_depth  = 1;
    DispatchFixtureFrame();
    assert(resumes == 0); // Never request Quit inside active native teardown.
    reload_call_depth = 0;
    assert(!WantsQuit([] { return true; })); // Repeated quit cannot strand the original drain.
    DispatchFixtureFrame();
    DispatchFixtureFrame();
    assert(resumes == 1 && stopped && frame_fixture::native_calls == 6 && frame_fixture::reload_polls == 6);
    frame_fixture::CheckSuspended();
  }
  {
    FrameCallbacks callbacks;
    prepare(callbacks);
    assert(!WantsQuit([] { return true; }));
    fixture.work       = false;
    fixture.finished   = true;
    mod_state::settled = true;
    request_quit       = [](int) {
      ++resumes;
      DispatchFixtureFrame();                   // Reentrant frame delivery cannot request another Quit.
      assert(!WantsQuit([] { return false; })); // A genuine resumed veto survives.
    };
    DispatchFixtureFrame();
    DispatchFixtureFrame();
    assert(resumes == 1 && !draining && !stopped && !fixture.stopped && !mod_state::draining);
    frame_fixture::CheckSuspended();
    fixture.failures = false;
    runtime_config::SaveSetting("ui", "after_veto", true);
    assert(fixture.submissions == 1); // The surviving session can save again.
  }
  {
    FrameCallbacks callbacks;
    prepare(callbacks);
    assert(!WantsQuit([] {
      assert(!WantsQuit([] { return false; }));
      return true; // The older outer acceptance cannot overwrite the newer veto.
    }));
    fixture.work       = false;
    fixture.finished   = true;
    mod_state::settled = true;
    DispatchFixtureFrame();
    assert(resumes == 0 && !draining && !fixture.stopped);
    frame_fixture::CheckSuspended();
  }
  {
    FrameCallbacks callbacks;
    prepare(callbacks);
    assert(!WantsQuit([] { return true; }));
    fixture.work       = false;
    fixture.finished   = true;
    mod_state::settled = true;
    std::thread foreign(DispatchFixtureFrame);
    foreign.join();
    assert(resumes == 0);
    frame_fixture::ready = false;
    DispatchFixtureFrame();
    assert(resumes == 0); // Partially initialized hosts remain excluded.
    frame_fixture::ready = true;
    DispatchFixtureFrame();
    assert(resumes == 1);
    frame_fixture::CheckSuspended();
  }
  {
    FrameCallbacks callbacks;
    prepare(callbacks);
    fixture.work       = false;
    fixture.finished   = true;
    mod_state::settled = true;
    assert(WantsQuit([] {
      DispatchFixtureFrame(); // Quit callback delivery cannot reenter drain progress.
      return true;
    }));
    assert(resumes == 0);
    frame_fixture::CheckSuspended();
  }
  {
    FrameCallbacks callbacks;
    prepare(callbacks);
    reload_gate.suspended = false;
    DispatchFixtureFrame();
    assert(frame_fixture::status_calls == 1 && frame_fixture::gameplay_calls == 2 && Config::reloads == 1
           && frame_fixture::native_calls == 1 && frame_fixture::failures == 0);
  }
  Reset();
  std::puts("Production frame dispatch advances deferred quit during reload without UI/gameplay or active teardown");
}

int main(int argc, char** argv)
{
  if (argc == 1) {
    DeferredQuitDuringReload();
    // Accepted raw input and current writer receipts distinguish manual key
    // changes from unrelated reloads and earlier writes crossing the read.
    const auto raw  = toml::parse("[graphics]\namount = 1\nother = 0\n");
    const auto seed = [&] {
      Reset();
      auto plan = runtime_config::PrepareReloadAcceptance(raw, runtime_config::CaptureReload());
      assert(plan && runtime_config::CommitReloadAcceptance(plan));
      assert(runtime_config::RegisterSetting("graphics", "amount"));
    };
    seed();
    Config::Get().control.save_settings = false;
    runtime_config::SaveSetting("graphics", "amount", std::int64_t{2});
    auto captured  = runtime_config::CaptureReload();
    auto unrelated = toml::parse("[graphics]\namount = 1\nother = 9\n");
    auto plan      = runtime_config::PrepareReloadAcceptance(unrelated, captured);
    assert(plan);
    runtime_config::ApplyReloadSnapshot(unrelated, captured);
    assert(unrelated["graphics"]["amount"].value<int>() == 2);
    assert(runtime_config::CommitReloadAcceptance(plan) && requested_settings.size() == 1);
    auto manual = toml::parse("[graphics]\namount = 3\nother = 9\n");
    captured    = runtime_config::CaptureReload();
    plan        = runtime_config::PrepareReloadAcceptance(manual, captured);
    assert(plan);
    runtime_config::ApplyReloadSnapshot(manual, captured);
    assert(manual["graphics"]["amount"].value<int>() == 3);
    assert(requested_settings.size() == 1); // Preparation/cancel/output failure cannot retire the intent.
    assert(runtime_config::CommitReloadAcceptance(plan) && requested_settings.empty());
    assert(runtime_config::CaptureReload().empty());
    assert(runtime_config::GetSaveStatus("graphics", "amount", std::int64_t{3}).state == mod_settings::SaveState::None);
    Config::Get().control.save_settings = true;
    runtime_config::SaveSetting("graphics", "amount", std::int64_t{4});
    assert(fixture.ObserveReload("graphics", "amount").acknowledged == config_edit::Value{std::int64_t{4}});

    // An old acknowledged history entry must not revive after neutral adoption;
    // the current ack also distinguishes a manual revert to an older raw value.
    seed();
    runtime_config::SaveSetting("graphics", "amount", std::int64_t{2});
    assert(runtime_config::CaptureReload().empty());
    plan = runtime_config::PrepareReloadAcceptance(raw, runtime_config::CaptureReload());
    assert(plan && runtime_config::CommitReloadAcceptance(plan) && requested_settings.empty());
    assert(fixture.ObserveReload("graphics", "amount").acknowledged == config_edit::Value{std::int64_t{1}});
    assert(runtime_config::CaptureReload().empty());

    seed();
    fixture.work = true;
    runtime_config::SaveSetting("graphics", "amount", std::int64_t{2});
    Config::Get().control.save_settings = false;
    runtime_config::SaveSetting("graphics", "amount", std::int64_t{3});
    captured      = runtime_config::CaptureReload();
    auto crossing = toml::parse("[graphics]\namount = 2\n");
    runtime_config::ApplyReloadSnapshot(crossing, captured);
    assert(crossing["graphics"]["amount"].value<int>() == 3);
    manual = toml::parse("[graphics]\namount = 4\n");
    assert(!runtime_config::PrepareReloadAcceptance(manual, captured)); // Busy same-key adoption is deferred.
    fixture.work = false;
    captured     = runtime_config::CaptureReload();
    plan         = runtime_config::PrepareReloadAcceptance(manual, captured);
    assert(plan);
    runtime_config::SaveSetting("graphics", "amount", std::int64_t{5}); // Newer intent before acceptance.
    assert(runtime_config::CommitReloadAcceptance(plan) && requested_settings.size() == 1);
    auto protected_newer = manual;
    runtime_config::ApplyReloadSnapshot(protected_newer, runtime_config::CaptureReload());
    assert(protected_newer["graphics"]["amount"].value<int>() == 5);

    seed();
    runtime_config::RetainSessionIntent("graphics", "amount", std::int64_t{9});
    captured       = runtime_config::CaptureReload();
    auto automatic = manual;
    runtime_config::ApplyReloadSnapshot(automatic, captured);
    assert(automatic["graphics"]["amount"].value<int>() == 9);
    plan = runtime_config::PrepareReloadAcceptance(manual, captured);
    assert(plan && runtime_config::CommitReloadAcceptance(plan) && requested_settings.size() == 1);
  }
  Reset();
  assert(runtime_config::SavingEnabled());
  Config::Get().control.save_settings = false;
  assert(!runtime_config::SavingEnabled());
  const auto policy_reads = Config::reads;
  assert(runtime_config::CanSaveSetting("control", "save_settings"));
  assert(!runtime_config::CanSaveSetting(nullptr, "invalid") && !runtime_config::CanSaveSetting("", "invalid")
         && !runtime_config::CanSaveSetting("ui", ""));
  assert(Config::reads == policy_reads); // Invalid identities and the self exception need no config lookup.
  assert(!runtime_config::CanSaveSetting("ui", "toggle"));
  runtime_config::SaveSetting("ui", "toggle", false, {});
  assert(fixture.submissions == 0 && !runtime_config::HasSaveFailures());
  assert(runtime_config::GetSaveStatus("ui", "toggle", false).state == mod_settings::SaveState::SessionOnly);
  const auto temporary = runtime_config::CaptureReload();
  assert(temporary.size() == 1 && temporary[0].value == config_edit::Value{false});
  runtime_config::SaveSetting("control", "save_settings", false, {});
  assert(fixture.submissions == 1 && fixture.desired == config_edit::Value{false});
  assert(runtime_config::GetSaveStatus("control", "save_settings", false).state == mod_settings::SaveState::Saved);
  for (const auto [section, key] :
       {std::pair{"controls", "save_settings"}, std::pair{"control", "save_settings_extra"}}) {
    runtime_config::SaveSetting(section, key, false, {});
    assert(fixture.submissions == 1
           && runtime_config::GetSaveStatus(section, key, false).state == mod_settings::SaveState::SessionOnly);
  }
  const auto  session_count = runtime_config::CaptureReload().size();
  const auto  mode_reads    = Config::reads;
  std::thread rejected_mode_request([] { runtime_config::SaveSetting("ui", "foreign", true, {}); });
  rejected_mode_request.join();
  runtime_config::SaveSetting(nullptr, "invalid", true, {});
  assert(Config::reads == mode_reads && fixture.submissions == 1
         && runtime_config::CaptureReload().size() == session_count);
  Config::Get().control.save_settings = true;
  assert(runtime_config::SavingEnabled() && fixture.submissions == 1);
  assert(runtime_config::GetSaveStatus("ui", "toggle", false).state == mod_settings::SaveState::SessionOnly);
  runtime_config::SaveSetting("control", "save_settings", true, {});
  assert(fixture.submissions == 2 && runtime_config::CaptureReload().size() == session_count);
  runtime_config::SaveSetting("ui", "toggle", true, {});
  assert(fixture.submissions == 3
         && runtime_config::GetSaveStatus("ui", "toggle", true).state == mod_settings::SaveState::Saved);
  const auto after_explicit_save = runtime_config::CaptureReload();
  assert(std::ranges::none_of(after_explicit_save,
                              [](const auto& value) { return value.section == "ui" && value.key == "toggle"; }));
  assert(std::ranges::any_of(after_explicit_save, [](const auto& value) {
    return value.section == "controls" && value.key == "save_settings" && value.value == config_edit::Value{false};
  }));
  Reset();
  fixture.work = true;
  runtime_config::SaveSetting("ui", "toggle", true, {});
  Config::Get().control.save_settings = false;
  runtime_config::SaveSetting("ui", "toggle", false, {});
  assert(fixture.submissions == 1 && fixture.work && !fixture.stopped && !fixture.cancelled);
  fixture.work = false; // An older in-flight completion cannot acknowledge the newer temporary value.
  assert(runtime_config::GetSaveStatus("ui", "toggle", false).state == mod_settings::SaveState::SessionOnly);
  assert(runtime_config::CaptureReload().size() == 1
         && runtime_config::CaptureReload()[0].value == config_edit::Value{false});
  Reset();
  writer                              = nullptr;
  available                           = false;
  Config::Get().control.save_settings = false;
  runtime_config::SaveSetting("ui", "toggle", false, {});
  assert(fixture.submissions == 0 && !runtime_config::HasSaveFailures());
  assert(runtime_config::GetSaveStatus("ui", "toggle", false).state == mod_settings::SaveState::SessionOnly);
  assert(runtime_config::CaptureReload().size() == 1);
  Reset();
  // Idle TOML does not permit exit while an admitted state edit is still executing.
  mod_state::settled = false;
  assert(!WantsQuit([] { return true; }) && mod_state::draining);
  fixture.finished = true;
  Update();
  assert(resumes == 0);
  mod_state::settled = true;
  Update();
  assert(resumes == 1);
  assert(!WantsQuit([] { return false; }) && mod_state::draining);
  Update();
  assert(!draining && !stopped && !mod_state::draining);
  Reset();
#if _WIN32
  if (argc == 2) {
    const std::string_view mode(argv[1]);
    fixture.work         = mode != "idle";
    fixture.block_cancel = mode == "deadline";
    if (mode != "missing-handle")
      fixture.handle = CreateEventW(nullptr, TRUE, mode == "finished", nullptr);
    runtime_config::ForceClose();
    Sleep(10000); // Parent kills this fixture if the independent deadline fails.
    return 9;
  }
#endif
  unsigned         notices     = 0;
  static unsigned* noticeCount = &notices;
  assert(runtime_config::SetSaveStatusObserver([] { ++*noticeCount; }));
  fixture.failures = true;
  std::thread foreignNotice([] { Update(); });
  foreignNotice.join();
  assert(notices == 0 && runtime_config::HasSaveFailures());
  Update();
  Update();
  assert(notices == 1); // One UI callback on a transition, never on each frame.
  fixture.failures = false;
  Update();
  assert(notices == 2 && !runtime_config::HasSaveFailures());
  available               = false;
  writer                  = nullptr; // Configure/Install never supplied the normal update path.
  fixture_update_callback = nullptr;
  assert(runtime_config::SetSaveStatusObserver(save_status_changed));
  assert(fixture_update_callback);
  runtime_config::SaveSetting("ui", "auto_confirm_instant_warp", std::string("warp"), {});
  fixture_update_callback();
  assert(notices == 3 && runtime_config::HasSaveFailures());
  available = true;
  writer    = &fixture;
  runtime_config::SaveSetting("ui", "auto_confirm_instant_warp", std::string("jump"), {});
  Update();
  assert(notices == 4 && !runtime_config::HasSaveFailures()); // A successful retry clears this key only.
  Reset();
  fixture.failures = true; // Transient thread-start failure is tracked by its key.
  runtime_config::SaveSetting("ui", "auto_confirm_instant_warp", std::string("warp"), {});
  assert(runtime_config::HasSaveFailures() && !persistence_unavailable);
  fixture.failures = false;
  runtime_config::SaveSetting("ui", "auto_confirm_instant_warp", std::string("jump"), {});
  assert(!runtime_config::HasSaveFailures());
  Reset();
  available = false;
  runtime_config::SaveSetting("ui", "first", true, {});
  runtime_config::SaveSetting("ui", "second", true, {});
  assert(runtime_config::GetSaveStatus("ui", "first", true).state == mod_settings::SaveState::Unavailable);
  assert(runtime_config::GetSaveStatus("ui", "first", false).state == mod_settings::SaveState::SessionOnly);
  available = true;
  runtime_config::SaveSetting("ui", "first", true, {});
  assert(runtime_config::HasSaveFailures()); // Retrying A cannot conceal unavailable B.
  assert(runtime_config::GetSaveStatus("ui", "second", true).state == mod_settings::SaveState::Unavailable);
  runtime_config::SaveSetting("ui", "second", true, {});
  assert(!runtime_config::HasSaveFailures());
  Reset();
  runtime_config::SaveSetting("ui", "mode", std::string("warp"), {});
  assert(runtime_config::GetSaveStatus("ui", "mode", std::string("warp")).state == mod_settings::SaveState::Saved);
  assert(runtime_config::GetSaveStatus("ui", "mode", std::string("jump")).state
         == mod_settings::SaveState::SessionOnly);
  fixture.work = true;
  assert(runtime_config::GetSaveStatus("ui", "mode", std::string("warp")).state == mod_settings::SaveState::Pending);
  assert(runtime_config::GetSaveStatus("ui", "mode", std::string("jump")).state
         == mod_settings::SaveState::SessionOnly);
  fixture.work     = false;
  fixture.failures = true;
  assert(runtime_config::GetSaveStatus("ui", "mode", std::string("warp")).state == mod_settings::SaveState::Failed);
  assert(runtime_config::GetSaveStatus("ui", "mode", std::string("jump")).state
         == mod_settings::SaveState::SessionOnly);
  Reset();
  assert(runtime_config::RegisterSetting("ui", "auto_confirm_instant_warp"));
  assert(!runtime_config::RegisterSetting("", "invalid"));
  assert(WantsQuit([] { return true; }));
  assert(fixture.stopped && stopped && !draining);
  runtime_config::SaveSetting("ui", "auto_confirm_instant_warp", std::string("warp"), {});
  assert(fixture.submissions == 0);
  Update();
  assert(resumes == 0);

  Reset();
  fixture.work = true;
  assert(!WantsQuit([] { return false; }));
  assert(!fixture.stopped && !draining);

  Reset();
  fixture.work = true;
  assert(!WantsQuit([] { return true; }));
  assert(fixture.stopped && draining);
  Update();
  assert(resumes == 0);
  fixture.work = false; // Disk work done is not yet native worker termination.
  Update();
  assert(resumes == 0);
  fixture.finished = true;
  std::thread foreign([] {
    Update();
    runtime_config::SaveSetting("ui", "auto_confirm_instant_warp", std::string("jump"), {});
  });
  foreign.join();
  assert(resumes == 0 && fixture.submissions == 0);
  request_quit = [](int) {
    ++resumes;
    assert(!WantsQuit([] { return false; })); // A genuine resumed veto is final.
  };
  Update();
  Update();
  assert(resumes == 1);
  runtime_config::SaveSetting("ui", "auto_confirm_instant_warp", std::string("warp"), {});
  assert(fixture.submissions == 1 && !stopped && !draining && !fixture.stopped);
  assert(WantsQuit([] { return true; })); // A later explicit quit still works.

  Reset();
  fixture.work = true;
  assert(!WantsQuit([] {
    assert(!WantsQuit([] { return false; }));
    return true; // Older outer vote must not replace the later veto.
  }));
  fixture.finished = true;
  Update();
  assert(resumes == 0);

  runtime_config::SaveSetting("ui", "auto_confirm_instant_warp", std::string("jump"), {});
  assert(fixture.submissions == 1 && !draining && !fixture.stopped);

  Reset();
  assert(!WantsQuit([] { return false; }));
  runtime_config::SaveSetting("ui", "auto_confirm_instant_warp", std::string("warp"), {});
  assert(fixture.submissions == 1); // Veto leaves ordinary save admission open.
  // Outcome may still say Saved while a newer receipt is pending. Capture must
  // protect that live intent before disk I/O and own the value across completion.
  Reset();
  owner     = 0;
  available = false;
  assert(runtime_config::PrepareFrame() && fixture_update_callback && !save_status_changed);
  fixture_update_callback();
  runtime_config::SaveSetting("ui", "toggle", false, {});
  assert(fixture.submissions == 0 && runtime_config::CaptureReload().size() == 1);
  assert(runtime_config::CaptureReload()[0].value == config_edit::Value{false});
  Reset();
  fixture.work = true;
  runtime_config::SaveSetting("ui", "toggle", false, {});
  const auto captured = runtime_config::CaptureReload();
  assert(captured.size() == 1 && captured[0].value == config_edit::Value{false});
  std::thread rejected_request([] { runtime_config::SaveSetting("ui", "toggle", true, {}); });
  rejected_request.join();
  assert(runtime_config::CaptureReload()[0].value == config_edit::Value{false});
  fixture.work = false;
  assert(runtime_config::CaptureReload().empty());
  assert(captured[0].value == config_edit::Value{false});
  // An automatic preset->default update is intentional session state, not a
  // failed save. Older completed or pending receipts cannot erase its intent.
  Reset();
  runtime_config::SaveSetting("graphics", "default_system_zoom", 20.0, {});
  const auto disk_submissions = fixture.submissions;
  runtime_config::RetainSessionIntent("graphics", "default_system_zoom", 30.0);
  assert(fixture.submissions == disk_submissions && !runtime_config::HasSaveFailures());
  assert(runtime_config::GetSaveStatus("graphics", "default_system_zoom", 30.0).state
         == mod_settings::SaveState::SessionOnly);
  assert(runtime_config::CaptureReload().size() == 1);
  assert(runtime_config::CaptureReload()[0].value == config_edit::Value{30.0});
  fixture.work = true;
  runtime_config::RetainSessionIntent("graphics", "default_system_zoom", 40.0);
  fixture.work = false;
  assert(runtime_config::CaptureReload()[0].value == config_edit::Value{40.0});
  std::thread rejected_session([] { runtime_config::RetainSessionIntent("graphics", "default_system_zoom", 99.0); });
  rejected_session.join();
  assert(runtime_config::CaptureReload()[0].value == config_edit::Value{40.0});
  runtime_config::SaveSetting("graphics", "default_system_zoom", 50.0, {});
  assert(fixture.submissions == disk_submissions + 1 && runtime_config::CaptureReload().empty());
  assert(runtime_config::GetSaveStatus("graphics", "default_system_zoom", 50.0).state
         == mod_settings::SaveState::Saved);
  Reset();
  writer    = nullptr;
  available = false;
  runtime_config::RetainSessionIntent("graphics", "default_system_zoom", 0.0);
  assert(runtime_config::CaptureReload()[0].value == config_edit::Value{0.0});
  assert(!runtime_config::HasSaveFailures());
  assert(runtime_config::GetSaveStatus("graphics", "default_system_zoom", 0.0).state
         == mod_settings::SaveState::SessionOnly);
  runtime_config::RetainSessionIntent("", "invalid", 1.0);
  assert(runtime_config::CaptureReload().size() == 1);
  Reset();
  available = false;
  runtime_config::SaveSetting("ui", "toggle", false, {});
  runtime_config::SaveSetting("graphics", "amount", std::int64_t{0}, {});
  runtime_config::SaveSetting("ui", "text", std::string{}, {});
  assert(runtime_config::CaptureReload().size() == 3);
  protection_incomplete = true;
  bool rejected_reload  = false;
  try {
    (void)runtime_config::CaptureReload();
  } catch (const std::runtime_error&) {
    rejected_reload = true;
  }
  assert(rejected_reload);
  std::puts("Native adapter idle/drain/veto/owner and reload-intent fixtures passed");
}

// ScreenManager.Update is the mod's frame tick and runs in every hotkey mode: input, the settings file watch and
// each installed feature's frame work, then the shortcut dispatch. Skipping the game's Update swallows a key a
// shortcut used, so the game does not handle it as well.
void ScreenManager_Update_Hook(auto original, ScreenManager* _this)
{
  // An early demand for the shared anchor must not reload/replace Config while InstallFeatures still holds its
  // startup reference, or dispatch partially initialized services. The native game keeps its own Update.
  if (il2cpp::HookStateIndeterminate() || !FrameDispatchReady(features_owner.State(), frame_result.Installed())) {
    original(_this);
    return;
  }
  // A callback may cause nested native UI work. Do not recursively poll/reload/dispatch; each invocation still
  // reaches the game's original Update unless the outer shortcut dispatch deliberately consumes its input.
  static thread_local bool dispatching = false;
  if (dispatching) {
    original(_this);
    return;
  }
  struct DispatchScope {
    bool& active;
    ~DispatchScope()
    { active = false; }
  } scope{dispatching};
  dispatching = true;
  RunGuarded("Input", unity::Key::Poll);
  if (reload_gate.suspended) {
    // Persistence shutdown must advance at login/reentry too. It never resumes
    // gameplay/UI services and must not re-enter an active native teardown.
    if (reload_call_depth == 0)
      RunGuarded("RuntimeConfig", runtime_config::PollShutdown);
    // Preserve native Update even on the frame that completes readiness; mod work starts on the next frame.
    original(_this);
    RunGuarded("Reload", [&] { ResumeAfterReload(_this); });
    return;
  }
  if (reload_navigation_pending) {
    RunGuarded("Reload", [] {
      const auto section = Hub::CurrentSection();
      if (section == SectionID::Navigation_System || section == SectionID::Navigation_Galaxy) {
        reload_navigation_pending = false;
        spdlog::info("[Reload] session {} reached navigation section {}", reload_generation,
                     static_cast<int32_t>(section));
      }
    });
  }
  hook_activity::Pulse(hook_activity::Id::Frame);
  RunGuarded("ShortcutCapture", [] {
    // An inactive editor adds no engine queries. Held modifiers and popup keys must drain before gameplay resumes.
    if (!Shortcut::CaptureBlocksShortcuts())
      return;
    static int32_t capture_frame = -1;
    const auto     frame         = unity::Time::frameCount();
    if (frame < 0 || frame == capture_frame)
      return; // Repeated native updates in one input frame cannot advance the release boundary twice.
    capture_frame = frame;
    Shortcut::UpdateCapture(unity::Application::isFocused(), unity::Input::anyKey());
  });
  RunGuarded("Settings", Config::ReloadIfChanged);
  FrameServices().Dispatch(ContinueFrameDispatch);
  if (reload_gate.suspended) {
    original(_this);
    return;
  }
  bool handled = false;
  RunGuarded("Shortcuts", [&] { handled = HandleShortcuts(); });
  if (!handled)
    original(_this);
}

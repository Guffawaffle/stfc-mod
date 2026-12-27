#include "features/store_prompt.h"
#include "features/features.h"
#include "features/store_input.h"
#include "frame.h"
#include "settings/text_entry.h"
#include "shortcuts.h"
#include <chrono>
#include <spdlog/spdlog.h>
#include <thread>
#include <unity/application.h>
#include <utility>

namespace store_prompt
{
namespace
{
  namespace dialog = settings_native_dialog;
  using Clock      = std::chrono::steady_clock;
  std::thread::id prompt_thread;
  struct Prompt {
    il2cpp::GcHandle       context, view;
    ModDialog              contents;
    Shortcut::CaptureToken capture{};
    Clock::time_point      deadline{};
    bool                   mounted{}, committed{};
  };
  auto& current = *new Prompt;
  // Unity owns the view until it detaches. Never destroy a context still
  // bound to a pooled view. Keep at most one retired context under observation.
  struct Retired {
    il2cpp::GcHandle  context, view;
    Clock::time_point check{};
  };
  auto& retired = *new Retired;

  void ReleaseDetached()
  {
    if (!retired.context || ModSessionSuspended())
      return;
    retired.check      = {};
    auto*      context = retired.context.Get<MessageBoxContext>();
    auto*      view    = retired.view.Get<dialog::View>();
    const auto alive   = unity::TryAlive(view);
    if (!alive)
      return;
    if (alive.value) {
      const auto bound = view->TryContext();
      if (!bound || bound.value == context)
        return;
    }
    unity::Destroy(context);
    retired = {};
  }

  void Click(std::string_view id, Shortcut::CaptureToken token,
             const std::function<std::string(std::string_view)>& action)
  {
    if (token != current.capture || !Shortcut::CaptureReady(token) || !current.mounted || ModSessionSuspended())
      return;
    auto* view    = current.view.Get<dialog::View>();
    auto* context = current.context.Get<MessageBoxContext>();
    if (!dialog::Foreground(view, context))
      return;
    if (id != "cancel" && !current.committed) {
      current.committed = true; // Retire the decision before any reentrant game callback.
      auto result       = action(id);
      if (token != current.capture || !dialog::Foreground(view, context))
        return;
      if (!result.empty()) {
        SetModDialogText(result);
        for (const auto& button : current.contents.buttons) {
          if (auto* widget = ModDialogButtonOf(button.id); unity::Alive(widget)) {
            if (button.id == "cancel")
              SetDialogButtonText(widget, "CLOSE");
            else
              widget->OverrideInteractable(false);
          }
        }
        return;
      }
    } else if (id != "cancel")
      return;
    dialog::PressExit(view, context);
    if (token == current.capture)
      Reset();
  }
} // namespace

bool Active()
{ return current.capture != 0; }

void Reset()
{
  auto old = std::exchange(current, {});
  if (old.mounted) {
    if (!ModSessionSuspended() && ModDialogMounted())
      UnmountModDialog();
    else
      ForgetModDialog(old.context.Get<MessageBoxContext>());
  }
  if (ModSessionSuspended())
    retired = {};
  else if (old.context && old.view) {
    retired = {std::move(old.context), std::move(old.view)};
    ReleaseDetached();
    if (retired.context)
      retired.check = Clock::now() + std::chrono::seconds(1);
  }
  if (old.capture)
    Shortcut::ReleaseCapture(old.capture);
}

bool Install()
{
  const auto& patches = Config::Get().patches;
  if (!patches.miscpatches && !patches.chatpatches)
    return true;
  if (!PrepareModDialogs())
    return false;
  prompt_thread = std::this_thread::get_id();
  return true;
}

bool Installed()
{ return prompt_thread == std::this_thread::get_id(); }

bool Open(std::string title, std::string message, std::vector<ModDialogButton> buttons,
          std::function<std::string(std::string_view)> action)
{
  if (!Installed() || ModSessionSuspended())
    return false;
  bool ready = false, editor_installed = false;
  for (const auto& feature : FeatureInstallations()) {
    if (!feature.name)
      continue;
    const std::string_view name(feature.name);
    if (name == "StorePrompt")
      ready = feature.frame_ready;
    if (name == "NativeSettingsTextEntry")
      editor_installed = feature.state == InstallState::kInstalled;
  }
  ReleaseDetached();
  if (Active() || !store_input::CanPrompt(ready, editor_installed, mod_settings::NativePreviewAvailable())
      || mod_settings::TextEntryActive() || Shortcut::CaptureBlocksShortcuts() || ModDialogMounted()
      || !dialog::CanPresentOverlay())
    return false;
  auto box = dialog::MakeContext(title, message);
  if (!box)
    return false;
  auto token = Shortcut::ClaimCapture();
  if (!token) {
    unity::Destroy(box.Get<MessageBoxContext>());
    return false;
  }
  current.context                 = std::move(box);
  current.capture                 = token;
  current.deadline                = Clock::now() + std::chrono::seconds(5);
  current.contents.title          = std::move(title);
  current.contents.text           = std::move(message);
  current.contents.buttons        = std::move(buttons);
  current.contents.block_backdrop = true;
  current.contents.click = [token, action = std::move(action)](std::string_view id) { Click(id, token, action); };
  auto result            = dialog::Show(current.context.Get<MessageBoxContext>());
  if (result != dialog::ShowResult::Refused)
    return true; // Even an indeterminate submission may still bind asynchronously.
  unity::Destroy(current.context.Get<MessageBoxContext>());
  Reset();
  return false;
}

void Frame()
{
  if (!Active()) {
    if (retired.check != Clock::time_point{} && Clock::now() >= retired.check)
      ReleaseDetached();
    return;
  }
  if (ModSessionSuspended() || !Shortcut::CaptureOwnedBy(current.capture)) {
    Reset();
    return;
  }
  auto* context = current.context.Get<MessageBoxContext>();
  if (!current.mounted) {
    if (!current.view)
      current.view = dialog::FindShowing(context);
    auto* view = current.view.Get<dialog::View>();
    if (view && ModDialogCanMount(view, context)) {
      current.mounted = MountModDialog(view, context, current.contents);
      if (current.mounted)
        return;
    } else if (Clock::now() < current.deadline)
      return;
    if (view && dialog::Foreground(view, context))
      dialog::PressExit(view, context);
    spdlog::warn("[StorePrompt] Confirmation could not mount. No action taken.");
    Reset();
    return;
  }
  if (!ModDialogMounted() || !dialog::Visible(current.view.Get<dialog::View>(), context)) {
    Reset();
    return;
  }
  const bool focused = unity::Application::isFocused();
  if (!focused)
    Shortcut::PauseCapture(current.capture);
  if (!PauseModDialogPointer(!focused || !Shortcut::CaptureReady(current.capture))) {
    Reset();
    return;
  }
  ModDialogFrame();
}
} // namespace store_prompt

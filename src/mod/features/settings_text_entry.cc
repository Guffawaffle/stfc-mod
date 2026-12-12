// Native Settings exact text/number entry. Canonical models own validation, mutation and persistence; this owner
// holds one native editor, its page visit and Back/EventSystem suppression through the dismissal key release.
#include "game/settings_text_entry.h"
#include "features/features.h"
#include "frame.h"
#include "game/settings_native_dialog.h"
#include "settings/native_boolean_callback.h"
#include "settings/native_controls.h"
#include "settings/native_text_entry.h"
#include "shortcuts.h"
#include <algorithm>
#include <memory>
#include <spdlog/spdlog.h>
#include <thread>
#include <unity/application.h>
#include <unity/input.h>

#if (defined(_WIN32) && defined(_M_X64)) || defined(__APPLE__)
namespace
{
using namespace mod_settings;
using namespace mod_settings::native;
namespace dialog           = settings_native_dialog;
using Clock                = std::chrono::steady_clock;
constexpr auto kDialogWait = std::chrono::seconds(2);

struct PendingEditor {
  TextEntryRequest request;
  il2cpp::GcHandle host;
  bool             use_overlay = false;
};

struct NativeEditorDialog {
  il2cpp::GcHandle context, view;
  bool             exit_requested = false;
};

struct NativeTextEntryState {
  SettingsTextEntrySurface       surface;
  TextEntrySession               session;
  NativeCallback<void>           click;
  Shortcut::CaptureToken         capture       = 0;
  PageVisitToken                 visit         = 0;
  TextEntrySession::Token        session_token = 0;
  std::shared_ptr<PendingEditor> pending;
  NativeEditorDialog             popup, retired;
  Clock::time_point              dialog_deadline, close_deadline;
  std::thread::id                thread;
  bool                           installed = false, invoking = false, closing = false, opening = false;
  bool                           reload_invalidated = false;
  bool                           native_requested   = false;
};
NativeTextEntryState& NativeTextEntry()
{
  static auto* state = new NativeTextEntryState;
  return *state;
}
bool TextEntryThread()
{ return NativeTextEntry().installed && NativeTextEntry().thread == std::this_thread::get_id(); }
bool TextEntryDelivery()
{
  return std::ranges::any_of(FeatureInstallations(), [](const auto& feature) {
    return feature.name && std::string_view(feature.name) == "NativeSettingsTextEntry" && feature.frame_ready;
  });
}
bool EditorPageCurrent(NativeTextEntryState& state)
{
  const auto visit   = state.visit;
  const auto capture = state.capture;
  return !state.closing && !state.reload_invalidated && !ModSessionSuspended() && Shortcut::CaptureOwnedBy(capture)
         && unity::Application::isFocused() && IsPageVisitCurrent(visit) && state.visit == visit
         && state.capture == capture && !state.closing && !state.reload_invalidated && !ModSessionSuspended();
}
bool EditorOverlayAllowed(const NativeTextEntryState& state)
{ return (!state.native_requested && !state.retired.context) || dialog::CanPresentOverlay(); }
bool EditorCurrent(NativeTextEntryState& state)
{
  if (!EditorPageCurrent(state))
    return false;
  // A MessageBox view can be recycled while a button callback or a Return press is still pending.
  if (!state.popup.context)
    return state.surface.OwnerActive() && EditorOverlayAllowed(state) && !state.closing && !state.reload_invalidated
           && !ModSessionSuspended();
  auto context = il2cpp::GcHandle::Strong(state.popup.context.Get());
  auto view    = il2cpp::GcHandle::Strong(state.popup.view.Get());
  return context && view && dialog::Visible(view.Get<dialog::View>(), context.Get<MessageBoxContext>())
         && state.surface.OwnerActive()
         && dialog::Foreground(view.Get<dialog::View>(), context.Get<MessageBoxContext>()) && !state.closing
         && !state.reload_invalidated && !ModSessionSuspended();
}
bool TryDismissNativeDialog(NativeEditorDialog& popup)
{
  auto* context = popup.context.Get<MessageBoxContext>();
  if (!context)
    return true;
  if (!popup.view)
    popup.view = dialog::FindShowing(context);
  auto* view = popup.view.Get<dialog::View>();
  if (!view)
    return false; // A submitted popup can still be loading.
  const auto alive = unity::TryAlive(view);
  const auto bound = alive && alive.value ? view->TryContext() : il2cpp::CallResult<MessageBoxContext*>{};
  if ((alive && !alive.value) || (bound && bound.value != context)) {
    unity::Destroy(context);
    popup = {};
    return true;
  }
  if (!popup.exit_requested && dialog::Visible(view, context))
    popup.exit_requested = dialog::PressExit(view, context);
  return false;
}

enum class DialogClose { Waiting, Closed, Unconfirmed };

DialogClose DismissNativeDialog(NativeTextEntryState& state)
{
  if (TryDismissNativeDialog(state.popup))
    return DialogClose::Closed;
  if (state.close_deadline == Clock::time_point{})
    state.close_deadline = Clock::now() + kDialogWait;
  if (Clock::now() < state.close_deadline)
    return DialogClose::Waiting;
  // Keep one unresolved stock context under observation. Further editors can use the overlay until it detaches.
  state.retired = std::exchange(state.popup, {});
  return DialogClose::Unconfirmed;
}
void CleanupTextEntry()
{
  auto& state = NativeTextEntry();
  if (state.session.Active() || state.pending || state.opening || ModSessionSuspended())
    return;
  if (!state.surface.DestroySurface())
    return;
  if (DismissNativeDialog(state) == DialogClose::Waiting)
    return;
  if (state.capture) {
    Shortcut::ReleaseCapture(state.capture);
    state.capture = 0;
  }
  // The shared capture owner drains every held raw key/mouse input. Back polls Escape independently from
  // ScreenManager/EventSystem, so keep both native holds until that boundary has ended too.
  if (!Shortcut::CaptureBlocksShortcuts() && state.surface.RestoreInput()) {
    state.closing            = false;
    state.visit              = 0;
    state.reload_invalidated = false;
  }
}
void ValidateTextEntry()
{
  auto&      state = NativeTextEntry();
  const auto token = state.session_token;
  state.session.Draft(state.surface.Read());
  const auto valid = state.session.Validate();
  if (!state.session.Current(token))
    return;
  const auto* request = state.session.Request();
  state.surface.Status(state.session.Error().empty() ? request->help : state.session.Error(), valid);
}
bool MountEditor(NativeTextEntryState& state, il2cpp::Object* host, TextEntryRequest& request,
                 unity::RectTransform* viewport = nullptr)
{
  state.opening = true;
  state.surface.Build(host, request, state.click.method(), viewport);
  state.opening = false;
  if (!EditorCurrent(state))
    return false;
  state.session_token = state.session.Open(std::exchange(request, {}), [] { return EditorCurrent(NativeTextEntry()); });
  if (!state.session_token)
    return false;
  ValidateTextEntry();
  return state.session.Current(state.session_token);
}
void AdvancePendingEditor(NativeTextEntryState& state)
{
  auto  pending = state.pending;
  auto* context = state.popup.context.Get<MessageBoxContext>();
  if (pending->use_overlay) {
    const auto closed = DismissNativeDialog(state);
    if (closed == DialogClose::Waiting)
      return;
    if (closed == DialogClose::Unconfirmed) {
      CloseTextEntry();
      return;
    }
    if (state.pending != pending)
      return;
    if (!dialog::CanPresentOverlay() || !MountEditor(state, pending->host.Get<il2cpp::Object>(), pending->request))
      CloseTextEntry();
  } else {
    if (!state.popup.view)
      state.popup.view = dialog::FindShowing(context);
    if (state.pending != pending)
      return;
    auto* view = state.popup.view.Get<dialog::View>();
    if (!dialog::Visible(view, context)) {
      if (view || Clock::now() >= state.dialog_deadline)
        CloseTextEntry();
      return;
    }
    auto* viewport = view->Viewport();
    if (!dialog::Foreground(view, context)) {
      CloseTextEntry();
      return;
    }
    if (!SettingsTextEntrySurface::CanMount(viewport)) {
      if (Clock::now() >= state.dialog_deadline) {
        pending->use_overlay = true;
      }
      return;
    }
    try {
      if (!MountEditor(state, pending->host.Get<il2cpp::Object>(), pending->request, viewport))
        CloseTextEntry();
    } catch (...) {
      state.opening = false;
      if (state.pending == pending && !state.session.Active() && EditorPageCurrent(state)
          && state.surface.DestroySurface() && state.surface.RestoreInput()) {
        pending->use_overlay = true;
        return;
      }
      throw;
    }
  }
  if (state.pending == pending)
    state.pending.reset();
}
void ApplyTextEntry()
{
  auto&      state = NativeTextEntry();
  const auto token = state.session_token;
  state.session.Draft(state.surface.Read());
  const auto result = state.session.Apply();
  if (state.session_token != token)
    return;
  if (result == TextEntrySession::Result::Applied) {
    state.closing = true;
    RefreshActions();
    RequestPageRefresh();
  } else if (state.session.Current(token)) {
    state.surface.Status(state.session.Error(), false);
  }
}
void TextEntryClick(Il2CppObject* token, const MethodInfo*)
{
  auto& state = NativeTextEntry();
  if (!TextEntryThread() || !state.session.Active() || state.invoking || state.closing
      || !Shortcut::CaptureReady(state.capture))
    return;
  if (!token || !std::ranges::any_of(state.surface.tokens, [token](const auto& owned) { return token == owned.Get(); }))
    return;
  state.invoking = true;
  struct Guard {
    bool& value;
    ~Guard()
    { value = false; }
  } guard{state.invoking};
  try {
    if (!EditorCurrent(state)) {
      CloseTextEntry();
      return;
    }
    if (token == state.surface.tokens[0].Get())
      ApplyTextEntry();
    else if (token == state.surface.tokens[1].Get())
      CloseTextEntry();
    else if (token == state.surface.tokens[2].Get() && state.session.RecordAgain()) {
      state.capture = Shortcut::ClaimCapture();
      state.surface.Write(state.session.Value());
      ValidateTextEntry();
    }
  } catch (...) {
    CloseTextEntry();
  }
}
void NativeTextEntryFrame()
{
  auto& state = NativeTextEntry();
  if (!TextEntryThread() || ModSessionSuspended())
    return;
  try {
    TryDismissNativeDialog(state.retired);
    if (state.closing) {
      CleanupTextEntry();
      return;
    }
    if (state.pending) {
      if (EditorPageCurrent(state))
        AdvancePendingEditor(state);
      else
        CloseTextEntry();
      return;
    }
    if (!state.session.Active()) {
      DismissNativeDialog(state);
      return;
    }
    if (!EditorCurrent(state) || !state.session.Active()) {
      CloseTextEntry();
      return;
    }
    unity::Key::Poll();
    if (!Shortcut::CaptureReady(state.capture))
      return;
    if (unity::Key::Down(unity::KeyCode::Escape)) {
      CloseTextEntry();
      return;
    }
    if (state.session.Request()->record_frame) {
      const auto token   = state.session_token;
      const auto sampled = state.session.SampleRecording();
      if (!state.session.Current(token))
        return;
      if (sampled == TextEntrySession::Recording::Changed) {
        state.surface.Write(state.session.Value());
        ValidateTextEntry();
      } else if (sampled == TextEntrySession::Recording::Unavailable) {
        state.surface.Status(state.session.Error(), false);
      } else if (sampled == TextEntrySession::Recording::Stale) {
        CloseTextEntry();
      }
      return; // Return/KeypadEnter are recordable; only explicit Confirm submits a recording request.
    }
    const auto  token              = state.session_token;
    const auto* request            = state.session.Request();
    const auto  validation_notice  = request->validation_changed;
    const bool  validation_changed = validation_notice && validation_notice();
    if (!state.session.Current(token))
      return;
    if (validation_changed || state.surface.Read() != state.session.Value())
      ValidateTextEntry();
    if (!state.session.Active())
      return;
    if (unity::Key::Down(unity::KeyCode::Return) || unity::Key::Down(unity::KeyCode::KeypadEnter)) {
      if (!state.invoking) {
        state.invoking = true;
        struct Guard {
          bool& value;
          ~Guard()
          { value = false; }
        } guard{state.invoking};
        ApplyTextEntry();
      }
    }
  } catch (...) {
    state.opening = false;
    CloseTextEntry();
  }
}
void ResetNativeTextEntry()
{ NativeTextEntry().reload_invalidated = true; }
bool InstallNativeTextEntry()
{
  auto&      state  = NativeTextEntry();
  const auto schema = SettingsEditorToken::Class::Method<void()>(".ctor");
  if (!SettingsTextEntrySurface::Available() || !state.click.Initialize(schema.Info(), TextEntryClick))
    return false;
  state.thread    = std::this_thread::get_id();
  state.installed = true;
  return true;
}
} // namespace

bool mod_settings::TextEntryActive()
{ return TextEntryThread() && (NativeTextEntry().session.Active() || NativeTextEntry().pending); }
void mod_settings::CloseTextEntry()
{
  if (!TextEntryThread())
    return;
  auto& state        = NativeTextEntry();
  state.closing      = true;
  const auto pending = std::exchange(state.pending, {});
  state.session.Cancel(); // Revokes request identity before an optional cancel callback can reenter.
  try {
    if (pending && pending->request.cancel)
      pending->request.cancel();
  } catch (...) {
  }
}
bool mod_settings::OpenTextEntry(TextEntryRequest request)
{
  auto&      state = NativeTextEntry();
  const auto visit = CurrentPageVisit();
  auto       host  = il2cpp::GcHandle::Strong(InvokingActionWidget());
  if (!TextEntryThread() || ModSessionSuspended() || !TextEntryDelivery() || !host || !visit || !request.commit
      || state.invoking || (request.record_frame && !request.read_only) || TextEntryActive() || state.closing
      || state.opening || state.popup.context || state.surface.object || state.surface.HasInputHold()
      || Shortcut::CaptureBlocksShortcuts())
    return false;
  state.capture            = Shortcut::ClaimCapture();
  state.visit              = visit;
  state.reload_invalidated = false;
  state.native_requested   = request.native_dialog;
  try {
    if (request.native_dialog && !state.retired.context && EditorPageCurrent(state)) {
      auto pending = std::make_shared<PendingEditor>();
      auto context = dialog::MakeContext(request.title, "");
      if (context) {
        state.opening = true;
        const auto submitted =
            EditorPageCurrent(state) ? dialog::Show(context.Get<MessageBoxContext>()) : dialog::ShowResult::Refused;
        state.opening = false;
        if (submitted != dialog::ShowResult::Refused) {
          state.popup.context   = std::move(context);
          state.dialog_deadline = Clock::now() + kDialogWait;
          state.close_deadline  = {};
          pending->request      = std::move(request);
          pending->host         = std::move(host);
          state.pending         = std::move(pending);
          if (EditorPageCurrent(state))
            return true;
          CloseTextEntry();
          return false;
        }
        unity::Destroy(context.Get<MessageBoxContext>());
      }
    }
    if (EditorPageCurrent(state) && EditorOverlayAllowed(state)
        && MountEditor(state, host.Get<il2cpp::Object>(), request))
      return true;
  } catch (...) {
  }
  state.opening      = false;
  static bool warned = false;
  if (!std::exchange(warned, true))
    spdlog::warn("[NativeSettingsTextEntry] native editor unavailable");
  CloseTextEntry();
  return false;
}
const Feature kNativeSettingsTextEntry{"NativeSettingsTextEntry",     &Config::Patches::nativesettingshooks,
                                       InstallNativeTextEntry,        NativeTextEntryFrame,
                                       InstallRequirement::kOptional, ResetNativeTextEntry};
#else
namespace
{
bool InstallNativeTextEntry()
{ return false; }
} // namespace
const Feature kNativeSettingsTextEntry{"NativeSettingsTextEntry", &Config::Patches::nativesettingshooks,
                                       InstallNativeTextEntry};
#endif

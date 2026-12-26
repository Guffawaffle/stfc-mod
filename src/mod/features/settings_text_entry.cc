// Native Settings exact text/number entry. Canonical models own validation, mutation and persistence; this owner
// holds one native editor, its page visit and Back/EventSystem suppression through the dismissal key release.
#include "game/settings_text_entry.h"
#include "config.h"
#include "features/features.h"
#include "features/settings_dialog.h"
#include "features/settings_shortcut_editor.h"
#include "features/settings_tracker_editor.h"
#include "frame.h"
#include "game/settings_native_dialog.h"
#include "settings/maintenance.h"
#include "settings/native_boolean_callback.h"
#include "settings/native_controls.h"
#include "settings/native_text_entry.h"
#include "shortcuts.h"
#include "text.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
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
  il2cpp::GcHandle host, label;
  bool             use_overlay = false;
};

struct NativeEditorDialog {
  il2cpp::GcHandle context, view;
  bool             exit_requested = false;
};

struct InlineSettingHelp {
  il2cpp::GcHandle widget, row, label, text, object, rect, token;
  PageVisitToken   visit;
};

struct NativeTextEntryState {
  SettingsTextEntrySurface                     surface;
  SettingsShortcutEditor                       shortcuts;
  std::shared_ptr<SettingsPreview>             preview;
  bool                                         dialogs_available = false, focus_pending = false;
  float                                        status_end = 0.f;
  TextEntrySession                             session;
  NativeCallback<void>                         click, help_click;
  std::map<il2cpp::Object*, InlineSettingHelp> row_help;
  Clock::time_point                            next_help_layout;
  Shortcut::CaptureToken                       capture       = 0;
  PageVisitToken                               visit         = 0;
  TextEntrySession::Token                      session_token = 0;
  std::optional<std::uint64_t>                 editor_generation;
  std::shared_ptr<PendingEditor>               pending;
  NativeEditorDialog                           popup, retired;
  Clock::time_point                            dialog_deadline, close_deadline;
  std::thread::id                              thread;
  bool                                         installed = false, invoking = false, closing = false, opening = false;
  bool                                         reload_invalidated       = false;
  bool                                         native_requested         = false;
  bool                                         shortcut_refresh_pending = false;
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
bool OpenSettingsEditor(TextEntryRequest request, il2cpp::Object* widget, TextLocalizer* label, PageVisitToken visit);

bool InlineHelpCurrent(const InlineSettingHelp& help, PageVisitToken visit)
{
  auto* widget = help.widget.Get<il2cpp::Object>();
  if (!visit || help.visit != visit || !unity::Alive(widget) || !help.row || !unity::Alive(help.label.Get()))
    return false;
  const auto row = widget->TryCall<"get_Context", SettingsOptionContext*>();
  return row && row.value == help.row.Get();
}

void RetireInlineHelp(InlineSettingHelp& help)
{
  help.token.Reset();
  if (auto* object = help.object.Get<unity::GameObject>(); unity::Alive(object)) {
    object->SetActive(false);
    unity::Destroy(object);
  }
}

void UpdateInlineHelp(InlineSettingHelp& help)
{
  auto* text   = help.text.Get<unity::TMP_Text>();
  auto* object = help.object.Get<unity::GameObject>();
  auto* button = help.rect.Get<unity::RectTransform>();
  if (!unity::Alive(text) || !unity::Alive(object) || !unity::Alive(button))
    return;
  auto*       transform = text->transform();
  auto*       area      = transform ? transform->As<unity::RectTransform>() : nullptr;
  auto*       owner     = help.widget.Get<il2cpp::Object>()->As<unity::Component>();
  auto*       row       = owner && owner->transform() ? owner->transform()->As<unity::RectTransform>() : nullptr;
  const auto  glyph     = text->TryCall<"get_textBounds", unity::Bounds>();
  const float font      = text->fontSize();
  const bool  ready     = area && row && glyph && glyph.value.extents.x > 0 && std::isfinite(font) && font > 0;
  bool        fits      = false;
  if (ready) {
    const auto bounds             = area->rect();
    const auto row_box            = row->rect();
    const auto& [center, extents] = glyph.value;
    const float size              = font * kInlineHelpSize;
    const float left              = center.x + extents.x + font * kInlineHelpGap;
    const auto  low               = row->InverseTransformPoint(area->TransformPoint({left, center.y - size * .5f, 0}));
    const auto  high = row->InverseTransformPoint(area->TransformPoint({left + size, center.y + size * .5f, 0}));
    fits             = row_box.width > 0 && row_box.height > 0 && low.x >= row_box.x && low.y >= row_box.y
                       && high.x <= row_box.x + row_box.width * .65f && high.y <= row_box.y + row_box.height;
    if (fits) {
      const unity::Vector2 offset{left - (bounds.x + bounds.width * .5f), center.y - (bounds.y + bounds.height * .5f)};
      const auto           before = button->anchoredPosition();
      if (before.x != offset.x || before.y != offset.y)
        button->SetAnchoredPosition(offset);
    }
  }
  const auto active = object->TryCall<"get_activeSelf", bool>();
  if (active && active.value != fits)
    object->SetActive(fits);
}

void OpenInlineHelp(Il2CppObject* token)
{
  if (!token || !TextEntryThread() || ModSessionSuspended() || !unity::Application::isFocused()
      || !dialog::CanPresentOverlay())
    return;
  auto&      helps = NativeTextEntry().row_help;
  const auto found =
      std::ranges::find_if(helps, [token](const auto& entry) { return entry.second.token.Get() == token; });
  const auto visit = CurrentPageVisit();
  if (found == helps.end() || !InlineHelpCurrent(found->second, visit))
    return;
  const auto& help   = found->second;
  auto        object = il2cpp::GcHandle::Strong(help.object.Get());
  const auto  active = unity::Alive(object.Get())
                           ? object.Get<unity::GameObject>()->TryCall<"get_activeInHierarchy", bool>()
                           : il2cpp::CallResult<bool>{};
  if (!active || !active.value)
    return;
  auto host  = il2cpp::GcHandle::Strong(help.widget.Get());
  auto label = il2cpp::GcHandle::Strong(help.label.Get());
  auto item  = SettingItemForRow(help.row.Get<SettingsOptionContext>(), visit);
  if (!item || !host || !label)
    return;
  if (const auto* slider = std::get_if<SliderSetting*>(&*item); slider && (*slider)->exact_editor)
    *item = (*slider)->exact_editor;
  try {
    if (const auto setting = SettingMaintenanceFor(*item); setting && IsPageVisitCurrent(visit))
      OpenSettingsEditor(SettingDetailsRequest(*setting), host.Get<il2cpp::Object>(), label.Get<TextLocalizer>(),
                         visit);
  } catch (...) {
  }
}

void InlineHelpClick(Il2CppObject* token, const MethodInfo*)
{
  if (!token || !TextEntryThread() || ModSessionSuspended() || !unity::Application::isFocused())
    return;
  const auto& helps = NativeTextEntry().row_help;
  const auto  found =
      std::ranges::find_if(helps, [token](const auto& entry) { return entry.second.token.Get() == token; });
  const auto visit = CurrentPageVisit();
  if (found == helps.end() || !InlineHelpCurrent(found->second, visit))
    return;
  auto identity = std::make_shared<il2cpp::GcHandle>(il2cpp::GcHandle::Strong(token));
  if (identity->Get())
    RunAfterSettingsSearchInput(found->second.row.Get<SettingsOptionContext>(), visit,
                                [identity] { OpenInlineHelp(identity->Get()); });
}

void RefreshInlineHelp(NativeTextEntryState& state)
{
  if (state.row_help.empty())
    return;
  const auto visit = CurrentPageVisit();
  const auto now   = Clock::now();
  const bool place = now >= state.next_help_layout;
  if (place)
    state.next_help_layout = now + std::chrono::milliseconds(100);
  for (auto it = state.row_help.begin(); it != state.row_help.end();) {
    if (!InlineHelpCurrent(it->second, visit) || !unity::Alive(it->second.object.Get())) {
      auto retired = std::move(it->second);
      it           = state.row_help.erase(it);
      RetireInlineHelp(retired);
    } else {
      if (place)
        UpdateInlineHelp(it->second);
      ++it;
    }
  }
}
bool EditorOwnsInput(const NativeTextEntryState& state)
{
  return !state.closing && !state.reload_invalidated && !ModSessionSuspended()
         && Shortcut::CaptureOwnedBy(state.capture)
         && (!state.editor_generation || *state.editor_generation == Config::ActivationGeneration());
}
bool EditorPageCurrent(const NativeTextEntryState& state)
{
  const auto visit   = state.visit;
  const auto capture = state.capture;
  return EditorOwnsInput(state) && IsPageVisitCurrent(visit) && state.visit == visit && state.capture == capture
         && EditorOwnsInput(state);
}
bool EditorPageInteractive(const NativeTextEntryState& state)
{ return unity::Application::isFocused() && EditorPageCurrent(state); }
bool EditorOverlayAllowed(const NativeTextEntryState& state)
{ return (!state.native_requested && !state.retired.context) || dialog::CanPresentOverlay(); }
bool EditorCurrent(NativeTextEntryState& state)
{
  // Losing application focus leaves the owning page and dialog in place.
  if (!EditorPageCurrent(state))
    return false;
  // A MessageBox view can be recycled while a button callback or a Return press is still pending.
  if (!state.popup.context)
    return unity::Alive(state.surface.object.Get()) && state.surface.OwnerActive() && EditorOverlayAllowed(state)
           && EditorOwnsInput(state);
  auto context = il2cpp::GcHandle::Strong(state.popup.context.Get());
  auto view    = il2cpp::GcHandle::Strong(state.popup.view.Get());
  return context && view && ModDialogMounted()
         && dialog::Visible(view.Get<dialog::View>(), context.Get<MessageBoxContext>()) && state.surface.OwnerActive()
         && dialog::Foreground(view.Get<dialog::View>(), context.Get<MessageBoxContext>()) && EditorOwnsInput(state);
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
  UnmountModDialog();
  state.shortcuts                = {};
  state.preview.reset();
  state.focus_pending            = false;
  state.shortcut_refresh_pending = false;
  state.status_end               = 0.f;
  if (!state.surface.DestroySurface())
    return;
  state.surface.owner.Reset();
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
    state.editor_generation.reset();
  }
}
void ShowEditorStatus(NativeTextEntryState& state, std::string_view message, bool valid)
{
  if (auto editor = state.preview) {
    editor->Status(valid ? std::string_view{} : message);
    return;
  }
  if (!state.popup.context) {
    state.surface.Status(message, valid);
    return;
  }
  if (auto* status = state.surface.status.Get<unity::TMP_Text>(); unity::Alive(status)) {
    status->SetText(message);
    status->SetColor(valid ? kDialogTextColor : kDialogWarningColor);
    state.status_end = std::max(state.status_end, FitDialogText(status, 94.f, 60.f));
    SetModDialogHeight(state.status_end + 12.f);
  } else if (!valid) {
    // Read-only help uses the game's scrolling text area.
    SetModDialogText(message);
  }
  if (auto* apply = ModDialogButtonOf("Save"); unity::Alive(apply))
    apply->OverrideInteractable(valid);
}

void ValidateTextEntry()
{
  auto&      state = NativeTextEntry();
  const auto token = state.session_token;
  if (const auto* request = state.session.Request(); request && request->shortcut) {
    auto       shortcut = request->shortcut;
    const auto help     = request->help;
    if (state.popup.context)
      state.shortcuts.Refresh(*shortcut, help);
    else
      state.surface.ShowShortcut(*shortcut, help);
    return;
  }
  if (state.surface.input)
    state.session.Draft(state.surface.Read());
  const auto valid = state.session.Validate();
  if (!state.session.Current(token))
    return;
  const auto message = state.session.Error().empty() ? state.session.Request()->help : state.session.Error();
  ShowEditorStatus(state, message, valid);
}

void DispatchEditorClick(std::string_view id, size_t overlay_button = 0);

bool MountGameEditor(NativeTextEntryState& state, const TextEntryRequest& request)
{
  ModDialog box{.title = request.title};
  box.click = [capture = state.capture](std::string_view id) {
    if (NativeTextEntry().capture == capture)
      DispatchEditorClick(id);
  };
  if (request.Preview()) {
    box.block_backdrop = true;
    if (request.sync)
      state.preview = ConfigureSyncEditor(box, request.sync);
    else {
      auto editor = std::make_shared<SettingsTrackerEditor>();
      editor->Configure(box, request.tracker);
      state.preview = std::move(editor);
    }
  } else if (request.shortcut) {
    state.shortcuts.Configure(box);
    box.build = [&state](unity::Transform* body, il2cpp::Object* font) { return state.shortcuts.Build(body, font); };
  } else {
    box.buttons = {{"Cancel", "CANCEL"}, {"Save", AsciiStrToUpper(request.apply_label), true}};
    if (request.read_only && request.value.empty()) {
      box.text = request.help;
    } else {
      box.height = 170.f;
      box.build  = [&state, value = request.value, read_only = request.read_only](unity::Transform* body,
                                                                                  il2cpp::Object*   font) {
        auto* input  = AddDialogInput(body, font);
        auto* status = AddDialogText(body, "Status", font, 22.f, {kModDialogWidth, 60.f}, {0.f, -124.f},
                                     unity::TMP_Text::Alignment::Top);
        if (!input || !status)
          return false;
        state.surface.BindField(input, value, read_only);
        state.surface.status = il2cpp::GcHandle::Weak(status);
        return bool(state.surface.status);
      };
    }
  }
  return MountModDialog(state.popup.view.Get<dialog::View>(), state.popup.context.Get<MessageBoxContext>(),
                        std::move(box));
}

bool MountEditor(NativeTextEntryState& state, il2cpp::Object* host, TextLocalizer* label, TextEntryRequest& request)
{
  state.opening = true;
  if (!state.surface.OwnerActive()) {
    state.opening = false;
    return false;
  }
  if (state.popup.context) {
    if (!MountGameEditor(state, request)) {
      state.opening = false;
      return false;
    }
    state.focus_pending = !request.read_only && !request.shortcut && !request.Preview();
  } else {
    state.surface.BuildOverlay(host, label, request, state.click.method());
  }
  state.opening = false;
  if (!unity::Application::isFocused() || !EditorCurrent(state))
    return false;
  state.session_token = state.session.Open(
      std::exchange(request, {}), [] { return unity::Application::isFocused() && EditorCurrent(NativeTextEntry()); });
  if (!state.session_token)
    return false;
  ValidateTextEntry();
  return state.session.Current(state.session_token);
}

void UseOverlay(NativeTextEntryState& state, const std::shared_ptr<PendingEditor>& pending)
{
  state.opening = false;
  if (state.pending != pending || state.session.Active() || !EditorPageInteractive(state)) {
    CloseTextEntry();
    return;
  }
  // The plain text overlay cannot host a settings preview. Leave the direct settings available.
  if (pending->request.Preview()) {
    spdlog::warn("[NativeSettingsTextEntry] Settings preview unavailable");
    CloseTextEntry();
    return;
  }
  UnmountModDialog();
  state.shortcuts     = {};
  state.focus_pending = false;
  // Keep Back and navigation suppressed through dismissal and the fallback.
  if (!state.surface.DestroySurface()) {
    CloseTextEntry();
    return;
  }
  spdlog::warn("[NativeSettingsTextEntry] game controls unavailable, using the fallback editor");
  pending->use_overlay = true;
}
// Remember the exact stock view even when a screenshot interrupts opening.
// If the game recycles it before focus returns, teardown can still identify it.
void RememberPendingView(NativeTextEntryState& state, const std::shared_ptr<PendingEditor>& pending)
{
  if (state.pending != pending)
    return;
  auto* context = state.popup.context.Get<MessageBoxContext>();
  if (!state.popup.view) {
    auto view = dialog::FindShowing(context);
    if (state.pending == pending && !state.popup.view)
      state.popup.view = std::move(view);
  }
  if (state.pending == pending && pending->request.Preview() && state.popup.view
      && !ShieldPendingModDialog(state.popup.view.Get<dialog::View>(), context))
    CloseTextEntry();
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
    if (!dialog::CanPresentOverlay()
        || !MountEditor(state, pending->host.Get<il2cpp::Object>(), pending->label.Get<TextLocalizer>(),
                        pending->request))
      CloseTextEntry();
  } else {
    RememberPendingView(state, pending);
    if (state.pending != pending)
      return;
    auto* view = state.popup.view.Get<dialog::View>();
    if (!dialog::Visible(view, context)) {
      if (view || Clock::now() >= state.dialog_deadline)
        CloseTextEntry();
      return;
    }
    if (!dialog::Foreground(view, context)) {
      CloseTextEntry();
      return;
    }
    if (!ModDialogCanMount(view, context)) {
      if (Clock::now() >= state.dialog_deadline)
        UseOverlay(state, pending);
      return;
    }
    try {
      if (!MountEditor(state, pending->host.Get<il2cpp::Object>(), pending->label.Get<TextLocalizer>(),
                       pending->request)) {
        UseOverlay(state, pending);
        return;
      }
    } catch (...) {
      UseOverlay(state, pending);
      return;
    }
  }
  if (state.pending == pending)
    state.pending.reset();
}
void ApplyTextEntry()
{
  auto&      state = NativeTextEntry();
  const auto token = state.session_token;
  if (!state.session.Request()->shortcut && state.surface.input)
    state.session.Draft(state.surface.Read());
  const auto result = state.session.Apply();
  if (state.session_token != token)
    return;
  if (result == TextEntrySession::Result::Applied) {
    state.closing = true;
    RefreshActions();
    RequestPageRefresh();
  } else if (state.session.Current(token)) {
    if (state.session.Request()->shortcut)
      ValidateTextEntry();
    else
      ShowEditorStatus(state, state.session.Error(), false);
  }
}
void TextEntryClick(Il2CppObject* token, const MethodInfo*)
{
  auto& state = NativeTextEntry();
  if (!token || !TextEntryThread() || state.popup.context)
    return;
  const auto& buttons = state.surface.buttons;
  const auto  button = std::ranges::find_if(buttons, [token](const auto& owned) { return token == owned.token.Get(); });
  if (button == buttons.end())
    return;
  const auto index = static_cast<size_t>(button - buttons.begin());
  if (index == SettingsTextEntrySurface::Save)
    DispatchEditorClick("Save");
  else if (index == SettingsTextEntrySurface::Cancel)
    DispatchEditorClick("Cancel");
  else
    DispatchEditorClick({}, index);
}

void DispatchEditorClick(std::string_view id, size_t overlay_button)
{
  auto& state = NativeTextEntry();
  if (!TextEntryThread() || !state.session.Active() || state.invoking || state.closing || state.opening
      || !Shortcut::CaptureReady(state.capture) || !unity::Application::isFocused())
    return;
  const auto session = state.session_token;
  state.invoking     = true;
  struct Guard {
    bool& value;
    ~Guard()
    { value = false; }
  } guard{state.invoking};
  try {
    if (!EditorCurrent(state) || !state.session.Current(session)) {
      CloseTextEntry();
      return;
    }
    if (!unity::Application::isFocused())
      return;
    if (auto editor = state.preview) {
      if (id != "Cancel" && !editor->ReadControls()) {
        CloseTextEntry();
        return;
      }
      if (id == "Save" || id == "Cancel") {
        if (editor->Navigate(id == "Save") || !state.session.Current(session))
          return;
      } else {
        if (!editor->Click(id))
          CloseTextEntry();
        return;
      }
    }
    if (id == "Save")
      ApplyTextEntry();
    else if (id == "Cancel")
      CloseTextEntry();
    else if (auto shortcut = state.session.Request()->shortcut) {
      if (state.popup.context)
        state.shortcuts.Click(*shortcut, id);
      else
        state.surface.ShortcutClick(*shortcut, overlay_button);
      if (state.session.Current(session))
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
    RefreshInlineHelp(state);
    TryDismissNativeDialog(state.retired);
    if (state.closing) {
      CleanupTextEntry();
      return;
    }
    if (const auto pending = state.pending) {
      if (!EditorPageCurrent(state) || state.pending != pending) {
        CloseTextEntry();
      } else if (unity::Application::isFocused()) {
        AdvancePendingEditor(state);
      } else if (KeepTextEntryOnBlur(pending->request, TextEntryStage::Opening) && state.surface.OwnerActive()) {
        // A screenshot can take focus while the game is still loading the box.
        Shortcut::PauseCapture(state.capture);
        state.dialog_deadline = Clock::now() + kDialogWait;
        RememberPendingView(state, pending);
      } else {
        CloseTextEntry();
      }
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
    const auto session      = state.session_token;
    const auto shortcut     = state.session.Request()->shortcut;
    const bool keep_on_blur = KeepTextEntryOnBlur(*state.session.Request(), TextEntryStage::Active);
    const bool preview      = state.session.Request()->Preview();
    const bool focused      = unity::Application::isFocused();
    if (preview) {
      const bool blocked = !focused || !Shortcut::CaptureReady(state.capture);
      const bool ok      = PauseModDialogPointer(blocked);
      if (!state.session.Current(session))
        return;
      if (!ok) {
        CloseTextEntry();
        return;
      }
    }
    if (!focused) {
      if (!keep_on_blur) {
        CloseTextEntry();
      } else {
        // The application can lose focus after the shared input poll ran for this frame.
        Shortcut::PauseCapture(state.capture);
        if (shortcut && shortcut->recording()) {
          shortcut->Click(ShortcutCommand::Stop);
          state.shortcut_refresh_pending = true;
        }
      }
      return;
    }
    if (std::exchange(state.shortcut_refresh_pending, false)) {
      ValidateTextEntry();
      if (!state.session.Current(session))
        return;
    }
    if (state.popup.context) {
      ModDialogFrame();
      if (std::exchange(state.focus_pending, false) && state.session.Active())
        state.surface.Focus();
      if (!state.session.Active())
        return;
    }
    unity::Key::Poll();
    if (!Shortcut::CaptureReady(state.capture))
      return;
    const bool escape = unity::Key::Down(unity::KeyCode::Escape);
    if (shortcut) {
      if (escape && (shortcut->recording() || shortcut->typing())) {
        shortcut->Click(ShortcutCommand::Stop);
        ValidateTextEntry();
      } else if (escape) {
        CloseTextEntry();
      } else if (shortcut->recording()) {
        const auto before = shortcut->warning();
        shortcut->Frame();
        if (state.session.Current(session) && (!shortcut->recording() || shortcut->warning() != before))
          ValidateTextEntry();
      }
      return; // Enter is a bindable key. Saving always requires a click.
    }
    if (escape) {
      if (auto editor = state.preview; editor && editor->DismissPicker())
        return;
      CloseTextEntry();
      return;
    }
    if (auto editor = state.preview) {
      if (!editor->ReadControls())
        CloseTextEntry();
      return;
    }
    const auto  token              = state.session_token;
    const auto* request            = state.session.Request();
    const auto  validation_notice  = request->validation_changed;
    const bool  validation_changed = validation_notice && validation_notice();
    if (!state.session.Current(token))
      return;
    if (validation_changed || (state.surface.input && state.surface.Read() != state.session.Value()))
      ValidateTextEntry();
    if (!state.session.Active())
      return;
    if (state.session.Request()->apply_on_enter
        && (unity::Key::Down(unity::KeyCode::Return) || unity::Key::Down(unity::KeyCode::KeypadEnter))) {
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
  state.help_click.Initialize(schema.Info(), InlineHelpClick);
  state.dialogs_available = PrepareModDialogs();
  if (!state.dialogs_available)
    spdlog::warn("[NativeSettingsTextEntry] game dialogs unavailable, using the fallback editor");
  state.thread    = std::this_thread::get_id();
  state.installed = true;
  return true;
}
} // namespace

bool mod_settings::TextEntryActive()
{ return TextEntryThread() && (NativeTextEntry().session.Active() || NativeTextEntry().pending); }
bool mod_settings::NativePreviewAvailable()
{
  const auto& state = NativeTextEntry();
  return TextEntryThread() && state.dialogs_available && !state.retired.context && TextEntryDelivery();
}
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
namespace
{
bool OpenSettingsEditor(TextEntryRequest request, il2cpp::Object* widget, TextLocalizer* localizer,
                        PageVisitToken visit)
{
  if (!TextEntryThread() || ModSessionSuspended() || !unity::Application::isFocused())
    return false;
  auto& state = NativeTextEntry();
  auto  host  = il2cpp::GcHandle::Strong(widget);
  auto  label = il2cpp::GcHandle::Strong(localizer);
  if (!TextEntryDelivery() || !host || !label || !visit || !request.commit || state.invoking || TextEntryActive()
      || state.closing || state.opening || state.popup.context || state.surface.object || state.surface.HasInputHold()
      || Shortcut::CaptureBlocksShortcuts())
    return false;
  state.capture             = Shortcut::ClaimCapture();
  state.visit               = visit;
  state.reload_invalidated  = false;
  state.native_requested    = request.native_dialog;
  state.editor_generation =
      request.shortcut || request.Preview() ? std::optional{Config::ActivationGeneration()} : std::nullopt;
  try {
    if (!EditorPageInteractive(state)) {
      CloseTextEntry();
      return false;
    }
    state.opening = true;
    state.surface.BindOwner(host.Get<il2cpp::Object>());
    state.opening = false;
    if (request.native_dialog && state.dialogs_available && !state.retired.context && EditorPageInteractive(state)) {
      auto       pending = std::make_shared<PendingEditor>();
      const bool details = request.read_only && request.value.empty() && !request.shortcut;
      auto context = dialog::MakeContext(request.title, details ? std::string_view(request.help) : std::string_view{});
      if (context) {
        state.opening = true;
        const auto submitted =
            EditorPageInteractive(state) ? dialog::Show(context.Get<MessageBoxContext>()) : dialog::ShowResult::Refused;
        state.opening = false;
        if (submitted != dialog::ShowResult::Refused) {
          state.popup.context   = std::move(context);
          state.dialog_deadline = Clock::now() + kDialogWait;
          state.close_deadline  = {};
          pending->request      = std::move(request);
          pending->host         = std::move(host);
          pending->label        = std::move(label);
          state.pending         = std::move(pending);
          if (EditorPageInteractive(state))
            return true;
          CloseTextEntry();
          return false;
        }
        unity::Destroy(context.Get<MessageBoxContext>());
      }
    }
    if (!request.Preview() && EditorPageInteractive(state) && EditorOverlayAllowed(state)
        && MountEditor(state, host.Get<il2cpp::Object>(), label.Get<TextLocalizer>(), request))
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
} // namespace

bool mod_settings::OpenTextEntry(TextEntryRequest request)
{
  if (!TextEntryThread())
    return false;
  auto* widget = static_cast<SettingsActionWidget*>(InvokingActionWidget());
  return widget && OpenSettingsEditor(std::move(request), widget, widget->Label(), CurrentPageVisit());
}

bool mod_settings::native::OpenTextEntryOnRow(TextEntryRequest request, il2cpp::Object* widget, TextLocalizer* label,
                                              PageVisitToken visit)
{ return OpenSettingsEditor(std::move(request), widget, label, visit); }

void mod_settings::native::ShowInlineSettingHelp(il2cpp::Object* widget, SettingsOptionContext* row,
                                                 TextLocalizer* label)
{
  using namespace settings_text_entry_binding;
  auto& state = NativeTextEntry();
  if (!TextEntryThread() || !state.help_click.method() || ModSessionSuspended() || !widget || !row || !label)
    return;
  const auto visit = CurrentPageVisit();
  if (!visit)
    return;
  auto previous = state.row_help.find(widget);
  if (previous != state.row_help.end()) {
    if (previous->second.row.Get() == row && previous->second.label.Get() == label && previous->second.visit == visit)
      return;
    auto retired = std::move(previous->second);
    state.row_help.erase(previous);
    RetireInlineHelp(retired);
  }
  auto item = SettingItemForRow(row, visit);
  if (!item || !SettingMaintenanceFor(*item))
    return;
  auto  widget_root = il2cpp::GcHandle::Strong(widget);
  auto  row_root    = il2cpp::GcHandle::Strong(row);
  auto  label_root  = il2cpp::GcHandle::Strong(label);
  auto* target      = label->Target();
  auto* text        = target ? target->As<unity::TMP_Text>() : nullptr;
  auto  text_root   = il2cpp::GcHandle::Strong(text);
  if (!widget_root || !row_root || !label_root || !text_root || !unity::Alive(text))
    return;
  const auto font_size = text->fontSize();
  auto       font      = il2cpp::GcHandle::Strong(text->font());
  if (!font || !std::isfinite(font_size) || font_size <= 0 || !text->transform())
    return;
  InlineSettingHelp help{il2cpp::GcHandle::Weak(widget),
                         il2cpp::GcHandle::Weak(row),
                         il2cpp::GcHandle::Weak(label),
                         il2cpp::GcHandle::Weak(text),
                         {},
                         {},
                         il2cpp::GcHandle::Strong(il2cpp::Allocate<SettingsEditorToken>()),
                         visit};
  try {
    auto part        = Object("CommunityMod_InlineSettingHelp", text->transform());
    help.object      = std::move(part.root);
    help.rect        = il2cpp::GcHandle::Weak(part.rect);
    const float size = font_size * kInlineHelpSize;
    part.rect->Place({.5f, .5f}, {.5f, .5f}, {0, .5f}, {size, size}, {0, 0});
    auto* image  = Image(part, {.18f, .34f, .43f, 1});
    auto* button = Add<unity::Button>(part.object);
    Checked<"set_targetGraphic", void(unity::Image*)>(button, image);
    Label(part.rect, font.Get<il2cpp::Object>(), "Mark", {size, size}, {0, 0}, font_size * .8f, "?");
    auto* ignore = Add<unity::LayoutElement>(part.object);
    Checked<"set_ignoreLayout", void(bool)>(ignore, true);
    BindClick(button, help.token.Get<SettingsEditorToken>(), state.help_click.method());
    if (help.text && help.rect && InlineHelpCurrent(help, CurrentPageVisit()) && !state.row_help.contains(widget)) {
      state.row_help.emplace(widget, std::move(help));
      state.next_help_layout = {};
      return;
    }
  } catch (...) {
  }
  RetireInlineHelp(help);
}

const Feature kNativeSettingsTextEntry{"NativeSettingsTextEntry",     &Config::Patches::nativesettingshooks,
                                       InstallNativeTextEntry,        NativeTextEntryFrame,
                                       InstallRequirement::kOptional, ResetNativeTextEntry};
#else
void mod_settings::native::ShowInlineSettingHelp(il2cpp::Object*, SettingsOptionContext*, TextLocalizer*) {}
bool mod_settings::native::OpenTextEntryOnRow(TextEntryRequest, il2cpp::Object*, TextLocalizer*, PageVisitToken)
{ return false; }
namespace
{
bool InstallNativeTextEntry()
{ return false; }
} // namespace
const Feature kNativeSettingsTextEntry{"NativeSettingsTextEntry", &Config::Patches::nativesettingshooks,
                                       InstallNativeTextEntry};
#endif

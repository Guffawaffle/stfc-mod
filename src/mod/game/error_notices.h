#pragma once

#include "app.h"
#include "server.h"
#include "settings.h"
#include "ui.h"

#include <format>
#include <string>
#include <string_view>

namespace error_notice
{
using Ref = settings_binding::ReferenceObject;

// Both delegates created by GameService.ImmediateFullSync share a fresh receiver.
// Match that exact receiver rather than attributing the next server reply to a key press.
struct SyncCompletion : il2cpp::Object {
  using Class =
      il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Services", "GameService/<>c__DisplayClass51_0">;
};

// Read fields on the runtime's closed CallbackContainer<int>, not on the closure.
inline SyncCompletion* CompletionReceiver(il2cpp::Object* callbacks)
{
  if (!callbacks)
    return nullptr;
  using Delegate = settings_binding::ReferenceDelegate;
  auto* success  = reinterpret_cast<Il2CppDelegate*>(callbacks->Field<"_onSuccess", Delegate*>());
  auto* failure  = reinterpret_cast<Il2CppDelegate*>(callbacks->Field<"_onError", Delegate*>());
  if (!success || !failure || !success->target || success->target != failure->target
      || success->target->klass != SyncCompletion::Class::Raw())
    return nullptr;
  return static_cast<SyncCompletion*>(success->target);
}

struct Dispatcher : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.Networking.Core", "RequestDispatcher">;

  std::string Blocker()
  {
    auto* requests = Field<"_inprogressRequests", Ref*>();
    if (!requests)
      return "Waiting for the request list";
    const auto count = static_cast<il2cpp::Object*>(requests)->TryCall<"get_Count", int32_t>();
    if (!count || count.value < 0)
      return "Cannot check pending requests";
    if (count.value)
      return std::format("Waiting for {} server request{}", count.value, count.value == 1 ? "" : "s");
    return {};
  }
};

struct SyncService : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Services", "GameService">;

  std::string Blocker()
  {
    // Client 283 can leave GameState at its initial value after both startup syncs have
    // completed. Accept that case only with the same positive readiness and idle checks
    // as RUNNING. Initialization, inconsistent, fatal and unknown states still block.
    constexpr int32_t kInitial = 0;
    constexpr int32_t kRunning = 3;
    const auto        state    = TryCall<"get_State", int32_t>();
    if (!state)
      return "Cannot read game service state";
    if (state.value != kInitial && state.value != kRunning)
      return std::format("Game service is not ready (state {})", state.value);
    const auto stopped = TryCall<"get_IsStopped", bool>();
    const auto paused  = TryCall<"get_IsApplicationPaused", bool>();
    if (!stopped || !paused)
      return "Cannot check game service availability";
    if (stopped.value)
      return "Game service stopped";
    if (paused.value)
      return "Game is paused";
    static const bool available = SyncService::Class::HasField<"_syncRunning", int32_t>()
                                  && SyncService::Class::HasField<"_doSyncAfterSyncCompletes", bool>()
                                  && SyncService::Class::HasField<"_rtcDisconnected", bool>();
    if (!available)
      return "Cannot check sync state";
    if (!Field<"_staticSyncCompleted", bool>())
      return "Waiting for game data";
    if (!Field<"_fullSyncCompleted", bool>())
      return "Waiting for the initial sync";
    if (Field<"_rtcDisconnected", bool>())
      return "Waiting for the live connection";
    if (Field<"_syncRunning", int32_t>() != 0)
      return "A background sync is running";
    if (Field<"_doSyncAfterSyncCompletes", bool>())
      return "A background sync is queued";
    // Regular sync has its own flag. Full sync and game actions share this dispatcher.
    auto* dispatcher = Call<"get_Dispatcher", Dispatcher*>();
    return dispatcher ? dispatcher->Blocker() : "Waiting for the request dispatcher";
  }
};

struct SyncManager : MonoSingleton<SyncManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Game", "GameManager">;
  struct Cache {
    SyncService* service;
  };
  SyncService* CurrentService()
  {
    const auto ready = TryCall<"get_ServiceReady", bool>();
    return ready && ready.value ? CallOnField<"_cachedService", Cache, "get_Service", SyncService*>() : nullptr;
  }
};

inline std::string GameBlocker(PrimeApp* app)
{
  if (!app)
    return "Game unavailable";
  const auto reload = app->TryCall<"get_IsReloading", bool>();
  const auto ready  = app->TryCall<"get_GameServerInitialized", bool>();
  if (!reload || !ready)
    return "Cannot check login status";
  if (reload.value)
    return "Game is reloading";
  if (!ready.value)
    return "Waiting for the game server";
  return {};
}

inline std::string RefreshBlocker(PrimeApp* app)
{
  if (auto reason = GameBlocker(app); !reason.empty())
    return reason;
  auto* sections = Hub::Sections();
  if (!sections)
    return "Waiting for the game screen";
  const auto changing = sections->TryIsSectionChangeInProgress();
  if (!changing || changing.value)
    return "Waiting for the screen to finish loading";
  const auto current = sections->CurrentSection();
  if (current == SectionID::AppInit || current == SectionID::Login || current == SectionID::ServerTransferProgress)
    return "Waiting for login or server transfer";
  const auto dialog = GameMessageBox::TryCall<"get_IsMessageBoxVisible", bool>();
  if (!dialog)
    return "Cannot check open dialogs";
  if (dialog.value)
    return "Close the active dialog first";
  const auto manager = settings_binding::ExistingSingleton<SyncManager>();
  if (!manager || !manager.value)
    return "Waiting for the game manager";
  auto* service = manager.value->CurrentService();
  if (!service)
    return "Waiting for the game service";
  if (auto reason = service->Blocker(); !reason.empty())
    return reason;
  return app == Hub::App() ? "" : "Game session changed";
}

inline bool Refresh(PrimeApp* app)
{
  // Same null CallbackContainer<int> as DefaultMesssageCreator.OnSelectionCallback. The client owns
  // the request, normal periodic sync suspension and the success and failure continuations.
  return app->TryCall<"FullSync", void(Ref*)>(nullptr).succeeded;
}

struct UI : MonoSingleton<UI> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.SharedFeatures", "UIManager">;

  static bool Show(LocaleTextContext* text)
  {
    const auto ui = settings_binding::ExistingSingleton<UI>();
    return text && ui && ui.value && ui.value->Field<"_transientBoxPopup", Ref*>()
           && ui.value->TryCall<"ShowTransientBox", void(LocaleTextContext*)>(text);
  }

  static void Status(std::string_view text)
  {
    auto message  = il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(il2cpp::NewString(text)));
    auto category = il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(il2cpp::NewString("")));
    if (!message || !category)
      return;
    auto context = il2cpp::GcHandle::Strong(il2cpp::New<LocaleTextContext>(
        reinterpret_cast<Il2CppString*>(message.Get()), reinterpret_cast<Il2CppString*>(category.Get())));
    if (context)
      Show(context.Get<LocaleTextContext>());
  }
};

struct DialogManager : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "ErrorDialogManager">;

  bool CanRedirect()
  {
    const auto override_enabled = TryCall<"get_IsDialogOverrideEnabled", bool>();
    const auto displayed        = TryCall<"get_IsDialogDisplayed", bool>();
    const auto available        = GameMessageBox::TryCall<"CanShow", bool>();
    return override_enabled && !override_enabled.value && displayed && !displayed.value && available && available.value;
  }
};

// The Ok layout is also used for actions such as Retry. Check the actual localized button
// before treating the dialog as an acknowledgement. Missing button metadata keeps the popup.
inline bool ConfirmButton(MessageBoxContext* context)
{
  auto* button = context->Call<"get_OKContext", GenericButtonContext*>();
  if (!button || !button->Interactable() || !button->Get<"OverrideLabelConfiguration", bool>())
    return false;
  const auto portrait = button->TryCall<"get_ShowMainTextPortrait", bool>();
  const auto resource = button->TryCall<"get_ResourceData", Ref*>();
  const auto timer    = button->TryCall<"get_TimerDataContext", Ref*>();
  if (!portrait || portrait.value || !resource || resource.value || !timer || timer.value)
    return false;
  auto* label = button->Get<"MainTextContext", LocaleTextContext*>();
  return label && label->Category() == "shared_common" && label->Identifier() == "shared_confirm_caps";
}

inline bool PlainDialog(MessageBoxContext* context)
{
  using Box               = MessageBoxContext::Class;
  static const bool known = Box::HasField<"ButtonMode", int32_t>()
                            && Box::HasField<"OnSelection", settings_binding::ReferenceDelegate*>()
                            && Box::HasField<"OnExit", Ref*>() && Box::HasField<"OnBackButton", Ref*>()
                            && Box::HasField<"ShowExitButton", bool>() && Box::HasField<"CustomButtonLeftKey", Ref*>()
                            && Box::HasField<"CustomButtonRightKey", Ref*>() && Box::HasField<"CostResources", Ref*>()
                            && Box::HasField<"DisplayResource", Ref*>() && Box::HasField<"ServerError", GSError*>();
  const auto        uses_pref = context->TryCall<"get_UsesEnabledPref", bool>();
  return known && uses_pref && !uses_pref.value && context->Field<"TitleDecorMode", int32_t>() == 2 // Error
         && context->Field<"ButtonMode", int32_t>() == 0 && context->Field<"AutoDismissOnAccept", bool>()
         && !context->Field<"ShowExitButton", bool>() && !context->Field<"OnExit", Ref*>()
         && !context->Field<"OnBackButton", Ref*>() && !context->Field<"CustomButtonLeftKey", Ref*>()
         && !context->Field<"CustomButtonRightKey", Ref*>() && !context->Field<"CostResources", Ref*>()
         && !context->Field<"DisplayResource", Ref*>() && ConfirmButton(context);
}

inline bool IsSyncCallback(const Il2CppDelegate* action)
{
  using Creator             = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "DefaultMesssageCreator">;
  static const auto* method = Creator::Method<void(MessageBoxResult)>("OnSelectionCallback").Info();
  // InvokeBound uses the boxed instance entry. Reject an incomplete or redirected binding.
  return action && method && method->methodPointer && method->virtualMethodPointer == method->methodPointer
         && action->method == method && action->method_ptr == method->methodPointer && action->target
         && action->target->klass == Creator::Raw()
         && !reinterpret_cast<const Il2CppMulticastDelegate*>(action)->delegates;
}
} // namespace error_notice

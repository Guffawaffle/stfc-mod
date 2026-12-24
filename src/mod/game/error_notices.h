#pragma once

#include "app.h"
#include "server.h"
#include "settings.h"
#include "ui.h"

#include <string_view>

namespace error_notice
{
using Ref = settings_binding::ReferenceObject;

struct Dispatcher : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.Networking.Core", "RequestDispatcher">;

  bool Idle()
  {
    auto* requests = Field<"_inprogressRequests", Ref*>();
    if (!requests)
      return false;
    const auto count = reinterpret_cast<il2cpp::Object*>(requests)->TryCall<"get_Count", int32_t>();
    return count && count.value == 0;
  }
};

struct SyncService : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Services", "GameService">;

  bool Ready()
  {
    constexpr int32_t kRunning  = 3; // GameState.GameStates.RUNNING
    const auto        state     = TryCall<"get_State", int32_t>();
    const auto        stopped   = TryCall<"get_IsStopped", bool>();
    const auto        paused    = TryCall<"get_IsApplicationPaused", bool>();
    static const bool available = SyncService::Class::HasField<"_syncRunning", int32_t>()
                                  && SyncService::Class::HasField<"_doSyncAfterSyncCompletes", bool>()
                                  && SyncService::Class::HasField<"_rtcDisconnected", bool>();
    return available && state && state.value == kRunning && stopped && !stopped.value && paused && !paused.value
           && Field<"_staticSyncCompleted", bool>() && Field<"_fullSyncCompleted", bool>()
           && !Field<"_rtcDisconnected", bool>();
  }

  bool Idle()
  {
    // _syncRunning only covers regular sync. Full sync and game actions also use this dispatcher.
    auto* dispatcher = Call<"get_Dispatcher", Dispatcher*>();
    return dispatcher && dispatcher->Idle() && Field<"_syncRunning", int32_t>() == 0
           && !Field<"_doSyncAfterSyncCompletes", bool>();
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

inline bool InGame(PrimeApp* app)
{
  if (!app)
    return false;
  const auto reload = app->TryCall<"get_IsReloading", bool>();
  const auto ready  = app->TryCall<"get_GameServerInitialized", bool>();
  return reload && !reload.value && ready && ready.value;
}

inline bool CanRefresh(PrimeApp* app)
{
  auto* sections = Hub::Sections();
  if (!sections || !InGame(app))
    return false;
  const auto changing = sections->TryIsSectionChangeInProgress();
  const auto current  = sections->CurrentSection();
  const auto dialog   = GameMessageBox::TryCall<"get_IsMessageBoxVisible", bool>();
  if (!changing || changing.value || current == SectionID::AppInit || current == SectionID::Login
      || current == SectionID::ServerTransferProgress || !dialog || dialog.value)
    return false;
  const auto manager = settings_binding::ExistingSingleton<SyncManager>();
  auto*      service = manager && manager.value ? manager.value->CurrentService() : nullptr;
  return service && service->Ready() && service->Idle() && app == Hub::App();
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
         && !context->Field<"DisplayResource", Ref*>();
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

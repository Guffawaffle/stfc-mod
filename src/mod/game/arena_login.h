#pragma once
#include "loading.h"
#include "server.h"

// Native server transition and login popup bindings used only by the Arena diagnostics.
namespace arena_login
{
struct Popup : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Login", "LoginErrorPopup">;
};
struct Holder : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Login", "LoginError">;
};
struct Task : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Login", "OpenLoginErrorActionTask">;
};
struct Manager : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Game", "GameManager">;
};
struct Instance : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "ServerInstanceInfo">;
};
struct Transfer : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ServerTransfer", "TransferReloadContext">;
};

inline bool IsNativeRetry(unity::UnityAction* action)
{
  if (!action || action->klass != unity::UnityAction::Class::Raw())
    return false;
  const auto*        cb     = reinterpret_cast<const Il2CppMulticastDelegate*>(action);
  const auto&        d      = cb->delegate;
  static const auto* method = Task::Class::Method<void()>("OnRetry").Info();
  if (!method || !method->methodPointer || cb->delegates || d.method != method || !d.target
      || d.target->klass != Task::Class::Raw() || d.method_ptr != method->methodPointer)
    return false;
  return Task::Class::HasField<"ForMaintenance", bool>()
         && !reinterpret_cast<Task*>(d.target)->Field<"ForMaintenance", bool>();
}

} // namespace arena_login

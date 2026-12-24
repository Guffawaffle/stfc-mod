#pragma once

#include "../src/mod/features/error_notices.cc"

namespace
{
void ErrorNoticeCases()
{
  using namespace std::chrono_literals;
  using namespace error_notice;

  auto&      prime = ValuesClass("Digit.Client.Core", "PrimeApp");
  static int calls = 0;
  AddMethod(prime, "FullSync", reinterpret_cast<void*>(+[](Il2CppObject*, Il2CppObject* callback, const MethodInfo*) {
              Require(callback == nullptr, "match the native confirmation's null completion callback");
              ++calls;
            }),
            T(void_class), {T(object_class)});
  PrimeApp app{};
  app.klass = &prime.klass;
  Require(Refresh(&app) && calls == 1, "the independent binding dispatches one native FullSync");

  const auto  start = Clock::time_point{123s};
  RefreshGate gate;
  Require(gate.Reserve(start) && !gate.Reserve(start), "first keydown reserves before synchronous reentry");
  Require(gate.Remaining(start + 1ms) == 60 && gate.Remaining(start + 59999ms) == 1,
          "cooldown feedback rounds up to a whole second");
  Require(!gate.Reserve(start + 59999ms) && gate.Reserve(start + 60s),
          "an early press neither dispatches nor extends the cooldown");

  for (int32_t code : {1, 7, 11, 15, 20, 21, 22})
    Require(Informational("activated_abilities", code), "known ability notice");
  Require(Informational("mirror_universe", 4) && Informational("mirror_universe", 5) && Informational("course", 22)
              && Informational("course", 23) && Informational("deployment", 7) && Informational("armadas", 21)
              && Informational("alliance", 18),
          "Rift, course, recall, Armada and completed alliance help notices");
  Require(!Informational("fleet", 14) && !Informational("course", 6) && !Informational("deployment", 5)
              && !Informational("activated_abilities", 6) && !Informational("activated_abilities", 2)
              && !Informational("network", 429) && !Informational("default", 429)
              && !Informational("mirror_universe", 15) && !Informational("activated_abilities", 4),
          "ambiguous repair, resource, desync, network and unrelated category codes retain normal behavior");
  Require(Navigation("navigation", "network_button_error_dialog_title", "navigation_error_7")
              && Navigation("navigation", "network_button_error_dialog_title", "navigation_error_8")
              && !Navigation("navigation", "other", "navigation_error_7")
              && !Navigation("hud", "network_button_error_dialog_title", "navigation_error_8")
              && !Navigation("navigation", "network_button_error_dialog_title", "navigation_error_1"),
          "navigation errors require the exact pair of text keys");
  auto&      owner      = ValuesClass("Digit.Client.UI", "DefaultMesssageCreator");
  static int recoveries = 0;
  auto&      method = AddMethod(owner, "OnSelectionCallback",
                                reinterpret_cast<void*>(+[](Il2CppObject*, MessageBoxResult result, const MethodInfo*) {
                             Require(static_cast<int32_t>(result) == 2, "forward the context result unchanged");
                             ++recoveries;
                                }),
                                T(void_class), {T(int_class)});
  Il2CppObject            target{&owner.klass};
  Il2CppMulticastDelegate action{};
  action.delegate.target     = &target;
  action.delegate.method     = &method;
  action.delegate.method_ptr = method.methodPointer;
  Require(IsSyncCallback(&action.delegate), "the original single-cast game recovery is recognized");
  manual_refresh.next = Clock::now() + 3s;
  Require(RunErrorRecovery(&action.delegate, static_cast<MessageBoxResult>(2)) && recoveries == 1 && calls == 1,
          "an existing manual cooldown cannot swallow or double the original confirmation");
  Require(manual_refresh.Remaining(Clock::now()) > 3 && RequestGameResync() == ResyncResult::CoolingDown && calls == 1,
          "automatic recovery guards the independent callable against another request");
  method.virtualMethodPointer = nullptr;
  Require(!IsSyncCallback(&action.delegate), "reject an unavailable native invoke entry");
  method.virtualMethodPointer = method.methodPointer;
  action.delegates            = reinterpret_cast<decltype(action.delegates)>(&target);
  Require(!IsSyncCallback(&action.delegate), "never drop other listeners");
  action.delegates           = nullptr;
  action.delegate.method_ptr = nullptr;
  Require(!IsSyncCallback(&action.delegate), "reject redirected callbacks");
  action.delegate.method_ptr = method.methodPointer;
  action.delegate.target     = nullptr;
  Require(!IsSyncCallback(&action.delegate) && !IsSyncCallback(nullptr), "reject unbound callbacks");
  int shown = 0;
  ErrorDialogManager_AddError_Hook([&](auto*, auto*) { ++shown; }, nullptr, nullptr);
  Require(shown == 1, "unknown context takes the original path once");
}
} // namespace

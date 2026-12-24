#pragma once

#include "features/features.h"
#include "frame.h"

namespace
{
bool                notice_frames = true;
FeatureInstallation notice_install{"ResyncCompletion", InstallState::kInstalled, true, true};
bool                NoticeFrameDelivery() noexcept
{ return notice_frames; }
std::span<const FeatureInstallation> NoticeInstallations()
{ return {&notice_install, 1}; }
} // namespace

#define FrameDeliveryAvailable NoticeFrameDelivery
#define FeatureInstallations NoticeInstallations
#include "../src/mod/features/error_notices.cc"
#undef FeatureInstallations
#undef FrameDeliveryAvailable

#include <vector>

namespace
{
void RefreshResultCases(FakeClass& service)
{
  using namespace error_notice;
  auto& closure               = Define("", "<>c__DisplayClass51_0", IL2CPP_TYPE_CLASS, &object_class);
  closure.klass.declaringType = &service.klass;
  service.nested.push_back(&closure.klass);
  SyncCompletion manual{}, recovery{}, unrelated{};
  manual.klass = recovery.klass = unrelated.klass = &closure.klass;
  struct Callbacks {
    Il2CppObject    header;
    Il2CppDelegate *success, *error;
  };
  auto& type = ValuesClass("Fixture.Resync", "Callbacks");
  AddField(type, "_onSuccess", action_class, offsetof(Callbacks, success));
  AddField(type, "_onError", action_class, offsetof(Callbacks, error));
  Il2CppDelegate success{}, failure{};
  Callbacks      callbacks{{&type.klass}, &success, &failure};
  auto*          container = reinterpret_cast<il2cpp::Object*>(&callbacks.header);
  const auto     roots     = warp_roots.size();
  SyncService    game{};
  game.klass = &service.klass;
  int  sends = 0, completions = 0;
  auto send = [&](int level) {
    GameService_Sync_Hook(
        [&](auto* owner, auto* passed, int actual, int timeout, auto* body, int handling) {
          Require(owner == &game && passed == container && actual == level && timeout == 30 && !body && handling == 1,
                  "the original dispatch receives the unmodified request");
          ++sends;
        },
        &game, container, level, 30, nullptr, 1);
  };
  auto complete = [&](SyncCompletion* receiver) {
    ImmediateFullSync_Success_Hook(
        [&](auto* instance, int value) {
          Require(receiver == instance && value == 42, "preserve original success callback arguments");
          ++completions;
        },
        receiver, 42);
  };
  std::vector<std::string> messages;
  auto deliver   = [&] { DeliverRefreshResult([&](std::string_view text) { messages.emplace_back(text); }); };
  success.target = failure.target = &unrelated;
  send(2);
  {
    ResyncScope active(RefreshSource::Shortcut);
    send(1);
    Require(resync_notices.empty(), "stock full and periodic syncs stay silent");
    success.target = failure.target = &manual;
    send(2);
    send(2);
    Require(resync_notices.size() == 1, "only the first full dispatch belongs to the key press");
  }
  {
    ResyncScope active(RefreshSource::Recovery);
    success.target = failure.target = &recovery;
    send(2);
  }
  complete(&unrelated);
  deliver();
  Require(messages.empty() && resync_notices.size() == 2, "no result inferred from a different sync or a request");
  GSError error{};
  ImmediateFullSync_Failure_Hook(
      [&](auto* receiver, auto* passed) {
        Require(receiver == &recovery && passed == &error && !resync_result_ready.load(),
                "native error handler runs first");
        ++completions;
      },
      &recovery, &error);
  complete(&manual);
  complete(&manual);
  deliver();
  deliver();
  deliver();
  Require(messages == std::vector<std::string>{"Game refresh failed", "Game refresh complete"} && sends == 5
              && completions == 4 && warp_roots.size() == roots,
          "out-of-order results each produce one notice, duplicate callbacks still reach the game");
  {
    ResyncScope active(RefreshSource::Shortcut);
    success.target = &manual;
    failure.target = &unrelated;
    send(2);
    Require(resync_notices.empty(), "mismatched handler owners cannot claim a result");
  }
  {
    ResyncScope active(RefreshSource::Shortcut);
    success.target = failure.target = &manual;
    send(2);
    complete(&manual);
    ResetRefreshResults();
    complete(&manual);
    deliver();
    Require(messages.size() == 2 && warp_roots.size() == roots, "reload drops queued and late completions");
  }
  const auto sent_before = sends;
  for (bool frames : {false, true}) {
    notice_frames              = frames;
    notice_install.frame_ready = !frames;
    ResyncScope active(RefreshSource::Recovery);
    send(2);
    complete(&manual);
    Require(resync_notices.empty() && resync_finished.empty() && warp_roots.size() == roots,
            "missing frame delivery or registration leaves no pending callbacks or notices");
  }
  notice_install.frame_ready = true;
  Require(sends == sent_before + 2, "losing notices never prevents native recovery");
}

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
  static PrimeApp app{};
  app.klass = &prime.klass;
  Require(Refresh(&app) && calls == 1, "the independent binding dispatches one native FullSync");

  auto& requests   = ValuesClass("Fixture.Resync", "Requests");
  auto& dispatcher = ValuesClass("Digit.Networking.Core", "RequestDispatcher");
  AddMethod(requests, "get_Count", reinterpret_cast<void*>(+[](Il2CppObject* self, const MethodInfo*) {
              return reinterpret_cast<TestObject*>(self)->count;
            }),
            T(int_class), {});
  AddField(dispatcher, "_inprogressRequests", requests, offsetof(TestObject, target));
  TestObject           list{{&requests.klass}, 0, nullptr};
  TestObject           sender{{&dispatcher.klass}, 0, &list.header};
  static Il2CppObject* nativeDispatcher = nullptr;
  nativeDispatcher                      = &sender.header;
  struct ServiceObject {
    Il2CppObject header;
    int32_t      state   = 3;
    int32_t      regular = 0;
    bool         queued = false, disconnected = false, data_ready = true, full_ready = true;
  };
  auto& service = ValuesClass("Digit.PrimeServer.Services", "GameService");
  AddMethod(service, "get_State", reinterpret_cast<void*>(+[](Il2CppObject* self, const MethodInfo*) {
              return reinterpret_cast<ServiceObject*>(self)->state;
            }),
            T(int_class), {});
  for (const char* property : {"get_IsStopped", "get_IsApplicationPaused"})
    AddMethod(service, property, reinterpret_cast<void*>(+[](Il2CppObject*, const MethodInfo*) { return false; }),
              T(bool_class), {});
  AddMethod(service, "get_Dispatcher",
            reinterpret_cast<void*>(+[](Il2CppObject*, const MethodInfo*) { return nativeDispatcher; }), T(dispatcher),
            {});
  AddField(service, "_syncRunning", int_class, offsetof(ServiceObject, regular));
  AddField(service, "_doSyncAfterSyncCompletes", bool_class, offsetof(ServiceObject, queued));
  AddField(service, "_rtcDisconnected", bool_class, offsetof(ServiceObject, disconnected));
  AddField(service, "_staticSyncCompleted", bool_class, offsetof(ServiceObject, data_ready));
  AddField(service, "_fullSyncCompleted", bool_class, offsetof(ServiceObject, full_ready));
  ServiceObject sample{{&service.klass}};
  auto*         game = reinterpret_cast<SyncService*>(&sample);
  Require(game->Blocker().empty(), "idle service permits refresh");
  for (int32_t state : {1, 2, 4, 5, 6, -1}) {
    sample.state = state;
    Require(!game->Blocker().empty(), "startup, inconsistent, fatal and unknown states block refresh");
  }
  sample.state = 0;
  Require(game->Blocker().empty(), "client 283 can stay at state zero with both syncs complete and no requests");
  sample.data_ready = false;
  Require(!game->Blocker().empty(), "state zero alone is never sufficient");
  sample.data_ready   = true;
  sample.disconnected = true;
  Require(!game->Blocker().empty(), "disconnected service must wait");
  sample.disconnected = false;
  sample.full_ready   = false;
  Require(!game->Blocker().empty(), "wait for initial server sync");
  sample.full_ready = true;
  sample.regular    = 17;
  Require(!game->Blocker().empty(), "active background sync blocks a manual refresh");
  sample.regular = 0;
  sample.queued  = true;
  Require(!game->Blocker().empty(), "pending background sync blocks refresh");
  sample.queued = false;
  list.count    = 1;
  Require(!game->Blocker().empty(), "an in-flight request must finish first");
  list.count = 0;
  Require(game->Blocker().empty(), "the next press can proceed after the request ends");
  sender.target = nullptr;
  Require(!game->Blocker().empty(), "unknown dispatcher state fails closed");
  nativeDispatcher = nullptr;
  RefreshResultCases(service);

  const auto  start = Clock::time_point{123s};
  RefreshGate gate;
  Require(gate.Reserve(start) && !gate.Reserve(start), "first keydown reserves before synchronous reentry");
  Require(gate.Remaining(start + 1ms) == 60 && gate.Remaining(start + 59999ms) == 1,
          "cooldown feedback rounds up to a whole second");
  Require(!gate.Reserve(start + 59999ms) && gate.Reserve(start + 60s),
          "an early press neither dispatches nor extends the cooldown");

  for (int32_t code : {1, 7, 11, 15, 20, 21, 22})
    Require(Informational("activated_abilities", code), "known ability notice");
  Require(Informational("course", 2) && !Informational("course", 1) && !Informational("course", 3)
              && !Informational("deployment", 2),
          "a recall for a ship that is not deployed matches only the verified course error");
  Require(Informational("deployment", 4) && !Informational("deployment", 3) && !Informational("course", 4),
          "ship missing from system is a deployment notice without broadening other recall errors");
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
                             Require(resync_source == RefreshSource::Recovery && Refresh(&app),
                                     "the original Confirm handler dispatches FullSync with recovery tracking");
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
  const auto before   = calls;
  Require(RunErrorRecovery(&action.delegate, static_cast<MessageBoxResult>(2)) && recoveries == 1 && calls == before + 1
              && resync_source == RefreshSource::None,
          "an existing manual cooldown still permits exactly one full sync from Confirm");
  Require(manual_refresh.Remaining(Clock::now()) > 3 && RequestGameResync() == ResyncResult::CoolingDown
              && calls == before + 1,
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

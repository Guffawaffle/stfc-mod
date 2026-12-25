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

// Feed the real AddError hook a default error dialog using the client's own field shapes.
// The mock Confirm delegate calls FullSync and the UI records the exact localized context.
void ConfirmDialogCases(PrimeApp& app, Il2CppMulticastDelegate& action, const int& calls)
{
  struct Text {
    Il2CppObject  header;
    Il2CppString* key;
    Il2CppString* category;
  };
  struct Box {
    Il2CppObject  header;
    int32_t       layout = 0, decor = 2;
    bool          dismiss = true, exit = false;
    Il2CppObject *back = nullptr, *on_exit = nullptr, *left = nullptr, *right = nullptr, *cost = nullptr,
                 *resource    = nullptr;
    Il2CppDelegate* selection = nullptr;
    GSError*        error     = nullptr;
    Text *          title = nullptr, *description = nullptr;
  };
  const auto getter = [](FakeClass& owner, const char* name, FakeClass& result, auto function) {
    auto& method = AddMethod(owner, name, reinterpret_cast<void*>(+function), T(result), {});
    AddProperty(owner, name + 4, &method);
  };
  const auto   yes     = [](Il2CppObject*, const MethodInfo*) { return true; };
  const auto   no      = [](Il2CppObject*, const MethodInfo*) { return false; };
  auto&        prime   = Fake(app.klass);
  static auto* current = &app;
  auto&        hub     = ValuesClass("Digit.Client.Core", "Hub");
  AddProperty(hub, "App",
              &AddMethod(hub, "get_App", reinterpret_cast<void*>(+[](const MethodInfo*) { return current; }), T(prime),
                         {}, METHOD_ATTRIBUTE_STATIC | METHOD_ATTRIBUTE_PUBLIC));
  getter(prime, "get_IsReloading", bool_class, no);
  getter(prime, "get_GameServerInitialized", bool_class, yes);
  auto&       manager         = ValuesClass("Digit.Client.UI", "ErrorDialogManager");
  static bool override_dialog = false;
  getter(manager, "get_IsDialogOverrideEnabled", bool_class,
         [](Il2CppObject*, const MethodInfo*) { return override_dialog; });
  getter(manager, "get_IsDialogDisplayed", bool_class, no);
  auto& message_box = ValuesClass("Digit.Client.UI", "MessageBox");
  AddMethod(message_box, "CanShow", reinterpret_cast<void*>(+[](const MethodInfo*) { return true; }), T(bool_class), {},
            METHOD_ATTRIBUTE_STATIC | METHOD_ATTRIBUTE_PUBLIC);
  auto& locale = warp_locale_class;
  getter(locale, "get_Identifier", string_class, [](Text* text, const MethodInfo*) { return text->key; });
  getter(locale, "get_Category", string_class, [](Text* text, const MethodInfo*) { return text->category; });
  auto*       common = il2cpp::NewString("shared_common");
  static Text label{{&locale.klass}, il2cpp::NewString("shared_confirm_caps"), common};
  Text        title{{&locale.klass}, il2cpp::NewString("{0}_error_title"), common};
  Text        body{{&locale.klass}, il2cpp::NewString("{0}_error_{1}"), common};
  auto&       button = ValuesClass("Digit.Client.UI", "GenericButtonContext");
  struct Button : Il2CppObject {
    bool          enabled = true, override_label = true, portrait = false;
    Il2CppObject *resource = nullptr, *timer = nullptr;
  };
  static Button ok{{&button.klass}};
  getter(button, "get_MainTextContext", locale, [](Il2CppObject*, const MethodInfo*) { return &label; });
  getter(button, "get_Interactable", bool_class, [](Button* b, const MethodInfo*) { return b->enabled; });
  getter(button, "get_OverrideLabelConfiguration", bool_class,
         [](Button* b, const MethodInfo*) { return b->override_label; });
  getter(button, "get_ShowMainTextPortrait", bool_class, [](Button* b, const MethodInfo*) { return b->portrait; });
  getter(button, "get_ResourceData", object_class, [](Button* b, const MethodInfo*) { return b->resource; });
  getter(button, "get_TimerDataContext", object_class, [](Button* b, const MethodInfo*) { return b->timer; });
  auto&   server = ValuesClass("Digit.Networking.Core", "GSError");
  GSError error{};
  error.klass                 = &server.klass;
  static const char *category = "new_category", *request = nullptr, *transaction = nullptr;
  static int32_t     code = 987;
  getter(server, "get_Category", string_class,
         [](Il2CppObject*, const MethodInfo*) { return il2cpp::NewString(category); });
  getter(server, "get_Code", int_class, [](Il2CppObject*, const MethodInfo*) { return code; });
  getter(server, "get_RequestUrl", string_class,
         [](Il2CppObject*, const MethodInfo*) { return request ? il2cpp::NewString(request) : nullptr; });
  getter(server, "get_TransactionId", string_class,
         [](Il2CppObject*, const MethodInfo*) { return transaction ? il2cpp::NewString(transaction) : nullptr; });
  auto& box = ValuesClass("Digit.Client.UI", "MessageBoxContext");
  getter(box, "get_OKContext", button, [](Il2CppObject*, const MethodInfo*) { return &ok; });
  getter(box, "get_UsesEnabledPref", bool_class, no);
  getter(box, "get_OkModeResult", int_class, [](Il2CppObject*, const MethodInfo*) { return 2; });
  AddField(box, "ButtonMode", int_class, offsetof(Box, layout));
  AddField(box, "TitleDecorMode", int_class, offsetof(Box, decor));
  AddField(box, "AutoDismissOnAccept", bool_class, offsetof(Box, dismiss));
  AddField(box, "ShowExitButton", bool_class, offsetof(Box, exit));
  AddField(box, "OnBackButton", action_class, offsetof(Box, back));
  AddField(box, "OnExit", action_class, offsetof(Box, on_exit));
  AddField(box, "CustomButtonLeftKey", button, offsetof(Box, left));
  AddField(box, "CustomButtonRightKey", button, offsetof(Box, right));
  AddField(box, "CostResources", object_class, offsetof(Box, cost));
  AddField(box, "DisplayResource", object_class, offsetof(Box, resource));
  AddField(box, "OnSelection", action_class, offsetof(Box, selection));
  AddField(box, "ServerError", server, offsetof(Box, error));
  AddField(box, "TitleContext", locale, offsetof(Box, title));
  AddField(box, "DescriptionContext", locale, offsetof(Box, description));
  Box sample{{&box.klass}};
  sample.title       = &title;
  sample.description = &body;
  sample.selection   = &action.delegate;
  sample.error       = &error;

  auto& base = Define("Fixture.Notices", "MonoSingleton`1", IL2CPP_TYPE_CLASS, &object_class);
  auto& ui   = ValuesClass("Digit.Prime.SharedFeatures", "UIManager", &base);
  AddField(base, "s_initialized", bool_class, 0, true);
  AddField(base, "s_instance", ui, 0, true);
  TestObject consumer{{&ui.klass}, 0, &ok};
  AddField(ui, "_transientBoxPopup", object_class, offsetof(TestObject, target));
  settings_singleton_instance    = &consumer.header;
  settings_singleton_initialized = true;
  static std::vector<Text*> notices;
  AddMethod(ui, "ShowTransientBox",
            reinterpret_cast<void*>(+[](Il2CppObject*, Text* text, const MethodInfo*) { notices.push_back(text); }),
            T(void_class), {T(locale)});
  error_notice::DialogManager owner{};
  owner.klass      = &manager.klass;
  const auto check = [&](bool redirect, bool sync, const char* why) {
    const auto before = calls;
    const auto count  = notices.size();
    const auto roots  = warp_roots.size();
    int        native = 0;
    ErrorDialogManager_AddError_Hook([&](auto*, auto*) { ++native; }, &owner,
                                     reinterpret_cast<MessageBoxContext*>(&sample));
    Require(native == (redirect ? 0 : 1) && calls == before + int(sync) && notices.size() == count + int(redirect)
                && (!redirect || notices.back() == &body) && warp_roots.size() == roots,
            why);
  };
  check(true, true, "a previously unknown Confirm-only error displays and runs one original sync");
  category = "fleet";
  code     = 9;
  request  = "https://example.invalid/fleet/change?url=/officer/assign_fleet_officers";
  check(true, true, "the same fleet error on another request keeps its usual display");
  request             = "https://example.invalid/officer/assign_fleet_officers?version=1";
  transaction         = "first";
  notice_install.name = "ErrorNotices";
  check(false, false, "an unavailable officer canvas preserves Confirm even when the transient box exists");
  const auto                             ordinary = notices.size();
  const auto                             before   = calls;
  static std::vector<LocaleTextContext*> shown;
  const auto                             assign = [&] {
    return RedirectError(&owner, reinterpret_cast<MessageBoxContext*>(&sample), [](LocaleTextContext* message) {
      shown.push_back(message);
      return true;
    });
  };
  notice_frames = false;
  Require(!assign() && shown.empty() && calls == before, "a banner must be able to expire before it replaces Confirm");
  notice_frames = true;
  Require(assign() && assign() && shown.size() == 1 && shown.front() == reinterpret_cast<LocaleTextContext*>(&body)
              && calls == before + 1 && notices.size() == ordinary,
          "both reports of one assignment share the original error text and one recovery, outside the transient box");
  sample.cost = &ok;
  Require(!assign(), "the duplicate check cannot swallow a decision");
  sample.cost = nullptr;
  transaction = "second";
  Require(assign() && calls == before + 2, "a different assignment still recovers in the same frame");
  transaction = "first";
  Require(assign() && calls == before + 2 && shown.size() == 2, "interleaved reports cannot repeat the first recovery");
  transaction = "unavailable";
  check(false, false, "a later failure without an available canvas still keeps Confirm");
  transaction = "second";
  Require(assign() && calls == before + 2 && shown.size() == 2, "fallback cannot forget earlier recoveries");
  code = 10;
  Require(assign() && calls == before + 3, "a different error on one transaction remains distinct");
  AssignmentNoticeFrame();
  Require(assign() && calls == before + 4, "the duplicate guard expires on the next frame");
  transaction = nullptr;
  Require(assign() && assign() && calls == before + 6 && shown.size() == 6 && notices.size() == ordinary,
          "missing transaction IDs never suppress a recovery");
  ResetAssignmentNotice();
  Require(assignment_recoveries.empty(), "session reset clears pending assignment identities");
  notice_install.name = "ResyncCompletion";
  category            = "new_category";
  code                = 987;
  request             = nullptr;
  sample.selection    = nullptr;
  check(false, false, "a server error missing its own recovery cannot be treated as a local notice");
  sample.selection = &action.delegate;
  sample.back      = &ok;
  check(false, false, "a separate back action must remain available");
  sample.back   = nullptr;
  sample.layout = 1;
  check(false, false, "two-button prompt stays native");
  sample.layout = 0;
  sample.cost   = &ok;
  check(false, false, "resource cost stays native");
  sample.cost = nullptr;
  ok.resource = &ok;
  check(false, false, "a button with its own resource stays native");
  ok.resource = nullptr;
  ok.timer    = &ok;
  check(false, false, "a timed button stays native");
  ok.timer    = nullptr;
  ok.portrait = true;
  check(false, false, "a button with a portrait stays native");
  ok.portrait       = false;
  ok.override_label = false;
  check(false, false, "an unverified button label stays native");
  ok.override_label = true;
  ok.enabled        = false;
  check(false, false, "a disabled Confirm button stays native");
  ok.enabled = true;
  label.key  = il2cpp::NewString("shared_retry_caps");
  check(false, false, "a single Retry button stays native");
  label.key       = il2cpp::NewString("shared_confirm_caps");
  override_dialog = true;
  check(false, false, "dialog override stays native");
  override_dialog = false;
  consumer.target = nullptr;
  check(false, false, "missing transient UI keeps the original confirmation");
  consumer.target  = &ok;
  action.delegates = reinterpret_cast<decltype(action.delegates)>(&ok);
  check(false, false, "combined handlers stay native");
  action.delegates = nullptr;
  sample.error     = nullptr;
  check(false, false, "a local action cannot be auto-confirmed");
  sample.selection    = nullptr;
  body.key            = il2cpp::NewString("new_local_error");
  const auto cooldown = manual_refresh.next;
  check(true, false, "a callback-free error gives a notice without a sync");
  body.key = il2cpp::NewString("");
  check(false, false, "a blank notice cannot replace the dialog");
  body.key = il2cpp::NewString("new_local_error");
  Require(manual_refresh.next == cooldown, "a local notice does not consume the refresh shortcut");
  Config::Get().ui.error_notices = false;
  check(false, false, "disabled routing keeps the original");
  Config::Get().ui.error_notices = true;
  settings_singleton_instance    = nullptr;
  settings_singleton_initialized = false;
}

void AssignmentNoticeFrameCases()
{
  // Client 283 only has the one-argument parent lookup on Component. The created panel is a GameObject.
  auto&             transform = Define("UnityEngine", "Transform", IL2CPP_TYPE_CLASS, &component_class);
  auto&             canvas    = Define("Digit.Client.UI", "CanvasController", IL2CPP_TYPE_CLASS, &component_class);
  static TestObject owner{{&canvas.klass}, 1, nullptr};
  TestObject        rect{{&transform.klass}, 0, &owner.header};
  TestObject        panel{{&game_object_class.klass}, 1, &rect.header};
  const auto&       get_transform = AddMethod(
      game_object_class, "get_transform",
      reinterpret_cast<void*>(+[](TestObject* self, const MethodInfo*) { return self->target; }), T(transform), {});
  AddProperty(game_object_class, "transform", &get_transform);
  AddMethod(
      component_class, "GetComponentInParent",
      reinterpret_cast<void*>(+[](TestObject* self, Il2CppReflectionType*, const MethodInfo*) { return self->target; }),
      T(canvas), {T(type_class)});
  const auto& visible =
      AddMethod(canvas, "get_Visible",
                reinterpret_cast<void*>(+[](TestObject* self, const MethodInfo*) { return self->count != 0; }),
                T(bool_class), {});
  AddProperty(canvas, "Visible", &visible);
  auto&             screen = Define("Digit.Client.UI", "ScreenManager", IL2CPP_TYPE_CLASS, &unity_object_class);
  static TestObject dialog{{&canvas.klass}, 1, nullptr};
  static bool       moving = false, overlay = false, exclusive = false;
  auto              top = +[](int32_t priority, bool, const MethodInfo*) -> Il2CppObject* {
    if (priority == 2 && overlay)
      return &dialog.header;
    return priority == 0 ? &owner.header : nullptr;
  };
  AddMethod(screen, "GetTopCanvas", reinterpret_cast<void*>(top), T(canvas), {T(int_class), T(bool_class)},
            METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddMethod(canvas, "get_InTransition",
            reinterpret_cast<void*>(+[](Il2CppObject*, const MethodInfo*) { return moving; }), T(bool_class), {});
  AddMethod(canvas, "get_ExclusiveInput",
            reinterpret_cast<void*>(+[](Il2CppObject*, const MethodInfo*) { return exclusive; }), T(bool_class), {});
  auto* crew = reinterpret_cast<CanvasController*>(&owner.header);
  Require(AssignmentCanvasReady(crew), "the active crew canvas can display an assignment failure");
  moving = true;
  Require(!AssignmentCanvasReady(crew), "a transitioning crew screen cannot replace Confirm");
  moving  = false;
  overlay = true;
  Require(AssignmentCanvasReady(crew), "a passive notification does not block the crew screen");
  exclusive = true;
  Require(!AssignmentCanvasReady(crew), "an exclusive dialog covering a visible crew screen keeps Confirm");
  overlay = exclusive = false;
  AddMethod(game_object_class, "SetActive",
            reinterpret_cast<void*>(+[](TestObject* self, bool active, const MethodInfo*) { self->count = active; }),
            T(void_class), {T(bool_class)});
  AddMethod(unity_object_class, "Destroy",
            reinterpret_cast<void*>(+[](TestObject* self, const MethodInfo*) { self->count = -1; }), T(void_class),
            {T(unity_object_class)}, METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);

  const auto roots   = warp_roots.size();
  assignment.panel   = il2cpp::GcHandle::Strong(&panel.header);
  assignment.expires = error_notice::Clock::now() + std::chrono::seconds(5);
  AssignmentNoticeFrame();
  Require(assignment.panel.Get() == &panel.header && panel.count == 1, "the crew banner survives its first frame");
  assignment.expires = error_notice::Clock::now();
  AssignmentNoticeFrame();
  Require(!assignment.panel && panel.count == -1 && warp_roots.size() == roots, "expiry removes the crew banner");

  panel.count        = 1;
  owner.count        = 0;
  assignment.panel   = il2cpp::GcHandle::Strong(&panel.header);
  assignment.expires = error_notice::Clock::now() + std::chrono::seconds(5);
  AssignmentNoticeFrame();
  Require(!assignment.panel && panel.count == -1 && warp_roots.size() == roots,
          "leaving the crew canvas clears the banner");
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
  AssignmentNoticeFrameCases();
  ConfirmDialogCases(app, action, calls);
  action.delegate.target = nullptr;
  Require(!IsSyncCallback(&action.delegate) && !IsSyncCallback(nullptr), "reject unbound callbacks");
  int shown = 0;
  ErrorDialogManager_AddError_Hook([&](auto*, auto*) { ++shown; }, nullptr, nullptr);
  Require(shown == 1, "unknown context takes the original path once");
}
} // namespace

// [ui] error_notices and the independent resync shortcut. Never intercept login, retry or resource choices.

#include "config.h"
#include "error_notice_policy.h"
#include "features/features.h"
#include "frame.h"

#include "game/error_notices.h"
#include "game/officers.h"
#include "game/search_focus.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>
#include <unity/ui.h>

#include <algorithm>
#include <atomic>
#include <format>
#include <list>
#include <mutex>
#include <utility>
#include <vector>

namespace
{
error_notice::RefreshGate manual_refresh;
bool                      redirecting_error = false;

// --- Native full-sync results ---

enum class RefreshSource { None, Shortcut, Recovery };
thread_local RefreshSource resync_source = RefreshSource::None;

// FullSync calls GameService.Sync synchronously. Consume this marker once at dispatch,
// before the original can reenter. Only the exact callback receiver survives that call.
struct ResyncScope {
  RefreshSource previous;
  explicit ResyncScope(RefreshSource source)
      : previous(std::exchange(resync_source, source))
  {
  }
  ~ResyncScope()
  { resync_source = previous; }
};

struct RefreshNotice {
  il2cpp::GcHandle                receiver;
  RefreshSource                   source;
  error_notice::Clock::time_point started;
  enum class Result { Waiting, Success, Failure } result = Result::Waiting;
};

std::mutex               resync_mutex;
std::list<RefreshNotice> resync_notices;
std::list<RefreshNotice> resync_finished;
std::atomic_bool         resync_result_ready{false};

bool NoticeFramesReady(const Feature& owner)
{
  return FrameDeliveryAvailable() && std::ranges::any_of(FeatureInstallations(), [&](const auto& feature) {
           return feature.frame_ready && feature.name && std::string_view(feature.name) == owner.name;
         });
}

void TrackRefresh(il2cpp::Object* callbacks, RefreshSource source)
{
  // Native recovery still runs if the optional frame callback cannot deliver a notice.
  if (!NoticeFramesReady(kResyncCompletion))
    return;
  auto* receiver = error_notice::CompletionReceiver(callbacks);
  auto  weak     = il2cpp::GcHandle::Weak(receiver);
  if (!weak) {
    spdlog::warn("[Resync] full refresh callback could not be identified");
    return;
  }
  std::lock_guard lock(resync_mutex);
  std::erase_if(resync_notices, [](const auto& item) { return !item.receiver.Get(); });
  resync_notices.push_back({std::move(weak), source, error_notice::Clock::now()});
}

void GameService_Sync_Hook(auto original, error_notice::SyncService* _this, il2cpp::Object* callbacks, int32_t level,
                           int32_t timeout, Il2CppString* body, int32_t handling)
{
  constexpr int32_t kFull = 2;
  if (level == kFull && resync_source != RefreshSource::None)
    TrackRefresh(callbacks, std::exchange(resync_source, RefreshSource::None));
  original(_this, callbacks, level, timeout, body, handling);
}

void FinishRefresh(error_notice::SyncCompletion* receiver, RefreshNotice::Result result)
{
  std::lock_guard lock(resync_mutex);
  for (auto item = resync_notices.begin(); item != resync_notices.end(); ++item) {
    if (item->receiver.Get() == receiver) {
      item->result = result;
      // Queue in callback order without allocating on the callback thread.
      resync_finished.splice(resync_finished.end(), resync_notices, item);
      resync_result_ready = true;
      return;
    }
  }
}

void ImmediateFullSync_Success_Hook(auto original, error_notice::SyncCompletion* _this, int32_t value)
{
  original(_this, value); // Restores periodic sync and forwards the game's own callback.
  FinishRefresh(_this, RefreshNotice::Result::Success);
}

void ImmediateFullSync_Failure_Hook(auto original, error_notice::SyncCompletion* _this, GSError* error)
{
  original(_this, error);
  FinishRefresh(_this, RefreshNotice::Result::Failure);
}

void DeliverRefreshResult(auto show)
{
  // Never invoke Unity from a network callback or hold the lock during UI work.
  if (!resync_result_ready.load())
    return;
  RefreshNotice notice{};
  {
    std::lock_guard lock(resync_mutex);
    if (resync_finished.empty())
      return;
    notice = std::move(resync_finished.front());
    resync_finished.pop_front();
    resync_result_ready = !resync_finished.empty();
  }
  const bool success   = notice.result == RefreshNotice::Result::Success;
  const bool automatic = notice.source == RefreshSource::Recovery;
  const auto elapsed =
      std::chrono::duration_cast<std::chrono::milliseconds>(error_notice::Clock::now() - notice.started);
  spdlog::info("[Resync] {} full refresh {} ({} ms)", automatic ? "recovery" : "shortcut",
               success ? "succeeded" : "failed", elapsed.count());
  if (!automatic || Config::Get().ui.error_notices)
    show(success ? "Game refresh complete" : "Game refresh failed");
}

void ShowRefreshResult()
{ DeliverRefreshResult(error_notice::UI::Status); }

void ResetRefreshResults()
{
  std::lock_guard lock(resync_mutex);
  resync_notices.clear();
  resync_finished.clear();
  resync_result_ready = false;
}

bool InstallResyncCompletion()
{
  using error_notice::SyncCompletion;
  using Sync = void(error_notice::Ref*, int32_t, int32_t, Il2CppString*, int32_t);
  il2cpp::HookSet hooks("ResyncCompletion");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(error_notice::SyncService::Class::Method<Sync>("Sync")),
                  GameService_Sync_Hook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(SyncCompletion::Class::Method<void(int32_t)>("<ImmediateFullSync>b__0")),
                  ImmediateFullSync_Success_Hook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(SyncCompletion::Class::Method<void(GSError*)>("<ImmediateFullSync>b__1")),
                  ImmediateFullSync_Failure_Hook);
  return hooks.Commit();
}

// --- Officer assignment ---

// The assignment screen can cover the transient box even when ShowTransientBox succeeds.
// Put the error on the visible crew canvas itself, outside the scrolling officer list.
struct AssignmentNotice {
  il2cpp::GcHandle                panel;
  error_notice::Clock::time_point expires{};
};
AssignmentNotice assignment;
// The dispatcher and Confirm Officers can both report a failure. Replacing the panel for another
// request must not forget which transactions already ran recovery in this frame.
std::vector<std::pair<std::string, int32_t>> assignment_recoveries;

void ResetAssignmentNotice()
{
  assignment_recoveries.clear();
  assignment = {}; // The game owns the canvas during session teardown.
}

void DismissAssignmentNotice()
{
  if (auto* panel = assignment.panel.Get<unity::GameObject>(); unity::Alive(panel)) {
    panel->SetActive(false);
    unity::Destroy(panel);
  }
  assignment = {};
}

void AssignmentNoticeFrame()
{
  assignment_recoveries.clear();
  if (!assignment.panel)
    return;
  auto* panel = assignment.panel.Get<unity::GameObject>();
  // CanvasController::Shows uses Component.GetComponentInParent(Type). On client 283 the GameObject
  // overload also needs a bool, so asking the panel directly would dismiss the banner on its first frame.
  if (!Config::Get().ui.error_notices || error_notice::Clock::now() >= assignment.expires || !unity::Alive(panel)
      || !panel->activeInHierarchy() || !CanvasController::Shows(panel->transform()))
    DismissAssignmentNotice();
}

bool AssignmentCanvasReady(CanvasController* canvas)
{
  // A delayed response can arrive while the crew screen is still registered behind a dialog.
  return unity::Alive(canvas) && search_focus::Foreground() == canvas;
}

bool ShowAssignmentNotice(LocaleTextContext* text)
{
  auto screen = il2cpp::GcHandle::Strong(
      ScreenManager::RegisteredController<OfficerAssignmentViewController, OfficerAssignmentViewContext>());
  auto* canvas = CanvasController::Of(screen.Get<OfficerAssignmentViewController>());
  auto* host   = AssignmentCanvasReady(canvas) ? canvas->gameObject() : nullptr;
  auto* parent = host ? host->GetComponent<unity::RectTransform>() : nullptr;
  auto* source = parent ? host->GetComponentInChildren<unity::TextMeshProUGUI>() : nullptr;
  auto  font   = il2cpp::GcHandle::Strong(source ? source->font() : nullptr);
  if (!unity::Alive(font.Get()) || parent->rect().width < 320 || parent->rect().height < 160)
    return false;

  const auto message = il2cpp::ToUtf8(LocaleUtilities::Localize(text));
  if (message.empty() || message == text->Identifier())
    return false;

  DismissAssignmentNotice();
  auto* rect  = unity::CreateUiObject("CommunityMod_OfficerAssignmentError", parent, assignment.panel);
  auto* panel = assignment.panel.Get<unity::GameObject>();
  auto* image = rect && panel ? panel->AddComponent<unity::Image>() : nullptr;
  if (!image || rect->parent() != parent || !image->TryCall<"set_raycastTarget">(false)
      || !rect->TryCall<"SetAsLastSibling", void()>())
    return false;
  const float width = std::min(760.f, parent->rect().width * 0.9f);
  rect->Place({0.5f, 0.8f}, {0.5f, 0.8f}, {0.5f, 0.5f}, {width, 88}, {});
  image->SetColor({0.10f, 0.06f, 0.09f, 0.96f});

  il2cpp::GcHandle child;
  auto*            inner = unity::CreateUiObject("Message", rect, child);
  if (!inner || inner->parent() != rect) {
    if (unity::Alive(child.Get()))
      unity::Destroy(child.Get());
    return false;
  }
  auto* label = child ? child.Get<unity::GameObject>()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!label || !label->TryCall<"set_raycastTarget">(false) || !label->TryCall<"set_font">(font.Get<il2cpp::Object>()))
    return false;
  inner->Place({0, 0}, {1, 1}, {0.5f, 0.5f}, {-32, -12}, {});
  label->SetAlignment(unity::TMP_Text::Alignment::Center);
  label->SetColor({1, 0.93f, 0.84f, 1});
  label->SetFontSize(26);
  label->SetEnableWordWrapping(true);
  if (label->TryCall<"set_fontSizeMin">(16.f) && label->TryCall<"set_fontSizeMax">(26.f))
    label->SetEnableAutoSizing(true);
  if (!label->TryCall<"set_text">(il2cpp::NewString(message)))
    return false;
  child.Get<unity::GameObject>()->SetActive(true);
  panel->SetActive(true);
  return unity::ActiveAndEnabled(label) && CanvasController::Shows(label);
}

bool IsOfficerAssignment(GSError* error)
{
  const auto url = error->TryCall<"get_RequestUrl", Il2CppString*>();
  if (!url || !url.value)
    return false;
  const auto request = il2cpp::ToUtf8(url.value);
  const auto path    = std::string_view(request).substr(0, request.find_first_of("?#"));
  return path.ends_with("/officer/assign_fleet_officers");
}

// --- Error dialogs ---

bool RunErrorRecovery(Il2CppDelegate* callback, MessageBoxResult result)
{
  if (!error_notice::IsSyncCallback(callback))
    return false;
  // Automatic recovery belongs to the game. It starts a manual cooldown but must never lose its sync
  // to a prior key press. A second explicit FullSync here would duplicate the native request.
  manual_refresh.next = error_notice::Clock::now() + error_notice::RefreshGate::kCooldown;
  try {
    ResyncScope scope(RefreshSource::Recovery);
    il2cpp::InvokeBound(callback, result);
    return true;
  } catch (...) {
    spdlog::warn("[ErrorNotices] native recovery failed, leaving the game in charge of the dialog");
    return false;
  }
}

bool RedirectError(error_notice::DialogManager* manager, MessageBoxContext* context,
                   bool (*show_assignment)(LocaleTextContext*) = ShowAssignmentNotice)
{
  using namespace error_notice;
  if (!context || !PlainDialog(context) || !GameBlocker(Hub::App()).empty() || !manager->CanRedirect())
    return false;
  auto* text = context->Field<"DescriptionContext", LocaleTextContext*>();
  if (!text)
    return false;
  auto* error    = context->Field<"ServerError", GSError*>();
  auto* callback = context->OnSelection();
  if (!error) {
    // A text-only error has nothing to run on dismissal. Never synthesize a full sync.
    if (callback || text->Identifier().empty() || !UI::Show(text))
      return false;
    spdlog::info("[ErrorNotices] showed a local Confirm-only error without recovery");
    return true;
  }

  // The default creator owns the full sync. Custom handlers must keep their own dialogs,
  // even when they reuse the same Confirm label or share an error code.
  auto* title = context->Field<"TitleContext", LocaleTextContext*>();
  if (!title || !IsSyncCallback(callback) || title->Category() != "shared_common"
      || title->Identifier() != "{0}_error_title" || text->Category() != "shared_common"
      || text->Identifier() != "{0}_error_{1}")
    return false;
  const auto category = error->TryCall<"get_Category", Il2CppString*>();
  const auto code     = error->TryCall<"get_Code", int32_t>();
  if (!category || !category.value || !code)
    return false;
  const auto name = il2cpp::ToUtf8(category.value);
  if (name.empty())
    return false;

  // The UI's single green button forwards the context's own result. Preserve that result even if its
  // enum value differs from the visible label. Run only the original, verified single-cast callback.
  auto       root   = il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(callback));
  const auto result = context->TryCall<"get_OkModeResult", MessageBoxResult>();
  if (!root || !result || !Config::Get().ui.error_notices || context->OnSelection() != callback
      || !IsSyncCallback(callback))
    return false;

  const bool officers = name == "fleet" && IsOfficerAssignment(error);
  if (officers) {
    const auto id  = error->TryCall<"get_TransactionId", Il2CppString*>();
    auto       key = std::pair{il2cpp::ToUtf8(id ? id.value : nullptr), code.value};
    if (!key.first.empty() && std::ranges::find(assignment_recoveries, key) != assignment_recoveries.end())
      return true;
    if (!NoticeFramesReady(kErrorNotices) || !show_assignment(text) || !RunErrorRecovery(callback, result.value)) {
      DismissAssignmentNotice();
      return false;
    }
    assignment.expires = Clock::now() + std::chrono::seconds(5);
    if (!key.first.empty())
      assignment_recoveries.push_back(std::move(key));
  } else if (!UI::Show(text) || !RunErrorRecovery(callback, result.value)) {
    return false;
  }
  // Only log category identifiers and codes, never the displayed message.
  const auto safe_name =
      name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == std::string::npos;
  spdlog::info("[ErrorNotices] showed {} {}{} and ran native recovery", safe_name ? name : "server", code.value,
               officers ? " on officer assignment" : "");
  return true;
}

void ErrorDialogManager_AddError_Hook(auto original, error_notice::DialogManager* _this, MessageBoxContext* context)
{
  // Before the game enqueues or combines its queue-advance handler. The normal queue remains untouched.
  if (!redirecting_error && Config::Get().ui.error_notices) {
    redirecting_error = true;
    const bool shown  = RedirectError(_this, context);
    redirecting_error = false;
    if (shown)
      return;
  }
  original(_this, context);
}

bool InstallErrorNotices()
{
  il2cpp::HookSet hooks("ErrorNotices");
  const auto      method = error_notice::DialogManager::Class::Method<void(MessageBoxContext*)>("AddError");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(method), ErrorDialogManager_AddError_Hook);
  return hooks.Commit();
}

// --- Manual refresh ---

ResyncResult TryGameResync(std::string& busy_reason, RefreshSource source)
{
  using namespace error_notice;
  if (const auto remaining = manual_refresh.Remaining(Clock::now())) {
    spdlog::info("[Resync] cooldown, {}s remaining", remaining);
    return ResyncResult::CoolingDown;
  }
  auto* app = Hub::App();
  if (!app) {
    spdlog::info("[Resync] game unavailable");
    return ResyncResult::Unavailable;
  }
  auto reason = redirecting_error ? "Error recovery in progress" : RefreshBlocker(app);
  if (!reason.empty()) {
    spdlog::info("[Resync] blocked before FullSync, {}", reason);
    busy_reason = reason;
    return ResyncResult::Busy;
  }
  if (!manual_refresh.Reserve(Clock::now()))
    return ResyncResult::CoolingDown;
  ResyncScope scope(source);
  const bool  requested = Refresh(app);
  spdlog::info("[Resync] native full refresh {}", requested ? "requested" : "unavailable");
  return requested ? ResyncResult::Requested : ResyncResult::Unavailable;
}

} // namespace

ResyncResult RequestGameResync()
{
  std::string reason;
  return TryGameResync(reason, RefreshSource::None);
}

void GameResyncShortcut()
{
  using namespace error_notice;
  std::string reason;
  switch (TryGameResync(reason, RefreshSource::Shortcut)) {
    case ResyncResult::Requested:
      UI::Status("Game refresh requested");
      break;
    case ResyncResult::CoolingDown:
      UI::Status(std::format("Refresh available in {}s", manual_refresh.Remaining(Clock::now())));
      break;
    case ResyncResult::Busy:
      UI::Status(reason);
      break;
    case ResyncResult::Unavailable:
      UI::Status("Game refresh unavailable");
      break;
  }
}

const Feature kErrorNotices{"ErrorNotices",        &Config::Patches::errornoticehooks, InstallErrorNotices,
                            AssignmentNoticeFrame, InstallRequirement::kOptional,      ResetAssignmentNotice};
const Feature kResyncCompletion{"ResyncCompletion", &Config::Patches::errornoticehooks, InstallResyncCompletion,
                                ShowRefreshResult,  InstallRequirement::kOptional,      ResetRefreshResults};

// [ui] error_notices and the independent resync shortcut. Never intercept login, retry or resource choices.

#include "config.h"
#include "error_notice_policy.h"
#include "features/features.h"

#include "game/error_notices.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>

#include <format>

namespace
{
error_notice::RefreshGate manual_refresh;
bool                      redirecting_error = false;

// --- Error dialogs ---

bool RunErrorRecovery(Il2CppDelegate* callback, MessageBoxResult result)
{
  if (!error_notice::IsSyncCallback(callback))
    return false;
  // Automatic recovery belongs to the game. It starts a manual cooldown but must never lose its sync
  // to a prior key press. A second explicit FullSync here would duplicate the native request.
  manual_refresh.next = error_notice::Clock::now() + error_notice::RefreshGate::kCooldown;
  try {
    il2cpp::InvokeBound(callback, result);
    return true;
  } catch (...) {
    spdlog::warn("[ErrorNotices] native recovery failed, leaving the game in charge of the dialog");
    return false;
  }
}

bool RedirectError(error_notice::DialogManager* manager, MessageBoxContext* context)
{
  using namespace error_notice;
  if (!context || !PlainDialog(context) || !GameBlocker(Hub::App()).empty() || !manager->CanRedirect())
    return false;
  auto* title = context->Field<"TitleContext", LocaleTextContext*>();
  auto* text  = context->Field<"DescriptionContext", LocaleTextContext*>();
  if (!title || !text)
    return false;
  auto* error    = context->Field<"ServerError", GSError*>();
  auto* callback = context->OnSelection();
  if (!error) {
    // The two navigation errors are constructed from a pair of localized strings, without a server callback.
    return !callback && title->Category() == "navigation"
           && Navigation(text->Category(), title->Identifier(), text->Identifier()) && UI::Show(text);
  }

  if (!IsSyncCallback(callback) || title->Category() != "shared_common" || title->Identifier() != "{0}_error_title"
      || text->Category() != "shared_common" || text->Identifier() != "{0}_error_{1}")
    return false;
  const auto category = error->TryCall<"get_Category", Il2CppString*>();
  const auto code     = error->TryCall<"get_Code", int32_t>();
  if (!category || !category.value || !code)
    return false;
  const auto name = il2cpp::ToUtf8(category.value);
  if (!Informational(name, code.value))
    return false;

  // The UI's single green button forwards the context's own result. Preserve that result even if its
  // enum value differs from the visible label. Run only the original, verified single-cast callback.
  auto       root   = il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(callback));
  const auto result = context->TryCall<"get_OkModeResult", MessageBoxResult>();
  if (!root || !result || !Config::Get().ui.error_notices || context->OnSelection() != callback
      || !IsSyncCallback(callback) || !UI::Show(text))
    return false;
  if (!RunErrorRecovery(callback, result.value))
    return false;
  spdlog::info("[ErrorNotices] showed {} {} and ran native recovery", name, code.value);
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
  IL2CPP_STAGE(hooks, error_notice::DialogManager::Class::Method<void(MessageBoxContext*)>("AddError"),
               ErrorDialogManager_AddError_Hook);
  return hooks.Commit();
}

// --- Manual refresh ---

ResyncResult TryGameResync(std::string& busy_reason)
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
  const bool requested = Refresh(app);
  spdlog::info("[Resync] native full refresh {}", requested ? "requested" : "unavailable");
  return requested ? ResyncResult::Requested : ResyncResult::Unavailable;
}

} // namespace

ResyncResult RequestGameResync()
{
  std::string reason;
  return TryGameResync(reason);
}

void GameResyncShortcut()
{
  using namespace error_notice;
  std::string reason;
  switch (TryGameResync(reason)) {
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

const Feature kErrorNotices{"ErrorNotices", &Config::Patches::errornoticehooks, InstallErrorNotices};

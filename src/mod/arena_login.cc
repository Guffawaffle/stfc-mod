#include "arena_login.h"
#include "arena_login_policy.h"
#include "frame.h"
#include "game/arena_login.h"
#include "runtime_config.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>
#include <unity/application.h>
#include <unity/input.h>

#include <optional>
#include <utility>

namespace arena_login
{
namespace
{
  using Action = unity::UnityAction;
  using Button = unity::Button;
  using Weak   = il2cpp::GcHandle;

  bool                             installed = false;
  bool                             logging   = false;
  Guard                            guard;
  unsigned                         modal        = 0;
  bool                             seen_prepare = false, seen_do = false;
  thread_local std::optional<Time> home_transfer;

  template <class... A> void Log(spdlog::format_string_t<A...> fmt, A&&... args) noexcept
  {
    if (!logging)
      return;
    try {
      spdlog::info(fmt, std::forward<A>(args)...);
    } catch (...) {
    }
  }

  struct Watch {
    Weak          sequence, popup, holder, error, action, button;
    std::uint64_t quit_vote = 0;
  } watch;

  void Stop(const char* reason) noexcept
  {
    if (guard.pending)
      Log("[ArenaLogin] reload={} cancelled reason={} last_poll_ms={}", guard.generation, reason,
          std::chrono::duration_cast<std::chrono::milliseconds>(guard.last_tick - guard.opened).count());
    guard.Cancel();
    watch = {};
  }

  void InstanceChanged(auto original, Manager* self, Instance* from, Instance* to)
  {
    // Only a reload nested directly in this instance-change callback counts.
    // Selecting or preparing a future transfer cannot arm an unrelated F9.
    constexpr int arena = 1676718364, gameworld = 0;
    bool          home = false;
    try {
      if (from && to && from->klass == Instance::Class::Raw() && to->klass == Instance::Class::Raw()) {
        const auto old_type = from->TryCall<"get_Type", int32_t()>();
        const auto new_type = to->TryCall<"get_Type", int32_t()>();
        home                = old_type && new_type && old_type.value == arena && new_type.value == gameworld;
        Log("[ArenaLogin] instance types_read={} from_arena={} to_world={} home={}", bool(old_type && new_type),
            old_type && old_type.value == arena, new_type && new_type.value == gameworld, home);
      } else
        Log("[ArenaLogin] instance types unavailable");
    } catch (...) {
      home = false;
    }
    struct Scope {
      ~Scope()
      { home_transfer.reset(); }
    } scope;
    home_transfer.reset();
    if (home && !ModSessionSuspended())
      home_transfer = Clock::now();
    original(self, from, to);
  }

  struct Dialog {
    LoginSequence* sequence = nullptr;
    GSError*       error    = nullptr;
    Button*        button   = nullptr;
    Action*        action   = nullptr;
    bool           owned = false, message_present = false;
    Failure        failure;
  };

  Dialog Read(Popup* popup, Holder* holder)
  {
    Dialog d;
    auto&  f = d.failure;
    if (!popup || !holder || popup->klass != Popup::Class::Raw() || holder->klass != Holder::Class::Raw())
      return d;
    const auto mode = popup->TryCall<"get_Mode", int32_t()>();
    if (mode)
      f.mode = mode.value;
    const auto state = holder->TryCall<"get_State", int32_t()>();
    if (state)
      f.state = state.value;
    d.error = holder->TryCall<"get_NetworkError", GSError*()>().value;
    if (d.error && d.error->klass == GSError::Class::Raw()) {
      f.type              = d.error->TryCall<"get_Type", int32_t()>().value;
      f.code              = d.error->TryCall<"get_Code", int32_t()>().value;
      f.http              = d.error->TryCall<"get_HttpResponseCode", int32_t()>().value;
      const auto* url     = d.error->TryCall<"get_RequestUrl", Il2CppString*()>().value;
      f.sync              = url && url->length > 0 && url->length <= 512 && IsSync(il2cpp::ToUtf8(url));
      const auto* message = d.error->TryCall<"get_Message", Il2CppString*()>().value;
      d.message_present   = message && message->length > 0;
      f.duplicate         = il2cpp::Equals(message, "Duplicate request detected");
    }
    d.sequence = LoginSequence::Class::Field<"_instance", LoginSequence*>();
    d.owned = d.sequence && unity::Alive(d.sequence) && d.sequence->TryCall<"get_ErrorPopup", Popup*()>().value == popup
              && d.sequence->TryCall<"get_ErrorHolder", Holder*()>().value == holder;

    // The Help/Retry layout on client 283 binds the primary action to OnRetry.
    // Never infer which button to press from a label, a position, or the code alone.
    auto* action = popup->Field<"_primaryAction", Action*>();
    if (IsNativeRetry(action) && !IsNativeRetry(popup->Field<"_secondaryAction", Action*>())) {
      d.action = action;
      d.button = popup->Field<"_primaryButton", Button*>();
    }
    return d;
  }

  bool Active(Popup* popup, Button* button)
  {
    return button && unity::Alive(popup) && unity::ActiveAndEnabled(popup) && unity::Alive(button)
           && unity::ActiveAndEnabled(button) && button->TryCall<"IsInteractable", bool()>().value;
  }

  bool Busy()
  {
    return !unity::Application::isFocused() || unity::Input::anyKey() || unity::Input::anyKeyDown()
           || unity::Input::GetMouseButtonUp(0);
  }

  void PopupOpen(auto original, Popup* popup, int32_t mode, Action* primary, Action* secondary, Holder* holder,
                 bool report)
  {
    home_transfer.reset();
    const auto serial = ++modal;
    if (guard.pending)
      Stop("popup-replaced");
    guard.EnterPopup();
    const auto generation = guard.generation;
    const bool returning  = guard.returning;
    original(popup, mode, primary, secondary, holder, report);
    if (serial != modal || generation != guard.generation || !ModSessionSuspended() || (!logging && !returning))
      return;
    try {
      const auto  d       = Read(popup, holder);
      const auto& f       = d.failure;
      const auto  vote    = runtime_config::ActiveQuitVote();
      const bool  binding = d.action && d.action == primary && f.mode == mode;
      const bool  active  = binding && Active(popup, d.button);
      const bool  busy    = Busy();
      const bool  armed   = guard.Open(generation, Clock::now(), f, returning && d.owned && active && vote && !busy);
      Log("[ArenaLogin] reload={} home={} mode={} state={} type={} http={} code={} sync={} message_present={} "
          "duplicate={} owner={} retry={} active={} quit_guard={} busy={} armed={}",
          generation, returning, mode, f.state, f.type, f.http, f.code, f.sync, d.message_present, f.duplicate, d.owned,
          binding, active, vote.has_value(), busy, armed);
      if (!armed || !vote)
        return;
      watch = {Weak::Weak(d.sequence),
               Weak::Weak(popup),
               Weak::Weak(holder),
               Weak::Weak(d.error),
               Weak::Weak(d.action),
               Weak::Weak(d.button),
               *vote};
      if (!watch.sequence || !watch.popup || !watch.holder || !watch.error || !watch.action || !watch.button)
        Stop("weak-ref");
      else
        Log("[ArenaLogin] reload={} waiting_ms={} mode={}", generation,
            std::chrono::duration_cast<std::chrono::milliseconds>(kRetryDelay).count(),
            guard.enabled ? "retry-once" : "dry-run");
    } catch (...) {
      Stop("popup-inspection");
      Log("[ArenaLogin] popup inspection unavailable");
    }
  }

  // In the normal two-stage reload the second callback can corroborate or veto
  // the observed server transition. Optional staged reload arguments alone cannot arm it.
  bool Consistent(const AppReloadArgs& args)
  {
    if (args.switch_to_login_screen)
      return false;
    if (!args.custom_reload_args.has_value || !args.custom_reload_args.value.section_args)
      return true;
    auto* obj = args.custom_reload_args.value.section_args;
    if (obj->klass != Transfer::Class::Raw())
      return false;
    auto*      ctx     = static_cast<Transfer*>(obj);
    const auto home    = ctx->TryCall<"get_IsTransferringToHomeInstance", bool()>();
    const auto visuals = ctx->TryCall<"get_ReloadVisuals", int32_t()>();
    return home && home.value && visuals && visuals.value == 0;
  }
} // namespace

void BeginReload(std::uint64_t id, const AppReloadArgs* args) noexcept
{
  if (!installed)
    return;
  const auto start = std::exchange(home_transfer, std::nullopt);
  if (id != guard.generation) {
    const auto now = Clock::now();
    Stop("new-reload");
    seen_prepare = seen_do = false;
    guard.Begin(id, now, start && now >= *start && now - *start <= kTransferWindow);
    Log("[ArenaLogin] reload={} arena_to_home={}", id, guard.returning);
  }
  bool& seen = args ? seen_do : seen_prepare;
  if (std::exchange(seen, true) || guard.pending)
    Stop("repeated-teardown");
  if (guard.returning && args) {
    try {
      if (Consistent(*args))
        return;
    } catch (...) {
    }
    Log("[ArenaLogin] reload={} transfer context mismatch", id);
    Stop("reload-context");
  }
}

void Ready() noexcept
{
  if (!installed)
    return;
  Stop("game-ready");
  Log("[ArenaLogin] reload={} game-ready", guard.generation);
}

void Poll(std::uint64_t id, bool ready) noexcept
{
  if (!guard.pending)
    return;
  try {
    if (ready || Busy() || runtime_config::ActiveQuitVote() != watch.quit_vote) {
      Stop("input-focus-ready-or-shutdown");
      return;
    }
    auto* popup  = watch.popup.Get<Popup>();
    auto* holder = watch.holder.Get<Holder>();
    auto* button = watch.button.Get<Button>();
    if (!popup || !holder || !Active(popup, button)) {
      Stop("inactive");
      return;
    }
    const auto now  = Clock::now();
    bool       same = true;
    // Only re-read the error, URL and callback at the deadline. Polling a
    // pending dialog otherwise needs only liveness, input and clock checks.
    if (now - guard.opened >= kRetryDelay) {
      const auto d = Read(popup, holder);
      same = d.owned && d.failure.Qualifies() && d.sequence == watch.sequence.Get() && d.button == button
             && d.error == watch.error.Get() && d.action && d.action == watch.action.Get() && ModSessionSuspended();
    }
    const auto decision = guard.Tick(id, now, same, false);
    if (decision == Decision::Waiting || decision == Decision::Idle)
      return;
    const auto vote = watch.quit_vote;
    watch           = {};
    if (decision == Decision::Cancel) {
      Log("[ArenaLogin] reload={} cancelled reason={}", id, same ? "timing-or-reload" : "dialog-changed");
    } else if (decision == Decision::WouldRetry) {
      Log("[ArenaLogin] reload={} would-retry dry-run, left to player", id);
    } else if (decision == Decision::Retry && !Busy() && runtime_config::ActiveQuitVote() == vote) {
      // Consume first. The normal game button owns login and any subsequent error.
      const auto result = button->TryCall<"Press", void()>();
      Log("[ArenaLogin] reload={} native_press_returned={}", id, result.succeeded);
    }
  } catch (...) {
    Stop("poll-exception");
  }
}

void Install(bool log_enabled, bool retry, bool quit_guard)
{
  if (retry && !quit_guard)
    spdlog::warn("[ArenaLogin] Retry disabled because RuntimeConfig quit protection is unavailable");
  if (!log_enabled && !(retry && quit_guard))
    return;
  logging                = log_enabled;
  guard.enabled          = retry && quit_guard;
  const auto      change = Manager::Class::Method<void(Instance*, Instance*)>("ServerInstanceChangedEventHandler");
  const auto      open   = Popup::Class::Method<void(int32_t, Action*, Action*, Holder*, bool)>("Open");
  il2cpp::HookSet hooks("ArenaLogin");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(change), InstanceChanged);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(open), PopupOpen);
  installed = hooks.Commit();
  if (!installed)
    spdlog::warn("[ArenaLogin] observation unavailable, Retry disabled");
  else
    Log("[ArenaLogin] hooks active, mode={}", !quit_guard ? "observe-only" : retry ? "retry-once" : "dry-run");
}
} // namespace arena_login

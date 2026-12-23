// Streamer Mode protects the standalone native Player ID display and the navigation HUD system labels.
#include "features/features.h"
#include "features/navigation_hud.h"
#include "features/streamer_mode.h"
#include "features/streamer_surface_cover.h"
#include "frame.h"
#include "game/settings.h"

#include <algorithm>
#include <array>
#include <il2cpp/hook.h>
#include <memory>
#include <spdlog/spdlog.h>
#include <thread>
#include <utility>
#include <vector>

namespace
{
struct StreamerIdView {
  il2cpp::GcHandle             owner;
  streamer_mode::SurfaceCovers covers;
  bool                         complete = true;
};

struct StreamerAccountViews {
  std::vector<std::shared_ptr<StreamerIdView>> rows;
  Throttle                                     review{std::chrono::milliseconds(250)};
  bool                                         hidden    = false;
  bool                                         reported  = false;
  bool                                         untracked = false;
  bool                                         pending   = false;
  bool                                         installed = false;
};

StreamerAccountViews& StreamerIdViews()
{
  static auto* views = new StreamerAccountViews;
  return *views;
}

il2cpp::CallResult<unity::GameObject*> ObserveStreamerIdLabel(PlayerIdDisplay* owner)
{
  auto* label = owner->Label();
  if (!label)
    return {true, nullptr};
  auto root = il2cpp::GcHandle::Strong(label);
  if (!root)
    return {};
  const auto label_alive = unity::TryAlive(root.Get());
  if (!label_alive || !label_alive.value)
    return {label_alive.succeeded, nullptr};
  const auto object = root.Get<TextLocalizer>()->TryCall<"get_gameObject", unity::GameObject*>();
  if (!object || !object.value)
    return {};
  const auto alive = unity::TryAlive(object.value);
  return {alive.succeeded, alive.value ? object.value : nullptr};
}

bool ApplyStreamerIdView(StreamerIdView& row, bool hidden)
{
  auto* observed_owner = row.owner.Get();
  if (!hidden || !observed_owner)
    return row.covers.Apply();
  auto       owner = il2cpp::GcHandle::Strong(observed_owner);
  const auto alive = owner ? unity::TryAlive(owner.Get()) : il2cpp::CallResult<bool>{};
  if (!alive)
    return false;
  if (!alive.value) {
    row.owner.Reset();
    return row.covers.Apply();
  }

  const auto target = ObserveStreamerIdLabel(owner.Get<PlayerIdDisplay>());
  return target && row.covers.Apply(std::array{target.value});
}

void ReportStreamerAccountCoverage(StreamerAccountViews& views)
{
  views.pending = std::ranges::any_of(views.rows, [](const auto& row) { return !row->complete; });
  if ((views.pending || (views.hidden && views.untracked)) && !std::exchange(views.reported, true))
    spdlog::warn("[StreamerAccountPrivacy] could not verify the Player ID display mask");
}

void UpdateStreamerIdView(PlayerIdDisplay* owner)
{
  auto& views = StreamerIdViews();
  const auto found = std::ranges::find_if(views.rows, [owner](const auto& row) { return row->owner.Get() == owner; });
  const auto row   = found == views.rows.end() ? std::make_shared<StreamerIdView>() : *found;
  if (found == views.rows.end()) {
    row->owner = il2cpp::GcHandle::Weak(owner);
    if (!row->owner) {
      views.untracked = true;
      ReportStreamerAccountCoverage(views);
      return;
    }
    views.rows.push_back(row);
  }
  row->complete = ApplyStreamerIdView(*row, streamer_mode::HidePlayerId());
  ReportStreamerAccountCoverage(views);
}

void ReleaseStreamerIdView(PlayerIdDisplay* owner)
{
  auto&      views = StreamerIdViews();
  const auto found = std::ranges::find_if(views.rows, [owner](const auto& row) { return row->owner.Get() == owner; });
  if (found == views.rows.end())
    return;
  const auto row = *found;
  row->owner.Reset();
  if (row->covers.Apply()) {
    std::erase(views.rows, row);
  } else {
    row->complete = false;
  }
  ReportStreamerAccountCoverage(views);
}

void PlayerIdDisplay_SetPlayerIdToText_Hook(auto original, PlayerIdDisplay* _this, bool enabled)
{
  UpdateStreamerIdView(_this);
  original(_this, enabled);
}

void PlayerIdDisplay_OnDisable_Hook(auto original, PlayerIdDisplay* _this)
{
  original(_this);
  ReleaseStreamerIdView(_this);
}

void StreamerAccountPrivacyFrame()
{
  auto&      views   = StreamerIdViews();
  const bool hidden  = streamer_mode::HidePlayerId();
  const bool changed = std::exchange(views.hidden, hidden) != hidden;
  if (!changed && (views.rows.empty() || !views.review.Due()))
    return;
  if (!hidden)
    views.untracked = false;
  const auto rows = views.rows;
  for (const auto& row : rows)
    if (changed || !row->complete || !row->owner.Get())
      row->complete = ApplyStreamerIdView(*row, hidden);
  std::erase_if(views.rows, [](const auto& row) { return !row->owner.Get() && row->complete; });
  ReportStreamerAccountCoverage(views);
}

bool InstallStreamerAccountPrivacy()
{
  using Class = PlayerIdDisplay::Class;
  if (!unity::CanvasGroup::AlphaAvailable() || !Class::HasField<"_textLocalizer", TextLocalizer*>())
    return false;
  const auto set_method     = Class::Method<void(bool)>("SetPlayerIdToText");
  const auto disable_method = Class::Method<void()>("OnDisable");
  if (!set_method || !disable_method || set_method.Info()->klass != Class::Raw()
      || disable_method.Info()->klass != Class::Raw())
    return false;
  auto* set     = il2cpp::CheckedEntry(set_method);
  auto* disable = il2cpp::CheckedEntry(disable_method);
  if (!set || !disable || set == disable)
    return false;
  il2cpp::HookSet hooks("StreamerAccountPrivacy");
  IL2CPP_STAGE_AT(hooks, set, PlayerIdDisplay_SetPlayerIdToText_Hook);
  IL2CPP_STAGE_AT(hooks, disable, PlayerIdDisplay_OnDisable_Hook);
  StreamerIdViews().installed = hooks.Commit();
  return StreamerIdViews().installed;
}
} // namespace

bool streamer_mode::StandaloneIdAvailable()
{ return StreamerIdViews().installed && FrameDeliveryAvailable(); }

bool streamer_mode::StandaloneIdDegraded()
{
  const auto& views = StreamerIdViews();
  return StandaloneIdAvailable() && HidePlayerId() && (views.pending || views.untracked);
}

const Feature kStreamerAccountPrivacy{"StreamerAccountPrivacy", &Config::Patches::streamermodehooks,
                                      InstallStreamerAccountPrivacy, StreamerAccountPrivacyFrame};

namespace
{
// Incoming and outgoing HUDs can overlap. Keep a cover on every live system
// label until the player disables the protection, including during a rebind.
struct SystemPrivacy {
  std::vector<il2cpp::GcHandle> owners;
  streamer_mode::SurfaceCovers covers;
  Throttle                      review{std::chrono::milliseconds(250)};
  std::thread::id               game_thread;
  bool installed = false, hidden = false, incomplete = false, updating = false, rediscover = false;
};

SystemPrivacy& SystemLabels()
{
  static auto* labels = new SystemPrivacy;
  return *labels;
}

bool HideSystemLabels()
{
  const auto& ui = Config::Get().ui;
  return ui.streamer_mode && ui.streamer_hide_system;
}

bool RememberSystemOwner(SystemPrivacy& labels, FactionInformation* owner)
{
  if (!owner || std::ranges::any_of(labels.owners, [owner](const auto& weak) { return weak.Get() == owner; }))
    return true;
  auto weak = il2cpp::GcHandle::Weak(owner);
  if (!weak)
    return false;
  // OnEnable also runs when protection is off. Discard old owners on admission
  // instead of growing the list with each rebuilt navigation view.
  if (!ModSessionSuspended())
    std::erase_if(labels.owners, [](const il2cpp::GcHandle& item) {
      const auto alive = unity::TryAlive(item.Get());
      return alive && !alive.value;
    });
  labels.owners.push_back(std::move(weak));
  return true;
}

bool CollectSystemLabels(FactionInformation* owner, std::vector<il2cpp::GcHandle>& roots)
{
  auto  names = il2cpp::GcHandle::Strong(owner->systemName());
  auto* list  = names.Get<il2cpp::List<unity::Component*>>();
  if (!list)
    return false;
  const auto count = list->TryCall<"get_Count", int32_t>();
  if (!count || count.value <= 0)
    return false;
  bool complete = true;
  for (int32_t index = 0; index < count.value; ++index) {
    const auto item   = list->TryCall<"get_Item", unity::Component*>(index);
    auto       target = navigation_hud::SystemNameObject(item ? item.value : nullptr);
    if (target)
      roots.push_back(std::move(target));
    else
      complete = false;
  }
  return complete;
}

bool HoldSystemLabels(SystemPrivacy& labels, const std::vector<il2cpp::GcHandle>& roots)
{
  std::vector<unity::GameObject*> objects;
  for (const auto& root : roots)
    objects.push_back(root.Get<unity::GameObject>());
  // A missing or temporarily empty list is not permission to reveal the old one.
  return labels.covers.Hold(objects);
}

void RefreshSystemLabels(FactionInformation* binding = nullptr, bool discover = false)
{
  auto& labels = SystemLabels();
  if (!labels.installed || labels.game_thread != std::this_thread::get_id())
    return;
  if (std::exchange(labels.updating, true)) {
    labels.incomplete = true;
    return;
  }
  struct Done {
    bool& updating;
    ~Done()
    { updating = false; }
  } done{labels.updating};

  const bool hide = HideSystemLabels();
  if (ModSessionSuspended()) {
    // Native UI continues to draw through reload. Only touch the labels supplied
    // by this callback until it is safe to consult the navigation controller again.
    labels.rediscover = true;
    if (!binding || !hide)
      return;
  }
  bool complete = RememberSystemOwner(labels, binding);
  if (!hide && !labels.hidden && !labels.incomplete && !labels.rediscover)
    return;
  if (binding && hide) {
    // A direct write needs immediate coverage even if its weak registration failed.
    // Leave any earlier incomplete observation for a full reconciliation.
    labels.rediscover |= !labels.hidden;
    labels.hidden = true;
    std::vector<il2cpp::GcHandle> roots;
    complete &= CollectSystemLabels(binding, roots);
    complete &= HoldSystemLabels(labels, roots);
    labels.incomplete |= !complete;
    return;
  }
  labels.incomplete = false;
  labels.hidden     = hide;
  labels.rediscover = false;
  if (!hide) {
    labels.incomplete = !labels.covers.Apply();
    return;
  }

  std::vector<il2cpp::GcHandle> roots;
  // A settings write can precede the first context callback seen by this mod.
  if (discover) {
    auto navigation = navigation_hud::FindNavigation();
    if (auto* nav = navigation.Get<HudNavigationViewController>()) {
      auto* current = nav->factionInformationHelper();
      if (!RememberSystemOwner(labels, current)) {
        complete = false;
        if (unity::Alive(current))
          CollectSystemLabels(current, roots);
      }
    }
  }
  std::erase_if(labels.owners, [&](const il2cpp::GcHandle& weak) {
    auto* raw = weak.Get();
    if (!raw)
      return true;
    auto       owner = il2cpp::GcHandle::Strong(raw);
    const auto alive = unity::TryAlive(owner.Get());
    if (!owner || !alive) {
      complete = false;
      return false;
    }
    if (!alive.value)
      return true;
    complete &= CollectSystemLabels(owner.Get<FactionInformation>(), roots);
    return false;
  });
  complete &= HoldSystemLabels(labels, roots);
  labels.incomplete |= !complete;
}

void FactionInformation_OnEnable_Hook(auto original, FactionInformation* self)
{
  RefreshSystemLabels(self);
  original(self);
  RefreshSystemLabels(self);
}

void SetSystemNameContext_Hook(auto original, FactionInformation* self, LocaleTextContext* context,
                               il2cpp::ArrayObject* parameters)
{
  RefreshSystemLabels(self);
  original(self, context, parameters);
  RefreshSystemLabels(self);
}

void StreamerSystemFrame()
{
  auto&      labels  = SystemLabels();
  const bool hide    = HideSystemLabels();
  const bool changed = labels.hidden != hide;
  const bool review  = hide && labels.review.Due();
  if (!changed && !labels.incomplete && !labels.rediscover && !review)
    return;
  // Retry a partial label list on the next frame. Keep full canvas scans off that path.
  RefreshSystemLabels(nullptr,
                      changed || labels.rediscover || (review && (labels.incomplete || labels.owners.empty())));
}

void ResetStreamerSystem()
{
  // No Unity calls or restoration while managers are being torn down.
  auto& labels = SystemLabels();
  labels.owners.clear();
  labels.rediscover = true;
}

bool InstallStreamerSystem()
{
  using Class = FactionInformation::Class;
  if (!unity::CanvasGroup::AlphaAvailable() || !Class::HasField<"_systemName", il2cpp::List<unity::Component*>*>())
    return false;
  const auto enable = Class::Method<void()>("OnEnable");
  const auto set    = Class::Method<void(LocaleTextContext*, il2cpp::ArrayObject*)>("SetSystemNameContext");
  if (!enable || !set || enable.Info()->klass != Class::Raw() || set.Info()->klass != Class::Raw())
    return false;
  auto* activate = il2cpp::CheckedEntry(enable);
  auto* update   = il2cpp::CheckedEntry(set);
  if (!activate || !update || activate == update)
    return false;
  il2cpp::HookSet hooks("StreamerSystem");
  IL2CPP_STAGE_AT(hooks, activate, FactionInformation_OnEnable_Hook);
  IL2CPP_STAGE_AT(hooks, update, SetSystemNameContext_Hook);
  auto& labels       = SystemLabels();
  labels.game_thread = std::this_thread::get_id();
  labels.installed   = hooks.Commit();
  return labels.installed;
}
} // namespace

void streamer_mode::RefreshSystemPrivacy()
{ RefreshSystemLabels(nullptr, true); }

bool streamer_mode::SystemDegraded()
{ return SystemLabels().incomplete; }

const Feature kStreamerSystem{"StreamerSystem",    &Config::Patches::streamermodehooks, InstallStreamerSystem,
                              StreamerSystemFrame, InstallRequirement::kOptional,       ResetStreamerSystem};

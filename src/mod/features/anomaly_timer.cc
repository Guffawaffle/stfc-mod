// [graphics] galactic_anomaly_timer and mirror_space_timer share a countdown under the HUD's Help All / Engage /
// Claim drawer. The earliest active Mirror ship countdown in the viewed system takes priority. All Unity work
// runs on the frame tick. The native HUD setup callback only requests an earlier refresh.

#include "config.h"
#include "features/features.h"
#include "features/navigation_hud.h"
#include "features/system_timer_schedule.h"

#include <il2cpp/hook.h>

#include "game/app.h"
#include "game/fleet.h"

#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/ui.h>

#include <chrono>
#include <cstdint>
#include <utility>

namespace
{
using AnomalyClock = std::chrono::steady_clock;

template <typename T> il2cpp::GcHandle AnomalyTimerRoot(const il2cpp::CallResult<T*>& observed)
{ return observed ? il2cpp::GcHandle::Strong(observed.value) : il2cpp::GcHandle{}; }

int64_t MirrorRemainingTicks(HudNavigationViewController* nav)
{
  auto context = AnomalyTimerRoot(nav->TryCall<"get_CanvasContext", NavigationViewData*>());
  auto address =
      context ? AnomalyTimerRoot(context.Get<NavigationViewData>()->TryCall<"get_ViewingAddress", NodeAddress*>())
              : il2cpp::GcHandle{};
  const auto system = address ? address.Get<NodeAddress>()->TrySystem() : il2cpp::CallResult<int64_t>{};
  if (!system || system.value <= 0)
    return 0;

  auto bar = il2cpp::GcHandle::Strong(unity::Newest<FleetBarViewController>());
  auto fleets =
      bar ? AnomalyTimerRoot(bar.Get<FleetBarViewController>()->TryCall<"get_CanvasContext", FleetBarContext*>())
          : il2cpp::GcHandle{};
  auto data = fleets ? AnomalyTimerRoot(fleets.Get<FleetBarContext>()->TryCall<"get_FleetData", il2cpp::ArrayObject*>())
                     : il2cpp::GcHandle{};
  if (!data)
    return 0;
  const auto checked = il2cpp::TryReferenceArray<FleetPlayerData*>(data.Get());
  if (!checked || !checked.value)
    return 0;

  int64_t remaining = 0;
  for (auto* entry : il2cpp::Items(checked.value)) {
    auto fleet = il2cpp::GcHandle::Strong(entry);
    if (!fleet)
      continue;
    auto*      player = fleet.Get<FleetPlayerData>();
    const auto mirror = player->TryIsInMirrorUniverse();
    if (!mirror)
      return 0;
    if (!mirror.value)
      continue;
    const auto observed_location = player->TryAddress();
    if (!observed_location)
      return 0;
    auto location = AnomalyTimerRoot(observed_location);
    if (!location)
      continue;
    const auto fleet_system = location.Get<NodeAddress>()->TrySystem();
    if (!fleet_system)
      return 0;
    if (fleet_system.value != system.value)
      continue;

    StatusEffect* effect = nullptr;
    const auto    found  = player->TryGetStatusEffectData(StatusEffectType::MirrorUniverseTimer, effect);
    if (!found)
      return 0;
    auto status = found.value ? il2cpp::GcHandle::Strong(effect) : il2cpp::GcHandle{};
    if (!status)
      continue;
    const auto active = status.Get<StatusEffect>()->TryIsStatusActive();
    if (!active)
      return 0;
    if (!active.value)
      continue;
    const auto time = status.Get<StatusEffect>()->TryRemainingTimespan();
    if (!time)
      return 0;
    if (time.value.ticks > 0 && (remaining == 0 || time.value.ticks < remaining))
      remaining = time.value.ticks;
  }
  return remaining;
}

// The countdown panel under the upper-right Help All / Engage / Claim drawer. Parenting to the drawer follows its
// scale and visibility without moving any native button.
class AnomalyTimer
{
public:
  unity::RectTransform* ActivePanel(unity::Transform* parent) const
  { return navigation_hud::ActivePanel(panel_, rect_, parent); }

  void Listen(bool available)
  { events_ = available; }

  void RequestRefresh()
  { refresh_ = true; }

  void Update(AnomalyClock::time_point now = AnomalyClock::now())
  {
    const auto& graphics        = Config::Get().graphics;
    const bool  anomaly_enabled = graphics.galactic_anomaly_timer;
    const bool  mirror_enabled  = graphics.mirror_space_timer;
    const bool  changed         = anomaly_enabled != anomaly_ || mirror_enabled != mirror_;
    anomaly_                    = anomaly_enabled;
    mirror_                     = mirror_enabled;
    if (!anomaly_enabled && !mirror_enabled) {
      if (changed) {
        DestroyPanel();
        navigation_.Reset();
        next_discovery_ = {};
      }
      return;
    }
    if (!changed && now < next_update_ && (!refresh_ || now < next_wake_))
      return;
    if (std::exchange(refresh_, false) || changed)
      next_discovery_ = {};
    next_wake_   = now + std::chrono::milliseconds(250);
    next_update_ = now + std::chrono::seconds(1);
    auto* nav = Navigation(now);
    // Target cards temporarily hide native HUD canvases. Keep the mounted panel's own visibility unchanged so
    // it reappears with its parent, without waiting for the next countdown or owner-discovery tick.
    if (!nav)
      return;
    // A target preview can hide the drawer independently of the navigation canvas.
    // Wait for its return without reading fleet effects or writing an invisible label.
    auto* parent = drawer_parent_.Get<unity::Transform>();
    if (unity::Alive(parent)) {
      auto* object = parent->gameObject();
      if (unity::Alive(object) && !object->activeInHierarchy()) {
        next_update_ = now + std::chrono::milliseconds(250);
        return;
      }
    }
    int64_t ticks = mirror_enabled ? MirrorRemainingTicks(nav) : 0;
    if (ticks <= 0 && anomaly_enabled && nav->CanShowGalacticAnomaly())
      ticks = RemainingTicks(nav);
    auto* label = label_.Get<unity::TMP_Text>();
    auto* panel = panel_.Get<unity::GameObject>();
    if (panel_ && (!unity::Alive(panel) || !unity::Alive(label))) {
      DestroyPanel();
      label = nullptr;
      panel = nullptr;
    }
    next_update_ = now + system_timer::Delay(ticks, mirror_enabled, events_);
    if (ticks <= 0) {
      if (panel)
        SetPanelActive(panel, false);
      return;
    }
    if (!label) {
      label = Create(nav);
      panel = panel_.Get<unity::GameObject>();
    }
    if (!label || !panel) {
      static bool warned = false;
      if (!std::exchange(warned, true))
        spdlog::warn("[AnomalyTimer] could not build the countdown panel; leaving the HUD unchanged");
      DestroyPanel();
      next_update_ = now + std::chrono::seconds(5);
      return;
    }

    // TimeSpan ticks are 100 ns. Round up, so the last second shows as 1s rather than 0s.
    const auto seconds = ticks / 10'000'000 + (ticks % 10'000'000 != 0);
    if (seconds != shown_seconds_) {
      shown_seconds_  = seconds;
      const auto text = seconds >= 3600
                            ? fmt::format("{}h {:02}m {:02}s", seconds / 3600, seconds / 60 % 60, seconds % 60)
                            : fmt::format("{:02}m {:02}s", seconds / 60, seconds % 60);
      label->SetText(text);
    }
    SetPanelActive(panel, true);
  }

private:
  static void SetPanelActive(unity::GameObject* panel, bool visible)
  {
    // If Unity cannot report the state, still issue the requested show or hide.
    const auto active = panel->TryCall<"get_activeSelf", bool>();
    if (!active || active.value != visible)
      panel->SetActive(visible);
  }

  // Navigation and the alliance drawer have separate registered owner canvases.
  HudNavigationViewController* Navigation(AnomalyClock::time_point now)
  {
    if (Hub::CurrentSection() != SectionID::Navigation_System) {
      DestroyPanel();
      navigation_.Reset();
      next_discovery_ = {};
      return nullptr;
    }
    auto* nav = navigation_.Get<HudNavigationViewController>();
    if (now < next_discovery_)
      return navigation_hud::Active(nav) ? nav : nullptr;
    next_discovery_ = now + std::chrono::seconds(1);
    auto current    = navigation_hud::FindNavigation();
    if ((current && current.Get() != nav) || !unity::Alive(nav)) {
      DestroyPanel();
      navigation_ = std::move(current);
    } else if (label_ && !PanelOwnerCurrent()) {
      DestroyPanel();
    }
    nav = navigation_.Get<HudNavigationViewController>();
    return navigation_hud::Active(nav) ? nav : nullptr;
  }

  bool PanelOwnerCurrent()
  {
    auto* drawer = drawer_.Get<HudAllianceAndNewsViewController>();
    if (!unity::Alive(drawer))
      return false;
    auto current = navigation_hud::FindAllianceDrawer();
    if (current && current.Get() != drawer)
      return false;
    // A hidden registered canvas is unavailable to discovery, but its live mount remains ours.
    auto anchor = navigation_hud::FindDrawerAnchor(drawer);
    return unity::Alive(anchor.parent.Get()) && anchor.parent.Get() == drawer_parent_.Get();
  }

  void DestroyPanel()
  {
    if (auto* panel = panel_.Get<unity::GameObject>(); unity::Alive(panel)) {
      panel->SetActive(false);
      unity::Destroy(panel);
    }
    label_.Reset();
    rect_.Reset();
    panel_.Reset();
    drawer_parent_.Reset();
    drawer_.Reset();
    shown_seconds_ = -1;
  }

  static int64_t RemainingTicks(HudNavigationViewController* nav)
  {
    auto*   context = nav->CanvasContext();
    auto*   address = context ? context->ViewingAddress() : nullptr;
    int64_t system  = address ? address->System() : -1;
    auto*   manager = system > 0 ? GalacticAnomaliesManager::Current() : nullptr;
    auto*   anomaly = manager ? manager->GetSystemGalacticAnomalies(system) : nullptr;
    if (!anomaly || !anomaly->IsActive())
      return 0;
    auto* timer = anomaly->EndTimeTimerDataContext();
    return timer ? timer->RemainingTime().ticks : 0;
  }

  // Builds the panel: the native rounded sprite twice, with a narrow inset making the border, and a countdown in
  // the system-name font. A missing sprite still gives a visible frame. Returns the countdown label, or null.
  unity::TMP_Text* Create(HudNavigationViewController* nav)
  {
    auto  names       = navigation_hud::FindSystemNames(nav);
    auto  name_object = navigation_hud::SystemNameObject(il2cpp::At(names.Get<il2cpp::List<unity::Component*>>(), 0));
    auto* object      = name_object.Get<unity::GameObject>();
    auto  font_source = il2cpp::GcHandle::Strong(object ? object->GetComponent<unity::TextMeshProUGUI>() : nullptr);
    auto* source      = font_source.Get<unity::TextMeshProUGUI>();
    auto  font_root   = il2cpp::GcHandle::Strong(source ? source->font() : nullptr);
    auto* font        = font_root.Get<il2cpp::Object>();
    if (!unity::Alive(font))
      return nullptr;

    auto  drawer = navigation_hud::FindAllianceDrawer();
    auto  anchor = navigation_hud::FindDrawerAnchor(drawer.Get<HudAllianceAndNewsViewController>());
    auto* parent = anchor.parent.Get<unity::Transform>();
    if (!unity::Alive(parent))
      return nullptr;

    il2cpp::GcHandle panel, fill, text;
    auto*            panel_rect = unity::CreateUiObject("CommunityMod_AnomalyTimer", parent, panel);
    if (!panel_rect) {
      Abandon(panel);
      return nullptr;
    }
    panel_rect->Place({0.5f, 0}, {0.5f, 0}, {0.5f, 1}, {198, 38}, {0, -40});
    auto* rounded = navigation_hud::NativeBackgroundSprite(nav);
    if (!navigation_hud::AddPanelImage(panel.Get<unity::GameObject>(), {0.64f, 0.34f, 0.46f, 0.85f}, rounded)) {
      Abandon(panel);
      return nullptr;
    }

    auto* fill_rect = unity::CreateUiObject("AnomalyFill", panel_rect, fill);
    if (!fill_rect
        || !navigation_hud::AddPanelImage(fill.Get<unity::GameObject>(), {0.06f, 0.10f, 0.14f, 0.96f}, rounded)) {
      Abandon(panel);
      return nullptr;
    }
    fill_rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}, {194, 34}, {0, 0});
    fill.Get<unity::GameObject>()->SetActive(true);

    auto* text_rect = unity::CreateUiObject("Countdown", panel_rect, text);
    auto* label     = text_rect ? text.Get<unity::GameObject>()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
    if (!label) {
      Abandon(panel);
      return nullptr;
    }
    text_rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}, {190, 28}, {0, 0});
    label->SetFont(font);
    label->SetFontSize(22);
    label->SetAlignment(unity::TMP_Text::Alignment::Center);
    label->SetColor({0.95f, 0.83f, 0.89f, 1});
    label->SetRaycastTarget(false);
    label->SetEnableWordWrapping(false);
    text.Get<unity::GameObject>()->SetActive(true);
    // Retain the panel we created. The label can disappear before the panel does.
    label_ = il2cpp::GcHandle::Strong(label);
    rect_  = il2cpp::GcHandle::Strong(panel_rect);
    panel_ = std::move(panel);
    if (!label_ || !rect_ || !panel_)
      return nullptr;
    drawer_        = std::move(drawer);
    drawer_parent_ = std::move(anchor.parent);
    return label;
  }

  // Destroys a half-built panel.
  static void Abandon(il2cpp::GcHandle& panel)
  {
    if (auto* object = panel.Get<unity::GameObject>(); unity::Alive(object))
      unity::Destroy(object);
  }

  il2cpp::GcHandle         navigation_, drawer_, drawer_parent_, panel_, rect_, label_;
  AnomalyClock::time_point next_update_{}, next_discovery_{}, next_wake_{};
  bool                     refresh_ = false, events_ = false, anomaly_ = false, mirror_ = false;
  int64_t                  shown_seconds_ = -1;
};

// Leaked on purpose: its GC handles must not be released by static destructors after the runtime is gone.
AnomalyTimer* anomaly_timer = nullptr;

void AnomalyTimerFrame()
{ anomaly_timer->Update(); }

// This is the substantive HUD method used by the native anomaly change handler.
// The original still owns all native animation and UI state.
void AnomalySetupHook(auto original, HudNavigationViewController* nav)
{
  original(nav);
  if (anomaly_timer)
    anomaly_timer->RequestRefresh();
}

bool InstallAnomalyTimer()
{
  anomaly_timer = new AnomalyTimer;
  il2cpp::HookSet hooks("AnomalyTimer");
  IL2CPP_STAGE_AT(
      hooks, il2cpp::CheckedEntry(HudNavigationViewController::Class::Method<void()>("SetupGalacticAnomaliesInfo")),
      AnomalySetupHook);
  // Keep the countdown usable on a client without this optional signal.
  anomaly_timer->Listen(hooks.Commit());
  return true;
}
} // namespace

unity::RectTransform* navigation_hud::AnomalyPanel(unity::Transform* parent)
{ return anomaly_timer ? anomaly_timer->ActivePanel(parent) : nullptr; }

const Feature kAnomalyTimer{"AnomalyTimer", &Config::Patches::galacticanomalytimerhooks, InstallAnomalyTimer,
                            AnomalyTimerFrame};

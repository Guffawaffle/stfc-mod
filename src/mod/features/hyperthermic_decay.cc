// [ui].hyperthermic_decay_tracker and mantis_buff_tracker share a System HUD.
// The game owns their art, timer rings and click details. No detours or uploads.
#include "config.h"
#include "features/features.h"
#include "features/hyperthermic_decay_hud.h"
#include "features/system_buffs.h"

#include "game/hyperthermic_decay.h"

#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>

#include <chrono>
#include <optional>
#include <string>
#include <vector>

namespace
{
namespace decay_binding = hyperthermic_decay_binding;
using DecayClock        = std::chrono::steady_clock;

struct BuffTracker {
  hyperthermic_decay_hud::Hud                  hud;
  std::vector<hyperthermic_decay::Observation> observations;
  DecayClock::time_point                       next_context{}, next_update{};
  std::optional<hyperthermic_decay::Rows>      previous;
  std::optional<bool>                          native_ready;
  il2cpp::GcHandle                             manager_root;
  std::optional<int64_t>                       selected_mantis;
  bool                                         enabled = false, in_system = false;

  BuffTracker()
  { observations.reserve(system_buffs::kSlots); }

  bool Read(bool& amplifiers, FleetPlayerData* mantis, hyperthermic_decay_hud::BuffRoots& sources)
  {
    observations.clear();
    const auto current = decay_binding::TryCurrentManager();
    auto*      owner   = current ? current.value : nullptr;
    if (owner != manager_root.Get()) {
      previous.reset();
      manager_root = il2cpp::GcHandle::Strong(owner);
    }
    owner = manager_root.Get<decay_binding::Manager>();
    if (!owner)
      return false;
    const auto acquired = owner->TryActiveBuffs();
    auto       root     = il2cpp::GcHandle::Strong(acquired ? acquired.value : nullptr);
    auto*      list     = root.Get<il2cpp::List<decay_binding::BuffData*>>();
    if (!list)
      return false;
    const auto count = list->TryCall<"get_Count", int32_t>();
    if (!count || count.value < 0)
      return false;
    il2cpp::CallResult<int64_t> server_time;
    bool                        sampled_time = false;
    for (int32_t index = 0; index < count.value; ++index) {
      const auto item    = list->TryCall<"get_Item", decay_binding::BuffData*>(index);
      auto       element = il2cpp::GcHandle::Strong(item ? item.value : nullptr);
      auto*      buff    = element.Get<decay_binding::BuffData>();
      if (!buff)
        return false;
      const auto id = buff->TryId();
      if (!id)
        return false;
      const auto slot =
          system_buffs::Slot(id.value, amplifiers, [&] { return mantis && owner->AppliesTo(buff, mantis); });
      if (!slot)
        continue;
      const auto value  = buff->TryValue();
      const auto expiry = buff->TryExpiryTicks();
      if (!sampled_time && expiry && expiry.value) {
        server_time  = decay_binding::TryServerTicks();
        sampled_time = true;
      }
      // A readable nullable field can prove no expiry. Otherwise retain the
      // native fallback; unavailable expiry is never treated as permanent.
      const auto expired = expiry && (!expiry.value || server_time)
                               ? il2cpp::CallResult<bool>{true, expiry.value && *expiry.value <= server_time.value}
                               : buff->TryHasExpired();
      if (!value || !expired) {
        // Never show a partial Beam total. Once we know the ID, a bad
        // amplifier cannot invalidate the selected ship's Actian effects.
        if (*slot < system_buffs::kAmplifiers)
          amplifiers = false;
        continue;
      }
      // Rank participates in native context refresh even when diagnostics are off.
      const auto             rank = buff->TryRank();
      std::optional<int64_t> seconds;
      if (server_time && expiry && expiry.value) {
        const auto ticks = *expiry.value - server_time.value;
        seconds          = ticks / 10'000'000 + (ticks > 0 && ticks % 10'000'000 != 0);
      }
      observations.push_back({id.value, value.value, expired.value, seconds,
                              rank ? std::optional<int32_t>{rank.value} : std::nullopt,
                              expiry ? expiry.value : std::nullopt});
      sources[*slot] = std::move(element);
    }
    return true;
  }

  void Trace(const hyperthermic_decay::Rows& rows)
  {
    if (previous && hyperthermic_decay::SameNativeSnapshot(*previous, rows))
      return;
    for (size_t index = 0; index < rows.entries.size(); ++index) {
      const auto& after  = rows.entries[index];
      const auto* before = previous && previous->entries[index] ? &*previous->entries[index] : nullptr;
      if (!after) {
        if (before)
          spdlog::debug("[HyperthermicDecay] event=removed level={}", before->hostileLevel);
        continue;
      }
      const auto& observation = after->observation;
      if (before && before->occurrences == after->occurrences
          && hyperthermic_decay::SameNativeObservation(before->observation, observation))
        continue;
      const char* event = !previous ? "baseline" : !before ? "added" : "updated";
      if (!hyperthermic_decay::IsActive(observation))
        event = "expired";
      else if (before && before->observation.expiryTicks && observation.expiryTicks
               && *observation.expiryTicks > *before->observation.expiryTicks)
        event = "expiry_extended";
      const auto number = [](auto value) { return value ? std::to_string(*value) : "unavailable"; };
      spdlog::debug("[HyperthermicDecay] event={} level={} value={:.3f}% rank={} expires_ticks={} "
                    "previous_expires_ticks={} remaining_s={} observed_entries={}",
                    event, after->hostileLevel, observation.value * 100, number(observation.rank),
                    number(observation.expiryTicks), before ? number(before->observation.expiryTicks) : "none",
                    number(observation.remainingSeconds), after->occurrences);
    }
    const auto summary = hyperthermic_decay::SummarizeRows(rows);
    spdlog::debug("[HyperthermicDecay] active_levels={} contributing_levels={} decay={:.3f}% values_valid={} "
                  "duplicate_entries={}",
                  summary.active, summary.contributing, summary.decayPercent, summary.valuesValid,
                  rows.duplicateEntries);
    previous = rows;
  }

  void Clear()
  {
    hud.Clear();
    selected_mantis.reset();
    observations.clear();
    previous.reset();
    native_ready.reset();
    manager_root.Reset();
    next_update = {};
    in_system   = false;
  }

  void Update()
  {
    const auto& ui = Config::Get().ui;
    if (!ui.hyperthermic_decay_tracker && !ui.mantis_buff_tracker) {
      if (enabled) {
        Clear();
        next_context = {};
        enabled      = false;
      }
      return;
    }
    enabled        = true;
    const auto now = DecayClock::now();
    // Mod discovery checks scene context four times a second and samples buffs
    // once a second. Each visible native widget owns its normal game Update.
    if (now < next_context && (!in_system || now < next_update))
      return;
    next_context = now + std::chrono::milliseconds(250);
    if (Hub::CurrentSection() != SectionID::Navigation_System) {
      if (in_system)
        Clear();
      return;
    }
    in_system = true;

    auto*      fleets   = ui.mantis_buff_tracker ? FleetsManager::Existing() : nullptr;
    auto*      selected = fleets ? fleets->GetSelectedFleetData() : nullptr;
    const auto ship =
        selected && selected->HullId() == system_buffs::kMantisHull ? selected->ShipInstanceId() : std::nullopt;
    if (now < next_update && ship == selected_mantis)
      return;
    selected_mantis = ship;
    auto fleet      = il2cpp::GcHandle::Strong(ship ? selected : nullptr);
    // Keep elapsed frame time from accumulating into a skipped countdown second.
    next_update = std::chrono::floor<std::chrono::seconds>(now) + std::chrono::seconds(1);
    if (!ui.hyperthermic_decay_tracker && !fleet) {
      hud.Hide();
      previous.reset();
      return;
    }
    if (!hud.Prepare()) {
      previous.reset();
      return;
    }
    const bool                        diagnostics = spdlog::should_log(spdlog::level::debug);
    hyperthermic_decay_hud::BuffRoots sources;
    system_buffs::Display             display;
    if (!diagnostics || !ui.hyperthermic_decay_tracker)
      previous.reset();
    auto* mantis     = fleet.Get<FleetPlayerData>();
    bool  amplifiers = ui.hyperthermic_decay_tracker;
    if (!Read(amplifiers, mantis, sources)) {
      hud.Hide();
      if (previous)
        spdlog::debug("[HyperthermicDecay] observation=unavailable");
      previous.reset();
      return;
    }
    if (amplifiers) {
      const auto canonical = hyperthermic_decay::CanonicalRows(observations);
      if (diagnostics)
        Trace(canonical);
      display.AddAmplifiers(canonical);
    } else if (previous) {
      spdlog::debug("[HyperthermicDecay] observation=unavailable");
      previous.reset();
    }
    if (mantis)
      display.AddMantis(observations);
    const auto& graphics = Config::Get().graphics;
    const bool  ready    = hud.Show(display, sources, graphics.galactic_anomaly_timer || graphics.mirror_space_timer);
    if (diagnostics && native_ready != ready)
      spdlog::debug("[HyperthermicDecay] native_widgets_ready={}", ready);
    native_ready = ready;
  }
};

void HyperthermicDecayFrame()
{
  // Runtime-owned UI roots must not be released by a static destructor after
  // IL2CPP shutdown. Disabled sessions never allocate this owner or touch game data.
  static BuffTracker* tracker = nullptr;
  const auto&         ui      = Config::Get().ui;
  if (!tracker && !ui.hyperthermic_decay_tracker && !ui.mantis_buff_tracker)
    return;
  if (!tracker)
    tracker = new BuffTracker;
  tracker->Update();
}
} // namespace

const Feature kHyperthermicDecay{"HyperthermicDecay", nullptr, nullptr, HyperthermicDecayFrame};

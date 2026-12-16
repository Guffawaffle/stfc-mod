// Cargo labels: [ui] format_cargo_values and cargo_significant_decimals control abbreviated totals (1.25M).
// show_cargo_full corrects the native cargo indicators. On Windows instant_cargo_counter skips the count-up animation.

#include "config.h"
#include "features/features.h"

#include "game/fleet_opc.h"
#include "game/server.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <string_view>

namespace
{
// The localization identifier of the "X of Y" cargo label.
constexpr std::string_view kCargoIdentifier = "shared_x_of_y_x_coloured";

// --- Cargo format ---

// Localize() reads m_significantDecimals after SetLocalTextParameters, so setting it first covers the label's
// next render.
void ColourTextLocalizer_SetLocalTextParameters_Hook(auto original, ColourTextLocalizer* _this, bool parse_id,
                                                     void* args)
{
  const auto& ui = Config::Get().ui;
  if (ui.format_cargo_values && TextLocalizer::CargoFormatFieldsAvailable() && _this->IdentifierIs(kCargoIdentifier)) {
    const auto decimals = std::clamp(ui.cargo_significant_decimals, 0, 6);
    if (_this->significantDecimals() != decimals)
      _this->SetSignificantDecimals(decimals);
  }
  original(_this, parse_id, args);
}

// --- Selected ship cargo ---
CargoProgressData* CargoForBar(LegacyComparableProgressBar* bar)
{
  if (!LegacyComparableProgressBar::CargoFieldsAvailable())
    return nullptr;
  auto* label = bar->currentValue_X_of_Y();
  if (!label || !label->IdentifierIs(kCargoIdentifier))
    return nullptr;
  il2cpp::Object* context = bar->context();
  if (context && context->klass == CargoProgressData::Class::Raw())
    return static_cast<CargoProgressData*>(context);
  static bool reported = false;
  if (!reported) {
    reported = true;
    spdlog::warn("[InstantCargo] the cargo label shows a {}, not cargo; keeping the game's count-up",
                 context ? il2cpp::ClassName(context->klass) : "null");
  }
  return nullptr;
}

// Use the hold's unrounded values. The animated label can lose several units to float precision.
struct CargoReading {
  double used{}, capacity{};
  bool   operator==(const CargoReading&) const = default;
  bool   Available() const
  { return std::isfinite(capacity) && capacity > 0 && std::isfinite(used); }
  bool Full() const
  {
    // Loot can stop one unit below the client's calculated capacity. Allow that gap only for display.
    return Available() && used > 0 && (used >= capacity || capacity - used == 1);
  }
};

// Some bars redraw continuously. Never copy localized text, player IDs or pointers into the log.
struct CargoLogEntry {
  CargoReading     reading;
  bool             enabled;
  std::string_view marker;
  bool             operator==(const CargoLogEntry&) const = default;
};

struct CargoLogFilter {
  using Clock = std::chrono::steady_clock;
  Clock::time_point next{};
  CargoLogEntry     last{};

  bool Accept(CargoLogEntry entry, Clock::time_point now)
  {
    // A forecast or a nearly full bar can precede the only full redraw.
    // Let progress toward FULL through, but keep alternating pooled bars bounded.
    const bool recovered    = entry.reading.Available() && !last.reading.Available();
    const bool reached_full = entry.reading.Full() && !last.reading.Full();
    if (entry == last || (now < next && !recovered && !reached_full))
      return false;
    next = now + std::chrono::milliseconds(250);
    last = entry;
    return true;
  }
};

CargoLogFilter cargo_log, fleet_icon_log, cargo_panel_log;

bool CargoLoggingEnabled()
{ return Config::Get().diagnostics.cargo && spdlog::should_log(spdlog::level::info); }

// A ship switch can update the hold without redrawing the X-of-Y label.
// While diagnosing, sample the model independently so the two can be compared.
struct HoldSample {
  std::optional<int64_t> ship;
  CargoReading           reading;
  bool                   selected, hold, progress;
  bool                   operator==(const HoldSample&) const = default;
};
CargoLogFilter::Clock::time_point next_hold_sample{};
std::optional<HoldSample>         last_hold;

// Keep the label's typed lookup and the hold's runtime lookup. A failed
// numerator is unavailable, while zero is a real empty hold.
CargoReading ReadTotals(auto* data)
{
  const auto used = data->template TryCall<"get_CurrentValue", double>();
  const auto max  = data->template TryCall<"get_MaxValue", double>();
  if (!used || !max)
    return {};
  const CargoReading reading{used.value, max.value};
  return reading.Available() ? reading : CargoReading{};
}

CargoReading ReadCurrentHold(il2cpp::Object* data)
{
  if (!data)
    return {};
  if (data->klass == CargoProgressData::Class::Raw() && !static_cast<CargoProgressData*>(data)->IsCurrentCargo())
    return {};
  return ReadTotals(data);
}

void TraceSelectedCargo()
{
  if (!CargoLoggingEnabled())
    return;
  const auto now = CargoLogFilter::Clock::now();
  if (now < next_hold_sample)
    return;
  next_hold_sample = now + std::chrono::seconds(1);
  auto* fleets     = FleetsManager::Existing();
  // On startup the manager exists before the service that backs GetSelectedFleetData.
  auto*            fleet   = fleets && fleets->HasFleetService() ? fleets->GetSelectedFleetData() : nullptr;
  const auto       ship    = fleet ? fleet->ShipInstanceId() : std::nullopt;
  const auto       cargo   = fleet_opc_binding::Cargo(fleet);
  auto             hold    = il2cpp::GcHandle::Strong(cargo ? cargo.value : nullptr);
  auto             current = hold ? hold.Get<fleet_opc_binding::Hold>()->Current() : nullptr;
  auto             root    = il2cpp::GcHandle::Strong(current);
  const auto       reading = ReadCurrentHold(root.Get<il2cpp::Object>());
  const HoldSample sample{ship, reading, fleet != nullptr, static_cast<bool>(hold), static_cast<bool>(root)};
  if (sample == last_hold)
    return;
  last_hold = sample;
  if (reading.Available())
    spdlog::info("[Cargo] source=hold used={:.17g} capacity={:.17g} full={}", reading.used, reading.capacity,
                 reading.Full());
  else
    spdlog::info("[Cargo] source=hold totals=unavailable selected={} hold={} progress={}", sample.selected, sample.hold,
                 sample.progress);
}

void LogCargo(CargoLogEntry entry, CargoLogFilter& filter = cargo_log, std::string_view source = "label")
{
  if (!filter.Accept(entry, CargoLogFilter::Clock::now()))
    return;
  const auto& reading = entry.reading;
  if (!reading.Available()) {
    spdlog::info("[Cargo] source={} totals=unavailable correction_enabled={} render={}", source, entry.enabled,
                 entry.marker);
    return;
  }
  spdlog::info("[Cargo] source={} used={:.17g} capacity={:.17g} full={} correction_enabled={} render={}", source,
               reading.used, reading.capacity, reading.Full(), entry.enabled, entry.marker);
}

// Only the visuals change. Mining and other gameplay decisions still use the game's original fill level.
void CargoHoldWidget_SetProtectedCargoState_Hook(auto original, CargoHoldWidget* widget)
{
  const bool enabled = Config::Get().ui.show_cargo_full;
  const bool logging = CargoLoggingEnabled();
  auto*      hold    = enabled || logging ? widget->context() : nullptr;
  original(widget);
  if (!hold || widget->context() != hold)
    return;
  const auto state    = widget->state();
  const bool eligible = state == CargoHoldWidget::State::CargoOverProtected;
  if (!logging && !eligible)
    return;
  const auto  reading = ReadCurrentHold(hold->Current());
  const char* render  = state == CargoHoldWidget::State::CargoFull ? "native_full" : "native";
  if (enabled && eligible && reading.Full())
    render = widget->ShowFull(hold) ? "corrected_full" : "unavailable";
  if (logging)
    LogCargo({reading, enabled, render}, cargo_panel_log, "panel");
}

FleetPipType FleetsManager_FleetPipTypeForFleet_Hook(auto original, FleetsManager* manager, FleetPlayerData* fleet)
{
  const auto icon    = original(manager, fleet);
  const bool enabled = Config::Get().ui.show_cargo_full;
  const bool logging = CargoLoggingEnabled();
  if (!fleet || (!enabled && !logging))
    return icon;

  // A depleted mine can also use the idle icon. Preserve that warning and higher priority icons such as warp.
  const bool eligible = icon == FleetPipType::HasCargo
                        || (icon == FleetPipType::IdleInSpace && fleet->CurrentState() == FleetState::IdleInSpace);
  if (!eligible && !(logging && icon == FleetPipType::CargoFull))
    return icon;

  const auto hold    = fleet_opc_binding::Cargo(fleet);
  const auto reading = ReadCurrentHold(hold && hold.value ? hold.value->Current() : nullptr);
  const bool correct = enabled && eligible && reading.Full();
  if (logging) {
    const auto native = icon == FleetPipType::CargoFull ? "native_full" : "native";
    LogCargo({reading, enabled, correct ? "corrected_full" : native}, fleet_icon_log, "fleet_bar");
  }
  return correct ? FleetPipType::CargoFull : icon;
}

bool InstallCargoIndicators()
{
  il2cpp::HookSet hooks("CargoIndicators");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(CargoHoldWidget::Class::Method<void()>("SetProtectedCargoState")),
                  CargoHoldWidget_SetProtectedCargoState_Hook);
  IL2CPP_STAGE_AT(
      hooks, il2cpp::CheckedEntry(FleetsManager::Class::Method<FleetPipType(FleetPlayerData*)>("FleetPipTypeForFleet")),
      FleetsManager_FleetPipTypeForFleet_Hook);
  return hooks.Commit();
}

#if _WIN32
struct CargoSnapScope {
  LegacyComparableProgressBar* bar;
  bool                         previous;
  explicit CargoSnapScope(LegacyComparableProgressBar* value)
      : bar(value)
      , previous(bar->snapToValue())
  { bar->SetSnapToValue(true); }
  ~CargoSnapScope()
  { bar->SetSnapToValue(previous); }
};
#endif

void LegacyComparableProgressBar_SetWidgetData_Hook(auto original, LegacyComparableProgressBar* _this)
{
#if _WIN32
  const bool instant = Config::Get().ui.instant_cargo_counter;
#else
  constexpr bool instant = false;
#endif
  const bool logging = CargoLoggingEnabled();
  auto*      cargo   = instant || logging ? CargoForBar(_this) : nullptr;
  if (!cargo) {
    original(_this);
    return;
  }
  auto owner = il2cpp::GcHandle::Strong(_this);
  if (!owner) {
    original(_this);
    return;
  }
#if _WIN32
  if (instant) {
    CargoSnapScope scope(_this);
    original(_this);
  } else
#endif
    original(_this);
  if (!logging)
    return;
  // A pooled bar can bind to a different ship during the native redraw.
  auto*      bar     = owner.Get<LegacyComparableProgressBar>();
  const bool enabled = Config::Get().ui.show_cargo_full;
  if (!bar || CargoForBar(bar) != cargo) {
    LogCargo({{}, enabled, "rebound"});
    return;
  }
  const bool current = cargo->IsCurrentCargo();
  LogCargo({current ? ReadTotals(cargo) : CargoReading{}, enabled, current ? "native" : "projected_or_unavailable"});
}

bool InstallInstantCargo()
{
  if (!LegacyComparableProgressBar::CargoFieldsAvailable()) {
    spdlog::warn("[InstantCargo] cargo field metadata unavailable; native counter retained");
    return false;
  }
  auto method = LegacyComparableProgressBar::Class::Method<void()>("SetWidgetData");
  // The lookup walks parents; only detour the bar's own override, never the shared Widget`1.SetWidgetData.
  if (method && method.Info()->klass != LegacyComparableProgressBar::Class::Raw()) {
    spdlog::warn("[InstantCargo] the progress bar no longer overrides SetWidgetData; not hooking the shared one");
    return false;
  }
  il2cpp::HookSet hooks("InstantCargo");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(method), LegacyComparableProgressBar_SetWidgetData_Hook);
  return hooks.Commit();
}

bool InstallCargoFormat()
{
  if (!TextLocalizer::CargoFormatFieldsAvailable()) {
    spdlog::warn("[CargoFormat] cargo label field metadata unavailable; native precision retained");
    return false;
  }
  il2cpp::HookSet hooks("CargoFormat");
  IL2CPP_STAGE(hooks, ColourTextLocalizer::Class::Method<void(bool, il2cpp::ArrayObject*)>("SetLocalTextParameters"),
               ColourTextLocalizer_SetLocalTextParameters_Hook);
  return hooks.Commit();
}
} // namespace

// The player can disable and re-enable logging without a single cargo redraw in between.
void ResetCargoDiagnostics()
{
  cargo_log        = {};
  fleet_icon_log   = {};
  cargo_panel_log  = {};
  next_hold_sample = {};
  last_hold.reset();
}

const Feature kCargoFormat{"CargoFormat", &Config::Patches::cargoformathooks, InstallCargoFormat};
const Feature kCargoIndicators{"CargoIndicators", &Config::Patches::instantcargocounterhooks, InstallCargoIndicators};
const Feature kInstantCargo{"InstantCargo", &Config::Patches::instantcargocounterhooks, InstallInstantCargo,
                            TraceSelectedCargo};

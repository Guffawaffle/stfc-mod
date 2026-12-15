// Cargo labels: [ui] format_cargo_values and cargo_significant_decimals control abbreviated totals (1.25M).
// show_cargo_full marks actual capacity. On Windows instant_cargo_counter skips the count-up animation.

#include "config.h"
#include "features/features.h"

#include "game/server.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <string>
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

// The animated label uses a float. Even before abbreviation, that can round a hold one unit short up to full.
bool CargoIsFull(CargoProgressData* cargo)
{
  if (!cargo->IsCurrentCargo())
    return false;
  const double capacity = cargo->MaxValue();
  const double used     = cargo->CurrentValue();
  return std::isfinite(capacity) && capacity > 0 && std::isfinite(used) && used >= capacity;
}

void UpdateCargoMarker(TextLocalizer* label, bool full)
{
  const auto overridden = label->TryTextOverride();
  if (!overridden || overridden.value)
    return;
  // The untyped Target getter also accepts native pointers. Require a managed graphic before reading its text.
  il2cpp::Object* target = label->Get<"Target", ServerManagedReference*>();
  if (!target)
    return;
  // Preserve the localized numbers and colors. A refresh can leave the same rounded string in place.
  constexpr std::string_view marker   = "  FULL";
  const auto*                rendered = target->Get<"text", Il2CppString*>();
  if (!rendered || rendered->length <= 0)
    return;
  // Most updates keep the same state. Convert the managed text only when changing it.
  const bool marked = static_cast<size_t>(rendered->length) >= marker.size()
                      && std::equal(marker.begin(), marker.end(), rendered->chars + rendered->length - marker.size());
  if (marked == full)
    return;
  auto text = il2cpp::ToUtf8(rendered);
  if (text.empty())
    return;
  if (full)
    text += marker;
  else
    text.resize(text.size() - marker.size());
  target->Set<"text">(il2cpp::NewString(text));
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
  auto* cargo = CargoForBar(_this);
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
  if (Config::Get().ui.instant_cargo_counter) {
    CargoSnapScope scope(_this);
    original(_this);
  } else
#endif
    original(_this);
  // The native refresh can rebind a pooled bar. Only decorate the cargo context we saw render.
  auto* bar = owner.Get<LegacyComparableProgressBar>();
  if (bar && CargoForBar(bar) == cargo)
    UpdateCargoMarker(bar->currentValue_X_of_Y(), Config::Get().ui.show_cargo_full && CargoIsFull(cargo));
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

const Feature kCargoFormat{"CargoFormat", &Config::Patches::cargoformathooks, InstallCargoFormat};
const Feature kInstantCargo{"InstantCargo", &Config::Patches::instantcargocounterhooks, InstallInstantCargo};

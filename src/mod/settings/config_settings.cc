// PLAY's configuration controls, adapted to the foundation's nested Config and existing feature/save owners.
// Shared settings catalog; shortcut and custom-file workflows have their own adapters.
#include "config_settings.h"
#include "basic_gameplay_settings.h"
#include "config.h"
#include "config_filters.h"
#include "config_number.h"
#include "confirmation_settings.h"
#include "features/features.h"
#include "features/galaxy.h"
#include "features/navigation_orbit.h"
#include "features/notification_audio.h"
#include "features/notifications.h"
#include "features/streamer_mode.h"
#include "file.h"
#include "folder_picker.h"
#include "frame.h"
#include "game/notifications.h"
#include "hook_activity.h"
#include "image_file_setting.h"
#include "image_path_entry.h"
#include "mod_updates.h"
#include "native_controls.h"
#include "runtime_config.h"
#include "sync_destinations.h"
#include "text_entry.h"
#include "tracker_appearance.h"
#include "wine_compat.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <locale>
#include <memory>
#include <sstream>
#include <string_view>
#include <type_traits>

namespace mod_settings
{
namespace
{
  using Available = std::function<bool()>;
  using Timing    = ApplyTiming;
  std::vector<std::shared_ptr<void>> models;
  std::vector<ConfigNumberControl>   numbers;
  std::shared_ptr<ImageFileSetting>  loading_image_picker;
  bool                               loading_image_poll_registered = false;

  void PollLoadingImagePicker()
  {
    if (loading_image_picker && loading_image_picker->Poll())
      native::RequestPageRefresh();
  }

  template <class T, class... Args> std::shared_ptr<T> Keep(Args&&... args)
  {
    auto value = std::make_shared<T>(std::forward<Args>(args)...);
    models.push_back(value);
    return value;
  }

  const Config& Defaults()
  {
    static const auto defaults = [] {
      toml::table effective;
      return Config::Parse(toml::table{}, effective, false);
    }();
    return *defaults;
  }

  bool Installed(std::string_view name, bool needs_frame = false)
  {
    return std::ranges::any_of(FeatureInstallations(), [name, needs_frame](const FeatureInstallation& feature) {
      return feature.name && name == feature.name && feature.state == InstallState::kInstalled
             && (!needs_frame || feature.frame_ready);
    });
  }
  Available Owner(const char* name, bool needs_frame = false)
  {
    return [name, needs_frame] { return Installed(name, needs_frame); };
  }
  Available Either(Available first, Available second)
  {
    return [first, second] { return first() || second(); };
  }

  template <class T> config_edit::Value Serialized(const T& value)
  {
    if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, std::string>)
      return value;
    else if constexpr (std::is_integral_v<T>)
      return static_cast<int64_t>(value);
    else
      return config_number::ForToml(value);
  }

  template <class T, class Read, class Write, class Serialize>
  ValueDefinition<T> MakeConfigDefinition(const char* section, const char* key, const char* label, T default_value,
                                          Read read, Write write, Available available, Timing timing, const char* help,
                                          const char* unit, Serialize serialize)
  {
    // Lazy initialization avoids reading Config or the game during catalog construction.
    struct Requested {
      std::optional<T> value;
      uint64_t         generation = 0;
    };
    auto       requested = std::make_shared<Requested>();
    const auto current   = [read] {
      if constexpr (std::is_invocable_v<Read, const Config&>)
        return read(Config::Get());
      else
        return read();
    };
    ValueDefinition<T> definition{
        std::string("community_mod.") + section + "." + key, label,
        [current, requested, available, timing] {
          if (!available())
            return ValueReadResult<T>{};
          if (timing == Timing::Restart && !runtime_config::SavingEnabled())
            return ValueReadResult<T>{Availability::Unavailable, {}, 0, UnavailableReason::SavingDisabled};
          const auto value = current();
          if (timing != Timing::Restart)
            return ValueReadResult<T>::Known(value, 1);
          const auto generation = Config::ActivationGeneration();
          if (!requested->value || requested->generation != generation) {
            requested->value      = value;
            requested->generation = generation;
          }
          return ValueReadResult<T>::Known(*requested->value, generation);
        },
        [write, requested, available, timing](T value, uint64_t generation) {
          if (generation != (timing == Timing::Restart ? Config::ActivationGeneration() : 1) || !available()
              || (timing == Timing::Restart && !runtime_config::SavingEnabled()))
            return ApplyResult::Rejected;
          if (timing == Timing::Restart)
            requested->value = std::move(value);
          else if (!write(value))
            return ApplyResult::Rejected;
          return ApplyResult::Applied;
        }};
    definition.metadata      = {section, key, help, unit, timing};
    definition.default_value = std::move(default_value);
    if (timing == Timing::Restart) {
      if constexpr (std::is_invocable_v<Read, const Config&>)
        definition.active_value = [read]() -> std::optional<T> { return read(Config::Startup()); };
      else
        throw std::invalid_argument("restart setting requires a configuration reader");
    }
    runtime_config::RegisterSetting(section, key);
    definition.persist = [section, key, serialize](const T& value) {
      runtime_config::RegisterSetting(section, key);
      runtime_config::SaveSetting(section, key, serialize(value),
                                  std::is_floating_point_v<T> ? std::chrono::milliseconds(250)
                                                              : std::chrono::milliseconds{});
    };
    definition.save_status = [section, key, serialize](const T& value) {
      return runtime_config::GetSaveStatus(section, key, serialize(value));
    };
    return definition;
  }

  template <class T, class Read, class Write>
  ValueDefinition<T> MakeConfigDefinition(const char* section, const char* key, const char* label, T default_value,
                                          Read read, Write write, Available available, Timing timing, const char* help,
                                          const char* unit = "")
  {
    return MakeConfigDefinition<T>(section, key, label, std::move(default_value), read, write, std::move(available),
                                   timing, help, unit, [](const T& value) { return Serialized(value); });
  }

  template <class Access>
  BooleanSetting& Boolean(PageCatalog& catalog, const char* page, const char* section, const char* key,
                          const char* label, Access access, Available available, Timing timing, const char* help,
                          std::function<void()> changed = {}, UnavailableReason unavailable = UnavailableReason::Retry,
                          ParentOffReason parent_off = nullptr)
  {
    auto definition = MakeConfigDefinition<bool>(
        section, key, label, access(Defaults()), [access](const Config& config) { return access(config); },
        [access, changed](bool value) {
          const bool different  = access(Config::Get()) != value;
          access(Config::Get()) = value;
          if (different && changed)
            changed();
          return true;
        },
        available, timing, help);
    definition.parent_off = parent_off;
    if (unavailable != UnavailableReason::Retry) {
      definition.read = [read = std::move(definition.read), unavailable] {
        auto result = read();
        if (!result.known())
          result.reason = unavailable;
        return result;
      };
    }
    auto& setting = *Keep<BooleanSetting>(std::move(definition));
    if (page)
      catalog.AddBoolean(page, setting);
    return setting;
  }

  template <class T> std::string ExactNumberText(T value)
  {
    char text[128];
    // Shortest round-trip text keeps the exact editor lossless without exposing
    // unnecessary binary-decimal expansion. This never rounds a stored value.
    const auto written = std::to_chars(text, text + sizeof(text), value);
    return written.ec == std::errc{} ? std::string(text, written.ptr) : std::string{};
  }

  template <class T> std::string NumberDisplayText(T value)
  {
    if constexpr (std::is_floating_point_v<T>) {
      // PLAY's readout policy: suppress only residue near a nonzero two-decimal
      // value. Meaningful custom precision and tiny values remain visible.
      const auto rounded = static_cast<T>(std::round(static_cast<double>(value) * 100.0) / 100.0);
      if (std::isfinite(rounded) && rounded != 0
          && std::abs(rounded - value)
                 <= 4 * std::numeric_limits<T>::epsilon() * std::max(std::abs(value), std::abs(rounded)))
        value = rounded;
    }
    return ExactNumberText(value);
  }

  template <class T> std::string SettingNumberText(T value, const SettingMetadata& metadata)
  {
    if (value == 0 && !metadata.zero_label.empty())
      return metadata.zero_label;
    auto text = NumberDisplayText(value);
    if (metadata.unit == "%")
      return text + "%";
    if constexpr (std::is_floating_point_v<T>) {
      if (metadata.unit == "multiplier" && value != 0) {
        text += "×";
        const T percent = value * T{100};
        if (std::isfinite(percent))
          text += " (" + NumberDisplayText(percent) + "%)";
      }
    }
    return text;
  }

  template <class T> std::string NumberRangeText(T minimum, T maximum)
  {
    if constexpr (std::is_floating_point_v<T>) {
      // Type limits are validation details, not useful player-facing scale suggestions.
      const bool positive_only = minimum == std::numeric_limits<T>::min();
      if (maximum == std::numeric_limits<T>::max())
        return positive_only ? "Enter a finite value greater than zero."
                             : "Enter a finite value of at least " + NumberDisplayText(minimum) + ".";
      if (positive_only)
        return "Enter a value greater than zero and no more than " + NumberDisplayText(maximum) + ".";
    }
    auto range = "Allowed range: " + NumberDisplayText(minimum) + " to " + NumberDisplayText(maximum) + ".";
    if constexpr (std::is_integral_v<T>)
      range += " Whole numbers only.";
    return range;
  }

  const char* UnavailableSettingText(UnavailableReason reason)
  { return reason == UnavailableReason::SavingDisabled ? "Enable saving for restart-only settings" : "Unavailable"; }

  // The PLAY ExactEntry workflow, reusing the current host's page custody.
  template <class Parse>
  void ExactText(PageCatalog& catalog, const char* page, const std::shared_ptr<ValueSetting<std::string>>& setting,
                 Parse parse)
  {
    auto action           = Keep<ActionSetting>();
    action->identity      = setting->id() + ".exact";
    action->label         = setting->label();
    action->metadata      = &setting->metadata();
    action->reset         = [setting] { setting->Reset(setting->Observe()); };
    action->retry         = [setting] { setting->RetrySave(setting->Observe()); };
    action->prepare_reset = [setting] { return PrepareReset(*setting); };
    action->status        = [setting] { return setting->status_text(); };
    action->save_status   = [setting] { return setting->save_status(); };
    action->default_label = [setting] { return setting->default_value().value_or(""); };
    action->read          = [setting](size_t) {
      const auto observed = setting->Observe();
      auto       text = observed.state.known() ? *observed.state.value : UnavailableSettingText(observed.state.reason);
      if (text.empty())
        text = "(empty)";
      return ActionSetting::Presentation{setting->label(), "Edit", std::move(text), observed.state.known()};
    };
    action->invoke = [setting, parse](size_t) {
      const auto observed = setting->Observe();
      const auto visit    = native::CurrentPageVisit();
      if (!observed.state.known() || !native::IsPageVisitCurrent(visit))
        return;
      const auto initial = *observed.state.value;
      auto       help    = SettingHelpText(setting->metadata(), setting->default_value().value_or(""));
      OpenTextEntry({.title = setting->label(),
                     .value = initial,
                     .help  = std::move(help),
                     .validate =
                         [parse](std::string_view text) {
                           return parse(text) ? std::string{} : std::string("Enter a valid value.");
                         },
                     .commit =
                         [setting, observed, visit, parse, initial](std::string_view text) {
                           const auto value = parse(text);
                           if (!value || !native::IsPageVisitCurrent(visit))
                             return false;
                           const auto result =
                               setting->SetFromUser(text == initial ? *observed.state.value : *value, observed).outcome;
                           return result == Outcome::AppliedVerified || result == Outcome::Unchanged;
                         },
                     .native_dialog = true});
    };
    catalog.AddAction(page, *action);
  }
  template <class T> std::optional<T> ParseExactNumber(std::string_view text, T minimum, T maximum)
  {
    const auto start = text.find_first_not_of(" \t\r\n");
    if (start == text.npos)
      return {};
    text = text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
    T value{};
    if constexpr (std::is_floating_point_v<T>) {
      // Keep compatibility with the supported macOS runtime's missing floating from_chars implementation.
      if (text.front() == '+' || text.find_first_not_of("0123456789.eE+-") != text.npos)
        return {};
      std::istringstream input{std::string(text)};
      input.imbue(std::locale::classic());
      input >> std::noskipws >> value;
      if (!input || input.peek() != std::char_traits<char>::eof() || !std::isfinite(value))
        return {};
      if (value == 0 && text.substr(0, text.find_first_of("eE")).find_first_not_of("-0.") != text.npos)
        return {};
    } else {
      const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
      if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size())
        return {};
    }
    return value >= minimum && value <= maximum ? std::optional<T>(value) : std::nullopt;
  }
  template <class T>
  std::shared_ptr<ActionSetting> ExactNumber(const std::shared_ptr<ValueSetting<T>>& setting, T minimum, T maximum)
  {
    auto action              = Keep<ActionSetting>();
    action->identity         = setting->id() + ".exact";
    action->label            = setting->label();
    action->metadata         = &setting->metadata();
    action->prepare_reset    = [setting] { return PrepareReset(*setting); };
    action->reset            = [setting] { setting->Reset(setting->Observe()); };
    action->retry            = [setting] { setting->RetrySave(setting->Observe()); };
    action->status           = [setting] { return setting->status_text(); };
    action->save_status      = [setting] { return setting->save_status(); };
    const auto default_label = [setting] {
      return setting->default_value() ? SettingNumberText(*setting->default_value(), setting->metadata()) : "";
    };
    action->default_label = default_label;
    action->read          = [setting](size_t) {
      const auto state = setting->Observe().state;
      return ActionSetting::Presentation{setting->label(), "Edit",
                                         state.known() ? SettingNumberText(*state.value, setting->metadata())
                                                       : UnavailableSettingText(state.reason),
                                         state.known()};
    };
    action->make_text_entry = [setting, minimum, maximum, default_label]() -> std::optional<TextEntryRequest> {
      const auto visit    = native::CurrentPageVisit();
      const auto snapshot = setting->Observe();
      if (!snapshot.state.known() || !native::IsPageVisitCurrent(visit))
        return {};
      const auto initial = ExactNumberText(*snapshot.state.value);
      const auto range   = NumberRangeText(minimum, maximum);
      auto       help    = SettingHelpText(setting->metadata(), default_label(), range);
      return TextEntryRequest{
          .title = setting->label(),
          .value = initial,
          .help  = std::move(help),
          .validate =
              [minimum, maximum, range](std::string_view text) {
                return ParseExactNumber<T>(text, minimum, maximum) ? std::string{} : "Enter a valid number. " + range;
              },
          .commit =
              [setting, snapshot, visit, initial, minimum, maximum](std::string_view text) {
                const auto parsed = ParseExactNumber<T>(text, minimum, maximum);
                if (!parsed || !native::IsPageVisitCurrent(visit))
                  return false;
                const auto result =
                    setting->SetFromUser(text == initial ? *snapshot.state.value : *parsed, snapshot).outcome;
                return result == Outcome::AppliedVerified || result == Outcome::Unchanged;
              },
          .native_dialog = true};
    };
    action->invoke = [make = action->make_text_entry](size_t) {
      if (auto request = make())
        OpenTextEntry(std::move(*request));
    };
    return action;
  }

  // Unity sliders expose floats even when the setting's exact editor and TOML value are integers.
  ValueDefinition<float> IntegerSliderDefinition(const ValueDefinition<int>& source)
  {
    const auto whole = [](float value) -> std::optional<int> {
      const auto exact = static_cast<double>(value);
      if (std::trunc(exact) != exact || exact < std::numeric_limits<int>::min()
          || exact > std::numeric_limits<int>::max())
        return std::nullopt;
      return static_cast<int>(exact);
    };
    ValueDefinition<float> slider{
        source.id, source.label,
        [read = source.read] {
          const auto result = read();
          if (result.known())
            return ValueReadResult<float>::Known(static_cast<float>(*result.value), result.generation);
          return ValueReadResult<float>{result.availability, {}, 0, result.reason};
        },
        [write = source.write, whole](float value, uint64_t generation) {
          const auto exact = whole(value);
          return exact ? write(*exact, generation) : ApplyResult::Rejected;
        }};
    slider.metadata   = source.metadata;
    slider.parent_off = source.parent_off;
    if (source.default_value)
      slider.default_value = static_cast<float>(*source.default_value);
    if (source.persist)
      slider.persist = [persist = source.persist, whole](float value) {
        if (const auto exact = whole(value))
          persist(*exact);
      };
    if (source.save_status)
      slider.save_status = [status = source.save_status, whole](float value) {
        const auto exact = whole(value);
        return exact ? status(*exact) : SaveStatus{};
      };
    if (source.active_value)
      slider.active_value = [read = source.active_value]() -> std::optional<float> {
        if (const auto value = read())
          return static_cast<float>(*value);
        return std::nullopt;
      };
    return slider;
  }

  template <class T, class Access>
  ValueSetting<T>& Number(PageCatalog& catalog, const char* page, const char* section, const char* key,
                          const char* label, Access access, Available available, Timing timing, const char* help,
                          const char* unit, T minimum, T maximum, float slider_maximum = 0, float step = 1,
                          std::function<bool(T)> apply = {}, Available slider_enabled = {}, const char* zero_label = "",
                          std::optional<float> slider_floor = std::nullopt, ParentOffReason parent_off = nullptr)
  {
    auto definition = MakeConfigDefinition<T>(
        section, key, label, access(Defaults()), [access](const Config& config) { return access(config); },
        [access, minimum, maximum, apply](T value) {
          if (value < minimum || value > maximum)
            return false;
          if constexpr (std::is_floating_point_v<T>)
            if (!std::isfinite(value))
              return false;
          if (apply)
            return apply(value);
          access(Config::Get()) = value;
          return true;
        },
        available, timing, help, unit);
    definition.metadata.zero_label = zero_label;
    definition.parent_off          = parent_off;
    if constexpr (std::is_floating_point_v<T>) {
      const auto read = definition.read;
      definition.read = [read] {
        auto value = read();
        if (value.known() && !std::isfinite(*value.value))
          return ValueReadResult<T>{Availability::Unavailable, {}, 0, UnavailableReason::InvalidValue};
        return value;
      };
    }
    const auto write = definition.write;
    definition.write = [write, minimum, maximum](T value, uint64_t generation) {
      if (value < minimum || value > maximum)
        return ApplyResult::Rejected;
      if constexpr (std::is_floating_point_v<T>)
        if (!std::isfinite(value))
          return ApplyResult::Rejected;
      return write(value, generation);
    };
    auto canonical = Keep<ValueSetting<T>>(definition);
    if (!page)
      return *canonical; // The appearance preview owns the editor for this value.
    numbers.push_back({page, canonical.get(), double(minimum), double(maximum)});
    auto editor = ExactNumber(canonical, minimum, maximum);
    // Positive-only convenience sliders start at a usable step; the exact editor retains its own range.
    const float slider_minimum = slider_floor.value_or(minimum > 0 && minimum < step ? step : minimum);
    if ((std::is_same_v<T, int> && !slider_floor) || slider_maximum <= slider_minimum) {
      catalog.AddAction(page, *editor);
      return *canonical;
    }
    auto range = "Slider: " + NumberDisplayText(slider_minimum) + "–" + NumberDisplayText(slider_maximum);
    if (definition.metadata.unit == "%")
      range += "%";
    if (static_cast<double>(minimum) != slider_minimum || static_cast<double>(maximum) != slider_maximum) {
      if (maximum == std::numeric_limits<T>::max())
        range += " · Edit supports a wider range";
      else
        range += " · Edit: " + NumberDisplayText(minimum) + "–" + NumberDisplayText(maximum);
    }
    if (slider_minimum == 0.0f && !definition.metadata.zero_label.empty())
      range += " · 0 = " + definition.metadata.zero_label;
    definition.label += "\n<size=75%>" + range + "</size>";
    auto slider_definition = [&] {
      if constexpr (std::is_same_v<T, int>)
        return IntegerSliderDefinition(definition);
      else
        return std::move(definition);
    }();
    auto slider = Keep<SliderSetting>(std::move(slider_definition), slider_minimum, slider_maximum, step,
                                      slider_enabled ? slider_enabled : available, SliderLabel::Value,
                                      std::is_integral_v<T> ? 0 : 2);
    slider->exact_editor = editor.get();
    catalog.AddSlider(page, *slider);
    return *canonical;
  }

  template <class Read, class Write>
  ChoiceSetting& Choice(PageCatalog& catalog, const char* page, const char* section, const char* key, const char* label,
                        int default_value, Read read, Write write, Available available, Timing timing, const char* help,
                        std::vector<std::string> labels, std::vector<std::string> values,
                        ParentOffReason parent_off = nullptr)
  {
    auto definition = MakeConfigDefinition<int>(
        section, key, label, default_value, read,
        [write, count = values.size()](int value) { return value >= 0 && size_t(value) < count && write(value); },
        available, timing, help, "", [values](int value) -> config_edit::Value { return values.at(value); });
    definition.parent_off = parent_off;
    auto& setting         = *Keep<ChoiceSetting>(std::move(definition), std::move(labels));
    if (page)
      catalog.AddChoice(page, setting);
    return setting;
  }

  // The preview reuses the live controls and their save adapters. SetFromUser also persists unchanged
  // values for explicit retries, so skip every field the player left alone.
  template <class T> struct AppearanceField {
    ValueSetting<T>& setting;
    ValueSnapshot<T> before = setting.Observe();

    bool Current() const
    { return setting.IsCurrent(before); }
    T Value() const
    { return *before.state.value; }
    bool Apply(T value) const
    { return Value() == value || setting.SetFromUser(value, before).outcome == Outcome::AppliedVerified; }
  };

  // The editor-only preferences share one Defaults & Help row. Surface failed saves on any of them
  // without retrying (and potentially overwriting) unrelated values.
  bool NeedsAppearanceRetry(SaveState state)
  {
    return state == SaveState::Conflict || state == SaveState::Failed || state == SaveState::Unavailable
           || state == SaveState::SessionOnly;
  }

  void BindAppearanceDefaults(ActionSetting& action, ChoiceSetting& labels, ChoiceSetting& pips, ChoiceSetting& strip,
                              BooleanSetting& rounded, ChoiceSetting& daily_progress, ChoiceSetting& at_progress,
                              ValueSetting<int>& rows, ChoiceSetting& position, BooleanSetting& filled)
  {
    auto& tags           = labels.state();
    auto& widths         = pips.state();
    auto& line           = strip.state();
    auto& daily          = daily_progress.state();
    auto& at             = at_progress.state();
    auto& next           = position.state();
    action.prepare_reset = [&] {
      // Explicit resets must also persist defaults previously applied only for this session.
      const auto types = PrepareReset(tags), bars = PrepareReset(widths);
      const auto timer = PrepareReset(line), corners = PrepareReset(rounded);
      const auto goals = PrepareReset(daily), tasks = PrepareReset(at);
      const auto limit = PrepareReset(rows), placement = PrepareReset(next), rail = PrepareReset(filled);
      return PreparedSettingAction{[=] {
                                     return types.current() && bars.current() && timer.current() && corners.current()
                                            && goals.current() && tasks.current() && limit.current()
                                            && placement.current() && rail.current();
                                   },
                                   [=] {
                                     return types.apply() && bars.apply() && timer.apply() && corners.apply()
                                            && goals.apply() && tasks.apply() && limit.apply() && placement.apply()
                                            && rail.apply();
                                   }};
    };
    action.reset = [prepare = action.prepare_reset] {
      auto plan = prepare();
      if (plan.current())
        plan.apply();
    };
    action.retry = [&] {
      const auto retry = [](auto& setting) {
        if (NeedsAppearanceRetry(setting.save_status().state))
          setting.RetrySave(setting.Observe());
      };
      retry(tags);
      retry(widths);
      retry(line);
      retry(rounded);
      retry(daily);
      retry(at);
      retry(rows);
      retry(next);
      retry(filled);
    };
    action.save_status = [&] {
      SaveStatus result;
      for (const auto status :
           {tags.save_status(), widths.save_status(), line.save_status(), rounded.save_status(), daily.save_status(),
            at.save_status(), rows.save_status(), next.save_status(), filled.save_status()}) {
        if (NeedsAppearanceRetry(status.state))
          return status;
        if (status.state == SaveState::Pending || result.state == SaveState::None)
          result = status;
      }
      return result;
    };
    action.status        = [read = action.save_status] { return std::string(SaveStatusText(read())); };
    action.default_label = [&] {
      return labels.SelectionLabel(*tags.default_value()) + ", " + pips.SelectionLabel(*widths.default_value())
             + " pips, " + strip.SelectionLabel(*line.default_value())
             + (*rounded.default_value() ? ", rounded corners" : ", square corners") + ", progress "
             + daily_progress.SelectionLabel(*daily.default_value()) + ", pages "
             + SettingNumberText(*rows.default_value(), rows.metadata()) + ", Next "
             + position.SelectionLabel(*next.default_value())
             + (*filled.default_value() ? ", Filled rail" : ", Thin rail");
    };
  }

  void BindTrackerAppearance(ActionSetting& action, ChoiceSetting& style, ChoiceSetting& skin, ChoiceSetting& labels,
                             ValueSetting<int>& opacity, BooleanSetting& border, BooleanSetting& artwork,
                             ChoiceSetting& strip, BooleanSetting& rounded, ChoiceSetting& pips,
                             ChoiceSetting& daily_progress, ChoiceSetting& at_progress, ValueSetting<int>& rows,
                             ChoiceSetting& position, BooleanSetting& filled)
  {
    BindAppearanceDefaults(action, labels, pips, strip, rounded, daily_progress, at_progress, rows, position, filled);
    action.make_text_entry = [&]() -> std::optional<TextEntryRequest> {
      if (!NativePreviewAvailable())
        return {};
      const auto                  visit      = native::CurrentPageVisit();
      const auto                  generation = Config::ActivationGeneration();
      const AppearanceField<int>  layout{style.state()}, palette{skin.state()}, tags{labels.state()}, alpha{opacity};
      const AppearanceField<int>  timer{strip.state()}, widths{pips.state()};
      const AppearanceField<int>  daily{daily_progress.state()}, at{at_progress.state()};
      const AppearanceField<bool> frame{border}, art{artwork}, corners{rounded}, rail{filled};
      const AppearanceField<int>  limit{rows}, next{position.state()};
      const auto                  current = [=] {
        return native::IsPageVisitCurrent(visit) && generation == Config::ActivationGeneration() && layout.Current()
               && palette.Current() && tags.Current() && alpha.Current() && frame.Current() && art.Current()
               && timer.Current() && corners.Current() && widths.Current() && daily.Current() && at.Current()
               && limit.Current() && next.Current() && rail.Current();
      };
      if (!current())
        return {};
      auto draft = std::make_shared<TrackerAppearance>(
          static_cast<EventTrackerStyle>(layout.Value()), static_cast<EventTrackerSkin>(palette.Value()),
          static_cast<EventTrackerLabels>(tags.Value()), alpha.Value(), frame.Value(), art.Value(),
          static_cast<EventTrackerStrip>(timer.Value()), corners.Value(), static_cast<EventTrackerPips>(widths.Value()),
          static_cast<EventTrackerTaskProgress>(daily.Value()), static_cast<EventTrackerTaskProgress>(at.Value()),
          limit.Value(), static_cast<EventTrackerNext>(next.Value()), rail.Value());
      auto open = std::make_shared<bool>(true);
      return TextEntryRequest{
          .title = action.label,
          .commit =
              [=, &style, &skin, &labels, &strip, &pips, &daily_progress, &at_progress, &position](std::string_view) {
                if (!*open || !current() || size_t(draft->style) >= style.labels().size()
                    || size_t(draft->skin) >= skin.labels().size() || size_t(draft->labels) >= labels.labels().size()
                    || size_t(draft->strip) >= strip.labels().size() || size_t(draft->pips) >= pips.labels().size()
                    || size_t(draft->daily_progress) >= daily_progress.labels().size()
                    || size_t(draft->at_progress) >= at_progress.labels().size() || draft->opacity < 0
                    || draft->opacity > 100 || draft->rows < 0 || draft->rows > Config::Ui::kMaxEventTrackerRows
                    || size_t(draft->next_position) >= position.labels().size())
                  return false;
                *open = false;
                return layout.Apply(int(draft->style)) && palette.Apply(int(draft->skin))
                       && tags.Apply(int(draft->labels)) && alpha.Apply(draft->opacity) && frame.Apply(draft->border)
                       && art.Apply(draft->artwork) && timer.Apply(int(draft->strip)) && corners.Apply(draft->rounded)
                       && widths.Apply(int(draft->pips)) && daily.Apply(int(draft->daily_progress))
                       && at.Apply(int(draft->at_progress)) && limit.Apply(draft->rows)
                       && next.Apply(int(draft->next_position)) && rail.Apply(draft->phd_filled);
              },
          .cancel         = [open] { *open = false; },
          .native_dialog  = true,
          .apply_on_enter = false,
          .tracker        = draft};
    };
    action.invoke = [make = action.make_text_entry](size_t) {
      if (auto request = make())
        OpenTextEntry(std::move(*request));
    };
  }

  using LocalExport = Config::Sync::Local;
  constexpr auto sync_page = "community_mod.sync";

  bool ExportReady()
  { return Installed("Sync", true) && Config::Sync::Get()->local_folder_valid; }

  bool BattleExportReady()
  { return ExportReady() && Config::Sync::Get()->local_limit_valid; }

  // The native dialogs are asynchronous. Only the game thread observes or edits settings.
  struct ExportFolderSelection {
    std::shared_ptr<ValueSetting<std::string>> folder;
    std::future<std::string>                   pending;
    ValueSnapshot<std::string>                 observed;
    native::PageVisitToken                     visit      = 0;
    uint64_t                                   generation = 0;
    bool                                       registered = false;
    std::string                                error;

    void Cancel()
    {
      observed = {};
      error.clear();
    }

    void Choose()
    {
      if (pending.valid())
        return;
      observed = folder->Observe();
      if (!observed.state.known())
        return;
      visit      = native::CurrentPageVisit();
      generation = Config::ActivationGeneration();
      error.clear();
      try {
        if (!registered && FrameDeliveryAvailable())
          registered = RegisterFrameCallback(PollExportFolder, "ExportFolderPicker");
        if (!registered || !FrameDeliveryAvailable()) {
          error = "Picker unavailable. Edit local_export.folder in TOML.";
          return;
        }
        pending = OpenExportFolderPicker();
      } catch (...) {
        error = "Could not open the folder picker";
      }
    }

    static void PollExportFolder();
  };
  std::shared_ptr<ExportFolderSelection> export_picker;

  void ExportFolderSelection::PollExportFolder()
  {
    auto& picker = *export_picker;
    if (!picker.pending.valid() || picker.pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
      return;
    try {
      const auto path = picker.pending.get();
      if (!path.empty() && picker.observed.state.known() && native::IsPageVisitCurrent(picker.visit)) {
        if (picker.generation != Config::ActivationGeneration() || !File::FromUtf8(path).is_absolute())
          picker.error = "Choose the folder again";
        else {
          const auto result = picker.folder->SetFromUser(path, picker.observed).outcome;
          if (result != Outcome::AppliedVerified && result != Outcome::Unchanged)
            picker.error = "Setting changed. Choose the folder again.";
        }
      }
    } catch (...) {
      picker.error = "Could not select the folder";
    }
    native::RequestPageRefresh();
  }

  void RegisterLocalExport(PageCatalog& catalog)
  {
    auto web      = Keep<ActionSetting>();
    web->identity = "community_mod.sync.web";
    web->label    = "Sync Config";
    web->read     = [](size_t) {
      const auto status = sync_settings::Current();
      const bool live   = Installed("Sync", true) && NativePreviewAvailable();
      return ActionSetting::Presentation{"Sync Config", "Configure",
                                         !Installed("Sync", true)           ? "Check syncpatches and restart"
                                         : !live                            ? "Game dialog unavailable"
                                         : !runtime_config::SavingEnabled() ? "Turn on Save changes to TOML"
                                                                            : status.text,
                                         live && runtime_config::SavingEnabled() && status.can_edit};
    };
    web->make_text_entry = []() -> std::optional<TextEntryRequest> {
      if (!Installed("Sync", true) || !NativePreviewAvailable() || !runtime_config::SavingEnabled())
        return {};
      auto draft = sync_settings::Open();
      if (!draft)
        return {};
      return TextEntryRequest{
          .title          = "Sync Config",
          .commit         = [draft](std::string_view) { return draft->reviewed && sync_settings::Apply(*draft); },
          .native_dialog  = true,
          .apply_on_enter = false,
          .sync           = draft};
    };
    web->invoke = [make = web->make_text_entry](size_t) {
      if (auto entry = make())
        OpenTextEntry(std::move(*entry));
    };
    catalog.AddAction(sync_page, *web);
    catalog.SetSummary(sync_page, [] {
      if (!Installed("Sync", true))
        return "Unavailable";
      const auto sync  = Config::Sync::Get();
      const bool local = sync->local.account || sync->local.battlelogs;
      const bool web_on = std::ranges::any_of(
          sync->targets, [](const auto& entry) { return sync_settings::SelectedCount(entry.second) > 0; });
      if (local)
        return web_on ? "Local and web" : "Local export on";
      return web_on ? "Web sync on" : "Off";
    });
    auto info      = Keep<ActionSetting>();
    info->identity = "community_mod.sync.info";
    info->label    = "Local export";
    info->read     = [](size_t) {
      const auto  sync   = Config::Sync::Get();
      const char* detail = !Installed("Sync", true)    ? "Check [patches] syncpatches = true and restart"
                           : !sync->local_folder_valid ? "Fix [local_export] folder in TOML"
                           : !sync->local_limit_valid  ? "Fix battle_limit in TOML (1–10000)"
                                                       : "Private files for a local reader";
      return ActionSetting::Presentation{"Local export", "Details", detail};
    };
    info->invoke = [](size_t) {
      const auto sync = Config::Sync::Get();
      std::error_code ec;
      const auto      file = std::filesystem::absolute(File::Path(File::Config()), ec);
      const auto      path = sync->local_folder_valid && !ec
                                 ? sync->local.Directory(file.parent_path()).lexically_normal().u8string()
                                 : std::u8string{};
      OpenTextEntry({.title = "Local export",
                     .value = std::string(reinterpret_cast<const char*>(path.data()), path.size()),
                     .help =
                         "In your reader, select the profile and account subfolder here after login. Files can "
                         "contain inventory and player names. No web sync token is needed.\n\n"
                         "Unavailable? Find Settings file in Advanced & Configuration. Check syncpatches = true "
                         "under [patches] and restart. Check folder permissions and battle_limit under [local_export].",
                     .commit      = [](std::string_view) { return true; },
                     .read_only   = true,
                     .apply_label = "Close"});
    };
    catalog.AddAction(sync_page, *info);

    auto picker = export_picker = Keep<ExportFolderSelection>();
    picker->folder              = Keep<ValueSetting<std::string>>(MakeConfigDefinition<std::string>(
        "local_export", "folder", "Export folder", "",
        [] {
          const auto text = Config::Sync::Get()->local.folder.u8string();
          return std::string(reinterpret_cast<const char*>(text.data()), text.size());
        },
        [](const std::string& path) {
          auto local   = Config::Sync::Get()->local;
          local.folder = File::FromUtf8(path);
          return Config::SetLocalExport(std::move(local));
        },
        ExportReady, Timing::Live,
        "Choose a private folder. The default is exports beside the active settings file. Old files stay in place."));
    auto folder                 = picker->folder;
    auto choose                 = Keep<ActionSetting>();
    choose->identity            = folder->id() + ".exact";
    choose->label               = folder->label();
    choose->metadata            = &folder->metadata();
    choose->default_label       = [] { return "exports beside the settings file"; };
    choose->status              = [folder] { return folder->status_text(); };
    choose->save_status         = [folder] { return folder->save_status(); };
    choose->retry               = [folder] { folder->RetrySave(folder->Observe()); };
    choose->reset               = [picker, folder] {
      picker->Cancel();
      folder->Reset(folder->Observe());
    };
    choose->prepare_reset = [picker, folder] {
      auto plan  = PrepareReset(*folder);
      plan.apply = [picker, apply = plan.apply] {
        picker->Cancel();
        return apply();
      };
      return plan;
    };
    choose->read = [picker, folder](size_t) {
      const auto state = folder->Observe().state;
      auto       value = !state.known()         ? std::string("Unavailable")
                         : state.value->empty() ? std::string("Default · exports")
                                                : *state.value;
      if (picker->pending.valid())
        value = "Choosing a folder...";
      else if (!picker->error.empty())
        value = picker->error;
      return ActionSetting::Presentation{folder->label(), "Choose folder", value,
                                         state.known() && !picker->pending.valid()};
    };
    choose->invoke = [picker](size_t) { picker->Choose(); };
    catalog.AddAction(sync_page, *choose);
    auto reset      = Keep<ActionSetting>();
    reset->identity = "community_mod.sync.default_folder";
    reset->label    = "Default export folder";
    reset->read     = [folder, picker](size_t) {
      const auto state = folder->Observe().state;
      return ActionSetting::Presentation{"Default export folder", "Use default", "exports beside the settings file",
                                         state.known() && (!state.value->empty() || picker->pending.valid())};
    };
    reset->invoke = [choose](size_t) { choose->reset(); };
    catalog.AddAction(sync_page, *reset);

    const auto toggle = [&](const char* key, const char* label, bool LocalExport::* field, Available ready,
                            const char* help) {
      auto definition = MakeConfigDefinition<bool>(
          "local_export", key, label, LocalExport{}.*field, [field] { return Config::Sync::Get()->local.*field; },
          [field](bool on) {
            auto local   = Config::Sync::Get()->local;
            local.*field = on;
            return Config::SetLocalExport(std::move(local));
          },
          ready, Timing::Live, help);
      catalog.AddBoolean(sync_page, *Keep<BooleanSetting>(std::move(definition)));
    };
    toggle("account", "Export account progress", &LocalExport::account, ExportReady,
           "Update account.json as the game reports changes after login. Includes inventory and progress.");
    toggle("battlelogs", "Save battle journals", &LocalExport::battlelogs, BattleExportReady,
           "Download recent and new battle journals into battles. Journals can identify other players. "
           "Older files above the limit are deleted while this is on.");
    // Keep the preference editable during a page reset. The writer requires both opt-ins.
    toggle("chests", "Include observed chests", &LocalExport::chests, BattleExportReady,
           "Only applies while Save battle journals is on. Matching rewards can arrive later.");
    auto limit = Keep<ValueSetting<int>>(MakeConfigDefinition<int>(
        "local_export", "battle_limit", "Battle journals per account", LocalExport{}.battle_limit,
        [] { return Config::Sync::Get()->local.battle_limit; },
        [](int count) {
          auto local         = Config::Sync::Get()->local;
          local.battle_limit = count;
          return Config::SetLocalExport(std::move(local));
        },
        BattleExportReady, Timing::Live,
        "Back up journals before lowering this limit. Battle export deletes older files above the limit."));
    numbers.push_back({sync_page, limit.get(), 1, 10000});
    catalog.AddAction(sync_page, *ExactNumber(limit, 1, 10000));
  }
} // namespace

void RegisterConfigSettings(PageCatalog& catalog)
{
  if (!models.empty())
    return;
  constexpr auto root = "community_mod.settings";
  // Root categories follow registration order. Pin Updates first and keep support pages after the A-Z list.
  for (const auto& [id, label] :
       std::initializer_list<std::pair<const char*, const char*>>{{"updates", "Updates"},
                                                                  {"camera", "Camera"},
                                                                  {"chat", "Chat"},
                                                                  {"claims", "Claims & Confirmations"},
                                                                  {"controls", "Controls"},
                                                                  {"labels", "Fleet Labels"},
                                                                  {"galaxy", "Galaxy Labels"},
                                                                  {"hud", "HUD Buttons"},
                                                                  {"interface", "Interface & Scale"},
                                                                  {"loading", "Loading Screens"},
                                                                  {"travel", "Map & Travel"},
                                                                  {"notifications", "Notifications"},
                                                                  {"officers", "Officers & Ships"},
                                                                  {"previews", "Previews & Cargo"},
                                                                  {"search", "Search & Filters"},
                                                                  {"shortcuts", "Shortcuts"},
                                                                  {"streamer", "Streamer Mode"},
                                                                  {"sync", "Sync"},
                                                                  {"advanced", "Advanced & Configuration"},
                                                                  {"diagnostics", "Diagnostics"}})
    catalog.AddPage(std::string("community_mod.") + id, label, root);
  catalog.AddPage("community_mod.notifications.hidden", "Hidden Banners", "community_mod.notifications");
#if _WIN32
  constexpr auto desktop_page = "community_mod.notifications.windows";
  catalog.AddPage(desktop_page, "Windows Notifications", "community_mod.notifications");
#elif __APPLE__
  constexpr auto desktop_page = "community_mod.notifications.macos";
  catalog.AddPage(desktop_page, "macOS Notifications", "community_mod.notifications");
#else
  constexpr auto desktop_page = "";
#endif
  catalog.AddPage("community_mod.audio", "Audio Alerts", "community_mod.notifications");

  Boolean(
      catalog, root, "control", "save_settings", "Save changes to TOML",
      [](auto& value) -> auto& { return value.control.save_settings; }, [] { return true; }, Timing::Live,
      "Save new setting and shortcut changes to the settings file. Turn off for temporary changes that last until "
      "the game closes. Manual TOML edits still load and replace temporary values for the keys you edit; unrelated "
      "edits keep other temporary values. This switch always saves itself. Turning saving back on affects future "
      "edits only; it does not save previous temporary changes. Restart-only settings require saving.");

  const auto hotkeys = Owner("Hotkeys"), zoom = Owner("Zoom"), pan = Owner("Pan"), scale = Owner("UiScale");
  const auto ship_icon_scale  = Owner("ShipIconScale", /*needs_frame=*/true);
  const auto ship_label_scale = Owner("ShipLabelScale", /*needs_frame=*/true);
  const auto controls = Either(hotkeys, Either(zoom, pan)), extended = Either(hotkeys, zoom);
  const auto protections =
      Either(Owner("ActionQueueRecovery"), Either(Owner("ThinQueueProtection"), Owner("QueueAddressGuard")));
  const auto      queue = Either(hotkeys, Either(protections, Owner("QueueSwitch")));
  const auto      misc = Owner("ShopLimits"), toast = Owner("Toasts");
  const Available incoming = [toast] { return toast() && IncomingPlayerAttackAvailable(); };
#if _WIN32
  const auto donation = Owner("DonationLimit");
#else
  const auto donation = misc;
#endif
  constexpr float positive = std::numeric_limits<float>::min(), largest = std::numeric_limits<float>::max();
  constexpr int   integer = std::numeric_limits<int>::max();

#define ACCESS(group, key) [](auto& value) -> auto& { return value.group.key; }
#define BOOL(page, group, key, label, owner, timing, help)                                                             \
  Boolean(catalog, "community_mod." page, #group, #key, label, ACCESS(group, key), owner, Timing::timing, help)
#define FLOAT(page, group, key, label, owner, timing, help, unit, low, high, slider, step)                             \
  Number<float>(catalog, "community_mod." page, #group, #key, label, ACCESS(group, key), owner, Timing::timing, help,  \
                unit, low, high, slider, step)
#define INT(page, group, key, label, owner, timing, help, unit, low, high)                                             \
  Number<int>(catalog, "community_mod." page, #group, #key, label, ACCESS(group, key), owner, Timing::timing, help,    \
              unit, low, high)

  Boolean(catalog, "community_mod.controls", "control", "hotkeys_enabled", "Enable mod shortcuts",
          ACCESS(control, hotkeys_enabled), controls, Timing::Live, "Use configured mod keyboard and mouse shortcuts.",
          unity::Key::ClearNavigationMouse);
  BOOL("controls", control, hotkeys_extended, "Extended shortcut actions", extended, Restart,
       "Change extended action availability after restart.");
  BOOL("controls", control, use_scopely_hotkeys, "Use native game shortcuts", controls, Restart,
       "Use the game's shortcuts instead of mod bindings.");
#if __APPLE__
  const Available mac_navigation = [owner = Owner("MacNavigationMouse")] {
    return owner() && MacNavigationMouseAvailable();
  };
  Boolean(catalog, "community_mod.controls", "control", "macos_navigation_mouse", "Mac horizontal swipe shortcuts",
          ACCESS(control, macos_navigation_mouse), mac_navigation, Timing::Live,
          "Map app-local horizontal Back/Forward swipes to configured MOUSE3/MOUSE4 actions. Requires mod shortcuts; "
          "this does not add physical side-button support.",
          unity::Key::ClearNavigationMouse);
#endif
  Boolean(catalog, "community_mod.controls", "control", "queue_enabled", "Enable action queue",
          ACCESS(control, queue_enabled), queue, Timing::Live, "Allow queued actions.", ResetQueueRecoveryTracking);
  Boolean(catalog, "community_mod.controls", "control", "kirshara_fixes", "Kirshara queue protections",
          ACCESS(control, kirshara_fixes), protections, Timing::Live,
          "Protect queued actions when targets or addresses change.", ResetQueueRecoveryTracking);
  BOOL("controls", control, primary_requires_visible_target, "Require visible primary target", hotkeys, Live,
       "Require a visible target for the primary action shortcut.");
  BOOL("controls", control, primary_protects_queue, "Protect queue from primary action", hotkeys, Live,
       "Block primary-action shortcuts while the selected ship has queued targets. Queueing and clearing still work.");
  BOOL("controls", control, repair_speedups, "Repair shortcut uses speedups", hotkeys, Live,
       "Automatically finish the selected ship’s repair when under five minutes and Free, even if started by mouse. "
       "Press Repair to open speedups, again for Smart Speed-Up and again for OK if Details appears. Skipping "
       "Details lets Smart Speed-Up spend tokens immediately.");
  Number<int>(
      catalog, "community_mod.controls", "control", "select_timer", "Ship locate double-press window",
      ACCESS(control, select_timer), hotkeys, Timing::Live,
      "Select a ship immediately. Press the same selected ship again before this window expires to locate it. "
      "Zero disables repeated-press locate. Larger values allow slower presses but may recenter ordinary repeats.",
      "ms", 0, integer, 1500, 50, {}, {}, "", 100);
  BOOL("controls", ui, arrow_keys_to_select_ship, "Arrow keys select ships", hotkeys, Live,
       "Use configured left and right controls to select ships.");
  BOOL("controls", ui, disable_move_keys, "Disable keyboard movement", pan, Live,
       "Disable configured movement shortcuts.");
  BOOL("controls", ui, disable_escape_exit, "Block Escape exit prompt", hotkeys, Live,
       "Block the exit prompt except for an enabled double-tap.");
  INT("controls", ui, disable_escape_exit_timer, "Escape exit double-press window", hotkeys, Live,
      "With Block Escape exit prompt on, two distinct Escape presses up to this many milliseconds apart may open "
      "the exit prompt. Zero keeps Escape exit blocked. Larger values allow slower presses.",
      "ms", 0, integer);

  FLOAT("camera", graphics, keyboard_zoom_speed, "Keyboard zoom speed", zoom, Live,
        "Controls the Q/E camera zoom speed while holding a key.", "distance/s", 0, largest, 1000, 25);
  FLOAT("camera", graphics, zoom, "System zoom-out distance", zoom, Live, "Maximum system-camera distance.", "distance",
        positive, largest, 10000, 250);
  FLOAT("camera", graphics, haven_zoom, "Haven zoom-out distance", Owner("HavenZoom"), Live,
        "Zero uses the native Haven limit.", "distance", 0, largest, 6000, 250);
  FLOAT("camera", graphics, interior_zoom_scale, "Station interior zoom-out", Owner("InteriorZoom"), Live,
        "Extend the station interior's zoom-out limit. 1.0× (100%) uses the native limit; 2.0× (200%) doubles it.",
        "multiplier", 1, 4, 4, .1f);
  BOOL("camera", graphics, station_camera_orbit, "Station interior orbit", Owner("InteriorZoom"), Live,
       "Uses the Haven orbit shortcuts. By default, hold middle-mouse and drag to orbit; Alt + middle-mouse resets.");
  FLOAT("camera", graphics, default_system_zoom, "Default system zoom", zoom, Live,
        "Zero keeps the game's system-entry zoom; otherwise used on entry and reset.", "distance", 0, largest, 6000,
        50);
  FLOAT("camera", graphics, system_pan_speed, "System pan speed", pan, Live,
        "Mouse/touch and keyboard panning in System view. One is normal speed.", "multiplier", .1f, 10, 3, .1f);
  FLOAT("camera", graphics, galaxy_pan_speed, "Galaxy pan speed", pan, Live,
        "Mouse/touch and keyboard panning in Galaxy view. One is normal speed.", "multiplier", .1f, 10, 3, .1f);
  FLOAT("camera", graphics, system_pan_glide, "System pan glide", pan, Live,
        "How much movement carries over after you release a drag or movement key in System View. Zero stops "
        "immediately and 0.99 gives a long glide.",
        "ratio", 0, .99f, .99f, .01f);
  FLOAT("camera", graphics, galaxy_pan_glide, "Galaxy pan glide", pan, Live,
        "How much movement carries over after you release a drag or movement key in Galaxy View. Zero stops "
        "immediately and 0.99 gives a long glide.",
        "ratio", 0, .99f, .99f, .01f);
  BOOL("camera", graphics, use_presets_as_default, "Use last preset as default zoom", zoom, Live,
       "Selecting a preset updates the session's default zoom.");
  FLOAT("camera", graphics, system_zoom_preset_1, "Zoom preset 1", zoom, Live, "Distance for zoom preset 1.",
        "distance", 0, largest, 6000, 50);
  FLOAT("camera", graphics, system_zoom_preset_2, "Zoom preset 2", zoom, Live, "Distance for zoom preset 2.",
        "distance", 0, largest, 6000, 50);
  FLOAT("camera", graphics, system_zoom_preset_3, "Zoom preset 3", zoom, Live, "Distance for zoom preset 3.",
        "distance", 0, largest, 6000, 50);
  FLOAT("camera", graphics, system_zoom_preset_4, "Zoom preset 4", zoom, Live, "Distance for zoom preset 4.",
        "distance", 0, largest, 6000, 50);
  FLOAT("camera", graphics, system_zoom_preset_5, "Zoom preset 5", zoom, Live, "Distance for zoom preset 5.",
        "distance", 0, largest, 6000, 50);
  BOOL("camera", graphics, hide_haven_water, "Hide Haven water", Owner("HavenZoom"), Live,
       "Hide water while in Haven.");
  const Available system_orbit = [] {
    return navigation_orbit::Available()
           && std::ranges::any_of(FeatureInstallations(), [](const FeatureInstallation& feature) {
                return feature.name && std::string_view(feature.name) == "NavigationOrbit"
                       && feature.state == InstallState::kInstalled && feature.frame_ready;
              });
  };
  BOOL("camera", graphics, system_camera_orbit, "System camera rotation", system_orbit, Live,
       "Rotate systems with middle-mouse drag; Alt + middle-mouse resets. Requires mod shortcuts.");

  const Available player_id_privacy = [] {
    return streamer_mode::GeneralAccountIdsAvailable() || streamer_mode::StandaloneIdAvailable();
  };
  const Available my_name_privacy = [] {
    return streamer_mode::SelfProfileAvailable() || streamer_mode::ChatNamesAvailable();
  };
  const Available my_alliance_privacy = [] {
    return streamer_mode::SelfProfileAvailable() || streamer_mode::ChatAlliancesAvailable();
  };
  const auto      location_privacy = Owner("StreamerSystem", true);
  const Available bookmark_privacy = [] {
    return Installed("StreamerBookmarks", true) && Installed("StreamerChatPrivacy", true);
  };
  const Available streamer = [player_id_privacy, my_name_privacy, my_alliance_privacy, location_privacy,
                              bookmark_privacy] {
    return location_privacy() || bookmark_privacy() || player_id_privacy() || my_name_privacy() || my_alliance_privacy()
           || streamer_mode::CompactPlayerShipLabelsAvailable() || Installed("Chat", true);
  };
  catalog.SetSummary("community_mod.streamer", [] {
    const auto& ui = Config::Get().ui;
    if (!ui.streamer_mode)
      return "Off";
    const bool incomplete =
        (ui.streamer_hide_player_id
         && (!streamer_mode::GeneralAccountIdsAvailable() || streamer_mode::GeneralAccountIdsDegraded()
             || streamer_mode::StandaloneIdDegraded()))
        || (ui.streamer_hide_account_id
            && (!streamer_mode::GeneralAccountIdsAvailable() || streamer_mode::GeneralAccountIdsDegraded()))
        || (ui.streamer_hide_my_name
            && (!streamer_mode::SelfProfileAvailable() || streamer_mode::SelfProfileDegraded()
                || !streamer_mode::ChatNamesAvailable() || streamer_mode::ChatNamesDegraded()))
        || (ui.streamer_hide_my_alliance
            && (!streamer_mode::SelfProfileAvailable() || streamer_mode::SelfProfileDegraded()
                || !streamer_mode::ChatAlliancesAvailable() || streamer_mode::ChatAlliancesDegraded()))
        || (ui.streamer_hide_system && (!Installed("StreamerSystem", true) || streamer_mode::SystemDegraded()))
        || (ui.streamer_hide_bookmarks
            && (!Installed("StreamerBookmarks", true) || !Installed("StreamerChatPrivacy", true)
                || streamer_mode::BookmarksDegraded()))
        || (ui.streamer_hide_chat_sender_names
            && (!streamer_mode::ChatNamesAvailable() || streamer_mode::ChatNamesDegraded()))
        || (ui.streamer_hide_chat_alliances
            && (!streamer_mode::ChatAlliancesAvailable() || streamer_mode::ChatAlliancesDegraded()))
        || (ui.streamer_compact_player_ship_labels && !streamer_mode::CompactPlayerShipLabelsAvailable());
    return incomplete ? "On · Check protections" : "On";
  });
  const auto privacy = [&catalog](const char* key, const char* label, auto access, Available available,
                                  const char* help, std::function<void()> changed = {}) {
    Boolean(catalog, "community_mod.streamer", "ui", key, label, access, std::move(available), Timing::Live, help,
            std::move(changed), UnavailableReason::ProtectionUnavailable);
  };
  privacy("streamer_mode", "Streamer Mode", ACCESS(ui, streamer_mode), streamer,
          "Apply the selected personal-info protections.", [] {
            streamer_mode::RefreshSystemPrivacy();
            streamer_mode::RefreshGeneralAccountIds();
          });
  privacy("streamer_hide_player_id", "Hide my player ID", ACCESS(ui, streamer_hide_player_id), player_id_privacy,
          "Hide your displayed Player ID. Copy still uses the real ID.", streamer_mode::RefreshGeneralAccountIds);
  privacy("streamer_hide_account_id", "Hide my account identifier", ACCESS(ui, streamer_hide_account_id),
          streamer_mode::GeneralAccountIdsAvailable, "Hide the account value beside Signed into Scopely as.",
          streamer_mode::RefreshGeneralAccountIds);
  privacy("streamer_hide_my_name", "Hide my name", ACCESS(ui, streamer_hide_my_name), my_name_privacy,
          "Hide your Player Profile name and your chat sender names. Other players' chat names can stay visible.");
  privacy("streamer_hide_my_alliance", "Hide my alliance", ACCESS(ui, streamer_hide_my_alliance), my_alliance_privacy,
          "Hide your alliance name, tag and emblem on your Player Profile, and your alliance tags in chat.");
  privacy("streamer_keep_chat_closed", "Keep chat closed on login", ACCESS(ui, streamer_keep_chat_closed),
          Owner("Chat", true), "Skip automatic alliance chat opening while streaming. You can still open chat manually. "
                               "Chat already open stays open.");
  privacy("streamer_hide_system", "Hide my system", ACCESS(ui, streamer_hide_system), location_privacy,
          "Hide the system name and level on the navigation HUD. Other screens and coordinates remain visible.",
          streamer_mode::RefreshSystemPrivacy);
  privacy(
      "streamer_hide_bookmarks", "Hide chat bookmark names", ACCESS(ui, streamer_hide_bookmarks), bookmark_privacy,
      "Hide location bookmark names in chat and hide their preview text. Full chat links and coordinates stay usable.");
  privacy("streamer_hide_chat_sender_names", "Hide chat sender names", ACCESS(ui, streamer_hide_chat_sender_names),
          streamer_mode::ChatNamesAvailable, "Hide sender names in supported chat views. Chat remains readable.");
  privacy("streamer_hide_chat_alliances", "Hide chat alliance tags", ACCESS(ui, streamer_hide_chat_alliances),
          streamer_mode::ChatAlliancesAvailable,
          "Hide alliance tags independently of sender names in supported chat views.");
  privacy("streamer_compact_player_ship_labels", "Compact player ship labels",
          ACCESS(ui, streamer_compact_player_ship_labels), streamer_mode::CompactPlayerShipLabelsAvailable,
          "Use Compact for player ship labels in System view. The Compact layout omits names and alliance tags.");
  FLOAT("interface", graphics, ui_scale, "HUD scale", scale, Live,
        "Scale the map HUD and target cards. Docked chat follows the HUD by default. Scale shortcuts adjust this in "
        "map views. Zero uses native scaling. A value of 1.0 is 100%, and 0.8 is 80%. "
        "Choose a value, then Apply.",
        "multiplier", 0, 2, 0, .05f);
  FLOAT("interface", graphics, ui_scale_menu, "Menu scale", scale, Live,
        "Scale menus and store cards independently of the HUD. Scale shortcuts adjust this with a menu in front. Zero "
        "uses native scaling. Values are multipliers: 1.0 = 100%, 0.8 = 80%. Choose a value, then Apply.",
        "multiplier", 0, 2, 0, .05f);
  const auto side_chat_maximum =
      gameplay_settings::scales[static_cast<size_t>(gameplay_settings::Scale::SideChat)].maximum;
  Number<float>(
      catalog, "community_mod.interface", "graphics", "ui_scale_side_chat", "Side chat scale",
      ACCESS(graphics, ui_scale_side_chat), scale, Timing::Live,
      "Resize docked chat. Set the slider to 0 or enter 0 in the value editor to follow the HUD. "
      "A custom value of 1.0 uses the game's native size. "
      "The dock grows with the scale when there is room. The displayed size stays within the dock's layout limits. "
      "Ctrl + Alt + Page Up and Ctrl + Alt + Page Down start from the current size. Full-screen chat uses Menu scale.",
      "multiplier", 0, side_chat_maximum, side_chat_maximum, .05f, {}, {}, "Follow HUD");
  FLOAT(
      "interface", graphics, ui_scale_step, "Scale shortcut step",
      Either(scale, Either(ship_icon_scale, ship_label_scale)), Live,
      "Shared step for the HUD, menu, side chat, ship hull, ship icon and ship label scale shortcuts. 0.05 changes the "
      "multiplier by five percentage points. A press that would cross 1.0 stops at 100%.",
      "multiplier", .01f, .5f, .5f, .01f);
  Number<float>(catalog, "community_mod.interface", "graphics", "ui_scale_ship", "Ship scale",
                ACCESS(graphics, ui_scale_ship), scale, Timing::Live,
                "Scale 3D ship hulls in System View, including ships already loaded. 1.0× = 100%, 0.5× = 50%.",
                "multiplier", .05f,
                gameplay_settings::scales[static_cast<size_t>(gameplay_settings::Scale::Ship)].maximum, 3, .05f,
                SetUiShipScale);
  FLOAT("interface", graphics, ui_scale_ship_icon, "Ship icon scale", ship_icon_scale, Live,
        "Scale the zoomed-out ship triangles in System View. 1.0 uses the game size and 2.0 doubles it.", "multiplier",
        .05f, gameplay_settings::scales[static_cast<size_t>(gameplay_settings::Scale::ShipIcon)].maximum, 3, .05f);
  Number<float>(
      catalog, "community_mod.interface", "graphics", "ui_scale_ship_label", "Ship label scale",
      ACCESS(graphics, ui_scale_ship_label), ship_label_scale, Timing::Live,
      "Size the whole ship label in System View. Choose Follow HUD (0) to match the HUD. A custom value of 1.0 uses "
      "the game's native size. Alt + Page Up and Alt + Page Down start from the current size.",
      "multiplier", 0, gameplay_settings::scales[static_cast<size_t>(gameplay_settings::Scale::ShipLabel)].maximum, 3,
      .05f, {}, {}, "Follow HUD");
  FLOAT("interface", graphics, system_backdrop_scale, "System backdrop layer scale", zoom, Restart,
        "Resize one scenery layer in System View to extend its coverage when zoomed far out. The affected layer "
        "varies by system. 1.0× uses the game's size and 2.0× doubles it.",
        "multiplier", .1f, 4, 4, .1f);
  Choice(
      catalog, "community_mod.interface", "ui", "diplomacy_icons", "Diplomacy icons",
      int(Defaults().ui.diplomacy_icons), [] { return int(Config::Get().ui.diplomacy_icons); },
      [](int value) {
        Config::Get().ui.diplomacy_icons = static_cast<DiplomacyIcons>(value);
        return true;
      },
      Owner("DiplomacyMarkers", true), Timing::Live,
      "Choose alliance icons for System and Galaxy maps, system cards and the Alliance Diplomacy screen.",
      {"Game symbols", "Round badges", "Abaldron's Icons"}, {"native", "round", "abaldron"});
  BOOL("interface", ui, new_cosmetics_first, "New cosmetics first", Owner("NewCosmeticsFirst"), Live,
       "List new avatars, frames and player titles first. Reopen Avatars to see the new order.");
#if _WIN32
  BOOL("interface", graphics, allow_cursor, "Allow cursor changes", Either(scale, Owner("Cursor")), Live,
       "Allow the game to change the cursor.");
  BOOL("interface", graphics, free_resize, "Free window resizing", Owner("FreeResize"), Restart,
       "Allow arbitrary window sizes on Windows.");
#endif
  const Available aai = [] {
    return std::ranges::any_of(FeatureInstallations(), [](const FeatureInstallation& feature) {
      return feature.name && std::string_view(feature.name) == "BattleLogSummary"
             && feature.state == InstallState::kInstalled && feature.frame_ready;
    });
  };
  BOOL("interface", ui, battle_log_summary_preview, "Battle Analysis (AAI)", aai, Live,
       "Show Battle Analysis on combat reports. Turning this off closes analysis on the next update. "
       "Requires an AAI-enabled build and battle-log hooks; reopen the report after enabling it.");
  BOOL("interface", ui, only_show_first_popup, "Show only the first startup popup", Owner("SkipRevealSequence"), Live,
       "Suppress subsequent startup offers and interstitials.");
  BOOL("interface", ui, error_notices, "Show brief error notices", Owner("ErrorNotices"), Live,
       "Show errors that only need Confirm as brief notices. Retries, costs and other choices still open dialogs.");
  BOOL("interface", ui, focus_search, "Enable search-focus shortcut", hotkeys, Live,
       "Enable focus search on supported game screens.");
  Number<int>(catalog, "community_mod.travel", "ui", "instant_warp_jump_after", "Jump when a warp takes",
              ACCESS(ui, instant_warp_jump_after), Owner("InstantWarp"), Timing::Live,
              "Jump without asking when the warp takes at least this many seconds. Jumps spend resources. "
              "Ship lists take priority. Shorter trips and unavailable or unaffordable jumps use Instant warp "
              "auto-confirm. The system card estimates the choice before the cost is known.",
              "s", 0, integer, 600, 5, {}, {}, "Off", 0.0f);
  BOOL("travel", graphics, galactic_anomaly_timer, "Galactic Anomaly timer", Owner("AnomalyTimer"), Live,
       "Show the remaining lifetime on supported anomalies.");
  BOOL("travel", graphics, mirror_space_timer, "Mirror Space timer", Owner("AnomalyTimer"), Live,
       "Show the earliest active ship countdown in the viewed Mirror system. Uses the same panel as the "
       "Galactic Anomaly timer and takes priority while a Mirror countdown is active.");
  BOOL("travel", ui, system_player_ship_counter, "Known player ships in system", Owner("SystemShipCounter"), Live,
       "Show player ships known to this client in the viewed system. Ships not received from the server are not "
       "counted.");
  const auto system_trackers = Owner("HyperthermicDecay", true);
  BOOL("travel", ui, hyperthermic_decay_tracker, "Hyperthermic Decay tracker", system_trackers, Live,
       "Show native Beam Amplifier countdown rings with hostile levels and contributions in System view. Click a "
       "ring for the game's buff details.");
  BOOL("travel", ui, mantis_buff_tracker, "Mantis buff tracker", system_trackers, Live,
       "Show bonus attacks, critical chance and critical damage timers for the selected Mantis in System view. "
       "Click a buff icon for details.");

  BOOL("previews", ui, disable_preview_locate, "Block Locate with an open preview", hotkeys, Live,
       "Keep Locate from dismissing a target preview.");
  BOOL("previews", ui, disable_preview_recall, "Block Recall with an open preview", hotkeys, Live,
       "Block Recall while a target preview is open.");
  BOOL("previews", ui, show_cargo_default, "Automatically open cargo", hotkeys, Live,
       "Automatically expand supported preview cargo.");
  BOOL("previews", ui, show_player_cargo, "Player cargo", hotkeys, Live, "Automatically show cargo for player fleets.");
  BOOL("previews", ui, mining_preview_cargo_first, "Mining node: cargo before ship", Owner("MiningPreview"), ReopenView,
       "Cycle an occupied node to cargo, then ship, then node. Off opens ship before cargo. Independent of automatic "
       "player cargo; reopen the node to apply. Bind Cycle mining node / ship / cargo in Shortcuts.");
  BOOL("previews", ui, show_station_cargo, "Station cargo", hotkeys, Live, "Automatically show cargo for stations.");
  BOOL("previews", ui, show_hostile_cargo, "Hostile cargo", hotkeys, Live, "Automatically show cargo for hostiles.");
  BOOL("previews", ui, show_armada_cargo, "Armada cargo", hotkeys, Live,
       "Automatically show cargo for Armada targets.");
#if _WIN32
  BOOL("previews", ui, instant_cargo_counter, "Instant ship cargo counter", Owner("InstantCargo"), Live,
       "Remove the animated cargo-counter delay.");
#endif
  BOOL("previews", ui, show_cargo_full, "Correct full cargo indicators", Owner("CargoIndicators"), ReopenView,
       "Show the game's full cargo indicators on the ship panel and fleet bar even when cargo is one unit short.");
  BOOL("previews", ui, format_cargo_values, "Format cargo values", Owner("CargoFormat"), Restart,
       "Use configured decimal precision for abbreviated cargo.");
  INT("previews", ui, cargo_significant_decimals, "Cargo decimal places", Owner("CargoFormat"), ReopenView,
      "Decimal places for abbreviated cargo amounts.", "places", 0, 6);
  BOOL("previews", ui, keep_base_card_open, "Keep base card open", Owner("BaseCard"), Live,
       "Keep the base card open after supported actions.");
  BOOL("previews", ui, keep_player_ship_card_open, "Keep player ship card open after attack", Owner("BaseCard"), Live,
       "Keep the player ship card open after attacks. For miners, switch to the ship card.");
  BOOL("previews", ui, highlight_opc_fleets, "Highlight unprotected cargo", Owner("OpcIndicators"), Live,
       "Highlight your own fleet tiles and selected fleet panel when cargo exceeds protection.");
  BOOL("previews", ui, fleet_hud_opc_eta, "Time until unprotected cargo", Owner("OpcIndicators"), Live,
       "Estimate time until cargo exceeds protection.");
#if defined(STFC_DEVELOPMENT_PACKAGE) && STFC_DEVELOPMENT_PACKAGE
  BOOL("previews", ui, mining_target_opc, "DEV: Opponent mining OPC indicator", Owner("MiningTargetOpc"), Live,
       "Opt in to selected opponent mining-node badges and ship-card outlines using fresh game scan data. "
       "Off by default; unavailable in standard builds. No indicator does not confirm protected cargo.");
#endif
  BOOL("previews", ui, show_ship_tech_indicators, "Ship technology indicators", Owner("ShipTechIndicators"), Live,
       "Show equipped ship technology in ship selection.");
  BOOL("previews", ui, show_ship_tech_indicator_backgrounds, "Technology indicator backgrounds",
       Owner("ShipTechIndicators"), Live, "Show backgrounds behind ship technology indicators.");

  BOOL("claims", ui, auto_open_bulk_claim_flyout, "Automatically open bulk claims", Owner("GiftsAutoOpen"), Live,
       "Open the bulk-claim drawer on supported screens.");
  BOOL("claims", ui, show_alliance_games_research, "Show View Research in stores", Owner("AllianceGamesStore"), Live,
       "Check research materials in Alliance Games, Faction, Holodeck, Alliance Chests, shop lists and shop search. "
       "Materials with no visible projects show No Available Research. Alliance Games currency fixes stay active.");
  BOOL("claims", ui, show_event_milestones, "Show progress on Milestone Achieved", Owner("EventMilestones"), ReopenView,
       "Show which milestones you earned and how many points you need for the next one on multi-step event rewards.");
  BOOL("claims", ui, show_event_bucket_summaries, "Show summaries on event groups", Owner("EventBucketSummaries"),
       ReopenView,
       "Show how many events have rewards ready to claim. Otherwise, show how many joined events "
       "still have milestones left.");
  BOOL("claims", ui, show_event_tracker, "Follow events on the HUD", Owner("EventTracker", true), ReopenView,
       "Follow tasks for future runs. Open the tab if a pick is missing. "
       "In Boldly Go Events, follow the event or a category on an unlocked day. Each pip marks one step. "
       "Alt-click a row (Option-click on Mac) to open an active milestone event, solo or alliance leaderboard, "
       "Season Pass task, Daily Goal or Boldly Go event. A GOAL row opens its day and category. "
       "Ctrl-click (Command-click on Mac) to see scoring or the objective description. "
       "Clear Bulk keeps manual picks. Clear All forgets every saved follow.");
  static constexpr auto tracker_off = []() -> std::string_view {
    return Config::Get().ui.show_event_tracker ? "" : "HUD tracker off";
  };
  Boolean(catalog, "community_mod.claims", "ui", "event_tracker_keep_on_target", "Keep tracker visible when targeting",
          ACCESS(ui, event_tracker_keep_on_target), Owner("EventTracker", true), Timing::Live,
          "Keep the current page or folded tab in place when you select a target. "
          "Folding the Claim drawer always leaves the tracker alone.",
          {}, UnavailableReason::Retry, tracker_off);
  Boolean(catalog, "community_mod.claims", "ui", "event_tracker_alliance_task", "Auto-follow Alliance Tournament task",
          ACCESS(ui, event_tracker_alliance_task), Owner("EventTracker", true), Timing::Live,
          "Show your active task and its score on the HUD. Alt-click (Option-click on Mac) to open Alliance Tasks. "
          "Ctrl-click (Command-click on Mac) to see the description and progress. Starting another task replaces it. "
          "Browsing tasks and clearing saved follows leave this automatic row alone.",
          {}, UnavailableReason::Retry, tracker_off);
  // These preferences share the Tracker appearance action and its draft.
  auto& tracker_rows =
      Number<int>(catalog, nullptr, "ui", "event_tracker_rows", "Events per HUD page", ACCESS(ui, event_tracker_rows),
                  Owner("EventTracker", true), Timing::Live, "Auto fits full entries above Fleet Commander.", "events",
                  0, Config::Ui::kMaxEventTrackerRows, 0, 1, {}, {}, "Auto", {}, tracker_off);
  auto& tracker_next = Choice(
      catalog, nullptr, "ui", "event_tracker_next_position", "Next button position",
      int(Defaults().ui.event_tracker_next_position), [] { return int(Config::Get().ui.event_tracker_next_position); },
      [](int value) {
        Config::Get().ui.event_tracker_next_position = static_cast<EventTrackerNext>(value);
        return true;
      },
      Owner("EventTracker", true), Timing::Live, "Move Next and the range together.", {"Bottom", "Top"},
      {"bottom", "top"}, tracker_off);
  auto& tracker_labels = Choice(
      catalog, nullptr, "ui", "event_tracker_labels", "Tracker appearance", int(Defaults().ui.event_tracker_labels),
      [] { return int(Config::Get().ui.event_tracker_labels); },
      [](int value) {
        Config::Get().ui.event_tracker_labels = static_cast<EventTrackerLabels>(value);
        return true;
      },
      Owner("EventTracker", true), Timing::Live,
      "Open Pages for Events per HUD page (ui.event_tracker_rows). Choose Auto to fit above Fleet Commander "
      "or set a maximum of 1–10. Next button position (ui.event_tracker_next_position) moves the range and Next "
      "to the Top or Bottom. Both PhD styles keep Next at the top. Click the arrow to fold the tracker. "
      "The tab shows the total across all pages. Click it to reopen the same page. "
      "In PhD, open Layout to choose a Thin or Filled event rail (ui.event_tracker_phd_filled). "
      "Choose Text, Badge or Stripe on Layout for Grouped "
      "and Cards. Cards offers Line or Band "
      "(ui.event_tracker_strip) and Rounded or Square corners (ui.event_tracker_rounded). "
      "In Cards or either PhD style, open Progress and choose Bar or Count for all events "
      "(ui.event_tracker_daily_progress and ui.event_tracker_at_progress). "
      "Bar offers Equal milestone pips or Proportional pips scaled by cost (ui.event_tracker_pips). "
      "Count shows a fraction for milestones, Daily Goals and Alliance Tournament tasks. "
      "Both show ranks for solo leaderboards (SLB, XSLB) and alliance leaderboards (ALB, XALB). "
      "The gap to the leader uses "
      "the last known score for #1. Open the standings to check for changes. "
      "Use default resets paging, labels, progress, strip, corners and the PhD rail.",
      {"Text", "Badge", "Stripe"}, {"text", "badge", "stripe"}, tracker_off);
  auto& tracker_pips = Choice(
      catalog, nullptr, "ui", "event_tracker_pips", "Milestone pips", int(Defaults().ui.event_tracker_pips),
      [] { return int(Config::Get().ui.event_tracker_pips); },
      [](int value) {
        Config::Get().ui.event_tracker_pips = static_cast<EventTrackerPips>(value);
        return true;
      },
      Owner("EventTracker", true), Timing::Live, "In Bar mode, use equal milestone segments or scale them by cost.",
      {"Equal", "Proportional", "Fraction"}, {"equal", "proportional", "fraction"}, tracker_off);
  const auto task_progress = [&catalog](const char* key, const char* label,
                                        EventTrackerTaskProgress Config::Ui::* field) -> ChoiceSetting& {
    return Choice(
        catalog, nullptr, "ui", key, label, int(Defaults().ui.*field), [field] { return int(Config::Get().ui.*field); },
        [field](int value) {
          Config::Get().ui.*field = static_cast<EventTrackerTaskProgress>(value);
          return true;
        },
        Owner("EventTracker", true), Timing::Live, "In Cards and PhD, choose Bar or Count for all events.",
        {"Bar", "Count"}, {"bar", "count"}, tracker_off);
  };
  auto& daily_progress =
      task_progress("event_tracker_daily_progress", "Daily Goals", &Config::Ui::event_tracker_daily_progress);
  auto& at_progress =
      task_progress("event_tracker_at_progress", "Alliance Tournament", &Config::Ui::event_tracker_at_progress);
  auto& tracker_strip = Choice(
      catalog, nullptr, "ui", "event_tracker_strip", "Countdown strip", int(Defaults().ui.event_tracker_strip),
      [] { return int(Config::Get().ui.event_tracker_strip); },
      [](int value) {
        Config::Get().ui.event_tracker_strip = static_cast<EventTrackerStrip>(value);
        return true;
      },
      Owner("EventTracker", true), Timing::Live, "Use a thin line or a full band below each timed card.",
      {"Line", "Band"}, {"line", "band"}, tracker_off);
  auto& tracker_rounded    = Boolean(catalog, nullptr, "ui", "event_tracker_rounded", "Rounded corners",
                                     ACCESS(ui, event_tracker_rounded), Owner("EventTracker", true), Timing::Live,
                                     "Turn off for square card corners.", {}, UnavailableReason::Retry, tracker_off);
  auto& tracker_filled =
      Boolean(catalog, nullptr, "ui", "event_tracker_phd_filled", "Filled PhD rail",
              ACCESS(ui, event_tracker_phd_filled), Owner("EventTracker", true), Timing::Live,
              "Fill the type column with the event color in PhD.", {}, UnavailableReason::Retry, tracker_off);
  auto& appearance         = *Keep<ActionSetting>();
  auto& labels             = tracker_labels.state();
  appearance.identity      = labels.id();
  appearance.label         = labels.label();
  appearance.metadata      = &labels.metadata();
  appearance.read = [&tracker_labels](size_t) {
    auto&      setting  = tracker_labels.state();
    const auto observed = setting.Observe();
    if (observed.state.reason == UnavailableReason::ParentOff)
      return ActionSetting::Presentation{setting.label(), "Preview", std::string(setting.parent_off_reason()), false};
    if (!observed.state.known())
      return ActionSetting::Presentation{setting.label(), "Preview", UnavailableSettingText(observed.state.reason),
                                         false};
    if (!NativePreviewAvailable())
      return ActionSetting::Presentation{setting.label(), "Preview", "Game dialog unavailable", false};
    const auto& ui    = Config::Get().ui;
    auto        value = tracker_labels.SelectionLabel(*observed.state.value);
    if (ui.event_tracker_style == EventTrackerStyle::kPhD)
      value = ui.event_tracker_phd_filled ? "PhD · Filled" : "PhD · Thin";
    else if (ui.event_tracker_style == EventTrackerStyle::kPhDClassic)
      value = "PhD Classic";
    return ActionSetting::Presentation{setting.label(), "Preview", std::move(value), true};
  };
  catalog.AddAction("community_mod.claims", appearance);
  auto& tracker_style = Choice(
      catalog, "community_mod.claims", "ui", "event_tracker_style", "Tracker style",
      int(Defaults().ui.event_tracker_style), [] { return int(Config::Get().ui.event_tracker_style); },
      [](int value) {
        Config::Get().ui.event_tracker_style = static_cast<EventTrackerStyle>(value);
        return true;
      },
      Owner("EventTracker", true), Timing::Live,
      "Compact shows progress and time on a second line. Detailed uses the Favors layout. Slim hides points. "
      "Grouped, Cards and both PhD styles show the earliest deadline first, with Season Pass tasks first in each "
      "group. "
      "Cards offers a configurable countdown strip. The curved PhD bar drains over the last 24 hours. "
      "PhD Classic keeps the larger curves, narrow stripes and dark time bar. "
      "For Cards and both PhD styles, open Tracker appearance and choose Bar or Count under Progress for all events. "
      "Bar shows up to six milestone segments. Count shows milestone and task fractions.",
      {"Compact", "Detailed", "Slim", "Grouped", "Cards", "PhD", "PhD Classic"},
      {"compact", "detailed", "slim", "grouped", "cards", "phd", "phd_classic"}, tracker_off);
  auto& tracker_skin = Choice(
      catalog, "community_mod.claims", "ui", "event_tracker_skin", "Tracker skin",
      int(Defaults().ui.event_tracker_skin), [] { return int(Config::Get().ui.event_tracker_skin); },
      [](int value) {
        Config::Get().ui.event_tracker_skin = static_cast<EventTrackerSkin>(value);
        return true;
      },
      Owner("EventTracker", true), Timing::Live,
      "Choose Default, MJ_Hat, Green or Picard with any style. For the earlier curved tracker, choose PhD Classic and "
      "Green.",
      {"Default", "MJ_Hat", "Green", "Picard"}, {"default", "mj_hat", "green", "picard"}, tracker_off);
  auto& tracker_artwork =
      Boolean(catalog, nullptr, "ui", "event_tracker_artwork", "Show skin artwork", ACCESS(ui, event_tracker_artwork),
              Owner("EventTracker", true), Timing::Live, "Turn off to keep the MJ_Hat colors without the portrait.", {},
              UnavailableReason::Retry, tracker_off);
  catalog.AddBoolean("community_mod.claims", tracker_artwork,
                     [] { return Config::Get().ui.event_tracker_skin == EventTrackerSkin::kMjHat; });
  auto& tracker_border =
      Boolean(catalog, "community_mod.claims", "ui", "event_tracker_border", "Show tracker border",
              ACCESS(ui, event_tracker_border), Owner("EventTracker", true), Timing::Live,
              "Show the outer border around the tracker. Turn it off to keep only the lines between rows.", {},
              UnavailableReason::Retry, tracker_off);
  auto& tracker_opacity = Number<int>(
      catalog, "community_mod.claims", "ui", "event_tracker_background_opacity", "Tracker background opacity",
      ACCESS(ui, event_tracker_background_opacity), Owner("EventTracker", true), Timing::Live,
      "Set the tracker background to 0% for transparent or 100% for the original style. "
      "Text stays at full brightness.",
      "%", 0, 100, 100, 1, {}, {}, "", 0, tracker_off);
  BindTrackerAppearance(appearance, tracker_style, tracker_skin, tracker_labels, tracker_opacity, tracker_border,
                        tracker_artwork, tracker_strip, tracker_rounded, tracker_pips, daily_progress, at_progress,
                        tracker_rows, tracker_next, tracker_filled);
  const auto tracker_sort_off = []() -> std::string_view {
    if (auto reason = tracker_off(); !reason.empty())
      return reason;
    return event_tracker::IsGrouped(Config::Get().ui.event_tracker_style) ? "Style sorts by time" : "";
  };
  Boolean(catalog, "community_mod.claims", "ui", "event_tracker_soonest_first", "Show events ending soonest first",
          ACCESS(ui, event_tracker_soonest_first), Owner("EventTracker", true), Timing::Live,
          "Turn off to use follow order. Grouped, Cards and both PhD styles always sort by time remaining. "
          "Other styles keep follow order for ties.",
          {}, UnavailableReason::Retry, tracker_sort_off);
  Number<int>(catalog, "community_mod.claims", "ui", "event_tracker_days", "Maximum days remaining",
              ACCESS(ui, event_tracker_days), Owner("EventTracker", true), Timing::Live,
              "Show events on the HUD once this many days or less remain. Ready to Claim stays visible. "
              "Set to zero to show events of any duration.",
              "days", 0, Config::Ui::kMaxEventTrackerDays, 30, 1, {}, {}, "No limit", 0, tracker_off);
  Boolean(catalog, "community_mod.claims", "ui", "event_tracker_hide_completed", "Auto-hide completed tracked events",
          ACCESS(ui, event_tracker_hide_completed), Owner("EventTracker", true), Timing::Live,
          "Hide an event from the HUD after you claim its final reward. It stays checked for the next round.", {},
          UnavailableReason::Retry, tracker_off);
  BOOL("claims", ui, daily_bulk_claim_toggle_default_on, "Daily bulk claims on by default", Owner("DailyClaimFilter"),
       Restart, "Initial state of the session's faction Claim All toggle.");
  BOOL("claims", ui, always_skip_reveal_sequence, "Skip reward reveal sequences", Owner("SkipRevealSequence"), Live,
       "Show reward summaries directly.");
  catalog.AddBoolean("community_mod.claims", ForbiddenTechConfirmationSetting());
  BOOL("claims", ui, auto_confirm_reveal_ability, "Automatically confirm Excelsior reveal", Owner("RevealConfirm"),
       Live, "Skip the Excelsior Decloaking Deflector confirmation.");
  BOOL("claims", ui, disable_exchange_all, "Hide artifact Exchange All", Owner("ArtifactExchange"), ReopenView,
       "Hide the button and its footer; individual exchanges stay available. Reopen the artifact popup to apply.");
  INT("claims", ui, extend_chest_purchase_max, "Maximum chest quantity", misc, ReopenView,
      "Reopen the chest dialog; zero disables extension and the effective extension is capped at 160.", "chests", 0,
      integer);
  BOOL("claims", ui, extend_donation_slider, "Extend donation slider", donation, ReopenView,
       "Use the configured donation limit in supported dialogs.");
  INT("claims", ui, extend_donation_max, "Maximum donation quantity", donation, ReopenView,
      "Reopen the donation dialog; nonpositive values remove the cap.", "donations", std::numeric_limits<int>::min(),
      integer);

  BOOL("officers", ui, double_click_to_assign_ship, "Double-click to assign ship", Owner("DoubleClickAssign"), Live,
       "Assign the selected ship by double-click or Enter.");
  BOOL("officers", ui, lower_decks, "Below-deck officers and tech", Owner("LowerDecks"), Live,
       "Show below-deck officers on ship screens, scans and battle reports. Reports can show tech recorded in the "
       "battle. Click the Lower Decks row in Manage Ships to open officer assignment. "
       "Reopen the screen to refresh its rows.");
  BOOL("officers", ui, officer_hide_max, "Hide max officers", Owner("OfficerHideMax", true), ReopenView,
       "Show a Hide max checkbox on Officers for officers at their highest rank and level.");
  BOOL("officers", ui, officer_grey_unavailable, "Fade unavailable officers", Owner("OfficerUnavailable"), ReopenView,
       "Dim officers on away teams or other deployed ships. You can still select them.");
  BOOL("officers", ui, officer_reset_crew, "Clear crew button", Owner("OfficerReset", true), ReopenView,
       "Show a button on Assign Officers to empty all seats. Confirm to save the new crew.");
  BOOL("officers", ui, officer_reset_filters, "Clear officer filters button", Owner("OfficerReset", true), ReopenView,
       "Show a button on Assign Officers to clear the search and all officer filters.");
  BOOL("officers", ui, officer_preset_search, "Officer preset search", Owner("OfficerPresetReorder", true), ReopenView,
       "Search saved presets by name, officer or captain synergy group. Clear the search to reorder.");
  BOOL("officers", ui, officer_sort, "Below Deck Ability sorting", Owner("OfficerSort"), Restart,
       "Add Below Deck Ability sorting to supported screens.");
  BOOL("officers", graphics, officer_preview_controls, "Officer preview controls", Owner("OfficerPreviewControls"),
       Live,
       "Left-drag looks around up to 70 degrees either side of the starting view, "
       "with the game's vertical limits. The mouse wheel zooms. Right-drag turns the officer. "
       "Double-right-click or Reset officer restores their original facing.");
  BOOL("officers", ui, dock_syncmanagement, "Keep dock selection in sync", hotkeys, Live,
       "Keep dock and Manage Ships selections aligned.");
  BOOL("officers", buffs, use_out_of_dock_power, "Use out-of-dock power", Owner("OutOfDockPower"), Restart,
       "Use deployed-ship power for supported displays.");
  BOOL("officers", ui, show_dock_letters, "Dock letters on the station", Owner("DockLetters", true), Live,
       "Show the dock letter beside the level of each drydock in the exterior view.");
  BOOL("officers", ui, show_haven_building_name, "Haven building names", Owner("HavenBuildingName", true), Live,
       "Show the selected Haven building's name above its action buttons.");
  BOOL("officers", ui, reverse_haven_history, "Newest Haven help first", Owner("HavenHistory"), ReopenView,
       "Show the newest Haven help records first.");
  BOOL("officers", ui, allow_officer_preset_reordering, "Reorder officer presets", Owner("OfficerPresetReorder", true),
       Restart,
       "Shift-click the rename button to move a preset up. Control-click (Command-click on Mac) moves it down.");
  BOOL("search", ui, artifact_search, "Artifact search and filters", Owner("ArtifactSearch", true), Live,
       "Search the Artifact Gallery by name or hide artifacts already at their maximum level.");
  BOOL("search", ui, battlelog_search, "Battle report search", Owner("BattleLogSearch", true), ReopenView,
       "Search Inbox battle reports by player, hostile, enemy alliance or ship.");
  BOOL("search", ui, exocomp_search, "Exocomp search", Owner("ExocompSearch", true), Live,
       "Search owned exocomps by name.");
  BOOL("search", ui, store_search, "Event Store Search", Owner("StoreSearch", true), Live,
       "Search store offers, Event Store groups, and the offers inside them by name.");
  BOOL("search", ui, ship_can_build, "Can build filter", Owner("CanBuildFilter", true), Live,
       "Show a checkbox in Ship Construction to list hulls with all their blueprints or schematics.");
  BOOL("search", ui, tech_search, "Forbidden and Chaos Tech search", Owner("TechSearch", true), Live,
       "Search both the Forbidden Tech and Chaos Tech lists by name.");
  BOOL("chat", ui, show_player_title, "Show player titles", Owner("ChatTitles"), ReopenView,
       "Reopen chat to rebuild existing message titles.");
  BOOL("chat", ui, auto_open_chat, "Open alliance chat on login", Owner("Chat"), Restart,
       "Open alliance side chat once the station and chat have loaded. Streamer Mode can skip this.");
  FLOAT("chat", ui, default_chat_width, "Initial side-chat width", Owner("Chat"), Restart,
        "Starting width in canvas units. Zero keeps the game's width; larger values fit the available space.",
        "canvas units", 0, 10000, 1000, 25);
  BOOL("chat", ui, disable_galaxy_chat, "Disable galaxy chat", Owner("Chat"), Restart,
       "Disable galaxy chat tabs and previews.");
  BOOL("chat", ui, disable_veil_chat, "Disable Veil chat", Owner("Chat"), Restart,
       "Disable Veil chat tabs and previews where available.");
  BOOL("labels", graphics, ship_hotkey_badges, "Ship shortcut badges", Owner("ShipShortcutBadges"), Live,
       "Show configured ship shortcut hints.");
  BOOL("loading", graphics, loader_enabled, "Custom loading background", Owner("LoginScreen"), Restart,
       "Replace the login background with the configured image.");
  BOOL("loading", graphics, loader_transition, "Custom transition background", Owner("TransitionScreen"), Restart,
       "Use the configured image during transitions.");
  BOOL("loading", graphics, loader_transition_black, "Black transition background", Owner("TransitionScreen"), Restart,
       "Use black instead of the configured transition image.");
  BOOL("loading", graphics, loader_tip_enabled, "Loading tips", Owner("LoadingTips"), Restart,
       "Show loading tips on supported screens.");
  FLOAT("loading", graphics, loader_logo_scale, "Loading logo scale",
        Either(Owner("LoginScreen"), Owner("TransitionScreen")), Restart,
        "Scale the loading-screen logo. 1.0× = 100%, 0.5× = 50%.", "multiplier", .1f, 3, 3, .1f);
  auto image                  = Keep<ValueSetting<std::string>>(MakeConfigDefinition<std::string>(
      "graphics", "loader_image", "Loading image path", Defaults().graphics.loader_image,
      [](const Config& config) { return config.graphics.loader_image; },
      [](const std::string& path) {
        Config::Get().graphics.loader_image = path;
        return true;
      },
      Either(Owner("LoginScreen"), Owner("TransitionScreen")), Timing::Restart,
      "Path to an image readable by the game. Empty uses the embedded fallback. This does not move or copy the "
      "image."));
  auto image_action           = Keep<ActionSetting>();
  image_action->identity      = image->id() + ".exact";
  image_action->label         = image->label();
  image_action->metadata      = &image->metadata();
  image_action->prepare_reset = [image] { return PrepareReset(*image); };
  image_action->reset         = [image] { image->Reset(image->Observe()); };
  image_action->retry         = [image] { image->RetrySave(image->Observe()); };
  image_action->status        = [image] { return image->status_text(); };
  image_action->save_status   = [image] { return image->save_status(); };
  image_action->default_label = [image] { return *image->default_value(); };
  image_action->read          = [image](size_t) {
    const auto value = image->Observe();
    return ActionSetting::Presentation{
        image->label(), "Edit", value.state.known() ? *value.state.value : UnavailableSettingText(value.state.reason),
        value.state.known()};
  };
  loading_image_picker    = Keep<ImageFileSetting>(image, *image_action);
  const auto choose_image = image_action->invoke;
  image_action->invoke    = [image, choose_image](size_t index) {
    if (!image->Observe().state.known())
      return;
    // Catalog construction stays pure. Reuse the existing anchor only.
    if (!loading_image_poll_registered && FrameDeliveryAvailable())
      loading_image_poll_registered = RegisterFrameCallback(PollLoadingImagePicker, "LoadingImagePicker");
    if (loading_image_poll_registered && FrameDeliveryAvailable())
      choose_image(index);
    else {
      const auto visit   = native::CurrentPageVisit();
      auto       request = ImagePathEntry(image, [visit] { return native::IsPageVisitCurrent(visit); });
      if (!OpenTextEntry(std::move(request)))
        LoadingImagePathValidator().Cancel();
    }
  };
  catalog.AddAction("community_mod.loading", *image_action);
  RegisterLocalExport(catalog);
  constexpr auto update_more = "community_mod.updates.more";
  catalog.AddPage(update_more, "More options", "community_mod.updates");
  catalog.SetSummary("community_mod.updates", [] { return std::string(mod_updates::InstalledVersion()); });
  auto update_action      = Keep<ActionSetting>();
  update_action->identity = "community_mod.updates.action";
  update_action->label    = "Mod update";
  update_action->read     = [](size_t) { return mod_updates::PrimaryUpdateAction(); };
  update_action->invoke   = [](size_t) { mod_updates::RunPrimaryUpdateAction(); };
  catalog.AddAction("community_mod.updates", *update_action);
  if constexpr (mod_updates::kChannelSelectionEnabled) {
    constexpr auto label = "Include pre-release";
    constexpr auto help  = "Include previews when checking for updates. Offers must be newer than your installed "
                           "version and published on or after it.";
#if __APPLE__
    Definition preference{
        "community_mod.updates.include_pre_release", label,
        [] {
          return mod_updates::ChannelSelectionAvailable()
                     ? ReadResult::Known(mod_updates::SelectedChannel() == mod_updates::Channel::Pre, 1)
                     : ReadResult{};
        },
        [](bool enabled, uint64_t generation) {
          if (generation != 1 || !mod_updates::ChannelSelectionAvailable()
              || !mod_updates::SetPreReleaseUpdatesMac(enabled))
            return ApplyResult::Rejected;
          mod_updates::ChannelPreferenceChanged();
          return ApplyResult::Applied;
        }};
    preference.metadata.description = help;
    preference.default_value       = false;
#else
    const auto channel_help =
        mod_updates::LocalCiBuild(mod_updates::InstalledVersion())
            ? "On native Windows, Download includes signed previews for this version or newer when enabled. "
              "Under Wine, install updates manually."
            : help;
    auto preference = MakeConfigDefinition<bool>(
        "ui", "mod_update_channel", label, false,
        [](const Config& config) { return config.ui.mod_update_channel == "pre"; },
        [](bool enabled) {
          Config::Get().ui.mod_update_channel = enabled ? "pre" : "release";
          mod_updates::ChannelPreferenceChanged();
          return true;
        },
        mod_updates::ChannelSelectionAvailable, Timing::Live, channel_help, "",
        [](bool enabled) -> config_edit::Value { return std::string(enabled ? "pre" : "release"); });
#endif
    catalog.AddBoolean("community_mod.updates", *Keep<BooleanSetting>(std::move(preference)));
  }
  auto update_version      = Keep<ActionSetting>();
  update_version->identity = "community_mod.updates.version";
  update_version->label    = "Installed mod";
  update_version->read     = [](size_t) {
    return ActionSetting::Presentation{"Installed mod", "", std::string(mod_updates::InstalledVersion()), false};
  };
  catalog.AddAction(update_more, *update_version);
  auto update_release      = Keep<ActionSetting>();
  update_release->identity = "community_mod.updates.release";
  update_release->label    = "View release";
  update_release->read     = [](size_t) {
    const bool available = mod_updates::HasRelease();
    return ActionSetting::Presentation{"Available update", "View release", "", available, available};
  };
  update_release->invoke = [](size_t) { mod_updates::ViewRelease(); };
  catalog.AddAction(update_more, *update_release);
#if _WIN32
  if (!wine_compat::Detected()) {
    auto manage_installation      = Keep<ActionSetting>();
    manage_installation->identity = "community_mod.updates.manage_installation";
    manage_installation->label    = "Update & repair";
    manage_installation->read     = [](size_t) {
      return ActionSetting::Presentation{"Update & repair", "Open…", "Choose a version or reopen your games",
                                         mod_updates::UpdateFrameAvailable() && !mod_updates::Downloading()};
    };
    manage_installation->invoke = [](size_t) { mod_updates::ManageInstallation(); };
    catalog.AddAction(update_more, *manage_installation);
    auto restart_sessions      = Keep<ActionSetting>();
    restart_sessions->identity = "community_mod.updates.restart_sessions";
    restart_sessions->label    = "Restart open games";
    restart_sessions->read     = [](size_t) {
      return ActionSetting::Presentation{"Restart open games", "Show games", "See which games will close and reopen",
                                         mod_updates::UpdateFrameAvailable() && !mod_updates::Downloading()};
    };
    restart_sessions->invoke = [](size_t) { mod_updates::RestartAllSessions(); };
    catalog.AddAction(update_more, *restart_sessions);
    auto restore      = Keep<ActionSetting>();
    restore->identity = "community_mod.updates.restore";
    restore->label    = "Previous version";
    restore->read     = [](size_t) {
      return ActionSetting::Presentation{"Previous version", "Restore", mod_updates::PreviousVersionStatus(),
                                         mod_updates::RestoreAvailable()};
    };
    restore->invoke = [](size_t) { mod_updates::ConfirmRestore(); };
    catalog.AddAction(update_more, *restore);
  }
#endif
  auto update_status      = Keep<ActionSetting>();
  update_status->identity = "community_mod.updates.status";
  update_status->label    = "Details for support";
  update_status->read     = [](size_t) {
    return ActionSetting::Presentation{"Details for support", "Show details", "Update status and what to try next",
                                       mod_updates::DownloadDetailsAvailable()};
  };
  update_status->invoke = [](size_t) { mod_updates::ViewDownloadDetails(); };
  catalog.AddAction(update_more, *update_status);
  Definition ignore_update{"community_mod.updates.ignore", "Ignore this version",
                           [] {
                             return mod_updates::IgnoreAvailable()
                                        ? ReadResult::Known(mod_updates::Ignored(), mod_updates::ReleaseGeneration())
                                        : ReadResult{};
                           },
                           [](bool value, uint64_t generation) {
                             return mod_updates::SetIgnored(value, generation) ? ApplyResult::Applied
                                                                               : ApplyResult::Rejected;
                           }};
  ignore_update.save_status = [](bool) { return mod_updates::IgnoreSaveStatus(); };
  catalog.AddBoolean(update_more, *Keep<BooleanSetting>(std::move(ignore_update)), mod_updates::IgnoreAvailable);
  auto& automatic_updates =
      Boolean(catalog, nullptr, "ui", "check_for_mod_updates", "Check automatically", ACCESS(ui, check_for_mod_updates),
              mod_updates::Available, Timing::Live,
              mod_updates::kChannelSelectionEnabled
                  ? "Check for a newer Community Mod version once a day, or once an hour with Include pre-release on."
                  : "Check for a newer Community Mod version once a day.");
  // Local builds have no published identity for scheduled checks. Preserve the saved preference.
  catalog.AddBoolean("community_mod.updates", automatic_updates,
                     [] { return !mod_updates::LocalCiBuild(mod_updates::InstalledVersion()); });
  BOOL("galaxy", graphics, galaxy_extended_selection, "Extended system selection", galaxy_controls::SelectionAvailable,
       Live, "Extend supported Far-tier Galaxy selection.");
  Boolean(catalog, "community_mod.galaxy", "graphics", "galaxy_station_housing", "Station housing",
          ACCESS(graphics, galaxy_station_housing), galaxy_controls::HousingAvailable, Timing::Live,
          "Show housing-capable systems, not free station slots.", galaxy_controls::Refresh);
  Boolean(catalog, "community_mod.galaxy", "graphics", "galaxy_starbase_systems", "Alliance Starbase systems",
          ACCESS(graphics, galaxy_starbase_systems), galaxy_controls::StarbaseAvailable, Timing::Live,
          "Show known Plasma Storm systems for Alliance Starbase deployment.", galaxy_controls::Refresh);
  Boolean(catalog, "community_mod.galaxy", "graphics", "galaxy_multi_select", "Select multiple overlays",
          ACCESS(graphics, galaxy_multi_select), galaxy_controls::LabelsAvailable, Timing::Live,
          "Select several Galaxy overlays together.", galaxy_controls::Refresh);
  const Available instant_repair = [] {
    return std::ranges::any_of(FeatureInstallations(), [](const FeatureInstallation& feature) {
      return feature.name && std::string_view(feature.name) == "InstantRepairButton"
             && feature.state == InstallState::kInstalled && feature.frame_ready;
    });
  };
  BOOL("hud", ui, hide_instant_repair_button, "Hide Instant Repair button", instant_repair, Live,
       "Hide ordinary Instant Repair for damaged ships. Arena repairs, normal Repair and in-progress repair speedups "
       "stay available.");
  constexpr auto diagnostics = "community_mod.diagnostics";
  Boolean(
      catalog, diagnostics, "diagnostics", "hook_activity", "Monitor hook activity", ACCESS(diagnostics, hook_activity),
      [] { return true; }, Timing::Live,
      "Count selected callbacks and log suspected gaps and recoveries during map play. "
      "Use Dump hook activity now before restarting. Turning monitoring off clears the counts.",
      [] { hook_activity::monitor.Enable(Config::Get().diagnostics.hook_activity); });
  static uint32_t dumps = 0;
  auto            dump  = Keep<ActionSetting>();
  dump->identity        = "community_mod.diagnostics.dump_hook_activity";
  dump->label           = "Dump hook activity now";
  dump->read            = [](size_t) {
    const bool  logging = spdlog::should_log(spdlog::level::info);
    std::string status  = hook_activity::monitor.Enabled() ? "Counts and last activity" : "Installation only";
    if (!logging)
      status = "Enable info logging first";
    else if (dumps)
      status += " (" + std::to_string(dumps) + " logged)";
    return ActionSetting::Presentation{"Dump hook activity now", "Dump", std::move(status), logging};
  };
  dump->invoke = [](size_t) {
    if (spdlog::should_log(spdlog::level::info)) {
      spdlog::info("[HookHealth] snapshot {}", hook_activity::monitor.Snapshot(hook_activity::Seconds()));
      ++dumps;
      native::RequestPageRefresh();
    }
  };
  catalog.AddAction(diagnostics, *dump);
  BOOL("diagnostics", graphics, ui_scale_logging, "Log HUD scale changes", Owner("UiScale", true), Live,
       "Write HUD and map label scale changes to the mod log as you switch views.");
  BOOL("diagnostics", graphics, officer_preview_logging, "Log officer preview controls",
       Owner("OfficerPreviewControls"), Live,
       "Write camera movement and input details to the mod log while Officer preview controls are active.");
  BOOL("diagnostics", audio, trace_events, "Log audio events", Owner("Audio"), Live,
       "Write each game sound event name to the mod log. This can fill the log quickly. Turn it off after testing.");

  BOOL(
      "diagnostics", diagnostics, arena_login, "Log Arena login errors", [] { return true; }, Restart,
      "Log server changes and login errors during reload. With Retry off, show when it would run. Save and restart.");
  BOOL("diagnostics", diagnostics, arena_retry_once, "Retry Arena login once", Owner("RuntimeConfig"), Restart,
       "After Arena, press Retry once for a duplicate sync request. Press a key or click within 5 seconds to cancel. "
       "Works with logging off. Save and restart to apply.");
  Boolean(catalog, "community_mod.diagnostics", "diagnostics", "cargo", "Log ship cargo", ACCESS(diagnostics, cargo),
          Either(Owner("InstantCargo"), Owner("CargoIndicators")), Timing::Live,
          "Log cargo amounts, capacities and full cargo indicators on the ship panel and fleet bar.", [] {
            ResetCargoDiagnostics();
            spdlog::info("[Diagnostics] cargo={}", Config::Get().diagnostics.cargo);
          });
  Boolean(catalog, "community_mod.diagnostics", "diagnostics", "event_milestones", "Log event milestones",
          ACCESS(diagnostics, event_milestones),
          Either(Owner("EventMilestones"), Either(Owner("EventBucketSummaries"), Owner("EventTracker"))), Timing::Live,
          "Log event groups, rewards and score updates. With the tracker enabled, also log Events visits "
          "and checks of followed alliance milestones and leaderboards.",
          [] { spdlog::info("[Diagnostics] event_milestones={}", Config::Get().diagnostics.event_milestones); });
  Boolean(catalog, "community_mod.diagnostics", "diagnostics", "event_timers", "Log event timers",
          ACCESS(diagnostics, event_timers), Owner("EventTracker", true), Timing::Live,
          "Log scoring end and schedule expiry for followed milestone events, including ticketed events, "
          "while the HUD tracker is enabled. Includes rows hidden by filters.",
          {}, UnavailableReason::Retry, tracker_off);
  BOOL("diagnostics", diagnostics, hook_failures, "Log hook failures at startup", [] { return true; }, Restart,
       "Include the game architecture and details of failed hooks in community_patch.log. "
       "On Mac, include the GameAssembly build ID. Restart the game to apply.");
  Boolean(catalog, "community_mod.diagnostics", "diagnostics", "system_buffs", "Log System buff trackers",
          ACCESS(diagnostics, system_buffs), system_trackers, Timing::Live,
          "Record changes to active Beam Amplifiers and Mantis buffs in the mod log while their trackers are enabled.",
          [] { spdlog::info("[Diagnostics] system_buffs={}", Config::Get().diagnostics.system_buffs); });

#undef BOOL
#undef FLOAT
#undef INT
#undef ACCESS

  Choice(
      catalog, "community_mod.travel", "ui", "auto_confirm_instant_warp", "Instant warp auto-confirm", 0,
      [] { return int(Config::Get().ui.auto_confirm_instant_warp); },
      [](int value) {
        Config::Get().ui.auto_confirm_instant_warp = static_cast<InstantWarpConfirmation>(value);
        return true;
      },
      Owner("InstantWarp"), Timing::Live, "Choose whether the selected warp or jump route is confirmed automatically.",
      {"Ask", "Warp", "Jump"}, {"none", "warp", "jump"});

  constexpr std::array<const char*, 4> overlay_keys{"galaxy_overlay_default", "galaxy_overlay_mining",
                                                    "galaxy_overlay_hostiles", "galaxy_overlay_hazards"};
  constexpr std::array<const char*, 4> overlay_labels{"Default (system names)", "Mining", "Hostiles", "Hazards"};
  for (const int index : {0, 2, 1, 3}) {
    auto definition = MakeConfigDefinition<bool>(
        "graphics", overlay_keys[index], overlay_labels[index], index == 0,
        [index] { return Config::Get().graphics.galaxy_overlays[index]; },
        [index](bool value) {
          galaxy_controls::SetOverlay(index, value);
          return Config::Get().graphics.galaxy_overlays[index] == value;
        },
        galaxy_controls::LabelsAvailable, Timing::Live, "Removing the last overlay restores Default.");
    // SetOverlay owns all affected flags and their registered-key saves, including the fallback Default flag.
    definition.persist = {};
    catalog.AddBoolean("community_mod.galaxy", *Keep<BooleanSetting>(std::move(definition)),
                       [] { return Config::Get().graphics.galaxy_multi_select; });
  }
  for (const bool minor : {false, true}) {
    auto profile = [minor](auto& config) -> auto& {
      return minor ? config.graphics.galaxy_label_minor : config.graphics.galaxy_label_major;
    };
    Choice(
        catalog, "community_mod.galaxy", "graphics", minor ? "galaxy_label_minor_detail" : "galaxy_label_major_detail",
        minor ? "Minor system labels" : "Major system labels", 0,
        [profile] { return int(profile(Config::Get()).mode); },
        [profile](int value) {
          profile(Config::Get()).mode = static_cast<galaxy_controls::ZoomMode>(value);
          galaxy_controls::Refresh();
          return true;
        },
        galaxy_controls::LabelsAvailable, Timing::Live, "Choose when Galaxy system labels are visible.",
        {"Native", "Always", "Threshold"}, {"native", "always", "threshold"});
    Number<float>(
        catalog, "community_mod.galaxy", "graphics",
        minor ? "galaxy_label_minor_threshold" : "galaxy_label_major_threshold",
        minor ? "Minor label zoom threshold" : "Major label zoom threshold",
        [profile](auto& config) -> auto& { return profile(config).threshold; }, galaxy_controls::LabelsAvailable,
        Timing::Live, "Zoom threshold from zero to one for Galaxy system labels.", "ratio", 0, 1, 1, .01f, {},
        [profile] {
          return galaxy_controls::LabelsAvailable()
                 && profile(Config::Get()).mode == galaxy_controls::ZoomMode::Threshold;
        });
  }
  struct LabelProfileControl {
    const char*       detail_key;
    const char*       threshold_key;
    const char*       detail_label;
    const char*       threshold_label;
    const char*       owner;
    FleetLabelProfile Config::Graphics::* profile;
  };
  for (const auto& item : std::initializer_list<LabelProfileControl>{
           {"zoom_label_player_detail", "zoom_label_player_threshold", "Player label detail", "Player detail threshold",
            "FleetLabels", &Config::Graphics::zoom_label_player},
           {"zoom_label_non_player_detail", "zoom_label_non_player_threshold", "Non-player label detail",
            "Non-player detail threshold", "FleetLabels", &Config::Graphics::zoom_label_non_player},
           {"zoom_label_base_detail", "zoom_label_base_threshold", "Player base label detail",
            "Player base detail threshold", "BaseLabels", &Config::Graphics::zoom_label_base}}) {
    auto       profile = [member = item.profile](auto& config) -> auto& { return config.graphics.*member; };
    const auto owner   = Owner(item.owner);
    Choice(
        catalog, "community_mod.labels", "graphics", item.detail_key, item.detail_label,
        int(profile(Defaults()).detail), [profile] { return int(profile(Config::Get()).detail); },
        [profile](int value) {
          profile(Config::Get()).detail = static_cast<FleetLabelDetail>(value);
          RefreshFleetLabelControls();
          return true;
        },
        owner, Timing::Live,
        item.profile == &Config::Graphics::zoom_label_base
            ? "Control player base level and diplomacy badges. Full names remain close-up."
            : "Choose the information shown on system fleet labels.",
        {"Native", "Expanded", "Compact", "Threshold"}, {"native", "expanded", "compact", "threshold"});
    Number<float>(
        catalog, "community_mod.labels", "graphics", item.threshold_key, item.threshold_label,
        [profile](auto& config) -> auto& { return profile(config).zoom_threshold; }, owner, Timing::Live,
        "Threshold label-detail ratio from zero to one: zero stays compact, one stays expanded.", "ratio", 0, 1, 1,
        .01f,
        [profile](float value) {
          profile(Config::Get()).zoom_threshold = value;
          RefreshFleetLabelControls();
          return true;
        },
        [profile, owner] { return owner() && profile(Config::Get()).detail == FleetLabelDetail::kThreshold; });
  }
  struct Hud {
    const char*          key;
    const char*          label;
    MissionHudVisibility Config::Ui::* value;
  };
  for (const auto& item :
       std::initializer_list<Hud>{{"hud_q_trials", "Q's Trials", &Config::Ui::hud_q_trials},
                                  {"hud_field_training", "Field Training", &Config::Ui::hud_field_training},
                                  {"hud_outposts", "Outposts", &Config::Ui::hud_outposts},
                                  {"hud_missions", "Missions", &Config::Ui::hud_missions}})
    Choice(
        catalog, "community_mod.hud", "ui", item.key, item.label, int(Defaults().ui.*item.value),
        [item] { return int(Config::Get().ui.*item.value); },
        [item](int value) {
          if (!mission_hud::CanChange())
            return false;
          Config::Get().ui.*item.value = static_cast<MissionHudVisibility>(value);
          mission_hud::Refresh();
          return true;
        },
        mission_hud::Available, Timing::Live, "Choose when this HUD button is visible.", {"Auto", "Always", "Never"},
        {"auto", "always", "never"});

  static constexpr std::array faction_names{"federation", "klingon", "romulan"};
  const auto                  faction_text = [](int mask) {
    if (!mask)
      return std::string("none");
    if (mask == 7)
      return std::string{}; // Source blank retains native/all claiming.
    std::string text;
    for (int i = 0; i < 3; ++i)
      if (mask & (1 << i)) {
        if (!text.empty())
          text += ", ";
        text += faction_names[i];
      }
    return text;
  };
  auto factions = MakeConfigDefinition<int>(
      "ui", "daily_bulk_claim_factions", "Daily bulk-claim factions", 7,
      [] {
        if (Config::Get().ui.daily_bulk_claim_factions.empty())
          return 7;
        int mask = 0;
        for (int i = 0; i < 3; ++i)
          if (std::ranges::find(Config::Get().ui.daily_bulk_claim_factions, faction_names[i])
              != Config::Get().ui.daily_bulk_claim_factions.end())
            mask |= 1 << i;
        return mask;
      },
      [faction_text](int mask) {
        std::vector<std::string> values;
        if (!ParseFactionFilter(faction_text(mask), values))
          return false;
        Config::Get().ui.daily_bulk_claim_factions = std::move(values);
        return true;
      },
      Owner("DailyClaimFilter"), Timing::ReopenView, "Select faction dailies to include in bulk claims.", "",
      [faction_text](int mask) -> config_edit::Value { return faction_text(mask); });
  catalog.AddChoice("community_mod.claims",
                    *Keep<ChoiceSetting>(std::move(factions),
                                         std::vector<std::string>{"Federation", "Klingon", "Romulan"},
                                         ChoiceMode::Multiple));

  struct RouteFilter {
    const char* key;
    const char* label;
    ShipFilter Config::Ui::* member;
  };
  for (const auto& filter :
       {RouteFilter{"instant_warp_auto_jump", "Always jump with these ships", &Config::Ui::instant_warp_auto_jump},
        RouteFilter{"instant_warp_auto_warp", "Always warp with these ships", &Config::Ui::instant_warp_auto_warp},
        RouteFilter{"instant_warp_always_ask", "Always ask for these ships", &Config::Ui::instant_warp_always_ask}}) {
    auto setting = Keep<ValueSetting<std::string>>(MakeConfigDefinition<std::string>(
        "ui", filter.key, filter.label, FormatShipFilter(Defaults().ui.*filter.member),
        [filter] { return FormatShipFilter(Config::Get().ui.*filter.member); },
        [filter](const std::string& text) {
          ShipFilter value;
          if (!ParseShipFilter(text, value))
            return false;
          Config::Get().ui.*filter.member = std::move(value);
          return true;
        },
        Owner("InstantWarp"), Timing::ReopenView,
        "Choose confirmation rules for fleet management using comma-separated ship names, or * for every ship. "
        "Always ask wins, then jump, then warp, then the travel time rule and the default."));
    ExactText(catalog, "community_mod.travel", setting, [](std::string_view text) -> std::optional<std::string> {
      ShipFilter value;
      return ParseShipFilter(text, value) ? std::optional{FormatShipFilter(value)} : std::nullopt;
    });
  }
  for (const bool notify : {false, true}) {
    if (notify && !*desktop_page)
      continue;
    auto setting = Keep<ValueSetting<std::string>>(MakeConfigDefinition<std::string>(
        "ui", notify ? "notify_banner_types" : "disabled_banner_types",
        notify ? "Banners allowed to notify" : "Hidden banner types", "",
        [notify] {
          return FormatBannerFilter(notify ? Config::Get().ui.notify_banner_types
                                           : Config::Get().ui.disabled_banner_types);
        },
        [notify](const std::string& text) {
          std::vector<int> types;
          if (!ParseBannerFilter(text, types))
            return false;
#if __APPLE__
          if (notify && Config::Get().ui.notify_banner_types != types)
            mac_banners::Invalidate();
#endif
          (notify ? Config::Get().ui.notify_banner_types : Config::Get().ui.disabled_banner_types) = std::move(types);
          return true;
        },
        Owner("Toasts"), Timing::Live,
        "Comma-separated banner names from the English example configuration, or All. Unknown names are rejected. "
        "Hiding a banner does not independently disable sound or desktop notifications."));
    const auto page = notify ? desktop_page : "community_mod.notifications.hidden";
    ExactText(catalog, page, setting, [](std::string_view text) -> std::optional<std::string> {
      std::vector<int> types;
      return ParseBannerFilter(text, types) ? std::optional{FormatBannerFilter(types)} : std::nullopt;
    });
  }
}

std::span<const ConfigNumberControl> ConfigNumberControls()
{ return numbers; }
} // namespace mod_settings

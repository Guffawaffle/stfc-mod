// Exercise the same mutation helpers as native shortcuts through the real
// registered writer/editor and a fixture-owned file; no Unity or account state.
#include "config_save.h"
#include "config_save_fixture.h"
#include "runtime_config_writer.h"
#include "runtime_reload.h"
#include "settings/basic_gameplay_settings.h"

#include <bit>
#include <cassert>
#include <chrono>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <string_view>
#include <thread>
#include <type_traits>

using namespace std::chrono_literals;
using config_edit::Value;
namespace
{
std::optional<Value> Initial(const toml::table& input, const gameplay_settings::Key& key)
{
  const auto node = input[key.section][key.name];
  if (node.is_boolean())
    return *node.value<bool>();
  if (node.is_string())
    return *node.value<std::string>();
  if (node.is_integer())
    return *node.value<std::int64_t>();
  if (node.is_floating_point())
    return *node.value<double>();
  return {};
}
void Drain(config_edit::RuntimeConfigWriter& writer)
{
  writer.Stop(false);
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  while (!writer.PollStopped()) {
    assert(std::chrono::steady_clock::now() < deadline);
    std::this_thread::sleep_for(1ms);
  }
}
} // namespace
int main()
{
  ConfigSaveFixtureDirectory directory;
  const auto                 path     = directory.Root() / "settings.toml";
  const std::string          original = "# SYNTHETIC primary: keep comments and unknown data\n"
                                        "[control]\nhotkeys_enabled = true # switch\n"
                                        "[ui]\nauto_confirm_instant_warp = 'none' # travel\n"
                                        "[graphics]\nui_scale = 0.6 # exact native action\ndefault_system_zoom = 1750.0\n"
                                        "ui_scale_viewer = 1.2 # legacy preference\n"
                                        "[unrelated.plugin]\nunknown = 'keep me'\n";
  {
    std::ofstream file(path, std::ios::binary);
    file << original;
  }
  const auto                                    startup = toml::parse(original);
  config_edit::RuntimeConfigWriter              writer(path);
  std::set<std::pair<std::string, std::string>> registered;
  assert(gameplay_settings::RegisterKeys([&](const gameplay_settings::Key& key) {
    assert(registered.emplace(key.section, key.name).second);
    return writer.Register(key.section, key.name, Initial(startup, key));
  }));
  assert(registered.size() == 23);
  assert(registered.contains({"graphics", "ui_scale_menu"}));
  assert(registered.contains({"graphics", "ui_scale_side_chat"}));
  assert(registered.contains({"graphics", "ui_scale_ship_icon"}));
  assert(registered.contains({"graphics", "ui_scale_ship_label"}));
  assert(!registered.contains({"graphics", "ui_scale_viewer"}));
  const auto& menu_definition = gameplay_settings::scales.at(static_cast<std::size_t>(gameplay_settings::Scale::Menu));
  assert(std::string_view(menu_definition.identity.section) == "graphics"
         && std::string_view(menu_definition.identity.name) == "ui_scale_menu"
         && menu_definition.identity.delay == 250ms);
  assert(writer.Submit("graphics", "not_registered", 1.0) == 0);
  std::map<std::pair<std::string, std::string>, Value> desired;
  std::size_t                                          submissions = 0;
  auto                                                 submit = [&](const gameplay_settings::Key& key, Value value) {
    desired.insert_or_assign({key.section, key.name}, value);
    assert(writer.Submit(key.section, key.name, std::move(value), key.delay));
    ++submissions;
  };
  bool enabled = true;
  gameplay_settings::SetBoolean(enabled, false, gameplay_settings::Boolean::Hotkeys, submit);
  assert(!enabled);
  for (std::size_t i = 1; i < gameplay_settings::booleans.size(); ++i) {
    bool value = false;
    gameplay_settings::ToggleBoolean(value, static_cast<gameplay_settings::Boolean>(i), submit);
    assert(value);
  }

  float      native        = 0.0f;
  const auto before_native = submissions;
  assert(!gameplay_settings::AdjustScale(native, 0.05f, true, gameplay_settings::Scale::Interface, submit).applied);
  assert(!gameplay_settings::AdjustScale(native, 0.05f, true, gameplay_settings::Scale::Menu, submit).applied);
  assert(native == 0 && submissions == before_native);
  auto ship = gameplay_settings::AdjustScale(native, 0.05f, true, gameplay_settings::Scale::Ship, submit);
  assert(ship.applied && native == 0.1f); // Ship zero does not share the native-scale exemption.
  float ui = 1.95f, model = 19.99f;
  assert(gameplay_settings::AdjustScale(ui, 0.2f, true, gameplay_settings::Scale::Interface, submit).value == 2.0f);
  assert(gameplay_settings::AdjustScale(model, 0.2f, true, gameplay_settings::Scale::Ship, submit).value == 20.0f);
  assert(gameplay_settings::AdjustScale(model, 100.0f, false, gameplay_settings::Scale::Ship, submit).value == 1.0f);
  assert(gameplay_settings::AdjustScale(model, 100.0f, false, gameplay_settings::Scale::Ship, submit).value == 0.1f);
  float menu = 0.6f;
  assert(gameplay_settings::AdjustScale(menu, 0.2f, true, gameplay_settings::Scale::Menu, submit).value == 0.8f);
  assert(desired.at({"graphics", "ui_scale_menu"}) == Value{0.8});
  float label = 1.0f;
  assert(gameplay_settings::AdjustScale(label, 0.25f, true, gameplay_settings::Scale::ShipLabel, submit).value == 1.25f);
  assert(desired.at({"graphics", "ui_scale_ship_label"}) == Value{1.25});
  for (const auto [option, maximum] :
       {std::pair{gameplay_settings::Scale::Interface, 2.0f}, std::pair{gameplay_settings::Scale::Ship, 20.0f},
        std::pair{gameplay_settings::Scale::Menu, 2.0f}}) {
    const auto infinity = std::numeric_limits<float>::infinity();
    const auto nan      = std::numeric_limits<float>::quiet_NaN();
    for (const auto up : {false, true}) {
      for (const auto step : {nan, infinity, -infinity, -0.05f, 0.0f}) {
        float      value  = 1.2f;
        const auto before = submissions;
        const auto change = gameplay_settings::AdjustScale(value, step, up, option, submit);
        assert(!change.applied && value == 1.2f && change.value == 1.2f && submissions == before);
      }
      for (const auto initial : {nan, infinity, -infinity}) {
        auto       value  = initial;
        const auto before = submissions;
        const auto change =
            gameplay_settings::AdjustScale(value, std::numeric_limits<float>::max(), up, option, submit);
        assert(!change.applied && std::bit_cast<uint32_t>(value) == std::bit_cast<uint32_t>(initial)
               && submissions == before);
      }
    }
    {
      auto       value  = std::numeric_limits<float>::max();
      const auto before = submissions;
      const auto change = gameplay_settings::AdjustScale(value, value, true, option, submit);
      assert(!change.applied && value == std::numeric_limits<float>::max() && submissions == before);
    }
    for (const auto [initial, up] : {std::pair{maximum, true}, std::pair{0.1f, false}, std::pair{maximum + 1.25f, true},
                                     std::pair{0.05f, false}}) {
      auto       value  = initial;
      const auto before = submissions;
      const auto change = gameplay_settings::AdjustScale(value, 0.05f, up, option, submit);
      assert(!change.applied && value == initial && change.value == initial && submissions == before);
    }
    for (const auto [initial, up] : {std::pair{maximum + 1.25f, false}, std::pair{0.05f, true}}) {
      const auto tiny_step = up ? 1e-12f : 1e-8f;
      for (const auto step : {0.0f, tiny_step}) {
        auto       value  = initial;
        const auto before = submissions;
        const auto change = gameplay_settings::AdjustScale(value, step, up, option, submit);
        assert(!change.applied && value == initial && change.value == initial && submissions == before);
      }
    }
  }
  menu                         = 1.95f;
  const auto before_menu_limit = submissions;
  const auto menu_limit = gameplay_settings::AdjustScale(menu, 0.05f, true, gameplay_settings::Scale::Menu, submit);
  assert(menu_limit.applied && menu == 2.0f && submissions == before_menu_limit + 1);

  // Preserve the off-grid step until it reaches 100%. Each adjacent step away from 100% can be undone in one press.
  constexpr float stored_step = 0.1999999881f;
  float           off_grid    = 0.6999999f;
  const auto      partial =
      gameplay_settings::AdjustScale(off_grid, stored_step, true, gameplay_settings::Scale::Ship, submit);
  assert(partial.applied && off_grid == 0.6999999f + stored_step && off_grid < 1.0f);
  assert(gameplay_settings::AdjustScale(off_grid, stored_step, true, gameplay_settings::Scale::Ship, submit).applied
         && off_grid == 1.0f);
  off_grid = 0.87999994f;
  const auto upper_crossing =
      gameplay_settings::AdjustScale(off_grid, stored_step, true, gameplay_settings::Scale::Ship, submit);
  assert(upper_crossing.applied && upper_crossing.requested > 1.0f && off_grid == 1.0f);
  off_grid = 1.1200001f;
  const auto lower_crossing =
      gameplay_settings::AdjustScale(off_grid, stored_step, false, gameplay_settings::Scale::Ship, submit);
  assert(lower_crossing.applied && lower_crossing.requested < 1.0f && off_grid == 1.0f);
  assert(desired.at({"graphics", "ui_scale_ship"}) == Value{1.0});

  for (std::size_t i = 0; i < gameplay_settings::scales.size(); ++i) {
    const auto      option    = static_cast<gameplay_settings::Scale>(i);
    const auto      save      = [](const gameplay_settings::Key&, double) {};
    constexpr float increment = 0.05f;
    for (const bool up : {false, true}) {
      float value = 1.0f;
      assert(gameplay_settings::AdjustScale(value, increment, up, option, save).applied);
      assert(value == 1.0f + (up ? increment : -increment));
      assert(gameplay_settings::AdjustScale(value, increment, !up, option, save).applied && value == 1.0f);
      // A previously saved float can be a rounding unit farther from 100% than an exact nominal step.
      const auto drift = 2.0f * std::numeric_limits<float>::epsilon();
      value            = 1.0f + (up ? -increment - drift : increment + drift);
      const auto near  = gameplay_settings::AdjustScale(value, increment, up, option, save);
      assert(near.applied && (up ? near.requested < 1.0f : near.requested > 1.0f) && value == 1.0f);
    }
  }
  // The native consumer separately asserts its actual enum has this ordering.
  int mode = 0;
  assert(gameplay_settings::CycleWarp(mode, submit) && mode == 1);
  assert(gameplay_settings::CycleWarp(mode, submit) && mode == 2);
  assert(gameplay_settings::CycleWarp(mode, submit) && mode == 0);
  assert(gameplay_settings::CycleWarp(mode, submit) && mode == 1);
  float      zoom     = 0.0f;
  const auto observed = gameplay_settings::CurrentZoom(30.0f, 10.0f, 110.0f, 5000.0f);
  assert(observed == 1000.0f);
  assert(gameplay_settings::QualifiedCurrentZoom(30.0f, 10.0f, 110.0f, 5000.0f) == observed);
  assert(gameplay_settings::QualifiedCurrentZoom(10.0f, 10.0f, 110.0f, 5000.0f) == 0.0f);
  assert(gameplay_settings::QualifiedZoomDistance(1000.0f, 10.0f, 110.0f, 5000.0f) == 30.0f);
  assert(gameplay_settings::QualifiedZoomDistance(0.0f, 10.0f, 110.0f, 5000.0f) == 10.0f);
  // Qualification preserves finite observations above the reference maximum;
  // it neither invents a zero nor silently clamps an explicitly supplied value.
  assert(gameplay_settings::QualifiedCurrentZoom(210.0f, 10.0f, 110.0f, 5000.0f) == 10000.0f);
  assert(gameplay_settings::QualifiedZoomDistance(10000.0f, 10.0f, 110.0f, 5000.0f) == 210.0f);
  const auto infinity = std::numeric_limits<float>::infinity();
  const auto nan      = std::numeric_limits<float>::quiet_NaN();
  for (const auto maximum : {10.0f, 9.0f, infinity, nan}) {
    assert(!gameplay_settings::QualifiedCurrentZoom(30.0f, 10.0f, maximum, 5000.0f));
    assert(!gameplay_settings::QualifiedZoomDistance(1000.0f, 10.0f, maximum, 5000.0f));
  }
  for (const auto configured : {0.0f, -1.0f, infinity, nan}) {
    assert(!gameplay_settings::QualifiedCurrentZoom(30.0f, 10.0f, 110.0f, configured));
    assert(!gameplay_settings::QualifiedZoomDistance(1000.0f, 10.0f, 110.0f, configured));
  }
  assert(!gameplay_settings::QualifiedCurrentZoom(infinity, 10.0f, 110.0f, 5000.0f));
  assert(!gameplay_settings::QualifiedZoomDistance(nan, 10.0f, 110.0f, 5000.0f));
  const auto largest = std::numeric_limits<float>::max();
  assert(!gameplay_settings::QualifiedCurrentZoom(0.0f, -largest, largest, 5000.0f));
  assert(!gameplay_settings::QualifiedZoomDistance(largest, 0.0f, largest, 1.0f));
  for (std::size_t i = 0; i < gameplay_settings::zooms.size(); ++i)
    gameplay_settings::StoreZoom(zoom, observed + static_cast<float>(i), static_cast<gameplay_settings::Zoom>(i),
                                 submit);
  Drain(writer);
  assert(!writer.HasFailures());
  auto text  = ReadConfigText(path);
  auto saved = toml::parse(text);
  assert(text.starts_with("# SYNTHETIC primary: keep comments and unknown data\n"));
  assert(text.find("# switch") != text.npos && text.find("# travel") != text.npos);
  assert(text.find("ui_scale_ship = 1.0") != text.npos && saved["graphics"]["ui_scale_ship"].value<float>() == 1.0f);
  assert(text.find("ui_scale_viewer = 1.2 # legacy preference") != text.npos);
  assert(saved["unrelated"]["plugin"]["unknown"].value<std::string>() == "keep me");
  for (const auto& [key, value] : desired) {
    const auto status = writer.GetStatus(key.first, key.second);
    assert(!status.pending && status.subject == value
           && (status.outcome == config_edit::Outcome::Saved || status.outcome == config_edit::Outcome::AlreadySaved));
    std::visit(
        [&](const auto& expected) {
          using T = std::decay_t<decltype(expected)>;
          assert(saved[key.first][key.second].value<T>() == expected);
        },
        value);
  }

  // Real repeated same-key saves must track the canonical TOML double, not
  // the widened float that would conflict with our own previous short token.
  const auto number_path = directory.Root() / "float-values.toml";
  ReplaceConfigText(number_path, "[graphics]\nthreshold = 0.5 # keep\n[unrelated]\nvalue = 'untouched'\n");
  config_edit::RuntimeConfigWriter number_writer(number_path);
  assert(number_writer.Register("graphics", "threshold", Value{0.5}));
  bool first_number = true;
  for (const auto [value, token] :
       std::initializer_list<std::pair<float, const char*>>{{.55f, "0.55"},
                                                            {.7f, "0.7"},
                                                            {.26f, "0.26"},
                                                            {.1234567f, "0.1234567"},
                                                            {std::numeric_limits<float>::denorm_min(), nullptr},
                                                            {std::numeric_limits<float>::max(), nullptr},
                                                            {-0.0f, "-0.0"},
                                                            {.55f, "0.55"},
                                                            {.55f, "0.55"},
                                                            {.7f, "0.7"}}) {
    if (!first_number)
      assert(number_writer.Resume());
    first_number = false;
    assert(number_writer.Submit("graphics", "threshold", config_number::ForToml(value)));
    Drain(number_writer);
    assert(!number_writer.HasFailures());
    const auto number_text = ReadConfigText(number_path);
    const auto number_file = toml::parse(number_text);
    const auto restored    = number_file["graphics"]["threshold"].value<float>();
    assert(restored && std::bit_cast<uint32_t>(*restored) == std::bit_cast<uint32_t>(value));
    const auto status = number_writer.GetStatus("graphics", "threshold");
    assert(status.outcome == config_edit::Outcome::Saved || status.outcome == config_edit::Outcome::AlreadySaved);
    if (token)
      assert(number_text.find(std::string("threshold = ") + token + " # keep") != number_text.npos);
    assert(number_file["unrelated"]["value"].value<std::string>() == "untouched");
  }
  const auto        before_external_number = ReadConfigText(number_path);
  const std::string external_number = "[graphics]\nthreshold = 0.45 # external\n[unrelated]\nvalue = 'untouched'\n";
  assert(ReplaceConfigText(number_path, external_number, before_external_number));
  assert(number_writer.Resume());
  assert(number_writer.Submit("graphics", "threshold", config_number::ForToml(.26f)));
  Drain(number_writer);
  assert(number_writer.GetStatus("graphics", "threshold").outcome == config_edit::Outcome::Conflict);
  assert(ReadConfigText(number_path) == external_number);

  // Ctrl-Q uses this same registered boolean path in both directions, without
  // changing its native recovery-reset action. Wait for real save receipts.
  assert(writer.Resume());
  bool queue_enabled = true;
  gameplay_settings::ToggleBoolean(queue_enabled, gameplay_settings::Boolean::Queue, submit);
  Drain(writer);
  assert(!queue_enabled && toml::parse(ReadConfigText(path))["control"]["queue_enabled"].value<bool>() == false);
  assert(writer.GetStatus("control", "queue_enabled").outcome == config_edit::Outcome::Saved);
  assert(writer.Resume());
  gameplay_settings::ToggleBoolean(queue_enabled, gameplay_settings::Boolean::Queue, submit);
  Drain(writer);
  assert(queue_enabled && toml::parse(ReadConfigText(path))["control"]["queue_enabled"].value<bool>() == true);
  text  = ReadConfigText(path);
  saved = toml::parse(text);

  // The water preference uses the same preserving Boolean writer. A saved
  // choice is not confirmation that any native renderer has changed.
  bool hide_water = true; // The registration loop above saved the absent key as true.
  assert(saved["graphics"]["hide_haven_water"].value<bool>() == true);
  for (const bool desired_water : {false, true}) {
    assert(writer.Resume());
    gameplay_settings::SetBoolean(hide_water, desired_water, gameplay_settings::Boolean::HideHavenWater, submit);
    Drain(writer);
    const auto outcome = writer.GetStatus("graphics", "hide_haven_water").outcome;
    assert(hide_water == desired_water && outcome == config_edit::Outcome::Saved);
    text  = ReadConfigText(path);
    saved = toml::parse(text);
    assert(saved["graphics"]["hide_haven_water"].value<bool>() == desired_water);
    assert(text.find("# switch") != text.npos
           && saved["unrelated"]["plugin"]["unknown"].value<std::string>() == "keep me");
  }

  // Automatic preset selection remains a nonpersistent live intent. The real
  // native RetainSessionIntent boundary is independently covered by its fixture.
  runtime_config::ReloadSnapshot session;
  const auto                     before_session = submissions;
  gameplay_settings::UsePresetAsDefault(zoom, 4321.125f, [&](const gameplay_settings::Key& key, double value) {
    session.push_back({key.section, key.name, value});
  });
  assert(submissions == before_session && ReadConfigText(path) == text && !writer.HasFailures());
  runtime_config::ApplyReloadSnapshot(saved, session);
  assert(saved["graphics"]["default_system_zoom"].value<double>() == config_number::ForToml(zoom));
  assert(toml::parse(text)["graphics"]["default_system_zoom"].value<double>() != config_number::ForToml(zoom));

  // A repeated registration must never rebase over an intervening external edit.
  assert(writer.Resume());
  auto       external = text;
  const auto ui_value = external.find("ui_scale = 2.0");
  assert(ui_value != std::string::npos);
  external.replace(ui_value, std::string("ui_scale = 2.0").size(), "ui_scale = 1.9");
  assert(ReplaceConfigText(path, external, text));
  const auto reparsed = toml::parse(external);
  assert(gameplay_settings::RegisterKeys([&](const gameplay_settings::Key& key) {
    return writer.Register(key.section, key.name, Initial(reparsed, key));
  }));
  gameplay_settings::AdjustScale(ui, 0.05f, false, gameplay_settings::Scale::Interface, submit);
  Drain(writer);
  assert(writer.GetStatus("graphics", "ui_scale").outcome == config_edit::Outcome::Conflict);
  assert(ReadConfigText(path) == external);
  // A missing key is not an observed false. External deletion conflicts with
  // the acknowledged true value, while the live false can survive a reload.
  auto       removed    = external;
  const auto queue_line = removed.find("queue_enabled = true");
  assert(queue_line != std::string::npos);
  const auto queue_end = removed.find('\n', queue_line);
  removed.erase(queue_line, queue_end == std::string::npos ? std::string::npos : queue_end - queue_line + 1);
  assert(ReplaceConfigText(path, removed, external));
  assert(writer.Resume());
  gameplay_settings::ToggleBoolean(queue_enabled, gameplay_settings::Boolean::Queue, submit);
  Drain(writer);
  assert(!queue_enabled && writer.GetStatus("control", "queue_enabled").outcome == config_edit::Outcome::Conflict);
  assert(ReadConfigText(path) == removed);
  auto reloaded = toml::parse(removed);
  assert(!reloaded["control"]["queue_enabled"]);
  runtime_config::ApplyReloadSnapshot(reloaded, {{"control", "queue_enabled", queue_enabled}});
  assert(reloaded["control"]["queue_enabled"].value<bool>() == false);

  // External removal of the new key is unavailable, not a false baseline.
  auto       water_removed = removed;
  const auto water_line    = water_removed.find("hide_haven_water = true");
  assert(water_line != std::string::npos);
  const auto water_end = water_removed.find('\n', water_line);
  water_removed.erase(water_line, water_end == std::string::npos ? std::string::npos : water_end - water_line + 1);
  assert(ReplaceConfigText(path, water_removed, removed));
  assert(writer.Resume());
  gameplay_settings::SetBoolean(hide_water, false, gameplay_settings::Boolean::HideHavenWater, submit);
  Drain(writer);
  assert(!hide_water && writer.GetStatus("graphics", "hide_haven_water").outcome == config_edit::Outcome::Conflict);
  assert(ReadConfigText(path) == water_removed);
  reloaded = toml::parse(water_removed);
  assert(!reloaded["graphics"]["hide_haven_water"]);
  runtime_config::ApplyReloadSnapshot(reloaded, {{"graphics", "hide_haven_water", hide_water}});
  assert(reloaded["graphics"]["hide_haven_water"].value<bool>() == false);
  std::cout << "Gameplay settings: registered native mutations, exact values, session-only zoom and preserving writer "
               "passed\n";
}

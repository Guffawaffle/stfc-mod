// Pure overlay over the existing TOML model. No file, worker, game or runtime state is consulted.
#include "runtime_reload.h"

#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <tuple>

namespace
{
void Check(bool condition, const char* message)
{
  if (!condition)
    throw std::runtime_error(message);
}
void Refused(toml::table input, const runtime_config::ReloadSnapshot& snapshot)
{
  const auto before   = input;
  bool       rejected = false;
  try {
    runtime_config::ApplyReloadSnapshot(input, snapshot);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  Check(rejected && input == before, "invalid snapshot mutated its candidate or was accepted");
}

void ProtectedValues()
{
  auto                                 input     = toml::parse(R"(
    [ui]
    show_player_cargo = true
    label = 'external'
    [graphics]
    ui_scale = 0.5
    [unrelated]
    value = 'external change should flow'
    [[unrelated.items]]
    name = 'preserved array of tables'
  )");
  const auto                           original  = input;
  const auto                           unrelated = *input.get_as<toml::table>("unrelated");
  const runtime_config::ReloadSnapshot protected_values{
      {"ui", "show_player_cargo", false},
      {"ui", "label", std::string{}},
      {"graphics", "ui_scale", 0.0},
      {"new", "count", std::numeric_limits<std::int64_t>::max()},
      {"new", "minimum", std::numeric_limits<std::int64_t>::min()},
  };
  runtime_config::ApplyReloadSnapshot(input, protected_values);
  Check(input["ui"]["show_player_cargo"].value<bool>() == false, "false was treated as missing");
  Check(input["ui"]["label"].value<std::string>() == "", "empty string was treated as missing");
  Check(input["graphics"]["ui_scale"].value<double>() == 0.0, "zero was treated as missing");
  Check(input["new"]["count"].value<std::int64_t>() == std::numeric_limits<std::int64_t>::max()
            && input["new"]["minimum"].value<std::int64_t>() == std::numeric_limits<std::int64_t>::min(),
        "integer observations lost precision");
  Check(*input.get_as<toml::table>("unrelated") == unrelated, "overlay changed unrelated source values");
  auto unprotected = original;
  runtime_config::ApplyReloadSnapshot(unprotected, {});
  Check(unprotected == original, "empty protection altered external settings");
  runtime_config::ApplyReloadSnapshot(input, protected_values);
  Check(*input.get_as<toml::table>("unrelated") == unrelated, "repeated overlay altered unrelated values");
}

void LiteralSegments()
{
  const std::string section = "ui.\xc3\xa9", key = "e\xcc\x81.mode";
  toml::table       input;
  runtime_config::ApplyReloadSnapshot(input, {{section, key, std::string("owned value")}});
  Check(input[section][key].value<std::string>() == "owned value", "literal Unicode/dotted identity changed");
  Check(!input.contains("ui"), "literal section was incorrectly split into a hierarchy");
  auto next = input;
  runtime_config::ApplyReloadSnapshot(next, {{section, key, std::string("later requested value")}});
  Check(input[section][key].value<std::string>() == "owned value", "an earlier snapshot was not independently owned");
}

void InvalidSnapshots()
{
  const auto input = toml::parse("[ui]\nvalue = 1\nnot_table = false\n");
  Refused(input, {{"ui", "value", std::int64_t{2}}, {"ui", "value", std::int64_t{3}}});
  Refused(input, {{"", "value", true}});
  Refused(input, {{"ui", "", true}});
  Refused(toml::parse("ui = false\n"), {{"ui", "value", true}});
  for (const double value : {std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(),
                             std::numeric_limits<double>::quiet_NaN()})
    Refused(input, {{"ui", "first", true}, {"ui", "value", value}});
}

void ConditionalFilePrecedence()
{
  for (const auto& [raw_text, temporary, replacement] :
       std::initializer_list<std::tuple<const char*, runtime_config::ReloadScalar, const char*>>{
           {"[ui]\nvalue = true\n", false, "[ui]\nvalue = false\n"},
           {"[ui]\nvalue = 1\n", std::int64_t{2}, "[ui]\nvalue = 0\n"},
           {"[ui]\nvalue = 'old'\n", std::string{"temporary"}, "[ui]\nvalue = ''\n"},
           {"[ui]\nvalue = 'F8'\n", std::string{"F9"}, "[ui]\nvalue = 'NONE'\n"}}) {
    const auto                  original = toml::parse(raw_text);
    runtime_config::ReloadValue value{"ui", "value", temporary};
    value.disk_baseline = runtime_config::ReadReloadDiskValue(original, "ui", "value");
    auto unrelated      = original;
    unrelated.insert_or_assign("other", 42);
    runtime_config::ApplyReloadSnapshot(unrelated, {value});
    Check(unrelated["other"].value<int>() == 42, "conditional protection changed unrelated data");
    Check(runtime_config::ReadReloadDiskValue(unrelated, "ui", "value")
              == runtime_config::ReloadDiskScalar(std::optional{temporary}),
          "an unrelated file edit discarded a temporary setting");
    auto       changed  = toml::parse(replacement);
    const auto expected = changed;
    runtime_config::ApplyReloadSnapshot(changed, {value});
    Check(changed == expected, "explicit file value did not win over temporary intent");
    toml::table deleted;
    runtime_config::ApplyReloadSnapshot(deleted, {value});
    Check(deleted.empty(), "an explicit deletion was replaced with a temporary value");
  }
  auto                        nan_raw = toml::parse("[ui]\nvalue = nan\n");
  runtime_config::ReloadValue value{"ui", "value", false};
  value.disk_baseline = runtime_config::ReadReloadDiskValue(nan_raw, "ui", "value");
  runtime_config::ApplyReloadSnapshot(nan_raw, {value});
  Check(nan_raw["ui"]["value"].value<bool>() == false, "unchanged raw NaN was mistaken for a manual edit");
  value.disk_baseline     = runtime_config::ReloadDiskScalar(runtime_config::ReloadScalar{std::int64_t{1}});
  value.owned_file_values = {runtime_config::ReloadScalar{std::int64_t{2}}};
  auto own_write          = toml::parse("[ui]\nvalue = 2\n");
  runtime_config::ApplyReloadSnapshot(own_write, {value});
  Check(own_write["ui"]["value"].value<bool>() == false, "earlier own write erased a temporary intent");
}
} // namespace

int main()
{
  try {
    ProtectedValues();
    LiteralSegments();
    InvalidSnapshots();
    ConditionalFilePrecedence();
    std::cout
        << "Runtime reload overlay passed: owned exact values, literal identities, unrelated data and rejection\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}

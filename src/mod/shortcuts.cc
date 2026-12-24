// Owns the shortcut catalog from shortcuts.def: parsing [shortcuts] into key chords, the live bindings, and
// matching them against this frame's input.

#include "shortcuts.h"
#include "keyboard_layout.h"
#include "settings/shortcut_capture_guard.h"

#include "text.h"

#include <spdlog/spdlog.h>
#include <toml++/toml.h>
#include <unity/input.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
// --- Key names ---

// A key name from the settings file, and its keybind badge text when that differs from the name. The badge font
// has few glyphs, so long names are shortened and the symbols the modifier notation uses are spelled out.
struct KeyName {
  std::string_view name;
  unity::KeyCode   key;
  std::string_view hint = {};
};

constexpr KeyName kKeys[] = {
    {"END", unity::KeyCode::End},
    {"HOME", unity::KeyCode::Home, "HM"},
    {"PGDOWN", unity::KeyCode::PageDown, "PD"},
    {"PGUP", unity::KeyCode::PageUp, "PU"},
    {"DOWN", unity::KeyCode::DownArrow, "DN"},
    {"LEFT", unity::KeyCode::LeftArrow, "LT"},
    {"RIGHT", unity::KeyCode::RightArrow, "RT"},
    {"UP", unity::KeyCode::UpArrow},
    {"BACKSPACE", unity::KeyCode::Backspace, "BS"},
    {"BREAK", unity::KeyCode::Break},
    {"CAPS", unity::KeyCode::CapsLock},
    {"CLEAR", unity::KeyCode::Clear},
    {"DELETE", unity::KeyCode::Delete, "DEL"},
    {"ESCAPE", unity::KeyCode::Escape, "ESC"},
    {"HELP", unity::KeyCode::Help},
    {"INSERT", unity::KeyCode::Insert},
    {"MENU", unity::KeyCode::Menu},
    {"PAUSE", unity::KeyCode::Pause},
    {"PRINT", unity::KeyCode::Print},
    {"RETURN", unity::KeyCode::Return, "ENT"},
    {"SCROLL", unity::KeyCode::ScrollLock},
    {"SYSREQ", unity::KeyCode::SysReq},
    {"TAB", unity::KeyCode::Tab},
    {"MOUSE0", unity::KeyCode::Mouse0, "M0"},
    {"MOUSE1", unity::KeyCode::Mouse1, "M1"},
    {"MOUSE2", unity::KeyCode::Mouse2, "M2"},
    {"MOUSE3", unity::KeyCode::Mouse3, "M3"},
    {"MOUSE4", unity::KeyCode::Mouse4, "M4"},
    {"MOUSE5", unity::KeyCode::Mouse5, "M5"},
    {"MOUSE6", unity::KeyCode::Mouse6, "M6"},
    {"SPACE", unity::KeyCode::Space, "SPC"},
    // Chords are split on '-', so the minus key needs a name.
    {"MINUS", unity::KeyCode::Minus, "-"},
    {"_", unity::KeyCode::Underscore},
    {",", unity::KeyCode::Comma},
    {";", unity::KeyCode::Semicolon},
    {":", unity::KeyCode::Colon},
    {"!", unity::KeyCode::Exclaim, "EXC"},
    {"?", unity::KeyCode::Question},
    {".", unity::KeyCode::Period},
    {"'", unity::KeyCode::Quote},
    {"(", unity::KeyCode::LeftParen},
    {")", unity::KeyCode::RightParen},
    {"[", unity::KeyCode::LeftBracket},
    {"]", unity::KeyCode::RightBracket},
    {"{", unity::KeyCode::LeftCurlyBracket},
    {"}", unity::KeyCode::RightCurlyBracket},
    {"@", unity::KeyCode::At},
    {"*", unity::KeyCode::Asterisk},
    {"/", unity::KeyCode::Slash},
    {"\"", unity::KeyCode::DoubleQuote},
    {"\\", unity::KeyCode::Backslash},
    {"&", unity::KeyCode::Ampersand},
    {"#", unity::KeyCode::Hash, "HSH"},
    {"%", unity::KeyCode::Percent},
    {"`", unity::KeyCode::BackQuote},
    {"^", unity::KeyCode::Caret, "CAR"},
    {"+", unity::KeyCode::Plus, "PLS"},
    {"<", unity::KeyCode::Less},
    {"=", unity::KeyCode::Equals},
    {">", unity::KeyCode::Greater},
    {"~", unity::KeyCode::Tilde},
    {"$", unity::KeyCode::Dollar},
    {"NUMLOCK", unity::KeyCode::Numlock},
    {"KEYDIVIDE", unity::KeyCode::KeypadDivide},
    {"KEYENTER", unity::KeyCode::KeypadEnter},
    {"KEYEQUAL", unity::KeyCode::KeypadEquals},
    {"KEYMINUS", unity::KeyCode::KeypadMinus},
    {"KEYMULTI", unity::KeyCode::KeypadMultiply},
    {"KEYPERIOD", unity::KeyCode::KeypadPeriod},
    {"KEYPLUS", unity::KeyCode::KeypadPlus},
};

// Modifier names. The unsided ones match either side of the keyboard. Badges use AutoHotkey's ASCII notation.
constexpr KeyChord::Modifier kModifiers[] = {
    {"SHIFT", {unity::KeyCode::LeftShift, unity::KeyCode::RightShift}, "+"},
    {"CTRL", {unity::KeyCode::LeftControl, unity::KeyCode::RightControl}, "^"},
    {"ALT", {unity::KeyCode::LeftAlt, unity::KeyCode::RightAlt}, "!"},
    {"APPLE", {unity::KeyCode::LeftApple, unity::KeyCode::RightApple}, "#"},
    {"CMD", {unity::KeyCode::LeftCommand, unity::KeyCode::RightCommand}, "#"},
    {"WIN", {unity::KeyCode::LeftWindows, unity::KeyCode::RightWindows}, "#"},
    {"LSHIFT", {unity::KeyCode::LeftShift, unity::KeyCode::LeftShift}, "<+"},
    {"RSHIFT", {unity::KeyCode::RightShift, unity::KeyCode::RightShift}, ">+"},
    {"LCTRL", {unity::KeyCode::LeftControl, unity::KeyCode::LeftControl}, "<^"},
    {"RCTRL", {unity::KeyCode::RightControl, unity::KeyCode::RightControl}, ">^"},
    {"LALT", {unity::KeyCode::LeftAlt, unity::KeyCode::LeftAlt}, "<!"},
    {"RALT", {unity::KeyCode::RightAlt, unity::KeyCode::RightAlt}, ">!"},
    {"ALTGR", {unity::KeyCode::AltGr, unity::KeyCode::AltGr}, "!"},
    {"LAPPLE", {unity::KeyCode::LeftApple, unity::KeyCode::LeftApple}, "<#"},
    {"LCOM", {unity::KeyCode::LeftCommand, unity::KeyCode::LeftCommand}, "<#"},
    {"LWIN", {unity::KeyCode::LeftWindows, unity::KeyCode::LeftWindows}, "<#"},
    {"RAPPLE", {unity::KeyCode::RightApple, unity::KeyCode::RightApple}, ">#"},
    {"RCOM", {unity::KeyCode::RightCommand, unity::KeyCode::RightCommand}, ">#"},
    {"RWIN", {unity::KeyCode::RightWindows, unity::KeyCode::RightWindows}, ">#"},
};

// Unity assigns contiguous codes to letters, digits, function keys and keypad digits.
std::optional<KeyName> FindKey(std::string_view name)
{
  if (name.size() == 1) {
    const char c = name[0];
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
      return KeyName{name, static_cast<unity::KeyCode>(c >= 'A' ? c + ('a' - 'A') : c)};
  }
  struct Range {
    std::string_view prefix;
    int32_t          first, last;
    unity::KeyCode   key;
  };
  constexpr Range ranges[] = {{"F", 1, 15, unity::KeyCode::F1}, {"KEY", 0, 9, unity::KeyCode::Keypad0}};
  for (const auto& range : ranges) {
    if (!name.starts_with(range.prefix))
      continue;
    const auto digits       = name.substr(range.prefix.size());
    int32_t    number       = 0;
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), number);
    if (error == std::errc{} && end == digits.data() + digits.size() && number >= range.first && number <= range.last
        && digits == std::to_string(number))
      return KeyName{name, static_cast<unity::KeyCode>(std::to_underlying(range.key) + number - range.first)};
  }
  const auto it = std::ranges::find(kKeys, name, &KeyName::name);
  return it == std::end(kKeys) ? std::nullopt : std::optional(*it);
}

std::string DescribeChords(const std::vector<KeyChord>& chords)
{
  std::string text;
  for (const auto& chord : chords)
    text += (text.empty() ? "" : " | ") + chord.Text();
  return text;
}

// --- Matching ---

// The live bindings, replaced whole by Set. Game thread only, like the input they are matched against.
Shortcut::Bindings                 bindings;
mod_settings::ShortcutCaptureGuard capture_guard;
uint64_t                           binding_generation = 0;

const std::vector<KeyChord>& ChordsOf(Action action)
{ return bindings.actions[std::to_underlying(action)]; }

// Keys that completed a binding with modifiers, until released. A plain binding on the same key waits for the
// release, so letting go of CTRL before PGUP does not turn a held CTRL-PGUP into PGUP. At most one entry per key.
std::vector<unity::KeyCode> used_keys;
// A rejected typing key must be released before ordinary shortcuts can use it, even if native UI clears
// text focus later in the same input frame. This does not claim the key from native text handling.
std::vector<unity::KeyCode> typing_keys;

void PruneReleasedKeys()
{
  std::erase_if(used_keys, [](unity::KeyCode used) { return !unity::Key::Pressed(used); });
  std::erase_if(typing_keys, [](unity::KeyCode key) { return !unity::Key::Pressed(key); });
}

bool IsUsed(unity::KeyCode key)
{
  PruneReleasedKeys();
  return std::ranges::contains(used_keys, key);
}

bool ModifiersHeld(const KeyChord& chord)
{
  return std::ranges::all_of(chord.modifiers, [](const auto* modifier) {
    return std::ranges::any_of(modifier->keys, unity::Key::ModifierHeld);
  });
}

bool IsShiftModifier(const KeyChord::Modifier* modifier)
{
  return std::ranges::any_of(
      modifier->keys, [](auto key) { return key == unity::KeyCode::LeftShift || key == unity::KeyCode::RightShift; });
}

bool RequiresShift(const KeyChord& chord, bool inferred_shift)
{ return inferred_shift || std::ranges::any_of(chord.modifiers, IsShiftModifier); }

template <bool (*KeyState)(unity::KeyCode), bool ExtraShift = false>
bool Matches(Action action, bool allow_mouse = true,
             Shortcut::TextInputPolicy text_input = Shortcut::TextInputPolicy::SuppressKeyboard,
             bool (*eligible)(unity::KeyCode)     = nullptr)
{
  // Dispatch matches every frame, including released frames where no chord reaches its ownership check.
  PruneReleasedKeys();
  for (const auto& chord : ChordsOf(action)) {
    if (!allow_mouse && chord.key >= unity::KeyCode::Mouse0 && chord.key <= unity::KeyCode::Mouse6)
      continue;
    const auto resolved = keyboard_layout::ResolveChord(chord.key);
    if (resolved.key == unity::KeyCode::None || !KeyState(resolved.key))
      continue;
    if (resolved.shift && !unity::Key::ModifierHeld(unity::KeyCode::LeftShift)
        && !unity::Key::ModifierHeld(unity::KeyCode::RightShift))
      continue;
    if (chord.modifiers.empty()) {
      bool modified = unity::Key::IsModified();
      if (resolved.shift || ExtraShift) {
        // Inferred Shift types the configured character; other modifiers still
        // prevent a bare action from stealing a Ctrl/Alt/Command shortcut.
        constexpr auto other_modifiers =
            std::array{unity::KeyCode::LeftControl,  unity::KeyCode::RightControl, unity::KeyCode::LeftAlt,
                       unity::KeyCode::RightAlt,     unity::KeyCode::AltGr,        unity::KeyCode::LeftCommand,
                       unity::KeyCode::RightCommand, unity::KeyCode::LeftWindows,  unity::KeyCode::RightWindows};
        modified = std::ranges::any_of(other_modifiers, unity::Key::ModifierHeld);
      }
      if (modified || (!resolved.shift && std::ranges::contains(used_keys, resolved.key)))
        continue;
    } else {
      if (!ModifiersHeld(chord))
        continue;
      // Shift stores zoom presets. Never refresh as a side effect unless the player bound Shift explicitly.
      if (action == Action::kResync
          && (unity::Key::ModifierHeld(unity::KeyCode::LeftShift)
              || unity::Key::ModifierHeld(unity::KeyCode::RightShift))
          && !RequiresShift(chord, resolved.shift))
        continue;
    }
    if (eligible && !eligible(resolved.key))
      continue;
    const bool mouse = chord.key >= unity::KeyCode::Mouse0 && chord.key <= unity::KeyCode::Mouse6;
    if (!mouse && text_input == Shortcut::TextInputPolicy::SuppressKeyboard) {
      if (std::ranges::contains(typing_keys, resolved.key))
        continue;
      // Chat may submit before Unity delivers the key or after we cached an unfocused field.
      const bool enter = resolved.key == unity::KeyCode::Return || resolved.key == unity::KeyCode::KeypadEnter;
      if ((enter && unity::Key::TextInputOwnsEnter()) || unity::Key::IsInputFocused()) {
        typing_keys.push_back(resolved.key);
        continue;
      }
    }
    const bool movement = action == Action::kMoveLeft || action == Action::kMoveRight || action == Action::kMoveUp
                          || action == Action::kMoveDown;
    if ((!chord.modifiers.empty() || resolved.shift || ExtraShift) && !movement
        && !std::ranges::contains(used_keys, resolved.key))
      used_keys.push_back(resolved.key);
    return true;
  }
  return false;
}

// --- Settings ---

// Which [control] switches a shortcut needs: hotkeys_extended, or that and enable_experimental.
enum class Tier { kAlways, kExtended, kExperimental };

struct Setting {
  Action                          action;
  std::string_view                key;
  std::string_view                fallback;
  Tier                            tier    = Tier::kAlways;
  std::array<std::string_view, 2> aliases = {};
};

// Order is the order of the debug log; the TOML output is sorted by key anyway.
constexpr Setting kSettings[] = {
#define SHORTCUT(action, ...) {Action::action, __VA_ARGS__},
#include "shortcuts.def"
#undef SHORTCUT
};
static_assert(std::size(kSettings) == std::to_underlying(Action::kCount));

// Binds every chord in `value` ("CTRL-G|F8"). Reports whether any was valid.
bool BindChords(std::vector<KeyChord>& chords, std::string_view key, std::string_view value)
{
  bool bound = false;
  for (const auto& text : StrSplit(value, '|')) {
    if (auto chord = KeyChord::Parse(text); chord.key != unity::KeyCode::None) {
      chords.push_back(std::move(chord));
      bound = true;
    } else {
      spdlog::warn("invalid config value shortcuts.{}: '{}'; ignoring the chord '{}'", key, value, text);
    }
  }
  return bound;
}

// Binds one [shortcuts] setting into `chords`, and records the binding and where it came from (default, config,
// alias:<key> or invalid) for the vars file.
void BindSetting(const toml::table* shortcuts, toml::table& effective, toml::table& sources, const Setting& setting,
                 std::vector<KeyChord>& chords)
{
  // The setting itself, else the first deprecated alias present, else the default.
  std::string_view  key  = setting.key;
  const toml::node* node = shortcuts ? shortcuts->get(key) : nullptr;
  for (const auto alias : setting.aliases) {
    const auto* alias_node = shortcuts && !alias.empty() ? shortcuts->get(alias) : nullptr;
    if (!alias_node)
      continue;
    if (node) {
      spdlog::warn("deprecated config value shortcuts.{}; ignored because shortcuts.{} is set", alias, setting.key);
      continue;
    }
    spdlog::warn("deprecated config value shortcuts.{}; use shortcuts.{}", alias, setting.key);
    key  = alias;
    node = alias_node;
    break;
  }
  const std::optional<std::string> configured = node ? node->value<std::string>() : std::nullopt;
  if (node && !configured)
    spdlog::warn("invalid config value shortcuts.{}: not a string; using the default {}", key, setting.fallback);
  std::string label = !configured ? "default" : key == setting.key ? "config" : std::format("alias:{}", key);

  const auto record = [&](std::string value, std::string source) {
    spdlog::debug("config shortcuts.{} = {}", setting.key, value);
    effective.insert_or_assign(setting.key, std::move(value));
    sources.insert_or_assign(setting.key, std::move(source));
  };

  // An explicit empty string disables the binding, just like NONE.
  const auto value = AsciiStrToUpper(StripAsciiWhitespace(configured.value_or(std::string(setting.fallback))));
  if (value.empty() || value == "NONE")
    return record("NONE", label);

  if (!BindChords(chords, key, value)) {
    if (configured)
      spdlog::warn("invalid config value shortcuts.{}: '{}'; using the default {}", key, *configured, setting.fallback);
    if (!configured || !BindChords(chords, setting.key, setting.fallback)) {
      // A broken entry in shortcuts.def, not a user mistake.
      spdlog::error("default shortcut shortcuts.{} = '{}' has no valid chord; the action is unbound", setting.key,
                    setting.fallback);
      return record("NONE", "invalid");
    }
    label = "default";
  }
  record(DescribeChords(chords), label);
}
} // namespace

KeyChord KeyChord::Parse(std::string_view text)
{
  KeyChord chord;
  for (auto& token : StrSplit(AsciiStrToUpper(text), '-')) {
    if (const auto* modifier = std::ranges::find(kModifiers, token, &KeyChord::Modifier::name);
        modifier != std::end(kModifiers)) {
      chord.modifiers.push_back(modifier);
    } else if (const auto key = FindKey(token)) {
      // A chord has one key; a later one replaces an earlier one, so the text shows what is bound.
      chord.key       = key->key;
      chord.key_name_ = std::move(token);
    }
  }
  return chord;
}

std::optional<KeyChord> KeyChord::ParseExact(std::string_view text)
{
  const auto normalized = AsciiStrToUpper(StripAsciiWhitespace(text));
  auto       chord      = Parse(normalized);
  if (chord.key == unity::KeyCode::None || chord.Text() != normalized)
    return {};
  for (size_t index = 0; index < chord.modifiers.size(); ++index)
    if (std::find(chord.modifiers.begin(), chord.modifiers.begin() + index, chord.modifiers[index])
        != chord.modifiers.begin() + index)
      return {};
  return chord;
}

std::string KeyChord::Text() const
{
  std::string text;
  for (const auto* modifier : modifiers) {
    text += modifier->name;
    text += '-';
  }
  text += key_name_;
  if (key_name_.empty() && !text.empty())
    text.pop_back();
  return text;
}

std::string KeyChord::Hint() const
{
  std::string hint;
  for (const auto* modifier : modifiers)
    hint += modifier->hint;
  const auto key = FindKey(key_name_);
  hint += key && !key->hint.empty() ? key->hint : std::string_view(key_name_);
  return hint;
}

namespace Shortcut
{
std::span<const ActionInfo> Catalog() noexcept
{
  static constexpr auto catalog = [] {
    std::array<ActionInfo, std::size(kSettings)> result{};
    for (size_t index = 0; index < result.size(); ++index) {
      const auto& source = kSettings[index];
      result[index]      = {source.action, source.key, source.fallback, source.tier != Tier::kAlways,
                            source.tier == Tier::kExperimental};
    }
    return result;
  }();
  return catalog;
}

std::string KeyToken(unity::KeyCode key)
{
  using unity::KeyCode;
  if (key >= KeyCode::A && key <= KeyCode::Z)
    return std::string(1, static_cast<char>('A' + std::to_underlying(key) - std::to_underlying(KeyCode::A)));
  if (key >= KeyCode::Alpha0 && key <= KeyCode::Alpha9)
    return std::string(1, static_cast<char>('0' + std::to_underlying(key) - std::to_underlying(KeyCode::Alpha0)));
  if (key >= KeyCode::F1 && key <= KeyCode::F15)
    return "F" + std::to_string(1 + std::to_underlying(key) - std::to_underlying(KeyCode::F1));
  if (key >= KeyCode::Keypad0 && key <= KeyCode::Keypad9)
    return "KEY" + std::to_string(std::to_underlying(key) - std::to_underlying(KeyCode::Keypad0));
  const auto found = std::ranges::find(kKeys, key, &KeyName::key);
  return found == std::end(kKeys) ? std::string{} : std::string(found->name);
}

std::uint64_t BindingGeneration() noexcept
{ return binding_generation; }

BindingSnapshot Read(Action action)
{
  if (std::to_underlying(action) >= bindings.actions.size())
    return {};
  BindingSnapshot result{{}, binding_generation};
  result.alternatives.reserve(ChordsOf(action).size());
  for (const auto& chord : ChordsOf(action))
    result.alternatives.push_back(chord.Text());
  return result;
}

static bool ReplaceAlternatives(Action action, std::span<const std::string> alternatives, uint64_t expected_generation,
                                bool preserve_duplicates)
{
  if (std::to_underlying(action) >= bindings.actions.size() || expected_generation == 0
      || expected_generation != binding_generation)
    return false;
  std::vector<KeyChord> parsed;
  parsed.reserve(alternatives.size());
  for (const auto& text : alternatives) {
    auto chord = KeyChord::ParseExact(text);
    if (!chord || (!preserve_duplicates && std::ranges::any_of(parsed, [&](const auto& previous) {
          return previous.Text() == chord->Text();
        })))
      return false;
    parsed.push_back(std::move(*chord));
  }
  // Validation is complete before any live state or input ownership is changed.
  auto next = bindings;
  next.actions[std::to_underlying(action)] = std::move(parsed);
  if (action == Action::kCycleMiningPreview)
    next.mining_preview_inherits_view = false;
  else if (action == Action::kActionView && next.mining_preview_inherits_view)
    next.actions[std::to_underlying(Action::kCycleMiningPreview)] = next.actions[std::to_underlying(action)];
  Set(std::move(next));
  return true;
}

bool Replace(Action action, std::span<const std::string> alternatives, uint64_t expected_generation)
{ return ReplaceAlternatives(action, alternatives, expected_generation, false); }

bool Restore(Action action, const BindingSnapshot& previous, uint64_t expected_generation)
{ return previous.generation != 0 && ReplaceAlternatives(action, previous.alternatives, expected_generation, true); }

std::optional<bool> MayOverlap(const KeyChord& first, const KeyChord& second, Action first_action, Action second_action)
{
  if (first.key == unity::KeyCode::None || second.key == unity::KeyCode::None)
    return false;
  const auto a = keyboard_layout::DescribeChord(first.key);
  const auto b = keyboard_layout::DescribeChord(second.key);
  if (a.key == unity::KeyCode::None || b.key == unity::KeyCode::None)
    return {};
  if (a.key != b.key)
    return false;
  // Mirror Matches without polling or claiming keys. Refresh rejects extra Shift, and a bare chord
  // admits no modifiers except the Shift needed to type its printable character.
  const auto admits = [](Action action, const KeyChord& chord, bool inferred_shift, const KeyChord& other,
                         bool other_shift) {
    if (!chord.modifiers.empty())
      return action != Action::kResync || RequiresShift(chord, inferred_shift) || !RequiresShift(other, other_shift);
    if (!inferred_shift)
      return other.modifiers.empty() && !other_shift;
    return std::ranges::all_of(other.modifiers, IsShiftModifier);
  };
  return admits(first_action, first, a.shift, second, b.shift)
         && admits(second_action, second, b.shift, first, a.shift);
}

Bindings Parse(const toml::table& config, toml::table& parsed, bool extended, bool experimental)
{
  Bindings    result;
  const auto* shortcuts = config["shortcuts"].as_table();
  auto&       effective = *parsed.emplace<toml::table>("shortcuts").first->second.as_table();
  auto&       sources   = *parsed.emplace<toml::table>("shortcuts_source").first->second.as_table();

  // A shortcut whose tier is off stays unbound and is left out of the vars file.
  for (const auto& setting : kSettings) {
    if (setting.tier == Tier::kExtended && !extended)
      continue;
    if (setting.tier == Tier::kExperimental && !(extended && experimental))
      continue;
    BindSetting(shortcuts, effective, sources, setting, result.actions[std::to_underlying(setting.action)]);
  }
  // Mining cycling previously shared action_view. Keep an existing custom (or disabled) binding until the
  // player explicitly sets the new independent action; key presence, including an empty string, wins.
  result.mining_preview_inherits_view = !shortcuts || !shortcuts->contains("cycle_mining_preview");
  if (result.mining_preview_inherits_view) {
    result.actions[std::to_underlying(Action::kCycleMiningPreview)] =
        result.actions[std::to_underlying(Action::kActionView)];
    if (shortcuts && shortcuts->contains("action_view")) {
      effective.insert_or_assign("cycle_mining_preview", effective["action_view"].value_or(std::string("NONE")));
      sources.insert_or_assign("cycle_mining_preview", "inherited:action_view");
    }
  }
  return result;
}

void Set(Bindings next) noexcept
{
  unity::Key::ClearNavigationMouse();
  PruneReleasedKeys();
  bindings = std::move(next);
  if (++binding_generation == 0)
    ++binding_generation;
  used_keys.clear();
  for (const auto& chords : bindings.actions)
    for (const auto& chord : chords)
      keyboard_layout::RegisterShortcut(chord.key);
}

CaptureToken ClaimCapture() noexcept
{
  unity::Key::ClearNavigationMouse();
  return capture_guard.Claim();
}

bool CaptureOwnedBy(CaptureToken token) noexcept
{ return capture_guard.Owns(token); }

bool CaptureReady(CaptureToken token) noexcept
{ return capture_guard.Ready(token); }

bool PauseCapture(CaptureToken token) noexcept
{ return capture_guard.Pause(token); }

bool ReleaseCapture(CaptureToken token) noexcept
{ return capture_guard.Release(token); }

bool CaptureBlocksShortcuts() noexcept
{ return capture_guard.BlocksShortcuts(); }

void UpdateCapture(bool focused, bool held) noexcept
{
  if (!focused)
    unity::Key::ClearNavigationMouse();
  // Capture skips matching, but released keys must still retire their ordinary shortcut ownership.
  PruneReleasedKeys();
  capture_guard.BeforeDispatch(focused, held);
}

bool Owns(unity::KeyCode key)
{ return capture_guard.BlocksShortcuts() ? unity::Key::Pressed(key) : IsUsed(key); }

bool HasBinding(Action action)
{
  return std::ranges::any_of(ChordsOf(action), [](const auto& chord) { return chord.key != unity::KeyCode::None; });
}

bool IsPressed(Action action)
{ return IsPressedWhen(action, nullptr); }

bool IsPressedWhen(Action action, bool (*eligible)(unity::KeyCode))
{
  return !capture_guard.BlocksShortcuts()
         && Matches<unity::Key::Pressed>(action, true, TextInputPolicy::SuppressKeyboard, eligible);
}

bool IsDown(Action action)
{ return !capture_guard.BlocksShortcuts() && Matches<unity::Key::Down>(action); }

bool IsDownWhen(Action action, bool (*eligible)(unity::KeyCode))
{
  return !capture_guard.BlocksShortcuts()
         && Matches<unity::Key::Down>(action, true, TextInputPolicy::SuppressKeyboard, eligible);
}

bool IsDown(Action action, TextInputPolicy policy)
{ return !capture_guard.BlocksShortcuts() && Matches<unity::Key::Down>(action, true, policy); }

bool IsDown(Action action, bool allow_mouse)
{ return !capture_guard.BlocksShortcuts() && Matches<unity::Key::Down>(action, allow_mouse); }

bool IsDownWithShift(Action action)
{
  return !capture_guard.BlocksShortcuts()
         && (unity::Key::ModifierHeld(unity::KeyCode::LeftShift)
             || unity::Key::ModifierHeld(unity::KeyCode::RightShift))
         && Matches<unity::Key::Down, true>(action);
}

std::string Describe(Action action)
{ return DescribeChords(ChordsOf(action)); }

std::string Hint(Action action)
{
  // The game's badges have room for one binding.
  const auto& chords = ChordsOf(action);
  return chords.empty() ? std::string{} : chords.front().Hint();
}
} // namespace Shortcut

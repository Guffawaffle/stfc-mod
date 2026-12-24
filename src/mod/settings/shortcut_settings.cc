// Per-action shortcut editing uses the existing parser, dispatcher, capture owner and registered-key writer.
// Recording or exact entry stages a draft; explicit confirmation owns the binding mutation.
#include "shortcut_settings.h"
#include "config.h"
#include "features/features.h"
#include "features/navigation_orbit.h"
#include "keyboard_layout.h"
#include "native_controls.h"
#include "page_catalog.h"
#include "runtime_config.h"
#include "shortcut_capture.h"
#include "shortcut_catalog.h"
#include "shortcut_dialog.h"
#include "text_entry.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <unordered_set>

namespace mod_settings
{
namespace
{
  const Shortcut::ActionInfo* Info(Action action)
  {
    const auto catalog = Shortcut::Catalog();
    const auto found   = std::ranges::find(catalog, action, &Shortcut::ActionInfo::action);
    return found == catalog.end() ? nullptr : &*found;
  }
  std::string Join(const ShortcutList& bindings)
  {
    std::string value;
    for (const auto& binding : bindings) {
      if (!value.empty())
        value += " | ";
      value += binding;
    }
    return value.empty() ? "NONE" : value;
  }
  ShortcutList Defaults(const Shortcut::ActionInfo& info)
  {
    ShortcutList     result;
    std::string_view text = info.defaults;
    if (text == "NONE" || text.empty())
      return result;
    while (!text.empty()) {
      const auto split = text.find('|');
      const auto chord = KeyChord::ParseExact(text.substr(0, split));
      if (!chord)
        throw std::invalid_argument("invalid registered shortcut default");
      result.push_back(chord->Text());
      if (split == text.npos)
        break;
      text.remove_prefix(split + 1);
    }
    return result;
  }
  bool SameBinding(const std::string& first, const std::string& second)
  {
    const auto a = KeyChord::ParseExact(first), b = KeyChord::ParseExact(second);
    if (!a || !b || a->key != b->key || a->modifiers.size() != b->modifiers.size())
      return false;
    return std::ranges::all_of(a->modifiers, [&](const auto* modifier) {
      return std::ranges::find(b->modifiers, modifier) != b->modifiers.end();
    });
  }
  bool IsDeletionOf(const ShortcutList& before, const ShortcutList& desired)
  {
    if (desired.size() >= before.size())
      return false;
    auto next = desired.begin();
    for (const auto& binding : before)
      if (next != desired.end() && binding == *next)
        ++next;
    return next == desired.end();
  }

  struct ShortcutEditor {
    const Shortcut::ActionInfo& info;
    uint64_t                    observed_global = 0, model_generation = 1;
    ValueSetting<ShortcutList>  state;
    ActionSetting               row;

    ShortcutEditor(const Shortcut::ActionInfo& info, std::string label)
        : info(info)
        , state(MakeDefinition(std::move(label)))
    {
    }
    ValueDefinition<ShortcutList> MakeDefinition(std::string label)
    {
      const auto                    key = std::string(info.key);
      ValueDefinition<ShortcutList> definition{
          "community_mod.shortcuts." + key, std::move(label),
          [this] {
            if (!Available())
              return ValueReadResult<ShortcutList>{};
            auto current = Shortcut::Read(info.action);
            if (!current.generation)
              return ValueReadResult<ShortcutList>{};
            if (observed_global && observed_global != current.generation)
              ++model_generation;
            observed_global = current.generation;
            return ValueReadResult<ShortcutList>::Known(std::move(current.alternatives), model_generation);
          },
          [this](ShortcutList desired, uint64_t generation) {
            if (!Available() || generation != model_generation)
              return ApplyResult::Rejected;
            const auto current = Shortcut::Read(info.action);
            if (current.generation != observed_global
                || !ShortcutCountFitsEdit(current.alternatives.size(), desired.size()))
              return ApplyResult::Rejected;
            const bool deleting = IsDeletionOf(current.alternatives, desired);
            auto       retained = current;
            if (deleting)
              retained.alternatives = desired;
            // Only an exact, ordered deletion may retain duplicates already in TOML.
            if (!(deleting ? Shortcut::Restore(info.action, retained, current.generation)
                           : Shortcut::Replace(info.action, desired, current.generation)))
              return ApplyResult::Rejected;
            const auto after = Shortcut::Read(info.action);
            if (after.alternatives != desired || !after.generation)
              return ApplyResult::Unverified;
            // The model keeps its generation across its own verified mutation. Every other global replacement
            // advances it on observation, invalidating drafts and undo even when this action's list stayed equal.
            observed_global = after.generation;
            return ApplyResult::Applied;
          }};
      definition.metadata = {"shortcuts", key, std::string(ShortcutExplanation(info.action)), "", ApplyTiming::Live};
      definition.default_value = Defaults(info);
      runtime_config::RegisterSetting("shortcuts", key.c_str());
      definition.persist = [key](const ShortcutList& bindings) {
        runtime_config::RegisterSetting("shortcuts", key.c_str());
        runtime_config::SaveSetting("shortcuts", key.c_str(), Join(bindings));
      };
      definition.save_status = [key](const ShortcutList& bindings) {
        return runtime_config::GetSaveStatus("shortcuts", key.c_str(), Join(bindings));
      };
      return definition;
    }
    bool Available() const
    { return ShortcutUnavailableReason(info.action).empty(); }
  };
  std::vector<std::unique_ptr<ShortcutEditor>> editors;

  std::vector<std::string> Overlaps(ShortcutEditor& editor, const std::string& candidate)
  {
    std::vector<std::string> result;
    const auto               parsed = KeyChord::ParseExact(candidate);
    if (!parsed)
      return result;
    bool       unknown  = false;
    const bool standard = std::ranges::contains(*editor.state.default_value(), candidate);
    for (const auto& peer : editors) {
      if (peer.get() == &editor)
        continue;
      const auto& info    = peer->info;
      const auto  current = Shortcut::Read(info.action);
      if (std::ranges::any_of(current.alternatives, [&](const auto& binding) {
            // Shared defaults (for example View and mining preview) are intentional.
            if (standard && std::ranges::contains(*peer->state.default_value(), binding))
              return false;
            const auto other = KeyChord::ParseExact(binding);
            if (!other)
              return false;
            const auto overlaps = Shortcut::MayOverlap(*parsed, *other, editor.info.action, info.action);
            unknown |= !overlaps.has_value();
            return overlaps.value_or(false);
          }))
        result.push_back(candidate + " is also used by " + peer->state.label() + ".");
    }
    if (unknown)
      result.push_back("Some overlaps cannot be checked until the configured keyboard layout is available.");
    if (parsed && (parsed->key == unity::KeyCode::Return || parsed->key == unity::KeyCode::KeypadEnter))
      result.push_back("Enter may also confirm game dialogs or assign a ship.");
    return result;
  }
  bool IsCaptureModifier(unity::KeyCode key)
  {
    using enum unity::KeyCode;
    switch (key) {
      case LeftControl:
      case RightControl:
      case LeftAlt:
      case RightAlt:
      case LeftShift:
      case RightShift:
      case LeftCommand:
      case RightCommand:
      case LeftWindows:
      case RightWindows:
      case AltGr:
        return true;
      default:
        return false;
    }
  }
  struct Recording {
    ShortcutCapture capture;
    std::string     error;
    Recording()
    { capture.Begin(); }
    std::optional<std::string> Sample()
    {
      // Do not let a chord change a pressed button's meaning before mouse-up.
      if (unity::Key::Pressed(unity::KeyCode::Mouse0)) {
        capture.Begin();
        return {};
      }
      ShortcutCapture::Keys held{}, down{};
      // KeyToken is the parser's catalog. Unsupported enum holes are never queried or assigned a second spelling.
      static const auto sampled_keys = [] {
        std::vector<unity::KeyCode> result;
        for (int index = 1; index < static_cast<int>(unity::KeyCode::Max); ++index) {
          const auto key = static_cast<unity::KeyCode>(index);
          if (key == unity::KeyCode::Mouse0)
            continue; // A click on a dialog button must never become a binding.
          if (IsCaptureModifier(key) || key == unity::KeyCode::Escape || !Shortcut::KeyToken(key).empty())
            result.push_back(key);
        }
        return result;
      }();
      for (const auto key : sampled_keys) {
        const auto index = static_cast<int>(key);
        held[index]      = unity::Key::Pressed(key);
        down[index]      = unity::Key::Down(key);
      }
      const bool listening = capture.listening();
      const auto primary   = capture.Tick(held, down, true, IsCaptureModifier);
      if (!primary) {
        if (listening && !capture.listening())
          error = "Press one key at a time, with any modifiers.";
        if (!capture.active())
          capture.Begin();
        return {};
      }
      const auto is_held  = [&](unity::KeyCode key) { return held[static_cast<int>(key)]; };
      const auto identity = keyboard_layout::CaptureIdentity(*primary, is_held(unity::KeyCode::LeftShift)
                                                                           || is_held(unity::KeyCode::RightShift));
      const auto token    = Shortcut::KeyToken(identity);
      if (identity == unity::KeyCode::None || token.empty()) {
        error = "That key is unavailable. Try another key.";
        capture.Begin();
        return {};
      }
      return CaptureModifierPrefix(is_held) + token;
    }
  };
  class BindingDialog final : public ShortcutDialog
  {
  public:
    explicit BindingDialog(ShortcutEditor& editor)
        : editor_(editor)
        , draft_(editor.state, SameBinding)
        , visit_(native::CurrentPageVisit())
    {
      draft_.Begin();
      CheckConflicts();
    }

    bool Current() const
    { return native::IsPageVisitCurrent(visit_) && draft_.Current(); }
    const ShortcutList& bindings() const override
    { return draft_.bindings(); }
    bool recording() const override
    { return recording_.has_value(); }
    bool typing() const override
    { return typing_; }
    bool replacing() const override
    { return edit_index_ && *edit_index_ < bindings().size(); }
    bool can_restore() const override
    { return !typing() && !recording() && Current() && !draft_.Matches(*editor_.state.default_value()); }
    bool can_undo() const override
    { return draft_.CanUndo(); }
    bool can_add() const override
    { return ShortcutCountFitsEdit(draft_.original().size(), bindings().size() + 1); }
    bool can_save() const override
    {
      if (typing() || recording() || invalid_ || !Current())
        return false;
      if (draft_.Changed())
        return true;
      const auto  state = editor_.state.save_status().state;
      const auto& key   = editor_.state.metadata();
      return (state == SaveState::SessionOnly || state == SaveState::Failed || state == SaveState::Conflict
              || state == SaveState::Unavailable)
             && runtime_config::CanSaveSetting(key.section.c_str(), key.key.c_str());
    }
    const std::string& warning() const override
    { return recording_ ? recording_->error : warning_; }

    void Click(ShortcutCommand command, size_t index, std::string_view text) override
    {
      using enum ShortcutCommand;
      if (!CheckCurrent())
        return;
      if (command == Stop) {
        StopInput();
      } else if (typing()) {
        if (command == Submit)
          StageKey(text);
        return;
      } else if (command == Type && (recording() || can_add())) {
        if (!edit_index_)
          edit_index_ = bindings().size();
        recording_.reset();
        warning_.clear();
        typing_ = true;
        return;
      } else if (recording()) {
        return;
      } else if ((command == Add && can_add()) || (command == Change && index < bindings().size())) {
        edit_index_ = command == Change ? index : bindings().size();
        recording_.emplace();
        return;
      } else if (command == Remove) {
        draft_.Stage(index, std::nullopt);
      } else if (command == Clear) {
        draft_.Restore({});
      } else if (command == UseDefault) {
        draft_.Restore(*editor_.state.default_value());
      } else if (command == Undo) {
        draft_.Undo();
      }
      CheckConflicts();
    }

    void Frame() override
    {
      if (!recording_ || !CheckCurrent())
        return;
      if (const auto candidate = recording_->Sample())
        StageKey(*candidate);
    }

    bool Save()
    {
      if (!can_save()) {
        if (!Current())
          warning_ = "These shortcuts changed. Close and reopen this dialog.";
        return false;
      }
      const auto result = draft_.Changed() ? draft_.Apply() : editor_.state.RetrySave(editor_.state.Observe()).outcome;
      if (result != Outcome::AppliedVerified && result != Outcome::Unchanged) {
        warning_ = draft_.Current() ? "Could not apply these keys. Check the list or undo your last edit."
                                    : "Could not apply these keys. Close and reopen this dialog.";
        return false;
      }
      Cancel();
      return true;
    }
    void Cancel()
    {
      StopInput();
      draft_.Cancel();
    }

  private:
    void StopInput()
    {
      recording_.reset();
      edit_index_.reset();
      typing_ = false;
    }
    bool CheckCurrent()
    {
      if (Current())
        return true;
      StopInput();
      warning_ = "These shortcuts changed. Close and reopen this dialog.";
      return false;
    }

    void StageKey(std::string_view text)
    {
      const auto index = *edit_index_;
      if (recording())
        StopInput();
      const auto chord = KeyChord::ParseExact(text);
      if (!chord) {
        warning_ = "Enter one shortcut, like CTRL-F8 or MOUSE4.";
        return;
      }
      if (draft_.Stage(index, chord->Text()) != ShortcutStage::Staged) {
        warning_ = "This shortcut already has those keys.";
        return;
      }
      StopInput();
      CheckConflicts(index);
    }
    void CheckConflicts(std::optional<size_t> edited = std::nullopt)
    {
      warning_.clear();
      invalid_ = false;
      // Existing TOML duplicates can survive a pure deletion. Replace rejects
      // them for every other edit, so keep the draft editable until resolved.
      if (draft_.Changed()) {
        const bool                           deleting = IsDeletionOf(draft_.original(), bindings());
        std::unordered_set<std::string_view> seen;
        for (const auto& key : bindings()) {
          if (!KeyChord::ParseExact(key)) {
            invalid_ = true;
            warning_ = "Remove the unsupported shortcut " + key + " before saving.";
            return;
          }
          if (!deleting && !seen.insert(key).second) {
            invalid_ = true;
            warning_ = "Remove the extra " + key + " before saving.";
            return;
          }
        }
      }
      // Prioritize the key just edited, even when replacing a key in place.
      const auto check = [&](const std::string& key) {
        const auto warnings = Overlaps(editor_, key);
        if (!warnings.empty())
          warning_ = warnings.front();
        return !warnings.empty();
      };
      if (edited && check(bindings()[*edited]))
        return;
      for (auto it = bindings().rbegin(); it != bindings().rend(); ++it)
        if ((!edited || &*it != &bindings()[*edited]) && check(*it))
          return;
      if (!can_add())
        warning_ = "Remove a key before adding another, or select a key to change it.";
    }

    ShortcutEditor&          editor_;
    ShortcutDraft            draft_;
    native::PageVisitToken   visit_;
    std::optional<Recording> recording_;
    std::optional<size_t>    edit_index_;
    bool                     typing_  = false;
    bool                     invalid_ = false;
    std::string              warning_;
  };

  void OpenEditor(ShortcutEditor& editor)
  {
    if (!editor.Available() || TextEntryActive())
      return;
    auto dialog = std::make_shared<BindingDialog>(editor);
    if (!dialog->Current())
      return;
    OpenTextEntry({.title          = editor.state.label(),
                   .help           = std::string(ShortcutExplanation(editor.info.action)),
                   .commit         = [dialog](std::string_view) { return dialog->Save(); },
                   .cancel         = [dialog] { dialog->Cancel(); },
                   .read_only      = true,
                   .apply_label    = "Save",
                   .native_dialog  = true,
                   .apply_on_enter = false,
                   .shortcut       = dialog});
  }
} // namespace

std::string ShortcutUnavailableReason(Action action)
{
  const auto* info = Info(action);
  if (!info)
    return "This action is not registered.";
  const bool installed = std::ranges::any_of(FeatureInstallations(), [](const auto& feature) {
    return feature.name && std::string_view(feature.name) == "Hotkeys" && feature.state == InstallState::kInstalled;
  });
  if (!installed)
    return "Mod shortcut hooks are unavailable this session.";
  const auto& control = Config::Get().control;
  if (control.use_scopely_hotkeys)
    return "Native shortcut mode is active.";
  if (info->extended && !control.hotkeys_extended)
    return "Extended shortcuts are disabled this session.";
  if (info->experimental && !control.enable_experimental)
    return "Experimental shortcuts are disabled this session.";
  if (action == Action::kNavigationOrbitDrag || action == Action::kNavigationOrbitReset) {
    if (!control.hotkeys_enabled)
      return "Mod shortcuts are disabled.";
    const bool orbit =
        navigation_orbit::Available() && std::ranges::any_of(FeatureInstallations(), [](const auto& feature) {
          return feature.name && std::string_view(feature.name) == "NavigationOrbit"
                 && feature.state == InstallState::kInstalled && feature.frame_ready;
        });
    if (!orbit)
      return "System camera rotation hooks are unavailable this session.";
    if (!Config::Get().graphics.system_camera_orbit)
      return "Enable System camera rotation in Camera settings.";
  }
  return {};
}
void RegisterShortcutPages(PageCatalog& catalog)
{
  if (!editors.empty())
    return;
  catalog.AddPage("community_mod.shortcuts", "Shortcuts", "community_mod.settings");
  for (const auto& group : ShortcutGroups)
    catalog.AddPage(std::string("community_mod.shortcuts.") + std::string(group.id), std::string(group.label),
                    "community_mod.shortcuts");
  const auto ordered = DiscoverShortcuts([](Action action) {
    const auto* info = Info(action);
    return info ? info->key : std::string_view{};
  });
  for (const auto& description : ordered) {
    auto       editor = std::make_unique<ShortcutEditor>(*Info(description.action), description.label);
    const auto group  = std::ranges::find(ShortcutGroups, description.group, &ShortcutGroupInfo::group);
    auto&      row    = editor->row;
    row.identity      = editor->state.id();
    row.label         = editor->state.label();
    row.metadata      = &editor->state.metadata();
    row.status        = [item = editor.get()] { return item->state.status_text(); };
    row.save_status   = [item = editor.get()] { return item->state.save_status(); };
    row.search_bindings = [action = description.action] { return Shortcut::Read(action).alternatives; };
    row.read          = [item = editor.get()](size_t) {
      const auto current = item->state.Observe().state;
      if (!current.known())
        return ActionSetting::Presentation{item->state.label(), "", ShortcutUnavailableReason(item->info.action),
                                           false};
      const auto& keys = *current.value;
      return ActionSetting::Presentation{item->state.label(), "Edit", keys.empty() ? "No keys" : Join(keys)};
    };
    row.invoke = [item = editor.get()](size_t) { OpenEditor(*item); };
    catalog.AddAction(std::string("community_mod.shortcuts.") + std::string(group->id), row);
    editors.push_back(std::move(editor));
  }
}
ValueSetting<ShortcutList>* ShortcutEditorSetting(Action action)
{
  const auto found =
      std::ranges::find_if(editors, [action](const auto& editor) { return editor->info.action == action; });
  return found == editors.end() ? nullptr : &(*found)->state;
}
} // namespace mod_settings

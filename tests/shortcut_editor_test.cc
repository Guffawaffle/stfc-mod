// Draft, catalog and raw capture policies for shortcut editing.
#include "settings/shortcut_capture.h"
#include "settings/shortcut_catalog.h"
#include "settings/shortcut_draft.h"
#include <cstdlib>
#include <iostream>

using namespace mod_settings;
void Check(bool ok, const char* label)
{
  if (!ok) {
    std::cerr << label << '\n';
    std::exit(1);
  }
}
int main()
{
  constexpr auto limit = ShortcutBindingDisplayLimit;
  Check(ShortcutCountFitsEdit(limit - 1, limit) && !ShortcutCountFitsEdit(limit, limit + 1),
        "bindings may grow up to the editor limit");
  Check(ShortcutCountFitsEdit(limit + 2, limit + 2) && ShortcutCountFitsEdit(limit + 2, limit + 1)
            && !ShortcutCountFitsEdit(limit + 2, limit + 3),
        "existing oversized TOML lists can be rebound or reduced but cannot grow in the editor");
  Check(DescribeShortcut(Action::kShowInventory, "show_inventory").group == ShortcutGroup::Screens
            && DescribeShortcut(Action::kShowArtifacts, "show_artifacts").group == ShortcutGroup::Screens,
        "opening inventory/artifacts belongs to game screens");
  Check(DescribeShortcut(Action::kToggleAutoConfirmInstantWarp, "toggle_instant_warp").group == ShortcutGroup::Travel,
        "instant warp shortcut belongs to map and travel");
  Check(DescribeShortcut(Action::kReloadSettings, "reload_settings").group == ShortcutGroup::Client,
        "reload settings belongs to client shortcuts");
  Check(DescribeShortcut(Action::kRestart, "restart").label == "Clear localization cache and reload",
        "cache-clearing shortcut must not promise a plain restart");
  Check(DescribeShortcut(Action::kQuit, "quit").label == "Force close client"
            && !ShortcutExplanation(Action::kQuit).empty(),
        "force close must be identified before binding it");

  // A sparse override list models adding an action without editing UI metadata.
  // Discovery depends on registered keys, never on whether a binding is present.
  constexpr auto partial = std::to_array<ShortcutInfo>({
      {Action::kMoveRight, ShortcutGroup::Camera, "Pan right"},
      {Action::kShowArtifacts, ShortcutGroup::Screens, "Open artifacts"},
  });
  static_assert(ValidShortcutCatalog(partial));
  constexpr auto duplicates = std::to_array<ShortcutInfo>({
      {Action::kMoveRight, ShortcutGroup::Camera, "Pan right"},
      {Action::kMoveRight, ShortcutGroup::Travel, "Duplicate"},
  });
  static_assert(!ValidShortcutCatalog(duplicates));
  constexpr auto invalidAction = std::to_array<ShortcutInfo>({{Action::kCount, ShortcutGroup::Camera, "Invalid"}});
  constexpr auto invalidGroup =
      std::to_array<ShortcutInfo>({{Action::kMoveRight, static_cast<ShortcutGroup>(99), "Invalid"}});
  constexpr auto emptyLabel = std::to_array<ShortcutInfo>({{Action::kMoveRight, ShortcutGroup::Camera, ""}});
  static_assert(!ValidShortcutCatalog(invalidAction) && !ValidShortcutCatalog(invalidGroup)
                && !ValidShortcutCatalog(emptyLabel));
  std::array<std::string_view, std::to_underlying(Action::kCount)> registered{};
  registered[std::to_underlying(Action::kMoveLeft)]  = "toggle_new_feature";
  registered[std::to_underlying(Action::kMoveRight)] = "move_right";
  registered[std::to_underlying(Action::kMoveUp)]    = "test_value_2";
  auto       key        = [&](Action action) { return registered[std::to_underlying(action)]; };
  const auto discovered = DiscoverShortcuts(key, partial);
  Check(discovered.size() == 3 && discovered[0].action == Action::kMoveRight && discovered[0].label == "Pan right"
            && !discovered[0].fallback && discovered[0].group == ShortcutGroup::Camera,
        "registered actions keep explicit labels and categories; metadata alone cannot expose an unregistered action");
  Check(discovered[1].action == Action::kMoveUp && discovered[1].label == "Test value 2" && discovered[1].fallback
            && discovered[2].action == Action::kMoveLeft && discovered[2].label == "Toggle new feature"
            && discovered[2].group == ShortcutGroup::Uncategorized,
        "uncatalogued registered actions are discovered and sorted with readable labels");
  const auto promoted =
      std::to_array<ShortcutInfo>({{Action::kMoveLeft, ShortcutGroup::Interface, "Toggle polished feature"}});
  const auto description =
      DescribeShortcut(Action::kMoveLeft, registered[std::to_underlying(Action::kMoveLeft)], promoted);
  Check(description.action == discovered[2].action && description.group == ShortcutGroup::Interface
            && description.label == "Toggle polished feature" && !description.fallback,
        "a later override changes presentation without changing action identity");
  registered[std::to_underlying(Action::kMoveLeft)] = {};
  Check(DiscoverShortcuts(key, partial).size() == 2,
        "startup availability filtering excludes actions before fallback discovery");
  registered = {};
  Check(DiscoverShortcuts(key, partial).empty(), "an empty registry cannot create fallback editors");
  Check(ShortcutGroups[ShortcutGroups.size() - 2].group == ShortcutGroup::Uncategorized
            && ShortcutGroups.back().group == ShortcutGroup::Diagnostics,
        "Uncategorized precedes Diagnostics at the bottom");
  Check(HumanizeShortcutKey("__open--panel_2__") == "Open panel 2" && HumanizeShortcutKey("__") == "Shortcut",
        "fallback labels collapse separators, retain numbers and never become blank");

  registered                                         = {};
  registered[std::to_underlying(Action::kMoveUp)]    = "move_up";
  registered[std::to_underlying(Action::kMoveDown)]  = "move_down";
  registered[std::to_underlying(Action::kMoveLeft)]  = "move_left";
  registered[std::to_underlying(Action::kMoveRight)] = "move_right";
  const auto movement                                = DiscoverShortcuts(key);
  Check(movement.size() == 4, "all registered movement actions have in-game editors");
  for (const auto& entry : movement)
    Check(entry.group == ShortcutGroup::Camera && !entry.fallback && !ShortcutExplanation(entry.action).empty(),
          "movement editors have Camera labels and help text");

  ShortcutList               live{"LCTRL-G", "F8"};
  int                        writes = 0;
  ValueSetting<ShortcutList> owner({"shortcuts.test", "Test",
                                    [&] { return ValueReadResult<ShortcutList>::Known(live, 1); },
                                    [&](ShortcutList value, std::uint64_t) {
                                      ++writes;
                                      live = value;
                                      return ApplyResult::Applied;
                                    }});
  ShortcutDraft              draft(owner);
  draft.Begin();
  draft.Stage(1, "ALT-I");
  Check(writes == 0 && live == ShortcutList{"LCTRL-G", "F8"}, "recording must not write");
  Check(draft.Apply() == Outcome::AppliedVerified && live == ShortcutList{"LCTRL-G", "ALT-I"},
        "replace preserves alternatives and sided modifiers");
  draft.Begin();
  draft.Stage(2, "F9");
  draft.Cancel();
  Check(draft.Apply() == Outcome::Suppressed && writes == 1, "cancel never writes");
  draft.Begin();
  draft.Stage(2, "F9");
  Check(draft.Apply() == Outcome::AppliedVerified && live.size() == 3, "append preserves previous alternatives");
  draft.Begin();
  live = {"F10"};
  draft.Stage(0, "F7");
  Check(draft.Apply() == Outcome::Conflict && live == ShortcutList{"F10"},
        "change during capture cannot be overwritten");
  draft.Begin();
  draft.Stage(0, {});
  Check(draft.Apply() == Outcome::AppliedVerified && live.empty(), "explicit removal can unbind last key");
  draft.Begin();
  draft.Stage(0, "CTRL-I");
  Check(draft.Apply() == Outcome::AppliedVerified && live == ShortcutList{"CTRL-I"}, "unbound action can be rebound");
  const auto beforeDuplicates = writes;
  draft.Begin();
  Check(draft.Stage(1, "CTRL-I") == ShortcutStage::AlreadyBound && !draft.pending(),
        "append must reject an existing binding");
  Check(draft.Apply() == Outcome::Suppressed && writes == beforeDuplicates,
        "duplicate append must not publish or save");
  draft.Begin();
  Check(draft.Stage(0, "CTRL-I") == ShortcutStage::AlreadyBound && !draft.pending(),
        "re-recording the selected binding is a no-op");
  live = {"SHIFT-I", "ALT-I"};
  draft.Begin();
  Check(draft.Stage(1, "F8") == ShortcutStage::Staged && draft.pending(), "stage another alternative");
  Check(draft.Stage(1, "SHIFT-I") == ShortcutStage::AlreadyBound && draft.pending()
            && draft.Stage(2, {}) == ShortcutStage::Invalid && draft.Stage(3, "F9") == ShortcutStage::Invalid
            && draft.Stage(1, "") == ShortcutStage::Invalid && draft.bindings() == ShortcutList{"SHIFT-I", "F8"},
        "duplicate or invalid edits keep the pending proposal");
  draft.Undo();
  Check(!draft.CanUndo() && !draft.Changed() && draft.Apply() == Outcome::Suppressed && writes == beforeDuplicates
            && live == ShortcutList{"SHIFT-I", "ALT-I"},
        "rejected edits add no undo steps and undoing the only edit suppresses Save");
  live = {"SHIFT-I", "SHIFT-I", "ALT-I"};
  draft.Begin();
  Check(writes == beforeDuplicates && live.size() == 3, "opening does not clean up existing duplicates");
  Check(draft.Stage(0, {}) == ShortcutStage::Staged && draft.Apply() == Outcome::AppliedVerified
            && live == ShortcutList{"SHIFT-I", "ALT-I"} && writes == beforeDuplicates + 1,
        "explicit removal can clean up one existing duplicate without losing the shortcut");
  const auto beforeRestore = writes;
  draft.Begin();
  Check(draft.Restore({"F8", "CTRL-G"}) == ShortcutStage::Staged && writes == beforeRestore,
        "restoring defaults stages a full action without writing");
  draft.Cancel();
  Check(draft.Apply() == Outcome::Suppressed && writes == beforeRestore,
        "cancelling default restoration preserves current bindings");
  draft.Begin();
  draft.Restore({"F8", "CTRL-G"});
  live = {"F10"};
  Check(draft.Apply() == Outcome::Conflict && live == ShortcutList{"F10"},
        "restoration cannot overwrite an action changed since staging");
  draft.Begin();
  Check(draft.Restore({}) == ShortcutStage::Staged && draft.Apply() == Outcome::AppliedVerified && live.empty(),
        "a NONE default explicitly unbinds the action");
  draft.Begin();
  Check(draft.Restore({}) == ShortcutStage::AlreadyBound && !draft.pending(),
        "restoring an already active default is a no-op");
  live = {"LCTRL-G", "F8", "LCTRL-G"};
  draft.Begin();
  const auto beforeSequence = writes;
  Check(draft.Current() && !draft.Changed() && !draft.CanUndo() && draft.bindings() == live,
        "opening a draft retains exact bindings and starts with no history");
  Check(draft.Stage(1, {}) == ShortcutStage::Staged && draft.bindings() == ShortcutList{"LCTRL-G", "LCTRL-G"},
        "removing one binding preserves existing duplicates and sided modifiers");
  Check(draft.Stage(1, "F7") == ShortcutStage::Staged && draft.Stage(2, "F8") == ShortcutStage::Staged
            && draft.bindings() == ShortcutList{"LCTRL-G", "F7", "F8"},
        "replacements and additions use the updated list and can reuse a removed binding");
  Check(draft.Restore({"LEFT"}) == ShortcutStage::Staged && draft.Restore({"LEFT"}) == ShortcutStage::AlreadyBound
            && draft.pending() && draft.bindings() == ShortcutList{"LEFT"},
        "restoring defaults twice stages one step");
  Check(draft.Restore({}) == ShortcutStage::Staged && draft.bindings().empty() && draft.CanUndo(),
        "unbinding every key can be undone");
  draft.Undo();
  Check(draft.bindings() == ShortcutList{"LEFT"}, "Undo reverses only the last edit");
  draft.Undo();
  Check(draft.bindings() == ShortcutList{"LCTRL-G", "F7", "F8"}, "Undo defaults restores the entire prior draft");
  draft.Undo();
  Check(draft.bindings() == ShortcutList{"LCTRL-G", "F7"}, "Undo addition retains earlier changes");
  draft.Undo();
  Check(draft.bindings() == ShortcutList{"LCTRL-G", "LCTRL-G"}, "Undo replacement restores existing duplicates");
  draft.Undo();
  draft.Undo();
  Check(!draft.CanUndo() && !draft.Changed() && draft.bindings() == live && writes == beforeSequence,
        "undoing all steps restores exact original order and never writes");
  draft.Stage(2, {});
  draft.Stage(1, "F7");
  draft.Stage(2, "F9");
  Check(draft.Current() && draft.Changed() && writes == beforeSequence
            && live == ShortcutList{"LCTRL-G", "F8", "LCTRL-G"},
        "multiple staged edits do not write or change the owner snapshot");
  Check(draft.Apply() == Outcome::AppliedVerified && live == ShortcutList{"LCTRL-G", "F7", "F9"}
            && writes == beforeSequence + 1 && !draft.CanUndo() && !draft.Current() && !draft.pending(),
        "Save commits the final list exactly once and closes the draft");
  draft.Begin();
  draft.Stage(0, {});
  draft.Restore({"F10"});
  draft.Cancel();
  draft.Undo();
  Check(!draft.CanUndo() && !draft.Current() && draft.bindings().empty()
            && draft.Stage(0, "F10") == ShortcutStage::Invalid && draft.Restore({}) == ShortcutStage::Invalid
            && draft.Apply() == Outcome::Suppressed && writes == beforeSequence + 1,
        "cancelling a sequence discards all proposals and makes late callbacks harmless");
  draft.Begin();
  draft.Stage(0, {});
  draft.Restore({"LEFT"});
  owner.InvalidateSession();
  draft.Undo();
  Check(!draft.Current() && draft.Apply() == Outcome::Conflict && writes == beforeSequence + 1
            && live == ShortcutList{"LCTRL-G", "F7", "F9"},
        "Undo cannot refresh a stale snapshot even when the current list looks identical");

  {
    auto          canonical = [](const std::string& chord) { return chord == "ALT-CTRL-I" ? "CTRL-ALT-I" : chord; };
    ShortcutDraft chords(owner, [&](const auto& a, const auto& b) { return canonical(a) == canonical(b); });
    live = {"CTRL-ALT-I", "F7"};
    chords.Begin();
    Check(chords.Restore({"ALT-CTRL-I", "F7"}) == ShortcutStage::AlreadyBound && !chords.CanUndo(),
          "restoring equivalent chords is a no-op");
    chords.Stage(0, "F9");
    chords.Stage(0, "ALT-CTRL-I");
    Check(!chords.Changed() && !chords.pending() && chords.CanUndo() && chords.bindings() == live,
          "returning to equivalent bindings preserves original spelling and requires no Save");
    chords.Undo();
    Check(chords.bindings() == ShortcutList{"F9", "F7"} && chords.Changed(),
          "returning to the original bindings is undoable");
    chords.Restore({"F7", "ALT-CTRL-I"});
    Check(chords.Changed() && chords.Stage(0, "CTRL-ALT-I") == ShortcutStage::AlreadyBound
              && chords.bindings() == ShortcutList{"F7", "ALT-CTRL-I"},
          "order matters and equivalent duplicates are detected in the draft");
    chords.Cancel();
  }
  {
    live = {"F8"};
    draft.Begin();
    for (int i = 0; i < 33; ++i)
      draft.Stage(0, i % 2 ? "F8" : "F9");
    for (int i = 0; i < 32; ++i) {
      Check(draft.CanUndo(), "the last 32 changes can each be undone");
      draft.Undo();
    }
    Check(!draft.CanUndo() && draft.bindings() == ShortcutList{"F9"} && draft.Changed(),
          "history discards only the oldest steps and keeps the original snapshot for comparison");
    draft.Cancel();
  }
  {
    ShortcutList oversized(1000, "F8");
    oversized.back() = "LCTRL-G";
    ValueSetting<ShortcutList> boundedOwner({"shortcuts.large", "Large",
                                             [&] { return ValueReadResult<ShortcutList>::Known(oversized, 1); },
                                             [&](ShortcutList value, std::uint64_t) {
                                               if (!ShortcutCountFitsEdit(oversized.size(), value.size()))
                                                 return ApplyResult::Rejected;
                                               oversized = std::move(value);
                                               return ApplyResult::Applied;
                                             }});
    ShortcutDraft              large(boundedOwner);
    large.Begin();
    large.Stage(0, {});
    large.Restore({"LEFT"});
    large.Undo();
    Check(large.bindings().size() == 999 && large.bindings().back() == "LCTRL-G",
          "Undo defaults restores the complete shortened list, including its hidden tail");
    large.Undo();
    Check(large.bindings() == oversized && !large.Changed() && !large.CanUndo(),
          "Undo removal recovers the original oversized list without a special writer");
    large.Stage(0, {});
    Check(large.Apply() == Outcome::AppliedVerified && oversized.size() == 999 && oversized.back() == "LCTRL-G",
          "saving a deletion preserves every alternative past the display limit");
    large.Begin();
    large.Stage(large.bindings().size(), "F9");
    Check(large.Apply() == Outcome::Rejected && large.CanUndo() && oversized.size() == 999,
          "a rejected oversized addition preserves the editable draft without writing");
    large.Undo();
    Check(!large.Changed() && large.bindings() == oversized, "rejected addition can be undone in place");
  }
  ShortcutCapture       capture;
  ShortcutCapture::Keys held{}, down{};
  held[static_cast<int>(KeyCode::RightControl)]        = held[static_cast<int>(KeyCode::RightAlt)] =
      held[static_cast<int>(KeyCode::RightShift)]      = held[static_cast<int>(KeyCode::LeftCommand)] =
          held[static_cast<int>(KeyCode::LeftWindows)] = true;
  Check(CaptureModifierPrefix([&](KeyCode key) { return held[static_cast<int>(key)]; }) == "CTRL-ALT-SHIFT-CMD-",
        "recorded modifier families retain canonical order and prefer Command over duplicate Windows reports");
  held[static_cast<int>(KeyCode::AltGr)] = true;
  Check(CaptureModifierPrefix([&](KeyCode key) { return held[static_cast<int>(key)]; }) == "ALTGR-SHIFT-CMD-",
        "AltGr does not record extra Ctrl and Alt modifiers");
  held          = {};
  auto modifier = [](KeyCode key) { return key == KeyCode::LeftControl; };
  auto tick     = [&] { return capture.Tick(held, down, true, modifier); };
  capture.Begin();
  held[(int)KeyCode::Mouse0] = true;
  down[(int)KeyCode::Mouse0] = true;
  Check(!tick() && !capture.listening(), "opening click cannot be captured");
  held = {};
  down = {};
  tick();
  Check(capture.listening(), "all opening keys must release");
  held[(int)KeyCode::LeftControl] = true;
  down[(int)KeyCode::LeftControl] = true;
  Check(!tick() && capture.listening(), "modifier alone is not a binding");
  down                  = {};
  held[(int)KeyCode::I] = true;
  down[(int)KeyCode::I] = true;
  Check(tick() == KeyCode::I && capture.active(), "record primary but retain input ownership");
  down = {};
  tick();
  Check(capture.active(), "held captured chord cannot leak to gameplay");
  held[(int)KeyCode::I] = false;
  tick();
  Check(capture.active(), "modifier release also required");
  held = {};
  tick();
  Check(!capture.active(), "release ends ownership");
  capture.Begin();
  tick();
  held[(int)KeyCode::Escape] = true;
  down[(int)KeyCode::Escape] = true;
  Check(!tick() && capture.active(), "escape cancels instead of binding");
  down = {};
  held = {};
  tick();
  Check(!capture.active(), "escape release ends cancellation drain");
  capture.Begin();
  tick();
  held[(int)KeyCode::I] = true;
  down[(int)KeyCode::I] = true;
  Check(!capture.Tick(held, down, false, modifier) && capture.active(), "focus loss cancels and drains");
  held = {};
  down = {};
  capture.Tick(held, down, false, modifier);
  Check(capture.active(), "an empty unfocused input sample must not end ownership");
  held[(int)KeyCode::I] = true;
  tick();
  Check(capture.active(), "refocusing with the chord still held remains blocked");
  held = {};
  tick();
  Check(!capture.active(), "a focused release ends the cancellation drain");
  // The popup can close while capture is idle (preview/confirmation). Its
  // closing input must be drained just like a captured chord.
  capture.Begin();
  capture.Cancel();
  held[(int)KeyCode::Return] = true;
  down                       = held;
  Check(!tick() && capture.active(), "closing preview retains the submit key");
  held = {};
  down = {};
  Check(!capture.Tick(held, down, false, modifier) && capture.active(),
        "closing preview cannot release ownership on an unfocused sample");
  tick();
  Check(!capture.active(), "closing preview releases ownership after focused key release");
  capture.Begin();
  tick();
  held[(int)KeyCode::I] = held[(int)KeyCode::G] = true;
  down                                          = held;
  Check(!tick() && !capture.listening(), "two simultaneous primary keys are ambiguous");
  std::cout << "Shortcut draft and capture fixtures passed\n";
}

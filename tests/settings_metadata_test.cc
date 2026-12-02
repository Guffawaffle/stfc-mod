#include "settings/native_view_state.h"
#include "settings/value_settings.h"
#include <cassert>
#include <iostream>

using namespace mod_settings;

int main()
{
  bool                  requested = false, active = false, available = true, reject = false, uncertain = false;
  unsigned              writes = 0, saves = 0;
  SaveStatus            disk;
  ValueDefinition<bool> definition{
      "test.feature", "Feature",
      [&] { return available ? ValueReadResult<bool>::Known(requested, 1) : ValueReadResult<bool>{}; },
      [&](bool value, std::uint64_t generation) {
        assert(generation == 1);
        ++writes;
        if (reject)
          return ApplyResult::Rejected;
        requested = value;
        if (uncertain)
          available = false;
        return ApplyResult::Applied;
      }};
  definition.metadata      = {"ui", "feature", "A description", "", ApplyTiming::Restart};
  definition.default_value = false;
  definition.persist       = [&](const bool& value) {
    assert(value == requested);
    disk = {SaveState::Pending, ++saves};
  };
  definition.save_status  = [&](bool) { return disk; };
  definition.active_value = [&] { return std::optional<bool>(active); };
  ValueSetting<bool> setting(std::move(definition));
  assert(setting.metadata().TomlKey() == "ui.feature");
  assert(setting.default_value() == false);
  const auto before = setting.Observe();
  setting.Observe();
  assert(writes == 0 && saves == 0 && !setting.restart_pending());
  {
    ValueSetting<bool>::RenderScope rendering(setting);
    assert(setting.Reset(before).outcome == Outcome::Suppressed);
    assert(setting.RetrySave(before).outcome == Outcome::Suppressed);
  }
  assert(saves == 0);
  auto changed = setting.SetFromUser(true, before);
  assert(changed.outcome == Outcome::AppliedVerified && writes == 1 && saves == 1);
  assert(setting.restart_pending() && setting.save_status().state == SaveState::Pending);
  assert(setting.status_text() == "Saving...; restart required");
  assert(setting.Reset(before).outcome == Outcome::Conflict && saves == 1);
  disk.state = SaveState::Conflict;
  assert(setting.save_status().state == SaveState::Conflict);
  assert(setting.status_text() == "Not saved; file changed externally; restart required");
  assert(setting.status_text(SaveStatusTextStyle::Compact) == "Not saved: file changed; restart required");
  assert(setting.RetrySave(changed.snapshot).outcome == Outcome::Unchanged);
  assert(writes == 1 && saves == 2 && setting.save_status().state == SaveState::Pending);
  auto reset = setting.Reset(setting.Observe());
  assert(reset.outcome == Outcome::AppliedVerified && !requested && !setting.restart_pending());
  assert(writes == 2 && saves == 3);
  reject = true;
  assert(setting.SetFromUser(true, setting.Observe()).outcome == Outcome::Rejected);
  assert(saves == 3);
  reject    = false;
  uncertain = true;
  assert(setting.SetFromUser(true, setting.Observe()).outcome == Outcome::Unverified);
  assert(saves == 3);                    // Unverified publication must never schedule a save.
  assert(setting.status_text().empty()); // Do not advertise an old save as applied.
  assert(setting.status_text(SaveStatusTextStyle::Compact).empty());
  available = true;
  setting.InvalidateSession();
  assert(setting.RetrySave(reset.snapshot).outcome == Outcome::Conflict && saves == 3);

  bool                  value = false;
  ValueDefinition<bool> throwing{"throw", "Throw", [&] { return ValueReadResult<bool>::Known(value, 1); },
                                 [&](bool desired, std::uint64_t) {
                                   value = desired;
                                   return ApplyResult::Applied;
                                 }};
  throwing.persist = [](const bool&) { throw std::runtime_error("persistence"); };
  ValueSetting<bool> second(std::move(throwing));
  assert(second.SetFromUser(true, second.Observe()).outcome == Outcome::AppliedVerified);
  assert(second.save_status().state == SaveState::Unavailable);
  value = false; // A later native change is not the value whose serializer failed.
  assert(second.save_status().state == SaveState::None);
  int                  selected = 0;
  SaveStatus           choiceDisk{SaveState::Pending, 1};
  ValueDefinition<int> choiceDefinition{"choice", "Mode", [&] { return ValueReadResult<int>::Known(selected, 1); },
                                        [&](int desired, std::uint64_t) {
                                          selected = desired;
                                          return ApplyResult::Applied;
                                        }};
  choiceDefinition.save_status = [&](int) { return choiceDisk; };
  ChoiceSetting   choice(std::move(choiceDefinition), {"First", "Second"});
  NativeViewState styled(choice, 0);
  NativeViewState other(choice, 1);
  styled.Bind();
  other.Bind();
  assert(SaveStatusMarkup("", SaveState::Saved).empty());
  assert(SaveStatusMarkup("Unchanged", SaveState::None) == "Unchanged");
  choiceDisk.state = SaveState::None;
  assert(styled.presentation_label() == "First"); // No write receipt is not proof that a value was saved.
  for (const auto status : {SaveState::Pending, SaveState::Saved, SaveState::Conflict, SaveState::Failed,
                            SaveState::Unavailable, SaveState::SessionOnly}) {
    choiceDisk.state = status;
    const auto label = styled.presentation_label();
    assert(label.find(SaveStatusText({status}, SaveStatusTextStyle::Compact)) != std::string::npos);
    assert(label.starts_with("First — <size=75%>"));
    assert(label.find("<color=") == std::string::npos); // Native selection highlights own the contrasting text color.
    assert(label.find('\n') == std::string::npos);      // Native choice/toggle donors truncate a second line.
    assert(label.ends_with("</size>"));
    assert(other.presentation_label() == "Second"); // Alternatives did not save a separate value.
  }
  choiceDisk.state = SaveState::Saved;
  assert(other.Request(true) == Outcome::AppliedVerified);
  // The old row's view still holds its prior snapshot until the native refresh.
  // Its group's live receipt already belongs to the new selection.
  assert(styled.presentation_label() == "First");
  assert(other.presentation_label().starts_with("Second — "));
  styled.Bind();
  assert(styled.Request(true) == Outcome::AppliedVerified);
  assert(styled.presentation_label().starts_with("First — "));
  assert(other.presentation_label() == "Second");
  choiceDisk.state = SaveState::SessionOnly;
  assert(styled.presentation_label() == "First — <size=75%>Session only</size>");
  assert(choice.state().status_text() == "Applied for this session; not saved");
  int                  mask = 3;
  ValueDefinition<int> bits{"bits", "Factions", [&] { return ValueReadResult<int>::Known(mask, 1); },
                            [&](int value, std::uint64_t) {
                              mask = value;
                              return ApplyResult::Applied;
                            }};
  bits.save_status = [](int) { return SaveStatus{SaveState::Saved}; };
  ChoiceSetting   multiple(std::move(bits), {"First", "Second"}, ChoiceMode::Multiple);
  NativeViewState first_bit(multiple, 0), second_bit(multiple, 1);
  first_bit.Bind();
  second_bit.Bind();
  assert(first_bit.presentation_label() == "First" && second_bit.presentation_label() == "Second");
  assert(multiple.StatusText(std::nullopt, SaveStatusTextStyle::Compact) == "Saved");
  assert(first_bit.Request(false) == Outcome::AppliedVerified);
  second_bit.Bind();
  assert(second_bit.Request(false) == Outcome::AppliedVerified && mask == 0);
  assert(multiple.StatusText(std::nullopt, SaveStatusTextStyle::Compact) == "Saved");
  assert(first_bit.presentation_label() == "First" && second_bit.presentation_label() == "Second");
  mask = -1;
  assert(multiple.StatusText(std::nullopt, SaveStatusTextStyle::Compact).empty());
  ValueDefinition<int> reopened{"reopened", "Reopened", [&] { return ValueReadResult<int>::Known(0, 1); },
                                [](int, std::uint64_t) { return ApplyResult::Rejected; }};
  reopened.metadata.timing = ApplyTiming::ReopenView;
  reopened.save_status     = [](int) { return SaveStatus{SaveState::SessionOnly}; };
  ValueSetting<int> reopenSetting(std::move(reopened));
  assert(reopenSetting.status_text(SaveStatusTextStyle::Compact) == "Session only; reopen view");
  assert(reopenSetting.status_text() == "Applied for this session; not saved; reopen the affected view");
  assert(SaveStatusMarkup("Saved", SaveState::Saved) == "<color=#A8DEF0>Saved</color>");
  assert(SaveStatusMarkup("Session only", SaveState::SessionOnly) == "<color=#F3D28B>Session only</color>");
  assert(SaveStatusMarkup("Saving...", SaveState::Pending) == "<color=#D5DDF2>Saving...</color>");
  assert(SaveStatusMarkup("Saving failed", SaveState::Failed) == "<color=#F5B8D3>Saving failed</color>");
  std::cout << "Setting metadata/reset/retry/persistence-readback fixtures passed\n";
}

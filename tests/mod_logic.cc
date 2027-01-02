// Settings parsing and shortcut matching, run against production code with Unity input replaced by a fake.
#include "config.h"
#include "features/bookmark_privacy.h"
#include "features/bulk_decision.h"
#include "features/bulk_history.h"
#include "features/bulk_mirror.h"
#include "features/bulk_trace.h"
#include "features/bulk_transfer.h"
#include "features/bulk_view.h"
#include "features/card_details.h"
#include "features/chat_startup.h"
#include "features/diplomacy_text.h"
#include "features/dropdown_style.h"
#include "features/event_store_search.h"
#include "features/hyperthermic_decay_state.h"
#include "features/mouse_navigation.h"
#include "features/notification_audio.h"
#include "features/officer_preview_state.h"
#include "features/private_message_audio.h"
#include "features/pull_cooldowns.h"
#include "features/refinery_pulls.h"
#include "features/ship_shortcut_hint.h"
#include "features/store_input.h"
#include "features/system_buffs.h"
#include "features/dock_timer_state.h"
#include "features/system_timer_schedule.h"
#include "features/toast_text.h"
#include "game/app.h"
#include "game/native_datetime.h"
#include "hook_activity.h"
#include "reload.h"
#include "shortcuts.h"
#include "system_alerts.h"
#include "text.h"

#include <spdlog/sinks/callback_sink.h>
#include <spdlog/spdlog.h>
#include <toml++/toml.h>
#include <unity/input.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iostream>
#include <limits>
#include <set>
#include <source_location>
#include <utility>

namespace
{
std::array<bool, std::to_underlying(unity::KeyCode::Max)> held{};
int                                                       failures = 0;

void Check(bool condition, const char* what, std::source_location where = std::source_location::current())
{
  if (!condition) {
    std::cerr << where.file_name() << ":" << where.line() << ": " << what << '\n';
    ++failures;
  }
}

void Hold(std::initializer_list<unity::KeyCode> keys)
{
  held.fill(false);
  for (auto key : keys)
    held[std::to_underlying(key)] = true;
}

toml::table Load(std::string_view settings, bool extended = true, bool experimental = false)
{
  toml::table parsed;
  Shortcut::Set(Shortcut::Parse(toml::parse(settings), parsed, extended, experimental));
  return parsed;
}

std::string Value(const toml::table& parsed, std::string_view section, std::string_view key)
{ return parsed[section][key].value_or(std::string("<missing>")); }

void ShipHints()
{
  Shortcut::Set({});
  // A locked dock F leaves native G at the sixth selectable position (the reported 1,2,3,4,5,7 layout).
  const std::array gapped_fleets{0, 1, 2, 3, 4, 6};
  auto             ship_hint = [&](Action action) {
    return ShipShortcutHintAction(action, gapped_fleets.size(), [&](std::size_t i) { return gapped_fleets[i]; });
  };
  Check(ship_hint(Action::kSelectShip7) == Action::kSelectShip6,
        "Native ship G must advertise the sixth mod shortcut when dock F is locked");
  Check(ship_hint(Action::kSelectShip5) == Action::kSelectShip5, "Earlier ship hints must stay unchanged");
  Check(ship_hint(Action::kSelectShip6) == Action::kCount, "Missing dock must not advertise a shortcut");
  Check(ship_hint(Action::kShowGalaxy) == Action::kShowGalaxy, "Non-ship hint mapping changed");
  Check(ShipShortcutHintAction(Action::kSelectShip1, 0, [](std::size_t) { return 0; }) == Action::kCount,
        "Unavailable fleet context must not advertise a guessed ship shortcut");
  for (int index = 0; index < 8; ++index) {
    const auto action = static_cast<Action>(std::to_underlying(Action::kSelectShip1) + index);
    Check(ShipShortcutHintAction(action, 8, [](std::size_t i) { return static_cast<int>(i); }) == action,
          "Contiguous eight-dock hints must keep their original shortcuts");
  }
  const std::array reordered_fleets{7, 0, 2, -1, 6, 4, 1, 3, 5};
  auto             reordered_hint = [&](Action action) {
    return ShipShortcutHintAction(action, reordered_fleets.size(), [&](std::size_t i) { return reordered_fleets[i]; });
  };
  Check(reordered_hint(Action::kSelectShip8) == Action::kSelectShip1, "Ship hints must follow bar order");
  Check(reordered_hint(Action::kSelectShip7) == Action::kSelectShip5,
        "Null fleet entries must preserve the positions passed to RequestSelect");
  Check(reordered_hint(Action::kSelectShip6) == Action::kCount,
        "Fleet beyond the eight supported mod shortcuts must not advertise a shortcut");
  Check(Shortcut::Hint(ship_hint(Action::kSelectShip7)).empty(),
        "Unbound ship selection must not advertise a working shortcut");
  Shortcut::Bindings custom{};
  custom.actions[std::to_underlying(Action::kSelectShip6)].push_back(KeyChord::Parse("CTRL-F8"));
  Shortcut::Set(std::move(custom));
  Check(Shortcut::Hint(ship_hint(Action::kSelectShip7)) == "^F8",
        "Gapped ship hint must use the actual custom binding, not a hardcoded number");
}

void DockTimerObserver()
{
  using namespace dock_timer;
  Pending queue;
  Dock a, b;
  a.Bind({0, 101, 201});
  b.Bind({1, 102, 202});
  for (int i = 0; i < 10000; ++i) {
    auto idle = Reads(queue.Take(), a, false);
    Check(!idle.cooldowns && !idle.effects && !idle.automatic, "Quiet dock frames do no discovery");
  }
  queue.Mark(Panel);
  queue.Mark(Selection);
  auto selected = Reads(queue.Take(), a, false);
  Check(!selected.cooldowns && !selected.effects && !selected.automatic, "Selection alone preserves the prior sample");
  queue.Status(101);
  queue.Status(101);
  auto batch = queue.Take();
  Check(Reads(batch, a, false).effects && !Reads(batch, b, false).effects, "Repeated fleet events coalesce by owner");
  queue.Status(101);
  queue.Status(102);
  queue.Mark(Skills);
  batch = queue.Take();
  Check(Reads(batch, a, false).effects && Reads(batch, b, false).effects && !batch.ForFleet(103)
            && Reads(batch, b, false).cooldowns &&
            !queue.Take().signals, "A skills batch and changes for two owners survive coalescing");
  queue.Status(0);
  Check(queue.Take().ForFleet(103), "An unknown sender invalidates every owner");
  const auto view = Reads({Views}, b, false);
  Check(!view.cooldowns && !view.effects && !view.automatic, "Rebinding a widget needs no timer reads");
  auto buffs = Reads({Buffs}, a, false);
  Check(buffs.automatic && !buffs.cooldowns && !buffs.effects, "A buff batch leaves cooldown discovery idle");
  Entries timers;
  Add(timers, 9, 300);
  Add(timers, 2, 600);
  Add(timers, 9, 900);
  Check(timers == Entries{{2, 600}, {9, 300}}, "Merge uses the manager deadline ahead of a legacy duplicate");
  Sample panel{timers, true};
  Check(a.cooldowns.Publish(timers, true) && !a.cooldowns.Publish(timers, true) &&
            std::string_view(Compare(a.cooldowns, panel, 100)) == "match", "Repeated deadlines are unchanged");
  Check(a.cooldowns.Publish({{2, 600}, {9, 900}}, true) &&
            std::string_view(Compare(a.cooldowns, panel, 100)) == "different", "In-place renewal changes the deadline");
  Check(a.cooldowns.Publish({}, false) && a.cooldowns.entries.size() == 2 &&
            std::string_view(Compare(a.cooldowns, panel, 100)) == "unknown", "Unavailable data does not prove removal");
  a.cooldowns.Publish({}, true);
  Check(!Reads({CooldownEnd}, a, false).cooldowns && Reads({CooldownEnd}, b, false).cooldowns &&
            std::string_view(Compare(a.cooldowns, panel, 100)) == "appeared" &&
            std::string_view(Compare(panel, a.cooldowns, 700)) == "elapsed", "Separate first appearance from expiry");
  a.abilities = {77};
  a.selectedBefore = true;
  a.effects = panel;
  a.cooldowns.Publish({{2, 450}}, true);
  a.automatic.Publish({{15, 550}}, true);
  const auto rows = Rows(a, {true, true}, 100);
  Check(!rows.front().SameIcon(rows[1]) && rows.front().SameIcon({Kind::Cooldown, {2, 900}})
            && !rows.front().SameIcon({Kind::Cooldown, {9, 450}}),
        "Artwork is keyed by timer kind and type, independent of renewed deadlines");
  Check(IconKey("status_{0}", 4) == "status_4" && IconKey("buff/{0}/icon", 3592496735) == "buff/3592496735/icon"
            && IconKey("status_{0}", 0).empty() && IconKey("", 4).empty() && IconKey("bad_{0}_{1}", 4).empty(),
        "Only complete numeric image keys reach the loader, including large automatic buff art IDs");
  Check(rows.size() == 4 && rows.front().kind == Kind::Cooldown && rows[1].kind == Kind::Effect
            && rows.back().kind == Kind::Automatic, "All four timers stack and overlapping numeric IDs stay distinct");
  Check(Rows(a, {true, false}, 100).size() == 3 && Rows(a, {false, true}, 100).size() == 1
            && Rows(a, {false, false, false, true}, 100).empty(), "Both displays and logging are independent");
  Check(Rows(a, {true, true}, 450).size() == 2 && Rows(a, {true, true}, 600).empty(),
        "Expired rows compact without a model update");
  Check(Bottom(false, Clearance::Idle) == 6 && Bottom(true, Clearance::Idle) == 6,
        "Idle stacks sit just above the ship badges regardless of selection");
  Check(Bottom(false, Clearance::Timer) == 15 && Bottom(true, Clearance::Timer) == 25
            && Bottom(false, Clearance::Opc) == 47 && Bottom(true, Clearance::Opc) == 57,
        "Moving and mining stacks still clear the native timer and optional OPC row");
  constexpr int64_t sec = 10'000'000;
  Check(NextChange(0) == 0 && NextChange(1) == 1 && NextChange(2*sec+1) == 1 && NextChange(3600*sec) == sec
            && NextChange(3610*sec) == 10*sec && NextChange(90000*sec) == 3600*sec,
        "Cached display wakes at the next seconds, minutes or hours boundary");
  Check(NextChange(90000 * sec, false) == sec && NextChange(1, false) == 1,
        "A failed caption retries within one second even when the next text change is an hour away");
  const Options visible{true, true, false, false};
  Check(!visible.WithFleetBar(false).Active() && visible.WithFleetBar(true).Visible()
            && Options{true, true, true, true}.WithFleetBar(false) == Options{false, false, false, true},
        "Unavailable fleet hooks suppress dock work but visual OPC settings and diagnostics remain independent");

  Retry retry;
  auto now = Retry::Clock::time_point{};
  for (int delay : {250, 1000, 4000}) {
    retry.Finish(now, false);
    now += std::chrono::milliseconds(delay);
    Check(!retry.Take(now - std::chrono::milliseconds(1)) && retry.Take(now) && !retry.Take(now),
          "One retry per failed read at its own deadline");
  }
  retry.Finish(now, false);
  Check(!retry.Take(now + std::chrono::hours(1)), "Persistent failures stop without polling");
  retry.Finish(now, true);
  retry.Finish(now, false);
  retry.Finish(now, true);
  Check(!retry.Take(now + std::chrono::seconds(1)), "A successful notification cancels pending recovery");

  a.mapped = true;
  a.cooldowns.Publish({{2, 450, 77}}, true);
  const auto shared = Snapshot(a, a.owner, 100);
  Check(shared.Remaining(77) == 350 && !shared.Remaining(2) && !Snapshot(a, a.owner, 450).Remaining(77)
            && !Snapshot(a, {0, 102, 201}, 100).Remaining(77)
            && !Snapshot(a, {0, 101, 202}, 100).Remaining(77),
        "Shared cooldown uses the actual ability, exact owner and an unelapsed deadline");
  Retry startup;
  for (int i = 0; i < 4; ++i) {
    startup.Finish(now, false);
    a.automatic.Publish({}, false, now);
    now += std::chrono::seconds(5);
  }
  Check(!startup.Take(now) && NextRecovery({a}, visible) == Retry::Clock::time_point::max(),
        "A missing service or feed eventually goes idle");
  startup.Finish(now, true);
  a.cooldowns.Publish({}, false, now);
  Batch recovery{Recover};
  recovery.at = now + std::chrono::milliseconds(250);
  Check(NextRecovery({a}, visible) == recovery.at && !Reads({Recover}, a, false).cooldowns
            && NextRecovery({a}, {true, false}) == Retry::Clock::time_point::max(),
        "A new cooldown failure gets its own deadline even after startup and buff failures");
  const auto recover = Reads(recovery, a, false);
  Check(!Snapshot(a, a.owner, 100).Remaining(77) && recover.cooldowns && !recover.automatic && !recover.effects,
        "An invalid cooldown cannot feed the selected HUD and retries without other sources");
  a.cooldowns.Publish({{2, 450, 77}}, true, recovery.at);
  Check(Snapshot(a, a.owner, 100).Remaining(77) == 350 && NextRecovery({a}, visible) == Retry::Clock::time_point::max(),
        "One successful retry repairs a timer without a new activation");
  a.cooldowns.Publish({}, true, recovery.at);
  Check(!Reads(recovery, a, false).cooldowns, "Confirmed empty cooldowns stay idle");

  Entries automatic;
  Check(std::string_view(Compare({{{11, 500, 0, 45}}, true}, {{{11, 500}}, true}, 100)) == "match",
        "Dock-only icon metadata does not cause a false deadline mismatch");
  AddAutomatic(automatic, {11, 500, 0, 1}, false, 100);
  AddAutomatic(automatic, {11, 700, 0, 2}, false, 100);
  AddAutomatic(automatic, {22, 500, 0, 3}, true, 100);
  AddAutomatic(automatic, {22, 600, 0, 4}, true, 100);
  Check(automatic == Entries{{11, 500, 0, 1}, {22, 600, 0, 4}},
        "Art and deadline come from the same applicable record, last for Mantis and first for ordinary buffs");
  AddAutomatic(automatic, {22, 80}, true, 100);
  Check(automatic.size() == 1 && automatic.front().type == 11, "Expired Actian duplicate clears only its own row");
  Check(!a.Bind({0, 101, 201}) && a.Bind({0, 101, 222}) && !a.selectedBefore && a.abilities.empty() &&
            !a.effects.valid && a.effects.entries.empty() && Reads({}, a, true).cooldowns,
        "A new ship at the same dock cannot inherit timers or selection history");
}

void HyperthermicDecay()
{
  using namespace hyperthermic_decay;
  toml::table effective;
  Check(Config::Parse({}, effective, false)->ui.hyperthermic_decay_tracker,
        "The amplifier tracker is enabled when the setting is absent");
  Check(!Config::Parse(toml::parse("[ui]\nhyperthermic_decay_tracker = false"), effective, false)
             ->ui.hyperthermic_decay_tracker,
        "An explicit tracker Off choice survives the enabled default");
  const auto row_for = [](const Rows& rows, int32_t level) -> const Row* {
    const auto found = std::find_if(rows.entries.begin(), rows.entries.end(),
                                    [&](const auto& row) { return row && row->hostileLevel == level; });
    return found == rows.entries.end() ? nullptr : &**found;
  };
  const auto near = [](double value, double expected) { return std::abs(value - expected) < 0.000001; };

  // A zero-value amplifier is observed game state, not an absent or unreadable buff.
  const std::array<Observation, 3> baseline{{
      {203039085, 0.04, false, 90, 74, 900000000},
      {3368332439, 0.04, false, 60, 74, 600000000},
      {2663561780, 0.0, false, 40, 74, 400000000},
  }};
  const auto                       initial_rows = ActiveRows(baseline);
  auto                             summary      = SummarizeRows(initial_rows);
  Check(summary.active == 3 && summary.contributing == 2 && summary.valuesValid && near(summary.decayPercent, 8.0)
            && summary.nextExpirySeconds == 40,
        "Native fractions become percentages while zero-value amplifiers retain their own countdown");
  const auto* zero = row_for(initial_rows, 53);
  Check(zero && zero->observation.value == 0 && zero->observation.remainingSeconds == 40,
        "A zero-value hostile-level row stays visible instead of being mistaken for missing data");

  auto countdown = baseline;
  for (auto& observation : countdown)
    --*observation.remainingSeconds;
  Check(SameNativeSnapshot(CanonicalRows(baseline), CanonicalRows(countdown)),
        "Ordinary countdown ticks must not produce a new native-change diagnostic");
  auto refreshed                = countdown;
  refreshed[0].remainingSeconds = 600;
  refreshed[0].expiryTicks      = 1500000000;
  const auto  refreshed_rows    = ActiveRows(refreshed);
  const auto* refreshed_first   = row_for(refreshed_rows, 51);
  const auto* unchanged_second  = row_for(refreshed_rows, 52);
  Check(!SameNativeSnapshot(CanonicalRows(countdown), CanonicalRows(refreshed)) && refreshed_first
            && refreshed_first->observation.remainingSeconds == 600 && unchanged_second
            && unchanged_second->observation.remainingSeconds == 59
            && near(SummarizeRows(refreshed_rows).decayPercent, 8.0),
        "Refreshing one hostile level changes its deadline without refreshing another level or adding damage");

  const std::array duplicate_snapshot{countdown[0], countdown[1], countdown[2], refreshed[0]};
  const auto       duplicate_rows = ActiveRows(duplicate_snapshot);
  const auto*      repeated_level = row_for(duplicate_rows, 51);
  summary                         = SummarizeRows(duplicate_rows);
  Check(summary.active == 3 && summary.contributing == 2 && near(summary.decayPercent, 8.0)
            && summary.duplicateEntries == 1 && summary.multiplicityUnverified && repeated_level
            && repeated_level->occurrences == 2,
        "Repeated native entries retain duplicate evidence without inventing another four-percent stack");
  const std::array<Observation, 2> native_aggregate{{
      {203039085, 0.16, false, 600, 4, 1500000000},
      {3368332439, 0.04, false, 59, 74, 600000000},
  }};
  summary = Summarize(native_aggregate);
  Check(summary.active == 2 && summary.contributing == 2 && summary.valuesValid && near(summary.decayPercent, 20.0)
            && summary.multiplicityUnverified,
        "Use the full native value, including values above four percent; native rank is not a stack multiplier");

  auto expired                = refreshed;
  expired[0].expired          = true;
  expired[1].remainingSeconds = 0;
  summary                     = Summarize(expired);
  Check(summary.active == 1 && summary.contributing == 0 && summary.valuesValid && summary.decayPercent == 0
            && summary.nextExpirySeconds == 39,
        "Expired and elapsed amplifiers disappear independently while a zero-value amplifier remains active");
  const auto empty = Summarize({});
  Check(empty.active == 0 && empty.valuesValid && empty.decayPercent == 0 && !empty.nextExpirySeconds,
        "A readable empty list is a known zero rather than an active zero-value amplifier");

  const std::array<Observation, 3> partial_timing{{
      {203039085, 0.04, false, {}},
      {3368332439, 0.04, false, 59},
      {123456, 8.0, false, 1},
  }};
  summary = Summarize(partial_timing);
  Check(summary.active == 2 && summary.contributing == 2 && summary.valuesValid && near(summary.decayPercent, 8.0)
            && summary.unknownExpiries == 1 && !summary.nextExpirySeconds,
        "Unknown timing retains a known native value without promising a next expiry; unrelated buffs are ignored");

  for (const auto invalid_value : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
                                   -0.04, std::numeric_limits<double>::max()}) {
    const std::array<Observation, 2> invalid{{
        {203039085, 0.04, false, 90},
        {3368332439, invalid_value, false, 60},
    }};
    summary = Summarize(invalid);
    Check(summary.active == 2 && !summary.valuesValid && std::isfinite(summary.decayPercent)
              && summary.decayPercent == 0,
          "An invalid or overflowing active value suppresses the total instead of displaying a plausible subtotal");
  }
  const std::array<Observation, 1> repeated_invalid{{
      {203039085, std::numeric_limits<double>::quiet_NaN(), false, 90},
  }};
  Check(SameNativeSnapshot(CanonicalRows(repeated_invalid), CanonicalRows(repeated_invalid)),
        "An unchanged unreadable numeric value must not flood diagnostics every second");
  Check(!SameNativeSnapshot(CanonicalRows(baseline), CanonicalRows({})),
        "Removing all observed amplifiers is a native-state change rather than another countdown tick");
}

void PlayerBuffLookup()
{
  using namespace std::chrono_literals;
  using Index = system_buffs::PlayerBuffIndex;
  Index                  index;
  const auto             now = Index::Clock::time_point{};
  std::array<int64_t, 5> ids{777, 203039085, 3592496735, 778, 203039085};
  int                    calls = 0;
  const auto             read  = [&](int i) {
    ++calls;
    return std::optional{ids[i]};
  };
  Check(!index.Current(true, 0, 5, now) && index.Rebuild(0, 5, now, read) && index.matches.size() == 3
            && index.matches[0].index == 1 && index.matches[1].id == 3592496735 && index.matches[2].index == 4
            && index.matches[2].id == index.matches[0].id,
        "cache only relevant positions, preserving duplicate order and Mantis candidates before ship selection");
  Check(index.Current(true, 0, 5, now + 1s) && calls == 5 && !index.Current(true, 0, 5, now + 5s)
            && !index.Current(false, 0, 5, now) && !index.Current(true, 1, 5, now) && !index.Current(true, 0, 6, now)
            && !index.Current(true, std::nullopt, 5, now),
        "player index expires and never follows another list, revision or size");
  ids[1] = 778;
  Check(index.Rebuild(1, 5, now, read) && index.matches.size() == 2 && index.matches[0].index == 2,
        "a same-size replacement drops the previous match");
  Check(!index.Rebuild(2, 5, now, [&](int i) { return i == 3 ? std::nullopt : read(i); }) && index.matches.empty()
            && !index.Current(true, 2, 5, now),
        "failed list observation cannot cache a partial set");
  Check(index.Rebuild({}, 5, now, read) && index.matches.size() == 2 && !index.Current(true, {}, 5, now),
        "a list with no trustworthy revision still enumerates normally");
  Check(index.Rebuild(3, 0, now, read) && index.matches.empty() && index.Current(true, 3, 0, now),
        "a known empty player list is reusable until invalidation");
}

void BuffFrameTimings()
{
  using namespace std::chrono_literals;
  using Window = system_buffs::FrameWindow;
  Window     window;
  auto       now     = Window::Clock::time_point{};
  int        reports = 0;
  const auto tick    = [&](int frame, auto elapsed) {
    now += elapsed;
    window.Tick(frame, now, [&](const Window::Marker& mark, const auto& times) {
      if (reports == 0)
        Check(mark.frame == 13 && mark.event == "create" && mark.sample == 1
                  && times == std::array<int64_t, 6>{10, 11, 12, 75, 14, 15},
              "Frame time covers the marked update and preserves its neighbors");
      else
        Check(mark.frame == 14 && mark.event == "switch" && times[2] == 75 && times[3] == 14,
              "Adjacent buff transitions have independent frame windows");
      ++reports;
    });
  };
  tick(10, 0us);
  tick(11, 10us);
  tick(12, 11us);
  tick(13, 12us);
  window.Mark(1, "create");
  tick(13, 5us);
  tick(14, 70us);
  window.Mark(2, "switch");
  tick(15, 14us);
  Check(reports == 0, "Do not log on the frame being timed");
  tick(16, 15us);
  tick(17, 16us);
  window.Mark(3, "refresh");
  tick(19, 1s);
  tick(20, 12us);
  tick(21, 12us);
  tick(22, 12us);
  tick(-1, 1s);
  window.Mark(4, "missing");
  Check(reports == 2 && window.pending.back().event.empty(), "Skipped or missing frames discard timing windows");
}

void MantisBuffs()
{
  using namespace system_buffs;
  static_assert(MantisBit(kAmplifiers) == 1 && MantisBit(kAmplifiers + 1) == 2 && MantisBit(kAmplifiers + 2) == 4);
  static_assert(MantisBit(kAmplifiers - 1) == 0 && MantisBit(kSlots) == 0);
  Check(NeedsMantisFallback(true, -1) && !NeedsMantisFallback(true, 0) && !NeedsMantisFallback(true, 7)
            && !NeedsMantisFallback(false, -1),
        "Only a selected Mantis with an unreadable automatic list needs the player fallback");
  toml::table effective;
  Check(Config::Parse({}, effective, false)->ui.mantis_buff_tracker, "Mantis timers default on");
  const auto decay = Config::Parse(toml::parse("[ui]\nmantis_buff_tracker = false"), effective, false);
  Check(!decay->ui.mantis_buff_tracker && decay->ui.hyperthermic_decay_tracker, "Mantis can be disabled separately");
  const auto mantis = Config::Parse(toml::parse("[ui]\nhyperthermic_decay_tracker = false"), effective, false);
  Check(mantis->ui.mantis_buff_tracker && !mantis->ui.hyperthermic_decay_tracker, "Mantis can run alone");

  std::array<Observation, 4> buffs{{
      {2880415454, 0.5, false, 59, 1, 590000000},
      {203039085, 0.04, false, 90, 74, 900000000},
      {3592496735, 1, false, 300, 1, 3000000000},
      {1163357351, 1, false, 70, 1, 700000000},
  }};
  Display                    native;
  int32_t                    mask = 0;
  for (const auto& effect : buffs) {
    if (auto slot = MantisSlot(effect.id)) {
      native.SetMantis(*slot, effect);
      mask |= MantisBit(*slot);
      Check(mask
                == (effect.id == 2880415454   ? 4
                    : effect.id == 3592496735 ? 5
                                              : 7),
            "Critical damage, attacks and chance have independent bits in acquisition order");
    }
  }
  Check(mask == 7 && !native.entries[0] && native.entries[kAmplifiers + 2]
            && native.entries[kAmplifiers + 2]->remainingSeconds == 59,
        "The ship list preserves timed Mantis positions without importing a Beam entry");
  auto expired    = buffs[0];
  expired.expired = true;
  native.SetMantis(kAmplifiers + 2, expired);
  Check(!native.entries[kAmplifiers + 2] && native.entries[kAmplifiers] && native.entries[kAmplifiers + 1],
        "A later expired duplicate removes only its own Mantis timer");
  int                        checks   = 0;
  bool                       eligible = false;
  const auto                 applies  = [&] {
    ++checks;
    return eligible;
  };
  Check(Slot(203039085, true, applies) == 0 && !Slot(203039085, false, applies) && !Slot(3758259646, true, applies)
            && !Slot(208132275, true, applies) && checks == 0,
        "Player buffs and unrelated consumables never query the selected fleet");
  Check(!Slot(3592496735, true, applies) && checks == 1, "An ineligible fleet cannot inherit a player timer");
  eligible = true;
  Check(Slot(3592496735, false, applies) == kAmplifiers && checks == 2, "A new ship gets a fresh eligibility check");
  const auto player = hyperthermic_decay::CanonicalRows(buffs);
  Display    selected;
  selected.AddAmplifiers(player);
  selected.AddMantis(buffs);
  Check(selected.entries[0] && Caption(0, false) == "51" && hyperthermic_decay::SummarizeRows(player).active == 1,
        "Mantis does not change the amplifier total or hostile level");
  constexpr auto attacks = kAmplifiers, chance = attacks + 1, damage = chance + 1;
  Check(selected.entries[attacks] && selected.entries[attacks]->id == 3592496735 && Caption(attacks, true) == "\u21c2"
            && selected.entries[chance] && selected.entries[chance]->id == 1163357351
            && Caption(chance, true) == "\u21c1" && selected.entries[damage]
            && selected.entries[damage]->id == 2880415454 && Caption(damage, true) == "\u21c0",
        "Each effect keeps the matching ACT symbol regardless of native list order");
  Check(Caption(attacks, false) == "+1" && Caption(chance, false) == "CC" && Caption(damage, false) == "CD",
        "Each timer stays identifiable while the hostile label font is unavailable");
  Check(Countdown(300) == "5m00s" && Countdown(61) == "1m01s" && Countdown(9) == "0m09s",
        "Mantis timers use the same minute and second units as other ship timers");

  auto partial = buffs;
  partial[1].value = std::numeric_limits<double>::quiet_NaN();
  Display independent;
  independent.AddAmplifiers(hyperthermic_decay::CanonicalRows(partial));
  independent.AddMantis(partial);
  Check(!independent.entries[0] && independent.entries[attacks] && independent.entries[chance]
            && independent.entries[damage],
        "An invalid amplifier suppresses the Beam total without hiding valid Actian effects");

  Display switched;
  switched.AddAmplifiers(player);
  Check(switched.entries[0] && !switched.entries[attacks] && !switched.entries[chance] && !switched.entries[damage],
        "Changing away from a Mantis leaves the player-wide amplifier");
  buffs[0].remainingSeconds = 0;
  buffs[2].expired          = true;
  buffs[3].remainingSeconds.reset();
  switched.AddMantis(buffs);
  Check(!switched.entries[attacks] && !switched.entries[chance] && !switched.entries[damage],
        "Expired buffs and an unavailable clock never get a fabricated timer");
  buffs[3].remainingSeconds = 280;
  buffs[3].expiryTicks      = 3400000000;
  Display refreshed;
  refreshed.AddMantis(buffs);
  Check(refreshed.entries[chance] && refreshed.entries[chance]->remainingSeconds == 280
            && !hyperthermic_decay::SameNativeObservation(*selected.entries[chance], *refreshed.entries[chance]),
        "A new expiry refreshes the native context even when the value is unchanged");
}

void StringHelpers()
{
  Check(StrSplit(" a, ,b ,", ',') == std::vector<std::string>{"a", "b"}, "StrSplit trims and drops empty tokens");
  Check(StrSplit("", ',').empty(), "StrSplit of nothing");
  // A view into a longer string must not pick up the text after it.
  constexpr std::string_view padded = " warp  ";
  Check(AsciiStrToUpper(StripAsciiWhitespace(padded)) == "WARP", "upper-casing a trimmed view");
  Check(AsciiStrToLower("FeDeRaTiOn") == "federation", "lower-casing");
}

void Timestamps()
{
  Check(ParseUtcTimestamp("1970-01-01T00:00:00") == 0, "epoch");
  Check(ParseUtcTimestamp("2024-05-01T12:34:56Z") == 1714566896, "UTC with zone suffix");
  Check(ParseUtcTimestamp("2024-05-01T12:34:56.789Z") == 1714566896, "fraction ignored");
  Check(ParseUtcTimestamp("2024-02-30T00:00:00") == std::nullopt, "invalid date");
  Check(ParseUtcTimestamp("2024-05-01 12:34:56") == std::nullopt, "wrong separator");
  Check(ParseUtcTimestamp("") == std::nullopt, "empty");
}

void ToastText()
{
  using namespace toast_text;
  const std::vector<std::string> values{"Kirk", "7", ""};
  Check(FormatPlaceholders("{0} scored {1}", values) == "Kirk scored 7", "plain placeholders");
  Check(FormatPlaceholders("Lv.{1:000}", values) == "Lv.007", "zero-padded placeholder");
  Check(FormatPlaceholders("{0}{0}", values) == "KirkKirk", "repeated placeholder");
  Check(FormatPlaceholders("{10} and {1}", values) == "{10} and 7", "{1} does not match {10}");
  Check(FormatPlaceholders("{2} stays", values) == "{2} stays", "empty values are left alone");
  Check(FormatPlaceholders("{1:x2}", values) == "7", "other formats are filled unpadded");
  const std::vector<std::string> literal_values{"{1}", "Enterprise"};
  Check(FormatPlaceholders("{0} vs {1}", literal_values) == "{1} vs Enterprise",
        "replacement text stays literal instead of being interpreted as another placeholder");
  Check(FormatPlaceholders("{00} {+1} {99999999999999999999999999} {0", values)
            == "{00} {+1} {99999999999999999999999999} {0",
        "malformed, overflowing and unclosed placeholders remain unchanged");
  Check(StripRichText("<color=#FF0000>Red</color> <b>bold</b>") == "Red bold", "rich text tags removed");
  Check(StripRichText("a < b") == "a < b", "an unclosed '<' is text");
  Check(TitleCase("USS ENTERPRISE-D") == "Uss Enterprise-D", "title case");
  Check(HullKeyName("Hull_L30_Destroyer_Klingon_LIVE") == "Lv.30 Destroyer Klingon", "hull key with level");
  Check(HullKeyName("Hull_BORG_CUBE") == "Borg Cube", "hull key without level");
}

void ShipNames()
{
  Check(NormalizeShipName("  U.S.S. Enterprise-D ") == "ENTERPRISE D", "ship names drop USS and punctuation");
  Check(NormalizeShipName("d'deridex__b") == "DDERIDEX B", "ship names collapse separators");
  const auto academy = ShipNameWords("Academy Athena");
  Check(ShipNameMatches(academy, ShipNameWords("athena")), "a ship name matches its last word");
  Check(ShipNameMatches(academy, ShipNameWords("ACADEMY ATHENA")), "a ship name matches all its words");
  Check(!ShipNameMatches(academy, ShipNameWords("academy")), "a ship name does not match its first word");
  Check(!ShipNameMatches(academy, ShipNameWords("")), "an empty pattern matches nothing");
  Check(!ShipNameMatches(ShipNameWords("Thena"), ShipNameWords("Athena")), "words match whole");
}

void SearchText()
{
  Check(SearchMatches("Temporal Shard", "temporal"), "search ignores case");
  Check(SearchMatches("Temporal Shard", "shard temp"), "search words match anywhere, in any order");
  Check(SearchMatches("Temporal Shard", "shard\ttemp\r\n"), "pasted whitespace separates search words");
  Check(SearchMatches("Temporal Shard", "  "), "an empty search matches everything");
  Check(!SearchMatches("Temporal Shard", "temporal mastery"), "every search word must match");
  Check(SearchMatches("K'T'INGA SCALE REPLICA", "ktinga"), "search ignores symbols in the name");
  Check(SearchMatches("Ktinga Scale", "k't'inga"), "search ignores symbols in the search");
  Check(SearchMatches("U.S.S. Discovery Scale Replica", "uss disc"), "dotted names match without dots");
  Check(SearchMatches("Temporal Shard", "'"), "a search of only symbols matches everything");
}

void Chords()
{
  const auto chord = KeyChord::Parse("ctrl-shift-f1");
  Check(chord.key == unity::KeyCode::F1, "chord key");
  Check(chord.modifiers.size() == 2, "chord modifiers");
  Check(chord.Text() == "CTRL-SHIFT-F1", "chord text");
  Check(chord.Hint() == "^+F1", "chord badge");
  Check(KeyChord::Parse("SHIFT-+").Hint() == "+PLS", "plus key as the primary key");
  Check(KeyChord::Parse("CTRL").key == unity::KeyCode::None, "modifier alone has no key");
  Check(KeyChord::Parse("NONSENSE").key == unity::KeyCode::None, "unknown key");
  Check(KeyChord::Parse("CTRL-A-B").key == unity::KeyCode::B && KeyChord::Parse("CTRL-A-B").Text() == "CTRL-B",
        "with two keys the last counts, and the text shows it");
  Check(KeyChord::Parse("pgup-lshift").Hint() == "<+PU", "modifiers come first in the badge");
}

void KeyRanges()
{
  for (const auto [name, key] : {std::pair{"A", unity::KeyCode::A},
                                 {"Z", unity::KeyCode::Z},
                                 {"0", unity::KeyCode::Alpha0},
                                 {"9", unity::KeyCode::Alpha9},
                                 {"F1", unity::KeyCode::F1},
                                 {"F9", unity::KeyCode::F9},
                                 {"F10", unity::KeyCode::F10},
                                 {"F15", unity::KeyCode::F15},
                                 {"KEY0", unity::KeyCode::Keypad0},
                                 {"KEY9", unity::KeyCode::Keypad9}}) {
    const auto chord = KeyChord::Parse(name);
    Check(chord.key == key && chord.Text() == name && chord.Hint() == name, "key range and display compatibility");
  }
  for (const auto name : {"F0", "F16", "F01", "F1X", "KEY00", "KEY10", "KEY", "KEY1X", "F999999999999"})
    Check(KeyChord::Parse(name).key == unity::KeyCode::None, "out-of-range and noncanonical names stay invalid");
}

void DefaultBindings()
{
  const auto fixture = toml::parse_file(STFC_SHORTCUT_DEFAULTS);
  for (const auto [extended, experimental] : {std::pair{false, false}, {false, true}, {true, false}, {true, true}}) {
    const auto parsed = Load("", extended, experimental);
    for (const auto& [tier, entries] : fixture) {
      const bool enabled = tier == "always" || (extended && (tier == "extended" || experimental));
      for (const auto& [key, expected] : *entries.as_table()) {
        if (key == "ui_scaleviewerup" || key == "ui_scaleviewerdown") {
          Check(!parsed["shortcuts"][key.str()] && !parsed["shortcuts_source"][key.str()],
                "retired viewer chords are absent from effective shortcuts");
          continue;
        }
        if (enabled) {
          Check(Value(parsed, "shortcuts", key.str()) == expected.value_or(std::string{}),
                "default chord compatibility");
          Check(Value(parsed, "shortcuts_source", key.str()) == "default", "default binding source compatibility");
        } else
          Check(!parsed["shortcuts"][key.str()], "optional shortcut gates stay unchanged");
      }
    }
  }
}

void EventTrackerShortcutBindings()
{
  using unity::KeyCode;
  const auto defaults = Load("", false);
  Check(Value(defaults, "shortcuts", "toggle_event_tracker") == "SHIFT-T"
            && Value(defaults, "shortcuts_source", "toggle_event_tracker") == "default",
        "the event tracker shortcut is available without extended hotkeys");
  Hold({KeyCode::T});
  Check(!Shortcut::IsDown(Action::kToggleEventTracker) && Shortcut::IsDown(Action::kShowAwayTeam),
        "bare T still opens Away Teams");
  for (const auto shift : {KeyCode::LeftShift, KeyCode::RightShift}) {
    Hold({shift, KeyCode::T});
    Check(Shortcut::IsDown(Action::kToggleEventTracker) && !Shortcut::IsDown(Action::kShowAwayTeam),
          "either Shift key toggles the tracker without opening Away Teams");
  }
  Hold({});
  Load("");
  Hold({KeyCode::LeftControl, KeyCode::T});
  Check(!Shortcut::IsDown(Action::kToggleEventTracker) && Shortcut::IsDown(Action::kTogglePreviewRecall),
        "Ctrl+T remains available to the extended recall shortcut");
  Hold({});
  Load("[shortcuts]\ntoggle_event_tracker='ALT-F8'\n", false);
  Hold({KeyCode::LeftShift, KeyCode::T});
  Check(!Shortcut::IsDown(Action::kToggleEventTracker), "rebinding the tracker releases Shift+T");
  Hold({KeyCode::LeftAlt, KeyCode::F8});
  Check(Shortcut::IsDown(Action::kToggleEventTracker), "the tracker uses its configured chord");
  Hold({});
  Load("[shortcuts]\ntoggle_event_tracker='NONE'\n", false);
  Check(!Shortcut::HasBinding(Action::kToggleEventTracker), "the tracker shortcut can be unbound");
  const auto fallback = Load("[shortcuts]\ntoggle_event_tracker='UNKNOWN_KEY'\n", false);
  Check(Value(fallback, "shortcuts", "toggle_event_tracker") == "SHIFT-T"
            && Value(fallback, "shortcuts_source", "toggle_event_tracker") == "default",
        "an invalid tracker binding falls back to the standard chord");
}

void AbilityRecoveryPatch()
{
  toml::table effective;
  const auto  defaults = Config::Parse({}, effective, false);
  Check(defaults->patches.abilitybuttonrecoveryhooks, "ability-button recovery defaults on without a new file key");
  for (bool hotkeys : {false, true})
    for (bool recovery : {false, true}) {
      toml::table input;
      input.insert("patches", toml::table{{"hotkeyhooks", hotkeys}, {"abilitybuttonrecoveryhooks", recovery}});
      const auto parsed = Config::Parse(input, effective, false);
      Check(parsed->patches.hotkeyhooks == hotkeys && parsed->patches.abilitybuttonrecoveryhooks == recovery,
            "recovery and hotkey startup groups parse independently in all four combinations");
      Check(effective["patches"]["abilitybuttonrecoveryhooks"].value<bool>() == recovery,
            "effective settings retain the independent recovery patch request");
    }
}

void DoublePressTimingSettings()
{
  toml::table effective;
  const auto  defaults = Config::Parse({}, effective, false);
  Check(defaults->control.select_timer == 500 && defaults->ui.disable_escape_exit_timer == 0
            && defaults->ui.disable_escape_exit,
        "ship locate and blocked Escape keep their independent 500/0 ms defaults");
  for (const int configured : {std::numeric_limits<int>::min(), -1, 0, 500, 1500, std::numeric_limits<int>::max()}) {
    const auto parsed   = Config::Parse(toml::table{{"control", toml::table{{"select_timer", configured}}},
                                                    {"ui", toml::table{{"disable_escape_exit_timer", configured}}}},
                                        effective, false);
    const auto expected = std::max(configured, 0);
    Check(parsed->control.select_timer == expected && parsed->ui.disable_escape_exit_timer == expected
              && effective["control"]["select_timer"].value<int>() == expected
              && effective["ui"]["disable_escape_exit_timer"].value<int>() == expected,
          "legacy negative timing values stay disabled while nonnegative accessibility values and vars agree");
  }
  for (const auto invalid : {"[]", "'500'", "1.5", "2147483648"}) {
    const auto source =
        std::string("[control]\nselect_timer=") + invalid + "\n[ui]\ndisable_escape_exit_timer=" + invalid;
    const auto parsed = Config::Parse(toml::parse(source), effective, false);
    Check(parsed->control.select_timer == 500 && parsed->ui.disable_escape_exit_timer == 0
              && effective["control"]["select_timer"].value<int>() == 500
              && effective["ui"]["disable_escape_exit_timer"].value<int>() == 0,
          "mistyped or overflowing timing settings retain each setting's own default");
  }
  const auto independent = Config::Parse(
      toml::table{{"control", toml::table{{"select_timer", 0}}},
                  {"ui", toml::table{{"disable_escape_exit", false}, {"disable_escape_exit_timer", 1500}}}},
      effective, false);
  Check(independent->control.select_timer == 0 && independent->ui.disable_escape_exit_timer == 1500
            && !independent->ui.disable_escape_exit,
        "ship locate, Escape window and Escape blocking parse independently");
}

void AllianceGamesResearchSetting()
{
  toml::table effective;
  const auto  defaults = Config::Parse({}, effective, false);
  Check(defaults->ui.show_alliance_games_research && defaults->patches.alliancegamesstorehooks
            && effective["ui"]["show_alliance_games_research"].value<bool>() == true,
        "missing Alliance Games research preference preserves the released enabled behavior and hook default");
  for (const auto invalid : {"[]", "'false'"}) {
    const auto parsed =
        Config::Parse(toml::parse(std::string("[ui]\nshow_alliance_games_research=") + invalid), effective, false);
    Check(parsed->ui.show_alliance_games_research && parsed->patches.alliancegamesstorehooks
              && effective["ui"]["show_alliance_games_research"].value<bool>() == true,
          "mistyped research preferences retain the enabled default and truthful effective setting");
  }
  for (bool hooks : {false, true})
    for (bool research : {false, true}) {
      toml::table input{{"patches", toml::table{{"alliancegamesstorehooks", hooks}}},
                        {"ui", toml::table{{"show_alliance_games_research", research}}}};
      const auto  parsed = Config::Parse(input, effective, false);
      Check(parsed->ui.show_alliance_games_research == research && parsed->patches.alliancegamesstorehooks == hooks,
            "research visibility and Alliance Games hook installation parse independently");
      Check(effective["ui"]["show_alliance_games_research"].value<bool>() == research
                && effective["patches"]["alliancegamesstorehooks"].value<bool>() == hooks,
            "effective configuration preserves explicit research opt-out and the independent emergency switch");
    }
}

void MiningTargetOpcSetting()
{
  toml::table effective;
  const auto  defaults = Config::Parse({}, effective, false);
  Check(!defaults->ui.mining_target_opc && defaults->ui.highlight_opc_fleets && defaults->ui.fleet_hud_opc_eta
            && effective["ui"]["mining_target_opc"].value<bool>() == false,
        "opponent mining indicators default off while own fleet cargo indicators remain enabled");
  for (const auto invalid : {"[]", "'true'"}) {
    const auto parsed =
        Config::Parse(toml::parse(std::string("[ui]\nmining_target_opc=") + invalid), effective, false);
    Check(!parsed->ui.mining_target_opc && effective["ui"]["mining_target_opc"].value<bool>() == false,
          "mistyped opponent mining preferences retain the explicit opt-in default");
  }
  for (bool target : {false, true})
    for (bool highlight : {false, true}) {
      const auto parsed =
          Config::Parse(toml::table{{"ui", toml::table{{"mining_target_opc", target},
                                                       {"highlight_opc_fleets", highlight}}}},
                        effective, false);
      Check(parsed->ui.mining_target_opc == target && parsed->ui.highlight_opc_fleets == highlight
                && parsed->ui.fleet_hud_opc_eta
                && effective["ui"]["mining_target_opc"].value<bool>() == target
                && effective["ui"]["highlight_opc_fleets"].value<bool>() == highlight,
            "opponent opt-in and own fleet highlighting parse independently without changing fleet ETA");
    }
}

void MiningPreviewControls()
{
  toml::table effective;
  Check(Config::Parse({}, effective, false)->ui.mining_preview_cargo_first,
        "mining preview defaults to cargo before ship");
  for (bool automatic : {false, true})
    for (bool players : {false, true})
      for (bool cargo_first : {false, true}) {
        const auto config = Config::Parse(toml::table{{"ui", toml::table{{"show_cargo_default", automatic},
                                                                         {"show_player_cargo", players},
                                                                         {"mining_preview_cargo_first", cargo_first}}}},
                                          effective, false);
        Check(config->ui.mining_preview_cargo_first == cargo_first,
              "mining first card parses independently of general/player cargo settings");
      }
  Load("[shortcuts]\ncycle_mining_preview='CMD-F8'\naction_view='V'\n");
  Hold({unity::KeyCode::LeftCommand, unity::KeyCode::F8});
  Check(Shortcut::IsDown(Action::kCycleMiningPreview) && !Shortcut::IsDown(Action::kActionView),
        "mining cycle accepts a Mac Command binding independently of target details");
  Hold({});
  Load("[shortcuts]\ncycle_mining_preview=''\naction_view='V'\n");
  Hold({unity::KeyCode::V});
  Check(!Shortcut::HasBinding(Action::kCycleMiningPreview) && Shortcut::IsDown(Action::kActionView),
        "unbinding mining cycle leaves generic target details bound");
  Hold({});
  auto inherited = Load("[shortcuts]\naction_view='cmd-f8|Mouse4'\n");
  Check(Shortcut::Describe(Action::kCycleMiningPreview) == "CMD-F8 | MOUSE4"
            && Value(inherited, "shortcuts", "cycle_mining_preview") == "CMD-F8 | MOUSE4"
            && Value(inherited, "shortcuts_source", "cycle_mining_preview") == "inherited:action_view",
        "an absent mining binding preserves legacy alternatives and records their canonical source");
  for (const auto* disabled : {"", "NONE"}) {
    inherited = Load(std::string("[shortcuts]\naction_view='") + disabled + "'\n");
    Check(!Shortcut::HasBinding(Action::kCycleMiningPreview)
              && Value(inherited, "shortcuts", "cycle_mining_preview") == "NONE",
          "a deliberately disabled legacy view binding keeps mining cycling disabled");
    inherited = Load(std::string("[shortcuts]\naction_view='CMD-F8'\ncycle_mining_preview='") + disabled + "'\n");
    Check(!Shortcut::HasBinding(Action::kCycleMiningPreview) && Shortcut::Describe(Action::kActionView) == "CMD-F8"
              && Value(inherited, "shortcuts_source", "cycle_mining_preview") == "config",
          "an explicit disabled mining binding wins over a custom legacy view binding");
  }
  inherited = Load("[shortcuts]\naction_view='CMD-F8'\ncycle_mining_preview='F7'\n");
  Check(Shortcut::Describe(Action::kCycleMiningPreview) == "F7" && Shortcut::Describe(Action::kActionView) == "CMD-F8"
            && Value(inherited, "shortcuts_source", "cycle_mining_preview") == "config",
        "an explicit mining shortcut overrides inheritance without changing the legacy action");

  Load("");
  const std::array first_view{std::string("F7")};
  Check(Shortcut::Replace(Action::kActionView, first_view, Shortcut::Read(Action::kActionView).generation)
            && Shortcut::Describe(Action::kCycleMiningPreview) == "F7",
        "an inherited mining shortcut follows a live target-details edit before any explicit binding exists");
  Load("[shortcuts]\naction_view='F7'\n");
  Check(Shortcut::Describe(Action::kCycleMiningPreview) == "F7",
        "the first target-details edit resolves identically after reload");
  const std::array mining_only{std::string("F8")};
  Check(Shortcut::Replace(Action::kCycleMiningPreview, mining_only,
                          Shortcut::Read(Action::kCycleMiningPreview).generation),
        "editing the inherited mining action creates an independent binding");
  const std::array next_view{std::string("F9")};
  Check(Shortcut::Replace(Action::kActionView, next_view, Shortcut::Read(Action::kActionView).generation)
            && Shortcut::Describe(Action::kCycleMiningPreview) == "F8",
        "later target-details edits leave an explicit mining binding alone");
}

void LoadingArtworkPolicy()
{
  for (bool transition : {false, true})
    for (bool black : {false, true}) {
      toml::table input;
      input.insert("graphics", toml::table{{"loader_transition", transition},
                                           {"loader_transition_black", black},
                                           {"loader_image", "custom/loading.png"}});
      toml::table effective;
      const auto  parsed = Config::Parse(input, effective, false);
      Check(parsed->graphics.loader_transition_black == (!transition || black),
            "transition customization preserves requested mode independently of embedded background policy");
      Check(parsed->graphics.loader_image == "custom/loading.png", "runtime custom image request is retained");
      Check(effective["graphics"]["loader_transition_black"].value<bool>() == (!transition || black),
            "effective transition mode matches the applied policy");
    }
}

void Loading()
{
  auto parsed = Load(R"(
    [shortcuts]
    show_galaxy = "CTRL-G | F8"
    show_system = ""
    show_events = "BOGUS"
    quit = 42
    set_hotkeys_disble = "F3"
  )");
  Check(Shortcut::Describe(Action::kShowGalaxy) == "CTRL-G | F8", "both alternatives bound");
  Check(Shortcut::Hint(Action::kShowGalaxy) == "^G", "badge shows the first alternative");
  Check(Value(parsed, "shortcuts", "show_galaxy") == "CTRL-G | F8", "vars records the bindings");
  Check(Value(parsed, "shortcuts_source", "show_galaxy") == "config", "source is the settings file");

  Check(!Shortcut::HasBinding(Action::kShowSystem), "an empty string disables the binding");
  Check(Value(parsed, "shortcuts", "show_system") == "NONE", "disabled binding recorded as NONE");

  Check(Shortcut::Describe(Action::kShowEvents) == std::string("SHIFT-E"),
        "a binding with no valid key falls back to the default");
  Check(Value(parsed, "shortcuts_source", "show_events") == "default", "fallback recorded as default");
  Check(Shortcut::Describe(Action::kQuit) == std::string("F10"), "a non-string falls back too");

  Check(Shortcut::Describe(Action::kDisableHotKeys) == "F3", "deprecated alias still binds");
  Check(Value(parsed, "shortcuts_source", "set_hotkeys_disabled") == "alias:set_hotkeys_disble", "alias source");

  Check(Shortcut::HasBinding(Action::kShowBookmarks), "extended shortcuts load when extended");
  parsed = Load("");
  Check(Shortcut::Describe(Action::kQuit) == "F10", "loading again replaces earlier bindings");
  Check(!Shortcut::HasBinding(Action::kShowLookup), "experimental shortcuts need experimental");
  parsed = Load("", false);
  Check(!Shortcut::HasBinding(Action::kShowBookmarks), "extended shortcuts are skipped otherwise");
  Check(Value(parsed, "shortcuts", "show_bookmarks") == "<missing>", "skipped shortcuts are not recorded");
}

void HudMenuScaleSettings()
{
  toml::table effective;
  const auto legacy = Config::Parse(toml::parse("[graphics]\nui_scale = 0.65"), effective, false);
  Check(legacy->graphics.ui_scale == 0.65f && legacy->graphics.ui_scale_menu == 0.0f
            && legacy->graphics.ui_scale_ship_label == 0.0f,
        "existing HUD preferences survive and labels follow that HUD when their preference is absent");
  const auto independent =
      Config::Parse(toml::parse("[graphics]\nui_scale = 0.65\nui_scale_menu = 1.1"), effective, false);
  Check(independent->graphics.ui_scale == 0.65f && independent->graphics.ui_scale_menu == 1.1f,
        "menu overrides do not replace the HUD preference");
  const auto menu_only = Config::Parse(toml::parse("[graphics]\nui_scale_menu = 0.9"), effective, false);
  Check(menu_only->graphics.ui_scale == 0.0f && menu_only->graphics.ui_scale_menu == 0.9f,
        "a menu override can coexist with native HUD scaling");
  const auto icon_only = Config::Parse(toml::parse("[graphics]\nui_scale_ship_icon = 1.75"), effective, false);
  Check(icon_only->graphics.ui_scale_ship_icon == 1.75f && icon_only->graphics.ui_scale_ship == 1.0f,
        "a ship icon preference keeps the native hull size");
  const auto labels_only = Config::Parse(toml::parse("[graphics]\nui_scale_ship_label = 1.25"), effective, false);
  Check(labels_only->graphics.ui_scale_ship_label == 1.25f && labels_only->graphics.ui_scale_ship_icon == 1.0f
            && labels_only->graphics.ui_scale == 0.0f && labels_only->graphics.ui_scale_menu == 0.0f,
        "a ship label preference leaves the HUD, menu and icon scales at their defaults");
  const auto native_labels =
      Config::Parse(toml::parse("[graphics]\nui_scale = 0.65\nui_scale_ship_label = 1.0"), effective, false);
  Check(native_labels->graphics.ui_scale_ship_label == 1.0f,
        "an explicit native-sized ship label remains a custom preference");
  const auto invalid_labels = Config::Parse(toml::parse("[graphics]\nui_scale_ship_label = -1.0"), effective, false);
  Check(invalid_labels->graphics.ui_scale_ship_label == 0.0f, "invalid ship label scale falls back to Follow HUD");
  const auto legacy_viewer_file = toml::parse(R"(
    [graphics]
    ui_scale = 0.65
    ui_scale_menu = 1.1
    ui_scale_ship = 0.8
    ui_scale_viewer = 1.2
    [shortcuts]
    ui_scaleviewerup = "ALT-F12"
    ui_scaleviewerdown = "ALT-F11"
  )");
  const auto legacy_viewer = Config::Parse(legacy_viewer_file, effective, false);
  Check(legacy_viewer->graphics.ui_scale == 0.65f && legacy_viewer->graphics.ui_scale_menu == 1.1f
            && legacy_viewer->graphics.ui_scale_ship == 0.8f && legacy_viewer->graphics.ui_scale_ship_icon == 1.0f
            && !effective["graphics"]["ui_scale_viewer"],
        "a retired viewer override coexists with independent HUD, menu and ship scales");
  Check(!effective["shortcuts"]["ui_scaleviewerup"] && !effective["shortcuts"]["ui_scaleviewerdown"]
            && Value(effective, "shortcuts", "ui_scaleup") == "PGUP"
            && Value(effective, "shortcuts", "ui_scaledown") == "PGDOWN"
            && Value(effective, "shortcuts", "ui_scaleshipup") == "CTRL-PGUP"
            && Value(effective, "shortcuts", "ui_scaleshipdown") == "CTRL-PGDOWN"
            && Value(effective, "shortcuts", "ui_scaleshipiconup") == "SHIFT-PGUP"
            && Value(effective, "shortcuts", "ui_scaleshipicondown") == "SHIFT-PGDOWN"
            && Value(effective, "shortcuts", "ui_scaleshiplabelup") == "ALT-PGUP"
            && Value(effective, "shortcuts", "ui_scaleshiplabeldown") == "ALT-PGDOWN",
        "retired custom viewer chords do not route to the active scale actions");
  const auto viewer_only = Config::Parse(toml::parse("[graphics]\nui_scale_viewer = 1.2"), effective, false);
  Check(viewer_only->graphics.ui_scale == 0.0f && viewer_only->graphics.ui_scale_menu == 0.0f
            && viewer_only->graphics.ui_scale_ship == 1.0f && !effective["graphics"]["ui_scale_viewer"],
        "a viewer-only TOML retains the native HUD, menu and ship defaults");
}

// The English example documents every setting. Each key it sets must be one the mod reads, and none may be
// rejected: otherwise the example and the reader have drifted apart.
void ExampleSettings()
{
  // TODO(alex): auto_confirm_discovery is documented but has never been read by any release; drop it from the
  // examples, or implement it.
  static const std::set<std::string> kDocumentedButUnread{"ui.auto_confirm_discovery"};

  std::vector<std::string> rejected;
  auto                     logger = std::make_shared<spdlog::logger>(
      "settings", std::make_shared<spdlog::sinks::callback_sink_mt>([&](const spdlog::details::log_msg& message) {
        if (message.level >= spdlog::level::warn)
          rejected.emplace_back(message.payload.data(), message.payload.size());
      }));
  const auto previous = spdlog::default_logger();
  spdlog::set_default_logger(logger);

  auto example = toml::parse_file(STFC_EXAMPLE_SETTINGS);
  // Experimental settings and shortcuts are only read with this on.
  example["control"].as_table()->insert_or_assign("enable_experimental", true);
  toml::table effective;
  const auto  config = Config::Parse(example, effective, false);
  spdlog::set_default_logger(previous);

  for (const auto& message : rejected)
    std::cerr << "rejected: " << message << '\n';
  Check(rejected.empty(), "the example parses without warnings");

  // Every value the example sets appears among the values the mod used.
  const std::function<void(const toml::table&, const toml::table*, const std::string&)> compare =
      [&](const toml::table& documented, const toml::table* used, const std::string& path) {
        for (const auto& [key, node] : documented) {
          const auto  name = path.empty() ? std::string(key.str()) : path + "." + std::string(key.str());
          const auto* next = used ? used->get(key) : nullptr;
          if (const auto* table = node.as_table()) {
            compare(*table, next ? next->as_table() : nullptr, name);
          } else if (!next && !kDocumentedButUnread.contains(name)) {
            std::cerr << "unread setting: " << name << '\n';
            Check(false, "every example setting is read");
          }
        }
      };
  compare(example, &effective, "");

  Check(config->graphics.ui_scale == 0.0f, "example selects the game's own HUD scale");
  Check(config->graphics.ui_scale_menu == 0.0f, "example selects the game's own menu scale");
  Check(config->ui.hud_q_trials == MissionHudVisibility::kAuto
            && config->ui.hud_field_training == MissionHudVisibility::kAuto
            && config->ui.hud_outposts == MissionHudVisibility::kAuto
            && config->ui.hud_missions == MissionHudVisibility::kAuto,
        "example HUD settings use native visibility");
}

void NotificationAudio()
{
  struct Fixture {
    NotificationSound sound;
    std::string_view  name;
    size_t            bytes;
  };
  constexpr Fixture fixtures[] = {
      {NotificationSound::kNone, "none", 0},
      {NotificationSound::kDefault, "default", 17240},
      {NotificationSound::kInfo, "info", 18918},
      {NotificationSound::kSuccess, "success", 26148},
      {NotificationSound::kWarning, "warning", 31264},
      {NotificationSound::kAlarm, "alarm", 37440},
      {NotificationSound::kArrival, "arrival", 26146},
      {NotificationSound::kSoft, "soft", 19976},
      {NotificationSound::kPing, "ping", 8422},
      {NotificationSound::kRepair, "repair", 27912},
      {NotificationSound::kSoftGlass, "soft_glass", 40616},
      {NotificationSound::kBrightDing, "bright_ding", 25622},
      {NotificationSound::kWarmBell, "warm_bell", 47672},
      {NotificationSound::kTinyDing, "tiny_ding", 22976},
  };
  static_assert(std::size(fixtures) == static_cast<size_t>(NotificationSound::kCount));
  for (const auto& fixture : fixtures) {
    toml::table effective;
    const auto  config =
        Config::Parse(toml::parse(std::string("[audio]\nalert_victory = \"") + AsciiStrToUpper(fixture.name) + "\""),
                      effective, false);
    Check(NotificationSoundName(fixture.sound) == fixture.name && config->audio.alert_victory.sound == fixture.sound,
          "cue names round-trip");
    const auto data = NotificationSoundBytes(fixture.sound);
    Check(data.size() == fixture.bytes, "cue length matches the reference clip");
    Check(NotificationSoundBytes(fixture.sound).data() == data.data(), "cue data stays cached");
    if (data.empty())
      continue;
    const auto word = [&](size_t at) {
      return uint32_t(data[at]) | uint32_t(data[at + 1]) << 8 | uint32_t(data[at + 2]) << 16
             | uint32_t(data[at + 3]) << 24;
    };
    Check(std::string_view(reinterpret_cast<const char*>(data.data()), 4) == "RIFF"
              && std::string_view(reinterpret_cast<const char*>(data.data() + 8), 8) == "WAVEfmt ",
          "WAV signature");
    Check(word(4) == data.size() - 8 && word(40) == data.size() - 44, "WAV chunk lengths");
    Check(word(24) == 44100 && word(28) == 88200 && data[20] == 1 && data[22] == 1 && data[34] == 16,
          "cue data is 44.1kHz mono 16-bit PCM");
    if (fixture.sound >= NotificationSound::kSoftGlass) {
      Check(data[44] == 0 && data[45] == 0 && data[data.size() - 2] == 0 && data.back() == 0,
            "single dings start and finish at zero to avoid clicks");
      int32_t peak = 0;
      for (size_t at = 44; at < data.size(); at += 2) {
        const int32_t raw = data[at] | uint32_t(data[at + 1]) << 8;
        peak              = std::max(peak, std::abs(raw < 32768 ? raw : raw - 65536));
      }
      Check(peak >= 8500 && peak <= 8530, "single dings have matching notification-level peaks without clipping");
    }
  }
  // Settings parsing trims and lower-cases, so " none " is a valid name there.
  for (const auto& [name, expected] :
       std::initializer_list<std::pair<std::string_view, NotificationSound>>{{"off", NotificationSound::kNone},
                                                                             {"silent", NotificationSound::kNone},
                                                                             {"victory", NotificationSound::kSuccess},
                                                                             {"warn", NotificationSound::kWarning},
                                                                             {"attack", NotificationSound::kAlarm},
                                                                             {"arrive", NotificationSound::kArrival},
                                                                             {"quiet", NotificationSound::kSoft},
                                                                             {"repaired", NotificationSound::kRepair},
                                                                             {"unknown", NotificationSound::kNone}}) {
    toml::table effective;
    const auto config = Config::Parse(toml::parse(std::string("[audio]\nalert_defeat = \"") + std::string(name) + "\""),
                                      effective, false);
    Check(config->audio.alert_defeat.sound == expected,
          "legacy cue aliases remain valid; unknown sources remain inactive until preparation");
  }
  Check(NotificationSoundBytes(NotificationSound::kCount).empty()
            && NotificationSoundBytes(static_cast<NotificationSound>(255)).empty(),
        "invalid cues have no WAV data");
}

void DailyFactionSettings()
{
  const std::vector<std::string> all{"federation", "klingon", "romulan"};
  toml::table                    effective;
  for (const auto text : {"", "[ui]\ndaily_bulk_claim_factions = \"\"", "[ui]\ndaily_bulk_claim_factions = \"   \""}) {
    const auto config = Config::Parse(toml::parse(text), effective, false);
    Check(config->ui.daily_bulk_claim_factions == all, "missing and blank faction filters select all main factions");
    Check(effective["ui"]["daily_bulk_claim_factions"].value<std::string>() == "federation,klingon,romulan",
          "effective settings materialize the explicit daily faction default");
    Check(!config->ui.auto_confirm_alliance_contribution, "alliance contribution confirmation is opt-in");
  }
  for (const auto filter : {"none", "NONE,federation"}) {
    const auto config = Config::Parse(toml::parse(std::string("[ui]\ndaily_bulk_claim_factions = \"") + filter + "\""),
                                      effective, false);
    Check(config->ui.daily_bulk_claim_factions == std::vector<std::string>{"none"}, "none overrides named factions");
  }
  const auto config = Config::Parse(
      toml::parse(
          "[ui]\ndaily_bulk_claim_factions = \"Federation,romulan\"\nauto_confirm_alliance_contribution = true"),
      effective, false);
  Check(config->ui.daily_bulk_claim_factions == std::vector<std::string>{"federation", "romulan"},
        "named faction filters remain case-insensitive");
  Check(config->ui.auto_confirm_alliance_contribution, "alliance contribution setting survives parsing");
}

void UpstreamSettings()
{
  toml::table effective;
  const auto  defaults = Config::Parse(toml::table{}, effective, false);
  Check(defaults->graphics.galaxy_extended_selection && defaults->graphics.galaxy_multi_select
            && defaults->graphics.galaxy_station_housing && defaults->graphics.galaxy_starbase_systems
            && defaults->graphics.galaxy_overlays[0],
        "Galaxy helpers default on while the Default layer remains selected");
  const auto galaxy = Config::Parse(toml::parse(R"(
    [graphics]
    galaxy_extended_selection = true
    galaxy_multi_select = true
    galaxy_station_housing = true
    galaxy_starbase_systems = true
    galaxy_overlay_default = false
    galaxy_overlay_mining = true
    galaxy_overlay_hostiles = true
    galaxy_overlay_hazards = true
    galaxy_label_major_detail = " ALWAYS "
    galaxy_label_minor_detail = "THRESHOLD"
    galaxy_label_minor_threshold = 0.35
  )"),
                                    effective, false);
  Check(galaxy->graphics.galaxy_extended_selection && galaxy->graphics.galaxy_multi_select
            && galaxy->graphics.galaxy_station_housing && galaxy->graphics.galaxy_starbase_systems
            && !galaxy->graphics.galaxy_overlays[0] && galaxy->graphics.galaxy_overlays[1]
            && galaxy->graphics.galaxy_overlays[2] && galaxy->graphics.galaxy_overlays[3]
            && galaxy->graphics.galaxy_label_major.mode == galaxy_controls::ZoomMode::Always
            && galaxy->graphics.galaxy_label_minor.mode == galaxy_controls::ZoomMode::Threshold
            && galaxy->graphics.galaxy_label_minor.threshold == .35f,
        "Galaxy independent selection, composition, housing, starbase and normalized profiles survive parsing");
  for (bool housing : {false, true})
    for (bool starbase : {false, true}) {
      auto independent =
          Config::Parse(toml::parse(std::string("[graphics]\ngalaxy_station_housing=") + (housing ? "true" : "false")
                                    + "\ngalaxy_starbase_systems=" + (starbase ? "true" : "false")),
                        effective, false);
      Check(independent->graphics.galaxy_station_housing == housing
                && independent->graphics.galaxy_starbase_systems == starbase,
            "housing and Alliance Starbase markers retain independent settings");
    }
  const auto no_layer = Config::Parse(toml::parse("[graphics]\ngalaxy_overlay_default=false\ngalaxy_label_minor_"
                                                  "threshold=nan\ngalaxy_label_major_detail='invalid'"),
                                      effective, false);
  Check(no_layer->graphics.galaxy_overlays[0] && effective["graphics"]["galaxy_overlay_default"].value<bool>() == true
            && no_layer->graphics.galaxy_label_minor.threshold == .5f
            && no_layer->graphics.galaxy_label_major.mode == galaxy_controls::ZoomMode::Native,
        "empty Galaxy selection and invalid profile values retain safe PLAY fallbacks");
  Check(defaults->graphics.ship_hotkey_badges && effective["graphics"]["ship_hotkey_badges"].value<bool>() == true,
        "downstream ship shortcut badges retain their enabled default");
  const auto hidden_badges = Config::Parse(toml::parse("[graphics]\nship_hotkey_badges = false"), effective, false);
  Check(!hidden_badges->graphics.ship_hotkey_badges
            && effective["graphics"]["ship_hotkey_badges"].value<bool>() == false,
        "ship shortcut badges can be disabled independently of native keybind hints");
  Check(defaults->graphics.zoom_label_base.detail == FleetLabelDetail::kNative
            && defaults->graphics.zoom_label_base.zoom_threshold == .5f,
        "player base labels default to native presentation independently of fleets");
  const auto labels = Config::Parse(toml::parse(R"(
    [graphics]
    zoom_label_player_detail = "expanded"
    zoom_label_player_threshold = 0.25
    zoom_label_non_player_detail = "compact"
    zoom_label_non_player_threshold = 0.75
    zoom_label_base_detail = " THRESHOLD "
    zoom_label_base_threshold = 0.55
  )"),
                                    effective, false);
  Check(labels->graphics.zoom_label_player.detail == FleetLabelDetail::kExpanded
            && labels->graphics.zoom_label_player.zoom_threshold == .25f
            && labels->graphics.zoom_label_non_player.detail == FleetLabelDetail::kCompact
            && labels->graphics.zoom_label_non_player.zoom_threshold == .75f
            && labels->graphics.zoom_label_base.detail == FleetLabelDetail::kThreshold
            && labels->graphics.zoom_label_base.zoom_threshold == .55f,
        "ship and base labels parse independent detail modes and zoom thresholds");
  for (const auto value : {"-0.01", "1.01", "nan", "inf", "[]"}) {
    const auto invalid_base = Config::Parse(
        toml::parse(std::string("[graphics]\nzoom_label_base_detail='invalid'\nzoom_label_base_threshold=") + value),
        effective, false);
    Check(invalid_base->graphics.zoom_label_base.detail == FleetLabelDetail::kNative
              && invalid_base->graphics.zoom_label_base.zoom_threshold == .5f
              && effective["graphics"]["zoom_label_base_threshold"].value<float>() == .5f,
          "invalid base label modes and thresholds keep native defaults and truthful effective values");
  }
  for (const float boundary : {0.f, 1.f}) {
    const auto base = Config::Parse(
        toml::parse(std::string("[graphics]\nzoom_label_base_detail='threshold'\nzoom_label_base_threshold=")
                    + std::to_string(boundary)),
        effective, false);
    Check(base->graphics.zoom_label_base.detail == FleetLabelDetail::kThreshold
              && base->graphics.zoom_label_base.zoom_threshold == boundary,
          "base label threshold accepts both compact and expanded boundary values");
  }
  Check(defaults->graphics.haven_zoom == 4000.0f && defaults->ui.reverse_haven_history,
        "Haven defaults match upstream");
  Check(!defaults->graphics.hide_haven_water && effective["graphics"]["hide_haven_water"].value<bool>() == false,
        "Haven water visibility defaults to native behavior");
  for (const auto value : {"true", "false", "[]", "'true'"}) {
    const auto water =
        Config::Parse(toml::parse(std::string("[graphics]\nhide_haven_water = ") + value), effective, false);
    const bool expected = std::string_view(value) == "true";
    Check(water->graphics.hide_haven_water == expected
              && effective["graphics"]["hide_haven_water"].value<bool>() == expected,
          "Haven water accepts Boolean values and retains its safe default on unconvertible types");
  }
  Check(!defaults->ui.only_show_first_popup && defaults->audio.alert_victory.sound == NotificationSound::kNone,
        "popup suppression and audio cues stay opt-in");
  Check(defaults->audio.alert_private_message.sound == NotificationSound::kNone
            && defaults->audio.alert_private_message.source == "none",
        "private message audio stays opt-in");
  for (const auto value : {"'PiNg'", "'dm.wav'", "[]"}) {
    const auto dm_audio =
        Config::Parse(toml::parse(std::string("[audio]\nalert_private_message=") + value), effective, false);
    const auto expected = std::string_view(value) == "'PiNg'"     ? "ping"
                          : std::string_view(value) == "'dm.wav'" ? "dm.wav"
                                                                  : "none";
    Check(dm_audio->audio.alert_private_message.source == expected
              && Value(effective, "audio", "alert_private_message") == expected,
          "private message audio canonicalizes built-ins, retains file sources and defaults invalid types");
    toml::table reparsed_effective;
    const auto  roundtrip = Config::Parse(effective, reparsed_effective, false);
    Check(roundtrip->audio.alert_private_message.source == expected,
          "private message audio survives effective-settings roundtrip");
  }
  Check(!defaults->ui.keep_player_ship_card_open,
        "player ship card retention stays opt-in independently of base-card retention");
  for (bool base_card : {false, true})
    for (bool ship_card : {false, true}) {
      const auto cards =
          Config::Parse(toml::parse(std::string("[ui]\nkeep_base_card_open=") + (base_card ? "true" : "false")
                                    + "\nkeep_player_ship_card_open=" + (ship_card ? "true" : "false")),
                        effective, false);
      Check(cards->ui.keep_base_card_open == base_card && cards->ui.keep_player_ship_card_open == ship_card
                && effective["ui"]["keep_base_card_open"].value<bool>() == base_card
                && effective["ui"]["keep_player_ship_card_open"].value<bool>() == ship_card,
            "station and player ship cards parse and report independent retention preferences");
    }
  for (const auto value : {"0.5", "inf", "nan"}) {
    const auto invalid_zoom =
        Config::Parse(toml::parse(std::string("[graphics]\ninterior_zoom_scale = ") + value), effective, false);
    Check(invalid_zoom->graphics.interior_zoom_scale == 2.0f,
          "invalid interior zoom scales fall back to the upstream default");
    Check(effective["graphics"]["interior_zoom_scale"].value<float>() == 2.0f,
          "effective settings report the interior zoom fallback");
  }
  const auto configured = Config::Parse(toml::parse(R"(
    [audio]
    disabled_events = " engine, aLl, music "
    alert_victory = "Victory"
    alert_defeat = "alarm"
    alert_armada_created = "ping"
    alert_armada_battle_won = "success"
    alert_armada_battle_lost = "not-a-sound"
    [graphics]
    haven_zoom = -1.0
    [ui]
    reverse_haven_history = false
    only_show_first_popup = true
    hud_q_trials = "always"
    hud_field_training = "never"
    hud_outposts = "ALWAYS"
    hud_missions = " auto "
  )"),
                                        effective, false);
  Check(configured->audio.disable_all_events
            && configured->audio.disabled_events == std::vector<std::string>{"engine", "music"},
        "All is a case-insensitive wildcard, other event names retain their spelling");
  Check(configured->audio.alert_victory.sound == NotificationSound::kSuccess
            && configured->audio.alert_defeat.sound == NotificationSound::kAlarm
            && configured->audio.alert_armada_created.sound == NotificationSound::kPing
            && configured->audio.alert_armada_battle_won.sound == NotificationSound::kSuccess
            && configured->audio.alert_armada_battle_lost.sound == NotificationSound::kNone,
        "notification sound names, aliases and unresolved source descriptors");
  Check(configured->ui.hud_q_trials == MissionHudVisibility::kAlways
            && configured->ui.hud_field_training == MissionHudVisibility::kNever
            && configured->ui.hud_outposts == MissionHudVisibility::kAlways
            && configured->ui.hud_missions == MissionHudVisibility::kAuto,
        "each HUD setting binds its own visibility");
  Check(Value(effective, "audio", "alert_victory") == "success"
            && Value(effective, "audio", "alert_armada_battle_lost") == "not-a-sound",
        "effective built-ins use canonical names and unresolved sources retain their original spelling");
  Check(configured->graphics.haven_zoom == 4000.0f && !configured->ui.reverse_haven_history
            && configured->ui.only_show_first_popup,
        "Haven validation and new UI settings");
}

void FrozenSettingsDefaults()
{
  // Both immutable default fixtures live beside one another. No game settings are opened.
  const auto legacy = toml::parse_file(
      (std::filesystem::path(STFC_SHORTCUT_DEFAULTS).parent_path() / "config_defaults_frozen.toml").string());
  // Overlay the approved downstream defaults without rewriting the historical loader fixture.
  const auto downstream = toml::parse(R"(
    [graphics]
    ui_scale = 0.0
    galactic_anomaly_timer = true
    mirror_space_timer = true
    galaxy_extended_selection = true
    galaxy_station_housing = true
    galaxy_starbase_systems = true
    galaxy_multi_select = true
    [ui]
    highlight_opc_fleets = true
    fleet_hud_opc_eta = true
    allow_officer_preset_reordering = true
    artifact_search = true
    exocomp_search = true
    store_search = true
    ship_can_build = true
    tech_search = true
  )");
  auto       expected   = legacy;
  auto&      graphics   = *expected["graphics"].as_table();
  graphics.erase("ui_scale_viewer"); // Retired in favor of HUD scale.
  graphics.insert("system_backdrop_scale", *legacy["graphics"]["fr_scale"].node());
  graphics.erase("fr_scale");
  for (const auto& [section, values] : downstream)
    for (const auto& [key, value] : *values.as_table())
      expected[section].as_table()->insert_or_assign(key.str(), value);
  const auto matches = [](const toml::node& wanted, const toml::node* actual) {
    if (!actual)
      return false;
    if (wanted.is_boolean())
      return actual->value<bool>() == wanted.value<bool>();
    if (wanted.is_string())
      return actual->value<std::string>() == wanted.value<std::string>();
    const auto number = wanted.value<double>();
    const auto value  = actual->value<double>();
    // Frozen double literals and target float members have the same numeric default.
    return number && value && std::abs(*number - *value) <= 1e-6 * std::max(1.0, std::abs(*number));
  };
  toml::table invalid;
  for (const auto& [section, values] : expected) {
    toml::table fields;
    for (const auto& [key, value] : *values.as_table())
      fields.insert(key, toml::array{}); // A present wrong type must use the default, not a neighboring key.
    invalid.insert(section, std::move(fields));
  }
  for (const auto& input : {toml::table{}, invalid}) {
    toml::table effective;
    const auto  candidate = Config::Parse(input, effective, false);
    for (const auto& [section, values] : expected)
      for (const auto& [key, wanted] : *values.as_table()) {
        const bool same = matches(wanted, effective[section][key].node());
        if (!same)
          std::cerr << "frozen settings default differs: " << section << '.' << key << '\n';
        Check(same, "historical defaults with approved downstream changes survive missing and mistyped settings");
      }
    Check(!candidate->graphics.galaxy_overlays[1] && candidate->graphics.galaxy_overlays[0]
              && candidate->patches.navigationorbithooks && candidate->graphics.system_camera_orbit,
          "source overlay fallback and default-enabled system rotation stay distinct");
    Check(candidate->graphics.mirror_space_timer, "Mirror timer defaults on for missing or mistyped settings");
  }
  {
    auto saved = legacy;
    saved["graphics"].as_table()->insert_or_assign("galaxy_starbase_systems", false);
    saved["graphics"].as_table()->insert_or_assign("mirror_space_timer", false);
    for (const auto* key : {"artifact_search", "exocomp_search", "store_search", "ship_can_build", "tech_search"})
      saved["ui"].as_table()->insert_or_assign(key, false);
    toml::table effective;
    const auto candidate = Config::Parse(saved, effective, false);
    Check(!candidate->graphics.mirror_space_timer, "an explicit Mirror timer opt-out survives the new default");
    for (const auto& [section, values] : downstream)
      for (const auto& [key, value] : *values.as_table())
        Check(matches(*saved[section][key].node(), effective[section][key].node()),
              "explicit saved scale and opt-outs take precedence over new downstream defaults");
  }
  {
    toml::table parsed;
    const auto  enabled = Config::Parse(
        toml::parse("[graphics]\nsystem_camera_orbit=true\n[patches]\nnavigationorbithooks=false"), parsed, false);
    Check(enabled->graphics.system_camera_orbit && !enabled->patches.navigationorbithooks,
          "rotation preference and restart-only hook switch parse independently");
    const auto mistyped = Config::Parse(toml::parse("[graphics]\nsystem_camera_orbit=[]"), parsed, false);
    Check(mistyped->graphics.system_camera_orbit, "mistyped system rotation preference retains its enabled default");
    const auto defaults = Config::Parse(toml::table{}, parsed, false);
    Check(defaults->graphics.system_camera_orbit && defaults->graphics.station_camera_orbit
              && defaults->patches.navigationorbithooks
              && defaults->patches.havenzoomhooks && defaults->control.hotkeys_enabled
              && !defaults->control.use_scopely_hotkeys,
          "empty configuration enables the existing system, Haven and station rotation paths");
    const auto disabled = Config::Parse(
        toml::parse(
            "[graphics]\nsystem_camera_orbit=false\n[patches]\nnavigationorbithooks=false\nhavenzoomhooks=false"),
        parsed, false);
    Check(!disabled->graphics.system_camera_orbit && !disabled->patches.navigationorbithooks
              && !disabled->patches.havenzoomhooks,
          "explicit rotation opt-out and hook compatibility switches remain respected");
    Check(disabled->graphics.station_camera_orbit, "missing station orbit preference uses the enabled default");
    const auto station_disabled =
        Config::Parse(toml::parse("[graphics]\nstation_camera_orbit=false"), parsed, false);
    Check(!station_disabled->graphics.station_camera_orbit, "explicit saved station orbit opt-out remains respected");
    const auto station =
        Config::Parse(toml::parse("[graphics]\nstation_camera_orbit=true\ninterior_zoom_scale=4"), parsed, false);
    Check(station->graphics.station_camera_orbit && station->graphics.interior_zoom_scale == 4.0f,
          "station orbit and zoom scale can be enabled independently");
    toml::table shortcut_defaults;
    (void)Shortcut::Parse(toml::table{}, shortcut_defaults, true, false);
    Check(Value(shortcut_defaults, "shortcuts", "navigation_orbit_drag") == "MOUSE2"
              && Value(shortcut_defaults, "shortcuts", "navigation_orbit_reset") == "ALT-MOUSE2"
              && Value(shortcut_defaults, "shortcuts", "haven_orbit_drag") == "MOUSE2"
              && Value(shortcut_defaults, "shortcuts", "haven_orbit_reset") == "ALT-MOUSE2",
          "empty configuration supplies existing system and Haven rotation bindings without experimental mode");
    toml::table custom;
    (void)Shortcut::Parse(toml::parse("[shortcuts]\nnavigation_orbit_drag=''\nnavigation_orbit_reset='CTRL-MOUSE2'\n"
                                      "haven_orbit_drag=''\nhaven_orbit_reset='SHIFT-MOUSE2'"),
                          custom, true, false);
    Check(Value(custom, "shortcuts", "navigation_orbit_drag") == "NONE"
              && Value(custom, "shortcuts", "haven_orbit_drag") == "NONE"
              && Value(custom, "shortcuts", "navigation_orbit_reset") == "CTRL-MOUSE2"
              && Value(custom, "shortcuts", "haven_orbit_reset") == "SHIFT-MOUSE2",
          "default-on rotation preserves explicit blank and customized orbit bindings");
  }
  toml::table effective;
  const auto  experimental = Config::Parse(toml::parse("[control]\nenable_experimental=true"), effective, false);
  Check(experimental->graphics.system_pan_momentum == 0.4f
            && effective["graphics"]["system_pan_momentum"].value<double>() == double(0.4f),
        "conditional source momentum default appears only when its experimental read is enabled");
}

void PanGlideLimits()
{
  for (const auto* text : {"", "[graphics]\nsystem_pan_speed=0.5", "[graphics]\ngalaxy_pan_speed=2.5",
                           "[graphics]\nsystem_pan_speed=0.5\ngalaxy_pan_speed=2.5"}) {
    toml::table effective;
    const auto  input  = toml::parse(text);
    const auto  parsed = Config::Parse(input, effective, false);
    Check(parsed->graphics.system_pan_speed == (input["graphics"]["system_pan_speed"] ? 0.5f : 1.0f),
          "System pan speed keeps its own default and saved value");
    Check(parsed->graphics.galaxy_pan_speed == (input["graphics"]["galaxy_pan_speed"] ? 2.5f : 1.0f),
          "Galaxy pan speed keeps its own default and saved value");
  }
  struct Case {
    const char* text;
    float       expected;
  };
  for (const auto* key : {"system_pan_speed", "galaxy_pan_speed"})
    for (const auto& item : std::array{Case{"0.1", .1f}, Case{"10", 10}, Case{"0", 1}, Case{"0.05", 1},
                                       Case{"1e-40", 1}, Case{"nan", 1}}) {
      toml::table effective;
      const auto  parsed =
          Config::Parse(toml::parse(std::string("[graphics]\n") + key + " = " + item.text), effective, false);
      const auto value = std::string_view(key) == "system_pan_speed" ? parsed->graphics.system_pan_speed
                                                                     : parsed->graphics.galaxy_pan_speed;
      Check(value == item.expected, "both pan speed parsers enforce the practical range 0.1 to 10");
    }
  const Case cases[]{{"0", 0},      {"0.8", 0.8f}, {"0.99", 0.99f}, {"1", 0.99f},      {"1.5", 0.99f}, {"-0.1", 0},
                     {"nan", 0.8f}, {"inf", 0.8f}, {"-inf", 0.8f},  {"\"bad\"", 0.8f}, {"[]", 0.8f}};
  for (const auto& [key, member] :
       std::array{std::pair{"system_pan_momentum_falloff", &Config::Graphics::system_pan_momentum_falloff},
                  std::pair{"system_pan_glide", &Config::Graphics::system_pan_glide},
                  std::pair{"galaxy_pan_glide", &Config::Graphics::galaxy_pan_glide}})
    for (const auto& item : cases) {
      toml::table effective;
      const auto  parsed =
          Config::Parse(toml::parse(std::string("[graphics]\n") + key + " = " + item.text), effective, false);
      Check(parsed->graphics.*member == item.expected,
            "pan glide clamps finite values and keeps the fallback for unreadable or nonfinite values");
      Check(effective["graphics"][key].value<double>() == double(item.expected),
            "runtime vars record the bounded pan glide actually used");
    }

  struct GlidePair {
    const char* keys;
    float       system, galaxy;
  };
  for (const auto& [keys, system, galaxy] : std::array{
           GlidePair{"", .8f, .8f}, GlidePair{"system_pan_momentum_falloff = 0.9", .9f, .9f},
           GlidePair{"system_pan_momentum_falloff = 0.9\nsystem_pan_glide = 0", 0, .9f},
           GlidePair{"system_pan_momentum_falloff = 0.9\ngalaxy_pan_glide = 0.99", .9f, .99f},
           GlidePair{"system_pan_momentum_falloff = 0.9\nsystem_pan_glide = 0\ngalaxy_pan_glide = 0.99", 0, .99f}}) {
    toml::table effective;
    const auto  parsed = Config::Parse(toml::parse(std::string("[graphics]\n") + keys), effective, false);
    Check(parsed->graphics.system_pan_glide == system && parsed->graphics.galaxy_pan_glide == galaxy,
          "each view uses its saved glide or the legacy shared value");
    Check(effective["graphics"]["system_pan_glide"].value<double>() == double(system)
              && effective["graphics"]["galaxy_pan_glide"].value<double>() == double(galaxy),
          "runtime vars list both per-view glide values");
  }
}

void StreamerPrivacySettings()
{
  struct PrivacySetting {
    const char* key;
    bool Config::Ui::* member;
  };
  constexpr PrivacySetting settings[]{
      {"streamer_hide_player_id", &Config::Ui::streamer_hide_player_id},
      {"streamer_hide_account_id", &Config::Ui::streamer_hide_account_id},
      {"streamer_hide_my_name", &Config::Ui::streamer_hide_my_name},
      {"streamer_hide_my_alliance", &Config::Ui::streamer_hide_my_alliance},
      {"streamer_hide_chat_sender_names", &Config::Ui::streamer_hide_chat_sender_names},
      {"streamer_hide_chat_alliances", &Config::Ui::streamer_hide_chat_alliances},
  };
  toml::table effective;
  const auto  verify = [&](const Config& config, const std::array<bool, std::size(settings)>& expected) {
    for (size_t i = 0; i < std::size(settings); ++i) {
      Check(config.ui.*settings[i].member == expected[i], "privacy choices parse independently");
      Check(effective["ui"][settings[i].key].value<bool>() == expected[i],
            "effective settings serialize the selected canonical privacy choice");
    }
    for (const auto* key : {"streamer_hide_account", "streamer_hide_chat_names", "streamer_hide_chat"})
      Check(!effective["ui"][key], "aggregate privacy aliases are omitted from effective settings");
  };
  const auto defaults = Config::Parse({}, effective, false);
  verify(*defaults, {true, true, true, true, false, false});
  Check(!defaults->ui.streamer_mode && !defaults->ui.streamer_compact_player_ship_labels,
        "the master and compact ship labels retain their default-off behavior");
  for (bool selected : {false, true}) {
    const auto legacy = Config::Parse(toml::table{{"ui", toml::table{{"streamer_hide_account", selected},
                                                                     {"streamer_hide_chat", !selected},
                                                                     {"streamer_hide_chat_names", selected}}}},
                                      effective, false);
    verify(*legacy, {selected, selected, selected, selected, selected, selected});
    Check(!legacy->ui.streamer_mode, "legacy privacy selection never enables the default-off master switch");
  }
  for (size_t overridden = 0; overridden < std::size(settings); ++overridden) {
    toml::table privacy{{"streamer_hide_account", true}, {"streamer_hide_chat_names", true}};
    privacy.insert(settings[overridden].key, false);
    const auto config = Config::Parse(toml::table{{"ui", std::move(privacy)}}, effective, false);
    std::array<bool, std::size(settings)> expected{true, true, true, true, true, true};
    expected[overridden] = false;
    verify(*config, expected);
  }
  for (bool master : {false, true}) {
    const auto mixed = Config::Parse(toml::table{{"ui", toml::table{{"streamer_mode", master},
                                                                    {"streamer_hide_account", false},
                                                                    {"streamer_hide_chat_names", false},
                                                                    {"streamer_hide_chat", true},
                                                                    {"streamer_hide_player_id", true},
                                                                    {"streamer_hide_account_id", false},
                                                                    {"streamer_hide_my_name", true},
                                                                    {"streamer_hide_my_alliance", false},
                                                                    {"streamer_hide_chat_sender_names", true},
                                                                    {"streamer_compact_player_ship_labels", true}}}},
                                     effective, false);
    verify(*mixed, {true, false, true, false, true, false});
    Check(mixed->ui.streamer_mode == master && mixed->ui.streamer_compact_player_ship_labels,
          "the master switch preserves independently selected privacy and compact-label preferences");
    toml::table round_trip_effective;
    const auto  restored = Config::Parse(effective, round_trip_effective, false);
    Check(restored->ui.streamer_mode == master && restored->ui.streamer_compact_player_ship_labels,
          "canonical effective settings retain master and compact preferences on reread");
    for (const auto& setting : settings)
      Check(restored->ui.*setting.member == mixed->ui.*setting.member,
            "rereading canonical settings preserves each privacy choice with either master state");
  }
}

void AllianceDiplomacyIcons()
{
  using diplomacy::BadgeText;
  auto kind = [](std::u16string_view text) { return diplomacy::ClassifyBadgeText(text.data(), text.size()); };
  Check(kind(u"Fleet \u21e0") == BadgeText::None && kind(u"<color=#b580ff>") == BadgeText::None
            && kind(u"<color=#ff8080>Enemy</color>") == BadgeText::None
            && kind(u"<sprite=\"STFC_DIPLOMACY") == BadgeText::None,
        "Ordinary text and truncated tags stay outside diplomacy refreshes");
  for (char16_t glyph : std::u16string_view(u"\u21e0\u21de\u21b7\u21b6\u21b8\u21df"))
    Check(kind(std::u16string(u"<b>Tag</b> <color=#b580ff>") + glyph) == BadgeText::Native,
          "All six native glyphs are observed before enabling custom icons");
  Check(kind(u"<color=#ff8080>\u21df Ennemi</color>") == BadgeText::Native
            && kind(u"<color=#b580ff>\u21e0</color> <sprite=\"STFC_DIPLOMACY_GALAXY\" index=5 tint=0>")
                   == BadgeText::Sprite,
        "Observe translated legends and clear old sprites even in mixed labels");

  // Picker order in the prefab follows the enum, while the texture follows the legend.
  constexpr std::array<size_t, 6> tiles{5, 1, 0, 4, 3, 2};
  for (size_t i = 0; i < tiles.size(); ++i)
    Check(diplomacy::MarkerFor(static_cast<AllianceDiplomacyStatus>(i + 1)) == diplomacy::kMarkers.begin() + tiles[i],
          "The native relationship selects the matching badge");
  Check(diplomacy::MarkerFor(AllianceDiplomacyStatus::Neutral) == diplomacy::kMarkers.end()
            && diplomacy::MarkerFor(static_cast<AllianceDiplomacyStatus>(99)) == diplomacy::kMarkers.end(),
        "Neutral and unknown relationships keep their game symbols");

  const auto            native = diplomacy::LegendTokens();
  const diplomacy::Tags round{"R0", "R1", "R2", "R3", "R4", "R5"};
  const diplomacy::Tags abaldron{"A0", "A1", "A2", "A3", "A4", "A5"};
  const auto            first  = diplomacy::LegendTokens(&round);
  const auto            second = diplomacy::LegendTokens(&abaldron);
  const std::string     original =
      "Relations <color=#ff8080>\xE2\x87\x9F Ennemi</color>, "
      "<color=#b580ff>\xE2\x87\xA0 Allié</color> / <color=#b580ff>\xE2\x87\x9E Ami</color>, "
      "<color=#6ce8d0>\xE2\x86\xB7 Civil</color>, <color=#fbdb50>\xE2\x86\xB6 Prudence</color>, "
      "<color=#ff8080>\xE2\x86\xB8 Hostile</color>.";
  auto text = original;
  Check(diplomacy::RewriteLegend(text, native, first) && text.starts_with("Relations <color=#ff8080>R5 Ennemi</color>")
            && diplomacy::RewriteLegend(text, first, second) && text.contains("<color=#b580ff>A0 Allié</color>")
            && diplomacy::RewriteLegend(text, second, native) && text == original,
        "Switching sets and restoring the legend preserves translated names, order, punctuation and colors");
  auto incomplete = original.substr(0, original.rfind(','));
  auto unchanged  = incomplete;
  Check(!diplomacy::RewriteLegend(incomplete, native, first) && incomplete == unchanged,
        "A partial match cannot rewrite another label");
  std::string map;
  for (const auto& marker : diplomacy::kMarkers)
    map += marker.native_token;
  Check(!diplomacy::RewriteLegend(map, native, first), "Standalone map symbols do not form a legend");
}

void DiplomacyIconSettings()
{
  auto check = [](const toml::table& ui, DiplomacyIcons expected, std::string_view name) {
    toml::table effective;
    const auto  config = Config::Parse(toml::table{{"ui", ui}}, effective, false);
    Check(config->ui.diplomacy_icons == expected && effective["ui"]["diplomacy_icons"].value<std::string>() == name
              && !effective["ui"]["round_diplomacy_badges"],
          "Diplomacy choices take precedence over the legacy toggle and report only their canonical value");
  };
  check({}, DiplomacyIcons::kAbaldron, "abaldron");
  check(toml::table{{"round_diplomacy_badges", false}}, DiplomacyIcons::kNative, "native");
  check(toml::table{{"round_diplomacy_badges", true}}, DiplomacyIcons::kRound, "round");
  check(toml::table{{"round_diplomacy_badges", false}, {"diplomacy_icons", "Abaldron"}}, DiplomacyIcons::kAbaldron,
        "abaldron");
  check(toml::table{{"diplomacy_icons", "native"}}, DiplomacyIcons::kNative, "native");
  check(toml::table{{"diplomacy_icons", "round"}}, DiplomacyIcons::kRound, "round");
  check(toml::table{{"diplomacy_icons", "unknown"}}, DiplomacyIcons::kAbaldron, "abaldron");
}

// Settings that were renamed still read their old names, and the new name wins when both are set.
void RenamedSettings()
{
  const auto check_alias = []<typename T>(const char* section, const char* key, const char* old_section,
                                          const char* old_key, T fallback, T legacy, T canonical) {
    for (int mode = 0; mode < 5; ++mode) {
      toml::table input;
      if (mode) {
        toml::table old;
        if (mode == 4)
          old.insert(old_key, toml::array{});
        else
          old.insert(old_key, legacy);
        input.insert(old_section, std::move(old));
      }
      if (mode == 2 || mode == 3) {
        auto& values = *input.emplace<toml::table>(section).first->second.as_table();
        if (mode == 3)
          values.insert(key, toml::array{});
        else
          values.insert(key, canonical);
      }
      toml::table effective;
      const auto  parsed   = Config::Parse(input, effective, false);
      const auto  expected = mode == 1 ? legacy : mode == 2 ? canonical : fallback;
      Check(effective[section][key].value<T>() == expected,
            "aliases preserve missing, legacy-only, explicit canonical and malformed precedence");
      if (effective[old_section][old_key])
        std::cerr << "obsolete alias in effective settings: " << old_section << '.' << old_key << '\n';
      Check(!effective[old_section][old_key], "effective settings contain the canonical key, never its alias");
    }
  };
  check_alias("graphics", "ui_scale_step", "graphics", "ui_scale_adjust", 0.05f, 0.1f, 0.0f);
  check_alias("graphics", "system_backdrop_scale", "graphics", "fr_scale", 2.0f, 1.0f, 1.5f);
  check_alias("ui", "format_cargo_values", "ui", "cargo_format", true, false, true);
  check_alias("ui", "disable_exchange_all", "ui", "hide_artifact_exchange_all", false, true, false);
  check_alias("ui", "focus_search", "patches", "focussearch", true, false, true);
  check_alias("sync", "officers", "sync", "officer", false, true, false);
  for (const auto* key :
       {"streamer_hide_player_id", "streamer_hide_account_id", "streamer_hide_my_name", "streamer_hide_my_alliance"})
    check_alias("ui", key, "ui", "streamer_hide_account", true, false, true);
  for (const auto* key : {"streamer_hide_chat_sender_names", "streamer_hide_chat_alliances"})
    for (const auto* alias : {"streamer_hide_chat_names", "streamer_hide_chat"})
      check_alias("ui", key, "ui", alias, false, true, false);
  toml::table effective;
  const auto  old_names = Config::Parse(toml::parse(R"(
    [graphics]
    ui_scale_adjust = 0.1
    fr_scale = 1.0
    [ui]
    cargo_format = false
    hide_artifact_exchange_all = true
    [sync]
    officer = true
  )"),
                                        effective, false);
  Check(old_names->graphics.ui_scale_step == 0.1f, "ui_scale_adjust still sets the UI scale step");
  Check(old_names->graphics.system_backdrop_scale == 1.0f, "fr_scale still sets the system backdrop scale");
  Check(!old_names->ui.format_cargo_values, "cargo_format still sets format_cargo_values");
  Check(old_names->ui.disable_exchange_all, "hide_artifact_exchange_all still sets disable_exchange_all");
  Check(effective["ui"]["disable_exchange_all"].value_or(false), "the vars file records the new name");
  Check(!effective["ui"]["hide_artifact_exchange_all"], "the vars file drops the old name");

  const auto both = Config::Parse(toml::parse(R"(
    [graphics]
    ui_scale_step = 0.2
    ui_scale_adjust = 0.1
    system_backdrop_scale = 1.5
    fr_scale = 1.0
  )"),
                                  effective, false);
  Check(both->graphics.ui_scale_step == 0.2f, "the new name wins over the old one");
  Check(both->graphics.system_backdrop_scale == 1.5f, "system_backdrop_scale wins over fr_scale");
  const auto backdrop = Config::Parse(toml::parse("[graphics]\nsystem_backdrop_scale = 1.25"), effective, false);
  Check(backdrop->graphics.system_backdrop_scale == 1.25f, "system_backdrop_scale works without fr_scale");
  const auto old_focus = Config::Parse(toml::parse("[patches]\nfocussearch=false"), effective, false);
  Check(!old_focus->ui.focus_search, "cross-section focussearch=false remains effective");
  const auto canonical_focus =
      Config::Parse(toml::parse("[patches]\nfocussearch=false\n[ui]\nfocus_search=true"), effective, false);
  Check(canonical_focus->ui.focus_search, "canonical focus_search overrides its old alias");
  const auto malformed_focus =
      Config::Parse(toml::parse("[patches]\nfocussearch=false\n[ui]\nfocus_search='invalid'"), effective, false);
  Check(malformed_focus->ui.focus_search, "present malformed canonical key retains canonical default precedence");
  const auto alerts = Config::Parse(
      toml::parse("[ui]\nnotify_incoming_player_attack=true\nnotify_fleet_events='Docked,repaircomplete,Unknown'"),
      effective, false);
  Check(alerts->ui.notify_incoming_player_attack
            && alerts->ui.notify_fleet_events
                   == (fleet_notification_bit(FleetNotificationKind::Docked)
                       | fleet_notification_bit(FleetNotificationKind::RepairComplete)),
        "dedicated incoming and fleet desktop selectors survive native config parsing");
}

void ParseDoesNotActivateSettings()
{
  Load("[shortcuts]\nquit = \"F1\"");
  const auto previous_coalescing = NotificationAudioCoalescing();
  SetNotificationAudioCoalescing(AudioCoalescing::All);
  toml::table effective;
  const auto  candidate = Config::Parse(toml::parse(R"(
    [shortcuts]
    quit = "F2"
    [audio]
    coalescing = "none"
    alert_defeat = "missing-source.wav"
    alert_incoming_player_attack = "alarm"
    alert_fleet_docked = "arrival"
  )"),
                                        effective, false);
  Check(Shortcut::Describe(Action::kQuit) == "F1", "parsing settings leaves the live bindings alone");
  Check(Value(effective, "shortcuts", "quit") == "F2", "the candidate records its own bindings");
  Check(NotificationAudioCoalescing() == AudioCoalescing::All,
        "parsing a candidate does not activate its coalescing mode");
  Check(candidate->audio.coalescing == AudioCoalescing::None
            && candidate->audio.alert_defeat.source == "missing-source.wav" && !candidate->audio.alert_defeat.data
            && candidate->audio.alert_incoming_player_attack.sound == NotificationSound::kAlarm
            && candidate->audio.alert_fleet_docked.sound == NotificationSound::kArrival,
        "parsing preserves custom sources without preparing data and reads incoming/fleet cues");
  SetNotificationAudioCoalescing(previous_coalescing);
}

void LegacySyncTargets()
{
  const auto  before = Config::Sync::Get();
  toml::table effective;
  auto        source   = toml::parse(R"(
    [sync]
    url = "https://legacy.example.invalid/ingress"
    token = "fixture-token-never-used"
    proxy = "http://proxy.example.invalid"
    verify_ssl = false
    officer = true
    diagnostics = true
  )");
  const auto  original = source;
  (void)Config::Parse(source, effective, false);
  Check(source == original, "legacy sync conversion does not mutate the primary input");
  for (auto key : {"account", "battlelogs", "chests"})
    Check(!effective["local_export"][key].value_or(true), "legacy sync never opts in to local export");
  Check(effective["local_export"]["folder"].value_or("missing") == std::string_view{},
        "by default local files stay beside the settings");
  Check(effective["local_export"]["battle_limit"].value_or(0) == 300, "default local journal retention");
  for (const auto value : {"1", "10000", "0", "-1", "10001", "true", "1.5", "'300'"}) {
    toml::table limits;
    (void)Config::Parse(
        toml::parse(std::string("[local_export]\naccount=true\nbattlelogs=true\nbattle_limit=") + value), limits,
        false);
    const bool valid = std::string_view(value) == "1" || std::string_view(value) == "10000";
    Check(limits["local_export"]["battlelogs"].value_or(!valid) == valid
              && limits["local_export"]["account"].value_or(false),
          "invalid limits pause local battle files only");
    if (valid)
      Check(limits["local_export"]["battle_limit"].value_or(0) == std::stoi(value), "honor both limit endpoints");
  }
  toml::table standalone;
  (void)Config::Parse(
      toml::parse("[local_export]\nfolder = 'PhD Data/live'\naccount = true\nbattlelogs = true\nchests = true\n"),
      standalone, false);
  Check(standalone["local_export"]["folder"].value_or("") == std::string_view{"PhD Data/live"},
        "export folder preserves nested paths and spaces");
  for (auto key : {"account", "battlelogs", "chests"})
    Check(standalone["local_export"][key].value_or(false), "local export switches work without a URL or token");
  const auto reject_folder = [](std::string_view value) {
    toml::table invalid;
    (void)Config::Parse(
        toml::parse(std::string("[local_export]\naccount = true\nbattlelogs = true\nfolder = ") + std::string(value)),
        invalid, false);
    Check(!invalid["local_export"]["account"].value_or(true) && !invalid["local_export"]["battlelogs"].value_or(true),
          "invalid folder must not silently export elsewhere");
  };
  reject_folder("false");
  reject_folder(R"("bad\u0000path")");
#ifdef _WIN32
  reject_folder("'D:relative'");
  reject_folder("'/missing-drive'");
#endif
  const auto target = effective["sync"]["targets"]["default"];
  Check(target["url"].value_or(std::string{}) == "https://legacy.example.invalid/ingress"
            && target["token"].value_or(std::string{}) == "fixture-token-never-used",
        "a legacy-only pair becomes an effective default target");
  Check(target["officers"].value_or(false) && target["diagnostics"].value_or(false)
            && !target["verify_ssl"].value_or(true)
            && target["proxy"].value_or(std::string{}) == "http://proxy.example.invalid",
        "legacy targets inherit category, diagnostic and transport defaults");
  source["sync"].as_table()->insert_or_assign(
      "targets",
      toml::table{{"default", toml::table{{"url", "https://explicit.example.invalid"},
                                          {"token", "explicit-fixture"},
                                          {"diagnostics", false},
                                          {"officers", false}}},
                  {"second", toml::table{{"url", "https://second.example.invalid"}, {"token", "second-fixture"}}}});
  (void)Config::Parse(source, effective, false);
  Check(effective["sync"]["targets"]["default"]["url"].value_or(std::string{}) == "https://explicit.example.invalid"
            && !effective["sync"]["targets"]["default"]["diagnostics"].value_or(true)
            && !effective["sync"]["targets"]["default"]["officers"].value_or(true),
        "valid explicit default wins without losing its per-target false overrides");
  Check(effective["sync"]["targets"]["second"]["diagnostics"].value_or(false),
        "a different target independently inherits the diagnostic default");
  source["sync"]["targets"]["default"].as_table()->insert_or_assign("token", "");
  (void)Config::Parse(source, effective, false);
  Check(effective["sync"]["targets"]["default"]["url"].value_or(std::string{})
            == "https://legacy.example.invalid/ingress",
        "an inactive explicit placeholder does not suppress the legacy pair");
  for (const auto input : {"[sync]\nurl='https://unused.example.invalid'", "[sync]\ntoken='unused'",
                           "[sync]\nurl=''\ntoken='unused'", "[sync]\nurl=12\ntoken='unused'"}) {
    (void)Config::Parse(toml::parse(input), effective, false);
    Check(!effective["sync"]["targets"]["default"], "an incomplete legacy pair cannot activate a target");
    Check(!effective["sync"]["diagnostics"].value_or(true), "diagnostics remain explicitly opt-in");
  }
  Check(Config::Sync::Get() == before, "pure sync parsing does not publish a worker configuration");
}

void Matching()
{
  Load(""); // defaults: move_down = "S|DOWN", toggle_shortcut_hints = "HOME"

  Hold({unity::KeyCode::DownArrow});
  Check(Shortcut::IsPressed(Action::kMoveDown), "default movement key");
  for (auto modifier : {unity::KeyCode::LeftControl, unity::KeyCode::RightShift, unity::KeyCode::LeftAlt,
                        unity::KeyCode::LeftCommand}) {
    Hold({unity::KeyCode::DownArrow, modifier});
    Check(!Shortcut::IsPressed(Action::kMoveDown), "a modified chord must not trigger the plain binding");
  }
  Hold({});
  Check(!Shortcut::IsPressed(Action::kMoveDown), "released key");

  Load("[shortcuts]\nhaven_orbit_drag = 'MOUSE0|MOUSE2'\n");
  const auto middle_only = [](unity::KeyCode key) { return key == unity::KeyCode::Mouse2; };
  Hold({unity::KeyCode::Mouse0});
  Check(!Shortcut::IsDownWhen(Action::kHavenOrbitDrag, middle_only),
        "an eligible middle binding does not admit a matching primary mouse press");
  Hold({});
  Hold({unity::KeyCode::Mouse0, unity::KeyCode::Mouse2});
  Check(Shortcut::IsDownWhen(Action::kHavenOrbitDrag, middle_only),
        "a rejected primary mouse chord does not mask an eligible middle mouse chord");
  Check(Shortcut::IsPressedWhen(Action::kHavenOrbitDrag, middle_only), "the middle drag chord is held");
  Hold({unity::KeyCode::Mouse0});
  Check(Shortcut::IsPressed(Action::kHavenOrbitDrag) && !Shortcut::IsPressedWhen(Action::kHavenOrbitDrag, middle_only),
        "a held primary alternative cannot satisfy the middle-button drag filter");
  Hold({});

  Load("");
  Hold({unity::KeyCode::LeftShift, unity::KeyCode::PageUp});
  Check(!Shortcut::IsDownWhen(Action::kUiShipIconScaleUp, [](unity::KeyCode) { return false; })
            && !Shortcut::Owns(unity::KeyCode::PageUp),
        "an out-of-context icon shortcut does not claim its physical key");
  Check(Shortcut::IsPressed(Action::kUiShipIconScaleUp) && !Shortcut::IsPressed(Action::kUiScaleUp)
            && !Shortcut::IsPressed(Action::kUiShipScaleUp) && Shortcut::Owns(unity::KeyCode::PageUp),
        "Shift-Page Up owns its key for ship icon scale without adjusting hull or HUD size");
  Hold({unity::KeyCode::RightShift, unity::KeyCode::PageDown});
  Check(Shortcut::IsPressed(Action::kUiShipIconScaleDown) && !Shortcut::IsPressed(Action::kUiScaleDown)
            && !Shortcut::IsPressed(Action::kUiShipScaleDown),
        "Shift-Page Down matches only the ship icon scale shortcut");
  Hold({});
  Check(!Shortcut::IsPressed(Action::kMoveDown), "retire the released ship icon chords");
  Hold({unity::KeyCode::LeftAlt, unity::KeyCode::PageUp});
  Check(!Shortcut::IsDownWhen(Action::kUiShipLabelScaleUp, [](unity::KeyCode) { return false; })
            && !Shortcut::Owns(unity::KeyCode::PageUp),
        "an out-of-context label shortcut leaves the Page Up key unclaimed");
  Check(Shortcut::IsPressed(Action::kUiShipLabelScaleUp) && !Shortcut::IsPressed(Action::kUiScaleUp)
            && !Shortcut::IsPressed(Action::kUiShipScaleUp) && !Shortcut::IsPressed(Action::kUiShipIconScaleUp)
            && Shortcut::Owns(unity::KeyCode::PageUp),
        "Alt-Page Up claims its key only for ship label scale");
  Hold({unity::KeyCode::RightAlt, unity::KeyCode::PageDown});
  Check(Shortcut::IsPressed(Action::kUiShipLabelScaleDown) && !Shortcut::IsPressed(Action::kUiScaleDown)
            && !Shortcut::IsPressed(Action::kUiShipScaleDown) && !Shortcut::IsPressed(Action::kUiShipIconScaleDown),
        "Alt-Page Down matches only ship label scale");
  Hold({unity::KeyCode::LeftAlt, unity::KeyCode::LeftShift, unity::KeyCode::PageUp});
  Check(Shortcut::IsPressed(Action::kUiShipLabelScaleUp) && !Shortcut::IsPressed(Action::kUiScaleUp),
        "the modified label chord accepts another modifier while the bare chord remains suppressed");
  Hold({});
  Check(!Shortcut::IsPressed(Action::kMoveDown), "retire the released ship label chords");
  Hold({unity::KeyCode::LeftControl, unity::KeyCode::RightAlt, unity::KeyCode::PageUp});
  Check(Shortcut::IsDown(Action::kUiSideChatScaleUp) && !Shortcut::IsPressed(Action::kUiScaleUp),
        "Ctrl-Alt-Page Up matches side chat and suppresses bare HUD scaling");
  Hold({});
  Hold({unity::KeyCode::RightControl, unity::KeyCode::LeftAlt, unity::KeyCode::PageDown});
  Check(Shortcut::IsDown(Action::kUiSideChatScaleDown) && !Shortcut::IsPressed(Action::kUiScaleDown),
        "Ctrl-Alt-Page Down matches side chat and suppresses bare HUD scaling");
  Hold({});
  Hold({unity::KeyCode::LeftAlt, unity::KeyCode::PageUp});
  Check(!Shortcut::IsPressed(Action::kUiSideChatScaleUp), "Alt alone does not match side chat scale");
  Hold({});
  Check(!Shortcut::IsPressed(Action::kMoveDown), "retire the released side chat chords");
  // Releasing the modifier first must not turn a held CTRL-PGUP into PGUP.
  Hold({unity::KeyCode::LeftControl, unity::KeyCode::PageUp});
  Check(Shortcut::IsPressed(Action::kUiShipScaleUp) && !Shortcut::IsPressed(Action::kUiSideChatScaleUp),
        "Ctrl-Page Up matches ship scale without the Alt required for side chat");
  Check(!Shortcut::IsPressed(Action::kUiScaleUp), "plain chord blocked while modified");
  Check(Shortcut::Owns(unity::KeyCode::PageUp), "the modified chord owns its key");
  Hold({unity::KeyCode::PageUp});
  Check(!Shortcut::IsPressed(Action::kUiScaleUp), "plain chord waits for the key's release");
  Hold({});
  // Ordinary matching in any view must retire released keys without camera ownership queries.
  Check(!Shortcut::IsPressed(Action::kMoveDown), "unrelated matching while all keys are released");
  Hold({unity::KeyCode::PageUp});
  Check(Shortcut::IsPressed(Action::kUiScaleUp), "plain chord after a release");

  // A modified movement binding keeps moving while its modifier is held.
  Load("[shortcuts]\nmove_down = \"CTRL-DOWN\"");
  Hold({unity::KeyCode::LeftControl, unity::KeyCode::DownArrow});
  Check(Shortcut::IsDown(Action::kMoveDown) && Shortcut::IsDown(Action::kMoveDown),
        "explicit movement chord keeps matching");
  Check(!Shortcut::Owns(unity::KeyCode::DownArrow), "movement does not claim its modified key");
  held.fill(false);
}
} // namespace

// The fake Unity input that the shortcut code reads.
namespace unity::Key
{
void ClearNavigationMouse() noexcept {}
bool TextInputOwnsEnter()
{ return false; }
bool IsInputFocused()
{ return false; }
bool Pressed(unity::KeyCode key)
{ return held[std::to_underlying(key)]; }
bool ModifierHeld(unity::KeyCode key)
{ return Pressed(key); }
bool Down(unity::KeyCode key)
{ return Pressed(key); }
bool IsModified()
{
  return std::ranges::any_of(std::array{unity::KeyCode::LeftControl, unity::KeyCode::RightControl,
                                        unity::KeyCode::LeftShift, unity::KeyCode::RightShift, unity::KeyCode::LeftAlt,
                                        unity::KeyCode::RightAlt, unity::KeyCode::LeftCommand,
                                        unity::KeyCode::RightCommand},
                             Pressed);
}
} // namespace unity::Key

void ChatStartupOptions()
{
  toml::table effective;
  const auto defaults = Config::Parse(toml::table{}, effective, false);
  Check(!defaults->ui.auto_open_chat && defaults->ui.default_chat_width == 0.0f,
        "side chat startup and sizing preserve native defaults");
  const auto configured = Config::Parse(toml::parse("[ui]\nauto_open_chat=true\ndefault_chat_width=550"), effective, false);
  Check(configured->ui.auto_open_chat && configured->ui.default_chat_width == 550.0f,
        "side chat startup options parse without experimental mode");
  for (const auto value : {"-1", "nan", "inf", "'bad'"}) {
    const auto invalid = Config::Parse(toml::parse(std::string("[ui]\ndefault_chat_width=") + value), effective, false);
    Check(invalid->ui.default_chat_width == 0.0f && effective["ui"]["default_chat_width"].value<float>() == 0.0f,
          "invalid chat width keeps the native default and truthful effective value");
  }
  Check(defaults->ui.streamer_keep_chat_closed, "Streamer Mode skips chat auto-open by default");
  const auto opt_out = Config::Parse(toml::parse("[ui]\nstreamer_keep_chat_closed=false"), effective, false);
  Check(!opt_out->ui.streamer_keep_chat_closed && effective["ui"]["streamer_keep_chat_closed"].value<bool>() == false,
        "the streamer chat opt-out survives parsing");
  ChatStartup::Gate gate;
  Check(!gate.WantsOpen(false, true, false) && gate.WantsOpen(true, false, true) && !gate.Tick(true, false, 1),
        "only requested auto-open starts the grace period outside Streamer Mode");
  Check(!gate.WantsOpen(true, true, true) && !gate.WantsOpen(true, false, true) && !gate.Tick(true, false, 5),
        "enabling Streamer Mode during the delay cancels this login without a delayed reveal");
  gate = {};
  Check(gate.WantsOpen(true, true, false), "a new login honors the explicit streamer opt-out");
  gate = {};
  Check(!gate.Tick(false, false, 0) && !gate.Tick(true, false, 1) && !gate.Tick(true, false, 3.9),
        "side chat waits for readiness to settle");
  Check(!gate.Tick(false, false, 4) && !gate.Tick(true, false, 5) && !gate.Tick(true, false, 7.9)
            && gate.Tick(true, false, 8),
        "an interrupted readiness window starts the full delay again");
  Check(!gate.Tick(true, false, 20), "manually closing side chat never reopens it in the same login");
  gate = {};
  Check(!gate.Tick(true, true, 21) && !gate.Tick(true, false, 30),
        "already-open chat completes the once-per-login action");
  gate = {};
  Check(!gate.Tick(true, false, 40) && gate.Tick(true, false, 43), "a new login starts a fresh readiness window");

  reload::Gate reload;
  Check(!reload.Tick(true, 0), "ordinary frames never request a reload resume");
  reload.Begin();
  Check(reload.suspended && !reload.Tick(false, 10) && !reload.Tick(true, 11) && !reload.Tick(true, 13.9),
        "reload keeps mod work paused until the native game is ready for three seconds");
  Check(!reload.Tick(false, 14) && !reload.Tick(true, 15) && reload.Tick(true, 18) && !reload.suspended,
        "readiness loss restarts reload settling and resumes once");
  Check(!reload.Tick(true, 30), "an already-resumed reload never resumes twice");
  reload.Begin();
  Check(!reload.Tick(true, 40), "a second reload starts a fresh settling period");
  reload.Begin();
  Check(!reload.Tick(true, 42) && reload.Tick(true, 45), "a nested teardown restarts readiness sampling");
}

void MouseNavigationGestures()
{
  using namespace MouseNavigation;
  Check(Button(1, 0) == 3 && Button(-1, 0) == 4, "horizontal direction maps to existing mouse alternatives");
  Check(Button(0, 1) == -1 && Button(1, 1) == -1 && Button(0, 0) == -1
            && Button(std::numeric_limits<double>::infinity(), 0) == -1,
        "vertical, ambiguous and nonfinite gestures stay native");
  Stage stage;
  stage.Observe(3, Phase::kBegan); // Began under an ineligible owner.
  stage.Publish(true, 1);
  Check(!stage.Observe(3, Phase::kEnded) && stage.Take() == std::array<bool, 2>{},
        "enabling never acquires a gesture that began while disabled");
  Check(stage.Observe(4, Phase::kBegan) && stage.Take() == std::array<bool, 2>{},
        "a phased gesture waits for completion");
  stage.Observe(4, Phase::kChanged);
  stage.Observe(-1, Phase::kEnded);
  Check(stage.Take() == std::array{false, true} && stage.Take() == std::array<bool, 2>{},
        "a zero-delta ending emits once");
  stage.Observe(3, Phase::kBegan);
  stage.Observe(-1, Phase::kCancelled);
  Check(!stage.Observe(3, Phase::kEnded) && stage.Take() == std::array<bool, 2>{},
        "cancelled and unmatched endings never become actions");
  stage.Observe(3, Phase::kBegan);
  stage.Publish(false, 2);
  stage.Publish(true, 2);
  Check(!stage.Observe(3, Phase::kEnded) && stage.Take() == std::array<bool, 2>{},
        "capture/focus handoff cannot revive a pending gesture");
  stage.Observe(3, Phase::kDiscrete);
  stage.Publish(true, 3);
  Check(stage.Take() == std::array<bool, 2>{}, "a binding/settings revision drops completed pending pulses");
  stage.Observe(3, Phase::kDiscrete);
  stage.Observe(4, Phase::kDiscrete);
  Check(stage.Take() == std::array{true, true}, "pending work stays bounded to one pulse per button");
  stage.Observe(3, Phase::kBegan);
  stage.Retire();
  stage.Publish(true, 4);
  Check(!stage.Observe(3, Phase::kEnded) && stage.Take() == std::array<bool, 2>{},
        "reload retirement leaves no gesture to finish after re-entry");
  toml::table effective;
  Check(!Config::Parse(toml::table{}, effective, false)->control.macos_navigation_mouse,
        "Mac swipe translation defaults off");
  Check(Config::Parse(toml::parse("[control]\nmacos_navigation_mouse=true"), effective, false)
            ->control.macos_navigation_mouse,
        "Mac swipe translation parses independently of platform");
}

void OfficerPreviewControlsSettings()
{
  toml::table effective;
  const auto  defaults = Config::Parse(toml::table{}, effective, false);
  Check(!defaults->graphics.officer_preview_controls && !defaults->graphics.officer_preview_logging
            && defaults->patches.officerpreviewhooks,
        "officer preview controls and diagnostic logging default off while their hook group remains installable");
  Check(effective["graphics"]["officer_preview_controls"].value<bool>() == false
            && effective["graphics"]["officer_preview_logging"].value<bool>() == false
            && effective["patches"]["officerpreviewhooks"].value<bool>() == true,
        "effective settings record the officer preview preferences and hook group defaults");
  const auto enabled = Config::Parse(
      toml::parse("[graphics]\nofficer_preview_controls=true\n[patches]\nofficerpreviewhooks=false"), effective, false);
  Check(enabled->graphics.officer_preview_controls && !enabled->graphics.officer_preview_logging
            && !enabled->patches.officerpreviewhooks,
        "officer preview controls, diagnostic logging and restart-only hooks parse independently");
  const auto logging = Config::Parse(toml::parse("[graphics]\nofficer_preview_logging=true"), effective, false);
  Check(logging->graphics.officer_preview_logging && !logging->graphics.officer_preview_controls
            && logging->patches.officerpreviewhooks
            && effective["graphics"]["officer_preview_logging"].value<bool>() == true,
        "manual officer preview logging parses independently and is recorded in effective settings");
  const auto mistyped = Config::Parse(toml::parse("[graphics]\nofficer_preview_controls=[]"), effective, false);
  Check(!mistyped->graphics.officer_preview_controls, "mistyped officer preview preference retains the opt-in default");
  const auto mistyped_logging =
      Config::Parse(toml::parse("[graphics]\nofficer_preview_logging=[]"), effective, false);
  Check(!mistyped_logging->graphics.officer_preview_logging
            && effective["graphics"]["officer_preview_logging"].value<bool>() == false,
        "mistyped officer preview logging retains and records its disabled default");
}

void OfficerPreviewGestures()
{
  officer_preview::View view;
  officer_preview::Gesture gesture;
  const auto fresh = [] {
    officer_preview::Input input;
    input.width = 1000;
    input.eligible = true;
    return input;
  };
  auto input = fresh();
  input.right_held = true;
  Check(!gesture.Tick(view, input) && !gesture.active(), "held right mouse cannot acquire a preview drag halfway through");
  input.right_down = true;
  gesture.Tick(view, input);
  input.right_down = false;
  input.x = 3;
  Check(!gesture.Tick(view, input) && view.yaw == 0, "small preview clicks stay below drag threshold");
  input.x = 100;
  input.y = 80;
  input.eligible = false;
  Check(gesture.Tick(view, input) && view.yaw < 0,
        "screen-right model drag produces negative yaw and continues outside its acquisition area");
  input.right_held = false;
  input.right_up = true;
  gesture.Tick(view, input);
  Check(!gesture.active(), "right release ends preview ownership");
  const auto yaw = view.yaw;

  officer_preview::View direction_view;
  officer_preview::Gesture direction_gesture;
  auto direction_input = fresh();
  direction_input.right_down = direction_input.right_held = true;
  direction_gesture.Tick(direction_view, direction_input);
  direction_input.right_down = false;
  direction_input.x = -100;
  Check(direction_gesture.Tick(direction_view, direction_input) && direction_view.yaw > 0,
        "screen-left model drag rotates yaw in the opposite direction");
  direction_input.x = -900;
  Check(direction_gesture.Tick(direction_view, direction_input) && direction_view.yaw < 0
            && std::isfinite(direction_view.yaw) && std::abs(direction_view.yaw) <= 180,
        "model yaw wraps through a full turn while remaining finite and bounded");
  direction_input.right_held = false;
  direction_gesture.Tick(direction_view, direction_input);
  Check(!direction_gesture.active(), "a lost release event still ends the captured model drag");

  input = fresh();
  input.eligible = false;
  input.right_down = input.right_held = true;
  Check(!gesture.Tick(view, input) && !gesture.active(), "a right press over UI does not acquire model controls");
  input.eligible = true;
  input.right_down = false;
  input.x = 100;
  Check(!gesture.Tick(view, input) && !gesture.active(), "entering the stage with right held does not acquire model controls");

  input = fresh();
  input.right_down = input.right_held = true;
  gesture.Tick(view, input);
  input.right_down = false;
  input.left_held = true;
  input.x = 100;
  Check(!gesture.Tick(view, input) && !gesture.active() && view.yaw == yaw,
        "native left drag cancels our capture and blocks model rotation");
  input.left_held = false;
  input.x = 200;
  Check(!gesture.Tick(view, input) && !gesture.active(), "releasing left while right remains held never starts a model drag");

  input = fresh();
  input.left_held = true;
  input.right_down = input.right_held = true;
  Check(!gesture.Tick(view, input) && !gesture.active(), "simultaneous left and right press reserves input for native left drag");
  input = fresh();
  input.right_down = input.right_held = true;
  gesture.Tick(view, input);
  gesture.Cancel();
  input.right_down = false;
  input.x = 200;
  Check(!gesture.Tick(view, input) && !gesture.active(), "focus or selection cancellation waits for a fresh right press");

  input = fresh();
  input.right_down = input.right_held = true;
  gesture.Tick(view, input);
  input.right_down = false;
  input.x = std::numeric_limits<float>::infinity();
  Check(!gesture.Tick(view, input) && !gesture.active() && view.yaw == yaw,
        "nonfinite pointer observations cancel without changing the model pose");
  input = fresh();
  input.right_down = input.right_held = true;
  input.width = 0;
  Check(!gesture.Tick(view, input) && !gesture.active() && view.yaw == yaw,
        "an unavailable viewport width cannot acquire model rotation");
  gesture.Cancel();
  for (const double click : {2.0, 2.2}) {
    input = fresh();
    input.now = click;
    input.right_down = input.right_held = true;
    gesture.Tick(view, input);
    input.right_down = input.right_held = false;
    input.right_up = true;
    gesture.Tick(view, input);
  }
  Check(view.yaw == 0, "double-right-click restores model rotation");
  input = fresh();
  gesture.Tick(view, input);
}

void OfficerPreviewUiReadiness()
{
  using officer_preview::UiAcquireResult;
  officer_preview::UiRetry retry;
  int attempts = 0, constructions = 0;
  bool ready = false;
  const auto acquire = [&] {
    ++attempts;
    if (!ready)
      return UiAcquireResult::kNotReady;
    ++constructions;
    return UiAcquireResult::kReady;
  };
  retry.Tick(10, acquire);
  ready = true;
  retry.Tick(10.5, acquire);
  Check(attempts == 1 && constructions == 0, "delayed preview UI readiness does not search or allocate every frame");
  retry.Tick(11, acquire);
  retry.Tick(20, acquire);
  Check(attempts == 2 && constructions == 1, "preview UI recovers when ready without another spawn, then stops retrying");
  Check(retry.ready(), "the current showcase can display its controls after acquisition");

  retry.Reset();
  Check(!retry.ready(), "a new spawn invalidates the previous showcase controls before the next lookup");
  attempts = 0;
  ready = false;
  for (int i = 0; i < 20; ++i)
    retry.Tick(100 + i, acquire);
  Check(attempts == 8, "permanently unavailable preview UI exhausts a finite readiness window");
  retry.Reset();
  ready = true;
  retry.Tick(130, acquire);
  Check(attempts == 9 && constructions == 2, "spawn or reload re-arms an exhausted preview UI retry");

  retry.Reset();
  attempts = 0;
  const auto failed = [&] {
    ++attempts;
    return UiAcquireResult::kFailed;
  };
  retry.Tick(200, failed);
  retry.Tick(201, failed);
  Check(attempts == 1, "UI construction failure cannot repeatedly allocate retained callback metadata");
  Check(!retry.ready(), "failed setup leaves preview controls hidden");

  retry.Reset();
  retry.Tick(300, [&] { retry.Reset(); return UiAcquireResult::kReady; });
  Check(!retry.ready(), "a stale acquisition cannot publish controls after a synchronous reload");
  retry.Tick(300, acquire);
  Check(constructions == 3, "reset during acquisition preserves the newly armed preview UI retry");
}

void PrivateMessageAudio()
{
  Check(streamer_mode::MaskBookmark("<link=Sol>Sol</link> Sol", "Sol") == "<link=Sol>Hidden</link> Sol",
        "mask bookmark text without changing a link target");
  Check(streamer_mode::MaskBookmark("<link=12>12 (123, 412)</link>", "12") == "<link=12>Hidden (123, 412)</link>",
        "a numeric name must not change coordinates");
  Check(streamer_mode::MaskBookmark(R"(<link="x"><color=red>Sol (12, 5)</color></link>)", "")
            == R"(<link="x"><color=red>Hidden (12, 5)</color></link>)",
        "an unnamed location uses the native localized title and retains its link and coordinates");
  Check(!streamer_mode::MaskBookmark("Sol <link=Sol>Sol", "Sol"), "leave malformed markup alone");
  Check(streamer_mode::MaskBookmark("<link=x>tnt</link>", "tnt") == "<link=x>Hidden</link>",
        "letters in a bookmark are not whitespace");
  Check(streamer_mode::MaskBookmark("<link=x>\t<b>Sol</b></link>", "") == "<link=x>\t<b>Hidden</b></link>",
        "whitespace before a generated label must not consume the mask");
  Check(streamer_mode::MaskBookmark("<link=x>So<b>l</b></link>", "Sol") == "<link=x>Hidden<b></b></link>",
        "a name split by formatting cannot survive");
  Check(streamer_mode::MaskBookmark("<link=x><b>Alpha</b> Base (5, 6)</link>", "Alpha Base")
            == "<link=x><b>Hidden</b> (5, 6)</link>",
        "mask a complete name across runs");
  Check(streamer_mode::MaskBookmark("<link=x>Solar <b>Base</b> X:-5 Y:6</link>", "")
            == "<link=x>Hidden<b></b> X:-5 Y:6</link>",
        "hide all generated title runs and retain coordinates");
  bool       covered = false, written = false, rebound = false;
  const auto present = [&] {
    return streamer_mode::PresentBookmark(
        true, [&] { return covered = true; }, [&] { return rebound; }, [&] { return written; },
        [&] {
          covered = false;
          return true;
        });
  };
  Check(!present() && covered, "keep an old row covered after a refresh failure");
  rebound = true;
  Check(!present() && covered, "successful refresh cannot expose a failed write");
  written = true;
  Check(present() && !covered, "only reveal a confirmed masked row");
  Check(streamer_mode::MaskBookmark("<link=x>Hidden (5, 6)</link>", "Hidden") == "<link=x>Hidden (5, 6)</link>",
        "a valid label that is already Hidden can be revealed");
  Check(streamer_mode::MaskBookmark("<link=x>Secret [42] (5, 6)</link>", "Secret [42]")
                == "<link=x>Hidden (5, 6)</link>"
            && streamer_mode::MaskBookmark("<link=x>Secret X:42 (5, 6)</link>", "Secret X:42")
                   == "<link=x>Hidden (5, 6)</link>"
            && streamer_mode::MaskBookmark("<link=x>Secret (5, 6)</link>", "Secret (5, 6)") == "<link=x>Hidden</link>",
        "coordinate-like text inside a name stays private");
  covered = true;
  Check(!streamer_mode::UpdateBookmarkOwner(
            std::nullopt, [&] { covered = true; }, [] { return true; },
            [&] {
              covered = false;
              return true;
            })
            && covered,
        "an unknown owner cannot release a prior cover");
  int        binds   = 0;
  const auto bind    = [&] { return ++binds > 1; };
  bool       healthy = streamer_mode::BookmarkRowReady(true, true, bind);
  Check(!healthy && binds == 1, "a failed bookmark refresh must mark that row degraded");
  healthy = streamer_mode::BookmarkRowReady(false, healthy, bind);
  Check(healthy && binds == 2, "retry a failed bookmark refresh even when the model is already masked");
  Check(streamer_mode::BookmarkRowReady(false, healthy, bind) && binds == 2, "leave healthy rows alone");
  Check(!streamer_mode::MaskBookmark("Delta", ""), "an absent name cannot erase a bookmark");
  using private_message_audio::Message;
  private_message_audio::Gate gate;
  gate.ChatReady(private_message_audio::Gate::Clock::now() - std::chrono::minutes(1));
  Check(gate.Observe({"incoming", "other", "local"}, "local", true), "a new incoming DM can alert");
  Check(!gate.Observe({"incoming", "other", "local"}, "local", true), "a repeated message ID must stay silent");
  Check(!gate.Observe({"self", "local", "local"}, "local", true), "our own DM must stay silent");
  Check(!gate.Observe({"muted", "other", "local", true}, "local", true), "muted senders must stay silent");
  Check(!gate.Observe({"muted", "other", "local"}, "local", true), "unmuting must not replay a received DM");
  Check(!gate.Observe({"disabled", "other", "local"}, "local", false), "disabled audio must stay silent");
  Check(!gate.Observe({"disabled", "other", "local"}, "local", true), "enabling audio must not replay a received DM");
  Check(!gate.Observe({"", "other", "local"}, "local", true)
            && !gate.Observe({"unknown-sender", "", "local"}, "local", true)
            && !gate.Observe({"unknown-local", "other", "local"}, "", true),
        "unobserved message or account identities must stay silent");
  Check(gate.Observe({"next", "other", "local"}, "local", true),
        "a distinct DM remains independent of audio coalescing");

  private_message_audio::Inbox inbox;
  const auto                   before_reload = inbox.Epoch();
  inbox.Push(before_reload, {"queued", "other", "local"});
  inbox.Reset();
  inbox.Reset();
  inbox.Push(before_reload, {"in-flight", "other", "local"});
  Check(inbox.Take().empty(), "reload discards queued and in-flight callbacks even after repeated reset");
  inbox.Push(inbox.Epoch(), {"incoming", "other", "local"});
  const auto resumed = inbox.Take();
  Check(resumed.size() == 1 && !gate.Observe(resumed.front(), "local", true),
        "a reconnect duplicate must stay silent after reload");
  Check(inbox.Take().empty(), "the frame consumes each handoff once");
  Check(!gate.Observe({"stale", "other", "local"}, "different-local", true), "an old account cannot alert");
  Check(!gate.Observe({"stale", "other", ""}, "different-local", true), "an unknown recipient stays silent");
  Check(gate.Observe({"stale", "other", "different-local"}, "different-local", true),
        "a rejected foreign message cannot poison this account's duplicate cache");
  Check(gate.Observe({"incoming", "other", "different-local"}, "different-local", true),
        "a different account owns a fresh ID cache");
}

void PrivateMessageStartup()
{
  using namespace std::chrono_literals;
  using private_message_audio::Gate;
  const Gate::Clock::time_point login{};
  Gate                          gate;
  Check(!gate.Observe({"self", "me", "me"}, "me", true, login)
            && !gate.Observe({"muted", "a", "me", true}, "me", true, login)
            && !gate.Observe({"disabled", "a", "me"}, "me", false, login)
            && !gate.Observe({"foreign", "a", "other"}, "me", true, login) && gate.WaitingForChat(),
        "ineligible messages cannot start the login window or spend its first cue");
  Check(gate.Observe({"one", "a", "me"}, "me", true, login) && !gate.WaitingForChat(),
        "the first eligible DM can alert before chat readiness");
  Check(!gate.Observe({"two", "b", "me"}, "me", true, login)
            && !gate.Observe({"three", "a", "me"}, "me", true, login + 1500ms)
            && !gate.Observe({"four", "b", "me"}, "me", true, login + 3s),
        "one login alert covers different senders, frames and clips shorter than the burst");
  Check(!gate.Observe({"two", "b", "me"}, "me", true, login + 4s)
            && !gate.Observe({"silent", "b", "me", true}, "me", true, login + 4500ms),
        "duplicates and muted messages stay silent during login");
  Check(gate.Observe({"live", "b", "me"}, "me", true, login + 5s)
            && gate.Observe({"live2", "a", "me"}, "me", true, login + 5s),
        "two quiet seconds end throttling for the session, ignoring muted and duplicate deliveries");

  gate.ResetSession();
  gate.ResetSession();
  Check(gate.WaitingForChat() && !gate.Observe({"four", "b", "me"}, "me", true, login + 6s),
        "reload rearms login grouping but remembers IDs silenced in the previous burst");
  gate.ChatReady(login + 7s);
  Check(gate.Observe({"again", "a", "me"}, "me", true, login + 7s), "new mail after reload gets one cue");
  for (int second = 1; second < 10; ++second)
    Check(!gate.Observe({std::to_string(second), "a", "me"}, "me", true, login + 7s + std::chrono::seconds(second)),
          "a continuous startup burst stays silent");
  Check(gate.Observe({"cap", "a", "me"}, "me", true, login + 17s),
        "continuous deliveries cannot extend the ten-second cap");

  Gate quiet;
  quiet.ChatReady(login);
  Check(quiet.Observe({"late", "a", "me"}, "me", true, login + 1min)
            && quiet.Observe({"late2", "a", "me"}, "me", true, login + 1min),
        "a quiet login does not throttle the first later conversation");
  Gate accounts;
  Check(accounts.Observe({"id", "a", "me"}, "me", true, login)
            && accounts.Observe({"id", "a", "other"}, "other", true, login)
            && !accounts.Observe({"another", "b", "other"}, "other", true, login),
        "one account's login alert cannot silence the next account's first cue");
}

void EventStoreOfferSearch()
{
  using event_store_search::Destination;
  constexpr auto root   = SectionID::Tournament_Selection;
  constexpr auto offer  = SectionID::Shop_Showcase;
  constexpr auto bucket = SectionID::Tournament_Store_Bucket_Content;

  event_store_search::OfferReturn search;
  std::string                     field = "Par/Ore";
  Check(search.Visit(offer, Destination::Offer, root, field) && field.empty(), "View saves the Event Store query");
  Check(search.Visit(offer, Destination::Offer, std::nullopt, field), "The draft stays saved while viewing the offer");
  Check(!search.Visit(root, Destination::Unresolved, std::nullopt, field) && search.PendingIn(root),
        "Back can reach the Event Store before its tab or scroller is ready");
  Check(search.Take(root, std::nullopt, true).empty() && search.PendingIn(root),
        "An unavailable bucket read must wait for a confirmed root");
  Check(search.Take(root, false, false).empty() && search.PendingIn(root), "The draft waits for a visible search box");
  Check(search.Take(root, false, true) == "Par/Ore", "Back restores the top-level query");
  Check(search.Take(root, false, true).empty(), "A restored query cannot be replayed");

  field = "Ore";
  search.Visit(offer, Destination::Offer, root, field);
  search.Visit(root, Destination::OtherTab, std::nullopt, field);
  search.Visit(root, Destination::Unresolved, std::nullopt, field);
  Check(!search && search.Take(root, false, true).empty(),
        "A confirmed non-Store tab clears the query before its scroller binds");

  field = "Parsteel";
  search.Visit(offer, Destination::Offer, root, field);
  search.Visit(bucket, Destination::Unresolved, std::nullopt, field);
  Check(!search && search.Take(root, false, true).empty(), "Opening a bucket clears a pending query");

  field = "Parsteel";
  search.Visit(offer, Destination::Offer, root, field);
  search.Visit(root, Destination::Unresolved, std::nullopt, field);
  Check(search.Take(root, true, false).empty() && !search, "A selected bucket clears the draft before field placement");
}

static void PullCooldowns()
{
  using namespace pull_cooldowns;
  constexpr int64_t order = 1800000000000LL, hour = 3600000;
  Check(Millis(order / 1000, 123456789) == order + 123 && !Millis(0, 0) && !Millis(1, -1) && !Millis(1, 1000000000)
            && !Millis(INT64_MAX, 0),
        "cooldown timestamps validate both fields");
  constexpr auto ticks = 621355968000000000ULL + order * 10000ULL;
  Check(UtcMillis(ticks | (1ULL << 62)) == order && !UtcMillis(ticks) && !UtcMillis(ticks | (2ULL << 62))
            && !UtcMillis(ticks | (3ULL << 62)) && !UtcMillis(1ULL << 62) && !UtcMillis((2ULL << 62) - 1),
        "only an absolute UTC timer can stand in for a missing deadline");
  Check(Window{true, false, 1, 0}.Ready(order) && !Window{true, true, 1, 0}.Ready(order)
            && !Window{true, false, 2, 0}.Ready(order) && !Window{true, false, 1, order + 1}.Ready(order)
            && !Window{false, false, 1, 0}.Ready(order),
        "only a ready, single-use offer starts an observation");
  Check(Settled(2, 4) && !Settled(3, 4) && !Settled(2, 3) && !Settled(2, 5) && !Settled(nullptr, 4),
        "failed, incomplete or unreadable claims cannot arm the timer");
  const auto requested = Json::parse(R"([{"bundle":11,"quantity":1},{"bundle":12,"quantity":2}])");
  Json       orders = Json::parse(R"([{"items":[{"bundle":12,"version":3}]},{"items":[{"bundle":11,"version":4}]}])");
  orders[0]["items"].push_back(Json{{"bundle", 12}, {"version", 3}});
  orders[0]["created_ms"] = order + 123;
  orders[1]["created_ms"] = order;
  Awards matches;
  auto   match = [&](const Json& req, const Json& granted) {
    return Match(req, granted, order - 50, order + 2450, matches);
  };
  Check(match(requested, orders).empty() && matches.size() == 2 && matches.at(11).created == order
            && matches.at(12).created == order + 123 && matches.at(11).version == 4,
        "order timestamps follow bundle IDs across reordered single and double pulls");
  const auto cost = Json::parse(R"([{"id":"747099341","amount64":14300}])");
  Purchase   p{11, {1, cost, 0}, matches.at(11), order - 50, order + 2450};
  Window     after{true, true, 0, order + 22 * hour};
  Check(Interval(p, after, cost) == 22 * hour && Interval(p, {true, true, 0, order + 70 * hour}, cost) == 70 * hour,
        "late delivery never shortens a server interval");
  Check(!Interval(p, {true, false, 0, after.opens}, cost) && !Interval(p, {true, true, 1, after.opens}, cost)
            && !Interval(p, {false, true, 0, after.opens}, cost) && !Interval(p, {true, true, 0, order - 1}, cost)
            && !Interval(p, after, Json::array()) && !Interval(p, after, nullptr),
        "a stale, ambiguous or repriced timer cannot qualify");
  p.offer.previous = after.opens;
  Check(!Interval(p, after, cost), "a reused deadline is never a new sample");
  auto reject = [&](auto edit) {
    auto copy = orders;
    edit(copy);
    return !match(requested, copy).empty() && matches.empty();
  };
  Check(reject([](Json& a) { a.erase(0); }) && reject([](Json& a) { a[1] = a[0]; })
            && reject([](Json& a) { a[0]["items"].erase(1); })
            && reject([](Json& a) { a[0]["items"][1]["bundle"] = 11; })
            && reject([](Json& a) { a[0]["items"][1]["version"] = 4; })
            && reject([](Json& a) { a[0]["items"][1] = nullptr; }) && reject([](Json& a) { a[1]["items"].clear(); })
            && reject([](Json& a) { a[1]["items"].push_back(Json{{"bundle", 11}, {"version", 4}}); })
            && reject([](Json& a) { a[1]["items"][0]["bundle"] = 13; })
            && reject([](Json& a) { a[1]["items"].push_back(a[0]["items"][0]); })
            && reject([](Json& a) { a[1]["created_ms"] = nullptr; }) && reject([](Json& a) { a[1]["created_ms"] = 1; })
            && reject([](Json& a) { a[0]["created_ms"] = 1900000000000LL; })
            && !match(Json::array({requested[0], requested[0]}), orders).empty() && matches.empty(),
        "incomplete, duplicated, unrelated or stale orders leave no partial observations");
  for (const auto& qty : Json::array({0, -1, 2.5, "2", nullptr, 4294967298LL})) {
    auto bad           = requested;
    bad[1]["quantity"] = qty;
    Check(!match(bad, orders).empty() && matches.empty(), "quantity must be a positive uint32");
  }
  // G6 Gas, Crystal and Ore from the first live recorder run. Each order
  // contained two identical lines. The three deadlines differed by one second.
  Json batch = Json::array(), receipts = Json::array();
  for (int id : {644386911, 919038407, 1826159559}) {
    batch.push_back({{"bundle", id}, {"quantity", 2}});
    const Json line = {{"bundle", id}, {"version", 19}};
    receipts.push_back({{"items", Json::array({line, line})}, {"created_ms", order + (id == 644386911 ? 0 : 1000)}});
  }
  Check(match(batch, receipts).empty() && matches.size() == 3, "three double pulls produce three awards");
  for (const auto& [id, award] : matches) {
    const auto deadline = order + 10 * hour + (id == 644386911 ? 0 : 1000);
    Check(Interval({id, {2, cost, 0}, award, order - 50, order + 2450}, {true, true, 0, deadline}, cost) == 10 * hour,
          "each repeated line shares its own order's ten hour timer");
  }
}

static void RefineryPulls()
{
  using namespace refinery_pulls;
  const std::array<std::optional<uint32_t>, 5> tiers{2, 3, 4, 2, std::nullopt};
  auto read = [&](int32_t index) { return tiers[index]; };
  Check(Tier(2, 3, read) == 0 && Tier(3, 3, read) == 1 && Tier(4, 3, read) == 2,
        "a selection preview follows the price for the new quantity");
  Check(!Tier(0, 3, read) && !Tier(1, 3, read) && !Tier(2, 4, read) && !Tier(3, 5, read),
        "unselected, missing, duplicate and unreadable tiers stay blank");
  constexpr int64_t gas = 2002611017;
  auto pulls = [](int64_t amount, int64_t price) {
    return Count({gas, static_cast<uint64_t>(price)}, {gas, price}, {gas, amount});
  };
  Check(pulls(8000000, 180000) == 44 && pulls(8000000, 450000) == 17 && pulls(8000000, 1800000) == 4,
        "G6 Gas uses each whole tier price, including the next funded pull");
  Check(pulls(179999, 180000) == 0 && pulls(180000, 180000) == 1 && pulls(0, 180000) == 0,
        "the count rounds down at exact inventory boundaries");
  Check(pulls(INT64_MAX, 1) == INT64_MAX && !pulls(-1, 1) && !pulls(1, 0) && !pulls(1, -1),
        "balances keep all 64 bits and invalid or free prices stay unknown");
  Check(!Count({gas, 450000}, {gas, 180000}, {gas, 8000000})
            && !Count({gas, 1}, {gas, 1}, {gas + 1, 1}) && !Count({gas, 1}, {gas + 1, 1}, {gas + 1, 1}),
        "an outdated tier or an unrelated inventory cannot fund a card");
  Check(Label(0) == "0 PULLS" && Label(1) == "1 PULL" && Label(44) == "44 PULLS", "pull counts match chest casing");
  Check(Amount(0) == "0" && Amount(2900) == "2.9K" && Amount(14750000) == "14.75M"
            && Amount(6600000000000LL) == "6.6T" && Amount(179999) == "179999"
            && Amount(INT64_MAX) == "9223372036854775807",
        "shorten costs without rounding a shortfall into a funded pull");
  Strip strip;
  Check(strip.Update("2 CHESTS", 84) == "2 CHESTS  |  84 PULLS"
            && strip.Update("2 CHESTS  |  84 PULLS", 1) == "2 CHESTS  |  1 PULL"
            && strip.Update("2 CHESTS  |  1 PULL", {}) == "2 CHESTS",
        "refresh replaces our suffix and release restores the quantity");
  Check(strip.Update("3 TRUHEN", 0) == "3 TRUHEN  |  0 PULLS" && strip.Update("5 TRUHEN", {}) == "5 TRUHEN"
            && strip.Update("", 4).empty(),
        "recycled and empty localizations take priority");
  const auto emblem = strip.Update("2 CHESTS", 40, 2);
  Check(emblem.contains(kChestAtlas) && emblem.contains("> 2 | 40 ") && emblem.contains("PULLS")
            && !emblem.contains("CHESTS") && strip.Update(emblem, 40, 2) == emblem,
        "Faction Store combines one chest icon with the selected quantity and funded pulls");
  const auto enaran = strip.Update("1 TRUHE", 200, 1);
  Check(enaran.contains("> 1 | 200 ") && !enaran.contains("TRUHE") && strip.Update(enaran, {}) == "1 TRUHE",
        "a recycled Faction card restores its latest localized quantity");
  const auto empty = strip.Update("2 CHESTS", 0, 2);
  Check(empty.contains("> 2 | 0 ") && strip.Update(empty, 1, 2).contains(">PULL<")
            && strip.Update(strip.rendered, 84) == "2 CHESTS  |  84 PULLS" && strip.Update("", 40, 2).empty(),
        "zero, singular, switching to Refinery and hidden Faction labels");
  Check(FactionStrip(1, 1234).contains("> 1 | 1234 ") && FactionStrip(2, 15200000).contains("> 2 | 15.2M ")
            && FactionStrip(1, 179999).contains("> 1 | 179999 ") && FitsFactionStrip(140) && !FitsFactionStrip(140.5f)
            && !FitsFactionStrip(0),
        "preserve exact large counts and reject missing or oversized width measurements");

  int  reads    = 0;
  auto outgoing = [&] {
    ++reads;
    return 2u;
  };
  Check(DisplayQuantity(2, true, false, outgoing) == 2 && DisplayQuantity(0, true, true, outgoing) == 0
            && DisplayQuantity(0, false, false, outgoing) == 0 && reads == 0,
        "a known tier, an editor deselection and a Refinery card never borrow a faction quantity");
  const auto returning = DisplayQuantity(0, true, false, outgoing);
  Check(returning == 2 && reads == 1 && DisplayQuantity(0, true, false, [] { return 0u; }) == 0,
        "a departing faction card consults its own selection and an unselected offer stays blank");
  Strip transition;
  auto  caption = transition.Update("2 CHESTS", 40, 2);
  Check(transition.Update(caption, 40, returning) == caption && transition.Update(caption, {}) == "2 CHESTS",
        "a sidebar change leaves the outgoing caption intact until the card is released");

  using Binding = QuantityBind<int>;
  int a{}, b{};
  {
    Binding outer(&a);
    outer.quantity = 2;
    {
      Binding other(&b);
      Check(Binding::Find(&a) == &outer && Binding::Find(&b) == &other, "nested binds keep distinct cards");
      other.quantity = 0;
      Check(other.quantity == 0 && outer.quantity == 2, "a zero quantity belongs to the card whose setter supplied it");
    }
    Check(!Binding::Find(&b) && Binding::Find(&a) == &outer && outer.quantity == 2,
          "finishing a child bind leaves no work for the next frame");
    Binding recycled(&a);
    Check(!outer.widget && Binding::Find(&a) == &recycled && !recycled.quantity,
          "recycling the same widget invalidates an older in-flight caption");
    Binding::Release(&a);
    Check(!recycled.widget && !Binding::Find(&a), "releasing a card cancels the current bind");
  }
  Check(!Binding::current, "no queued writes survive a bind");

  {
    int  originals{}, renders{}, live_reads{};
    auto original = [&] { ++originals; };
    auto refresh  = [&](int* card, std::optional<uint32_t> setter) {
      Check(!Binding::Find(card), "finish the native callback before refreshing its card");
      ++renders;
      if (!setter)
        ++live_reads;
      *card = int(DisplayQuantity(setter.value_or(3u), true, false, outgoing));
    };
    auto set   = [&](int* card, uint32_t q) { Binding::Update(card, q, original, refresh); };
    auto dirty = [&] {
      original();
      set(&a, 0);
      Check(!renders, "the dirty callback still owns the label after its setter");
    };
    reads = 0;
    Binding::Update(&a, {}, dirty, refresh);
    Check(originals == 2 && renders == 1 && !live_reads && reads == 1 && a == 2,
          "dirty with an outgoing zero setter performs one faction fallback and one render");
    Binding::Update(&a, {}, original, refresh);
    Check(originals == 3 && renders == 2 && live_reads == 1 && a == 3,
          "a resource update without a setter reads the live quantity once");
    {
      Binding bind(&a);
      auto    nested = [&] {
        set(&a, 2);
        set(&b, 1);
        set(&a, 0);
      };
      Binding::Update(&a, {}, nested, refresh);
      Check(bind.quantity == 0 && b == 1 && renders == 3 && reads == 1,
            "the bind retains its final zero preview while another card refreshes independently");
    }
    Binding::Update(&a, 2, [&] { Binding::Release(&a); }, refresh);
    Check(renders == 3 && !Binding::current, "release during a standalone setter cancels its caption");
    auto rebind = [&] {
      Binding::Release(&a);
      Binding recycled(&a);
      set(&a, 1);
      Check(recycled.quantity == 1, "the new binding receives its own quantity");
      a = int(recycled.quantity.value_or(0));
    };
    Binding::Update(&a, 2, rebind, refresh);
    Check(a == 1 && renders == 3 && !Binding::current, "a returning setter cannot overwrite a recycled card");
    int  hidden{};
    auto hide = [&](int*) { ++hidden; };
    Binding::Bind(&a, [&] { Binding::Update(&a, {}, original, refresh); }, refresh, hide);
    Check(a == 3 && renders == 4 && live_reads == 2 && !hidden,
          "dirty inside bind with no setter reads the live quantity once after binding");
    Binding::Bind(&a, original, refresh, hide);
    Binding::Bind(&a, [&] { Binding::Release(&a); }, refresh, hide);
    Check(hidden == 1 && renders == 4 && !Binding::current, "a quiet bind hides stale text and a release cancels it");
  }

  auto shared = [&](int ready) {
    Selection choices;
    int64_t   id = 1;
    for (uint64_t cost : {180000, 120000, 90000, 60000}) {
      Check(choices.Add(id, 2, id <= ready ? 2 : 0, {gas, cost}, {gas, 15200000}), "valid tier in batch");
      ++id;
    }
    Check(choices.Add(5, 1, 0, {gas + 1, 50}, {gas + 1, 100}) && choices.Add(6, 1, 1, {gas, 0}, {}),
          "single and free offers");
    return std::move(choices).Finish(6, ready + 1);
  };
  for (int ready : {0, 2, 4}) {
    auto        totals = shared(ready);
    const auto& m      = totals.at(gas);
    Check(totals.size() == 1 && m.offers.size() == 4 && m.per_set == 450000 && m.Sets() == 33
              && m.spend
                     == (ready == 4   ? 450000
                         : ready == 2 ? 300000
                                      : 0)
              && m.SetsAfter() == (ready == 4 ? 32 : 33),
          "one pool per resource, separate full selection and first batch");
    auto body = Breakdown(m);
    Check(!body.contains("Not this claim") && body.contains("15,200,000 in stock  ·  450,000 per set"),
          "show exact balances without a status on every offer");
    if (ready == 0)
      Check(SetsLabel(m.Sets()) == "33 full sets" && body.contains("None ready") && !body.contains("Cost now")
                && !body.contains("After claim"),
            "a cooldown is not a free claim");
    if (ready == 2)
      Check(body.contains("Cost now 300,000") && m.After() == 14900000 && body.find("This claim") < body.find("180K")
                && body.find("120K") < body.find("Other selected offers")
                && body.find("Other selected offers") < body.find("90K") && body.contains("After claim 14,900,000"),
            "split the current claim from the other offers and show the projected balance");
    if (ready == 4)
      Check(!body.contains("Other selected offers") && !body.contains("None ready") && body.contains("Cost now 450,000")
                && body.contains("14,750,000 (32 full sets)"),
            "a full claim needs only one breakdown");
  }
  Check(Stock(0) == "0" && Stock(1000) == "1,000" && Stock(INT64_MAX) == "9,223,372,036,854,775,807",
        "group exact balances without rounding");
  Check(BarPage::For(704, 0, 0).count == 0 && BarPage::For(329, 1, 0).count == 0 && BarPage::For(704, 2, 0).count == 2
            && BarPage::For(704, 2, 0).pages == 1,
        "show both Outposts resources at once and suppress an empty or undersized bar");
  {
    // Section 31 and Maverick have an off-centre Bulk Claim button.
    const auto faction = FactionBar::Fit(1615, 60, 549);
    Check(faction.width == 525 && faction.bottom == 6 && 549 - faction.width - FactionBar::gap >= FactionBar::gap
              && BarPage::For(faction.width, 2, 0).pages == 2 && BarPage::For(faction.width, 3, 0).pages == 3,
          "keep the button clear and page both two and three currencies in the remaining space");
    const auto narrow = FactionBar::Fit(1080, 96, 353);
    Check(narrow.bottom > 96 && BarPage::For(narrow.width, 3, 0).count == 2 && FactionBar::Fit(1080, 96, 0).bottom > 96
              && FactionBar::Fit(1080, 96, 354).width == 330 && FactionBar::Fit(2000, 60, 800).width == 704
              && FactionBar::Fit(350, 60, 100).width < 330,
          "move above narrow or unmeasured controls, cap wide panels and reject unusable footers");
  }
  for (float width : {330.f, 599.f, 600.f, 675.f, 676.f, 704.f}) {
    for (size_t n = 1; n <= 9; ++n) {
      Expansion state;
      size_t    seen = 0;
      do {
        auto page = BarPage::For(width, n, state.page);
        Check(page.first == seen && page.count && page.count <= 2 && page.cell >= 252
                  && page.cell * page.count + 2 + (page.pages > 1 ? page.pager : 0) <= width,
              "material pages fit and cover every resource in order");
        seen += page.count;
        state.Toggle(gas);
        state.Advance(page.pages);
        Check(!state.resource, "advancing closes the previous dropdown");
      } while (state.page);
      Check(seen == n, "last page wraps after the final material");
    }
  }
  auto waiting                                                   = shared(0);
  waiting.at(gas).name                                           = "Gas";
  waiting.emplace(gas + 1, shared(2).at(gas)).first->second.name = "Ore";
  Expansion selected;
  selected.Toggle(gas);
  const auto idle = Breakdown(waiting.at(selected.resource));
  Check(idle.contains("Gas") && !idle.contains("Ore") && idle.contains("None ready"),
        "the first dropdown shows only its own offers");
  Check(BreakdownHeight(idle, 26) >= 6 * 25 && BreakdownHeight(idle, 210) > 210,
        "a stale first measurement cannot hide offers, and wrapped lines keep their preferred height");
  selected.Toggle(gas + 1);
  const auto active = Breakdown(waiting.at(selected.resource));
  Check(active.contains("Ore") && !active.contains("Gas") && active.contains("Cost now")
            && !active.contains("None ready"),
        "switching resources replaces the open breakdown");
  Check(BreakdownHeight(active, 0) >= 8 * 25, "partial claims leave room for both group headings");
  selected.Toggle(gas + 1);
  Check(!selected.resource && SetsLabel(1) == "1 full set" && SetsLabel(0) == "0 full sets",
        "repeat click collapses and counts have the correct label");

  Selection mixed;
  Check(mixed.Add(1, 1, 1, {gas, 25}, {gas, 3450}) && mixed.Add(2, 1, 1, {gas, 25}, {gas, 3450})
            && mixed.Add(3, 1, 1, {gas, 175}, {gas, 3450}) && mixed.Add(4, 1, 1, {gas, 175}, {gas, 3450})
            && mixed.Add(5, 1, 0, {gas + 1, 15}, {gas + 1, 29}) && mixed.Add(6, 1, 1, {gas + 1, 15}, {gas + 1, 29}),
        "separate shared balances");
  auto groups = std::move(mixed).Finish(6, 5);
  Check(groups.size() == 2 && groups.at(gas).Sets() == 8 && groups.at(gas).After() == 3050
            && groups.at(gas + 1).Sets() == 0 && groups.at(gas + 1).After() == 14,
        "competing offers do not double-spend");
  auto first = [&] {
    Selection one;
    Check(one.Add(1, 2, 2, {gas, 100}, {gas, 180}), "first tier");
    return one;
  };
  Check(!first().Add(1, 2, 0, {gas, 100}, {gas, 180}) && !first().Add(2, 2, 0, {gas, 100}, {gas, 181})
            && !first().Add(2, 2, 2, {gas, 81}, {gas, 180}) && !first().Add(2, 2, 1, {gas, 60}, {gas, 180})
            && !first().Add(2, 2, 0, {gas, INT64_MAX}, {gas, 180}),
        "reject duplicate, mixed snapshots, overspend, tier drift and overflow");
  auto missing = first(), incomplete = first();
  Check(missing.Add(2, 2, 0, {gas, 80}, {gas, 180}) && incomplete.Add(2, 2, 0, {gas, 80}, {gas, 180})
            && std::move(missing).Finish(3, 1).empty() && std::move(incomplete).Finish(2, 2).empty(),
        "incomplete tab and incomplete batch cannot report a subtotal");
  Check(NeedsRefresh(64) && NeedsRefresh(16384) && !NeedsRefresh(64 | 8192) && !NeedsRefresh(1),
        "resource and selection updates refresh once, while unrelated events do no work");
  toml::table effective;
  Check(Config::Parse(toml::table{}, effective, false)->ui.show_refinery_pulls
            && !Config::Parse(toml::parse("[ui]\nshow_refinery_pulls=false"), effective, false)->ui.show_refinery_pulls,
        "the Refinery count is visible by default and can be disabled");
}

static void BulkSelectionCopy()
{
  using namespace bulk_copy;
  const Scope scope{"owner-A", "283", "RefineSelection"};
  auto        checksum = [](std::string_view input) { return std::to_string(std::hash<std::string_view>{}(input)); };
  Snapshot    snap{1798380100, {{42, 4}, {70, 1}, {110, 10}}};
  auto        encoded = Encode(scope, snap, checksum);
  Check(!encoded.empty() && Decode(scope, encoded, checksum) == snap, "native bulk quantities round trip");
  Choices choices;
  Check(Add(choices, "123:4") && !Add(choices, "123:8") && !Add(choices, "17:0") && !Add(choices, "12:3:4")
            && !Add(choices, "12:4294967296") && !Add(choices, "-1:1") && !Add(choices, "31:1x"),
        "reject malformed native rows");
  Check(!Decode({"owner-B", "283", "RefineSelection"}, encoded, checksum)
            && !Decode({"owner-A", "283", "FactionSelection"}, encoded, checksum)
            && !Decode({"owner-A", "284", "RefineSelection"}, encoded, checksum)
            && !Decode(scope, encoded + "14:1\n", checksum)
            && !Decode(scope, encoded.substr(0, encoded.size() - 1), checksum)
            && Encode({"owner-A", "283", "StoreSelection"}, snap, checksum).empty()
            && Encode(scope, {snap.saved, {}}, checksum).empty(),
        "isolation, invalid key, client drift, checksum and empty protections");
  auto       eligible = [](int64_t id, uint32_t q) { return id == 42 && q == 4; };
  const auto plan     = Reconcile(snap, {{70, 9}, {90, 2}}, eligible);
  Check(plan.missing == Choices{{42, 4}} && plan.skipped == 1 && plan.kept == 1,
        "skip missing or locked bundles and preserve newer choices");
  // A fresh read after a simulated loss has no dependency on a live UI or a claim callback.
  auto restored = Reconcile(*Decode(scope, encoded, checksum), {}, [](auto, auto) { return true; });
  Check(restored.missing == snap.entries && Reconcile(snap, restored.missing, eligible).missing.empty(),
        "a second restore adds nothing");
}

static void BulkSelectionHistory()
{
  using namespace bulk_copy;
  const Scope   refinery{"a", "283", "RefineSelection"};
  auto          checksum = [](std::string_view text) { return std::to_string(std::hash<std::string_view>{}(text)); };
  const Choices saved{{1, 3}, {2, 1}, {5, 1}};
  History       h;
  Remember(h, saved);
  Compare(h, {{1, 3}, {2, 1}}, {}, Change::First);
  h[1].label = {Clean("  <b>Warp</b> \t parts "), "Materials"};
  h[2].label = {"Tokens", "Other"};
  h[5].label = {"Tokens", "Other"};
  Check(h[1].label.name == "Warp parts" && h.at(1).present && !h.at(5).present,
        "backed up IDs persist even if no longer loaded");
  Compare(h, {{2, 1}}, {{1, 3}, {2, 1}}, Change::Purged);
  Check(h.at(1).change == Change::Purged && !h.at(1).removed, "cleanup is not an explicit deselection");
  Compare(h, {}, {{2, 1}}, Change::Confirmed, {2});
  Compare(h, {{2, 1}}, {}, Change::First);
  Check(h.at(2).removed && h.at(2).change == Change::Returned && h.at(1).change == Change::Purged,
        "a reappearing exclusion is different from intentional reselection");
  auto native = h;
  Check(ConfirmEdits(native, saved, {{5, 2}}, {{5, 2}}, {{5, 2}}, {1}, "283") && !AllowsRestore(native, 1)
            && !AllowsRestore(native, 2) && native.at(5).last == 2,
        "a native confirmation records explicit removals and changed quantities even before initial load");
  Check(ConfirmEdits(native, {{5, 2}}, {{1, 1}}, {{1, 1}}, {{1, 1}}, {}, "283") && AllowsRestore(native, 1)
            && AllowsRestore(native, 5),
        "an intentional reselect cancels exclusion while unrelated losses are never deselections");
  Check(!ConfirmEdits(native, {{1, 1}}, {}, {}, {{1, 1}}, {1}, "283") && AllowsRestore(native, 1),
        "unverified native deselection blocks the batch without inventing a confirmed removal");
  for (uint32_t last : {1u, 2u}) {
    const uint32_t older = 3 - last;
    History        prior;
    Remember(prior, {{1, last}});
    Remember(prior, {{1, older}});
    auto display = Inspect(prior, {}, {}, {{1, older}}, {}, true, true);
    Check(SelectionQuantity({}, prior, 1) == last && SelectionQuantity({{1, older}}, prior, 1) == older
              && display.changes.size() == 1 && display.changes.front().state == "Missing x" + std::to_string(last)
              && display.changes.front().detail.contains("Backup x" + std::to_string(older)),
          "newest selection determines the missing bracket in either direction");
  }
  h.at(1).acknowledged = "123456789abcdef0";
  for (auto [live, persisted] : std::vector<std::pair<Choices, Choices>>{
           {{}, {}}, {{{7, 2}}, {}}, {{}, {{7, 2}}}, {{{7, 1}}, {{7, 2}}}, {{{7, 2}}, {{7, 1}}}}) {
    History edits;
    Check(!ConfirmEdits(edits, {{7, 1}}, {{7, 2}}, live, persisted, {}, "283") && edits.at(7).last == 1
              && NeedsReview(edits, {}),
          "a lost quantity change cannot authorize a stale backup");
    auto again = DecodeHistory(refinery, EncodeHistory(refinery, edits, checksum), checksum);
    Check(again && NeedsReview(*again, {}) && !NeedsReview(h, {})
              && ConfirmEdits(*again, {}, {{7, 2}}, {{7, 2}}, {{7, 2}}, {}, "283") && !NeedsReview(*again, {}),
          "verification gaps persist only for the affected history until a confirmed edit");
  }
  const auto bytes = EncodeHistory(refinery, h, checksum);
  Check(!bytes.empty() && DecodeHistory(refinery, bytes, checksum) == h
            && DecodeHistory({"a", "284", "RefineSelection"}, bytes, checksum) == h
            && !DecodeHistory({"a", "283", "FactionSelection"}, bytes, checksum)
            && !DecodeHistory({"b", "283", "RefineSelection"}, bytes, checksum)
            && !DecodeHistory(refinery, bytes + "x", checksum),
        "history survives updates without granting another player or store access");
  for (auto bad : {"1:1\t101\tx\ty", "1:1\t101\tx\ty\n1:1\t100\tx\tz\n", "1:1\t10x\tx\ty\n", "2:0\t100\tx\ty\n"}) {
    auto data = HistoryHeader(refinery) + bad;
    Check(!DecodeHistory(refinery, checksum(data) + "\n" + data, checksum), "bad history is never applied");
  }
  const Catalog offers{{2, {{"Tokens", "Other"}, "On cooldown", true}},
                       {3, {{"Warp parts", "New"}, "", true}},
                       {4, {{"WARP PARTS", "New"}, "", true}},
                       {6, {{"No bulk", "Other"}, "", false}}};
  const auto    report = Inspect(h, offers, {{2, 1}}, saved, {{2, 1}}, true, true);
  Check(report.available.size() == 3 && report.unseen.size() == 2 && report.changes.size() == 3,
        "catalog includes unselected offers and separates unobserved IDs");
  auto by_id = [&](int64_t id) { return std::ranges::find(report.changes, id, &ClaimRow::id); };
  Check(by_id(1) != report.changes.end() && by_id(1)->detail.contains("Same name #3 +1")
            && by_id(1)->detail.contains("cleanup") && by_id(2) != report.changes.end()
            && by_id(2)->state == "Back after removal" && by_id(2)->detail.contains("cooldown"),
        "ambiguous names stay diagnostic and the confirmed removal is explained");
  Check(report.repeated_names == 1 && report.co_selected_names == 0 && report.unseen_name_matches == 2,
        "count repeated titles separately from historical IDs with a name match");
  const Choices together{{3, 1}, {4, 1}};
  const auto    twins = Inspect({}, offers, together, {}, together, true, true);
  const auto    namesake = [&](int64_t id, std::string_view detail) {
    const auto row = std::ranges::find(twins.available, id, &ClaimRow::id);
    return row != twins.available.end() && row->detail.contains(detail);
  };
  Check(twins.co_selected_names == 1 && twins.unseen_name_matches == 0 && twins.changes.empty()
            && namesake(3, "Same name #4 (selected)") && namesake(4, "Same name #3 (selected)"),
        "coexisting IDs in one category are not a lost selection or a proposed replacement");
  const auto one = Inspect(h, offers, {{4, 1}}, {}, {{4, 1}}, true, true);
  Check(std::ranges::any_of(one.unseen, [](auto& r) { return r.id == 1 && r.detail.contains("#4 (selected) +1"); }),
        "show an already selected namesake first even if another has a lower ID");
  const Snapshot original{100, saved};
  const auto     copy = Encode(refinery, original, checksum);
  Check(HistoricalChoices({"a", "284", "RefineSelection"}, copy, checksum) == saved
            && HistoricalChoices({"a", "284", "FactionSelection"}, copy, checksum).empty()
            && HistoricalChoices({"b", "284", "RefineSelection"}, copy, checksum).empty()
            && HistoricalChoices(refinery, copy + "x", checksum).empty()
            && !Decode({"a", "284", "RefineSelection"}, copy, checksum),
        "an earlier client copy is evidence only and stays scoped");
  const auto restored =
      Reconcile(original, {}, [&](int64_t id, uint32_t) { return AllowsRestore(h, id) && offers.contains(id); });
  Check(restored.missing.empty() && restored.skipped == 3, "no restore by ambiguous name or after an explicit removal");
  auto partial = Inspect(h, {}, {}, saved, {{1, 3}}, false, false);
  Check(partial.unseen.size() == 3 && partial.unseen.front().state == "Unresolved"
            && partial.unseen.front().detail.contains("incomplete"),
        "cold caches do not prove a deletion");
  Compare(h, {}, {{2, 1}}, Change::First);
  Compare(h, {{2, 2}}, {}, Change::Confirmed);
  Check(!h.at(2).removed && h.at(2).last == 2, "explicit reselection supersedes a previous exclusion");
}

static void ClaimCatalog()
{
  using namespace bulk_copy;
  const std::string fed = CategoryKey("factions", 11), other = CategoryKey("factions", 112);
  const Catalog     offers{
      {101, {{"K't'inga shards", fed}, "", true, {"loot", 55, 2}}},
      {102, {{"K't'inga shards", other}, "", true, {"loot", 55, 3}}},
      {103, {{"K't'inga shards", fed}, "", true, {"loot", 66, 1}}},
      {104, {{"Other", fed}, "", true}},
  };
  History       history;
  const Choices saved{{101, 1}, {102, 3}, {105, 1}, {106, 1}};
  const Choices live{{101, 1}, {102, 3}};
  Remember(history, saved);
  history[105].label = {"Old shards", fed};
  history[106].label = {"Old shards", other};
  Compare(history, live, {}, Change::First);
  auto          lists = Inspect(history, offers, live, saved, live, true, true);
  Check(lists.available.size() == 4 && lists.changes.size() == 2 && lists.unseen.size() == 2,
        "full diagnostic catalog kept separately from the review");
  Check(CategoryTitle(CategoryKey("refining_ship_parts", 0)) == "Ship Parts", "refinery label from game category");
  {
    auto vault = review::TabKey({"Strongbox", "Refining Emperors Vault #123"});
    Check(vault == "refining emperors vault" && CategoryTitle(vault) == "GS-31"
              && review::TabKey({"Same offer", "Factions #123"}) == "factions #123"
              && review::TabKey({"Same offer", "Factions #456"}) != "factions #123",
          "refinery labels use the category while factions keep their exact ID");
  }
  OfferGroups groups(lists);
  Check(groups.with_store_id == 3 && groups.shared == 1 && groups.simultaneous == 1 && groups.differing_standing == 1
            && groups.standing_rules == 3 && groups.types.at("loot") == 3 && lists.changes.size() == 2,
        "shared store IDs and different standing gates do not combine separate live selections");

  auto variants                     = offers;
  variants.at(101).facts.store_id   = 0;
  variants.at(101).facts.store_read = true;
  variants.at(102).facts.store_id   = -1;
  variants.at(102).facts.store_read = true;
  variants.at(101).facts.native_id  = 101;
  variants.at(101).facts.groups     = std::vector<int64_t>{25, 26};
  variants.at(102).facts.groups     = std::vector<int64_t>{26};
  variants.at(104).facts.groups     = std::vector<int64_t>{25};
  variants[107]                     = {{"K't'inga shards", other}, "No longer bulk eligible", false};
  history[105].label.name           = "K'T'INGA shards";
  auto pending                      = Inspect(history, variants, live, saved, saved, false, true);
  Check(pending.namesakes.size() == 1 && pending.namesakes.at(105) == std::vector<int64_t>{101, 102, 103, 107}
            && pending.available.size() == 4 && pending.unseen.size() == 2 && !live.contains(105),
        "preview keeps all matching IDs including ineligible and cross-category offers without substitution");
  OfferGroups evidence(pending);
  Check(evidence.zero == 1 && evidence.negative == 1 && evidence.unavailable == 1 && evidence.with_store_id == 1
            && evidence.native_is_bundle == 1 && evidence.memberships.shared == 2
            && evidence.memberships.simultaneous == 1 && evidence.memberships.mixed_names == 1,
        "absent keys, failed reads and counterexamples remain distinct");
  const Choices after_pull{{11, 2}, {12, 3}};
  auto preview = DescribeReload(after_pull, after_pull, 3);
  Check(preview.title == "2 selected in game" && preview.detail.starts_with("3 saved on this PC")
            && !preview.detail.contains("Switch store tabs"),
        "a post-purchase preview distinguishes persisted game choices from local history");
  Check(DescribeReload(after_pull, {{11, 1}, {12, 3}}, 2).title == "Checking selections…"
            && DescribeReload({}, {}, 2).title == "Checking selections…"
            && review::SelectionAccess(after_pull, after_pull, {}) == review::Access::Complete,
        "a post-purchase exact comparison is ready as soon as the editor is clean");
  Retry retry;
  auto  now = Retry::Clock::time_point{};
  using namespace std::chrono_literals;
  {
    Retry returned;
    returned.Refreshed(now);
    Check(!returned.Due(now + 10s), "store refreshes do not start polling an idle drawer");
    returned.Schedule(now, "editing");
    returned.Schedule(now, "editing");
    returned.Refreshed(now);
    returned.Refreshed(now + 60ms);
    Check(!returned.Due(now + 99ms) && returned.Due(now + 100ms), "View return coalesces the header refresh burst");
    returned.Schedule(now + 100ms, "");
    returned.Refreshed(now + 101ms);
    Check(!returned.Due(now + 10s), "a settled store stops the retry");
  }
  Check(!retry.Due(now) && retry.Schedule(now, "binding") && !retry.Due(now + 249ms) && retry.Due(now + 250ms),
        "waiting starts a delayed retry without polling every frame");
  now += 250ms;
  Check(!retry.Schedule(now, "binding") && !retry.Due(now + 499ms) && retry.Due(now + 500ms),
        "same waiting reason backs off without redrawing");
  for (int i = 0; i < 10; ++i)
    retry.Schedule(now, "binding");
  Check(!retry.Due(now + 4999ms) && retry.Due(now + 5000ms) && retry.Schedule(now, "pending") && retry.Due(now + 250ms),
        "backoff is bounded and a new gate restarts the short delay");
  retry.Schedule(now, {});
  Check(!retry.Due(now + 1h), "successful reads stop retries");
}

static void ClaimMemory()
{
  using namespace bulk_copy;
  const Scope scope{"player", "1.000.53831", "RefineSelection"};
  const auto& version  = scope.client;
  auto        checksum = [](std::string_view s) { return std::to_string(std::hash<std::string_view>{}(s)); };
  auto        picks    = [](int n) {
    Choices result;
    for (int i = 1; i <= n; ++i)
      result.emplace(i, 3);
    return result;
  };
  History    rows;
  const auto before = picks(165), resolved = picks(133);
  auto       after = resolved;
  after.insert({{166, 1}, {167, 2}, {168, 5}});
  Compare(rows, resolved, {}, Change::First);
  Check(!CountMemory(rows, resolved, version).total, "passive observations never establish confirmed choices");
  {
    auto saved = SaveCurrent(scope, rows, resolved, resolved);
    Check(SavedList({}, {}, version) == ListState::Empty && SavedList(rows, resolved, version) == ListState::First
              && !SaveCurrent(scope, {}, {}, {}) && !SaveCurrent(scope, rows, resolved, before)
              && saved && SavedList(*saved, resolved, version) == ListState::Saved
              && DecodeHistory(scope, EncodeHistory(scope, *saved, checksum), checksum) == saved
              && SavedList(*saved, before, version) == ListState::Partial,
          "save only a complete nonempty list and remember the first save after restart");
    auto again = *saved;
    again.at(1).automatic = "123456789abcdef0";
    Check(SaveCurrent(scope, again, resolved, resolved) == again, "saving again preserves explicit approvals");
    auto missing = resolved;
    missing.erase(1);
    auto changed = resolved;
    ++changed.at(2);
    Check(!SaveCurrent(scope, again, missing, missing) && !SaveCurrent(scope, again, changed, changed),
          "save cannot overwrite a dropped offer or changed quantity");
    const auto dropped = CountMemory(again, missing, version);
    Check(dropped.OnlyAbsent(1) && !dropped.OnlyAbsent(0) && dropped.State(missing.size()) == ListState::Review,
          "only a choice absent from the catalog can wait quietly, without unlocking replacement");
    auto mixed = missing;
    ++mixed.at(2);
    Check(!CountMemory(again, mixed, version).OnlyAbsent(1),
          "an unavailable offer cannot hide a changed quantity on another selection");
    Scope updated{scope.owner, "next-client", scope.key};
    auto  migrated = SaveCurrent(updated, again, missing, missing);
    Check(SavedList(again, missing, updated.client) == ListState::First && migrated
              && SavedList(*migrated, missing, updated.client) == ListState::Saved && migrated->at(1) == again.at(1)
              && !migrated->at(1).Remembered(updated.client)
              && CountMemory(*migrated, missing, updated.client).missing == 0
              && SaveCurrent(updated, again, changed, changed),
          "a retired offer from an older client cannot block a new list or authorize a restore");
    again.at(1).ForgetChoice();
    Check(!SaveCurrent(scope, again, resolved, resolved), "save never revives a deliberate removal");
  }
  Check(ConfirmEdits(rows, before, resolved, after, after, {}, version)
            && CountMemory(rows, after, version).total == 168 && CountMemory(rows, after, version).missing == 32
            && rows.at(134).confirmed == 3 && !rows.at(134).present && rows.at(168).confirmed == 5,
        "Refinery confirms three additions without losing 32 pending saved choices");
  rows.at(134).acknowledged = "123456789abcdef0";
  const auto bytes          = EncodeHistory(scope, rows, checksum);
  Check(!bytes.empty() && DecodeHistory(scope, bytes, checksum) == rows
            && !DecodeHistory({"other", version, scope.key}, bytes, checksum)
            && !DecodeHistory({scope.owner, version, "FactionSelection"}, bytes, checksum)
            && !CountMemory(rows, after, "new-client").total,
        "memory survives reload and respects owner, store and client");
  auto damaged                   = bytes.substr(bytes.find('\n') + 1);
  damaged[damaged.find('@') + 1] = '0';
  Check(!DecodeHistory(scope, checksum(damaged) + '\n' + damaged, checksum),
        "invalid confirmation quantity fails even with an intact checksum");
  Check(ConfirmEdits(rows, after, after, after, after, {}, version) && CountMemory(rows, after, version).missing == 32,
        "later confirms retain unresolved choices");
  auto changed = after;
  changed[168] = 1;
  Check(!ConfirmEdits(rows, after, after, changed, after, {}, version) && rows.at(168).confirmed == 5,
        "mismatched save never updates confirmed quantity");
  Check(ConfirmEdits(rows, after, after, changed, changed, {}, version) && rows.at(168).confirmed == 1,
        "a quantity applied during the native confirm replaces the previous choice");
  Compare(rows, after, changed, Change::First);
  Check(rows.at(168).confirmed == 1, "observations cannot replace a confirmed quantity");
  {
    auto missing = after;
    missing.erase(168);
    auto history = rows;
    Compare(history, missing, after, Change::First);
    review::Items unresolved;
    review::AddUnresolved(unresolved, history, version, missing, after);
    review::AddUnresolved(unresolved, history, "another-client", missing, missing);
    Check(!unresolved.contains(168), "a persisted choice or other client cannot authorize forgetting a conflict");
    review::AddUnresolved(unresolved, history, version, missing, missing);
    const auto& item   = unresolved.at(168);
    auto        stale  = history;
    stale.at(168).last = 3;
    Check(item.forget_only && item.quantity == 1 && item.conflicting_quantity == 5 && !item.Individual()
              && !review::VerifiedMissing(item) && review::Indicators::From(unresolved, true).offers.contains(168)
              && !review::ForgetUnresolved(stale, item, version, missing, missing)
              && !review::ForgetUnresolved(history, item, version, after, missing)
              && !review::ForgetUnresolved(history, item, version, missing, after)
              && !review::ForgetUnresolved(history, item, "another-client", missing, missing)
              && review::ForgetUnresolved(history, item, version, missing, missing) && history.at(168).removed
              && !history.at(168).confirmed && !review::ForgetUnresolved(history, item, version, missing, missing),
          "a vanished choice with conflicting quantities can only be forgotten locally and once");
  }
  Compare(rows, after, after, Change::Confirmed, {134});
  Check(rows.at(134).removed && !rows.at(134).confirmed && CountMemory(rows, after, version).missing == 31,
        "leave off clears remembered choice without losing other pending choices");

  rows.clear();
  auto active = picks(69), reduced = picks(68);
  Check(ConfirmEdits(rows, picks(76), active, reduced, reduced, {69}, version) && rows.at(69).removed
            && !rows.at(69).confirmed && CountMemory(rows, reduced, version).total == 75
            && CountMemory(rows, reduced, version).missing == 7,
        "Faction confirm distinguishes seven drops from one removal");
  Check(ConfirmEdits(rows, active, active, active, active, {}, version) && rows.at(69).removed,
        "game reappearance before an unrelated edit does not undo a removal");
  Check(!ConfirmEdits(rows, reduced, active, active, reduced, {}, version) && rows.at(69).removed,
        "failed reselect keeps the deliberate removal");
  Check(ConfirmEdits(rows, reduced, reduced, active, active, {}, version) && rows.at(69).Remembered(version),
        "reselection applied during confirmation restores intent");
}

static void ClaimMirror()
{
  using namespace bulk_copy;
  using economy::Json;
  const Scope scope{"one", "1.0", std::string(Refinery)};
  auto checksum = [](std::string_view value) { return fmt::format("{:016x}", std::hash<std::string_view>{}(value)); };
  const Choices  live{{1, 2}, {2, 4}, {3, 1}};
  const Snapshot source{1234, {{2, 7}, {3, 1}, {4, 2}}};
  const auto     bytes = Encode(scope, source, checksum);
  Check(Decode(scope, bytes, checksum) == source && !Decode({"two", "1.0", scope.key}, bytes, checksum)
            && !Decode({"one", "1.1", scope.key}, bytes, checksum)
            && !Decode({"one", "1.0", std::string(Factions)}, bytes, checksum)
            && !Decode(scope, bytes + "9:1\n", checksum),
        "incoming snapshot is scoped by player, client and store and rejects corruption");
  namespace fs    = std::filesystem;
  const auto temp = fs::temp_directory_path()
                    / ("stfc-transfer-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  if (!fs::create_directory(temp)) {
    Check(false, "create isolated transfer folder");
    return;
  }
  const auto file = temp / "store.snapshot";
  Check(transfer::WriteNew(file, bytes) && !transfer::WriteNew(file, "overwrite")
            && transfer::ReadList(scope, file, 1234, checksum) == source
            && !transfer::ReadList(scope, file, 1233, checksum)
            && !transfer::ReadList({"two", "1.0", scope.key}, file, 1234, checksum)
            && !transfer::ReadList(scope, temp, 1234, checksum),
        "exports never overwrite files and imports reject future dates, wrong accounts and directories");
  const auto later_file = temp / "store.later";
  Check(transfer::WriteNew(later_file, Encode(transfer::LaterScope(scope), source, checksum))
            && transfer::ReadLater(scope, later_file, checksum) == source.entries
            && !transfer::ReadList(scope, later_file, 1234, checksum)
            && transfer::ReadLater(scope, file, checksum).empty()
            && transfer::ReadLater({"two", scope.client, scope.key}, later_file, checksum).empty()
            && transfer::ReadLater({scope.owner, "1.1", scope.key}, later_file, checksum).empty()
            && transfer::ReadLater({scope.owner, scope.client, std::string(Factions)}, later_file, checksum).empty(),
        "later choices survive a file reload, reject other players, clients and stores, and cannot be imported");
  const Snapshot second{1235, live};
  const auto     owner = [&](std::string_view config, std::string_view user) {
    return checksum(std::string(config) + "/" + std::string(user));
  };
  auto profile = [&](std::string_view config, std::string_view user) {
    return Scope{owner(config, user), scope.client, scope.key};
  };
  auto exported = [&](const Scope& local, std::string_view config, std::string_view user) {
    return transfer::ExportScope(local, config, "default", [&] { return user; }, owner);
  };
  auto left = profile("left/config.toml", "A"), right = profile("right.toml", "A"), wrong = profile("right.toml", "B");
  const auto portable      = exported(left, "left/config.toml", "A");
  const auto portable_file = temp / "portable.snapshot";
  Check(portable == profile("default", "A") && portable == exported(right, "right.toml", "A")
            && !exported(left, "left/config.toml", "B").Valid()
            && transfer::WriteNew(portable_file, Encode(portable, source, checksum))
            && transfer::ReadList(right, portable_file, 1235, checksum, portable.owner) == source
            && !transfer::ReadList(wrong, portable_file, 1235, checksum, exported(wrong, "right.toml", "B").owner)
            && !transfer::ReadList(right, portable_file, 1235, checksum),
        "exports follow the same account across profiles without broadening local reads");
  const auto undo = temp / "undo.snapshot";
  Check(transfer::WriteNew(undo, Encode(right, second, checksum))
            && !transfer::WriteNew(undo, Encode(right, source, checksum))
            && transfer::ReadList(right, undo, 1235, checksum, portable.owner) == second
            && !transfer::ReadList(left, undo, 1235, checksum, portable.owner),
        "picker accepts the local undo copy and a concurrent writer cannot replace it");
  auto chosen = transfer::ReadList(scope, file, 1234, checksum);
  Check(chosen.has_value(), "the picker can read the list without creating an incoming copy");
  if (chosen) {
    auto displayed = mirror::Compare(live, std::move(*chosen));
    auto confirmed = displayed;
    displayed      = {};
    Check(fs::remove(file) && transfer::WriteNew(file, Encode(scope, second, checksum)) && confirmed.source == source
              && confirmed.rows.size() == 3 && transfer::ReadList(scope, file, 1235, checksum) == second
              && !fs::exists(temp / "incoming"),
          "a confirmation owns the reviewed choices even if the drawer closes and the file is replaced");
  }
  fs::remove_all(temp);
  auto preview = mirror::Compare(live, source);
  Check(preview.rows.size() == 3 && preview.rows.front().id == 1 && preview.removed == Ids{1} && preview.changed == 1
            && preview.added == 1 && mirror::Compare(source.entries, source).rows.empty(),
        "mirror compares exact IDs and quantities and lists removals first");
  const auto exact = DescribeImport(mirror::Compare(source.entries, source));
  Check(exact.review == "Done" && exact.headline == "All 3 selections and quantities match.",
        "an exact import ends at Done");
  Choices more = source.entries;
  more.emplace(5, 1);
  more.emplace(6, 1);
  auto extra               = mirror::Compare(more, source);
  extra.rows[0].label.name = "Exclusive Periphery Intel";
  extra.rows[1].label.name = "Maverick Credits";
  const auto outcome       = DescribeImport(extra);
  Check(outcome.headline == "All 3 choices in the file are already selected." && outcome.review == "Review 2 removals"
            && !outcome.mixed
            && ImportImpact(extra) == "Remove Exclusive Periphery Intel ×1\nRemove Maverick Credits ×1\n",
        "all file choices can match while replacement would remove two local selections");
  more.at(2) = 1;
  Check(DescribeImport(mirror::Compare(more, source)).mixed && DescribeImport(preview).review == "Review all 3"
            && ImportImpact(preview) == "Remove 1\nChange 1 quantity\nAdd 1\n",
        "matching offer IDs with a different quantity must never read as already selected");
  Check(DescribeImport(mirror::Compare({}, source)).review == "Review 3 additions"
            && DescribeImport(mirror::Compare({{2, 1}, {3, 1}, {4, 2}}, source)).review == "Review 1 quantity",
        "single-kind import actions describe their effect");
  using Filter = mirror::Preview::Filter;
  Check(preview.Range(Filter::All) == std::pair<size_t, size_t>{0, 3}
            && preview.Range(Filter::Remove) == std::pair<size_t, size_t>{0, 1}
            && preview.Range(Filter::Quantity) == std::pair<size_t, size_t>{1, 2}
            && preview.Range(Filter::Add) == std::pair<size_t, size_t>{2, 3} && preview.rows.at(1).id == 2
            && preview.rows.at(2).id == 4,
        "comparison tabs partition all changes without filtering the replacement");
  auto added = live;
  added.emplace(4, 2);
  const auto remaining = mirror::Compare(added, source);
  Check(remaining.Range(Filter::Add) == std::pair<size_t, size_t>{2, 2} && remaining.removed.size() == 1
            && remaining.changed == 1,
        "adding missing choices leaves quantity edits and removals visible");
  History history;
  ConfirmEdits(history, {}, live, live, live, {}, scope.client);
  for (auto& [id, r] : history) {
    r.label     = {std::to_string(id), "store"};
    r.automatic = checksum("old");
  }
  for (auto& row : preview.rows) {
    row.label           = {std::to_string(row.id), "store"};
    row.terms["prices"] = Json::array({Json{{"quantity", row.after}, {"cost", Json::array()}}});
  }
  auto valid       = [](const mirror::Row&) { return true; };
  auto supports    = [](int64_t id, uint32_t q) { return id == 3 && q == 1; };
  auto unavailable = [](int64_t, uint32_t) { return false; };
  Check(!preview.CanReplace() && !mirror::Prepare(scope, live, history, preview, checksum),
        "an unchecked comparison cannot replace the list");
  {
    auto partial = preview;
    Ids  visited;
    auto inspect = [&](const mirror::Row& row) {
      visited.insert(row.id);
      return row.id == 2;
    };
    Check(partial.CheckOffers(live, false, inspect, unavailable) && visited == Ids{1, 2, 4}
              && partial.unverified == Ids{1, 3, 4} && partial.rows.size() == 4 && partial.rows.back().id == 3
              && partial.rows.back().before == 1 && partial.rows.back().after == 1
              && partial.Range(Filter::All) == std::pair<size_t, size_t>{0, 4}
              && partial.Range(Filter::Add) == std::pair<size_t, size_t>{2, 3},
          "unavailable removals, additions and unchanged IDs stay visible beside verified quantity changes");
    Check(!partial.CanReplace() && !partial.CheckOffers(live, true, valid, supports)
              && !mirror::Prepare(scope, live, history, partial, checksum),
          "a comparison with unresolved offers cannot become writable when an offer returns");
    auto exact_file = mirror::Compare(source.entries, source);
    Check(exact_file.CheckOffers(source.entries, false, valid, supports) && exact_file.unverified == Ids{2, 4}
              && exact_file.rows.size() == 2 && !exact_file.CanReplace(),
          "matching lists still show every unverified quantity");
    auto changed_tier = preview;
    Check(changed_tier.CheckOffers(
              live, false, [](const auto& row) { return row.id != 2; }, supports)
              && changed_tier.unverified == Ids{2} && !changed_tier.CanReplace()
              && !mirror::Prepare(scope, live, history, changed_tier, checksum),
          "an unverified quantity blocks replacement even if the preview already has a label and price");
  }
  int  unchanged       = 0;
  auto check_unchanged = [&](int64_t id, uint32_t q) {
    ++unchanged;
    return supports(id, q);
  };
  Check(preview.CheckOffers(live, false, valid, check_unchanged) && unchanged == 1 && preview.CanReplace()
            && preview.CheckOffers(live, true, valid, check_unchanged) && unchanged == 2
            && !preview.CheckOffers(live, true, valid, unavailable)
            && !preview.CheckOffers(
                live, true, [](const auto& row) { return row.id != 4; }, supports),
        "the strict pass rechecks both unchanged choices and every changed offer before a save");
  auto fresh = mirror::Compare({}, source);
  for (auto& row : fresh.rows) {
    row.label           = {row.id == 3 ? "Unique" : "Same name", "store"};
    row.terms["prices"] = Json::array({Json{{"quantity", row.after}, {"cost", Json::array()}}});
  }
  Check(fresh.CheckOffers({}, false, valid, unavailable) && fresh.CanReplace(),
        "an empty store only needs the file's additions verified");
  fresh.MarkNamesakes();
  Check(fresh.rows.front().namesake && fresh.rows.back().namesake && !fresh.rows.at(1).namesake,
        "only duplicate titles need offer IDs in the comparison");
  auto initial = mirror::Prepare(scope, {}, {}, fresh, checksum);
  Check(initial && initial->guard.empty() && initial->confirmed.size() == source.entries.size()
            && initial->confirmed.at(2).confirmed == 7
            && DecodeHistory(scope, EncodeHistory(scope, initial->confirmed, checksum), checksum) == initial->confirmed,
        "a first import can initialize an empty store with no previous history or approvals");
  History passive;
  Compare(passive, live, {}, Change::First);
  auto overlap = mirror::Prepare(scope, live, passive, preview, checksum);
  Check(overlap && SavedList(overlap->confirmed, source.entries, scope.client) == ListState::Saved
            && overlap->confirmed.at(3).Remembered(scope.client)
            && CountMemory(overlap->confirmed, {{2, 7}, {4, 2}}, scope.client).missing == 1,
        "replacing a list protects matching offers too, even on the first visit");
  auto records = mirror::Prepare(scope, live, history, preview, checksum);
  {
    History mixed = history;
    auto&   away = mixed[99] = history.at(3);
    away.present             = false;
    away.change              = Change::Missing;
    auto kept                = mirror::Prepare(scope, live, mixed, preview, checksum, {99});
    Check(kept && kept->confirmed.at(99) == away && !mirror::Prepare(scope, live, mixed, preview, checksum)
              && !mirror::Prepare(scope, live, mixed, preview, checksum, {3, 99}),
          "an import preserves only verified out-of-store selections, never an unknown or active ID");
    review::Items rows;
    review::AddUnavailable(rows, mixed, {3, 99, 100}, scope.client);
    Check(rows.size() == 1 && rows.contains(99) && rows.at(99).unavailable && !rows.at(99).Individual()
              && !review::Indicators::From(rows, true).count && !review::VerifiedMissing(rows.at(99)),
          "only a saved absent offer gets a quiet row, without a badge or an add action");
    if (rows.contains(99)) {
      const auto    item      = rows.at(99);
      const auto    unchanged = mixed;
      Choices       later{{99, item.quantity}};
      review::Items deferred;
      review::DeferUnavailable(rows, deferred, {{99, item.quantity + 1}});
      Check(rows.contains(99) && deferred.empty(), "a saved-for-later preference cannot hide a changed quantity");
      for (int open = 0; open < 2; ++open) {
        review::PruneLater(later, mixed, {99}, scope.client);
        review::DeferUnavailable(rows, deferred, later);
        Check(rows.empty() && deferred.contains(99) && mixed == unchanged,
              "opening the saved-for-later list leaves the unavailable choice tucked away on the next open");
        rows.merge(deferred);
      }
      rows.at(99).unavailable = false;
      rows.at(99).replacement = true;
      review::AddUnavailable(rows, mixed, {99}, scope.client);
      review::DeferUnavailable(rows, deferred, later);
      Check(rows.contains(99) && deferred.empty(), "a saved-for-later choice cannot hide a replacement");
      auto returned = mixed;
      returned[100] = away;
      later[100]    = item.quantity;
      review::PruneLater(later, returned, {100}, scope.client);
      review::PruneLater(later, returned, {99, 100}, scope.client);
      Check(later == Choices{{100, item.quantity}},
            "an unselected offer returning and leaving again expires just its own preference");
      returned[100].ForgetChoice();
      review::PruneLater(later, returned, {99, 100}, scope.client);
      Check(later.empty(), "forgetting a saved choice also retires its display preference");
      Check(rows.at(99).replacement && !rows.at(99).unavailable
                && !review::ForgetUnavailable(mixed, scope, item, {{99, item.quantity}})
                && !review::ForgetUnavailable(mixed, scope, rows.at(99), live)
                && review::ForgetUnavailable(mixed, scope, item, live) && away.removed && !away.confirmed
                && away.automatic.empty() && !review::ForgetUnavailable(mixed, scope, item, live),
            "a replacement takes priority and a stale removal cannot clear an active or already removed choice");
    }
  }
  Check(
      records && records->confirmed.at(1).removed && !records->confirmed.at(1).confirmed
          && records->confirmed.at(2).confirmed == 7 && records->confirmed.at(4).confirmed == 2
          && records->confirmed.at(2).automatic.empty() && records->confirmed.at(3) == history.at(3)
          && records->guard.at(1).review_required && records->guard.at(2).automatic.empty()
          && DecodeHistory(scope, EncodeHistory(scope, records->confirmed, checksum), checksum) == records->confirmed,
      "mirror confirms additions, changed quantities and removals together, retaining untouched choices and approvals");
  if (records) {
    // Simulate a restart after the store committed the removal but before local confirmation.
    auto          interrupted = DecodeHistory(scope, EncodeHistory(scope, records->guard, checksum), checksum);
    review::Items notices;
    Check(interrupted.has_value(), "interrupted import retains its guard on disk");
    if (interrupted) {
      Compare(*interrupted, source.entries, {}, Change::First);
      review::AddUnresolved(notices, *interrupted, scope.client, source.entries, source.entries);
      Check(notices.size() == 1 && notices.contains(1) && notices.at(1).forget_only && !notices.at(1).Individual()
                && !review::VerifiedMissing(notices.at(1)) && review::Indicators::From(notices, true).count == 1
                && !review::ForgetUnresolved(*interrupted, notices.at(1), scope.client, live, live)
                && review::ForgetUnresolved(*interrupted, notices.at(1), scope.client, source.entries, source.entries)
                && interrupted->at(1).removed && !interrupted->at(1).confirmed
                && !review::ForgetUnresolved(*interrupted, notices.at(1), scope.client, source.entries, source.entries)
                && !NeedsReview(*interrupted, source.entries) && interrupted->at(2).review_required,
            "only a still-missing interrupted edit may be forgotten, and only once");
    }
  }
  Check(mirror::Staged(live, live, {1}, {1}) && mirror::Staged(live, {{2, 4}, {3, 1}}, {1}, {1})
            && !mirror::Staged(live, live, {1}, {}) && !mirror::Staged(live, live, {1}, {1, 3})
            && !mirror::Staged(live, {{2, 8}, {3, 1}}, {1}, {1}),
        "staging proves all removals and rejects unrelated changes");
  auto changed = live;
  changed[2]   = 3;
  Check(!mirror::Prepare(scope, changed, history, preview, checksum),
        "an intervening local edit invalidates the preview");
  auto stale              = preview;
  stale.source.entries[4] = 3;
  Check(!mirror::Prepare(scope, live, history, stale, checksum), "a replaced source invalidates the preview");
  stale                   = preview;
  stale.rows.back().terms = Json{};
  Check(!mirror::Prepare(scope, live, history, stale, checksum), "no partial mirror if a new quantity is unavailable");
  preview.rows.pop_back();
  Check(!mirror::Prepare(scope, live, history, preview, checksum),
        "every proposed change must be visible in the preview");
}

static void ClaimStoreEvents()
{
  using namespace bulk_copy;
  using namespace std::chrono_literals;
  StoreRefresh refresh;
  auto         now = StoreRefresh::Clock::time_point{};
  refresh.Presented();
  refresh.Request(now);
  refresh.Request(now + 90ms);
  Check(!refresh.Due(now + 99ms, false) && refresh.Due(now + 100ms, false),
        "a burst of native events keeps its first deadline");
  Check(refresh.NeedAssessment(false, false) && !refresh.NeedAssessment(false, true),
        "a tab change can resolve a pending selection even without a retry reason");
  refresh.next.reset();
  ++refresh.revision;
  refresh.Request(now + 120ms);
  Check(!refresh.Current() && refresh.NeedAssessment(false, true),
        "a new catalog invalidates the report even with identical selection maps");
  Check(!refresh.Due(now + 300ms, true) && refresh.Due(now + 300ms, false),
        "an event arriving during capture survives until the next checked read");
  refresh.next.reset();
  refresh.Presented();
  Check(!refresh.Due(now + 1h, false) && refresh.Current(), "a quiet store never schedules another catalog scan");

  struct Binding {
    Scope   scope;
    Choices live, persisted, pending;
    int     context;
    bool    operator==(const Binding&) const = default;
  };
  const Binding           initial{{"owner-A", "283", "RefineSelection"}, {{11, 1}}, {{11, 1}, {22, 3}}, {{22, 3}}, 1};
  TransferOrigin<Binding> dialog{initial, 7, true};
  Check(dialog.Matches(initial, 7, true) && !dialog.Matches(initial, 8, true) && !dialog.Matches(initial, 7, false),
        "a delayed file operation cannot cross catalog or permission changes");
  for (int change = 0; change < 5; ++change) {
    auto current = initial;
    switch (change) {
      case 0:
        current.scope.owner = "owner-B";
        break;
      case 1:
        ++current.live.at(11);
        break;
      case 2:
        ++current.persisted.at(22);
        break;
      case 3:
        current.pending.clear();
        break;
      case 4:
        ++current.context;
        break;
    }
    Check(!dialog.Matches(current, 7, true), "a file result belongs only to the original exact binding and lists");
  }

  review::Item offer{11, {"Exchange", "Continuum"}, 2};
  offer.possible_offer = 22;
  offer.replacement    = true;
  offer.terms          = {{"price", 42}};
  review::Items fresh{{11, offer}};
  Check(SameReplacement(offer, fresh), "the same uniquely paired replacement remains available");
  fresh.at(11).terms["price"] = 52;
  Check(!SameReplacement(offer, fresh), "a new price requires a fresh decision");
  fresh.at(11)    = offer;
  fresh[33]       = offer;
  fresh.at(33).id = 33;
  Check(!SameReplacement(offer, fresh) && !SameReplacement(offer, {}),
        "a competing or withdrawn pairing cancels a queued replacement");
}

static void ClaimRecovery()
{
  using namespace bulk_copy;
  using economy::Json;
  using enum review::Decision;
  auto now                        = Json::parse(R"({
    "version":2,"client":"A","store":"Faction","complete":true,
    "tracked":{"10":{"quantity":2,"live":0,"saved":0}},
    "loaded":{"10":{}},
    "offers":{"10":{"name":"Charts","category":"Augment","type":"virtual","standing":4,"client":"A",
      "bulk_eligible":true,"availability":"On cooldown","details":{
      "prices":[{"quantity":2,"cost":[{"type":"resource","id":"2091114360","amount64":2400}]}],
      "rewards":{"static":[],"showcase":[]}}}}})");
  {
    auto doc                          = now;
    doc["tracked"]["10"]["confirmed"] = 2;
    auto away                         = doc;
    away["loaded"].erase("10");
    away["offers"]["10"]["absent"] = true;
    Check(review::Indicators::From(review::Assess(away, doc, {}), true).count == 0,
          "a saved offer that left the store needs no review");
    auto returned = review::Assess(doc, away, {});
    Check(returned.at(10).Individual() && returned.at(10).quantity == 2
              && review::Indicators::From(returned, true).count == 1,
          "a returning offer can be restored at its saved quantity");
    auto remembered = review::Assess(doc, {}, {});
    auto flags      = review::Indicators::From(remembered, true);
    Check(flags.count == 1 && flags.categories.at("augment") == 1 && flags.offers.at(10).caption == "Missing choice"
              && !review::Indicators::From(remembered, false).count,
          "only settled, verified missing choices flag a restore");
    History history;
    ConfirmEdits(history, {{10, 2}}, {}, {}, {}, {}, "A");
    history.at(10).label = {"Charts", "Augment"};
    for (bool eligible : {true, false}) {
      auto blocked                             = doc;
      blocked["offers"]["10"]["bulk_eligible"] = eligible;
      blocked["offers"]["10"]["availability"]  = eligible ? "Quantity unavailable" : "No longer bulk eligible";
      auto  rows                               = review::Assess(blocked, {}, {});
      auto& item                               = rows.at(10);
      auto  next                               = history;
      next[11]                                 = history.at(10);
      next[11].present                         = true;
      Check(item.unsupported && !item.Individual() && !review::VerifiedMissing(item)
                && review::Indicators::From(rows, true).count == 1 && !review::Indicators::From(rows, false).count
                && !review::ForgetUnavailable(next, {"a", "A", "FactionSelection"}, item, {{10, 2}})
                && review::ForgetUnavailable(next, {"a", "A", "FactionSelection"}, item, {{11, 2}})
                && next.at(10).removed && next.at(11).Remembered("A"),
            "an unsupported quantity or bulk offer can be forgotten individually without touching a live choice");
      auto conflict                         = blocked;
      conflict["tracked"]["10"]["quantity"] = 5;
      auto dropped                          = history;
      Compare(dropped, {{10, 5}}, {}, Change::First);
      Compare(dropped, {}, {}, Change::First);
      auto notices = review::Assess(conflict, {}, {});
      Check(notices.empty(), "a passive quantity cannot become a restore candidate");
      review::AddUnresolved(notices, dropped, "A", {}, {});
      Check(notices.at(10).quantity == 2 && notices.at(10).forget_only
                && review::ForgetUnresolved(dropped, notices.at(10), "A", {}, {}),
            "a withdrawn offer with conflicting quantities still has a local forget action");
      auto incomplete                                  = blocked;
      incomplete["at_ms"]                              = 1;
      incomplete["progress"]                           = Json::object();
      incomplete["offers"]["10"]["details"]["rewards"] = nullptr;
      auto            prior                            = Json::object();
      trace::Findings findings;
      trace::Compare(incomplete, prior, findings);
      auto limited = review::Assess(incomplete, prior, {});
      Check(!incomplete.at("offers").at("10").contains("details") && limited.contains(10) && limited.at(10).unsupported
                && !limited.at(10).Individual() && !review::VerifiedMissing(limited.at(10)),
            "a confirmed unsupported choice can still be removed when its reward details are incomplete");
      incomplete["offers"]["10"]["bulk_eligible"] = nullptr;
      Check(review::Assess(incomplete, prior, {}).empty(), "unknown bulk support cannot authorize removal");
      blocked["offers"]["10"]["bulk_eligible"] = true;
      blocked["offers"]["10"]["availability"]  = "Loading";
      Check(!review::Assess(blocked, {}, {}).at(10).unsupported, "a failed quantity read cannot authorize removal");
    }
    {
      auto  rows      = remembered;
      auto& duplicate = rows[88] = rows.at(10);
      duplicate.id               = 88;
      duplicate.label.category   = "Other";
      rows[27].label.name        = "Unique";
      review::MarkNamesakes(rows);
      Check(rows.at(10).namesake && rows.at(88).namesake && !rows.at(27).namesake,
            "distinguish duplicate offer names across categories before paging or focusing a row");
    }
    auto plan            = review::Decide(remembered, {{10, Restore}}, history, {});
    Check(remembered.at(10).recoverable && !review::Decide(remembered, {}, history, {}) && plan
              && plan->restore == Choices{{10, 2}},
          "verified memory works without a manual copy or diagnostics and requires a decision");
    {
      auto current = doc;
      current["offers"]["10"]["details"]["requires"] = Json::array();
      auto prior = current;
      prior["tracked"]["10"]["saved"] = 2;
      prior["tracked"]["10"]["live"] = 2;
      auto restored = review::Assess(current, prior, {});
      auto repeated = doc;
      repeated["offers"]["10"]["details"]["requires"] = Json::array();
      Check(review::VerifiedMissing(restored.at(10))
                && review::VerifiedMissing(review::Assess(repeated, current, {}).at(10)),
            "matching terms persist across repeated missing observations");
      auto unseen = current;
      unseen["tracked"]["10"]["observed_only"] = true;
      Check(review::Assess(unseen, prior, {}).empty(), "passive first visits do not offer to restore choices");
      review::Items group;
      History saved;
      for (int id = 1; id <= 111; ++id) {
        group[id] = restored.at(10);
        group[id].id = id;
        saved[id] = history.at(10);
      }
      auto checksum = [](std::string_view bytes) { return fmt::format("{:016x}", std::hash<std::string_view>{}(bytes)); };
      review::Draft all;
      review::SelectVerified(all, group);
      const Scope scope{"main", "A", std::string(Factions)};
      auto plan = review::PrepareRecovery(scope, saved, {{120, 5}}, group, all, true, checksum, review::Pick::Price);
      Check(plan && plan->expected.size() == 112 && plan->expected.at(120) == 5 && plan->targets.size() == 111
                && plan->history.at(111).automatic
                       == review::PriceApproval(group.at(111).terms, group.at(111).quantity, checksum),
            "group keep remembers the selected price while preserving existing quantities");
      if (plan) {
        auto rules            = plan->history;
        rules.at(2).automatic = "always";
        auto second = review::PrepareRecovery(scope, rules, {}, group, all, false, checksum, review::Pick::Automatic);
        Check(second && second->expected.size() == 111 && second->history.at(2).automatic == "always"
                  && second->history.at(1).automatic == rules.at(1).automatic,
              "a repeated loss can restore all previously authorized offers without rewriting their policies");
        rules.at(3).automatic.clear();
        Check(!review::PrepareRecovery(scope, rules, {}, group, all, false, checksum, review::Pick::Automatic),
              "a missing permission invalidates an automatic batch before staging");
      }
      auto forever    = review::PrepareRecovery(scope, saved, {}, group, all, true, checksum, review::Pick::Forever);
      auto priorRules = saved;
      priorRules.at(1).automatic = "always";
      auto once = review::PrepareRecovery(scope, priorRules, {}, group, all, true, checksum, review::Pick::Once);
      Check(forever && once && forever->expected == once->expected && forever->expected.size() == 111
                && std::ranges::all_of(forever->history, [](auto& p) { return p.second.automatic == "always"; })
                && std::ranges::all_of(once->history, [](auto& p) { return p.second.automatic.empty(); })
                && !review::PrepareRecovery(scope, saved, {}, group, all, true, checksum, review::Pick::Leave),
            "the same 111 choices support Always Keep or Add Back Once, never a group removal");
      group[1].warning = "Higher cost";
      group[15].changed_offer = true;
      group[105].recoverable = false;
      review::Draft unchanged;
      review::SelectVerified(unchanged, group);
      auto mixed = review::PrepareRecovery(scope, saved, {}, group, unchanged, true, checksum, review::Pick::Price);
      Check(mixed && mixed->expected.size() == 108 && !mixed->expected.contains(105)
                && mixed->history.at(1) == saved.at(1) && mixed->history.at(15) == saved.at(15)
                && mixed->history.at(105) == saved.at(105) && mixed->history.at(2).automatic.starts_with('p'),
            "108 unchanged, two changed and one unavailable are separate decisions");
      Check(!review::PrepareRecovery(scope, saved, {}, group, all, true, checksum, review::Pick::Price)
                && !review::PrepareRecovery(scope, saved, {}, group, all, true, checksum, review::Pick::Forever)
                && !review::PrepareRecovery(scope, saved, {}, group, all, true, checksum, review::Pick::Once),
            "a stale restore-all fails as a unit");
      all.clear();
      review::SelectVerified(all, group);
      Check(
          all.size() == 108 && !all.contains(1) && !all.contains(15) && !all.contains(105)
              && review::PrepareRecovery(scope, saved, {}, group, {{1, Restore}, {15, Restore}}, false, checksum,
                                         review::Pick::Once)
              && !review::PrepareRecovery(scope, saved, {}, group, {{15, Always}}, false, checksum, review::Pick::Once)
              && !review::PrepareRecovery(scope, saved, {}, group, {{105, Restore}}, false, checksum,
                                          review::Pick::Once),
          "explicit cross-page choices allow a changed price, never blanket approval or an unavailable offer");
    }
    for (bool rename : {true, false}) {
      auto prior                                   = doc;
      prior["offers"]["10"]["details"]["requires"] = Json::array();
      auto current                                 = prior;
      if (rename)
        current["offers"]["10"]["name"] = "Charts [Tier 9]";
      else
        current["offers"]["10"]["details"]["requires"].push_back(Json{{"type", "level"}, {"amount", 9}});
      for (bool selected : {false, true}) {
        auto during                      = current;
        during["tracked"]["10"]["saved"] = 2;
        during["tracked"]["10"]["live"]  = selected ? 2 : 0;
        review::Assess(during, prior, {});
        auto lost    = current;
        auto dropped = review::Assess(lost, during, {});
        Check(dropped.at(10).Individual() && !review::VerifiedMissing(dropped.at(10)),
              "a change first seen while selected or pending still needs review after the game drops the offer");
      }
      for (int pass = 0; pass < 2; ++pass) {
        auto          seen = current;
        auto          rows = review::Assess(seen, prior, {});
        review::Draft all;
        review::SelectVerified(all, rows);
        Check(all.empty() && rows.at(10).Individual() && rows.at(10).changed_offer,
              "same-ID name or requirement changes stay out of select all after reopening");
        prior = std::move(seen);
      }
    }
    {
      auto checksum = [](std::string_view bytes) {
        return fmt::format("{:016x}", std::hash<std::string_view>{}(bytes));
      };
      const Scope scope{"main", "A", std::string(Factions)};
      auto        rows  = remembered;
      auto        saved = history;
      Check(!review::VerifiedMissing(rows.at(10)), "no observed price evidence means no bulk restoration");
      rows.at(10).same_terms = true;
      for (int id = 11; id <= 19; ++id) {
        rows[id]    = rows.at(10);
        rows[id].id = id;
        saved[id]   = history.at(10);
      }
      rows[13].warning = "Price changed";
      rows[14].confirmed_client.clear();
      rows[15].possible_offer = 42;
      rows[16].guidance       = "Pending";
      rows[17].recoverable    = false;
      rows[18].replacement    = true;
      rows[19].selected       = true;
      review::Draft queue;
      review::ToggleDecision(queue, 10, Restore);
      review::ToggleDecision(queue, 10, Always);
      review::ToggleDecision(queue, 11, LeaveOff);
      review::SelectVerified(queue, rows);
      review::SelectVerified(queue, rows);
      Check(queue == review::Draft{{10, Always}, {11, LeaveOff}, {12, Restore}},
            "select all skips warnings, replacements and incomplete evidence across pages, preserving explicit "
            "decisions");
      review::ToggleDecision(queue, 12, Restore);
      Check(queue.size() == 2 && !queue.contains(12), "pressing a queued action again undoes only that choice");
      auto page = review::VisibleRestores({&rows.at(11), &rows.at(12)}, 0, 2);
      queue.insert(page.begin(), page.end());
      const Choices live{{50, 3}};
      auto          mixed = review::Decide(rows, queue, saved, live);
      Check(mixed && mixed->always == Ids{10} && mixed->leave == Ids{11} && mixed->restore == Choices{{10, 2}, {12, 2}},
            "select shown fills unqueued rows without overwriting another decision");
      Check(!review::BatchHistory(scope, saved, live, rows, *mixed, checksum),
            "a failed Always Select check stops the full batch before staging");
      auto& terms                = rows.at(10).terms;
      terms["requires"]          = Json::array();
      terms["rewards"]["static"] = Json::array({Json{{"id", "42"}, {"type", "resource"}, {"quantity", 10}}});
      auto prepared              = review::BatchHistory(scope, saved, live, rows, *mixed, checksum);
      Check(prepared && prepared->at(11).removed && !prepared->at(11).confirmed && prepared->at(10).present
                && prepared->at(10).automatic == review::Approval(terms, 2, checksum)
                && !prepared->at(10).automatic.empty() && prepared->at(12).automatic.empty() && prepared->at(12).present
                && prepared->at(50).last == 3 && !saved.at(11).removed,
            "one verified batch persists only requested approvals, preserves live choices and isolates the original "
            "history");
      saved[10].review_required = true;
      Choices staged{{10, 2}, {12, 2}};
      int     saves = 0;
      auto    clear = [&] { staged.clear(); };
      Check(!review::SaveStaged(
                true,
                [&] {
                  ++saves;
                  return false;
                },
                clear)
                && staged.empty() && saves == 1,
            "a failed save clears every staged choice before an unrelated confirmation");
      staged.emplace(22, 3);
      Check(review::SaveStaged(
                true,
                [&] {
                  ++saves;
                  return true;
                },
                clear)
                && staged == Choices{{22, 3}} && saves == 2,
            "a later native save sees only the new choice");
      Check(!review::SaveStaged(
                false,
                [&] {
                  ++saves;
                  return true;
                },
                clear)
                && staged.empty() && saves == 2,
            "staging failure clears the draft without issuing a save");
      Choices pending;
      auto    setQuantity = [&] {
        staged.emplace(22, 3);
        pending.emplace(40, 2);
      };
      setQuantity();
      Check(!review::SaveStaged(
                review::StagedPending({}, 1, pending),
                [&] {
                  ++saves;
                  return true;
                },
                clear)
                && staged.empty() && saves == 2 && review::StagedPending({{40, 2}}, 1, pending)
                && !review::StagedPending({{41, 2}}, 1, pending) && !review::StagedPending({{40, 1}}, 1, pending)
                && !review::StagedPending({}, -1, Choices{}) && !review::StagedPending({}, 0, std::nullopt),
            "a setter introducing pending choices stops the global save, even if preferences still match");
      Check(!review::Decide(rows, queue, saved, live) && !review::Decide(rows, {{15, Restore}}, saved, live),
            "an interrupted approval or a replacement cannot enter a queued save");
    }
    history.at(10).confirmed_client = "B";
    Check(!review::Decide(remembered, {{10, Restore}}, history, {}), "stale confirmation cannot restore");
    doc["tracked"]["10"]["confirmed"] = 1;
    doc["offers"]["10"]["backup"]     = 2;
    Check(!review::Assess(doc, {}, {}).contains(10),
          "an older backup cannot override a different confirmed amount");
  }
  auto original                   = now;
  auto match                      = now;
  match["tracked"]["10"]["saved"] = 2;
  match["loaded"]                 = Json{{"20", Json::object()}};
  auto& offers                    = match["offers"];
  offers["20"]                    = offers.at("10");
  offers["10"]["absent"]          = true;
  offers["10"]["possible_id"]     = "20";
  auto& alt                       = offers["20"]["details"];
  alt["rewards"]["static"].push_back(Json{{"id", "242008317"}, {"quantity", 250}, {"type", "resource"}});
  alt["rewards"]["showcase"] = alt["rewards"]["static"];
  auto possible              = review::Assess(match, {}, {});
  Check(possible.size() == 1 && !possible.at(10).missing && !possible.at(10).recoverable
            && possible.at(10).warning.contains("Now 250"),
        "possible alternate has a warning and no restore action");
  Check(!possible.at(10).selected && !review::Without(possible.at(10), {{10, 2}}),
        "no removal from a namesake comparison");
  {
    using enum review::Pick;
    auto checksum = [](std::string_view bytes) { return fmt::format("{:016x}", std::hash<std::string_view>{}(bytes)); };
    const Scope scope{"main", "A", std::string(Factions)};
    auto        doc      = match;
    doc["store"]         = scope.key;
    auto& tracked        = doc["tracked"]["10"];
    tracked["confirmed"] = 2;
    tracked["name"]      = "Charts";
    tracked["category"]  = "Augment";
    for (auto id : {"10", "20"}) {
      doc["offers"][id]["details"]["requires"] = Json::array();
      // Both versions pay credits. Only one adds charts. A real fixed
      // baseline also makes an identical third offer a valid replacement.
      doc["offers"][id]["details"]["rewards"]["static"].push_back(
          Json{{"id", "12345"}, {"quantity", 1000}, {"type", "resource"}});
    }
    doc["offers"]["10"]["details"]["conditions"] = Json::array({Json{{"type", "before_timer"}}});
    doc["offers"]["20"]["details"]["conditions"] = Json::array();
    doc["loaded"]["20"]                          = doc["offers"]["20"];
    auto        rows                             = review::Assess(doc, {}, {});
    const auto& item                             = rows.at(10);
    Check(item.variant && !item.replacement && item.Individual() && review::Tile(item) == 20
              && review::TileCaption(item) == "Rewards changed" && item.delta.reward.previous == "0"
              && item.delta.reward.current == "250" && SameReplacement(item, rows),
          "a verified alternate keeps the reward comparison and counts a showcase copy only once");
    auto reverse = review::VariantReward(item.terms, item.prior_terms, 2);
    Check(reverse && reverse->worse, "a lost fixed reward is shown as a decrease");
    {
      auto settled       = doc;
      settled["settled"] = true;
      settled["matches"] = Json::array({Json{{"missing", 10}, {"confirmed", 2}, {"candidates", Json::array({20})}}});
      settled["tracked"]["20"] = tracked;
      auto& selected           = settled["offers"]["20"];
      selected["selected"] = selected["saved"] = 2;
      Choices quiet;
      auto    notes = review::ExplainAway(settled, &quiet);
      Check(quiet == Choices{{10, 2}} && notes.at(10).contains("Other version selected"),
            "the old choice is available under saved for later while its alternate is selected");
      selected["selected"] = 0;
      quiet.clear();
      review::ExplainAway(settled, &quiet);
      Check(quiet.empty(), "a pending alternate alone cannot hide the old choice");
    }
    History       history;
    const Choices live{{30, 3}}, saved{{10, 2}, {30, 3}, {40, 1}};
    Remember(history, saved);
    auto& source            = history.at(10);
    source.label            = item.label;
    source.confirmed        = 2;
    source.confirmed_client = scope.client;
    source.automatic        = "always";
    Check(!review::Select(item, Automatic, scope, history, live, saved, checksum)
              && !review::Select(item, review::Pick::Leave, scope, history, live, saved, checksum)
              && !review::Select(item, Price, scope, history, live, saved, checksum)
              && !review::PrepareRecovery(scope, history, live, rows, {{10, Restore}}, false, checksum, Once),
          "a variant cannot inherit an old rule, enter a group edit or remove the original");
    {
      auto                           first = rows;
      std::map<int64_t, std::string> comparisons;
      review::ResolveNotices(first, doc, comparisons, checksum);
      auto initial = history;
      initial.at(10).automatic.clear();
      auto kept = review::Select(first.at(10), Forever, scope, initial, live, saved, checksum);
      auto once = review::Select(first.at(10), Once, scope, initial, live, saved, checksum);
      Check(kept && once && once->history.at(10).automatic.empty() && once->history.at(20).automatic.empty()
                && kept->history.at(10).automatic == review::VersionApproval(10, 2, checksum)
                && kept->history.at(20).automatic == review::VersionApproval(20, 2, checksum),
            "only Always Keep Both creates separate x2 permissions for the two reviewed IDs");
      auto disk             = DecodeHistory(scope, EncodeHistory(scope, kept->history, checksum), checksum);
      auto back             = doc;
      back["settled"]       = false;
      back["tracked"]["20"] = tracked;
      back["tracked"]["20"]["acknowledged"] = disk->at(20).acknowledged;
      back["tracked"]["10"]["saved"]        = 0;
      back["offers"]["20"]["absent"]        = true;
      back["offers"]["10"].erase("absent");
      back["offers"]["10"].erase("possible_id");
      back["loaded"]  = Json{{"10", back["offers"]["10"]}};
      back["matches"] = Json::array({Json{{"missing", 20}, {"candidates", Json::array({10})}}});
      auto returned   = [&](Json snapshot) {
        auto missing = review::Assess(snapshot, {}, {});
        return review::Rotations(missing, snapshot, checksum);
      };
      const auto    rotations = returned(back);
      const auto&   swap      = rotations.at(20);
      const Choices pending{{20, 2}, {40, 1}};
      auto          can = [&](const History& h, const Choices& p) {
        return review::CanRotate(swap, scope, h, live, kept->saved, p, checksum);
      };
      Check(SameReplacement(swap, rotations) && can(*disk, pending) && !can(once->history, pending)
                && !can(*disk, {{20, 1}, {40, 1}}) && !can(*disk, {{20, 2}})
                && review::CanRotate(swap, scope, *disk, live, {{30, 3}, {40, 1}}, {{40, 1}}, checksum)
                && !review::CanRotate(swap, scope, *disk, {}, {}, {}, checksum)
                && !review::Select(swap, Forever, scope, *disk, live, kept->saved, checksum),
            "rotate only with verified quantities, even if the game already dropped the outgoing ID");
      auto plan = review::Select(swap, Automatic, scope, *disk, live, kept->saved, checksum);
      Check(plan && plan->saved == saved && plan->live == Choices{{10, 2}, {30, 3}}
                && plan->history.at(10).automatic == disk->at(10).automatic
                && plan->history.at(20).automatic == disk->at(20).automatic
                && review::Supplement(live, kept->saved, *plan, 20, 10, 2, true) == Choices{{10, 2}, {40, 1}},
            "claiming switches the native entry back without losing either rule or unrelated pending entries");
      auto forward                             = doc;
      forward["tracked"]["10"]["acknowledged"] = plan->history.at(10).acknowledged;
      forward["tracked"]["20"]                 = tracked;
      forward["tracked"]["20"]["saved"]        = 0;
      forward["matches"] = Json::array({Json{{"missing", 10}, {"candidates", Json::array({20})}}});
      auto again         = returned(forward);
      Check(again.contains(10)
                && review::CanRotate(again.at(10), scope, plan->history, live, saved, {{10, 2}, {40, 1}}, checksum),
            "the next reversal works from the new comparison receipt");
      for (const auto& rule : {std::string("always"), review::PriceApproval(item.prior_terms, 2, checksum),
                               review::Approval(item.prior_terms, 2, checksum)}) {
        auto preapproved             = history;
        preapproved.at(10).automatic = rule;
        auto both                    = review::Select(first.at(10), Forever, scope, preapproved, live, saved, checksum);
        auto restart =
            both ? DecodeHistory(scope, EncodeHistory(scope, both->history, checksum), checksum) : std::nullopt;
        Check(!rule.empty() && restart && can(*restart, pending),
              "the old rule permits an unchanged return after restart");
        if (!restart)
          continue;
        auto restored = review::Select(swap, Automatic, scope, *restart, live, kept->saved, checksum);
        Check(
            restored && restored->history.at(10).automatic == rule
                && review::CanRotate(again.at(10), scope, restored->history, live, saved, {{10, 2}, {40, 1}}, checksum),
            "the original rule survives both directions with its restrictions intact");
        if (!restored)
          continue;
        auto third           = item;
        third.variant        = false;
        third.replacement    = true;
        third.possible_offer = 21;
        third.terms          = third.prior_terms;
        Check(review::CanChoose(third, scope, restored->history, live, live)
                  && review::Approved(restored->history.at(10), third, scope, checksum)
                  && !review::Approved(restored->history, third, scope, checksum)
                  && !review::Select(third, Automatic, scope, restored->history, live, live, checksum)
                  && review::Select(third, Once, scope, restored->history, live, live, checksum),
              "after A to B to A even an otherwise compatible C needs the player's own decision");
        if (rule == "always") {
          const Scope refinery{"main", "A", std::string(Refinery)};
          auto        drift           = restored->history;
          drift.at(10).label.category = drift.at(20).label.category = "refining nx01 resources";
          drift.at(10).label.name = drift.at(20).label.name = "Charts - Tier 1";
          third.label                                       = drift.at(10).label;
          third.terms["requires"] = Json::array({Json{{"type", "faction_standing"}, {"id", "123"}}});
          third.prior_terms       = third.terms;
          third.label.category += " #123";
          for (auto name : {"Charts - Tier 1", "Charts - Tier 2"}) {
            third.label.name = name;
            review::ObserveLabel(drift.at(10), third.label, third.terms, refinery, checksum);
            Check(drift.at(10).label == third.label && drift.at(10).automatic == rule
                      && review::CanChoose(third, refinery, drift, live, live)
                      && !review::Select(third, Automatic, refinery, drift, live, live, checksum)
                      && review::Select(third, Once, refinery, drift, live, live, checksum),
                  "a suffix or tier loaded on A alone cannot give a third ID the pair's permission");
          }
        }
        if (rule != "always") {
          auto raised                                      = swap;
          raised.terms["prices"][0]["cost"][0]["amount64"] = 2500;
          Check(!review::RotationApproved(raised, scope, *restart, checksum), "the original price limit still applies");
        }
      }
      for (auto id : {10, 20}) {
        auto bad = *disk;
        bad.at(id).automatic.clear();
        Check(!can(bad, pending), "a receipt alone cannot grant Always Keep for either version");
        bad                = *disk;
        bad.at(id).removed = true;
        Check(!can(bad, pending), "explicit removal wins even with an intact receipt");
        bad                         = *disk;
        bad.at(id).confirmed_client = "B";
        Check(!can(bad, pending), "both approvals must be current on this client");
      }
      auto rejectReturn = [&](auto mutate) {
        auto changed = back;
        mutate(changed);
        Check(returned(changed).empty(), "stale or ambiguous pairs cannot displace a pending ID");
      };
      auto otherTab                        = back;
      otherTab["loaded"]["21"]             = otherTab["loaded"]["10"];
      otherTab["loaded"]["21"]["category"] = "Other";
      otherTab["matches"][0]["candidates"].push_back(21);
      Check(SameReplacement(swap, returned(otherTab)), "another tab's namesake is not a competing version");
      auto pendingTerms        = back;
      pendingTerms["at_ms"]    = 1;
      pendingTerms["progress"] = Json::object();
      pendingTerms["offers"].erase("20");
      auto loading                            = pendingTerms;
      loading["offers"]["10"]["availability"] = "Loading";
      auto            baseline                = doc;
      trace::Findings findings;
      trace::Compare(loading, baseline, findings);
      auto loadingRows = review::Assess(loading, baseline, {});
      Check(review::Rotations(loadingRows, loading, checksum).empty(), "no return while the tile is loading");
      trace::Compare(pendingTerms, loading, findings);
      auto loadedRows = review::Assess(pendingTerms, loading, {});
      Check(SameReplacement(swap, review::Rotations(loadedRows, pendingTerms, checksum)),
            "a temporary loading tile cannot prevent a verified return");
      auto badQuote                                      = swap;
      badQuote.terms["prices"][0]["cost"][0]["id"]       = "";
      badQuote.prior_terms["prices"][0]["cost"][0]["id"] = "";
      auto noGrant                                       = *disk;
      noGrant.at(10).automatic.clear();
      Check(!review::CanRotate(badQuote, scope, noGrant, live, kept->saved, pending, checksum),
            "an unreadable price cannot match a missing grant");
      rejectReturn([](Json& d) { d["loaded"]["21"] = d["loaded"]["10"]; });
      rejectReturn([](Json& d) { d["tracked"]["20"].erase("acknowledged"); });
      rejectReturn([](Json& d) { d["offers"]["10"]["bulk_eligible"] = false; });
      rejectReturn([](Json& d) { d["tracked"]["10"]["live"] = d["tracked"]["10"]["saved"] = 2; });
      rejectReturn([](Json& d) { d["offers"]["20"]["details"]["rewards"]["static"][0]["quantity"] = 1; });
      rejectReturn([](Json& d) { d["offers"]["10"]["details"]["prices"][0]["cost"][0]["amount64"] = 2500; });
    }
    for (auto pick : {Forever, Once}) {
      auto plan = review::Select(item, pick, scope, history, live, saved, checksum);
      auto disk = plan ? DecodeHistory(scope, EncodeHistory(scope, plan->history, checksum), checksum) : std::nullopt;
      Check(plan && disk && plan->live == Choices{{20, 2}, {30, 3}} && plan->saved == Choices{{20, 2}, {30, 3}, {40, 1}}
                && review::Supplement(live, saved, *plan, 10, 20, 2, true) == Choices{{20, 2}, {40, 1}}
                && disk->at(10).automatic == "always" && review::SavedAway(disk->at(10), scope.client)
                && disk->at(20).confirmed == 2
                && disk->at(20).automatic == (pick == Forever ? review::VersionApproval(20, 2, checksum) : "")
                && disk->at(20).automatic != review::PriceApproval(item.terms, 2, checksum),
            "the native list gets the current version and both local quantities survive restart independently");
      if (!disk)
        continue;
      Compare(*disk, live, plan->saved, Change::Missing);
      auto again                      = doc;
      again["tracked"]["20"]          = tracked;
      again["tracked"]["20"]["saved"] = 0;
      auto exact                      = review::Assess(again, doc, {});
      Check(exact.size() == 1 && exact.contains(20) && exact.at(20).recoverable
                && review::Select(exact.at(20), Automatic, scope, *disk, live, live, checksum).has_value()
                       == (pick == Forever),
            "a known version owns its tile and only its own Always Keep can restore it");
      auto third           = item;
      third.id             = 20;
      third.possible_offer = 21;
      third.variant        = false;
      third.replacement    = true;
      third.prior_terms    = third.terms;
      Check(!review::Approved(disk->at(20), third, scope, checksum),
            "the new version's rule cannot follow a third matching ID");
      if (pick == Forever) {
        auto restored           = review::Select(exact.at(20), Forever, scope, *disk, live, live, checksum);
        exact.at(20).same_terms = true;
        auto group = review::PrepareRecovery(scope, *disk, live, exact, {{20, Restore}}, true, checksum, Forever);
        Check(restored && group && restored->history.at(20).automatic == disk->at(20).automatic
                  && group->history.at(20).automatic == disk->at(20).automatic,
              "repeating Always Keep individually or together cannot widen the version's rule");
      }
      again["tracked"]["20"]["removed"] = true;
      Check(review::Assess(again, doc, {}).empty(), "an excluded version cannot be offered from the original again");
    }
    auto reject = [&](auto edit) {
      auto updated = doc;
      edit(updated, updated["offers"]["20"]["details"]);
      auto revised = review::Assess(updated, {}, {});
      Check(!SameReplacement(item, revised) && (!revised.contains(10) || !revised.at(10).Individual()),
            "incomplete, ambiguous or changed alternate must not authorize the selection");
    };
    reject([](Json& d, Json&) { d["loaded"]["21"] = d["loaded"]["20"]; });
    reject([](Json& d, Json&) { d["offers"]["20"]["bulk_eligible"] = false; });
    reject([](Json& d, Json&) { d["offers"]["20"]["client"] = "B"; });
    reject([](Json& d, Json&) { d["tracked"]["10"]["confirmed"] = 0; });
    reject([](Json&, Json& t) { t["prices"][0]["quantity"] = 1; });
    reject([](Json&, Json& t) { t["prices"][0]["cost"][0]["amount64"] = 2600; });
    reject([](Json&, Json& t) { t["requires"] = nullptr; });
    reject([](Json&, Json& t) { t["conditions"] = Json::array({Json{{"type", "level"}}}); });
    reject([](Json&, Json& t) { t["rewards"]["dynamic"] = Json::array(); });
    reject([](Json&, Json& t) { t["rewards"]["showcase"][0]["quantity"] = 10; });
    auto revised                                             = rows;
    revised.at(10).terms["rewards"]["static"][0]["quantity"] = 500;
    Check(!SameReplacement(item, revised), "the reviewed amount must survive the last catalog check");
  }
  {
    auto flags = review::Indicators::From(possible, false);
    Check(flags.count == 1 && flags.offers.at(20).saved == 10 && !flags.offers.contains(10)
              && flags.offers.at(20).caption == "Rewards changed",
          "preview points to the actual new tile");
    auto  choices  = possible;
    auto& other    = choices[30];
    other.id       = 30;
    other.label    = {"Ore", "refining materials"};
    other.quantity = 2;
    other.missing = other.recoverable = true;
    Check(!review::OfferFor(choices, 10, 21) && !review::OfferFor(choices, 30, 20),
          "a recycled tile cannot open an unrelated decision");
    Check(review::OfferFor(choices, 10, 20) == &choices.at(10) && choices.size() == 2
              && review::VisibleRestores({&choices.at(10)}, 0, 1).empty(),
          "an offer decision never consumes, groups or hides a different missing choice");
    choices[40]       = choices[10];
    choices.at(40).id = 40;
    flags             = review::Indicators::From(choices, true);
    Check(flags.categories.at("augment") == 2 && flags.categories.at("refining materials") == 1
              && flags.offers.at(20).saved == 0 && flags.count == 3 && !review::OfferFor(choices, 0, 20)
              && !review::OfferFor(choices, 10, 20),
          "an ambiguous tile cannot choose on behalf of either saved entry");
  }
  {
    using enum review::Pick;
    auto checksum = [](std::string_view bytes) { return fmt::format("{:016x}", std::hash<std::string_view>{}(bytes)); };
    const Scope scope{"main", "A", std::string(Refinery)};
    auto        sample = match;
    for (auto key : {"10", "20"}) {
      auto& terms                  = sample["offers"][key]["details"];
      terms["requires"]            = Json::array();
      terms["rewards"]["showcase"] = Json::array();
      terms["rewards"]["static"] =
          Json::array({Json{{"id", "42"}, {"quantity", key == std::string("10") ? 10 : 14}, {"type", "resource"}}});
    }
    auto result = review::Assess(sample, {}, {});
    Check(result.contains(10) && result.at(10).replacement, "matched replacement preserves price and improves yields");
    auto          item = result.at(10);
    struct Lookup {
      bool  succeeded;
      void* value;
    };
    Check(review::CanSubstitute(item, [](auto id) { return Lookup{id == 10, nullptr}; })
              && !review::CanSubstitute(item, [](auto) { return Lookup{false, nullptr}; })
              && !review::CanSubstitute(item, [&](auto) { return Lookup{true, &item}; }),
          "substitution requires an explicit successful miss for the previous ID");
    History       h;
    const Choices live{{30, 3}}, saved{{10, 2}, {30, 3}, {40, 1}};
    Remember(h, saved);
    h.at(10).label   = item.label;
    h.at(10).present = true;
    auto pending =
        review::Pending(live, saved, [](auto id, auto q) { return (id == 10 && q == 2) || (id == 40 && q == 1); });
    Check(pending && *pending == Choices{{10, 2}, {40, 1}}
              && !review::Pending(live, saved, [](auto id, auto) { return id == 10; })
              && !review::Pending({{30, 4}}, saved, [](auto, auto) { return true; }),
          "every saved difference requires native pending evidence");
    {
      Choices active, prefs;
      for (int64_t id = 1; id <= 194; ++id) {
        prefs[id] = 2;
        if (id <= 188)
          active[id] = 2;
      }
      using enum review::Access;
      Choices unresolved;
      for (int id = 189; id <= 194; ++id)
        unresolved[id] = 2;
      Check(review::SelectionAccess(active, prefs, unresolved) == Individual
                && review::SelectionAccess(active, prefs, {}) == Blocked
                && review::SelectionAccess({}, prefs, prefs) == PendingOnly
                && review::SelectionAccess({}, prefs, {}) == Blocked
                && review::SelectionAccess(active, prefs, prefs) == Blocked,
            "View return needs every pending quantity and at least one active choice");
      unresolved[194] = 1;
      Check(review::SelectionAccess(active, prefs, unresolved) == Blocked, "pending quantity must still match");
      unresolved.erase(194);
      unresolved[195] = 2;
      Check(review::SelectionAccess(active, prefs, unresolved) == Blocked, "a different pending ID cannot stand in");
      unresolved.erase(195);
      unresolved[194] = 2;
      active[100] = 1;
      Check(review::SelectionAccess(active, prefs, unresolved) == Blocked, "a live edit blocks recovery after View");
    }
    {
      // Native Confirm dropped 20 explicitly. It can retain 40 in its
      // preferences or omit it while the store still reports it pending.
      using enum review::Access;
      const Choices before{{10, 2}, {20, 1}, {40, 3}}, edited{{10, 2}, {20, 1}};
      const Choices selected{{10, 2}}, persisted{{10, 2}, {40, 3}}, waiting{{40, 3}};
      History       history;
      Check(ConfirmEdits(history, {}, before, before, before, {}, scope.client), "seed native choices");
      for (auto& [_, row] : history)
        row.automatic = "always";
      for (const auto& prefs : {persisted, selected}) {
        auto rows = history;
        Check(review::ConfirmNative(rows, before, edited, selected, prefs, {20}, scope.client, waiting, Individual)
                  && rows.at(20).removed && rows.at(20).automatic.empty() && rows.at(10).automatic == "always"
                  && rows.at(40).automatic == "always" && rows.at(40).confirmed == 3 && !rows.at(40).present,
              "a verified pending pair preserves unrelated rules through native removal");
        Check(review::ConfirmNative(rows, selected, selected, selected, prefs, {}, scope.client, waiting, Individual)
                  && rows.at(20).removed && rows.at(40).automatic == "always",
              "a repeated Confirm can verify a previously omitted pending quantity from local history");
      }
      const Choices last{{10, 2}, {40, 3}};
      for (const auto& prefs : {waiting, Choices{}}) {
        auto rows           = history;
        rows.at(20).present = false;
        auto access         = review::SelectionAccess({}, prefs, waiting);
        Check(access == PendingOnly
                  && review::ConfirmNative(rows, last, selected, {}, prefs, {10}, scope.client, waiting, access),
              "the last explicit removal can be recorded with retained or omitted pending preferences");
        auto disk = DecodeHistory(scope, EncodeHistory(scope, rows, checksum), checksum);
        Check(disk && disk->at(10).removed && disk->at(10).automatic.empty() && disk->at(40).automatic == "always"
                  && !disk->at(40).present && disk->at(40).confirmed == 3 && disk->at(20) == rows.at(20)
                  && disk->at(20).automatic == "always",
              "the removed choice stays forgotten while pending and absent rules survive restart");
        Check(disk && review::ConfirmNative(*disk, prefs, {}, {}, prefs, {}, scope.client, waiting, access)
                  && disk->at(10).removed && disk->at(20).automatic == "always" && disk->at(40).automatic == "always",
              "repeating a clean Confirm with only known pending entries preserves every unrelated grant");
        rows = history;
        Check(!review::ConfirmNative(rows, last, selected, {}, prefs, {}, scope.client, waiting, access)
                  && !review::ConfirmNative(rows, before, selected, {}, prefs, {10}, scope.client, waiting, access)
                  && !review::ConfirmNative(rows, last, selected, {}, prefs, {10}, scope.client, waiting, Blocked),
              "empty evidence cannot excuse an unexplained loss, unreadable binding or missing removal");
      }
      auto reject = [&](const Choices& prefs, const Choices& pending, review::Access access, const Ids& removed) {
        auto rows = history;
        return !review::ConfirmNative(rows, before, edited, selected, prefs, removed, scope.client, pending, access);
      };
      Check(reject(persisted, {{40, 1}}, Individual, {20}) && reject(selected, {{40, 1}}, Individual, {20})
                && reject(selected, {{41, 3}}, Individual, {20}) && reject(persisted, waiting, Blocked, {20})
                && reject({{10, 2}, {41, 3}}, {{41, 3}}, Individual, {20}) && reject(edited, {{20, 1}}, Individual, {})
                && reject(persisted, waiting, Individual, {20, 40}) && reject(persisted, {}, Complete, {20}),
            "wrong, unrelated, unreadable or explicitly removed pending entries cannot validate a native save");
      history.at(40).ForgetChoice();
      Check(reject(persisted, waiting, Individual, {20}), "pending evidence cannot revive a removed selection");
    }
    {
      History       remembered;
      const Choices active{{10, 2}, {20, 1}}, pending{{10, 2}, {20, 1}, {40, 1}};
      const Ids     away{40, 50};
      Remember(remembered, pending);
      remembered[50].last = 1;
      for (auto& [id, row] : remembered) {
        row.confirmed        = row.last;
        row.confirmed_client = scope.client;
      }
      Check(MatchesActiveBackup(scope, remembered, active, pending, away, true)
                && MatchesActiveBackup(scope, remembered, active, active, away, false)
                && !MatchesBackup(scope, remembered, active, active)
                && review::SelectionAccess(active, active, {{40, 1}}) == review::Access::Individual
                && review::KnownPending({{40, 1}}, active, remembered, scope.client)
                && !review::KnownPending({{40, 2}}, active, remembered, scope.client)
                && !review::KnownPending({{60, 1}}, active, remembered, scope.client)
                && !review::KnownPending({{40, 1}}, active, remembered, "other"),
            "Confirm can omit an old pending ID. Only its remembered quantity permits an individual edit");
      Check(!MatchesActiveBackup(scope, remembered, active, pending, away, false)
                && !MatchesActiveBackup(scope, remembered, active, pending, {40, 60}, true)
                && !MatchesActiveBackup(scope, remembered, active, pending, {40}, true)
                && !MatchesActiveBackup(scope, remembered, active, {{10, 2}, {20, 1}, {40, 2}}, away, true)
                && !MatchesActiveBackup(scope, remembered, active, {{10, 2}, {30, 1}, {40, 1}}, away, true),
            "every inactive ID and quantity must be accounted for");
      {
        remembered[40].label = {"Saved choice", "refining materials"};
        remembered[50].label = {"Another choice", "refining ship parts"};
        auto before          = remembered;
        auto rows            = review::PendingItems(remembered, {40, 50, 60}, scope.client);
        Check(rows.size() == 2 && rows.contains(40) && rows.contains(50) && rows.at(40).label == remembered.at(40).label
                  && rows.at(50).quantity == 1 && review::PendingItems(remembered, away, "other").empty(),
              "unlisted choices show their saved name and quantity for the matching client");
        const auto& row = rows.at(40);
        Check(row.pending_check && !row.unavailable && !row.LocalOnly() && !review::Indicators::From(rows, true).count
                  && !review::OfferFor(rows, 40, 40) && !review::CanRespond(row, true) && !review::VerifiedMissing(row)
                  && !review::ForgetUnavailable(remembered, scope, row, active)
                  && !review::Select(row, Forever, scope, remembered, active, pending, checksum)
                  && remembered == before,
              "pending rows cannot claim absence, mark a card or authorize edits");
        review::Items mixed{{40, review::Item{40, remembered.at(40).label, 1}}}, deferred;
        auto&         swap  = mixed.at(40);
        swap.replacement    = true;
        swap.possible_offer = 60;
        swap.warning        = "Price changed";
        review::PrepareRows(mixed, true, std::move(rows));
        review::DeferUnavailable(mixed, deferred, {{40, 1}, {50, 2}});
        Check(mixed.size() == 2 && deferred.empty() && review::OfferFor(mixed, 40, 60) == &swap
                  && review::Indicators::From(mixed, true).count == 1,
              "a replacement takes priority over its pending row and the other saved choice remains visible");
        review::DeferUnavailable(mixed, deferred, {{40, 1}, {50, 1}});
        Check(mixed.size() == 1 && mixed.contains(40) && deferred.contains(50) && deferred.at(50).pending_check,
              "only the exact parked quantity stays hidden while the store resolves pending IDs");
        swap.warning.clear();
        review::PrepareRows(mixed, false, review::PendingItems(remembered, {40}, scope.client));
        Check(mixed.size() == 1 && mixed.at(40).pending_check && !review::OfferFor(mixed, 40, 60),
              "an ineligible card cannot suppress the matching pending row on the toolbar");
      }
      remembered[20].review_required = true;
      Check(!MatchesActiveBackup(scope, remembered, active, active, away, false), "an unresolved edit locks backup");
    }
    {
      auto doc       = sample;
      doc["store"]   = scope.key;
      doc["settled"] = true;
      auto& old      = doc["offers"]["10"];
      auto& next     = doc["offers"]["20"];
      auto& tracked  = doc["tracked"]["10"];
      old.erase("possible_id");
      old["name"] = tracked["name"] = "[Mark III] G6 Borg Type 03 Exchange";
      next["name"]                  = "[Mark III] Borg Type 03 Exchange";
      old["category"] = next["category"] = tracked["category"] = "refining continuum resources";
      tracked["confirmed"]                                     = 2;
      tracked["saved"]                                         = 0;
      old["bulk_eligible"]                                     = true;
      next["details"]["prices"][0]["cost"][0]["amount64"]      = 3000;
      doc["loaded"]["20"]                                      = next;
      auto choices                                             = review::Assess(doc, {}, {});
      Check(choices.contains(10) && choices.at(10).renamed_exchange && choices.at(10).upgrade,
            "a unique Mark exchange dropping only the grade can show a price increase");
      Check(review::OnlyUnlistedReplacements(choices, {10, 40}) && !review::OnlyUnlistedReplacements(choices, {40}),
            "a pending replacement leaves the verified active list available for export");
      auto  change         = choices.at(10);
      auto  history        = h;
      auto& rec            = history.at(10);
      rec.label            = change.label;
      rec.confirmed        = 2;
      rec.confirmed_client = scope.client;
      rec.automatic        = "always";
      auto plan            = review::Select(change, Forever, scope, history, live, live, checksum);
      Check(plan && plan->history.at(20).label == change.Target()
                && change.Target().name == next.at("name").get<std::string>()
                && plan->history.at(20).automatic == "always" && plan->history.at(10).removed
                && !review::Select(change, Automatic, scope, history, live, live, checksum)
                && review::VisibleRestores({&change}, 0, 1).empty(),
            "a renamed exchange requires individual approval and records its new title");
      change.renamed_exchange->name = "[Mark IV] Borg Type 03 Exchange";
      Check(!review::Select(change, Forever, scope, history, live, live, checksum),
            "recheck the exchange title at click");
      auto reject = [&](auto alter) {
        auto copy = doc;
        alter(copy);
        Check(!review::Assess(copy, {}, {}).contains(10), "ambiguous or different exchange is not a replacement");
      };
      reject([](Json& d) { d["loaded"]["21"] = d["loaded"]["20"]; });
      reject([](Json& d) {
        d["tracked"]["11"] = d["tracked"]["10"];
        d["offers"]["11"]  = d["offers"]["10"];
      });
      reject([](Json& d) { d["offers"]["20"]["details"]["rewards"]["static"][0]["quantity"] = 8; });
      reject([](Json& d) { d["offers"]["20"]["details"]["prices"][0]["cost"][0]["id"] = "300"; });
      reject(
          [](Json& d) { d["loaded"]["20"]["name"] = d["offers"]["20"]["name"] = "[Mark III] Borg Type 04 Exchange"; });
      reject([](Json& d) { d["store"] = std::string(Factions); });
      reject([](Json& d) { d["offers"]["20"]["bulk_eligible"] = false; });
      reject([](Json& d) { d["offers"]["20"]["selected"] = 2; });

      old["name"] = tracked["name"] = next["name"] = "Officers Acquisition";
      next["saved"] = next["selected"] = 2;
      next["details"]                  = old["details"];
      doc["loaded"]["20"]              = next;
      doc["matches"] = Json::array({Json{{"missing", 10}, {"confirmed", 2}, {"candidates", Json::array({20, 21})}}});
      doc["loaded"]["21"] = next;
      Check(review::ExplainAway(doc).empty(), "never guess between listings on the same tab");
      doc["loaded"]["21"]["category"] = "different tab";
      Check(review::ExplainAway(doc).at(10) == "Similar offer already selected ×2",
            "a matching listing alone does not prove that the selected offer replaced this one");
      next["selected"] = next["saved"] = 0;
      next["bulk_eligible"]            = false;
      next["details"]["prices"]        = Json::array();
      doc["loaded"]["20"]              = next;
      Check(review::ExplainAway(doc).at(10).contains("Check the item limit") && review::Assess(doc, {}, {}).empty(),
            "an unpriced non-bulk listing is a hint, never a restore or a claim that inventory is full");
      doc["settled"] = false;
      Check(review::ExplainAway(doc).empty(), "do not infer availability from a partial list");
    }
    {
      const Scope factions{"main", "A", std::string(Factions)};
      auto        doc      = sample;
      doc["store"]         = factions.key;
      auto& old            = doc["offers"]["10"];
      auto& next           = doc["offers"]["20"];
      auto& tracked        = doc["tracked"]["10"];
      tracked["confirmed"] = 2;
      tracked["saved"]     = 0;
      tracked["name"] = old["name"] = next["name"] = "Reliant Mega Claim";
      tracked["category"] = old["category"] = next["category"] = "factions #2113010081";
      for (auto* row : {&old, &next}) {
        const bool current = row == &next;
        auto&      terms    = (*row)["details"];
        terms["conditions"] = Json::array({Json{{"type", "before_timer"}, {"met", current}}});
        terms["requires"]   = Json::array({Json{{"id", "2113010081"}, {"type", "faction_standing"}, {"amount64", 0}}});
        auto cost          = [](int value) {
          return Json::array(
              {Json{{"id", "2175506874"}, {"type", "resource"}, {"amount", value}, {"amount64", value}}});
        };
        terms["prices"] = Json::array({Json{{"quantity", 1}, {"cost", cost(current ? 20000 : 12000)}},
                                       Json{{"quantity", 2}, {"cost", cost(current ? 72000 : 44000)}}});
        auto& rewards   = terms["rewards"]["static"];
        rewards.clear();
        for (int i = 1; i <= 12; ++i)
          rewards.push_back(
              Json{{"type", "resource"}, {"id", std::to_string(i)}, {"quantity", current && i <= 5 ? 20 : 10}});
      }
      doc["loaded"]["20"] = next;
      auto        choices = review::Assess(doc, {}, {});
      const auto& change  = choices.at(10);
      Check(change.Individual() && change.replacement && !change.level && change.upgrade
                && review::UpgradeSummary(*change.upgrade) == "Cost 44,000 → 72,000 (+63.6%) · 5 rewards improved"
                && change.delta.cost.icon == 2175506874LL && review::TileCaption(change) == "Price increased"
                && review::VisibleRestores({&change}, 0, 1).empty(),
            "a confirmed same-name upgrade shows the price at x2 and stays out of batch restore");
      History history      = h;
      auto&   rec          = history.at(10);
      rec.label            = change.label;
      rec.confirmed        = 2;
      rec.confirmed_client = factions.client;
      rec.present          = false;
      auto once            = review::Select(change, Once, factions, history, live, live, checksum);
      auto keep            = review::Select(change, Forever, factions, history, live, saved, checksum);
      auto price           = review::Select(change, review::Pick::Price, factions, history, live, live, checksum);
      auto leave           = review::Select(change, Leave, factions, history, live, saved, checksum);
      Check(once && keep && price && leave && once->history.at(20).automatic.empty()
                && keep->saved == Choices{{20, 2}, {30, 3}, {40, 1}} && keep->history.at(10).removed
                && keep->history.at(20).automatic == "always"
                && price->history.at(20).automatic == review::PriceApproval(change.terms, 2, checksum)
                && leave->saved == Choices{{30, 3}, {40, 1}} && !leave->history.contains(20),
            "keep, price, once and remove respect the exact offer pair and preserve pending choices");
      {
        auto previous                    = history;
        previous.at(30).confirmed        = 3;
        previous.at(30).confirmed_client = factions.client;
        const auto verified              = review::Select(change, Forever, factions, previous, live, live, checksum);
        Check(verified && MatchesBackup(factions, verified->history, verified->live, verified->saved)
                  && review::SelectionAccess(verified->live, verified->saved, {}) == review::Access::Complete,
              "a verified Always Keep replacement is immediately ready for backup and the next decision");
        const Choices replaced{{10, 2}, {30, 3}}, different{{20, 1}, {30, 3}};
        const Scope   otherClient{"main", "B", std::string(Factions)};
        Check(verified && !MatchesBackup(factions, verified->history, replaced, replaced)
                  && !MatchesBackup(factions, verified->history, different, different)
                  && !MatchesBackup(factions, verified->history, verified->live, different)
                  && !MatchesBackup(otherClient, verified->history, verified->live, verified->saved)
                  && !MatchesBackup(factions, {}, verified->live, verified->saved)
                  && !MatchesBackup(factions, {}, {}, {}),
              "same counts, stale preferences, another client or missing history cannot unlock a backup");
        Check(keep && !MatchesBackup(factions, keep->history, keep->live, keep->saved),
              "a preserved pending choice still blocks the post-save backup");
      }
      for (auto rule : {review::PriceApproval(change.prior_terms, 2, checksum),
                        review::Approval(change.prior_terms, 2, checksum), std::string{}}) {
        rec.automatic = rule;
        Check(!review::Select(change, Automatic, factions, history, live, live, checksum),
              "a higher price requires an explicit choice unless Always Keep was saved");
      }
      rec.automatic = "always";
      {
        auto substitute = review::Select(change, Once, factions, history, live, saved, checksum);
        auto disk = substitute
                        ? DecodeHistory(factions, EncodeHistory(factions, substitute->history, checksum), checksum)
                        : std::nullopt;
        Check(substitute && disk && substitute->saved == Choices{{20, 2}, {30, 3}, {40, 1}}
                  && review::SavedAway(disk->at(10), factions.client) && disk->at(10).confirmed == 2
                  && disk->at(10).automatic == "always" && disk->at(20).automatic.empty()
                  && !review::GuardApprovals(history, {10}, Once, true),
              "a one-time substitute preserves the original rule, quantity and unrelated pending choice");
        if (disk && substitute && keep) {
          const Choices adjusted{{20, 1}, {30, 3}}, prefs{{20, 1}, {30, 3}, {40, 1}};
          Check(review::ConfirmNative(*disk, substitute->saved, substitute->live, adjusted, prefs, {}, factions.client,
                                      {{40, 1}}, review::Access::Individual),
                "the player can independently change the substitute while another offer is pending");
          review::Item returned{10, change.label, 2};
          returned.missing = returned.recoverable = true;
          returned.terms                          = change.prior_terms;
          returned.confirmed_client               = factions.client;
          auto both = review::Select(returned, Automatic, factions, *disk, adjusted, adjusted, checksum);
          Check(both && both->live == Choices{{10, 2}, {20, 1}, {30, 3}} && both->history.at(20).automatic.empty(),
                "the original can return alongside a variant with its own quantity");
          const Choices originalOnly{{10, 2}, {30, 3}};
          Check(both
                    && review::ConfirmNative(both->history, both->saved, both->live, originalOnly, originalOnly, {20},
                                             factions.client, {}, review::Access::Complete)
                    && both->history.at(20).removed && both->history.at(10).automatic == "always",
                "deselecting the alternate does not retire the original");
          auto removed = DecodeHistory(factions, EncodeHistory(factions, keep->history, checksum), checksum);
          Check(removed && !review::Select(returned, Automatic, factions, *removed, adjusted, adjusted, checksum)
                    && !review::Select(returned, Once, factions, *removed, adjusted, adjusted, checksum),
                "a prior permanent transfer stays retired after restart");
        }
      }
      for (auto conditions : {Json(nullptr), Json::array(), Json::array({Json{{"type", ""}}}),
                              Json::array({Json{{"type", "new_gate"}}})}) {
        auto uncertain                = change;
        uncertain.terms["conditions"] = conditions;
        Check(!review::Select(uncertain, Automatic, factions, history, live, live, checksum)
                  && review::Select(uncertain, Once, factions, history, live, live, checksum),
              "unknown or changed shop conditions require review even for a higher-priced Always Keep upgrade");
      }
      {
        auto unknown = change;
        unknown.prior_terms.erase("conditions");
        Check(!review::Select(unknown, Automatic, factions, history, live, live, checksum)
                  && review::Select(unknown, Forever, factions, history, live, live, checksum),
              "older observations without shop condition types still allow explicit decisions");
      }
      auto stale                                      = change;
      stale.terms["prices"][1]["cost"][0]["amount64"] = 73000;
      Check(review::Select(change, Automatic, factions, history, live, live, checksum)
                && !review::Select(stale, Automatic, factions, history, live, live, checksum)
                && !review::Select(change, Automatic, factions, history, {{20, 1}}, live, checksum),
            "Always Keep follows a verified upgrade and refuses changed evidence or an already selected offer");
      auto reject = [&](auto alter) {
        auto copy = doc;
        alter(copy, copy["offers"]["20"]["details"]);
        const auto result = review::Assess(copy, {}, {});
        Check(!result.contains(10) || !result.at(10).Individual(), "unverified same-name offer stays manual");
      };
      reject([](Json& d, Json&) { d["loaded"]["21"] = d["loaded"]["20"]; });
      reject([](Json& d, Json&) { d["tracked"]["10"]["confirmed"] = 0; });
      reject([](Json& d, Json&) { d["offers"]["20"]["client"] = "B"; });
      reject([](Json& d, Json&) { d["offers"]["10"].erase("possible_id"); });
      reject([](Json& d, Json&) { d["loaded"]["20"]["bulk_eligible"] = false; });
      reject([](Json&, Json& t) { t["prices"][1]["cost"][0]["id"] = "99"; });
      reject([](Json&, Json& t) { t["prices"][1]["cost"].push_back(t["prices"][0]["cost"][0]); });
      reject([](Json&, Json& t) { t["requires"][0]["amount64"] = 1; });
      reject([](Json&, Json& t) { t["rewards"]["static"][11]["quantity"] = 9; });
      reject([](Json&, Json& t) { t["rewards"]["static"][0]["id"] = "999"; });
      reject([&](Json&, Json& t) { t["rewards"] = old["details"]["rewards"]; });
    }
    {
      auto  doc            = sample;
      auto& tracked        = doc["tracked"]["10"];
      tracked["confirmed"] = 2;
      tracked["saved"]     = 0;
      auto& old            = doc["offers"]["10"];
      auto& next           = doc["offers"]["20"];
      old.erase("possible_id");
      old["name"] = tracked["name"] = "Scrap Trade - Tier 8";
      old["category"] = tracked["category"] = "refining nx01 resources";
      next["name"]                          = "Scrap Trade - Tier 9";
      next["category"]                      = "refining nx01 resources #123";
      for (auto* row : {&old, &next}) {
        auto& terms                 = (*row)["details"];
        terms["conditions"]         = Json::array();
        terms["requires"]           = Json::array({Json{{"type", "faction_standing"}, {"id", "123"}}});
        terms["rewards"]["dynamic"] = Json::array();
      }
      next["details"]["prices"][0]["cost"][0]["amount64"] = 3000;
      doc["loaded"]["20"]                                 = next;
      auto choices                                        = review::Assess(doc, {}, {});
      Check(choices.size() == 1 && choices.contains(10) && choices.at(10).level.has_value(),
            "unique verified adjacent tier");
      auto change = choices.at(10);
      auto marks  = review::Indicators::From(choices, true);
      Check(marks.count == 1 && marks.categories.at("refining nx01 resources") == 1 && marks.offers.at(20).saved == 10
                && marks.offers.at(20).caption == "Tier changed" && change.level->previous == 2400
                && change.level->current == 3000 && change.level->returns.contains("+12.0%")
                && review::VisibleRestores({&change}, 0, 1).empty(),
            "tier cost and efficiency at remembered quantity, no blanket restore");
      History history      = h;
      auto&   rec          = history.at(10);
      rec.label            = change.label;
      rec.confirmed        = 2;
      rec.confirmed_client = scope.client;
      rec.automatic        = review::Approval(change.terms, 2, checksum);
      auto plan            = review::Select(change, Once, scope, history, live, live, checksum);
      auto repeat          = review::Select(change, Always, scope, history, live, live, checksum);
      auto skip            = review::Select(change, Leave, scope, history, live, live, checksum);
      Check(plan && repeat && skip && plan->saved == Choices{{20, 2}, {30, 3}}
                && review::SavedAway(plan->history.at(10), scope.client)
                && plan->history.at(10).automatic == rec.automatic && plan->history.at(20).label == change.Target()
                && plan->history.at(20).automatic.empty() && repeat->history.at(20).automatic == rec.automatic
                && skip->saved == live && skip->history.at(10).removed
                && !review::Approved(rec, change, scope, checksum)
                && !review::Select(change, Automatic, scope, history, live, live, checksum),
            "legacy approval cannot silently change tiers");
      {
        auto prior             = history;
        prior.at(10).automatic = review::PriceApproval(change.prior_terms, 2, checksum);
        Check(!review::Select(change, Automatic, scope, prior, live, live, checksum),
              "price-bound approval stops at a higher tier price");
        prior.at(10).automatic = "always";
        auto guard             = review::GuardApprovals(prior, {10}, Automatic, change.replacement);
        auto stored = guard ? DecodeHistory(scope, EncodeHistory(scope, *guard, checksum), checksum) : std::nullopt;
        Check(stored && stored->at(10).automatic.empty() && stored->at(10).review_required
                  && !review::Approved(stored->at(10), change, scope, checksum),
              "a restart during an automatic transfer cannot reuse the old approval");
        auto follow            = review::Select(change, Automatic, scope, prior, live, live, checksum);
        Check(follow && follow->history.at(20).automatic == "always" && follow->history.at(10).removed,
              "always follows a verified adjacent tier and retires the old offer");
        prior.at(10).automatic = review::PriceApproval(change.terms, 2, checksum);
        auto same              = review::Select(change, Automatic, scope, prior, live, live, checksum);
        Check(same && same->history.at(20).automatic == prior.at(10).automatic,
              "a new tier at the approved price keeps its rule");
      }
      Check(
          !review::PrepareRecovery(scope, history, live, choices, {{10, Restore}}, false, checksum, review::Pick::Once),
          "pending history cannot join a batch");
      rec.present = false;
      auto selected =
          review::PrepareRecovery(scope, history, live, choices, {{10, Restore}}, false, checksum, review::Pick::Once);
      Check(selected && plan && selected->expected == plan->saved && selected->history == plan->history
                && !review::PrepareRecovery(scope, history, live, choices, {{10, Restore}}, true, checksum,
                                            review::Pick::Price),
            "grouped tier replacement requires explicit selection and matches accepting just that offer");
      {
        auto  research    = doc;
        auto& remembered  = research["tracked"]["10"];
        auto& prior       = research["offers"]["10"];
        auto& replacement = research["offers"]["20"];
        prior["name"] = remembered["name"] = "Outbreak Federation Refinery - [Research 1/5]";
        replacement["name"]                = "Outbreak Federation Refinery - [Research 2/5]";
        prior["category"] = replacement["category"] = remembered["category"] = "refining season 1";
        prior["details"]["requires"] = replacement["details"]["requires"] = Json::array();
        remembered["saved"]                                               = 2;
        research["loaded"]["20"]                                          = replacement;
        auto found                                                        = review::Assess(research, {}, {});
        auto flags                                                        = review::Indicators::From(found, true);
        Check(found.size() == 1 && flags.offers.at(20).caption == "Research changed"
                  && CategoryTitle(flags.offers.at(20).category) == "Outbreak",
              "research review marks the replacement in its store tab");
        auto upgrade = found.at(10);
        Check(upgrade.level && upgrade.level->from == 1 && upgrade.level->to == 2 && upgrade.level->research_max == 5
                  && upgrade.level->returns.contains("+12.0%") && review::VisibleRestores({&upgrade}, 0, 1).empty(),
              "research changes compare the confirmed quantity and require individual review");
        auto past             = history;
        past.at(10).label     = upgrade.label;
        past.at(10).automatic = review::Approval(upgrade.terms, 2, checksum);
        auto choose           = [&](review::Pick pick) {
          return review::Select(upgrade, pick, scope, past, live, saved, checksum);
        };
        auto use = choose(Always), leave = choose(Leave);
        Check(!choose(Automatic) && use && use->saved == Choices{{20, 2}, {30, 3}, {40, 1}}
                  && use->history.at(20).label == upgrade.Target() && use->history.at(10).removed && leave
                  && leave->saved == Choices{{30, 3}, {40, 1}},
              "previous approval cannot silently select a new research level or change other pending choices");
        past.at(10).automatic = review::PriceApproval(upgrade.terms, 2, checksum);
        Check(choose(Automatic).has_value(), "research follows the approved price");
        past.at(10).automatic = "always";
        Check(choose(Automatic).has_value(), "always keep follows research");
        upgrade.level->research_max = 6;
        Check(!choose(Automatic), "even always keep requires a verified research match");
        Check(!choose(Once), "recheck the research scale before selecting");
        auto match = [&](const char* before, const char* after) {
          auto copy                     = research;
          copy["tracked"]["10"]["name"] = copy["offers"]["10"]["name"] = std::string("Offer - ") + before;
          copy["loaded"]["20"]["name"] = copy["offers"]["20"]["name"] = std::string("Offer - ") + after;
          return review::Assess(copy, {}, {}).contains(10);
        };
        Check(match("[Research 0/3]", "[Research 1/3]") && match("[Research 4/5]", "[Research 5/5]")
                  && !match("[Research 1/3]", "[Research 2/5]") && !match("[Research 1/5]", "[Research 3/5]")
                  && !match("[Research 1/5]", "Tier 2") && !match("Tier 1", "[Research 2/5]")
                  && !match("[Research 5/5]", "[Research 6/5]") && !match("[Research 01/5]", "[Research 2/5]")
                  && !match("[Research 1/5]", "[Research 2/5] bonus") && !match("[Research 1/5]", "[Research 2/5/5]"),
              "only adjacent research levels on the same scale including level zero");
        research["loaded"]["30"] = replacement;
        Check(review::Assess(research, {}, {}).empty(), "ambiguous research replacements stay unselected");
      }
      // NX-01 reports the same offer with and without the faction ID while loading.
      auto restart = DecodeHistory(scope, EncodeHistory(scope, repeat->history, checksum), checksum);
      Check(restart.has_value(), "load the approved tier from disk");
      review::Item missing{20, change.Target(), 2, true, true};
      missing.terms          = change.terms;
      missing.label.category = change.label.category;
      {
        const Choices pending{{30, 3}, {40, 1}};
        auto          manual   = plan->history;
        auto          offer    = missing;
        offer.confirmed_client = scope.client;
        auto preview           = [&](const review::Item& row, const History& disk) {
          review::Items items{{20, row}};
          review::PendingChoices(items, scope, disk, live, pending);
          return items.at(20);
        };
        for (int direction = 0; direction < 2; ++direction) {
          Check(preview(offer, manual).Individual(), "verified suffix remains actionable while loading");
          auto once   = review::Select(offer, Once, scope, manual, live, pending, checksum);
          auto always = review::Select(offer, Always, scope, manual, live, pending, checksum);
          auto leave  = review::Select(offer, Leave, scope, manual, live, pending, checksum);
          Check(once && always && leave && once->saved == Choices{{20, 2}, {30, 3}, {40, 1}}
                    && once->history.at(20).automatic.empty() && always->saved == once->saved
                    && always->history.at(20).automatic == rec.automatic && leave->saved == pending
                    && leave->history.at(20).removed
                    && !review::Select(offer, Automatic, scope, manual, live, pending, checksum),
                "manual decisions allow the verified NX-01 suffix in either direction with pending choices");
          std::swap(offer.label, manual.at(20).label);
        }
        offer.terms["requires"][0]["id"] = "456";
        Check(!review::Select(offer, Once, scope, manual, live, pending, checksum)
                  && !review::Select(offer, Always, scope, manual, live, pending, checksum)
                  && !review::Select(offer, Leave, scope, manual, live, pending, checksum),
              "a conflicting standing rule cannot authorize a manual label change");
        Check(!preview(offer, manual).Individual() && !preview(offer, manual).guidance.empty(),
              "a conflicting standing rule shows guidance instead of unusable buttons");
        Check(!preview(missing, {}).Individual() && !preview(missing, {}).guidance.empty(),
              "backup-only rows direct players to Confirm until history is available");
        manual.at(20).label = {};
        auto unresolved     = preview(missing, manual);
        Check(!unresolved.Individual() && !unresolved.guidance.empty()
                  && !review::Select(missing, Once, scope, manual, live, pending, checksum),
              "an unloaded label on disk cannot offer a decision that will be rejected");
      }
      for (bool full : {false, true}) {
        auto              before = restart->at(20);
        const std::string bare = "refining nx01 resources", suffix = bare + " #123";
        before.label = {"Scrap Trade - Tier 9", full ? suffix : bare};
        auto after   = missing;
        after.label  = {"Scrap Trade - Tier 10", full ? bare : suffix};
        for (auto rule : {std::string("always"), review::PriceApproval(after.terms, after.quantity, checksum)}) {
          before.automatic = rule;
          auto updated     = before;
          review::ObserveLabel(updated, after.label, after.terms, scope, checksum);
          Check(updated.automatic == rule && review::Approved(before, after, scope, checksum),
                "advancing a level and loading or dropping the verified faction suffix preserves Keep");
          auto bad                 = after.terms;
          bad["requires"][0]["id"] = "456";
          Check(!review::SameKeptLabel(before, after.label, bad, scope), "conflicting faction cannot inherit Keep");
        }
      }
      auto observed          = *restart;
      review::ObserveLabel(observed.at(20), missing.label, missing.terms, scope, checksum);
      Check(observed.at(20).automatic == rec.automatic && observed.at(20).label == missing.label,
            "reopening NX-01 with no faction suffix keeps Always Select");
      Check(review::Select(missing, Automatic, scope, *restart, live, live, checksum).has_value(),
            "the first capture can recover a dropped offer even before the drawer opens");
      auto again    = DecodeHistory(scope, EncodeHistory(scope, observed, checksum), checksum);
      missing.label = change.Target();
      Check(again && review::Select(missing, Automatic, scope, *again, live, live, checksum),
            "returning faction suffix after restart still permits the approved quantity");
      review::ObserveLabel(observed.at(20), missing.label, missing.terms, scope, checksum);
      Check(observed == *restart, "visiting NX-01 restores the full label without changing permissions");
      auto reject = [&](const auto& alter, const Scope& context) {
        auto different = missing;
        alter(different);
        auto copy = again->at(20);
        review::ObserveLabel(copy, different.label, different.terms, context, checksum);
        return copy.automatic.empty() && !review::Select(different, Automatic, context, *again, live, live, checksum);
      };
      Check(reject([](auto& i) { i.label.name = "Scrap Trade - Tier 10"; }, scope)
                && reject([](auto& i) { i.label.category = "refining materials #123"; }, scope)
                && reject([](auto& i) { i.label.category = "refining nx01 resources #456"; }, scope)
                && reject([](auto& i) { i.terms["requires"] = Json::array(); }, scope)
                && reject([](auto& i) { i.terms["requires"][0]["id"] = "456"; }, scope)
                && reject([](auto& i) { i.terms["prices"][0]["cost"][0]["amount64"] = 3001; }, scope)
                && reject([](auto& i) { i.terms["rewards"]["static"][0]["quantity"] = 9; }, scope)
                && reject([](auto&) {}, {"main", "A", std::string(Factions)})
                && reject([](auto&) {}, {"main", "B", std::string(Refinery)}),
            "only matching Refinery terms authorize an optional faction suffix");
      auto duplicate = missing.terms.at("requires");
      duplicate.push_back(Json{{"type", "faction_standing"}, {"id", "456"}});
      Check(!review::RefinerySuffix(change.label.category, missing.label.category, duplicate),
            "ambiguous faction evidence cannot authorize a label change");
      auto onceOnly = plan->history.at(20);
      review::ObserveLabel(onceOnly, {missing.label.name, change.label.category}, change.terms, scope, checksum);
      Check(onceOnly.automatic.empty(), "an observation cannot promote a one-time choice to Always Select");
      rec.confirmed_client = "B";
      Check(!review::Select(change, Always, scope, history, live, live, checksum),
            "cannot carry a tier approval across clients");
      rec.confirmed_client                             = scope.client;
      change.terms["prices"][0]["cost"][0]["amount64"] = 3001;
      Check(!review::Select(change, Once, scope, history, live, live, checksum), "reject a stale quote");
      auto refused = [&](auto edit) {
        auto copy = doc;
        edit(copy);
        return review::Assess(copy, {}, {}).empty();
      };
      Check(refused([](Json& d) { d["tracked"]["10"]["removed"] = true; })
                && refused([](Json& d) { d["offers"]["20"]["client"] = "B"; })
                && refused([](Json& d) { d["offers"]["20"]["details"]["requires"][0]["id"] = "456"; })
                && refused([](Json& d) { d["loaded"]["30"] = d["loaded"]["20"]; })
                && refused([](Json& d) { d["offers"]["20"]["details"]["rewards"]["static"][0]["id"] = "24"; })
                && refused([](Json& d) { d["offers"]["20"]["details"]["prices"][0]["cost"][0]["id"] = "33"; })
                && refused([](Json& d) { d["offers"]["20"]["name"] = "Scrap Trade - Tier 10"; })
                && refused([](Json& d) { d["offers"]["20"]["selected"] = 2; }),
            "no guessing when identity, availability or terms conflict");
      tracked["live"] = tracked["saved"] = 1;
      doc["loaded"]["10"]                = old;
      review::Items issues;
      review::AddSelectionDifferences(issues, doc);
      Check(issues.size() == 1 && !issues.at(10).Individual() && !issues.at(10).guidance.empty(),
            "quantity change is advisory");
      issues.clear();
      tracked["removed"] = true;
      review::AddSelectionDifferences(issues, doc);
      Check(issues.size() == 1 && !issues.at(10).Individual() && issues.at(10).warning.contains("Back on"),
            "re-added choice is advisory");
    }
    auto once   = review::Select(item, Once, scope, h, live, saved, checksum);
    auto always = review::Select(item, Always, scope, h, live, saved, checksum);
    auto leave  = review::Select(item, Leave, scope, h, live, saved, checksum);
    Check(once && always && leave && once->live == Choices{{20, 2}, {30, 3}}
              && once->saved == Choices{{20, 2}, {30, 3}, {40, 1}} && !once->history.at(10).removed
              && !once->history.at(10).confirmed && once->history.at(20).automatic.empty()
              && leave->history.at(10).removed && leave->live == live && leave->saved == Choices{{30, 3}, {40, 1}}
              && !leave->history.contains(20),
          "restore and leave affect only the selected pair and preserve other unresolved choices");
    // The store serializer still reports 30:3 while the volatile edit adds 20:2.
    const Choices additions{{20, 2}, {40, 1}};
    Check(review::Supplement(live, saved, *once, 10, 20, 2, true) == additions
              && review::Supplement(live, saved, *always, 10, 20, 2, true) == additions
              && review::Supplement(live, saved, *leave, 10, 20, 2, false) == Choices{{40, 1}},
          "a committed-only serializer needs the staged offer and every unrelated pending entry");
    Check(!review::Supplement(once->live, saved, *once, 10, 20, 2, true)
              && !review::Supplement(live, saved, *once, 10, 20, 1, true)
              && !review::Supplement(live, saved, *once, 10, 25, 2, true)
              && !review::Supplement(live, saved, *once, 40, 20, 2, true)
              && !review::Supplement(live, {{10, 2}, {30, 3}}, *once, 10, 20, 2, true)
              && !review::Supplement({{30, 4}}, saved, *once, 10, 20, 2, true),
          "no duplicates, unexpected store edits, quantity substitutions or missing pending choices");
    Check(!review::Select(item, Automatic, scope, h, live, saved, checksum)
              && !review::Select(item, Once, scope, leave->history, live, saved, checksum),
          "a replacement requires permission and respects a deliberate removal");
    auto encoded  = EncodeHistory(scope, always->history, checksum);
    auto recalled = DecodeHistory(scope, encoded, checksum);
    Check(recalled == always->history && !DecodeHistory({"other", "A", std::string(Refinery)}, encoded, checksum)
              && !DecodeHistory({"main", "A", std::string(Factions)}, encoded, checksum),
          "always restore stays in the account and store");
    auto lost    = item;
    lost.id      = 20;
    lost.missing = lost.recoverable = true;
    lost.possible_offer             = 0;
    lost.replacement                = false;
    auto& record                    = recalled->at(20);
    for (auto pick : {review::Pick::Price, review::Pick::Forever}) {
      auto first = review::Select(lost, pick, scope, *recalled, live, leave->saved, checksum);
      Check(first.has_value(), "both keep buttons save an explicit rule");
      if (!first)
        continue;
      auto disk = DecodeHistory(scope, EncodeHistory(scope, first->history, checksum), checksum);
      Check(disk && *disk == first->history, "keep preference round-trips");
      if (!disk)
        continue;
      auto again                                      = lost;
      again.terms["rewards"]["static"][0]["quantity"] = 99;
      auto repeat = review::Select(again, Automatic, scope, *disk, live, leave->saved, checksum);
      Check(repeat && repeat->history.at(20).automatic == disk->at(20).automatic
                && review::Select(again, Automatic, scope, repeat->history, live, leave->saved, checksum),
            "reward changes and repeated losses preserve the approved price");
      auto active    = again;
      active.missing = active.recoverable = false;
      active.selected                     = true;
      Check(review::CoversSelected(disk->at(20), active, scope, checksum),
            "an approved reward change on a selected offer needs no second decision");
      auto& cost = again.terms["prices"][0]["cost"][0];
      cost["id"] = "different";
      Check(review::Approved(disk->at(20), again, scope, checksum) == (pick == review::Pick::Forever),
            "a currency change is a price change");
      again                                           = lost;
      again.terms["prices"][0]["cost"][0]["amount64"] = 999999;
      Check(review::Approved(disk->at(20), again, scope, checksum) == (pick == review::Pick::Forever),
            "only always keep allows a price increase");
      active.terms = again.terms;
      Check(review::CoversSelected(disk->at(20), active, scope, checksum) == (pick == review::Pick::Forever),
            "price increases on a selected offer still require price approval");
      auto renamed       = disk->at(20);
      renamed.label.name = "Scrap Trade - Tier 8";
      auto label         = renamed.label;
      label.name         = "Scrap Trade - Tier 9";
      review::ObserveLabel(renamed, label, lost.terms, scope, checksum);
      Check(renamed.automatic == disk->at(20).automatic, "same bundle can advance a tier in place");
      label.name = "Different Trade - Tier 10";
      review::ObserveLabel(renamed, label, lost.terms, scope, checksum);
      Check(renamed.automatic.empty(), "unrelated name cannot inherit a keep rule");
      again.quantity++;
      Check(!review::Approved(disk->at(20), again, scope, checksum), "quantity belongs to the player");
      Check(ConfirmEdits(*disk, first->saved, first->live, live, live, {20}, scope.client) && disk->at(20).removed
                && disk->at(20).automatic.empty(),
            "native Confirm removal overrides both Keep policies");
    }
    // On the first closed-drawer capture, disk still records the previous presence.
    Check(record.present && review::Select(lost, Automatic, scope, *recalled, live, leave->saved, checksum).has_value(),
          "the first verified disappearance can recover before a manual review opens");
    record.present = false;
    Check(review::Approved(record, lost, scope, checksum)
              && !review::Approved(record, lost, {"main", "B", std::string(Refinery)}, checksum)
              && review::Select(lost, Automatic, scope, *recalled, live, leave->saved, checksum).has_value(),
          "always restores the exact confirmed selection after reload");
    auto changed                                      = lost;
    changed.terms["prices"][0]["cost"][0]["amount64"] = 2500;
    Check(!review::Approved(record, changed, scope, checksum), "a higher price requires a new decision");
    changed                                           = lost;
    changed.terms["rewards"]["static"][0]["quantity"] = 7;
    Check(!review::Approved(record, changed, scope, checksum), "lower rewards need a new decision");
    auto shifted                                      = item;
    shifted.id                                        = 20;
    shifted.possible_offer                            = 50;
    shifted.prior_terms                               = lost.terms;
    shifted.terms["rewards"]["static"][0]["quantity"] = 16;
    Check(review::Approved(record, shifted, scope, checksum),
          "another proven improvement can follow a remembered choice");
    {
      auto renamed = record;
      review::ObserveLabel(renamed, record.label, lost.terms, scope, checksum);
      Check(renamed.automatic == record.automatic, "unchanged labels retain permission");
      review::ObserveLabel(renamed, {record.label.name + " Tier 9", record.label.category}, lost.terms, scope,
                           checksum);
      Check(renamed.automatic.empty(), "a new tier under the same ID cannot inherit automatic approval");
      for (auto pick : {Leave, Once, Always}) {
        auto guard   = review::GuardApprovals(*recalled, {20}, pick);
        auto restart = guard ? DecodeHistory(scope, EncodeHistory(scope, *guard, checksum), checksum) : std::nullopt;
        Check(restart && NeedsReview(*restart, live) && !review::Approved(restart->at(20), shifted, scope, checksum)
                  && !review::Select(shifted, Automatic, scope, *restart, live, leave->saved, checksum),
              "interruption after a manual decision cannot revive automatic substitution on restart");
      }
      auto approvals = *recalled;
      approvals[21]  = record;
      auto guard       = review::GuardApprovals(approvals, {20, 30}, Once);
      auto interrupted = guard ? DecodeHistory(scope, EncodeHistory(scope, *guard, checksum), checksum) : std::nullopt;
      Check(interrupted && interrupted->at(20).automatic.empty() && interrupted->at(20).review_required
                && interrupted->at(21) == record && interrupted->at(30) == approvals.at(30)
                && !review::GuardApprovals(approvals, {20}, Automatic),
            "interrupted batch revokes affected grants only and leaves unrelated approval intact");
      auto removing = review::GuardApprovals(approvals, {20, 999}, Leave);
      auto disk = removing ? DecodeHistory(scope, EncodeHistory(scope, *removing, checksum), checksum) : std::nullopt;
      Check(disk && !review::Select(lost, Automatic, scope, *disk, live, leave->saved, checksum)
                && disk->at(21).automatic == record.automatic && !disk->contains(999)
                && ConfirmEdits(*disk, {{20, 2}}, {}, {}, {}, {20}, scope.client) && disk->at(20).removed
                && !disk->at(20).review_required,
            "an interrupted native deselection cannot auto-select on restart and a verified edit retires the row");
      auto both = review::GuardApprovals(approvals, {20, 21}, Once);
      Check(both && both->at(20).automatic.empty() && both->at(21).automatic.empty(),
            "one batch guard retires both grants before the native save");
      auto second    = lost;
      second.id      = 21;
      auto first     = review::Select(lost, Automatic, scope, approvals, live, live, checksum);
      Check(first && review::SelectionAccess(first->live, first->saved, {}) == review::Access::Complete
                && review::Select(second, Automatic, scope, first->history, first->live, first->saved, checksum),
            "a second approved loss can recover after the first exact readback");
    }
    shifted.terms["rewards"]["static"][0]["id"] = "13";
    Check(!review::Approved(record, shifted, scope, checksum), "a different reward is not an improvement");
    ConfirmEdits(*recalled, always->live, live, live, live, {20}, "A");
    Check(record.automatic.empty() && record.removed && !review::Approved(record, lost, scope, checksum),
          "manual deselection cancels automatic recovery");
  }
  auto legacy_match = match, returning = original;
  legacy_match["offers"]["20"]["details"]["rewards"]["static"][0] = nullptr;
  auto unchecked = review::Assess(returning, original, legacy_match);
  Check(unchecked.at(10).warning.empty(), "unreadable legacy alternate cannot cause a change warning");
  auto items = review::Assess(now, original, match);
  Check(items.size() == 1 && items.at(10).recoverable && items.at(10).quantity == 2
            && items.at(10).price.contains("2400 common") && items.at(10).warning.contains("Alternate 250")
            && items.at(10).warning.contains("Now 0") && items.at(10).warning.contains("Same price"),
        "missing exact ID with native save and chart loss at the same price");
  const auto& delta = items.at(10).delta;
  Check(delta.alternate && delta.reward.icon == 242008317 && delta.reward.previous == "250"
            && delta.reward.current == "0" && delta.reward.worse && delta.cost.icon == 2091114360
            && delta.cost.previous == "2,400" && delta.cost.current == "2,400" && !delta.cost.worse,
        "compare static rewards once and show the selected price");
  auto unknown = alt;
  unknown["rewards"].erase("static");
  unknown["prices"][0]["cost"][0]["id"] = "505277399";
  auto uncertain                        = review::CompareTerms(alt, unknown, 2, false);
  Check(uncertain.cost.current == "Changed" && !uncertain.cost.icon && !uncertain.reward.icon
            && uncertain.reward.current != "0",
        "no price or chart deltas for incomparable evidence");
  auto next = original;
  Check(review::Assess(next, now, {}).at(10).recoverable, "verified quantity survives drawer refresh");
  auto different      = match;
  different["client"] = "B";
  next                = original;
  Check(!review::Assess(next, {}, different).at(10).recoverable, "old client cannot qualify a restoration");
  next["complete"] = false;
  Check(review::Assess(next, now, match).empty(), "no decisions on partial catalog");
  next                 = original;
  next["loaded"]["20"] = Json::object();
  Check(review::Assess(next, now, match).at(10).warning.empty(), "coexisting variants are not replacements");
  next["tracked"]["10"]["removed"] = true;
  Check(review::Assess(next, now, match).empty(), "explicit deselection stops recovery");
  next                                     = original;
  next["tracked"]["10"]["live"]            = 2;
  next["tracked"]["10"]["saved"]           = 2;
  next["offers"]["10"]["previous_details"] = alt;
  auto warnings                            = review::Assess(next, now, {});
  Check(!warnings.at(10).missing && warnings.at(10).warning.contains("Previously 250"),
        "same-ID changes warn on active claims");
  const auto digest = [](std::string_view value) {
    return fmt::format("{:016x}", std::hash<std::string_view>{}(value));
  };
  std::map<int64_t, std::string> lines;
  review::ResolveNotices(warnings, next, lines, digest);
  next["tracked"]["10"]["acknowledged"] = warnings.at(10).signature;
  auto          visible                 = review::Assess(next, now, {});
  review::Items remembered;
  review::ResolveNotices(visible, next, lines, digest, &remembered);
  const auto& shown = remembered.at(10);
  Check(visible.empty() && shown.selected && !shown.delta.alternate && shown.signature == warnings.at(10).signature,
        "remembered comparisons can be reopened without alerts");
  Check(review::CanRespond(shown, true) && !review::CanRespond(shown, false)
            && review::VisibleRestores({&shown}, 0, 1).empty()
            && review::VisibleRestores({&shown, &items.at(10)}, 0, 2).empty()
            && !review::CanRespond(items.at(10), true),
        "a settled signed notice allows Keep and Remove independently of batch actions");
  const Choices before{{10, 2}, {44, 4}}, remaining{{44, 4}};
  Check(review::Without(shown, before) == remaining && !review::Without(shown, {{10, 1}})
            && !review::Without(shown, remaining) && review::Without(shown, {{10, 2}}) == Choices{},
        "removal only drops the selected ID and quantity");
  Check(review::StagedRemoval(before, remaining, remaining, before, {10}, 10)
            && review::StagedRemoval(before, remaining, before, before, {10}, 10)
            && !review::StagedRemoval(before, remaining, remaining, before, {44}, 10)
            && !review::StagedRemoval(before, remaining, remaining, before, {10, 44}, 10)
            && !review::StagedRemoval(before, remaining, {}, before, {10}, 10)
            && !review::StagedRemoval(before, remaining, remaining, remaining, {10}, 10)
            && !review::StagedRemoval(before, remaining, before, before, {}, 10),
        "only stage one verified native deselection");
  auto refresh                          = [&](auto doc) {
    auto notices = review::Assess(doc, now, {});
    review::ResolveNotices(notices, doc, lines, digest);
    return notices;
  };
  Check(refresh(next).empty() && refresh(next).empty() && lines.at(10).contains("Previously 250"),
        "acknowledgement silences only the matching notice and keeps Details");
  auto revised                            = next;
  revised["offers"]["10"]["availability"] = "Available";
  Check(refresh(revised).empty(), "cooldown does not change the reviewed terms");
  revised["offers"]["10"]["details"]["prices"][0]["cost"][0]["amount64"] = 4500;
  Check(refresh(revised).contains(10), "new price reopens review");
  revised                                                 = next;
  revised["offers"]["10"]["details"]["rewards"]["static"] = Json::array({Json{{"id", "21"}}});
  Check(refresh(revised).contains(10), "changed listed rewards reopen review");
  revised                              = next;
  revised["tracked"]["10"]["quantity"] = 1;
  Check(refresh(revised).contains(10), "different quantity reopens review");
  revised                          = next;
  revised["tracked"]["10"]["live"] = revised["tracked"]["10"]["saved"] = 0;
  Check(refresh(revised).at(10).missing, "acknowledgement never hides a missing choice");
  {
    auto  higher                                         = revised;
    auto& offer                                          = higher["offers"]["10"];
    offer["details"]["prices"][0]["cost"][0]["amount64"] = 3000;
    for (bool rewards : {true, false}) {
      if (!rewards)
        offer["details"]["rewards"] = offer["previous_details"]["rewards"];
      auto choice = refresh(higher).at(10);
      Check(choice.Individual() && review::MissingStatus(choice, "Bulk Claim").contains("2,400 → 3,000")
                && choice.warning.contains("Price changed") && choice.delta.rewards_changed == rewards,
            "both Select actions show the old and current cost even if rewards also changed");
    }
  }
  revised["tracked"]["10"]["removed"] = revised["tracked"]["10"]["watch_terms"] = true;
  Check(refresh(revised).empty(), "remembered removal is quiet");
  revised["tracked"]["10"].erase("acknowledged");
  const auto again = refresh(revised).at(10);
  Check(again.off && !again.missing && !again.selected && !again.recoverable,
        "unchecked removal resurfaces for comparison only");
  revised["tracked"]["10"]["acknowledged"]                               = shown.signature;
  revised["offers"]["10"]["details"]["prices"][0]["cost"][0]["amount64"] = 3000;
  Check(refresh(revised).at(10).delta.cost.worse && refresh(revised).at(10).off,
        "new price warns even for opted out offer");
  auto dearer                                = alt;
  dearer["prices"][0]["cost"][0]["amount64"] = 2500;
  Check(review::Warning(alt, dearer, 2, false).contains("Price changed")
            && review::Warning(alt, dearer, 1, false).empty(),
        "compare price for the selected quantity only");
  History history{{10, Record{items.at(10).label, 2, false, false, Change::Missing}}};
  auto    pendingRemoval                = history;
  pendingRemoval.at(10).present         = true;
  pendingRemoval.at(10).review_required = true;
  const Scope removalScope{"a", "283", "FactionSelection"};
  auto        restarted = DecodeHistory(removalScope, EncodeHistory(removalScope, pendingRemoval, digest), digest);
  Check(restarted.has_value(), "pending removal survives a restart");
  if (restarted) {
    Compare(*restarted, {}, {}, Change::First);
    Check(NeedsReview(*restarted, {}) && !NeedsReview(*restarted, {{10, 2}}),
          "unverified native removal blocks batch restore after restart");
  }
  auto excluded           = history;
  excluded.at(10).removed = excluded.at(10).review_required = true;
  excluded.at(10).acknowledged                              = shown.signature;
  Check(!AllowsRestore(excluded, 10) && ConfirmEdits(excluded, {}, {{10, 2}}, {{10, 2}}, {{10, 2}}, {}, "A")
            && !excluded.at(10).removed && excluded.at(10).acknowledged.empty(),
        "manual re-selection retires the remembered removal");
  items[30]    = items.at(10);
  items[30].id = 30;
  history[30]  = history.at(10);
  auto plan    = review::Decide(items, {{10, Restore}, {30, LeaveOff}}, history, {{40, 1}});
  Check(plan && plan->restore == Choices{{10, 2}} && plan->leave == Ids{30},
        "restore one, leave one off, keep other choices");
  Check(!review::Decide(items, {}, history, {}) && !review::Decide(items, {{20, Restore}}, history, {})
            && !review::Decide(items, {{10, Restore}}, history, {{10, 1}}),
        "no empty, alternative or already live writes");
  auto stale        = history;
  stale.at(10).last = 3;
  Check(!review::Decide(items, {{10, Restore}, {30, LeaveOff}}, stale, {}), "stale quantity rejects the entire draft");
  Compare(history, plan->restore, {}, Change::Restored);
  Compare(history, plan->restore, plan->restore, Change::Confirmed, plan->leave);
  Check(history.at(10).change == Change::Restored && !AllowsRestore(history, 30)
            && !review::Decide(items, {{30, Restore}}, history, {}),
        "leave off also blocks a backup restore");
  Compare(history, {{10, 2}, {30, 1}}, plan->restore, Change::Confirmed);
  Check(AllowsRestore(history, 30) && history.at(30).last == 1, "native re-selection supersedes leave off");
  const Choices expected{{10, 2}, {30, 2}, {40, 1}};
  Check(review::SelectionAccess(expected, expected, {}) == review::Access::Complete
            && review::SelectionAccess(expected, expected, {}, &expected) == review::Access::Complete
            && review::SelectionAccess(expected, expected, {{50, 1}}, &expected) == review::Access::Blocked,
        "a whole-list readback requires the requested selection and no remaining pending IDs");
  const Choices wrongQuantity{{10, 1}, {30, 2}, {40, 1}};
  const Choices substituted{{10, 2}, {20, 2}, {40, 1}};
  Check(review::SelectionAccess(expected, wrongQuantity, {}, &expected) == review::Access::Blocked
            && review::SelectionAccess(wrongQuantity, wrongQuantity, {}, &expected) == review::Access::Blocked
            && review::SelectionAccess(substituted, substituted, {}, &expected) == review::Access::Blocked
            && review::SelectionAccess(expected, substituted, {}) == review::Access::Blocked,
        "same counts with wrong quantities, IDs or divergent lists fail verification");
  auto hidden = items.at(10);
  hidden.id   = 40;
  std::vector<const review::Item*> page{&items.at(10), &items.at(30), &hidden};
  Check(review::VisibleRestores(page, 0, 2) == review::Draft{{10, Restore}, {30, Restore}}
            && review::VisibleRestores(page, 2, 3) == review::Draft{{40, Restore}},
        "quick restore is scoped to exactly the visible page");
  hidden.recoverable = false;
  Check(review::VisibleRestores(page, 1, 3).empty() && review::VisibleRestores(page, 0, 4).empty(),
        "disabled rows or stale bounds block page restore");
  hidden.missing = false;
  Check(review::VisibleRestores(page, 0, 3).empty(), "warning-only rows cannot join a page restore");
}

static void ClaimEconomy()
{
  using namespace bulk_copy;
  using economy::Json;
  auto details = Json::parse(R"({
    "prices":[{"quantity":1,"cost":[{"type":"resource","id":"ore","amount64":110}]},
              {"quantity":2,"cost":[{"type":"resource","id":"ore","amount64":815}]}],
    "rewards":{"static":[{"id":"refined","type":"resource","quantity":100,"level":0}],
      "dynamic":[],"choices":[],"gifts":[],"multiplied":[],"inviter":[],"showcase":[]},
    "conditions":[{"type":"before_timer","met":true}]})");
  auto quote   = economy::ReadQuote(details, 2);
  Check(quote && quote->cost == 815 && !economy::ReadQuote(details, 3), "exact price bracket for chosen pulls");
  auto better                                = details;
  better["rewards"]["static"][0]["quantity"] = 150;
  auto increased                             = review::CompareTerms(details, better, 1, false);
  Check(increased.reward.current == "1 higher" && !increased.reward.worse && increased.rewards_changed,
        "matching fixed rewards can show the direction of the change");
  auto otherReward                          = better;
  otherReward["rewards"]["static"][0]["id"] = "other";
  Check(review::CompareTerms(details, otherReward, 1, false).reward.current == "Changed",
        "a new reward identity cannot be called an increase");
  better["prices"][1]["cost"][0]["amount64"] = 978;
  auto price                                 = economy::ReadQuote(better, 2);
  Check(price && std::abs(economy::Efficiency(*quote, *price).value_or(0) - 25.) < .001,
        "50% more reward at 20% higher cost is 25% more efficient");
  Check(!economy::Efficiency(*quote, *economy::ReadQuote(details, 1)), "never compare different pull counts");
  for (auto key : {"dynamic", "choices", "gifts", "multiplied", "inviter", "showcase", "static"}) {
    auto ambiguous = details;
    ambiguous["rewards"][key].push_back(Json::object());
    Check(!economy::ReadQuote(ambiguous, 2), "no efficiency for unknown or mixed rewards");
  }
  auto changed                          = details;
  changed["prices"][1]["cost"][0]["id"] = "gas";
  Check(!economy::Efficiency(*quote, *economy::ReadQuote(changed, 2)), "different currency cannot be compared");
  changed["prices"][1]["cost"][0]["amount64"] = 0;
  Check(!economy::ReadQuote(changed, 2), "free tier has no price ratio");
  changed["prices"] = nullptr;
  Check(!economy::ReadQuote(changed, 2), "no inferred price after read failure");
  auto row                                                  = Json{{"name", "Level 66-67 - Exchange"},
                                                                   {"selected", 2},
                                                                   {"bulk_eligible", true},
                                                                   {"category", "abc"},
                                                                   {"details", details}};
  auto base                                                 = Json{{"store", "RefineSelection"},
                                                                   {"client", "test"},
                                                                   {"at_ms", 12},
                                                                   {"complete", true},
                                                                   {"version", 2},
                                                                   {"progress", {{"ops", 67}}},
                                                                   {"loaded", {{"101", row}}},
                                                                   {"offers", {{"101", row}}},
                                                                   {"tracked", Json::object()}};
  auto later                                                = base;
  later["offers"]["101"]["details"]["conditions"][0]["met"] = false;
  trace::Findings out;
  auto            diff = trace::Compare(later, base, out);
  Check(diff["changed"].empty() && !diff.contains("progress"), "cooldown and repeated reads do not create versions");
  later["offers"]["101"]["details"] = better;
  later["progress"]["ops"]          = 68;
  diff                              = trace::Compare(later, base, out);
  Check(diff["changed"].size() == 1 && diff.contains("progress")
            && out.lines.at(101).find("+25.0%") != std::string::npos,
        "terms and progression change independently");
  auto again                        = base;
  again["offers"]["101"]["details"] = better;
  trace::Compare(again, later, out);
  Check(out.lines.at(101).find("+25.0%") != std::string::npos, "comparison persists on identical refresh");
  auto gated                                                 = again;
  gated["offers"]["101"]["details"]["conditions"][0]["type"] = "new_gate";
  trace::Compare(gated, again, out);
  Check(out.lines.at(101).find("+25.0%") != std::string::npos, "gate-only changes preserve the last price comparison");
  auto revised                                                            = base;
  revised["offers"]["101"]["details"]["prices"][1]["cost"][0]["amount64"] = 1000;
  trace::Compare(revised, base, out);
  auto singleChanged                                                            = base;
  singleChanged["offers"]["101"]["details"]["prices"][1]["cost"][0]["amount64"] = 1000;
  singleChanged["offers"]["101"]["details"]["prices"][0]["cost"][0]["amount64"] = 125;
  auto switchQuantity                                                           = singleChanged;
  trace::Compare(singleChanged, revised, out);
  Check(review::Quote(singleChanged["offers"]["101"]["previous_details"], 2) == review::Quote(details, 2),
        "changing the single pull keeps the earlier double price");
  switchQuantity["offers"]["101"]["selected"] = 1;
  trace::Compare(switchQuantity, singleChanged, out);
  Check(review::Quote(switchQuantity["offers"]["101"]["previous_details"], 1) == review::Quote(details, 1),
        "a later bracket switch reveals its earlier quote even when unselected at the change");

  auto observed              = base;
  observed["tracked"]["101"] = {{"quantity", 2}, {"live", 2}, {"saved", 2}};
  for (bool per_quantity : {false, true}) {
    for (std::string_view failure : {"cost", "amount", "reward"}) {
      auto legacy = observed, next = observed, invalid = details;
      if (failure == "cost")
        invalid["prices"][1]["cost"][0] = nullptr;
      else if (failure == "amount")
        invalid["prices"][1]["cost"][0]["amount"] = nullptr;
      else
        invalid["rewards"]["static"][0] = nullptr;
      auto& old = legacy["offers"]["101"];
      if (per_quantity)
        old["previous_by_quantity"]["2"] = invalid;
      else
        old["previous_details"] = invalid;
      trace::Compare(next, legacy, out);
      Check(!next["offers"]["101"].contains("previous_details") && review::Assess(next, legacy, {}).empty(),
            "unreadable prior terms from RC.1 do not turn into change warnings");
    }
  }
  auto reduced                                                            = observed;
  reduced["offers"]["101"]["details"]["rewards"]["static"][0]["quantity"] = 80;
  for (auto field : {"rewards", "prices", "loading", "nested"}) {
    auto  unknown = observed;
    auto& offer   = unknown["offers"]["101"];
    if (std::string_view(field) == "loading")
      offer["availability"] = "Loading";
    else if (std::string_view(field) == "nested")
      offer["details"]["rewards"]["static"][0] = nullptr;
    else
      offer["details"][field] = nullptr;
    trace::Compare(unknown, observed, out);
    Check(review::Assess(unknown, observed, {}).empty(), "no recovery on incomplete offer");
    auto unchanged = observed, decreased = reduced;
    trace::Compare(unchanged, unknown, out);
    Check(review::Assess(unchanged, unknown, {}).empty(), "same terms after unreadable sample stay quiet");
    trace::Compare(decreased, unknown, out);
    Check(!review::Assess(decreased, unknown, {}).at(101).warning.empty(),
          "keep confirmed baseline through read failure");
  }
  auto  many     = observed;
  auto& brackets = many["offers"]["101"]["details"]["prices"];
  for (int n = 3; n <= 64; ++n) {
    auto bracket        = brackets.front();
    bracket["quantity"] = n;
    brackets.push_back(std::move(bracket));
  }
  auto lowered                                                            = many;
  lowered["offers"]["101"]["details"]["rewards"]["static"][0]["quantity"] = 80;
  trace::Compare(lowered, many, out);
  auto& compact = lowered["offers"]["101"];
  Check(compact.at("previous_rewards").size() == 1 && compact.at("previous_by_quantity").size() == 64
            && trace::Bytes(compact.at("previous_by_quantity")).size() < 16000,
        "brackets share the old reward version");
  auto mixed                                                            = lowered;
  mixed["offers"]["101"]["details"]["prices"][0]["cost"][0]["amount64"] = 175;
  trace::Compare(mixed, lowered, out);
  Check(mixed["offers"]["101"]["previous_details"]["rewards"] == details.at("rewards"),
        "price change on another bracket preserves the original reward");
  auto changedBracket                         = mixed;
  changedBracket["offers"]["101"]["selected"] = 1;
  trace::Compare(changedBracket, mixed, out);
  Check(changedBracket["offers"]["101"]["previous_details"]["rewards"] == compact["details"]["rewards"],
        "changed price compares against its intervening reward");
  auto variant      = base;
  row["name"]       = "Level 68-69 - Exchange";
  row["selected"]   = 0;
  row["details"]    = better;
  variant["loaded"] = variant["offers"] = Json{{"102", row}};
  variant["tracked"]["101"]             = {{"quantity", 2}, {"removed", false}};
  auto duplicate                        = variant;
  auto previous                         = base;
  out.lines.clear();
  trace::Compare(variant, previous, out);
  Check(out.lines.at(101).find("Possible #102") != std::string::npos, "label candidate for historical level ranges");
  auto reopened = duplicate;
  out.lines.clear();
  trace::Compare(reopened, variant, out);
  Check(out.lines.at(101).find("+25.0%") != std::string::npos,
        "opening the drawer preserves a transition from the automatic store sample");
  for (bool already_seen : {false, true}) {
    auto prior   = already_seen ? reopened : base;
    auto loading = duplicate, recovered = duplicate;
    loading["offers"]["102"]["availability"] = "Loading";
    out.lines.clear();
    trace::Compare(loading, prior, out);
    Check(!out.lines.contains(101) && !loading["offers"]["101"].contains("possible_id"),
          "unreadable replacement does not publish a candidate");
    trace::Compare(recovered, loading, out);
    Check(out.lines.at(101).find("Possible #102") != std::string::npos,
          "recover the observed replacement after a transient read failure");
  }
  auto missing = duplicate, original_loading = base, original_good = base;
  original_loading["offers"]["101"]["availability"] = "Loading";
  out.lines.clear();
  trace::Compare(original_loading, original_good, out);
  trace::Compare(missing, original_loading, out);
  Check(out.lines.contains(101) && out.lines.at(101).find("Possible #102") != std::string::npos,
        "the verified original can still be compared when its last read was loading");
  const auto fallback = SelectedOnly({{101, 2}, {102, 1}}, {{101, {{"Exchange", "abc"}}}});
  Check(fallback.available.size() == 2 && fallback.available[0].selected && fallback.available[1].selected
            && fallback.available[0].label.name == "Exchange" && fallback.changes.empty() && fallback.unseen.empty(),
        "a rejected catalog job still shows live choices without inferring any missing items");
  auto selected                         = duplicate;
  selected["offers"]["102"]["selected"] = 2;
  out.lines.clear();
  trace::Compare(selected, reopened, out);
  Check(!out.lines.contains(101), "a new native selection invalidates a possible replacement");
  auto partial        = duplicate;
  partial["complete"] = false;
  previous            = base;
  out.lines.clear();
  trace::Compare(partial, previous, out);
  Check(out.lines.empty(), "never infer an ID transition from a partial store sample");
  auto coexisted             = base;
  coexisted["loaded"]["102"] = row;
  auto stale                 = duplicate;
  trace::Compare(stale, coexisted, out);
  Check(out.lines.empty(), "a previously coexisting unselected variant is not a new replacement");
  duplicate["loaded"]["103"] = row;
  out.lines.clear();
  trace::Compare(duplicate, base, out);
  Check(out.lines.empty(), "never suggest a comparison between ambiguous coexisting variants");
}

static void StoreAndHavenInputs()
{

  using namespace store_input;
  {
    const OfferBounds type03{300, 542, 650, 1088}, polygon{694, 542, 1044, 1088};
    auto              a = type03.Place(3440, 1440, 540, 170), b = polygon.Place(3440, 1440, 540, 246);
    Check(a && b && a->x == 205 && b->x == 599 && a->y + 170 == 534 && b->y + 246 == 534,
          "each Continuum decision and its expanded options anchor above the clicked tile");
    auto left  = OfferBounds{12, 110, 200, 408}.Place(1280, 720, 540, 170);
    auto right = OfferBounds{1080, 110, 1268, 408}.Place(1280, 720, 540, 170);
    auto small = OfferBounds{250, 120, 430, 400}.Place(690, 366, 674, 198);
    Check(left && right && small && left->x > 200 && right->x + 540 < 1080 && small->x == 8 && small->y >= 8
              && small->y + 198 <= 358,
          "top row decisions face inward and compact canvases clamp the popup");
    Check(!type03.Place(520, 310, 540, 170) && !OfferBounds{-200, 0, -20, 300}.Place(1280, 720, 540, 170)
              && !OfferBounds{50, 50, 50, 100}.Place(1280, 720, 540, 170),
          "hidden and zero-size tiles cannot mount a popup");
    const OfferBounds viewport{300, 100, 1000, 600}, tile{220, 200, 420, 400}, scrolled{180, 200, 380, 400};
    Check(tile.ChipInside(viewport) && scrolled.Place(1280, 720, 540, 170) && !scrolled.ChipInside(viewport),
          "a partially visible offer loses its popup when the chip scrolls behind the sidebar");
    Check(!tile.ChipInside({300, 294, 1000, 600}) && !tile.ChipInside({300, 100, 318, 600})
              && !tile.ChipInside({300, 100, 1000, 291}),
          "the scroll mask tracks the chip above the tile midpoint on every edge");
    Check(!tile.ChipInside({320, 100, 320, 600})
              && !tile.ChipInside({300, 100, std::numeric_limits<float>::infinity(), 600}),
          "an empty or unreadable viewport cannot own a popup");
  }
  const auto wide_list = ClaimList(3440, 1440);
  const auto compact   = ClaimList(1280, 720);
  const auto chat_list = ClaimList(2738, 1440);
  Check(wide_list && compact && wide_list->button_width == dropdown_style::wide.width
            && compact->button_width == dropdown_style::compact.width
            && dropdown_style::wide.height == dropdown_style::compact.height
            && dropdown_style::top + dropdown_style::wide.height + dropdown_style::drop < 72,
        "both store breakpoints have a matching button and keep the tab above the shortest drawer");
  for (auto shape : {dropdown_style::compact, dropdown_style::wide, dropdown_style::tab}) {
    const auto pixels         = dropdown_style::Pixels(shape);
    const auto [w, h, radius] = shape;
    auto pixel                = [&](int x, int y) { return pixels.data() + (y * w + x) * 4; };
    bool symmetric            = true;
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w / 2; ++x)
        symmetric &= std::equal(pixel(x, y), pixel(x, y) + 4, pixel(w - x - 1, y));
    Check(pixels.size() == size_t(w * h * 4) && symmetric && pixel(0, 0)[3] == 0 && pixel(0, h - 1)[3] == 0
              && pixel(radius, h / 2)[3] == 255 && pixel(w / 2, h - 4)[1] > pixel(w / 2, 3)[1],
          "the blue face and tab have transparent corners and the highlight is at Unity's upper edge");
  }
  for (const auto& [layout, canvas] : {std::pair{wide_list, 3440.f}, std::pair{chat_list, 2738.f}}) {
    Check(layout && layout->center == layout->left + ClaimLayout::panel_width / 2 && layout->rows == 4
              && layout->top == 78 && layout->left >= 280
              && layout->left + ClaimLayout::panel_width <= canvas / 2 - 390,
          "the list sits just below Review, between the sidebar and the banner with chat open or closed");
  }
  Check(wide_list && chat_list && compact && wide_list->Relative(3440) == chat_list->Relative(2738)
            && wide_list->Relative(3440) != compact->Relative(1280)
            && ClaimList(2688, 900)->Relative(2688) != ClaimList(2687, 900)->Relative(2687),
        "centered anchors track chat offset and a breakpoint crossing requests reflow");
  Check(compact && compact->top == 174 && compact->center + compact->button_width / 2 <= 1280 - 684
            && compact->rows == 2 && compact->left >= 8 && compact->left + ClaimLayout::panel_width <= 1272,
        "compact claim list leaves the counters clear and fits the available height");
  Check(!ClaimList(680, 900) && !ClaimList(1100, 300) && ClaimList(690, 366)->rows == 1
            && ClaimList(690, 366)->top == 72 && !ClaimList(690, 325),
        "a complete row and the paging controls must fit");
  int  actions = 0, moves = 0, index = 1;
  auto move = [&](int d) {
    auto target = Adjacent(index, 4, d, [](int i) { return i != 2; });
    if (target < 0)
      return false;
    index = target;
    ++moves;
    return true;
  };
  auto claim = [&] {
    ++actions;
    return true;
  };
  Check(Dispatch(Press(true, false, false, false), true, move, claim) && index == 0
            && !Dispatch(Key::Up, true, move, claim) && Dispatch(Key::Down, true, move, claim) && index == 1
            && Dispatch(Key::Down, true, move, claim) && index == 3 && !Dispatch(Key::Down, true, move, claim)
            && moves == 3 && actions == 0,
        "Refinery follows visual order, skips disabled entries and stops at edges");
  Check(!Dispatch(Press(false, false, true, true), true, move, claim)
            && !Dispatch(Press(true, false, true, false), true, move, claim)
            && !Dispatch(Key::Claim, false, move, claim) && actions == 0,
        "blocked, ambiguous or disabled claims do nothing");
  Check(Dispatch(Press(false, false, true, false), true, move, claim)
            && !Dispatch(Press(false, false, false, false), true, move, claim) && actions == 1
            && !Dispatch(Key::Claim, false, move, claim) && moves == 3 && actions == 1,
        "one button press, no held-key repeat");
  for (bool closeFirst : {true, false}) {
    DrawerInput input;
    int         frame = 30, pressed = 0;
    auto        poll = [&](bool open) {
      return Dispatch(Press(false, false, true, input.Owns(open, [&] { return frame; })), true, move, [&] {
        ++pressed;
        return true;
      });
    };
    if (!closeFirst)
      Check(!poll(true), "the open review consumes the key before toggle delivery");
    input.blocked_frame = frame;
    Check(!poll(false) && !poll(false) && pressed == 0, "closing the review cannot claim in either dispatch order");
    ++frame;
    Check(poll(false) && pressed == 1, "a new key press can claim on the following frame");
    input.blocked_frame = ++frame;
    Check(!poll(false) && pressed == 1, "a closed-drawer automatic edit consumes the old selection's key");
    ++frame;
    Check(poll(false) && pressed == 2, "automatic recovery leaves the next frame available");
    input.blocked_frame = ++frame;
    Check(!poll(false) && pressed == 2, "a chip click consumes the shortcut even if its popup fails to mount");
    for (bool click : {false, true}) {
      ++frame;
      input.BeforeChange(!click, click, [&] { return frame; });
      const int before = pressed;
      Check(!poll(false) && !poll(false) && pressed == before,
            "a quote rebuild or material toggle/page cannot submit a polled bulk claim");
      ++frame;
      Check(poll(false) && pressed == before + 1, "a new press works after material details close");
    }
    input.BeforeChange(false, false, [&] { return frame; });
    Check(!input.Owns(false, [&] { return frame; }), "a passive rebuild does not consume normal shortcuts");
  }
  int      sent = 0;
  auto     send = [&] { ++sent; };
  Decision cancel, stale, accept;
  Check(CanPrompt(true, false, false) && CanPrompt(true, true, true) && !CanPrompt(false, false, false)
            && !CanPrompt(true, true, false),
        "broadcast prompt has its own frame and respects an installed editor's busy state");
  Check(!cancel.Commit(false, true, send) && !cancel.Commit(true, true, send) && !stale.Commit(true, false, send)
            && sent == 0,
        "canceled or changed broadcast never sends");
  Check(accept.Commit(true, true,
                      [&] {
                        send();
                        accept.Commit(true, true, send);
                      })
            && !accept.Commit(true, true, send) && sent == 1,
        "confirm only once even during reentry");
  Check(RouteEscape(true, false, true) == Escape::Native && RouteEscape(false, true, true) == Escape::Native
            && RouteEscape(false, false, true) == Escape::Selection && RouteEscape(false, false, false) == Escape::Exit,
        "Haven dialog and placement precede selection, then normal back");
  static_assert(game_time::DateTime{UINT64_C(0xc0000000000000ff)}.Ticks() == 255);
  SearchDraft draft;
  Check(draft.Update(false, true, " mining ") && draft.Query() == "mining", "apply visible Exocomp query");
  Check(draft.Update(false, false, {}) && draft.Query().empty() && draft.text == " mining "
            && !draft.Update(false, false, {}),
        "a missing title suspends the filter once and retains the draft");
  Check(draft.Update(false, true, draft.text) && draft.Query() == "mining",
        "returning title restores the same visit's filter");
  Check(draft.Update(true, true, "stale") && draft.Query().empty() && draft.text.empty(),
        "a new visit clears both the draft and active query");
  draft.Update(false, true, "mining");
  draft.Update(false, false, {});
  Check(!draft.Update(true, false, {}) && draft.text.empty(), "disable clears even a hidden draft");
  SearchLayout layout;
  auto t = SearchLayout::Clock::time_point{};
  unsigned measures = 0, writes = 0;
  float x = 10;
  auto measure = [&] {
    ++measures;
    if (layout.Changed(120, 50, x, 0))
      ++writes;
    return true;
  };
  for (int i = 0; i < 60; ++i)
    Check(layout.Update(t, false, measure), "valid title layout stays visible");
  Check(writes == 1 && measures == 4, "stable layout skips measurements and repeated writes");
  x += 50;
  t += std::chrono::milliseconds(250);
  Check(layout.Update(t, false, measure) && writes == 2, "late native movement repositions search");
  Check(!layout.Update(t, true, [] { return false; }) && !layout.Update(t, false, measure),
        "failed rebind hides the old placement");
  Check(layout.Update(t + std::chrono::milliseconds(100), false, measure) && writes == 3,
        "recovery reapplies even identical geometry");
  const auto wide   = TitleSearch(2200, 2100, 50);
  const auto narrow = TitleSearch(470, 410, 44);
  Check(wide && wide->width == 330 && narrow && narrow->width < wide->width && narrow->width >= 125
            && !TitleSearch(255, 210, 44) && !TitleSearch(800, 0, 0),
        "Exocomp width depends only on title and Info geometry");
}
static void RecycledCardDetails()
{
  using namespace card_details;
  Check(Shards(2, 0, 2, 12) == "0 / 12" && Shards(3, 5, 2, 10) == "5 shards" && Shards(3, 5, 3, 0) == "5 shards"
            && Shards(2, std::nullopt, 2, 12).empty() && Shards(0, 5, 0, 0).empty(),
        "missing, zero and stale shard costs differ");
  auto a = ResourceArt(9, 24, "resource");
  Check(ResourceArt(242008317, 24, "resource") == "resource/icon_24" && ResourceArt(0, 24, "resource").empty()
            && ResourceArt(242008317, 0, "resource").empty(),
        "comparison icons require an identified resource and art");
  auto b = ResourceArt(10, 29, "resource");
  Check(a == "resource/icon_24" && b == "resource/icon_29" && ValidConversion(7, 7, 9)
            && !ValidConversion(7, 8, 9) && !ValidConversion(7, 7, 7) && !ValidConversion(0, 0, 7)
            && MatchesResource(9, 9) && !MatchesResource(9, 6) && ResourceArt(9, 0, "resource").empty(),
        "conversion uses the verified result, no guessing");
  auto scroll = [](std::string first, std::string second) {
    Check(Rebind("", false, first) == Change::Replace && Rebind(first, true, first) == Change::Keep
              && Rebind(first, false, first) == Change::Replace && Rebind(first, true, second) == Change::Replace
              && Rebind(second, true, "") == Change::Clear,
          "reuse, recycle and clear an unavailable row");
  };
  scroll(a, b);
  scroll(Shards(3, 9, 3, 15), Shards(6, 0, 0, 0));
}
static void HookActivity()
{
  using namespace hook_activity;
  Monitor m;
  for (auto id : {Id::Frame, Id::Zoom, Id::Pan, Id::Visibility, Id::System, Id::Queue, Id::Tile})
    m.Installed(id, true);
  m.Hit(Id::Tile);
  Check(m.Snapshot(0).contains("installation only") && !m.Snapshot(0).contains("calls="),
        "off only lists installation");
  m.Enable(true);
  int         warnings = 0, recoveries = 0;
  std::string last;
  auto        emit = [&](const char* name, bool recovered, int64_t, uint32_t) {
    last = name;
    ++(recovered ? recoveries : warnings);
  };
  auto tick = [&](int t, View view = View::System, bool frame = true, bool zoom = true) {
    if (frame)
      m.Hit(Id::Frame);
    if (zoom)
      m.Hit(Id::Zoom);
    m.Hit(Id::Pan);
    m.Sample(t, view, emit);
  };
  m.Sample(0, View::System, emit);
  for (auto id : {Id::System, Id::Visibility, Id::Queue, Id::Tile})
    m.Hit(id);
  for (int t = 0; t <= 90; ++t)
    tick(t);
  Check(!warnings && m.Snapshot(90).contains("ShipTileClick=installed calls=1 last=~90s"),
        "idle events do not warn and snapshot does not count disabled calls");
  m.Expect(Id::Visibility);
  m.Expect(Id::Visibility);
  m.Expect(Id::Lod); // unavailable
  m.Expect(Id::Lod);
  for (int t = 91; t <= 140; ++t)
    tick(t);
  Check(warnings == 1 && last == "LabelVisibility", "two unmatched level changes warn once");
  m.Hit(Id::Visibility);
  tick(141);
  Check(recoveries == 1 && last == "LabelVisibility", "delivery resuming logs one recovery");
  m.ViewedSystem(100);
  m.ViewedSystem(101);
  m.ViewedSystem(101);
  for (int t = 142; t <= 170; ++t)
    tick(t);
  Check(warnings == 1, "one system change is insufficient");
  m.ViewedSystem(102);
  for (int t = 171; t <= 200; ++t)
    tick(t);
  Check(warnings == 2 && last == "ActiveSystem", "HUD transitions without active system callbacks warn");
  for (int t = 201; t <= 270; ++t)
    tick(t, View::System, false);
  Check(warnings == 3 && last == "FrameTick", "camera updates can detect missing frame delivery");
  tick(271);
  Check(recoveries == 2 && last == "FrameTick", "frame delivery resumes");
  for (int t = 272; t <= 331; ++t)
    tick(t, View::System, true, false);
  Check(warnings == 4 && last == "NavigationZoom", "pan and frame activity can confirm zoom silence");
  tick(332, View::Paused);
  for (int t = 333; t <= 390; ++t)
    tick(t, View::Galaxy, true, false);
  Check(warnings == 4 && recoveries == 2, "no recovery or stale baseline across focus and view changes");
  tick(391);
  for (int t = 600; t <= 640; ++t)
    tick(t, View::System, false);
  Check(warnings == 4, "a long stall resets the observation window");
  m.Enable(false);
  m.Enable(true);
  Check(m.Snapshot(641).contains("FrameTick=installed calls=0 last=never"), "rearming clears history only");
  tick(642);
  m.Hit(Id::Tile);
  m.Hit(Id::Frame);
  Check(m.Snapshot(642).contains("ShipTileClick=installed calls=1 last=pending"), "a new hit awaits the next sample");
  Check(m.Snapshot(700).contains("ShipTileClick=installed calls=1 last=unknown"),
        "a stalled sampler cannot report a pending click as recent");
  for (int t = 700; t <= 750; ++t)
    tick(t, View::System, false);
  Check(warnings == 4 && m.Snapshot(750).contains("ShipTileClick=installed calls=1 last=unknown"),
        "sampling after a long gap does not redate old hits or arm stale frames");
  m.Hit(Id::Tile);
  tick(751);
  Check(m.Snapshot(752).contains("ShipTileClick=installed calls=2 last=~1s"), "the next sampled hit restores timing");
}

static void SystemHudAlerts()
{
  using namespace std::chrono_literals;
  system_alerts::Depletions       notice;
  const auto                      now = system_alerts::Depletions::Clock::time_point{};
  const system_alerts::Occupation first{4, 20};
  Check(notice.Accept(42, first, now) && !notice.Accept(42, first, now + 4s),
        "a delayed replay for one visit cannot send another notification");
  Check(notice.Accept(42, system_alerts::Occupation{4, 21}, now + 4100ms) && notice.Accept(43, first, now + 4100ms),
        "a different occupation and a different fleet each notify");
  Check(notice.Accept(44, {}, now) && !notice.Accept(44, {}, now + 1s) && notice.Accept(44, {}, now + 3s),
        "unknown mining visit retains the short native callback guard");
  system_alerts::WaveStarts waves;
  Check(!waves.Accept(0, 0) && !waves.Accept(14, 4) && waves.Accept(15, 0) && !waves.Accept(15, 1)
            && waves.Accept(16, 1) && !waves.Accept(15, 1),
        "one start per challenge, no later-wave replays");
  system_buffs::AbilityTypes<int> abilities;
  constexpr int                   mirrorClock = 21;
  // No bound panel, including a status introduced after this build.
  for (int type : {0, -1, mirrorClock, 83001, 75001, 137001, 137001})
    abilities.Add(type, mirrorClock);
  Check(abilities.entries.size() == 3 && abilities.entries[0].type == 83001 && abilities.entries[1].type == 75001
            && abilities.entries[2].type == 137001 && !abilities.entries[2].debuff.has_value(),
        "fleet-only statuses include unfamiliar types once and leave the Mirror clock separate");
  abilities.entries.clear();
  abilities.Add(2, mirrorClock, false);
  abilities.Add(3, mirrorClock, true);
  for (int type : {3, mirrorClock, 2, 96001})
    abilities.Add(type, mirrorClock);
  Check(abilities.entries.size() == 3 && abilities.entries[0].type == 2 && abilities.entries[0].debuff == false
            && abilities.entries[1].type == 3 && abilities.entries[1].debuff == true
            && abilities.entries[2].type == 96001 && !abilities.entries[2].debuff.has_value(),
        "matching panel order and debuffs survive overlap with the selected fleet");
  Check(system_buffs::AbilitySeconds(1) == 1 && system_buffs::AbilitySeconds(-5) == 0
            && system_buffs::Countdown(system_buffs::AbilitySeconds(6'590'000'000LL)) == "10m59s",
        "native ability countdown rounds up and expires cleanly");
  Check(system_buffs::Countdown(-1).empty() && system_buffs::Countdown(0).empty()
            && system_buffs::Countdown(1) == "0m01s" && system_buffs::Countdown(3599) == "59m59s"
            && system_buffs::Countdown(3600) == "1h00m" && system_buffs::Countdown(3601) == "1h01m"
            && system_buffs::Countdown(140 * 60 + 50) == "2h21m" && system_buffs::Countdown(137 * 60 + 50) == "2h18m"
            && system_buffs::Countdown(86'400) == "1d00h",
        "buffs and cooldowns stay compact and use the same rounding at the hour boundary");
  Check(system_buffs::Countdown(91, " ") == "1m 31s" && system_buffs::Countdown(3599, " ") == "59m 59s"
            && system_buffs::Countdown(3600, " ") == "1h 00m" && system_buffs::Countdown(7799, " ") == "2h 10m"
            && system_buffs::Countdown(86'400, " ") == "1d 00h" && system_buffs::Countdown(0, " ").empty(),
        "Dock timers separate units and preserve rounding and expiry");
  system_buffs::Cooldowns cooldowns;
  const auto sampled = system_buffs::Cooldowns::Clock::time_point{};
  Check(cooldowns.Begin(21, false, sampled) && cooldowns.Add(11, 0, 10'000'001, false)
            && !cooldowns.Add(11, 1, 30'000'000, false) && cooldowns.Add(12, 2, 35'000'000, false)
            && !cooldowns.Add(0, 3, 1, false) && !cooldowns.Add(13, 4, 0, false)
            && !cooldowns.Add(14, 5, -1, false) && !cooldowns.Add(15, 6, 20'000'000, true)
            && cooldowns.entries.size() == 2,
        "only finite positive timers appear once per ability");
  Check(!cooldowns.Begin(21, true, sampled + 1s) && cooldowns.entries.front().remaining == 1
            && !cooldowns.Begin(21, true, sampled + 2s) && cooldowns.entries.size() == 1
            && cooldowns.entries.front().slot == 2 && cooldowns.entries.front().remaining == 15'000'000
            && !cooldowns.Begin(21, true, sampled + 3500ms) && cooldowns.entries.empty(),
        "targeting counts down each verified timer to its own deadline");
  Check(cooldowns.Begin(21, false, sampled) && cooldowns.Add(11, 0, 50'000'000, false)
            && !cooldowns.Begin(22, true, sampled + 1s) && cooldowns.entries.empty()
            && cooldowns.Begin(22, false, sampled + 2s) && cooldowns.Add(11, 0, 50'000'000, false)
            && !cooldowns.Begin({}, false, sampled + 3s) && cooldowns.entries.empty(),
        "switching ships or losing identity cancels held cooldowns");
  Check(cooldowns.Begin(22, false, sampled) && cooldowns.Add(11, 0, 50'000'000, false)
            && cooldowns.Begin(22, false, sampled + 1s) && cooldowns.entries.empty(),
        "a fresh empty sample clears a cooldown early");
  system_buffs::AbilityLayout placement;
  Check(placement.Height() == 0 && placement.Add(48, 70).x == 0 && placement.Add(48, 48).x == 52
            && placement.Height() == 74 && placement.Add(400, 52).y == 74 && placement.Height() == 130
            && system_buffs::TimerExtent(0, 80) == 48 && system_buffs::TimerExtent(900, 416) == 416,
        "empty, adjacent and wide ability timers reserve only their occupied rows above automatic buffs");
  system_buffs::Display buffs;
  Check(buffs.AddShipBuff({777, 0.2, false, 25}) && !buffs.AddShipBuff({777, 0.2, false, 25})
            && !buffs.AddShipBuff({3592496735, 0.2, false, 25}) && !buffs.AddShipBuff({203039085, 1., false, 10})
            && !buffs.AddShipBuff({778, 0., true, {}}) && buffs.AddShipBuff({779, 0., false, {}}),
        "Manage Ship keeps native effects, excludes expired entries and dedicated tracker duplicates");
  Check(system_timer::Delay(25'000'000, true, true) == 500ms && system_timer::Delay(10'000'000, true, true) == 1s
            && system_timer::Delay(1, true, true) == 16ms && system_timer::Delay(0, false, false) == 1s,
        "countdown refreshes at second boundaries and uses a fallback on missing signals");
  for (bool mirror : {false, true}) {
    int checks = 0;
    for (auto t = 0ms; t < 60s; t += system_timer::Delay(0, mirror, true))
      ++checks;
    Check(checks == (mirror ? 60 : 12), "idle checks over a minute, down from 240");
  }
  toml::table effective;
  const auto  settings = Config::Parse(
      toml::parse(
          "[ui]\nnotify_wave_defense_start=true\nship_buff_tracker=false\n[audio]\nalert_wave_defense_start='alarm'"),
      effective, false);
  Check(settings->ui.notify_wave_defense_start && !settings->ui.ship_buff_tracker && settings->ui.ship_ability_cooldowns
            && settings->audio.alert_wave_defense_start.sound == NotificationSound::kAlarm,
        "Wave and Manage Ship settings");
  const auto hidden = Config::Parse(toml::parse("[ui]\nship_ability_cooldowns=false"), effective, false);
  Check(hidden->ui.ship_buff_tracker && !hidden->ui.ship_ability_cooldowns,
        "ability cooldowns can be hidden independently of active buffs");
}

int main()
{
  SystemHudAlerts();
  HookActivity();
  StoreAndHavenInputs();
  RecycledCardDetails();
  BulkSelectionCopy();
  RefineryPulls();
  PullCooldowns();
  BulkSelectionHistory();
  ClaimMemory();
  ClaimCatalog();
  ClaimStoreEvents();
  ClaimRecovery();
  ClaimMirror();
  ClaimEconomy();
  OfficerPreviewGestures();
  OfficerPreviewControlsSettings();
  OfficerPreviewUiReadiness();
  PrivateMessageAudio();
  PrivateMessageStartup();
  MouseNavigationGestures();
  ShipHints();
  HyperthermicDecay();
  DockTimerObserver();
  PlayerBuffLookup();
  BuffFrameTimings();
  MantisBuffs();
  ChatStartupOptions();
  StringHelpers();
  Timestamps();
  ToastText();
  ShipNames();
  SearchText();
  EventStoreOfferSearch();
  Chords();
  KeyRanges();
  DefaultBindings();
  EventTrackerShortcutBindings();
  Loading();
  AbilityRecoveryPatch();
  DoublePressTimingSettings();
  AllianceGamesResearchSetting();
  MiningTargetOpcSetting();
  MiningPreviewControls();
  LoadingArtworkPolicy();
  HudMenuScaleSettings();
  ExampleSettings();
  NotificationAudio();
  DailyFactionSettings();
  UpstreamSettings();
  FrozenSettingsDefaults();
  PanGlideLimits();
  StreamerPrivacySettings();
  DiplomacyIconSettings();
  AllianceDiplomacyIcons();
  RenamedSettings();
  ParseDoesNotActivateSettings();
  LegacySyncTargets();
  Matching();
  if (failures)
    return EXIT_FAILURE;
  std::cout << "mod logic tests passed\n";
  return EXIT_SUCCESS;
}

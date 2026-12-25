#include "settings/native_text_entry.h"
#include "settings/shortcut_capture_guard.h"
#include "settings/tracker_appearance.h"
#include "settings/value_settings.h"
#include <charconv>
#include <cstdlib>
#include <iostream>
#include <limits>

namespace
{
void Check(bool value, const char* message)
{
  if (!value) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(1);
  }
}
bool Integer(std::string_view text, int& value)
{
  const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
  return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}
} // namespace

int main()
{
  using namespace mod_settings;
  TextEntrySession     session;
  int                  live = 7, writes = 0, saves = 0, cancels = 0, commits = 0;
  bool                 page_current = true;
  ValueDefinition<int> definition{"integer", "Exact integer", [&] { return ValueReadResult<int>::Known(live, 1); },
                                  [&](int desired, uint64_t) {
                                    ++writes;
                                    live = desired;
                                    return ApplyResult::Applied;
                                  }};
  definition.persist = [&](int) { ++saves; };
  ValueSetting<int> setting(std::move(definition));
  const auto        request = [&] {
    const auto observed = setting.Observe();
    return TextEntryRequest{.title = "Exact integer",
                            .value = std::to_string(live),
                            .validate =
                                [](std::string_view text) {
                                  int value = 0;
                                  return Integer(text, value) ? std::string{} : "Enter a whole integer in range.";
                                },
                            .commit =
                                [&, observed](std::string_view text) {
                                  ++commits;
                                  int value = 0;
                                  if (!Integer(text, value))
                                    return false;
                                  const auto result = setting.SetFromUser(value, observed).outcome;
                                  return result == Outcome::AppliedVerified || result == Outcome::Unchanged;
                                },
                            .cancel = [&] { ++cancels; }};
  };
  const auto first = session.Open(request(), [&] { return page_current; });
  Check(first && session.Current(first) && session.Value() == "7", "opening captures the exact current display value");
  Check(session.Validate() && writes == 0 && saves == 0 && commits == 0, "validation/rendering does not write or save");
  for (const auto* invalid : {"4.5", "2147483648", "5 trailing", ""}) {
    session.Draft(invalid);
    Check(session.Apply() == TextEntrySession::Result::Invalid && session.Value() == invalid,
          "invalid exact input stays unchanged and open");
  }
  Check(live == 7 && writes == 0 && saves == 0 && commits == 0, "invalid drafts never reach the canonical setter");
  session.Draft(std::to_string(std::numeric_limits<int>::max()));
  Check(session.Apply() == TextEntrySession::Result::Applied && live == std::numeric_limits<int>::max() && writes == 1
            && saves == 1 && commits == 1 && !session.Active(),
        "one explicit commit preserves the full integer range and saves the canonical model exactly once");
  Check(session.Apply() == TextEntrySession::Result::Stale && commits == 1,
        "duplicate Apply cannot commit a closed request");

  const auto stale = session.Open(request(), [&] { return page_current; });
  session.Draft("8");
  live = 9;
  Check(session.Apply() == TextEntrySession::Result::Rejected && session.Current(stale) && session.Value() == "8"
            && live == 9 && saves == 1,
        "an external setting change rejects a stale snapshot without changing the field or retrying a write");
  page_current                = false;
  const auto previous_commits = commits;
  Check(session.Apply() == TextEntrySession::Result::Invalid && commits == previous_commits,
        "a departed native page cannot invoke the old request's commit");
  session.Cancel();
  session.Cancel();
  Check(cancels == 1 && !session.Active(), "Back/Escape/owner cleanup cancels once");
  page_current = true;

  const auto readonly = session.Open({.title     = "Details",
                                      .value     = "kept",
                                      .commit    = [](std::string_view text) { return text == "kept"; },
                                      .read_only = true},
                                     [] { return true; });
  session.Draft("changed");
  Check(session.Current(readonly) && session.Value() == "kept" && session.Apply() == TextEntrySession::Result::Applied,
        "read-only confirmation fields do not acquire a replacement draft");

  int reentrant_commits = 0;
  session.Open({.title = "Reentry",
                .value = "x",
                .commit =
                    [&](std::string_view) {
                      ++reentrant_commits;
                      Check(session.Apply() == TextEntrySession::Result::Busy,
                            "a commit cannot recursively submit itself");
                      return true;
                    }},
               [] { return true; });
  Check(session.Apply() == TextEntrySession::Result::Applied && reentrant_commits == 1,
        "reentrant callbacks retain exactly one explicit commit");

  TextEntrySession::Token replacement = 0;
  session.Open({.title = "Old",
                .value = "old",
                .commit =
                    [&](std::string_view) {
                      session.Cancel();
                      replacement = session.Open(
                          {.title = "New", .value = "new", .commit = [](std::string_view) { return false; }},
                          [] { return true; });
                      return true;
                    }},
               [] { return true; });
  Check(session.Apply() == TextEntrySession::Result::Applied && session.Current(replacement)
            && session.Value() == "new",
        "an old successful callback cannot close a replacement request opened during reentry");
  session.Cancel();
  int        observations = 0;
  const auto revoked      = session.Open(request(), [&] {
    if (++observations == 3)
      session.Cancel();
    return true;
  });
  Check(revoked && session.Apply() == TextEntrySession::Result::Stale && commits == previous_commits,
        "reentry during the final ownership check cannot commit a revoked action");

  bool       ready         = false;
  int        confirmations = 0;
  const auto details =
      session.Open({.title    = "Confirm changes",
                    .validate = [&](std::string_view) { return ready ? std::string{} : "Waiting for changes"; },
                    .commit =
                        [&](std::string_view text) {
                          ++confirmations;
                          return text.empty();
                        },
                    .read_only      = true,
                    .apply_label    = "Save",
                    .apply_on_enter = false},
                   [] { return true; });
  session.Draft("ignored");
  Check(session.Current(details) && session.Value().empty() && session.Apply() == TextEntrySession::Result::Invalid
            && !session.Error().empty() && confirmations == 0,
        "read-only dialogs reject premature confirmation without accepting text or closing");
  ready = true;
  Check(session.Validate() && session.Error().empty() && session.Current(details) && confirmations == 0,
        "read-only validation can recover without a text edit or an implicit commit");
  Check(session.Apply() == TextEntrySession::Result::Applied && !session.Active()
            && session.Apply() == TextEntrySession::Result::Stale && confirmations == 1,
        "only explicit confirmation commits the read-only request, exactly once");

  auto appearance = request();
  Check(!KeepTextEntryOnBlur(appearance, TextEntryStage::Opening)
            && !KeepTextEntryOnBlur(appearance, TextEntryStage::Active),
        "ordinary text editors still cancel on focus loss");
  appearance.tracker = std::make_shared<TrackerAppearance>();
  {
    TrackerControls controls;
    auto&           draft = *appearance.tracker;
    draft.style           = EventTrackerStyle::kGrouped;
    draft.skin            = EventTrackerSkin::kGreen;
    Check(controls.Navigate(draft, "StyleNext") && draft.style == EventTrackerStyle::kCards
              && draft.pips == EventTrackerPips::kEqual,
          "Cards is one step from Grouped and starts with equal pips");
    using Tab = TrackerControls::Tab;
    for (size_t i = 0; i < TrackerControls::styles.size(); ++i) {
      auto sample          = draft;
      sample.style         = EventTrackerStyle(i);
      sample.rows          = 7;
      sample.next_position = EventTrackerNext::kTop;
      TrackerControls pages;
      Check(pages.Navigate(sample, "Pages") && pages.tab == Tab::Pages && pages.Navigate(sample, "StyleNext")
                && pages.tab == Tab::Pages && sample.rows == 7 && sample.next_position == EventTrackerNext::kTop,
            "Pages is available for every style and preserves paging while changing style");
    }
    {
      auto       sample   = draft;
      const auto deadline = [](size_t i) { return i / 3 + 1; };
      sample.style        = EventTrackerStyle::kDetailed;
      sample.rows         = 10;
      auto page           = sample.SamplePage(14, 436, {}, 0, false, deadline);
      Check(page.first == 0 && page.count == 10, "manual preview shows the full saved limit");
      page                 = sample.SamplePage(14, 436, page, 10, true, deadline);
      sample.next_position = EventTrackerNext::kTop;
      page                 = sample.SamplePage(14, 436, page, 10, false, deadline);
      Check(page.first == 10 && page.count == 4, "moving Next keeps the short final sample page");
      page = sample.SamplePage(14, 436, page, 10, true, deadline);
      Check(page.first == 0, "sample Next wraps back to the first page");
      page        = sample.SamplePage(14, 436, page, 10, true, deadline);
      sample.rows = 0;
      page        = sample.SamplePage(14, 436, page, 10, false, deadline);
      Check(page.first == 0 && page.count == 5, "selecting Auto returns to the first page and fits the pane");
      const auto first_height = page.tallest;
      page                    = sample.SamplePage(14, 436, page, 0, true, deadline);
      page                    = sample.SamplePage(14, 436, page, 0, true, deadline);
      Check(first_height > 0 && first_height <= 436 && page.count == 4 && page.tallest == first_height,
            "Auto ignores an unsuccessful trial without Next and keeps the full frame on the short page");
    }
    for (auto position : {EventTrackerNext::kTop, EventTrackerNext::kBottom}) {
      auto sample          = draft;
      sample.style         = EventTrackerStyle::kCompact;
      sample.rows          = 10;
      sample.next_position = position;
      const auto ends      = [](size_t i) { return i < 3 ? size_t(1) : i + 1; };
      const auto first     = sample.SamplePage(14, 436, {}, 0, false, ends);
      const auto last      = sample.SamplePage(14, 436, first, 10, true, ends);
      Check(first.tallest == 10 * 52 + 2 * event_tracker::kPadding + event_tracker::kFooterHeight && last.count == 4
                && last.tallest == first.tallest,
            "Compact keeps the ten-entry frame and zoom when Next shows entries 11-14");

      sample.style          = EventTrackerStyle::kCards;
      sample.rows           = 3;
      const auto shared     = sample.SamplePage(7, 436, {}, 0, false, ends);
      const auto separate   = sample.SamplePage(7, 436, shared, 3, true, ends);
      const auto short_page = sample.SamplePage(7, 436, separate, 3, true, ends);
      Check(shared.tallest
                    == 3 * (46 + event_tracker::ClockSpace(sample.style)) + 2 * event_tracker::kPadding
                           + event_tracker::kFooterHeight
                && separate.tallest == shared.tallest && short_page.tallest == shared.tallest,
            "the tallest timer group can be on a later page and sets the frame for every card page");
    }
    Check(TrackerControls::Visible(draft, Tab::Layout) && !draft.HasArtwork() && controls.tab == Tab::Layout,
          "Green Cards opens on Layout with the regular controls");
    auto labels  = draft.labels;
    auto strip   = draft.strip;
    bool rounded = draft.rounded;
    event_tracker::ApplyCardDesign(draft.style, labels, strip, rounded);
    Check(labels == EventTrackerLabels::kText && strip == EventTrackerStrip::kLine && rounded,
          "Green uses the saved labels, countdown and corners");
    Check(controls.Navigate(draft, "StyleNext") && draft.style == EventTrackerStyle::kPhD && controls.tab == Tab::Layout
              && !draft.phd_filled,
          "PhD opens Layout with the thin rail by default");
    event_tracker::ApplyCardDesign(draft.style, labels, strip, rounded);
    Check(labels == EventTrackerLabels::kStripe && strip == EventTrackerStrip::kBand && !rounded
              && draft.labels == EventTrackerLabels::kText && draft.strip == EventTrackerStrip::kLine && draft.rounded,
          "PhD keeps its fixed flags and band without overwriting Green");
    draft.phd_filled = true;
    Check(controls.Navigate(draft, "SkinNext") && draft.skin == EventTrackerSkin::kPicard
              && controls.Navigate(draft, "SkinNext") && draft.skin == EventTrackerSkin::kDefault
              && controls.Navigate(draft, "Skin") && controls.Navigate(draft, "MJ_Hat") && draft.HasArtwork()
              && TrackerControls::Visible(draft, Tab::Layout) && draft.style == EventTrackerStyle::kPhD
              && controls.Navigate(draft, "SkinNext") && draft.skin == EventTrackerSkin::kGreen && draft.phd_filled,
          "changing palettes preserves the filled rail");
    Check(controls.tab == Tab::Layout && controls.Navigate(draft, "Progress") && controls.tab == Tab::Progress
              && draft.SharedProgress() == EventTrackerTaskProgress::kBar
              && draft.daily_progress == EventTrackerTaskProgress::kBar
              && draft.at_progress == EventTrackerTaskProgress::kBar,
          "Progress starts with a shared bar setting");
    for (auto style : {EventTrackerStyle::kCards, EventTrackerStyle::kPhD, EventTrackerStyle::kPhDClassic}) {
      auto sample  = draft;
      sample.style = style;
      sample.pips  = EventTrackerPips::kProportional;
      Check(sample.ShowMilestoneWidths(), "Bar offers milestone widths in each card style");
      sample.SetProgress(EventTrackerTaskProgress::kCount);
      const event_tracker::CardProgress counts{sample.pips, sample.daily_progress, sample.at_progress};
      Check(!sample.ShowMilestoneWidths() && counts.SharedMode() == EventTrackerTaskProgress::kCount
                && !counts.For("BP", 3, 4, 12000).count && !counts.For("DAILY", 75, 125, 0).count
                && !counts.For("AT", 1304, 5216, 0).count
                && !counts.For(event_leaderboard::Placement{26, 520600, 490000}).count,
            "Count hides segment controls and replaces bars throughout the sample");
      sample.SetProgress(EventTrackerTaskProgress::kBar);
      Check(sample.ShowMilestoneWidths() && sample.pips == EventTrackerPips::kProportional,
            "Bar restores the saved segment widths after Count");
      sample.pips = EventTrackerPips::kFraction;
      Check(!sample.SharedProgress() && !sample.ShowMilestoneWidths(),
            "a legacy milestone fraction with task bars has no shared selection");
      sample.SetProgress(EventTrackerTaskProgress::kBar);
      Check(sample.ShowMilestoneWidths() && sample.pips == EventTrackerPips::kEqual,
            "selecting Bar replaces a legacy fraction with equal segments");
    }
    draft.pips           = EventTrackerPips::kProportional;
    draft.daily_progress = EventTrackerTaskProgress::kCount;
    Check(controls.Navigate(draft, "Panel") && controls.Navigate(draft, "StylePrev")
              && draft.style == EventTrackerStyle::kCards && TrackerControls::Visible(draft, Tab::Layout)
              && controls.Navigate(draft, "Style") && controls.Navigate(draft, "PhD")
              && draft.style == EventTrackerStyle::kPhD && controls.tab == Tab::Panel
              && controls.Navigate(draft, "Skin") && !controls.Navigate(draft, "PhD")
              && draft.skin == EventTrackerSkin::kGreen && draft.labels == EventTrackerLabels::kText
              && draft.strip == EventTrackerStrip::kLine && draft.rounded,
          "PhD is only a style and keeps the regular Cards layout choices");
    Check(controls.Navigate(draft, "Style") && controls.Navigate(draft, "Grouped") && !controls.Dismiss()
              && draft.style == EventTrackerStyle::kGrouped && controls.Navigate(draft, "StyleNext")
              && controls.Navigate(draft, "Layout") && controls.tab == Tab::Layout
              && controls.Navigate(draft, "Progress") && controls.tab == Tab::Progress
              && draft.pips == EventTrackerPips::kProportional
              && draft.daily_progress == EventTrackerTaskProgress::kCount
              && draft.at_progress == EventTrackerTaskProgress::kBar,
          "Green exposes Layout again and switching tabs preserves progress choices");
    Check(!draft.SharedProgress(), "a legacy mixed configuration has no shared selection");
    for (auto mode : {EventTrackerTaskProgress::kCount, EventTrackerTaskProgress::kBar}) {
      draft.SetProgress(mode);
      Check(draft.SharedProgress() == mode && draft.daily_progress == mode && draft.at_progress == mode
                && draft.pips == EventTrackerPips::kProportional,
            "a shared selection preserves milestone widths");
    }
    Check(controls.Navigate(draft, "Skin") && controls.Dismiss() && !controls.Dismiss()
              && !controls.Navigate(draft, "MJ_Hat") && draft.skin == EventTrackerSkin::kGreen,
          "Escape dismisses only an open picker and hidden options cannot change the draft");
    Check(controls.Navigate(draft, "StyleNext") && draft.style == EventTrackerStyle::kPhD
              && controls.Navigate(draft, "Layout") && controls.Navigate(draft, "Style")
              && controls.Navigate(draft, "PhD Classic") && draft.style == EventTrackerStyle::kPhDClassic
              && !TrackerControls::Visible(draft, Tab::Layout) && controls.tab == Tab::Progress
              && controls.Navigate(draft, "StyleNext") && draft.style == EventTrackerStyle::kCompact
              && controls.Navigate(draft, "StylePrev") && draft.style == EventTrackerStyle::kPhDClassic
              && controls.Navigate(draft, "StylePrev") && draft.style == EventTrackerStyle::kPhD && draft.phd_filled
              && controls.Navigate(draft, "StylePrev") && draft.style == EventTrackerStyle::kCards
              && controls.Navigate(draft, "Skin") && controls.Navigate(draft, "MJ_Hat")
              && draft.skin == EventTrackerSkin::kMjHat && draft.HasArtwork()
              && TrackerControls::Visible(draft, Tab::Layout),
          "both pickers allow direct choice and wraparound");
  }
  Check(KeepTextEntryOnBlur(appearance, TextEntryStage::Opening),
        "a screenshot during native dialog loading does not abandon the tracker preview");
  ShortcutCaptureGuard capture;
  const auto           owner   = capture.Claim();
  const auto           preview = session.Open(appearance, [&] { return page_current; });
  appearance.tracker->opacity  = 42;
  Check(preview && KeepTextEntryOnBlur(*session.Request(), TextEntryStage::Active) && capture.Pause(owner),
        "the tracker can pause after losing focus without releasing input ownership");
  Check(capture.BeforeDispatch(true, true) && !capture.Ready(owner) && capture.BeforeDispatch(true, false)
            && !capture.Ready(owner),
        "a held click and its release on refocus cannot activate a dialog control or underlying shortcut");
  Check(capture.BeforeDispatch(true, false) && capture.Ready(owner) && session.Current(preview)
            && session.Request()->tracker->opacity == 42,
        "the original tracker preview resumes after a focused input-free frame");
  page_current = false;
  Check(session.Apply() == TextEntrySession::Result::Invalid && commits == previous_commits,
        "retaining the tracker draft does not bypass page ownership");
  session.Cancel();
  std::cout << "PASS native text-entry request ownership, exact validation, canonical commit and cancellation\n";
}

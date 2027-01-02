// Local fixture: zig c++ -std=c++23 -Isrc/mod tests/event_follow_test.cc -o event_follow_test
#include "features/event_follow.h"
#include "features/event_meta.h"
#include "features/event_milestones.h"
#include "features/event_tracker_background.h"
#include "features/event_tracker_fold.h"
#include "features/event_tracker_startup.h"
#include "features/event_tracker_style.h"
#include "features/idle_search.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>

static void CheckDetailFollow()
{
  using namespace event_follow;
  const auto wide = PlaceDetail(3440, 1440, 128, 38, 896);
  assert(wide && wide->x > 1024 && wide->y == 38);
  const auto narrow = PlaceDetail(1280, 720, 128, 38, 896);
  assert(narrow && narrow->x == 128 && narrow->y - DetailPosition::height / 2 > 76);
  assert(!PlaceDetail(1280, 720, 128, 38, 0) && !PlaceDetail(300, 720, 128, 38, 200));

  const DetailRound shown{"event", 100, 300, -42};
  assert(shown.Current(-42, 100, {}) && shown.Current(0, 299, {}));
  assert(!shown.Current(42, 200, {}) && !shown.Current(-42, 99, {}) && !shown.Current(-42, 300, {}));
  std::array<Round, 1> rounds{{{"event", 100, {}, {}}}};
  rounds[0].row.end        = 300;
  rounds[0].row.details_id = -42;
  assert(shown.Current(-42, 200, rounds));
  rounds[0].row.details_id = 42;
  assert(!shown.Current(-42, 200, rounds));
  rounds[0].row.details_id = -42;
  rounds[0].row.end        = 301;
  assert(!shown.Current(-42, 200, rounds));
  rounds[0].start = 101;
  assert(!shown.Current(-42, 200, rounds));
  rounds[0].start = 99;
  assert(shown.Current(-42, 200, rounds));
  auto next = shown;
  next.start++;
  assert(next != shown);
  next           = shown;
  next.native_id = 42;
  assert(next != shown);
}

static void CheckTrackerFold()
{
  using namespace event_tracker;
  using Style         = EventTrackerStyle;
  using Next          = EventTrackerNext;
  constexpr auto phd  = Style::kPhD;
  constexpr auto none = [](size_t) { return 0; };
  static_assert(NextPosition(phd, Next::kBottom) == Next::kTop);
  static_assert(NextPosition(Style::kCards, Next::kBottom) == Next::kBottom);
  constexpr float first = 2 * kPadding + kPhDHeaderSpace + kPhDRow;
  static_assert(!FitPage(phd, 0, 1, first - .1f, 0, none).count);
  static_assert(FitPage(phd, 0, 1, first, 0, none).count == 1);
  const auto all  = FitPage(phd, 0, 11, 1000, 0, none);
  const auto full = FitPage(phd, 10, 11, 1000, 0, none);
  const auto last = FitPage(phd, 10, 11, 1000, full.Next(11), none);
  assert(HeaderText(all, 11) == "11 events" && HeaderText(full, 11) == "1–10 of 11 events");
  assert(HeaderText(last, 11) == "11–11 of 11 events" && last.Next(11) == 0 && last.tallest == full.tallest);
  assert(HeaderText(FitPage(phd, 0, 1, 1000, 0, none), 1) == "1 event");
  FoldState                          state;
  const FoldState::Clock::time_point now{};
  const auto                         half = FoldState::duration / 2;
  state.Toggle(now);
  const float mid = state.Amount(now + half);
  assert(state.collapsed && state.Amount(now) == 0 && mid > .5f && state.Amount(now + half * 2) == 1);
  state.Toggle(now + half * 2);
  assert(!state.collapsed && state.Amount(now + half * 3) == mid && state.Amount(now + half * 4) == 0);
  for (auto width : {float(kPhDBody), kWidth}) {
    const auto tab = FoldTab(width), hit = FoldHit(width);
    const auto end = ArrangeFold(1, width, 500, 80);
    assert(std::abs(end.clip.x - tab.x) < .01f && std::abs(end.clip.height - tab.height) < .01f);
    assert(hit.x > width && hit.x + hit.width <= tab.x + tab.width);
    assert(std::abs(tab.x + tab.width / 2 - (width + 28 * kPhDScale)) < .01f);
    assert(end.panel_alpha == 0 && end.tab_alpha == 1 && end.tab_scale == 1);
    const auto start = ArrangeFold(0, width, 500, 80);
    assert(start.clip.x == -80 && start.clip.height == 500 && start.tab_alpha == 0);
  }
  for (auto skin :
       {EventTrackerSkin::kDefault, EventTrackerSkin::kMjHat, EventTrackerSkin::kGreen, EventTrackerSkin::kPicard}) {
    for (auto piece : {FoldArt::Panel, FoldArt::Tab, FoldArt::Header, FoldArt::HeaderNext, FoldArt::Chevron,
                       FoldArt::ThinEdge, FoldArt::ThinLabel, FoldArt::FilledLabel, FoldArt::FilledLine}) {
      const auto size   = FoldSize(piece);
      const auto pixels = FoldPixels(piece, skin);
      assert(pixels.size() == size_t(size.width * size.height * 16));
      const auto at = [&](int x, int y, int channel) {
        return pixels[4 * ((2 * (size.height - y) - 1) * 2 * size.width + 2 * x) + channel];
      };
      if (piece == FoldArt::Panel)
        assert(at(0, 58, 3) == 0 && at(196, 58, 3) == 255 && at(196, 58, 0) == 0xde);
      if (piece == FoldArt::Tab)
        assert(at(30, 16, 0) == 0xb0 && at(30, 46, 0) == 0xee && at(0, 0, 3) == 0);
      if (piece == FoldArt::ThinEdge || piece == FoldArt::FilledLabel)
        assert(at(0, 0, 3) == 0 && at(0, 8, 3) == 255);
      if (piece == FoldArt::ThinLabel)
        assert(at(0, 0, 3) == 0 && at(4, 0, 3) == 255);
      if (piece == FoldArt::FilledLine)
        assert(at(0, 5, 3) && at(328, 1, 3) && !at(328, 2, 3));
      if (piece == FoldArt::Header || piece == FoldArt::HeaderNext) {
        const auto colors = PhDColors(skin);
        const auto bar    = piece == FoldArt::Header ? colors.bar : colors.timer;
        assert(at(360, 10, 0) == (bar >> 16) && at(392, 10, 3) == 0 && at(399, 12, 3) == 255);
        if (piece == FoldArt::HeaderNext) {
          // at() samples a quarter design unit into each column of the 2x artwork.
          const int left = static_cast<int>(std::ceil(kPhDNext.x / kPhDScale - .25f));
          assert(at(left - 1, 10, 3) == PixelByte(.66f) && at(left, 10, 0) == (colors.timer >> 16));
          assert(at(390, 10, 3) == 255 && at(391, 10, 3) == 0);
        }
        assert(at(0, 0, 3) == 0 && at(61, 40, 3) == 255 && at(61, 41, 3) == PixelByte(.66f));
      }
    }
  }
}

static void CheckLastSeen()
{
  using namespace event_follow;
  const auto                     launch = Day{std::chrono::year{2026} / 12 / 31};
  const auto                     later  = launch + std::chrono::days{1};
  LastSeen                       seen;
  const std::vector<std::string> picks{"archived", "active", "daily:goal"};
  assert(seen.Sync(picks, launch, true));
  assert(!seen.Sync(picks, later, true));
  assert(seen.dates.at("archived").day == launch);
  assert(!seen.Observe("unfollowed", later));
  assert(seen.Observe("active", launch)); // Confirm the estimate even if a different launch won the initial write.
  assert(!seen.Observe("active", launch));
  // A delayed score can still date a saved pick after the startup cache checks have stopped.
  assert(NeedsUnboundSighting(seen, {}, "daily:goal", 2, later));
  Round prior{"daily:goal", 1, {}, {}};
  assert(NeedsUnboundSighting(seen, {&prior, 1}, "daily:goal", 2, later));
  assert(NeedsUnboundSighting(seen, {&prior, 1}, "active", 2, later));
  assert(!NeedsUnboundSighting(seen, {}, "unfollowed", 2, later));
  prior.start = 3;
  assert(!NeedsUnboundSighting(seen, {&prior, 1}, "daily:goal", 2, later));
  assert(seen.Observe("daily:goal", later));
  assert(!NeedsUnboundSighting(seen, {}, "daily:goal", 2, later));
  for (const auto category : {-1, 1, 2, 19})
    assert(!ActiveMilestoneSighting(category, 10, 20, 15));
  assert(ActiveMilestoneSighting(0, 10, 20, 10) && ActiveMilestoneSighting(6, 10, 20, 19));
  assert(!ActiveMilestoneSighting(0, 10, 20, 9) && !ActiveMilestoneSighting(0, 10, 20, 20));
  // A nested card without a title can date a pick, unless a newer occurrence already owns the row.
  prior.id = "active";
  assert(!NeedsUnboundSighting(seen, {&prior, 1}, "active", 2, later));
  assert(NeedsUnboundSighting(seen, {}, "active", 2, later) && ActiveMilestoneSighting(0, 2, 20, 15));
  assert(seen.Observe("active", later));
  assert(!seen.Observe("daily:goal", launch));
  assert(seen.Sync({"archived", "daily:goal", "pass"}, later, false));
  assert(!seen.dates.contains("active") && seen.dates.at("archived").day == launch);
  assert(seen.dates.at("daily:goal").day == later && !seen.Observe("pass", later));
  seen.Sync({}, later, false);
  assert(seen.dates.empty());
}

static void CheckRowShortcuts()
{
  using namespace event_follow;
  using enum RowAction;
  assert(RowShortcut(false, false, false) == None);
  assert(RowShortcut(true, false, false) == Scoring);
  assert(RowShortcut(false, true, false) == Open);
  assert(RowShortcut(true, true, false) == None);
  assert(RowShortcut(false, true, true) == None);
  assert(RowShortcut(true, false, true) == None);

  // A Toggle may arrive after the player releases Alt or starts another click.
  // Only the modifier held through mouse-up can own that delayed event.
  RowGesture gesture;
  assert(gesture.Read(Open, false) == None);
  assert(gesture.Read(Open, true) == Open);
  assert(gesture.Read(None, false) == Open);
  assert(gesture.Read(None, false) == None);
  assert(gesture.Read(Scoring, false) == None);
  assert(gesture.Read(Scoring, true) == Scoring);
  assert(gesture.Read(Open, false) == Scoring);
  assert(gesture.Read(Scoring, true) == None);
  assert(gesture.Read(Scoring, false) == None);

  const auto now = Clock::time_point{};
  const auto end = now + std::chrono::seconds(5);
  Item       item{"event", 10, true, false, "Same title", {}, end};
  item.end               = 20;
  item.deadlines.scoring = end;
  HudRow row{item.Row(), item.id, item.start};
  assert(row.Supports(Scoring, now) && !row.Supports(Open, now));
  item.details_id = -42;
  row             = {item.Row(), item.id, item.start};
  assert(row.Supports(Open, now) && !row.Supports(None, now));
  auto changed       = row;
  changed.details_id = 123;
  assert(!changed.SameEvent(row));
  auto conflict       = item;
  conflict.details_id = 123;
  Preview ambiguous;
  ambiguous.Include(item);
  ambiguous.Include(conflict);
  ambiguous.Finish();
  assert(ambiguous.items.empty() && ambiguous.unavailable == 1);
  // A missing ID must not join two contradictory copies, regardless of bucket order.
  std::array<int64_t, 3> ids{-42, 0, 123};
  do {
    Preview mixed;
    for (auto id : ids) {
      auto copy       = item;
      copy.details_id = id;
      mixed.Include(copy);
    }
    mixed.Finish();
    assert(mixed.items.empty() && mixed.unavailable == 1);
  } while (std::next_permutation(ids.begin(), ids.end()));
  Choices saved;
  assert(!Apply(Preview{{item}}, Preview{{conflict}}, {Action::Toggle, 0}, 10, saved));
  conflict.details_id = 0;
  assert(!Apply(Preview{{item}}, Preview{{conflict}}, {Action::Toggle, 0}, 10, saved));
  assert(saved.ids.empty());
  changed      = row;
  changed.type = "AMS";
  assert(!changed.SameEvent(row) && changed.Supports(Open, now));
  changed.type = "BP";
  assert(changed.Supports(Open, now) && changed.Supports(Scoring, now) && !changed.Supports(Open, end));
  assert(DetailsCategory(0) && DetailsCategory(6) && DetailsCategory(26));
  for (auto category : {-1, 1, 2, 5, 19, 25, 27, 100})
    assert(!DetailsCategory(category));
  for (auto label : {"DAILY", "PASS", "TRACK", "—"}) {
    changed.type = label;
    assert(!changed.Supports(Open, now));
  }
  row.reward          = FinalReward::Ready;
  row.schedule_expiry = end + std::chrono::hours(1);
  assert(!row.Supports(Open, end) && row.Supports(Scoring, end));
  row.scoring_deadline.reset();
  assert(!row.Supports(Open, now));
  row.id = "daily:event";
  assert(!row.Supports(Scoring, now));
}

static void CheckPhD()
{
  using namespace event_tracker;
  constexpr auto phd   = EventTrackerStyle::kPhD;
  constexpr auto green = EventTrackerSkin::kGreen;
  constexpr auto band  = EventTrackerStrip::kBand;
  constexpr auto tag   = ArrangeGroupTag(EventTrackerLabels::kStripe, phd);
  constexpr auto close = [](float a, float b) { return std::abs(a - b) < .001f; };
  static_assert(IsCardStyle(phd) && IsGrouped(phd) && !IsCardStyle(EventTrackerStyle::kGrouped));
  static_assert(FitPage(phd, 3, 3, 230, 0, [](size_t i) { return i + 1; }).count == 2);
  static_assert(FitPage(EventTrackerStyle::kCards, 3, 3, 230, 0, [](size_t i) { return i + 1; }).count == 3);
  constexpr auto classic = EventTrackerStyle::kPhDClassic;
  static_assert(IsPhD(classic) && IsGrouped(classic) && IsCardStyle(classic));
  static_assert(NextPosition(classic, EventTrackerNext::kBottom) == EventTrackerNext::kTop);
  static_assert(ClockSpace(classic) == ClockSpace(phd));
  for (auto style : {phd, classic}) {
    const auto timer = Arrange(style, false, false, 0, true, kPipWidth, band).timer;
    assert(kPhDNext.x == timer.x && kPhDNext.width == timer.width);
  }
  static_assert(PhDColors(green).elapsed == 0x13241e && FlagColors("SLB", classic).deep == 0x2bbca7);
  static_assert(PhDElapsedAlpha(0) == 0 && PhDElapsedAlpha(50) == .48f && PhDElapsedAlpha(100) == .96f);
  static_assert(PhDElapsedAlpha(-1) == 0 && PhDElapsedAlpha(101) == PhDElapsedAlpha(100));
  const auto pixels = PhDFramePixels(green);
  const auto old    = PhDFramePixels(green, PhDFoot::Classic);
  assert(!old[4 * 8 + 3] && pixels[4 * 8 + 3] == 255);
  for (auto piece : {FoldArt::Header, FoldArt::HeaderNext}) {
    const auto size   = FoldSize(piece);
    const auto corner = 4 * ((size.height * 2 - 1) * size.width * 2 + 16) + 3;
    assert(!FoldPixels(piece, green, true)[corner] && FoldPixels(piece, green)[corner] == 255);
  }
  const auto panel  = PhDPanelPixels(green, true);
  constexpr auto picard = PhDColors(EventTrackerSkin::kPicard);
  static_assert(picard.background == PhDColors(green).background && picard.elapsed == 0x111419 && picard.bar == 0x646b83
                && picard.accent == 0xe7442a);
  static_assert(FlagColors("ALB").solid == FlagColors("XALB").solid && FlagColors("XSLB").solid == 0x175a50);
  for (auto skin : {EventTrackerSkin::kDefault, EventTrackerSkin::kMjHat, green, EventTrackerSkin::kPicard}) {
    const auto palette = PhDColors(skin);
    const auto frame   = PhDFramePixels(skin);
    const auto solid   = PhDFramePixels(skin, PhDFoot::Filled);
    assert(solid[4 * (25 * kPhDWidth + 61) + 3] == 255 && solid[4 * (26 * kPhDWidth + 61) + 3] == 0);
    assert(solid[4 * kPhDFilledRunStart] == (palette.bar >> 16) && !solid[4 * (kPhDFilledRunStart + 1) + 3]);
    const auto art     = PhDPanelPixels(skin, true);
    assert((frame == pixels) == (skin == green) && (art == panel) == (skin == green));
    assert(frame[4 * kPhDRunStart] == (palette.bar >> 16));
    for (size_t i = 3; i < frame.size(); i += 4)
      assert(frame[i] == pixels[i]);
    for (size_t i = 3; i < art.size(); i += 4)
      assert(art[i] == panel[i]);
  }
  assert(pixels.size() == kPhDWidth * kPhDElbow * 4);
  const auto alpha = [&](int col, int row) { return pixels[4 * (row * kPhDWidth + col) + 3]; };
  assert(!alpha(0, 0) && alpha(18, 0) == 255 && alpha(kPhDRunStart, 0) == 255 && !alpha(kPhDRunStart + 1, 0));
  assert(alpha(3, 33) == 255 && !alpha(4, 33) && alpha(6, 19) == 255 && !alpha(13, 20));
  assert(!alpha(394, 9) && alpha(395, 9) == 255 && alpha(403, 9) > 245 && !alpha(403, 0));
  for (bool wrap : {false, true}) {
    const auto row   = Arrange(phd, wrap, false, 0, true, kPipWidth, band);
    const auto plain = Arrange(phd, wrap, true, 0, false, kPipWidth, band);
    auto       inset = row;
    auto       label = ArrangeGroupTag(EventTrackerLabels::kStripe, phd, true).text;
    InsetFilledHeading(inset, label);
    assert(close(inset.title.y, 3 * kPhDScale) && inset.title.y == label.y);
    assert(close(inset.count.y - row.count.y, inset.title.y) && inset.count.y == inset.points.y);
    assert(inset.count.y + inset.count.height < plain.height && inset.height == row.height
           && inset.timer.y == row.timer.y);
    const auto rail  = TypeRail(row, true, true, true, green, band, false, {}, phd);
    const auto split = TypeRail(plain, true, true, true, green, band, true, {}, phd);
    assert(tag.edge.x == 0 && rail.x == 0 && close(rail.y, 29 * kPhDScale));
    assert(close(split.y + split.height, plain.height - 4 * kPhDScale));
    assert(close(row.title.x, 69 * kPhDScale) && row.title.x == row.count.x);
    assert(row.points.x + row.points.width < kPhDBody && row.title.width == plain.title.width);
    assert(LeaderboardRank(row.count, phd).x > rail.width);
    assert(close(row.height - plain.height, ClockSpace(phd)));
    assert(close(row.height, row.timer.y + kPhDClock + kPhDGap));
    const auto full = ArrangePhDBand(row.timer, 86400);
    const auto half = ArrangePhDBand(row.timer, 43200);
    const auto block  = ArrangeGroupTag(EventTrackerLabels::kStripe, phd, true);
    const auto filled = TypeRail(row, true, true, true, green, band, false, {}, phd, true);
    const auto run    = ArrangePhDBand(row.timer, 43200, true);
    assert(close(filled.width, 62 * kPhDScale) && close(block.edge.height, filled.y));
    assert(close(block.text.width + 7 * kPhDScale, row.title.x));
    assert(close(filled.y + filled.height + 12 * kPhDScale, row.timer.y));
    assert(close(run.remaining.x, 76 * kPhDScale) && run.time.x == half.time.x && run.time.width == half.time.width);
    assert(close(run.used.width, run.remaining.width)
           && close(run.used.x + run.used.width + 4 * kPhDScale, run.time.x));
    const auto rank = LeaderboardRank(row.count, phd, true);
    assert(close(rank.x + rank.width / 2, filled.width / 2));
    const auto last = ArrangePhDBand(row.timer, 1);
    assert(close(full.frame.y - rail.y - rail.height, 4 * kPhDScale));
    assert(close(full.time.x + full.time.width, kPhDBody));
    assert(close(full.frame.width - kPhDBody, (4 + 9) * kPhDScale));
    assert(close(full.frame.width, kPhDWidth * kPhDScale));
    assert(full.frame.width < kPhDBody + kDrawerInset);
    assert(close(full.frame.y + full.frame.height, row.timer.y + row.timer.height));
    assert(!full.marker.width && !full.used.width && full.remaining.width > 0);
    assert(ArrangePhDBand(row.timer, 150000).remaining.width == full.remaining.width);
    assert(ArrangePhDBand(row.timer, 86399).marker.width > 0);
    assert(close(half.marker.width, full.remaining.width * .025f) && close(half.used.width, half.remaining.width));
    assert(last.marker.x < half.marker.x && last.remaining.width > 0);
    assert(close(last.used.x + last.used.width + 4 * kPhDScale, last.time.x));
    assert(close(last.time.x + last.time.width, kPhDBody));
    for (const auto seconds : {36 * 3600, 13 * 3600 + 18 * 60, 2 * 3600 + 18 * 60, 59 * 60, 1}) {
      const auto clock = ArrangePhDBand(row.timer, seconds).time;
      assert(clock.x == full.time.x && clock.width == kCardTabWidth);
      assert(clock.y == row.timer.y && clock.height == kPhDClock);
    }
    assert(!ArrangePhDBand(plain.timer, 60).remaining.width);
    const auto expired = ArrangePhDBand(row.timer, 0);
    assert(!expired.time.width && !expired.frame.width && !expired.used.width && !expired.marker.width);
  }
}

static void CheckTrackerBackground()
{
  using namespace event_tracker;
  struct Color {
    float r, g, b, a;
  };
  constexpr Color fill{0.055f, 0.094f, 0.071f, 0.96f}, frame{0.275f, 0.459f, 0.337f, 1};
  const auto      tab = TabPixels(EventTrackerStrip::kLine, true);
  assert(tab.size() == kCardTabWidth * int(kCardClock) * 4);
  static_assert(Arrange(EventTrackerStyle::kCards, false, false).timer.width == kCardTabWidth);
  const auto tab_alpha = [&](int x, int y) { return tab[(y * kCardTabWidth + x) * 4 + 3]; };
  assert(tab_alpha(0, 0) == 0 && tab_alpha(0, int(kCardClock) - 1) == 255);
  assert(tab_alpha(kCardTabWidth - 1, 0) == 255);
  assert(tab_alpha(5, 0) > 0 && tab_alpha(5, 0) < 255);
  assert(TabPixels(EventTrackerStrip::kLine, false)[3] == 255);
  for (bool rounded : {false, true}) {
    const auto band = TabPixels(EventTrackerStrip::kBand, rounded);
    assert(band.size() == kPanelPixels * int(kCardClock) * 4);
    const auto alpha = [&](int x, int y) { return band[(y * kPanelPixels + x) * 4 + 3]; };
    for (int y = 0; y < int(kCardClock); ++y) {
      for (int x = 0; x < kCardCap; ++x)
        assert(alpha(x, y) == alpha(kPanelPixels - 1 - x, y));
      assert(alpha(kCardCap, y) == 0 && alpha(kPanelPixels - kCardCap - 1, y) == 0);
      assert(alpha(kBandInset, y) == 255 && alpha(kBandInset + kCardTabWidth - 1, y) == 255);
      assert(alpha(kBandInset + kCardTabWidth, y) == 0 && alpha(kPanelPixels / 2, y) == 0);
    }
    assert(alpha(0, int(kCardClock) / 2) == 255);
    assert(alpha(0, 0) == (rounded ? 0 : 255) && alpha(0, int(kCardClock) - 1) == alpha(0, 0));

    constexpr auto  edge = ArrangeGroupTag(EventTrackerLabels::kStripe).edge;
    constexpr Color sage{0.576f, 0.737f, 0.627f, 1}, amber{1, 0.761f, 0.4f, 1};
    for (auto clock : {sage, amber}) {
      const auto art = GreenBandPixels(rounded, sage, frame, clock);
      for (int y = 0; y < int(kCardClock); ++y) {
        const auto at      = [&](int x, int channel) { return art[(y * kPanelPixels + x) * 4 + channel]; };
        const bool painted = y >= kGreenBandInset && y < kGreenBandInset + kTimerFontSize;
        for (int x = int(edge.x); x < edge.x + edge.width; ++x)
          assert(!at(x, 3));
        // The rounded cap has antialiased coverage at its outermost rows.
        assert((at(int(edge.x) - 1, 3) > 0) == painted);
        assert(at(int(edge.x + edge.width), 3) == (painted ? 255 : 0));
        for (int x = kGreenClockX; x < kGreenClockX + kCardTabWidth; ++x) {
          assert(at(x, 3) == at(kPanelPixels / 2, 3));
          assert(at(x, 3) == (painted ? 255 : 0));
          if (painted)
            assert(at(x, 0) == PixelByte(clock.r) && at(x, 1) == PixelByte(clock.g));
        }
      }
    }
  }
  for (bool border : {false, true}) {
    const auto art = PhDPanelPixels(EventTrackerSkin::kGreen, border);
    assert(art.size() == kPhDArtWidth * kPhDArtHeight * 4);
    const auto alpha = [&](int x, int y) { return art[4 * ((y + 1) * kPhDArtWidth + x) + 3]; };
    assert(alpha(kPhDBaseX, 0) == PixelByte(.92f) && alpha(kPhDBaseX, kPhDGlow - 1) == PixelByte(.66f));
    assert(alpha(kPhDEdgeX, 0) == (border ? PixelByte(.85f) : 0));
    assert(alpha(kPhDEdgeX, kPhDGlow - 1) == 0);
    assert(alpha(kPhDGlowX + kPhDBody / 2, 0) > alpha(kPhDGlowX, 0));
    for (int y = 0; y < kPhDGlow; ++y) {
      assert(alpha(kPhDBaseX, y) == alpha(kPhDBaseX + 1, y));
      assert(alpha(kPhDEdgeX, y) == alpha(kPhDEdgeX - 1, y));
      for (int x = 0; x < kPhDBody; ++x) {
        assert(alpha(kPhDGlowX + x, y) <= alpha(kPhDGlowX + x, y - 1));
        assert(alpha(kPhDGlowX + x, y) == alpha(kPhDGlowX + kPhDBody - 1 - x, y));
      }
    }
  }
  for (bool cards : {false, true}) {
    for (bool border : {false, true}) {
      const auto pixels = BackgroundPixels(fill, frame, cards, border);
      assert(pixels.size() == kPanelPixels * kPanelSampleHeight * 4);
      const auto pixel = [&](int x, int y) {
        const int i = (y * kPanelPixels + x) * 4;
        return std::array{pixels[i], pixels[i + 1], pixels[i + 2], pixels[i + 3]};
      };
      const auto inside = pixel(kPanelPixels / 2, kCardCap);
      assert(inside[0] == 16 && inside[1] == 28 && inside[2] == 21 && inside[3] == 255);
      // The preview's green channel must stay between the backdrop and the full-strength fill.
      const auto green = [&](float slider) { return std::lerp(41.f, float(inside[1]), slider * inside[3] / 255); };
      assert(green(0) == 41 && green(0.5f) == 34.5f && green(1) == 28);
      assert(pixel(0, kCardCap)[1] == (border ? 117 : 28));
      assert(pixel(1, kCardCap) == inside && pixel(kPanelPixels / 2, 1) == inside);
      for (int x = 0; x < kPanelPixels; ++x)
        assert(pixel(x, kCardCap - 1) == pixel(x, kCardCap) && pixel(x, kCardCap) == pixel(x, kCardCap + 1));
      for (int y = 0; y < kCardCap; ++y) {
        for (int x = 0; x < kCardCap; ++x) {
          const auto corner = pixel(x, y);
          assert(corner[3] == (cards ? tab_alpha(x, y) : 255));
          assert(corner == pixel(kPanelPixels - 1 - x, y) && corner == pixel(x, kPanelSampleHeight - 1 - y));
        }
      }
    }
  }
  // A translucent skin retains its intrinsic alpha at full slider strength.
  const auto translucent = BackgroundPixels(Color{1, 0, 0, 0.5f}, Color{0, 0, 1, 0.5f}, false, false);
  assert(translucent[0] == 170 && translucent[2] == 85 && translucent[3] == 191);
}

static void CheckPipProgress()
{
  using namespace event_tracker;
  const Cell count{64, 26, kPipWidth, 20};
  const auto bar = ArrangePip(count, 0, 1);
  assert(bar.x == count.x && bar.width == kPipWidth);
  for (const auto target : {1, 3, 125, 5216}) {
    const auto start = CardPips(true, 0, target);
    const auto done  = CardPips(true, target, target);
    assert(start.count == 1 && !start.earned && start.span == target);
    assert(!PipFill(bar, start.span, target).width);
    assert(done.count == 1 && done.earned == 1 && !ArrangePip(count, done.earned, done.count).width);
  }
  static_assert(!CardPips(true, 1, 0).count && !CardPips(true, 4, 3).count && !CardPips(true, -1, 3).count);
  const auto daily    = CardPips(true, 75, 125);
  const auto alliance = CardPips(true, 1304, 5216);
  assert(PipFill(bar, daily.span, 50).width == 36 && PipFill(bar, alliance.span, 3912).width == 15);
  assert(PipFill(bar, alliance.span, 5215).width == 1 && PipFill(bar, alliance.span, 1).width == kPipWidth - 1);
  assert(CardPips(true, 1, 3).count == 1 && CardPips(false, 1, 3).count == 3);
  // Count hides every progress bar, including single milestones and multi-segment passes.
  constexpr CardProgress bars{};
  constexpr CardProgress counts{.daily = EventTrackerTaskProgress::kCount, .at = EventTrackerTaskProgress::kCount};
  constexpr event_leaderboard::Placement race{9, 1'133'496, 66'504};
  static_assert(bars.For(race).count == 1 && bars.For(race).span == 1'200'000);
  static_assert(!bars.For(event_leaderboard::Placement{9, 1'133'496}).count);
  static_assert(!counts.For(race).count && !counts.For("DAILY", 1, 3, 0).count && !counts.For("AT", 3, 3, 0).count);
  static_assert(!counts.For("SMS", 1, 3, 400).count && !counts.For("AMS", 0, 1, 200).count);
  static_assert(!counts.For("BP", 3, 4, 12000).count && !counts.For("PASS", 1, 1, 100).count);
  static_assert(bars.For("SMS", 1, 3, 400).count == 3 && bars.For("AMS", 0, 1, 200).span == 200);
  // Older mixed settings keep both task preferences and default to a bar for SLBs.
  constexpr CardProgress daily_count{.daily = EventTrackerTaskProgress::kCount};
  constexpr CardProgress at_count{.at = EventTrackerTaskProgress::kCount};
  static_assert(!daily_count.SharedMode() && !at_count.SharedMode());
  static_assert(daily_count.For(race).count == 1 && at_count.For(race).count == 1);
  static_assert(!daily_count.For("DAILY", 1, 3, 0).count && daily_count.For("AT", 1304, 5216, 0).span == 5216);
  static_assert(!at_count.For("AT", 1304, 5216, 0).count && at_count.For("DAILY", 75, 125, 0).span == 125);
  static_assert(!at_count.For("AT", 3, 3, 0).count && at_count.For("SMS", 1, 3, 400).count == 3);
  static_assert(daily_count.For("BP", 3, 4, 12000).count == 4 && daily_count.For("AMS", 0, 1, 200).span == 200);
  constexpr int64_t trivia[] = {200};
  const auto        half     = event_milestones::Measure(trivia, 100.9);
  assert(half && half->milestone_span == 200 && half->points_to_next == 100);
  const auto fill = PipFill(bar, half->milestone_span, half->points_to_next);
  assert(fill.x == bar.x && fill.y == bar.y && fill.height == bar.height && fill.width == bar.width / 2);
  // A last point still outstanding must leave a visible gap, even at very large scores.
  assert(PipFill(bar, INT64_MAX, 1).width == bar.width - 1);
  assert(!PipFill(bar, 200, 200).width && !PipFill(bar, 200, 0).width);
  assert(!PipFill(bar, 0, 1).width && !PipFill(bar, -1, 1).width);
  assert(!PipFill(bar, 200, -1).width && !PipFill(bar, 200, 201).width);
  assert(!PipFill({}, 200, 100).width);

  // The second tier spans 100 to 500, independent of the first and last tiers.
  constexpr int64_t tiers[] = {1000, 500, 100};
  const auto        second  = ArrangePip(count, 1, 3);
  for (const auto points : {100, 200, 300, 400}) {
    const auto score = event_milestones::Measure(tiers, points);
    assert(score && score->reached == 1 && score->milestone_span == 400);
    const auto active = PipFill(second, score->milestone_span, score->points_to_next);
    assert(active.width == second.width * (points - 100) / 400);
  }
  const auto next = event_milestones::Measure(tiers, 500);
  assert(next && next->reached == 2 && next->milestone_span == 500);
  assert(!PipFill(ArrangePip(count, 2, 3), next->milestone_span, next->points_to_next).width);
}

static void CheckProportionalPips()
{
  using namespace event_tracker;
  using event_milestones::Measure;
  using event_milestones::Spans;
  using enum EventTrackerPips;
  // A wider numeric row sets the column width. The bar still ends flush with that column's right edge.
  constexpr Cell    count{64, 26, 164, 20};
  constexpr int64_t tiers[] = {1000, 500, 100};
  constexpr Spans   costs{100, 400, 500};
  const auto        close = [](float a, float b) { return std::abs(a - b) < 0.001f; };
  for (int points : {0, 50, 100, 300, 500, 999, 1000, 1100}) {
    const auto score = Measure(tiers, points);
    assert(score && score->milestone_spans == costs);
    const auto pips  = CardPips(false, score->reached, score->total, score->milestone_span);
    const auto cells = ArrangePips(count, pips, kProportional, score->milestone_spans);
    assert(close(cells[0].width, 5.4f) && close(cells[1].width, 21.6f) && close(cells[2].width, 27.f));
    assert(cells[0].x == count.x + count.width - kPipWidth && !cells[3].width);
    assert(close(cells[0].x + cells[0].width + kPipGap, cells[1].x));
    assert(close(cells[1].x + cells[1].width + kPipGap, cells[2].x));
    assert(close(cells[2].x + cells[2].width, count.x + count.width));
    const auto fill     = PipFill(cells[pips.earned], pips.span, score->points_to_next);
    const auto expected = points == 50 ? 2.7f : points == 300 ? 10.8f : points == 999 ? 26.f : 0.f;
    assert(close(fill.width, expected));
  }

  constexpr auto active = CardPips(false, 1, 3, 400);
  const auto     equal  = ArrangePips(count, active, kEqual, costs);
  for (Spans spans : {Spans{}, Spans{1, 400, 599}, Spans{100, 400, 0}, Spans{100, 400, -1}, Spans{100, 401, 500},
                      Spans{100, 400, 500, 1}, Spans{INT64_MAX, 400, 500}}) {
    const auto cells = ArrangePips(count, active, kProportional, spans);
    for (int i = 0; i < active.count; ++i)
      assert(cells[i].width == 18 && cells[i].x == equal[i].x && cells[i].width == equal[i].width);
  }
  static_assert(ArrangePips(count, CardPips(true, 3, 4), kProportional, costs)[0].width == kPipWidth);
  static_assert(ArrangePips(count, CardPips(false, 0, 1, 12), kProportional, {12})[0].width == kPipWidth);
  // Exactly three units remains legible. Compute the scale without multiplying large costs in integer space.
  static_assert(ArrangePips(count, CardPips(false, 0, 2, 1), kProportional, {1, 18})[0].width == 3);
  constexpr int64_t large[] = {INT64_MAX, INT64_MAX / 3};
  const auto        huge    = Measure(large, 0);
  assert(
      huge
      && close(ArrangePips(count, CardPips(false, 0, 2, huge->milestone_span), kProportional, huge->milestone_spans)[0]
                   .width,
               19));
  constexpr int64_t long_series[] = {700, 600, 500, 400, 300, 200, 100};
  const auto        numeric       = Measure(long_series, 250);
  assert(numeric && numeric->reached == 2 && numeric->total == 7 && numeric->points_to_next == 50
         && numeric->milestone_spans == Spans{} && !CardPips(false, numeric->reached, numeric->total).count);
  using Targets = std::array<int64_t, 3>;
  for (const auto& invalid :
       {Targets{500, 100, 100}, Targets{500, 100, 0}, Targets{100, 500, 100}, Targets{500, 100, -1}})
    assert(!Measure(invalid, 1000));
}

static void CheckTrackerReuse()
{
  using namespace event_tracker;
  using Style = EventTrackerStyle;
  // The overlap between the 9-row first page and the short last page must
  // neither resize the pool nor remove the pager when the row limit changes.
  constexpr std::array ends{1, 1, 2, 2, 3, 3, 4, 4, 5, 6, 6, 7};
  const auto           deadline = [&](size_t i) { return ends[i]; };
  for (auto style : {Style::kPhD, Style::kPhDClassic}) {
    size_t slots = 0, added = 0;
    for (size_t total : {1, 2, 4, 6, 8, 9, 10, 11, 12}) {
      const auto page = FitPage(style, 0, total, 681.6f, 0, deadline);
      const auto pool = PlanPool(style, slots, total, page.capacity);
      assert(pool.paged == (total > 9));
      assert(pool.panels == pool.lines && pool.lines >= slots);
      added += pool.lines - slots;
      slots = pool.lines;
    }
    assert(slots == 9 && added == 9);
    for (float height : {681.6f, 691.2f, 694.f, 681.6f}) {
      const auto page = FitPage(style, 0, ends.size(), height, 11, deadline);
      const auto pool = PlanPool(style, slots, ends.size(), page.capacity);
      assert(page.first + page.count == 12 && page.selected == 11);
      assert(pool.paged && pool.lines >= slots);
      slots = pool.lines;
    }
    assert(slots == 10);
    assert(!PlanPool(style, slots, 3, 3).paged);
    assert(PlanPool(style, slots, 9, 5).paged);
  }
  // A tab fits here but opening a timed PhD page must wait for more space.
  static_assert(kFoldHeight < 100);
  static_assert(!FitPage(Style::kPhD, 0, 1, 100, 0, [](size_t) { return 1; }).count);
  // A retained last row cannot double as the Cards footer.
  constexpr auto cards = PlanPool(Style::kCards, 9, 8, 4);
  static_assert(cards.lines == 9 && cards.panels == 10 && cards.paged);
  static_assert(PlanPool(Style::kCompact, 9, 12, 4).panels == 1);

  WrapBudget budget;
  assert(budget.Fits(0) && budget.Fits(1000));
  assert(budget.Take(598, 620) && budget.Take(618, 620));
  assert(!budget.Take(638, 620) && !budget.Take(639, 620));
  assert(!budget.Fits(617.99f) && budget.Fits(618) && budget.Fits(637.99f) && !budget.Fits(638));
  // A rejected wrap can change with no change to capacity or to the deadline groups.
  budget = {};
  assert(!budget.Take(620, 619.99f) && budget.Fits(619.99f) && !budget.Fits(620));
}

static void CheckTrackerPages()
{
  using namespace event_tracker;
  using Style           = EventTrackerStyle;
  constexpr auto plain  = [](size_t) { return 0; };
  constexpr auto unique = [](size_t i) { return i + 1; };
  constexpr auto same   = [](size_t) { return 1; };
  static_assert(AvailableHeight(1440, -40, -752) == 700);
  static_assert(AvailableHeight(1440, -104, -752) == 636);
  static_assert(AvailableHeight(1440, -104, -99) == 0);
  static_assert(AvailableHeight(1000, -80, {}) == 440);
  {
    IdleSearch search;
    const auto time = IdleSearch::Clock::now();
    assert(search.Due(time));
    search.Miss(time);
    assert(!search.Due(time + std::chrono::milliseconds(124)));
    assert(search.Due(time + std::chrono::milliseconds(125)));
    search.Wake();
    assert(search.Due(time));
  }
  constexpr HudViewport system{1, 3440, 1440, 3440, 1440};
  static_assert(TrackerPin::DrawerRight(-14, 1) == TrackerPin::DrawerRight(300, 1));
  static_assert(TrackerPin::DrawerRight(0, 1.5f) == -21);
  static_assert(TrackerPin::DrawerRight(-32, 1) == -32);
  static_assert(TrackerPin::DrawerRight(0, 1) - kDrawerInset + FoldTab(kWidth).width < 0);
  constexpr TrackerPin pin{system, -14, -275, 1, HudBounds{-86, 635.6f, true}};
  static_assert(pin.BuffRight() == -424);
  static_assert(pin.Top(TrackerPin::TopOffset()) == -315);
  static_assert(pin.BuffTop(TrackerPin::TopOffset(), EventTrackerStyle::kCards) == -319);
  static_assert(pin.BuffTop(TrackerPin::TopOffset(), EventTrackerStyle::kGrouped) == -315);
  static_assert(pin.Top(TrackerPin::TopOffset(-78)) == pin.Top(pin.bounds->top));
  static_assert(HasCrest(EventTrackerSkin::kMjHat, true) && !HasCrest(EventTrackerSkin::kMjHat, false)
                && !HasCrest(EventTrackerSkin::kGreen, true));
  static_assert(pin.BuffRight(CrestSize(EventTrackerStyle::kDetailed)) == -524);
  constexpr TrackerPin sliding{system, TrackerPin::DrawerRight(300, 1.5f), -275, 1.5f, {}};
  static_assert(sliding.BuffRight() < sliding.right - (kWidth + kDrawerInset) * sliding.scale);
  static_assert(sliding.Top(TrackerPin::TopOffset(-10)) == -335);
  static_assert(sliding.BuffTop(TrackerPin::TopOffset(-10), EventTrackerStyle::kCards) == -341);
  static_assert(sliding.BuffTop(TrackerPin::TopOffset(-78), EventTrackerStyle::kPhD) == -410);
  static_assert(sliding.BuffRight(CrestSize(EventTrackerStyle::kSlim)) == sliding.BuffRight() - 62 * sliding.scale);
  static_assert(!TrackerPin{}.ForTarget(system, true) && !pin.ForTarget(system, false));
  static_assert(!pin.ForTarget({2, 3440, 1440, 3440, 1440}, true));
  static_assert(!pin.ForTarget({1, 3440, 1440, 2752, 1152}, true));
  static_assert(!pin.ForTarget({1, 2560, 1440, 3440, 1440}, true));
  constexpr auto held = pin.ForTarget(system, true);
  static_assert(held && held->top == -86 && held->available == 635.6f && held->measured);
  static_assert(AvailableHeight(1440, held->top, {}) > held->available);
  static_assert(FitPage(Style::kCompact, 0, 14, held->available, 12, plain).first > 0);
  static_assert(FitPage(Style::kCompact, 0, 10, 528, 0, plain).count == 10);
  static_assert(FitPage(Style::kCompact, 0, 11, 528, 0, plain).count == 9);
  static_assert(FitPage(Style::kDetailed, 10, 10, 720, 0, plain).count == 9);
  static_assert(FitPage(Style::kSlim, 0, 20, 648, 0, plain).count == 20);
  static_assert(FitPage(Style::kSlim, 3, 0, 500, 0, plain).count == 0);
  static_assert(FitPage(Style::kDetailed, 3, 8, 10, 0, plain).count == 0);
  static_assert(FitPage(Style::kCompact, 0, 1, 60, 0, plain).count == 1);
  static_assert(FitPage(Style::kCompact, 0, 2, 97, 0, plain).count == 0);
  static_assert(FitPage(Style::kCompact, 0, 2, 98, 0, plain).count == 1);

  // Select page two, lose the drawer while targeting a hostile, then rebuild it.
  const auto fit = [&](size_t selected, size_t limit = 3, size_t total = 8) {
    return FitPage(Style::kSlim, limit, total, 500, selected, plain);
  };
  auto page = fit(0);
  assert(page.count == 3 && page.capacity == 3);
  page = fit(page.Next(8));
  assert(page.first == 3 && fit(page.first).first == 3);
  page = fit(page.Next(8));
  assert(page.first == 6 && page.count == 2 && page.Next(8) == 0);
  assert(fit(page.first, 4).first == 4 && fit(page.first).first == 6);
  const auto smaller = fit(page.first, 3, 4);
  assert(smaller.first == 3 && smaller.selected == 3 && smaller.count == 1 && smaller.Next(4) == 0);

  // Repeated reflow while the drawer settles must not walk the selection back to page one.
  const auto resize = [&](float height, size_t selected) {
    return FitPage(Style::kCompact, 0, 20, height, selected, plain);
  };
  auto current = resize(410, 0);
  current      = resize(410, current.Next(20));
  assert(current.first == 7);
  current = resize(358, current.selected);
  assert(current.first == 6 && current.Next(20) == 12);
  current = resize(410, current.selected);
  assert(current.first == 7);
  current = resize(1100, current.selected);
  assert(current.count == 20 && resize(410, current.selected).first == 7);

  constexpr auto grouped = Style::kGrouped;
  constexpr auto three   = 3 * Arrange(grouped, false, false, 0, false).height + 2 * kPadding;
  static_assert(FitPage(grouped, 3, 3, three, 0, plain).count == 3);
  static_assert(FitPage(grouped, 3, 3, three + kGroupClock, 0, same).count == 3);
  static_assert(FitPage(grouped, 3, 4, three + kGroupClock + kFooterHeight, 0, unique).count == 2);
  static_assert(FitPage(grouped, 3, 7, three + 3 * kGroupClock + kFooterHeight, 0, unique).count == 3);
  constexpr auto cards     = Style::kCards;
  constexpr auto card_page = three + kCardClock + kCardGap + kFooterHeight;
  static_assert(FitPage(cards, 3, 4, card_page, 0, same).count == 3);
  static_assert(FitPage(cards, 3, 4, card_page - 1, 0, same).count == 2);
  static_assert(FitPage(cards, 3, 4, card_page, 0, unique).count == 2);
  static_assert(FitPage(cards, 3, 3, three, 0, plain).count == 3);

  // A shared timer only costs one strip on each page, including a split deadline.
  constexpr std::array<int64_t, 12> ends{1, 1, 2, 2, 3, 3, 3, 3, 3, 4, 5, 0};
  const auto                        end   = [&](size_t i) { return ends[i]; };
  auto                              dense = FitPage(cards, 0, ends.size(), card_page, 4, end);
  assert(dense.first == 4 && dense.count == 3 && dense.capacity == 3);
  for (const auto style :
       {Style::kSlim, Style::kCompact, Style::kDetailed, grouped, cards, Style::kPhD, Style::kPhDClassic}) {
    for (const auto position : {EventTrackerNext::kBottom, EventTrackerNext::kTop}) {
      for (const float scale : {.75f, 1.f, 1.25f, 1.5f, 2.f}) {
        for (const int pixels : {420, 690, 740, 960, 1440}) {
          const float available = AvailableHeight(1440 / scale, -40, -40 - pixels / scale);
          size_t      first     = 0;
          do {
            const auto p = FitPage(style, 0, ends.size(), available, first, end);
            assert(p.first == first && p.count && p.count <= p.capacity);
            const auto space = Paging(style, p.count < ends.size(), position);
            assert(space.before + space.after
                   == (IsPhD(style)            ? kPhDHeaderSpace
                       : p.count < ends.size() ? kFooterHeight
                                               : 0));
            assert(NextPosition(style, position) == EventTrackerNext::kTop ? !space.after : !space.before);
            float height = space.before + space.after + 2 * kPadding;
            for (size_t i = first; i < first + p.count; ++i) {
              const bool timer = IsGrouped(style) && ends[i] && (i + 1 == first + p.count || ends[i + 1] != ends[i]);
              height += Arrange(style, false, false, 0, timer).height;
            }
            assert(height <= available + .01f);
            first += p.count;
            assert(p.Next(ends.size()) == (first == ends.size() ? 0 : first));
          } while (first < ends.size());
          assert(first == ends.size());
        }
      }
    }
  }
}

static void CheckTrackerLayouts(int32_t daily_target)
{
  using namespace event_tracker;
  using Style = EventTrackerStyle;
  static_assert(kWidth == 342 && kDrawerInset == 46);
  constexpr auto timer = Arrange(Style::kCompact, false, false).timer;
  static_assert(timer.x + timer.width == kWidth - 10);
  constexpr auto grouped = Style::kGrouped;
  constexpr auto cards   = Style::kCards;
  static_assert(CardPips(false, 1, kMaxPips + 1).count == 0 && CardPips(false, 0, 0).count == 0);
  static_assert(CardPips(false, 0, 3).count == 3 && CardPips(false, 4, 4).earned == 4);
  for (int32_t total = 1; total <= kMaxPips; ++total) {
    for (const float width : {kPipWidth, 74.f, 164.f}) {
      const auto cells = Arrange(cards, true, false, 0, false, width);
      float      end   = cells.count.x;
      for (int32_t i = 0; i < total; ++i) {
        const auto pip = ArrangePip(cells.count, i, total);
        assert(pip.x >= end && pip.width > 0 && pip.y >= cells.count.y);
        if (!i)
          assert(std::abs(pip.x - (cells.count.x + cells.count.width - kPipWidth)) < 0.001f);
        else
          assert(std::abs(pip.width - ArrangePip(cells.count, 0, total).width) < 0.001f);
        end = pip.x + pip.width;
      }
      assert(end + kGroupGap == cells.points.x && ArrangePip(cells.count, total, total).width == 0);
    }
  }
  // A shared page width keeps progress together even when the widest row is the only daily or AT.
  constexpr auto event = Arrange(grouped, false, false, 0, false, 62);
  constexpr auto task  = Arrange(grouped, true, false, 5216, true, 62);
  static_assert(event.count.width == 62 && task.count.width == 62 && event.points.x == task.points.x);
  static_assert(Arrange(grouped, false, true, 0, true, 27).points.x == event.points.x - 35);
  constexpr auto large = Arrange(grouped, false, false, 2'147'483'647, true, 300);
  static_assert(large.count.width == 164 && large.points.width >= 94);
  static_assert(Arrange(grouped, false, false, 0, false, 0).count.width == 44);
  constexpr auto plain_tag = ArrangeGroupTag(EventTrackerLabels::kText);
  constexpr auto badge     = ArrangeGroupTag(EventTrackerLabels::kBadge);
  constexpr auto stripe    = ArrangeGroupTag(EventTrackerLabels::kStripe);
  static_assert(plain_tag.fill.width == 0 && plain_tag.edge.width == 0);
  static_assert(badge.edge.x + 1 == badge.fill.x && badge.fill.width + 2 == badge.edge.width);
  static_assert(stripe.edge.x + stripe.edge.width == stripe.fill.x && stripe.fill.x == stripe.text.x);
  for (const auto& tag : {plain_tag, badge, stripe}) {
    for (const auto& cell : {tag.edge, tag.fill, tag.text}) {
      assert(cell.x + cell.width < kGroupTitleX);
      assert(cell.y + cell.height <= event.type.y + event.type.height);
    }
  }
  for (auto style : {Style::kCompact, Style::kDetailed, Style::kSlim, grouped, cards}) {
    for (bool ready : {false, true}) {
      const auto single = Arrange(style, false, ready, daily_target);
      for (bool wrap : {false, true}) {
        const auto layout = Arrange(style, wrap, ready, daily_target);
        assert(layout.height > 0 && layout.title.width == single.title.width);
        if (IsGrouped(style)) {
          constexpr auto edge   = ArrangeGroupTag(EventTrackerLabels::kStripe).edge;
          const auto     stripe = TypeRail(layout, true, true, true);
          assert(stripe.x == edge.x && stripe.width == edge.width && stripe.y == edge.y + edge.height);
          assert(stripe.height > 0 && stripe.y + stripe.height == layout.timer.y - 6);
          const auto start = ArrangeGroupLines(layout, true, false, false, true).rail;
          const auto end   = TypeRail(layout, false, true, true);
          assert(start.x == end.x && start.width == end.width && start.y + start.height == layout.height);
          assert(end.y == 0 && end.height == layout.timer.y - 6);
        }
        if (style == cards) {
          const auto plain = Arrange(cards, wrap, ready, daily_target, false);
          const auto rule  = CardRule(layout.timer);
          assert(!plain.timer.width && !CardRule(plain.timer).width && plain.height == layout.timer.y);
          assert(layout.height == plain.height + kCardClock + kCardGap);
          assert(rule.x > layout.timer.x + layout.timer.width && rule.x + rule.width < kWidth);
          assert(rule.y >= layout.timer.y && rule.y + rule.height <= layout.height - kCardGap);
          constexpr auto band = EventTrackerStrip::kBand;
          const auto     wide = Arrange(cards, wrap, ready, daily_target, true, 44, band);
          const auto     body = CardRule(wide.timer, band);
          const auto     tab  = CardTab(wide.timer, band);
          assert(tab.x == 0 && tab.width == kWidth && tab.y == layout.timer.y);
          assert(wide.height == layout.height && wide.timer.x == kBandInset && wide.timer.width == kCardTabWidth);
          assert(body.x == wide.timer.x + wide.timer.width + kBandGap && body.x + body.width == kWidth - kBandInset);
          assert(body.y == tab.y && body.height == tab.height);
          assert(!CardRule(plain.timer, band).width && !CardTab(plain.timer, band).width);
          constexpr auto green   = EventTrackerSkin::kGreen;
          const auto     between = TypeRail(plain, true, true, true, green, band, true);
          const auto     final   = TypeRail(wide, true, true, true, green, band);
          const auto     slot    = GreenBandClock(wide.timer);
          const auto     label   = GreenBandLabel(wide.timer);
          assert(between.y - (stripe.edge.y + stripe.edge.height) == kBandGap);
          assert(plain.height + stripe.edge.y - (between.y + between.height) == kBandGap);
          assert(slot.y - (final.y + final.height) == kBandGap);
          assert(slot.x == label.x && slot.width == label.width);
          assert(slot.y + slot.height / 2 == label.y + label.height / 2);
          assert(TypeRail(plain, false, true, true, green, band).height == plain.height - 6);
          assert(!GreenBandLabel(plain.timer).height && !GreenBandClock(plain.timer).height);
          assert(CardTab(layout.timer, EventTrackerStrip::kLine).width == layout.timer.width);
          const auto rail = TypeRail(layout, false, true, true);
          assert(rail.x == layout.type.x && rail.y + rail.height < layout.timer.y);
          assert(!TypeRail(layout, true, true).width);
        }
        if (style == grouped) {
          const auto plain = Arrange(style, wrap, ready, daily_target, false);
          assert(plain.timer.width == 0 && plain.timer.height == 0 && plain.height == layout.timer.y);
          assert(layout.height == plain.height + kGroupClock && layout.timer.x * 2 + layout.timer.width == kWidth);
          assert(plain.points.y + plain.points.height <= plain.height && plain.title.x == plain.count.x);
          assert(plain.count.x + plain.count.width + kGroupGap == plain.points.x && plain.points.width >= 100);
          const auto run = ArrangeGroupLines(layout, true, false, false);
          assert(run.rail.x * 2 + run.rail.width == layout.type.x * 2 + layout.type.width);
          assert(run.rail.y + run.rail.height == layout.height);
          assert(run.upper_left.x == kGroupTitleX && run.lower_left.x == kGroupTitleX);
          const auto solo = ArrangeGroupLines(layout, true, true, false);
          assert(solo.rail.width == 0 && solo.upper_left.x == 10 && solo.lower_left.x == 10);
          for (const auto& bars : {run, solo}) {
            assert(bars.upper_left.y >= layout.timer.y && bars.lower_left.y + bars.lower_left.height <= layout.height);
            assert(bars.upper_left.y + bars.upper_left.height < bars.lower_left.y);
            assert(bars.upper_left.x + bars.upper_left.width == layout.timer.x);
            assert(bars.upper_right.x == layout.timer.x + layout.timer.width);
            assert(bars.upper_right.y == bars.upper_left.y && bars.lower_right.y == bars.lower_left.y);
          }
          const auto untimed = ArrangeGroupLines(plain, false, true, true);
          assert(untimed.upper_left.width == 0 && untimed.lower_left.width == 0 && untimed.upper_right.width == 0
                 && untimed.lower_right.width == 0);
        }
        if (wrap)
          assert(layout.height > single.height && layout.title.height > single.title.height);

        // Slim trades the count and timer for a single Ready to Claim label.
        const bool slim = style == Style::kSlim;
        if (!IsGrouped(style) && daily_target >= 12000 && !(slim && ready))
          assert(layout.count.width >= (daily_target >= 1000000 ? 150 : 100));
        const std::array visible{true, true, !slim || !ready, !slim || ready, !slim || !ready};
        const std::array cells{layout.type, layout.title, layout.count, layout.points, layout.timer};
        for (size_t i = 0; i < cells.size(); ++i) {
          const auto& a = cells[i];
          if (!visible[i]) {
            assert(a.width == 0 && a.height == 0);
            continue;
          }
          assert(a.width > 0 && a.height > 0 && a.x >= 0 && a.y >= 0);
          assert(a.x + a.width <= kWidth && a.y + a.height <= layout.height);
          for (size_t j = 0; j < i; ++j) {
            if (!visible[j])
              continue;
            const auto& b = cells[j];
            assert(a.x + a.width <= b.x || b.x + b.width <= a.x || a.y + a.height <= b.y || b.y + b.height <= a.y);
          }
        }
      }
    }
  }
}

static void CheckGroupedTracker()
{
  using namespace event_follow;
  using namespace std::chrono_literals;
  const auto now  = Clock::time_point{} + 1h;
  const auto make = [&](const char* id, std::string_view type, int64_t end, Clock::duration remaining) {
    const auto time = now + remaining;
    return Round{id, 1, time, MakeRow(id, type, {}, end, FinalReward::Pending, {1, 4, 2}, {time, time}, 42)};
  };
  // Two different native deadlines round to the same countdown. Preserve follow order inside a type.
  std::array picks{make("later", "SMS", 101, 5h + 1s), make("ore", "SMS", 100, 5h),
                   make("z", "SMS", 100, 5h),          make("pass", "BP", 100, 5h),
                   make("a", "SMS", 100, 5h),          make("daily:goal", "DAILY", 200, 10h),
                   make("claimed", "SMS", 201, 11h),   make("distant", "BP", 300, 26h)};
  picks[1].row.title  = "Ticketed Event: Ore Miner";
  picks[2].row.title  = "Another Ticketed Event: Gorn";
  picks[3].row.title  = "Ticketed Event: Weekly";
  picks[4].row.title  = "Ticketed Event:   ";
  picks[6].row.reward = FinalReward::Claimed;
  MapView view;
  view.alliance = AllianceTask{99, make("task", "AT", 900, 10h), 200};
  const MapFilter grouped{false, 1, true, true};
  view.Update(picks, grouped, now);
  const auto& rows = view.rows;
  assert(rows.size() == 7 && view.timed_groups == 3);
  assert(rows[0].id == "pass" && rows[1].id == "z" && rows[2].id == "a" && rows[4].id == "later");
  assert(rows[0].group_type == "BP" && rows[1].group_type == "SMS" && rows[2].group_type == "SMS");
  const auto ticket = rows[3];
  assert(ticket.group_type == "TICKET" && ticket.title == "Ore Miner" && ticket.type == "SMS");
  assert(ticket.Supports(RowAction::Open, now) && ticket.Supports(RowAction::Scoring, now));
  assert(CountdownText(CountdownFor(ticket, now), false) == CountdownText(CountdownFor(rows[4], now), false));
  assert((GroupAt(rows, 0) == GroupLine{true, true, false, false}));
  assert((GroupAt(rows, 1) == GroupLine{true, false, true, false}));
  assert((GroupAt(rows, 2) == GroupLine{false, true, true, false}));
  assert(GroupAt(rows, 3).timer && GroupAt(rows, 4).timer);
  // Both halves of a split type run need their own label and the shared deadline on each page.
  const std::span<const HudRow> page(rows);
  assert(GroupAt(page.first(2), 1).timer && GroupAt(page.first(2), 1).last);
  assert(GroupAt(page.subspan(2), 0).first && !GroupAt(page.subspan(2), 0).divider);
  // A new deadline needs its own clock. A new type or a page break needs a fresh label.
  std::array consecutive{rows[1], rows[4], rows[0], rows[2]};
  consecutive[2].group_end = consecutive[3].group_end = 200;
  assert(consecutive[0].group_type == "SMS" && consecutive[1].group_type == "SMS");
  assert((GroupAt(consecutive, 0) == GroupLine{true, false, false, true}));
  assert((GroupAt(consecutive, 1) == GroupLine{false, true, false, true}));
  // A separate card needs its own label. Inside it consecutive types still share one label.
  assert((GroupAt(consecutive, 0, true) == GroupLine{true, true, false, true}));
  assert((GroupAt(consecutive, 1, true) == GroupLine{true, true, false, true}));
  assert(!GroupAt(rows, 2, true).first && GroupAt(page.subspan(2), 0, true).first);
  assert(GroupAt(page.first(2), 1, true).timer);
  assert(GroupAt(consecutive, 2).first && GroupAt(consecutive, 3).first);
  assert(GroupAt(std::span(consecutive).subspan(1), 0).first);
  // The board refresh coincides with the Daily Goal reset, well before the tournament ends.
  assert(rows[5].group_end == 200 && rows[6].group_end == 200 && rows[5].type != rows[6].type);
  const auto& task = rows[5].type == "AT" ? rows[5] : rows[6];
  assert(task.type == "AT" && task.details_id == 99 && task.Supports(RowAction::Open, now)
         && task.Supports(RowAction::Scoring, now));
  assert(!GroupAt(rows, 5).timer && GroupAt(rows, 6).first && GroupAt(rows, 6).timer);
  view.Update(picks, {false, 1, true}, now);
  assert(rows.front().id == "later" && view.timed_groups == 0);
  assert(rows[1].SameEvent(ticket) && rows[1].title == "Ticketed Event: Ore Miner");

  // Ready outlives scoring. Regroup at scoring end without a score update or any other row expiring.
  auto ready    = picks[1];
  ready.expires = now + 25 * 24h;
  ready.row     = MakeRow(ready.row.title, "SMS", "Ready to Claim", 100, FinalReward::Ready, {4, 4, 0},
                          {now + 5h, ready.expires}, 42);
  std::array remaining{ready, picks[0]};
  view.ClearAllianceTask();
  view.Update(remaining, grouped, now);
  assert(view.timed_groups == 2 && rows.front().id == "ore");
  view.Update(remaining, grouped, now + 5h);
  assert(rows.size() == 2 && rows.back().id == "ore" && rows.back().group_end == 0);
  assert(view.timed_groups == 1 && GroupAt(rows, 0).timer && !GroupAt(rows, 1).timer);
  assert(!GroupAt(rows, 1, true).timer && GroupAt(rows, 1, true).first);
}

static void CheckDailyGoals()
{
  using namespace event_follow;
  using namespace std::chrono_literals;
  const auto task   = TaskStanding(2, 5);
  const auto trials = TaskStanding(0, 75);
  assert(task && task->reached == 2 && task->total == 5 && task->points_to_next == 3);
  assert(trials && trials->reached == 0 && trials->total == 75 && trials->points_to_next == 75);
  assert(!TaskStanding(0, 0) && !TaskStanding(-1, 5) && !TaskStanding(6, 5) && !TaskStanding(0, 0x1p31));
  assert(!TaskStanding(2.5, 5) && !TaskStanding(0, 75.1) && !TaskStanding(NAN, 2));
  const auto partial = DailyStanding(19.75, 100);
  assert(partial && partial->reached == 19 && partial->total == 100 && partial->points_to_next == 81);
  const auto almost = DailyStanding(std::nextafter(100.0, 0.0), 100);
  assert(almost && almost->reached == 99 && almost->points_to_next == 1);
  const auto complete = DailyStanding(100, 100);
  assert(complete && complete->reached == complete->total && complete->points_to_next == 0);
  assert(!DailyStanding(-0.1, 100) && !DailyStanding(100.1, 100) && !DailyStanding(19, 100.5));
  assert(!DailyStanding(NAN, 100) && !DailyStanding(INFINITY, 100) && !DailyStanding(19, INFINITY));
  const auto id = DailyKey("trials");
  assert(DailyKey("").empty() && id != "trials");
  Choices choices;
  choices.SetManual(id, true);
  Preview drawer;
  assert(drawer.Plan(Action::ClearBulk, choices).Empty());
  assert(drawer.Plan(Action::Clear, choices).remove == choices.ids);
  const auto now   = Clock::now();
  const auto reset = now + 20h;
  const auto ready = DailyReward(true, true, false, FinalReward::Pending);
  assert(ready == FinalReward::Ready);
  assert(DailyReward(false, true, false, FinalReward::Pending) == FinalReward::Pending);
  assert(DailyReward(true, false, false, FinalReward::Pending) == FinalReward::Unknown);
  assert(DailyReward(true, false, true, ready) == ready); // Optimistic bulk update.
  auto    row = MakeRow("Q's Challenge", "DAILY", {}, 120, ready, {75, 75, 0}, {reset, reset});
  Round   goal{id, 100, reset, row, -42};
  MapView daily;
  daily.Update({&goal, 1}, {true, 1, false}, now);
  assert(daily.rows.size() == 1);
  auto clicked = daily.rows.front();
  assert(clicked.IsDaily() && !clicked.HasEvent() && clicked.details_id == -42);
  auto defensive  = clicked;
  defensive.total = 100;
  const auto tooltip = defensive.TaskTooltipStanding(19.204929358632683, 100);
  assert(tooltip && tooltip->reached == 19 && tooltip->total == 100);
  assert(!defensive.TaskTooltipStanding(19.2, 101) && !defensive.TaskTooltipStanding(100.1, 100));
  assert(clicked.Supports(RowAction::Open, now) && clicked.Supports(RowAction::Scoring, now));
  assert(!clicked.Supports(RowAction::None, now) && !clicked.Supports(RowAction::Open, reset)
         && !clicked.Supports(RowAction::Scoring, reset));
  auto stale = clicked;
  stale.start++;
  assert(!stale.SameEvent(clicked));
  stale.id = "daily:";
  assert(!stale.Supports(RowAction::Open, now) && !stale.Supports(RowAction::Scoring, now));
  clicked.details_id = 0;
  assert(!clicked.Supports(RowAction::Open, now) && !clicked.Supports(RowAction::Scoring, now));
  std::array rounds{goal, goal};
  BeginDaily(rounds, id, 100, -42, {75, 75, 0}, now);
  assert(!ConfirmDaily(rounds, -42, now)); // Ambiguous signed key.
  rounds[1].daily_event.reset();
  assert(!ConfirmDaily(rounds, 42, now) && !ConfirmDaily(rounds, -42, reset));
  assert(ConfirmDaily(rounds, -42, now) && !ConfirmDaily(rounds, -42, now));
  assert(rounds[1].row.reward == ready && choices.Selected(id));
  assert(DailyReward(true, true, false, rounds[0].row.reward) == FinalReward::Claimed);
  MapView view;
  view.Update(rounds, {true, 1, true}, now);
  assert(view.rows.size() == 1 && view.rows.front().reward == ready);
  view.Update(rounds, {true, 1, false}, now);
  assert(view.rows.size() == 2);
  view.Update(rounds, {true, 1, false}, reset);
  assert(view.rows.empty() && choices.Selected(id));
  goal.start   = 120;
  goal.expires = reset + 24h;
  goal.row = MakeRow("Q's Challenge", "DAILY", {}, 140, FinalReward::Pending, *trials, {goal.expires, goal.expires});
  assert(!ConfirmDaily({&goal, 1}, -42, reset));
  // A prior-day success has the same signed key, even when the replacement is also ready.
  goal.row = MakeRow("Q's Challenge", "DAILY", {}, 140, ready, {75, 75, 0}, {goal.expires, goal.expires});
  BeginDaily({&goal, 1}, id, 100, -42, {75, 75, 0}, reset);
  assert(!ConfirmDaily({&goal, 1}, -42, reset));
  // A final request can beat the last score update. A clock outage can prevent a refresh.
  goal.row =
      MakeRow("Q's Challenge", "DAILY", {}, 140, FinalReward::Pending, {74, 75, 1}, {goal.expires, goal.expires});
  BeginDaily({&goal, 1}, id, 120, -42, {74, 75, 1}, reset);
  BeginDaily({&goal, 1}, id, 120, -42, {5, 5, 0}, reset);
  assert(!ConfirmDaily({&goal, 1}, -42, reset));
  BeginDaily({&goal, 1}, id, 120, -42, {75, 75, 0}, reset);
  assert(goal.row.reached == 74 && goal.row.reward == FinalReward::Pending);
  assert(ConfirmDaily({&goal, 1}, -42, reset));
  assert(goal.row.reached == 75 && goal.row.points_to_next == 0 && goal.row.reward == FinalReward::Claimed);
  choices.SetManual(id, false);
  assert(!choices.Selected(id));
}

static void CheckStartup()
{
  using namespace std::chrono_literals;
  using event_tracker_startup::Gate;
  Gate gate;
  auto now = Gate::Clock::time_point{} + 10s;
  assert(!gate.Ready(now, false, 1));
  assert(!gate.Ready(now + 1s, true, 1));
  assert(!gate.Ready(now + 3s, false, 1));
  assert(!gate.Ready(now + 4s, true, 1));
  assert(!gate.Ready(now + 7s, true, 2));
  assert(!gate.Ready(now + 9500ms, true, 2));
  now += 10s;
  assert(gate.Ready(now, true, 2));
  for (int attempt = 1; attempt <= 3; ++attempt) {
    gate.Finish(now, true);
    now += 5s * attempt;
    assert(!gate.Ready(now - 500ms, true, 2));
    assert(gate.Ready(now, true, 2));
  }
  gate.Finish(now, true);
  assert(!gate.Due(now + 1h));
  gate = {};
  assert(!gate.Ready(now, true, 2));
  assert(gate.Ready(now + 3s, true, 2));
  gate.Finish(now + 3s, false);
  assert(!gate.Due(now + 1h));
}

static void CheckCompletedTasks()
{
  using namespace event_follow;
  using namespace std::chrono_literals;
  const auto now = Clock::now();
  for (const auto track : {Track::Milestones, Track::PassEvent}) {
    Item done{"returning",          100,       true,          true, "Recurring task", "Complete", now + 2h, track, 200,
              FinalReward::Claimed, {1, 1, 0}, {now + 2h, {}}};
    Preview drawer;
    drawer.Include(done);
    drawer.Finish();
    Choices picked;
    for (const auto action : {Action::Solo, Action::Alliance, Action::All})
      assert(!Apply(drawer, drawer, {action}, 1, picked));
    assert(Apply(drawer, drawer, {Action::Toggle, 0}, 1, picked));
    assert(picked.Selected(done.id) && picked.Origin(done.id) == Source::Manual);
    assert(!Apply(drawer, drawer, {Action::ClearBulk}, 1, picked));

    // Auto-hide applies to this occurrence. The same saved key can supply a fresh HUD row next time.
    Round   round{done.id, done.start, done.expires, done.Row()};
    MapView view;
    view.Update({&round, 1}, {true, 0, true}, now);
    assert(view.rows.empty());
    Item next{done.id,   200,           true, false, done.title, "1 left", now + 5h, track, 300, FinalReward::Pending,
              {0, 1, 1}, {now + 5h, {}}};
    Preview live;
    live.Include(next);
    live.Finish();
    assert(!Apply(drawer, live, {Action::Toggle, 0}, 1, picked));
    assert(picked.Selected(live.items.front().id));
    round = {next.id, next.start, next.expires, next.Row()};
    view.Invalidate();
    view.Update({&round, 1}, {true, 0, true}, now + 2h);
    assert(view.rows.size() == 1 && view.rows.front().progress == "1 left");
    assert(Apply(live, live, {Action::Toggle, 0}, 1, picked) && picked.ids.empty());
  }
}

static void CheckLeaderboardFollows()
{
  using namespace event_follow;
  using namespace std::chrono_literals;
  // A full score such as 1,133,496 PTS fits beside Follow on a left-aligned rank card.
  static_assert(FitCardFollow(330, 30, 142, true)->Width() == 94);
  // Centered milestone strips measured on live cards, including 122.06M PTS.
  static_assert(FitCardFollow(331.4f, 28.977f, 134.79f, false)->Width() == 86);
  static_assert(FitCardFollow(331.4f, 28.977f, 142.79f, false)->Width() == 86);
  static_assert(FitCardFollow(330, 30, 146, false)->labeled && !FitCardFollow(330, 30, 147, false)->labeled);
  static_assert(FitCardFollow(330, 30, 270, false)->Width() == 24 && !FitCardFollow(330, 30, 271, false));
  static_assert(FitCardFollow(330, 30, 95, false)->Width() == 94);
  static_assert(!FitCardFollow(330, 30, 231, true) && FitCardFollow(330, 30, 80, true));
  static_assert(!FitCardFollow(330, 25, 80, true) && !FitCardFollow(330, 30, 0, true));
  const auto now = Clock::time_point{} + 1h;
  Item       board{"race", 100, true, false, "Hunt - SLB", "#26", now + 2h, Track::Leaderboard, 200};
  board.deadlines.scoring = board.expires;
  board.details_id        = -42;
  board.placement         = event_leaderboard::Placement{26, 520'600};
  assert(board.Label() == "SLB" && MenuTitle(board) == "Hunt" && !SeasonTask(board.track));
  assert(board.Row().placement == board.placement && board.Row().progress == "520,600 pts");
  board.placement->gap = event_leaderboard::LeaderGap(*board.placement, {1, 600'000});
  assert(board.Row().placement == board.placement && board.Row().progress == "520,600 pts · 79,400 to #1");
  assert(DisplayTitle("Hunt - SMS", board.Label()) == "Hunt - SMS");
  auto conflict             = board;
  conflict.placement->score = 520'601;
  Preview duplicate;
  duplicate.Include(board);
  duplicate.Include(conflict);
  duplicate.Finish();
  assert(duplicate.items.empty() && duplicate.unavailable == 1);

  // A leaderboard can share a name and deadline with a milestone event without joining its bulk selection.
  Preview list;
  list.Include(board);
  list.Include({"solo", 100, true, false, "Hunt - SMS", "100 left", board.expires, Track::Milestones, board.end});
  list.Include({"alliance", 100, false, false, "Hunt - AMS", "50 left", board.expires, Track::Milestones, board.end});
  list.Finish();
  Choices picks;
  assert(Apply(list, list, {Action::Solo}, 3, picks) && !picks.Selected(board.id));
  assert(Apply(list, list, {Action::Alliance}, 3, picks) && !picks.Selected(board.id));
  assert(Apply(list, list, {Action::All}, 3, picks) && picks.Origin(board.id) == Source::All);
  assert(picks.Origin("solo") == Source::Sms && picks.Origin("alliance") == Source::Ams);
  assert(Apply(list, list, {Action::ClearBulk}, 3, picks) && picks.ids.empty());
  auto stale = list;
  ++stale.items.front().end;
  assert(!Apply(list, stale, {Action::Toggle, 0}, 3, picks));
  assert(!Apply(list, stale, {Action::All}, 3, picks) && picks.ids.empty());
  assert(Apply(list, list, {Action::Toggle, 0}, 3, picks));
  assert(picks.Selected(board.id) && picks.Origin(board.id) == Source::Manual);

  Round race{board.id, board.start, board.expires, board.Row()};
  auto  second               = race;
  second.id                  = "other";
  second.row.details_id      = 77;
  auto later                 = race;
  later.id                   = "later";
  later.expires              = now + 25h;
  later.row.scoring_deadline = later.expires;
  later.row.end              = 300;
  Round            sms{"solo", 100, board.expires,
                       MakeRow("Hunt", "SMS", {}, 200, FinalReward::Pending, {1, 4, 100}, board.deadlines, 12)};
  const std::array rounds{race, second, later, sms};
  const MapFilter  grouped{false, 1, true, true};
  MapView          view;
  view.Update(rounds, grouped, now);
  const auto& rows = view.rows;
  assert(rows.size() == 3 && view.timed_groups == 1 && rows[0].type == "SMS" && !rows[0].placement);
  assert(rows[1].id == board.id && rows[1].group_type == "SLB" && rows[1].title == "Hunt");
  assert(rows[1].Supports(RowAction::Open, now) && rows[1].Supports(RowAction::Scoring, now));
  assert(!rows[1].Supports(RowAction::Open, board.expires) && !rows[1].SameEvent(rows[2]));
  for (bool cards : {false, true}) {
    assert(GroupAt(rows, 0, cards).last && GroupAt(rows, 1, cards).first);
    assert(!GroupAt(rows, 1, cards).last && !GroupAt(rows, 2, cards).first);
    assert(rows[2].group_type == "SLB" && GroupAt(rows, 2, cards).last);
  }
  // The type connector must clear the rank under the SLB label for the whole group.
  for (auto labels : {EventTrackerLabels::kText, EventTrackerLabels::kBadge, EventTrackerLabels::kStripe}) {
    for (bool wrap : {false, true}) {
      for (size_t index : {1u, 2u}) {
        const auto group = GroupAt(rows, index, true);
        const auto cells = event_tracker::Arrange(EventTrackerStyle::kCards, wrap, false, 0, group.timer, 60);
        const auto rank  = event_tracker::LeaderboardRank(cells.count);
        const auto rail =
            event_tracker::TypeRail(cells, group.first, group.last, labels == EventTrackerLabels::kStripe,
                                    EventTrackerSkin::kGreen, EventTrackerStrip::kBand, false, rows[index].type);
        assert(rail.width > 0 && rail.x + rail.width <= rank.x);
      }
    }
  }
  assert(GroupAt(std::span(rows).first(2), 1, true).timer && GroupAt(std::span(rows).subspan(2), 0, true).first);
  view.Update(rounds, grouped, now + 1h);
  assert(rows.size() == 4 && rows.back().id == later.id);
  view.Update(rounds, grouped, board.expires);
  assert(rows.size() == 1 && rows.front().id == later.id);
}

static void CheckLeaderboardKinds()
{
  using namespace event_follow;
  using namespace std::chrono_literals;
  using event_leaderboard::Classify;
  using event_leaderboard::Kind;
  static_assert(!Classify(false, false, false) && !Classify(true, true, true));
  static_assert(Classify(true, false, false) == Kind::Solo);
  static_assert(Classify(false, true, false) == Kind::Alliance);
  static_assert(Classify(true, false, true) == Kind::CrossSolo);
  static_assert(Classify(false, true, true) == Kind::CrossAlliance);

  // Same title and deadline, four distinct boards. Never borrow rank or the gap to first.
  const auto now = Clock::time_point{} + 1h;
  Preview    list;
  const auto add = [&](Kind kind, std::string tag, int rank, int64_t score) {
    Item item{tag, 100, event_leaderboard::Solo(kind), false, "Race - " + tag, {}, now + 2h, Track::Leaderboard, 200};
    item.details_id        = 1000 + static_cast<int64_t>(list.items.size());
    item.deadlines.scoring = item.expires;
    item.placement         = event_leaderboard::Placement{rank, score, {}, kind};
    assert(item.Label() == tag && MenuTitle(item) == "Race");
    assert(DisplayTitle("Race - SMS", tag) == "Race - SMS");
    list.Include(item);
  };
  add(Kind::Solo, "SLB", 11, 77600);
  add(Kind::Alliance, "ALB", 3, 1030750);
  add(Kind::CrossSolo, "XSLB", 8, 9300);
  add(Kind::CrossAlliance, "XALB", 11, 15800);
  list.Finish();
  assert(list.items.size() == 4);
  Choices picks;
  assert(!Apply(list, list, {Action::Solo}, 4, picks));
  assert(!Apply(list, list, {Action::Alliance}, 4, picks));
  assert(Apply(list, list, {Action::Toggle, 0}, 4, picks));
  assert(Apply(list, list, {Action::Toggle, 1}, 4, picks));
  assert(picks.Selected("SLB") && picks.Selected("ALB") && !picks.Selected("XALB"));
  assert(Apply(list, list, {Action::All}, 4, picks) && picks.ids.size() == 4);
  assert(Apply(list, list, {Action::ClearBulk}, 4, picks) && picks.ids.size() == 2);
  auto stale                     = list;
  stale.items[1].placement->kind = Kind::CrossAlliance;
  assert(!Apply(list, stale, {Action::Toggle, 1}, 4, picks));

  MapView            map;
  std::vector<Round> rounds;
  for (auto& item : list.items) {
    rounds.push_back({item.id, item.start, item.expires, item.Row()});
    assert(rounds.back().WatchesOtherScores(now));
    map.ObserveStandings(item.id, item.start, item.end, item.details_id, *item.placement, {item.details_id}, now,
                         item.expires);
    item.DescribeLeaderboard(map, now);
    assert(item.progress.starts_with("#" + std::to_string(*item.placement->position) + "  "));
  }
  auto& other = stale.items[1];
  assert(!map.DisplayPlacement(other.id, other.start, other.end, other.details_id, *other.placement, now).gap);
  map.Update(rounds, {false, 0, true, true}, now);
  assert(map.rows.size() == 4);
  for (size_t i = 0; i < map.rows.size(); ++i) {
    const auto& row = map.rows[i];
    assert(row.type == row.id && row.group_type == row.id && row.title == "Race");
    assert(row.placement && row.placement->gap == row.details_id);
    assert(row.Supports(RowAction::Open, now) && row.Supports(RowAction::Scoring, now));
    assert(!row.Supports(RowAction::Open, now + 2h));
    assert(GroupAt(map.rows, i, true).first && GroupAt(map.rows, i, true).last);
  }
  assert(list.items[1].progress.find("1,030,750 pts") != std::string::npos);
  assert(list.items[3].progress.find("15,800 pts") != std::string::npos);
  auto changed  = *rounds[1].row.placement;
  changed.score = 1030800;
  assert(!rounds[1].KeepPlacement(changed, false));
  assert(!map.DisplayPlacement("ALB", 100, 200, rounds[1].row.details_id, changed, now).gap);
}

static void CheckLeaderboardComparisons()
{
  using namespace event_follow;
  using namespace std::chrono_literals;
  auto            now = Clock::time_point{} + 1h;
  const MapFilter filter{true, 0, true};
  Round           board{"race", 100, now + 2h,
                        MakeRow("Hunt", "SLB", "520,600 pts", 200, FinalReward::Pending, {}, {now + 2h, {}}, -42)};
  const auto      passive = [&](std::optional<int64_t> gap) {
    board.row.placement = event_leaderboard::Placement{26, 520'600, gap};
    board.row.progress  = event_leaderboard::Progress(*board.row.placement);
  };
  passive(29'400);
  MapView    view;
  const auto observe = [&](std::optional<int64_t> leader) {
    view.ObserveStandings(board.id, board.start, board.row.end, board.row.details_id, *board.row.placement, {leader},
                          now, board.expires);
  };

  const auto displayed = [&] {
    return view.DisplayPlacement(board.id, board.start, board.row.end, board.row.details_id, *board.row.placement, now);
  };

  // Startup can show the game's passive leader without ever opening the standings.
  view.Update({&board, 1}, filter, now);
  assert(view.rows.front().progress == "520,600 pts · 29,400 to #1");
  assert(event_tracker::LeaderboardBar(*view.rows.front().placement).span == 550'000);
  now += 10min;
  view.Invalidate();
  view.Update({&board, 1}, filter, now);
  assert(view.rows.front().placement->gap == 29'400);

  // A fresh standings response takes precedence without mutating the underlying event.
  assert(displayed().gap == 29'400);
  observe(79'400);
  assert(displayed().gap == 79'400);
  view.Update({&board, 1}, filter, now + 10s);
  assert(view.rows.size() == 1 && view.rows.front().progress == "520,600 pts · 79,400 to #1");
  assert(event_tracker::LeaderboardBar(*view.rows.front().placement).span == 600'000);
  assert(board.row.placement->gap == 29'400 && board.row.progress == "520,600 pts · 29,400 to #1");
  now += 10min;
  view.Invalidate();
  view.Update({&board, 1}, filter, now);
  assert(view.rows.front().placement->gap == 79'400);

  // The drawer describes the same round without overwriting or evicting its passive sample.
  Item item{board.id, board.start, true, false, "Hunt", "", board.expires, Track::Leaderboard, board.row.end};
  item.details_id = board.row.details_id;
  item.placement  = board.row.placement;
  item.DescribeLeaderboard(view, now);
  assert(item.progress == "#26  " + view.rows.front().progress && item.Row().placement == board.row.placement);
  item.details_id = 77;
  item.DescribeLeaderboard(view, now);
  assert(item.progress == "#26  " + board.row.progress);

  // Late score notifications and full or partial standings can share the saved ID but belong to another round.
  const auto late = [&](int64_t start, int64_t end, int64_t native_id) {
    view.ForgetComparison(board.id, start, end, native_id);
    for (const auto gaps : {event_leaderboard::Gaps{}, event_leaderboard::Gaps{500}})
      view.ObserveStandings(board.id, start, end, native_id, *board.row.placement, gaps, now, board.expires);
    view.Invalidate();
    view.Update({&board, 1}, filter, now);
    assert(view.rows.front().placement->gap == 79'400);
  };
  late(10, 90, 12);
  late(100, 200, 77);
  late(100, 201, -42);
  view.ForgetComparison(board.id, board.start, board.row.end, board.row.details_id);
  assert(displayed().gap == 29'400);
  view.Update({&board, 1}, filter, now);
  assert(view.rows.front().placement->gap == 29'400 && view.comparisons.empty());
  view.ObserveStandings(board.id, 10, 90, 12, *board.row.placement, {500}, now, board.expires);
  observe(79'400);
  view.Update({&board, 1}, filter, now);
  assert(view.rows.front().placement->gap == 79'400);

  // A leader-only change in the event invalidates the override, even for an unchanged player.
  passive(109'400);
  view.Invalidate();
  view.Update({&board, 1}, filter, now);
  assert(view.comparisons.empty() && view.rows.front().progress == "520,600 pts · 109,400 to #1");
  observe(125'000);
  observe(std::nullopt);
  view.Update({&board, 1}, filter, now);
  assert(view.comparisons.empty() && view.rows.front().placement->gap == 109'400);
  passive(std::nullopt);
  observe(0);
  view.Update({&board, 1}, filter, now);
  assert(view.rows.front().progress == "520,600 pts · Tied with #1");
  const auto tie = event_tracker::LeaderboardBar(*view.rows.front().placement);
  assert(tie.count == 1 && tie.earned == 1);
  observe(650);
  view.Update({&board, 1}, filter, now);
  assert(view.rows.front().progress == "520,600 pts · 650 to #1");
  item.details_id = board.row.details_id;
  item.placement  = board.row.placement;
  item.DescribeLeaderboard(view, now);
  assert(item.progress == "#26  " + view.rows.front().progress && !item.placement->gap);
  const auto bar = event_tracker::LeaderboardBar(*view.rows.front().placement);
  assert(bar.count == 1 && !bar.earned && bar.span == 521'250);
  const auto half = event_tracker::LeaderboardBar({3, 500, 500});
  assert(event_tracker::PipFill({0, 0, 60, 9}, half.span, 500).width == 30);
  assert(!event_tracker::LeaderboardBar({1, 123}).count);
  assert(!event_tracker::LeaderboardBar({0, 0}).count);
  for (bool wrap : {false, true}) {
    const auto cells = event_tracker::Arrange(EventTrackerStyle::kCards, wrap, false, 0, true, 60);
    const auto rank  = event_tracker::LeaderboardRank(cells.count);
    assert(rank.x + rank.width < cells.count.x && rank.y >= cells.type.y + cells.type.height);
    assert(rank.y + rank.height <= cells.timer.y);
  }
  observe(std::nullopt);
  view.Update({&board, 1}, filter, now);
  assert(!view.rows.front().placement->gap && view.rows.front().progress == "520,600 pts");
  assert(view.comparisons.empty());
  const auto mismatch = [&](auto change) {
    observe(650);
    auto changed = board;
    change(changed);
    view.Update({&changed, 1}, filter, now);
    assert(view.rows.front().placement == changed.row.placement);
    view.Invalidate();
    view.Update({&board, 1}, filter, now);
    assert(!view.rows.front().placement->gap); // Returning to an old value cannot revive a discarded comparison.
  };
  mismatch([](Round& r) { ++r.start; });
  mismatch([](Round& r) { ++r.row.end; });
  mismatch([](Round& r) { ++r.row.details_id; });
  mismatch([](Round& r) { r.row.placement.reset(); });
  mismatch([](Round& r) { r.row.placement->position = 27; });
  mismatch([](Round& r) { r.row.placement->score = 520'601; });
  mismatch([](Round& r) { r.row.placement->gap = 100; });

  // A later standings response can change the leader's score when no passive gap is available.
  constexpr event_tracker::CardProgress fractions{.pips = EventTrackerPips::kFraction};
  static_assert(!fractions.For("SMS", 3, 4, 100).count);
  static_assert(fractions.For("DAILY", 3, 4, 100).count == 1 && fractions.For("AT", 2, 5, 0).count == 1);
  constexpr event_tracker::CardProgress bars{};
  constexpr event_tracker::CardProgress counts{.daily = EventTrackerTaskProgress::kCount,
                                               .at    = EventTrackerTaskProgress::kCount};
  observe(79'400);
  view.Update({&board, 1}, filter, now);
  assert(bars.For(*view.rows.front().placement).span == 600'000);
  now += 20s;
  assert(displayed().gap == 79'400);
  observe(129'400);
  assert(displayed().gap == 129'400);
  view.Update({&board, 1}, filter, now);
  assert(view.rows.front().progress == "520,600 pts · 129,400 to #1");
  assert(bars.For(*view.rows.front().placement).span == 650'000);
  assert(!counts.For(*view.rows.front().placement).count);
  view.Invalidate();
  now += 5min;
  view.Update({&board, 1}, filter, now);
  assert(view.rows.front().placement->gap == 129'400);

  observe(650);
  auto hidden                    = board;
  hidden.expires                 = now + 26h;
  hidden.row.placement->position = 27;
  view.Update({&hidden, 1}, {true, 1, true}, now);
  assert(view.rows.empty());
  view.Update({&board, 1}, filter, now + 1s);
  assert(!view.rows.front().placement->gap);

  observe(650);
  view.Update({&board, 1}, filter, board.expires - 1s);
  assert(view.rows.front().placement->gap == 650);
  now = board.expires;
  view.Update({&board, 1}, filter, now);
  assert(view.rows.empty() && view.comparisons.empty());
  observe(650);
  assert(view.comparisons.empty()); // A late response cannot revive the round.

  // An unfollowed board has no HUD redraw to prune a standings response.
  view.ObserveStandings("other", 300, 400, 80, {2, 500}, {100}, now, now + 1h);
  view.ExpireComparisons(now + 59min);
  assert(view.comparisons.size() == 1);
  view.ExpireComparisons(now + 1h);
  assert(view.comparisons.empty());
}

static void CheckMergedProgress()
{
  using namespace event_follow;
  using namespace std::chrono_literals;
  const auto now = Clock::time_point{} + 1h;
  const auto end = now + 2h;
  Round      round{"rally", 100, end,
                   MakeRow("Rally", "AMS", {}, 200, FinalReward::Pending, {2, 4, 5'700, 10'000}, {end, {}}, -87)};
  assert(round.WatchesOtherScores(now));
  assert(!round.WatchesOtherScores(end));
  // The same tier and target can have a new points gap, even without a local score change.
  Observation next{{2, 4, 5'700, 10'000}, FinalReward::Pending, {end + 1ms, {}}};
  assert(!next.ChangesProgress(round.row));
  next.standing.points_to_next = 1'400;
  assert(next.ChangesProgress(round.row));
  round.row.points_to_next = 1'400;
  assert(!next.ChangesProgress(round.row));
  next.standing = {3, 4, 1'400, 10'000};
  assert(next.ChangesProgress(round.row));
  next.standing = {4, 4, 0};
  next.reward   = FinalReward::Ready;
  assert(next.ChangesProgress(round.row));
  round.row.reward = FinalReward::Claimed;
  assert(!round.WatchesOtherScores(now));
  round.row.reward = FinalReward::Pending;
  for (auto type : {"SMS", "DAILY", "AT", "BP"}) {
    round.row.type = type;
    assert(!round.WatchesOtherScores(now));
  }
  round.row.type = "SLB";
  assert(round.WatchesOtherScores(now));
  round.row.details_id = 0;
  assert(!round.WatchesOtherScores(now));
}

static void CheckSingleTierEvent()
{
  using namespace event_follow;
  using namespace std::chrono_literals;
  constexpr int64_t target[] = {5'000'000};
  const auto        expires  = Clock::now() + 9h;
  for (const auto points : {0, 1'250'000, 5'000'000}) {
    const auto score = event_milestones::Measure(target, points);
    const bool done  = points == target[0];
    assert(score && score->total == 1 && score->reached == (done ? 1 : 0));
    assert(score->points_to_next == target[0] - points);
    Item    event{"war",
                  100,
                  true,
                  done,
                  "Inevitable War - SMS",
                  {},
                  expires,
                  Track::Milestones,
                  200,
                  done ? FinalReward::Ready : FinalReward::Pending,
                  *score,
                  {expires, {}}};
    Preview drawer;
    drawer.Include(event);
    drawer.Finish();
    Choices saved;
    assert(drawer.items.size() == 1 && drawer.Plan(Action::Solo, saved).add.size() == (done ? 0u : 1u));
    assert(Apply(drawer, drawer, {Action::Toggle, 0}, 1, saved) && saved.Selected(event.id));
    const auto row = drawer.items.front().Row();
    assert(row.type == "SMS" && row.total == 1 && row.reached == score->reached);
  }
}

static void CheckAllianceRefresh()
{
  using namespace event_follow;
  using namespace std::chrono_literals;
  constexpr int64_t hour  = 36'000'000'000;
  constexpr int64_t start = 638'700'012'000'000'000;
  constexpr int64_t ticks = start + 29 * hour;
  constexpr int64_t end   = start + 144 * hour;
  // The tournament has 4d 19h left. The next board refresh is in 19h.
  const auto reset = AllianceDeadline(start, 24, ticks, end);
  assert(reset && *reset == ticks + 19 * hour);
  assert(AllianceDeadline(start, 24, *reset - 1, end) == reset);
  assert(AllianceDeadline(start, 24, *reset, end) == *reset + 24 * hour);
  assert(AllianceDeadline(start, 8, ticks, end) == ticks + 3 * hour);
  assert(AllianceDeadline(start, 24, ticks, ticks + hour) == ticks + hour);
  assert(!AllianceDeadline(start, 0, ticks, end) && !AllianceDeadline(start, -1, ticks, end));
  assert(!AllianceDeadline(start, INT64_MAX, ticks, end) && !AllianceDeadline(start, 24, start - 1, end));
  assert(!AllianceDeadline(start, 24, end, end));

  const auto now = Clock::now();
  auto    row = MakeRow("G7 UC Crystal", "AT", {}, end, FinalReward::Pending, *TaskStanding(0, 3570), {now + 19h, {}});
  Round   other{"other", start, now + 21h, {"Other", {}, ticks + 21 * hour}};
  MapView view;
  view.alliance = AllianceTask{42, {"crystal", start, now + 19h, row}, reset};
  const MapFilter filter{true, 1, true};
  view.Update({&other, 1}, filter, now);
  assert(view.rows.size() == 2 && view.rows[0].type == "AT" && view.rows[0].end == end);
  const auto clicked = view.rows[0];
  assert(clicked.details_id == 42 && clicked.Supports(RowAction::Open, now)
         && clicked.Supports(RowAction::Scoring, now));
  assert(!clicked.Supports(RowAction::None, now) && !clicked.Supports(RowAction::Open, now + 19h)
         && !clicked.Supports(RowAction::Scoring, now + 19h));
  assert(view.alliance->Matches(clicked, ticks) && !view.alliance->Matches(clicked, *reset));
  assert(clicked.TaskTooltipStanding(19, 3570) && !clicked.TaskTooltipStanding(19.2, 3570));
  auto refreshed             = clicked;
  refreshed.scoring_deadline = now + 43h;
  assert(!clicked.SameEvent(refreshed));
  assert(FormatRemaining(CountdownFor(view.rows[0], now).seconds) == "19h 00m");
  assert(view.alliance->UpdateScore(42, "crystal", start, end, *TaskStanding(1, 3570)));
  view.Update({&other, 1}, filter, now + 19h);
  assert(view.rows.size() == 1 && view.rows[0].id == "other");

  // Until cycle data arrives the score remains visible without a misleading event countdown.
  row.scoring_deadline.reset();
  view.alliance = AllianceTask{42, {"crystal", start, now + 115h, row}};
  view.Invalidate();
  view.Update({&other, 1}, filter, now);
  assert(view.rows.size() == 2 && view.rows.back().type == "AT" && !CountdownFor(view.rows.back(), now).seconds);
  assert(view.rows.back().Supports(RowAction::Open, now) && view.rows.back().Supports(RowAction::Scoring, now));
  assert(view.alliance->Matches(view.rows.back(), ticks) && !view.alliance->Matches(view.rows.back(), end));
}

static void CheckAllianceTask()
{
  using namespace event_follow;
  using namespace std::chrono_literals;
  const auto now      = Clock::now();
  const auto deadline = now + 2h;
  const auto score    = TaskStanding(1480, 4400);
  assert(score && score->points_to_next == 2920);
  const auto      row = MakeRow("Use Epic Officer", "AT", {}, 200, FinalReward::Pending, *score, {deadline, {}});
  MapView         map;
  const MapFilter filter{true, 0, true};
  map.alliance = AllianceTask{-42, {"officer", 100, deadline, row}};
  map.Update({}, filter, now);
  assert(map.rows.size() == 1 && map.rows.front().HasEvent());
  const auto clicked = map.rows.front();
  assert(clicked.details_id == -42 && clicked.Supports(RowAction::Open, now)
         && clicked.Supports(RowAction::Scoring, now));
  assert(map.alliance->Matches(clicked, 100) && !map.alliance->Matches(clicked, 99));
  for (const auto id : {0, -1, 42}) {
    auto other       = clicked;
    other.details_id = id;
    assert(!other.SameEvent(clicked) && !map.alliance->Matches(other, 100));
    if (id != 42)
      assert(!other.Supports(RowAction::Open, now) && !other.Supports(RowAction::Scoring, now));
  }
  assert(map.rows.front().reached == 1480 && map.rows.front().total == 4400);
  const auto next = *TaskStanding(1520, 4400);
  assert(!map.alliance->UpdateScore(42, "officer", 100, 200, next));
  assert(!map.alliance->UpdateScore(-42, "other", 100, 200, next));
  assert(!map.alliance->UpdateScore(-42, "officer", 99, 200, next));
  assert(!map.alliance->UpdateScore(-42, "officer", 100, 201, next));
  assert(!map.alliance->UpdateScore(-42, "officer", 100, 200, *TaskStanding(1520, 4500)));
  assert(map.alliance->UpdateScore(-42, "officer", 100, 200, next));
  assert(!map.alliance->UpdateScore(-42, "officer", 100, 200, *score));
  map.Invalidate();
  Round saved{"officer", 100, deadline, row};
  saved.row.type = "SMS";
  map.Update({&saved, 1}, filter, now);
  assert(map.rows.size() == 1 && map.rows.front().reached == 1520 && map.rows.front().type == "AT");
  assert(map.rows.front().SameEvent(clicked) && map.alliance->Matches(clicked, 150));
  map.ClearAllianceTask();
  map.Update({&saved, 1}, filter, now);
  assert(map.rows.size() == 1 && map.rows.front().type == "SMS");
  map.alliance = AllianceTask{
      17, {"ore", 101, now + 48h, MakeRow("Ore", "AT", {}, 300, FinalReward::Pending, *score, {now + 48h, {}})}};
  map.Invalidate();
  assert(!map.alliance->UpdateScore(-42, "officer", 100, 200, next));
  map.Update({&saved, 1}, {true, 1, true}, now);
  assert(map.rows.size() == 1 && map.rows.front().id == "officer");
  map.Update({&saved, 1}, filter, now);
  assert(map.rows.size() == 2 && map.rows.back().id == "ore");
  map.Update({}, filter, now + 48h);
  assert(map.rows.empty());
}

static void CheckEventTimers()
{
  using namespace event_follow;
  using namespace std::chrono_literals;
  const auto      now    = Clock::time_point{} + 1h;
  const auto      end    = now + 25h;
  const auto      expiry = end + 26 * 24h - 5min;
  const Deadlines schedule{end, expiry};
  Round           event{"id", 1, *schedule.VisibleUntil(FinalReward::Ready),
                        MakeRow("Event", "SMS", "Ready to Claim", 2, FinalReward::Ready, {4, 4, 0}, schedule)};
  auto&           row = event.row;
  assert(CountdownText(CountdownFor(row, now), false) == "1d 01h");
  assert(CountdownText(CountdownFor(row, end - 1ms), true) == "Ends in 1s");
  // Scoring ends without a new event notification. Keep the Ready row, even with a one-day filter.
  MapView                      view;
  const std::span<const Round> rounds(&event, 1);
  for (const auto when : {end - 1ms, end, end + 1h}) {
    view.Update(rounds, {true, 1, true}, when);
    assert(view.rows.size() == 1 && view.rows.front().reward == FinalReward::Ready);
    if (when >= end) {
      const auto timer = CountdownFor(view.rows.front(), when);
      assert(timer.kind == TimerKind::None && CountdownText(timer, true).empty()
             && CountdownText(timer, false).empty());
    }
  }
  view.Update(rounds, {true, 1, true}, expiry);
  assert(view.rows.empty());
  auto       collected = event;
  const auto request   = FinalClaim::Capture(collected, {4, 4, 0});
  assert(request && request->Confirm(collected, end + 1s));
  MapView after_claim;
  after_claim.Update({&collected, 1}, {true, 0, false}, end + 1s);
  assert(after_claim.rows.empty());

  for (const auto reward : {FinalReward::Pending, FinalReward::Unknown, FinalReward::Claimed}) {
    row.reward = reward;
    assert(CountdownFor(row, end).kind == TimerKind::None);
  }
  row.reward = FinalReward::Ready;
  for (const auto reset : {"DAILY", "AT"}) {
    row.type = reset;
    assert(CountdownText(CountdownFor(row, now), true) == "Resets in 1d 01h");
    assert(CountdownFor(row, end).kind == TimerKind::None);
  }
  row.type = "SMS";

  TimerLog                      log;
  std::vector<TimerLog::Sample> reports;
  const auto                    record = [&](uint64_t, const auto& sample, const auto&) { reports.push_back(sample); };
  log.Invalidate();
  log.Update(rounds, now, record);
  assert(reports.empty()); // No milestone schedule sample.
  event.reading = {1, 3};
  log.Invalidate();
  log.Update(rounds, now, record);
  assert(reports.size() == 1 && reports.back().selected == TimerKind::Scoring);
  ++event.reading.server_ticks;
  log.Invalidate();
  log.Update(rounds, now + 1s, record);
  log.Update(rounds, end - 1ms, record);
  assert(reports.size() == 1);
  log.Update(rounds, end, record);
  assert(reports.size() == 2 && reports.back().selected == TimerKind::None && reports.back().expiry == 3);
  event.reading.expire_ticks = -1;
  log.Invalidate();
  log.Update(rounds, end, record);
  assert(reports.size() == 3 && reports.back().retained);
  log.Reset(); // Turning diagnostics back on must report even an unchanged round.
  log.Update(rounds, end, record);
  assert(reports.size() == 4);
  // The first post-scoring notification can carry the final tier, a revised end and the claim together.
  row.reached          = 3;
  row.reward           = FinalReward::Pending;
  row.scoring_deadline = end + 1h;
  const Observation final{{4, 4, 0}, FinalReward::Claimed, {{}, expiry, {5, 6}}};
  const bool        renewed = final.Retire(event, 4, end);
  assert(!renewed); // No live Ready row preceded this late notification.
  log.Invalidate();
  log.Update(rounds, end, record);
  assert(reports.size() == 5 && reports.back().selected == TimerKind::None);
  assert(reports.back().reward == FinalReward::Claimed && reports.back().reached == 4 && reports.back().total == 4);
  assert(reports.back().end == 4 && reports.back().expiry == 6 && event.reading.server_ticks == 5);
  log.Invalidate();
  log.Update({}, end, record);
  assert(log.last.empty());
}

int main()
{
  CheckDetailFollow();
  CheckGroupedTracker();
  CheckTrackerBackground();
  CheckPhD();
  CheckTrackerFold();
  CheckTrackerReuse();
  CheckTrackerPages();
  CheckPipProgress();
  CheckProportionalPips();
  CheckEventTimers();
  CheckLastSeen();
  CheckRowShortcuts();
  CheckLeaderboardFollows();
  CheckLeaderboardKinds();
  CheckLeaderboardComparisons();
  CheckMergedProgress();
  CheckSingleTierEvent();
  CheckAllianceRefresh();
  CheckAllianceTask();
  CheckDailyGoals();
  CheckStartup();
  CheckCompletedTasks();
  for (int32_t target : {0, 5, 75, 125, 1'000, 5'216, 12'000, 999'999, 1'000'000, 1'000'000'000, INT32_MAX})
    CheckTrackerLayouts(target);
  using namespace event_follow;
  const Item sms{"voyage.sms", 100, true, false, "Voyage - SMS", "200 left", {}};
  const Item ams{"voyage.ams", 100, false, false, "Voyage - AMS", "10.4K left", {}};
  const Item complete{"strike.sms", 100, true, true, "Singular Strike", "Complete", {}};
  const Item direct{"calendar", 100, true, false, "Calendar", "1 left", {}};
  Preview    root;
  for (auto& item : {sms, ams, complete, direct, sms})
    root.Include(item);
  root.Finish();
  assert(root.items.size() == 4 && !root.unavailable);
  {
    // Remove an old claim-only round, then immediately add all unfinished tasks from the same drawer.
    auto old        = complete;
    old.id          = "ended";
    old.reward      = FinalReward::Ready;
    old.remove_only = true;
    Preview drawer  = root;
    drawer.Include(old);
    Choices picks{{old.id}, {}};
    drawer.PruneUnselected(picks);
    assert(Apply(drawer, drawer, {Action::Toggle, 4}, 5, picks));
    assert(!Apply(drawer, drawer, {Action::Toggle, 4}, 5, picks));
    drawer.PruneUnselected(picks);
    assert(drawer.items.size() == root.items.size());
    assert(Apply(drawer, root, {Action::All}, 5, picks));
    assert(picks.ids.size() == 3 && !picks.Selected(complete.id) && !picks.Selected(old.id));
    assert(Apply(drawer, root, {Action::Toggle, 2}, 5, picks) && picks.Selected(complete.id));
  }
  Restore retry;
  Choices followed;
  retry.Bind(followed);
  assert(!retry.Pending());
  followed.SetManual(sms.id, true);
  retry.Bind(followed);
  retry.Observe(nullptr);
  assert(!retry.Pending());
  retry.Bind(followed);
  assert(retry.Pending());
  Preview partial;
  partial.Include(ams);
  partial.unavailable = 1;
  retry.Observe(&partial);
  assert(!retry.Pending());
  retry.Bind(followed);
  assert(retry.Pending());
  retry.Observe(&root);
  retry.Bind(followed);
  assert(!retry.Pending());
  assert(MenuTitle(root.items[0]) == "Voyage" && MenuTitle(root.items[1]) == "Voyage");
  assert(root.items[0].title == "Voyage - SMS" && root.items[1].title == "Voyage - AMS");
  assert(MenuTitle(direct) == "Calendar");
  auto variant  = sms;
  variant.title = "Voyage - AMS";
  assert(MenuTitle(variant) == variant.title);
  variant.title = "Voyage - SMS (Heroic)";
  assert(MenuTitle(variant) == variant.title);
  variant.title = " - SMS";
  assert(MenuTitle(variant) == variant.title);

  Choices saved{{"prior", "calendar"}, {}};
  assert(saved.Origin("calendar") == Source::Manual);
  assert(root.Plan(Action::Solo, saved).add.size() == 1);
  assert(root.Plan(Action::All, saved).add.size() == 2);
  assert(!Apply(root, root, {Action::All}, 3, saved));
  assert((saved.ids == std::vector<std::string>{"prior", "calendar"}));
  assert(Apply(root, root, {Action::Solo}, 4, saved));
  assert((saved.ids == std::vector<std::string>{"prior", "calendar", "voyage.sms"}));
  assert(!Apply(root, root, {Action::Solo}, 4, saved));
  assert(Apply(root, root, {Action::All}, 4, saved));
  assert((saved.ids == std::vector<std::string>{"prior", "calendar", "voyage.sms", "voyage.ams"}));
  assert(!Apply(root, root, {Action::All}, 4, saved));
  assert(Apply(root, root, {Action::Toggle, 0}, 4, saved));
  assert((saved.ids == std::vector<std::string>{"prior", "calendar", "voyage.ams"}));
  assert(!Apply(root, root, {Action::Toggle, 2}, 3, saved));
  assert(!Apply(root, root, {Action::Toggle, 4}, 4, saved));

  auto changed = root;
  changed.items[0].start++;
  assert(!Apply(root, changed, {Action::Toggle, 0}, 4, saved));
  assert(!Apply(root, changed, {Action::All}, 4, saved));
  changed.Include(sms);
  changed.Finish();
  assert(changed.items.size() == 3 && changed.unavailable == 1);
  assert(!Apply(root, changed, {Action::Solo}, 4, saved));
  changed                   = root;
  changed.items[0].complete = true;
  assert(!Apply(root, changed, {Action::Toggle, 0}, 4, saved));
  changed.items[0].complete = false;
  changed.items[0].solo     = false;
  assert(!Apply(root, changed, {Action::Solo}, 4, saved));
  assert((saved.ids == std::vector<std::string>{"prior", "calendar", "voyage.ams"}));
  changed = root;
  std::swap(changed.items[0], changed.items[1]);
  assert(Apply(root, changed, {Action::Toggle, 0}, 4, saved));
  assert(saved.ids.back() == sms.id);
  assert(Apply(root, root, {Action::Toggle, 2}, 5, saved));
  assert(Apply(root, root, {Action::Toggle, 2}, 5, saved));
  assert(!saved.Selected(complete.id));
  Choices again;
  assert(Apply(root, root, {Action::Toggle, 2}, 5, again));
  assert(Apply(root, root, {Action::Clear}, 5, again));
  assert(Apply(root, root, {Action::Alliance}, 5, again));
  assert(again.ids == std::vector<std::string>{ams.id});

  // Older saves and card clicks have no bulk source. Additive shortcuts must not take ownership.
  assert(saved.Origin(sms.id) == Source::Manual && saved.Origin(ams.id) == Source::All);
  assert(!Apply(root, root, {Action::AskClear}, 8, saved));
  assert(!Apply(root, root, {Action::Cancel}, 8, saved));
  assert(Apply(root, root, {Action::ClearBulk}, 8, saved));
  assert((saved.ids == std::vector<std::string>{"prior", "calendar", "voyage.sms"}));
  assert(saved.bulk.empty());
  assert(!Apply(root, root, {Action::ClearBulk}, 8, saved));
  assert(Apply(root, root, {Action::Alliance}, 8, saved));
  assert(saved.Origin(ams.id) == Source::Ams);
  assert(!Apply(root, root, {Action::All}, 8, saved));
  assert(!Apply(root, root, {Action::Solo}, 8, saved));
  assert(saved.Origin(ams.id) == Source::Ams && saved.Origin(sms.id) == Source::Manual);
  saved.SetManual(ams.id, false);
  saved.SetManual(ams.id, true);
  assert(saved.bulk.empty() && saved.Origin(ams.id) == Source::Manual);

  // A pass can be solo. Neither participation shortcut should select it or a scoring task.
  auto pass     = direct;
  pass.id       = "pass";
  pass.track    = EventTrack(5);
  auto task     = direct;
  task.id       = "task";
  task.track    = EventTrack(6);
  auto track    = direct;
  track.id      = "track";
  track.track   = EventTrack(27);
  auto unknown  = direct;
  unknown.id    = "unclassified";
  unknown.track = EventTrack(-1);
  assert(pass.Label() == "PASS" && task.Label() == "BP" && track.Label() == "TRACK");
  assert(EventTrack(25) == Track::Pass && EventTrack(26) == Track::PassEvent);
  assert(EventTrack(0) == Track::Milestones && EventTrack(20) == Track::Meta);
  assert(EventTrack(21) == Track::Objective && !DetailsCategory(20) && !DetailsCategory(21));
  assert(!SeasonTask(EventTrack(20)) && !SeasonTask(EventTrack(21)));
  assert(MatchesEventTab(Track::Meta, true) && !MatchesEventTab(Track::Meta, false));
  assert(!MatchesEventTab(Track::Milestones, true) && MatchesEventTab(Track::Milestones, false));
  assert(!MatchesEventTab(Track::Objective, true) && !MatchesEventTab(Track::Objective, false));
  {
    event_meta::BindAttempts attempts;
    assert(attempts.Take("a") && attempts.Take("a") && attempts.Take("a") && !attempts.Take("a"));
    const Choices first_visit;
    assert(first_visit.ids.empty() && attempts.Waiting());
    attempts.Wake(Track::Milestones);
    assert(!attempts.Take("a"));
    attempts.Wake(Track::Objective);
    assert(!attempts.Waiting() && attempts.Take("a"));
    assert(attempts.Take("a") && attempts.Take("a") && !attempts.Take("a"));
    attempts.Wake(Track::Meta);
    assert(attempts.Take("a"));
    assert(attempts.Take("b"));
    attempts = {};
    assert(attempts.Take("b") && attempts.attempts == 1);
  }
  assert(AvailableObjective(1, 1) && AvailableObjective(2, 3) && !AvailableObjective(2, 1));
  assert(!AvailableObjective(0, 1) && !AvailableObjective(1, 0) && !AvailableObjective(1, -1));
  {
    auto overall = direct, goal = direct;
    overall.id                 = "crucible";
    overall.track              = EventTrack(20);
    const event_meta::Section refinery{1, 1}, hunt{1, 2}, tomorrow{2, 1};
    goal.id = refinery.Key(overall.id);
    assert(goal.id != hunt.Key(overall.id) && goal.id != tomorrow.Key(overall.id) && goal.id != refinery.Key("other"));
    const auto parsed = event_meta::Parse(goal.id);
    assert(parsed && parsed->section == refinery && parsed->parent == overall.id);
    assert(!event_meta::Parse("meta:1:0:a") && !event_meta::Parse("meta:1:1:") && !event_meta::Parse("meta:1:01:x"));
    assert(!event_meta::Parse("meta:-1:2:a") && !event_meta::Parse("meta:1:2147483648:x"));
    assert(event_meta::Parse(refinery.Key("a:b"))->parent == "a:b");
    goal.track                 = EventTrack(21);
    const int64_t thresholds[] = {1490, 1090, 890, 690, 500, 400, 300, 200, 100, 50};
    overall.standing           = *event_milestones::Measure(thresholds, 72);
    const auto step            = [](int64_t target, int64_t score) {
      const int64_t one[] = {target};
      return event_meta::Step{std::to_string(target), *event_milestones::Measure(one, score),
                              score >= target ? FinalReward::Claimed : FinalReward::Pending};
    };
    std::vector<event_meta::Step> steps;
    for (int64_t target : {4500000, 900000, 1800000, 2700000, 3600000})
      steps.push_back(step(target, 3600000));
    const auto measured = event_meta::Measure(steps);
    assert(measured && measured->reward == FinalReward::Pending);
    goal.standing = measured->standing;
    assert(goal.standing.reached == 4 && goal.standing.total == 5 && goal.standing.milestone_span == 900000);
    assert(goal.standing.milestone_spans[0] == 900000 && goal.standing.milestone_spans[4] == 900000);
    const auto pips = event_tracker::CardPips(false, goal.standing.reached, goal.standing.total);
    assert(pips.count == 5 && pips.earned == 4);
    assert(!event_meta::Measure({}) && !event_meta::Measure({steps[0], steps[0]}));
    steps[0] = step(4500000, 3900000);
    assert(event_meta::Measure(steps)->standing.points_to_next == 600000);
    steps[0] = step(4500000, 4500000);
    assert(event_meta::Measure(steps)->reward == FinalReward::Claimed);
    {
      const auto instant   = Clock::time_point{};
      const auto expires   = instant + std::chrono::hours(1);
      auto       completed = goal;
      completed.end        = 200;
      completed.reward     = FinalReward::Claimed;
      completed.standing   = event_meta::Measure(steps)->standing;
      completed.complete   = true;
      Round prior{completed.id, completed.start, expires, completed.Row()};
      auto  delayed  = completed;
      delayed.reward = FinalReward::Unknown;
      event_meta::Reconcile(delayed, prior, instant, false);
      assert(delayed.reward == FinalReward::Claimed && delayed.complete);
      delayed.reward = FinalReward::Unknown;
      ++delayed.end;
      event_meta::Reconcile(delayed, prior, instant, true);
      assert(delayed.reward == FinalReward::Unknown);
      delayed          = goal;
      delayed.end      = completed.end;
      prior.row.reward = FinalReward::Ready;
      event_meta::Reconcile(delayed, prior, instant, false);
      assert(delayed.reward == FinalReward::Ready && delayed.complete && delayed.standing.reached == 5);
      ++delayed.start;
      assert(!event_meta::SameRound(prior, delayed));
      --delayed.start;
      ++delayed.standing.total;
      assert(!event_meta::SameRound(prior, delayed));

      HudRow hud{completed.Row(), completed.id, completed.start};
      hud.scoring_deadline = expires;
      assert(hud.Supports(RowAction::Scoring, instant) && hud.Supports(RowAction::Open, instant));
      assert(!hud.Supports(RowAction::None, instant) && !hud.Supports(RowAction::Open, expires));
      hud.id = overall.id;
      assert(!hud.Supports(RowAction::Open, instant));
      hud.type = overall.Label();
      assert(hud.Supports(RowAction::Scoring, instant) && hud.Supports(RowAction::Open, instant));
      assert(!hud.Supports(RowAction::Scoring, expires));
      hud.scoring_deadline.reset();
      assert(!hud.Supports(RowAction::Open, instant));
      using Motion = event_meta::TabNavigation;
      Motion nav{hunt};
      assert(nav.Next(tomorrow, false) == Motion::Step::Day);
      nav.sent_day = true;
      assert(nav.Next(tomorrow, false) == Motion::Step::Wait);
      assert(nav.Next(refinery, true) == Motion::Step::Section);
      nav.sent_section = true;
      assert(nav.Next(refinery, false) == Motion::Step::Wait);
      assert(nav.Next(tomorrow, false) == Motion::Step::Cancel);
      assert(nav.Next(hunt, false) == Motion::Step::Wait);
      assert(nav.Next(hunt, true) == Motion::Step::Done);
    }
    steps[0].reward = FinalReward::Ready;
    assert(event_meta::Measure(steps)->reward == FinalReward::Ready);
    steps[1]         = step(900000, 300000);
    const auto mixed = event_meta::Measure(steps);
    assert(mixed && mixed->standing.reached == 4 && mixed->standing.milestone_span == 0);
    const auto separate = event_meta::Measure({step(100, 50), step(500, 20)});
    assert(separate && separate->standing.milestone_span == 0 && separate->standing.milestone_spans[0] == 0);
    assert(overall.Row().type == "META" && overall.Row().points_to_next == 28);
    assert(goal.Row().type == "GOAL" && goal.Row().points_to_next == 900000);

    // Equal 900K steps look the same in either mode. Exercise the full category-to-HUD path
    // with uneven cumulative targets and the second step half earned.
    const auto uneven = event_meta::Measure({step(1000, 300), step(100, 300), step(500, 300)});
    assert(uneven);
    auto category                         = goal;
    category.standing                     = uneven->standing;
    const auto                        row = category.Row();
    const event_tracker::CardProgress style{EventTrackerPips::kProportional};
    const auto                        progress = style.For(row.type, row.reached, row.total, row.milestone_span);
    assert(progress.count == 3 && progress.earned == 1 && progress.span == 400);
    const auto bars = event_tracker::ArrangePips({0, 0, 60, 20}, progress, style.pips, row.milestone_spans);
    assert(std::abs(bars[0].width - 5.4f) < 0.001f && std::abs(bars[1].width - 21.6f) < 0.001f);
    assert(std::abs(bars[2].width - 27.f) < 0.001f);
    const auto fill = event_tracker::PipFill(bars[1], progress.span, row.points_to_next);
    assert(std::abs(fill.width - 10.8f) < 0.001f);
    assert(style.For(overall.Row().type, overall.standing.reached, overall.standing.total, 0).count == 0);
    Preview meta;
    Choices picks;
    meta.Include(overall);
    meta.Include(goal);
    meta.Finish();
    assert(Apply(meta, meta, {Action::Toggle, 0}, 4, picks));
    assert(picks.Selected(overall.id) && !picks.Selected(goal.id));
    assert(Apply(meta, meta, {Action::Toggle, 1}, 4, picks));
    assert(Apply(meta, meta, {Action::Toggle, 0}, 4, picks));
    assert(!picks.Selected(overall.id) && picks.Selected(goal.id));
    auto recycled = meta;
    ++recycled.items[1].start;
    assert(!Apply(meta, recycled, {Action::Toggle, 1}, 4, picks));
    assert(picks.Selected(goal.id));
  }
  assert(sms.Label() == "SMS" && ams.Label() == "AMS");
  assert(sms.Row().type == "SMS" && sms.Row().title == "Voyage" && sms.title == "Voyage - SMS");
  assert(ams.Row().type == "AMS" && ams.Row().title == "Voyage");
  assert(pass.Row().type == "PASS" && task.Row().type == "BP" && track.Row().type == "TRACK");
  assert(unknown.Row().type == "—" && DisplayTitle("Voyage - AMS", unknown.Label()) == "Voyage - AMS");
  assert(DisplayTitle("Voyage - SMS", pass.Label()) == "Voyage - SMS");
  // Season Passes shares the saved list with Events, but each drawer sees its own eligible tasks.
  assert(SeasonTask(EventTrack(26)) && !SeasonTask(EventTrack(25)));
  Preview season;
  for (const auto& item : {pass, task, track, unknown, sms, complete})
    if (SeasonTask(item.track))
      season.Include(item);
  season.Finish();
  assert(season.items.size() == 3 && season.items.front().id == task.id);
  Choices mixed;
  mixed.SetManual(ams.id, true);
  mixed.SetManual(sms.id, true);
  assert(!Apply(root, season, {Action::All}, 4, mixed));
  assert(!Apply(season, root, {Action::Toggle, 0}, 4, mixed));
  assert(Apply(season, season, {Action::All}, 4, mixed));
  assert((mixed.ids == std::vector<std::string>{ams.id, sms.id, task.id}));
  assert(mixed.Origin(sms.id) == Source::Manual && mixed.Origin(task.id) == Source::All);
  assert(Apply(season, season, {Action::Toggle, 0}, 4, mixed));
  assert((mixed.ids == std::vector<std::string>{ams.id, sms.id}));
  for (const auto& item : {pass, task, track, unknown})
    root.Include(item);
  root.Finish();
  assert(root.Plan(Action::Solo, saved).Empty() && root.Plan(Action::Alliance, saved).Empty());
  assert(root.Plan(Action::All, saved).add.size() == 4);
  assert(!Apply(root, root, {Action::All}, 7, saved));
  assert(saved.ids.size() == 4 && saved.bulk.empty());
  assert(Apply(root, root, {Action::All}, 8, saved));
  assert(saved.bulk.size() == 4 && saved.Origin(pass.id) == Source::All);
  auto stale           = root;
  stale.items[0].track = Track::Pass;
  assert(!Apply(root, stale, {Action::ClearBulk}, 8, saved));
  assert(!Apply(root, stale, {Action::Clear}, 8, saved));
  assert(saved.ids.size() == 8 && saved.bulk.size() == 4);
  assert(Apply(root, root, {Action::Clear}, 8, saved));
  assert(saved.ids.empty() && saved.bulk.empty());

  saved.SetManual("outside", true);
  assert(Apply(root, root, {Action::Alliance}, 8, saved));
  assert(Apply(root, root, {Action::Solo}, 8, saved));
  assert(Apply(root, root, {Action::All}, 8, saved));
  assert(saved.Origin(ams.id) == Source::Ams && saved.Origin(sms.id) == Source::Sms);
  assert(!saved.Selected(complete.id));
  assert(Apply(root, root, {Action::Toggle, 0}, 8, saved));
  assert(!saved.bulk.contains(sms.id));
  assert(Apply(root, root, {Action::Toggle, 0}, 8, saved));
  assert(saved.Origin(sms.id) == Source::Manual);
  // A bulk choice can outlast the round. The global clear actions cover off-list IDs too.
  Preview empty;
  assert(Apply(empty, empty, {Action::ClearBulk}, 8, saved));
  assert((saved.ids == std::vector<std::string>{"outside", sms.id}) && saved.bulk.empty());
  assert(Apply(empty, empty, {Action::Clear}, 8, saved));
  assert(saved.ids.empty() && saved.bulk.empty());

  constexpr int64_t tiers[]  = {1000, 500, 100};
  auto              progress = event_milestones::Measure(tiers, 300);
  assert(progress && progress->total == 3 && progress->reached == 1 && progress->points_to_next == 200);
  progress = event_milestones::Measure(tiers, 1000);
  assert(progress && progress->reached == 3 && progress->points_to_next == 0 && !progress->milestone_span);
  const auto single   = event_milestones::Resolve(*progress, 1);
  const auto multiple = event_milestones::Resolve(*progress, 2);
  assert(single && single->first == 3 && multiple && multiple->first == 2);
  assert(!event_milestones::Resolve(*progress, 0) && !event_milestones::Resolve(*progress, 4));
  assert(!event_milestones::Measure(tiers, -1));
  constexpr int64_t target[]      = {6};
  auto              task_progress = event_milestones::Measure(target, 0);
  assert(task_progress && task_progress->total == 1 && !task_progress->reached && task_progress->points_to_next == 6);
  task_progress = event_milestones::Measure(target, 6);
  assert(task_progress && task_progress->reached == 1 && !task_progress->points_to_next);
  assert(!event_milestones::Measure({}, 0));

  // Neither the score nor a missing Claim button proves a reward was collected.
  assert(ResolveFinalReward(true, false) == FinalReward::Ready);
  assert(ResolveFinalReward(false, true) == FinalReward::Claimed);
  assert(ResolveFinalReward(false, false) == FinalReward::Unknown);
  assert(ResolveFinalReward(true, true) == FinalReward::Unknown);
  assert(ResolveFinalReward(false, {}) == FinalReward::Unknown);
  assert(ResolveFinalReward({}, {}) == FinalReward::Unknown);
  assert(ResolveFinalReward(true, {}) == FinalReward::Ready);

  // The same active round can appear in two groups with different reward snapshots.
  auto old         = complete;
  old.end          = 200;
  old.reward       = FinalReward::Ready;
  old.progress     = "Ready to Claim";
  auto claimed     = old;
  claimed.reward   = FinalReward::Claimed;
  claimed.progress = "Complete";
  for (const bool claimed_first : {true, false}) {
    Preview grouped;
    grouped.Include(claimed_first ? claimed : old);
    grouped.Include(claimed_first ? old : claimed);
    grouped.Finish();
    assert(grouped.items.size() == 1 && !grouped.unavailable);
    assert(grouped.items.front().reward == FinalReward::Claimed && grouped.items.front().progress == "Complete");
  }

  // A claim period and the next scoring round can both be in a grouped tab on login.
  auto next     = old;
  next.start    = old.end;
  next.end      = 300;
  next.complete = false;
  next.reward   = FinalReward::Pending;
  next.progress = "5 left";
  for (const bool newest_first : {true, false}) {
    Preview recurring;
    recurring.Include(newest_first ? next : old);
    recurring.Include(newest_first ? old : next);
    recurring.Finish();
    assert(recurring.items.size() == 1 && recurring.items.front().start == next.start && !recurring.unavailable);
  }

  using namespace std::chrono_literals;
  const auto now = Clock::time_point{} + 500 * 24h;
  {
    // A successful popup claim can precede any change to the game's per-tier flags.
    auto ready       = old;
    ready.standing   = {4, 4, 0};
    ready.deadlines  = {now + 2h, now + 3h};
    ready.details_id = -42;
    Round round{ready.id, ready.start, now + 3h, ready.Row()};
    assert(!round.ConflictsWith(ready.start, -42));
    assert(round.ConflictsWith(ready.start, 42));
    assert(round.ConflictsWith(ready.start, 0));
    assert(!round.ConflictsWith(next.start, 42));
    const auto claim = FinalClaim::Capture(round, ready.standing);
    assert(claim && !FinalClaim::Capture(round, {3, 4, 10}) && !FinalClaim::Capture(round, {3, 3, 0}));
    auto other           = round;
    other.row.details_id = 42;
    assert(!claim->Confirm(other, now));
    other.row.details_id = 0;
    assert(!claim->Confirm(other, now) && !other.ConflictsWith(ready.start, -42));
    other = round;
    other.start++;
    assert(!claim->Confirm(other, now));
    other    = round;
    other.id = "different";
    assert(!claim->Confirm(other, now));
    assert(!claim->Confirm(round, now + 3h));
    assert(claim->Confirm(round, now) && !claim->Confirm(round, now));
    assert(round.row.reward == FinalReward::Claimed && round.expires == now + 2h);
    MapView view;
    view.Update({&round, 1}, {true, 0, true}, now);
    assert(view.rows.empty());
    view.Update({&round, 1}, {true, 0, false}, now);
    assert(view.rows.size() == 1 && view.rows[0].reward == FinalReward::Claimed);
    Observation stale{ready.standing, FinalReward::Ready, ready.deadlines};
    stale.Reconcile(round, round.start, round.row.end, now, false);
    assert(stale.reward == FinalReward::Claimed);

    round.row     = ready.Row();
    round.expires = now + 3h;
    round.row.scoring_deadline.reset();
    assert(claim->Confirm(round, now) && round.expires == now && !round.Expired(now));
    view.Invalidate();
    view.Update({&round, 1}, {true, 0, false}, now);
    assert(view.rows.empty());
  }

  assert(FormatRemaining(-1).empty() && FormatRemaining(0).empty());
  assert(FormatRemaining(38) == "38s" && FormatRemaining(60) == "1m 00s");
  assert(FormatRemaining(42 * 60 + 8) == "42m 08s" && FormatRemaining(3600) == "1h 00m");
  assert(FormatRemaining(9 * 3600 + 15 * 60) == "9h 15m" && FormatRemaining(86400) == "1d 00h");
  assert(FormatRemaining((2 * 24 + 4) * 3600) == "2d 04h");

  auto timed              = sms;
  timed.end               = 300;
  timed.standing          = {1, 3, 200, 400, {100, 400, 500}};
  timed.deadlines.scoring = now + 1s + 1ms;
  const auto row          = timed.Row();
  assert(row.end == timed.end && row.progress == timed.progress && row.reached == 1 && row.total == 3
         && row.points_to_next == 200 && row.milestone_span == 400
         && row.milestone_spans == timed.standing.milestone_spans);
  {
    // Costs can change without affecting the active tier or score. Invalidate cached geometry in that case.
    auto copy                     = timed;
    copy.standing.milestone_spans = {200, 400, 400};
    const HudRow original{row, timed.id, timed.start}, revised{copy.Row(), copy.id, copy.start};
    assert(revised != original && revised.SameEvent(original));
    Preview drawer;
    drawer.Include(copy);
    drawer.Include(timed);
    drawer.Include(copy);
    drawer.Finish();
    assert(drawer.items.size() == 1 && drawer.items[0].Row().milestone_spans == event_milestones::Spans{});
    assert(drawer.items[0].Row().milestone_span == 400);
  }
  {
    auto copy                    = timed;
    copy.standing.milestone_span = 500;
    const HudRow original{row, timed.id, timed.start}, revised{copy.Row(), copy.id, copy.start};
    assert(revised.milestone_span == 500 && revised != original && revised.SameEvent(original));
    // Duplicate cards agree on the points left but disagree on the segment size.
    Preview drawer;
    drawer.Include(timed);
    drawer.Include(copy);
    drawer.Include(timed);
    drawer.Finish();
    assert(drawer.items.size() == 1 && !drawer.items[0].Row().milestone_span);
    assert(drawer.items[0].Row().points_to_next == row.points_to_next);
  }
  assert(CountdownFor(row, now).seconds == 2 && CountdownFor(row, now + 1s).seconds == 1);
  assert(CountdownFor(row, now + 1s + 1ms).seconds == 0 && CountdownFor(row, now + 2s).seconds == 0);
  assert(CountdownFor(sms.Row(), now).seconds == 0);
  timed.standing.points_to_next = 199;
  assert(timed.Row() != row && timed.Row().progress == row.progress);

  // Even without a separate expiry, Ready keeps the scoring timer until scoring ends.
  timed.complete   = true;
  timed.standing   = {3, 3, 0, 0, row.milestone_spans};
  timed.progress   = "Ready to Claim";
  timed.reward     = FinalReward::Ready;
  const auto ready = timed.Row();
  assert(timed.deadlines.VisibleUntil(ready.reward) == row.scoring_deadline && CountdownFor(ready, now).seconds == 2);
  assert(CountdownText(CountdownFor(ready, now), true) == "Ends in 2s");
  assert(CountdownFor(ready, now + 2s).kind == TimerKind::None);
  timed.deadlines.expiry = now + 1h;
  const auto later       = timed.Row();
  assert(later != ready && later.end == ready.end && later.progress == ready.progress);
  assert(timed.deadlines.VisibleUntil(later.reward) == later.schedule_expiry
         && CountdownFor(later, now + 2s).kind == TimerKind::None);
  {
    // The last score can arrive after the HUD has hidden the unfinished round.
    const auto hidden_at = timed.deadlines.VisibleUntil(FinalReward::Pending);
    assert(hidden_at == row.scoring_deadline);
    Round pending{timed.id, timed.start, *hidden_at, row};
    pending.row.schedule_expiry = later.schedule_expiry;
    MapView view;
    view.Update(std::span(&pending, 1), {true, 0, true}, now + 2s);
    assert(view.rows.empty() && !pending.Expired(now + 2s) && pending.Expired(now + 1h));
    Observation late{timed.standing, FinalReward::Ready, {}};
    late.Reconcile(pending, timed.start, timed.end, now + 2s, true);
    assert(late.deadlines.VisibleUntil(late.reward) == later.schedule_expiry);

    Round       live{timed.id, timed.start, *later.schedule_expiry, later};
    Observation uncertain{{1, 3, 200, 400}, FinalReward::Unknown, {}};
    uncertain.Reconcile(live, timed.start, timed.end, now + 3s, true);
    assert(uncertain.reward == FinalReward::Ready && uncertain.standing.reached == 3
           && !uncertain.standing.milestone_span && uncertain.deadlines.expiry == later.schedule_expiry);
    assert(uncertain.standing.milestone_spans == row.milestone_spans);
    Observation collected{timed.standing, FinalReward::Claimed, {}};
    collected.Reconcile(live, timed.start, timed.end, now + 4s, true);
    assert(collected.reward == FinalReward::Claimed && !collected.deadlines.VisibleUntil(collected.reward));
    // The tab can confirm a claim on the next UTC day without a separate claim notification.
    auto expired = live;
    assert(!collected.Retire(expired, timed.end, *later.schedule_expiry));
    const bool first = collected.Retire(live, timed.end, now + 4s);
    assert(first && live.row.reward == FinalReward::Claimed);
    assert(!collected.Retire(live, timed.end, now + 5s));
    for (auto stale : {FinalReward::Unknown, FinalReward::Ready, FinalReward::Pending}) {
      Observation update{{}, stale, {}};
      update.Reconcile(live, timed.start, timed.end, now + 5s, true);
      assert(update.reward == FinalReward::Claimed);
    }
    Observation next_round{{}, FinalReward::Pending, {}};
    next_round.Reconcile(live, timed.end, timed.end + 100, now + 5s, true);
    assert(next_round.reward == FinalReward::Pending && !next_round.deadlines.expiry);
  }
  timed.deadlines.scoring.reset();
  assert(CountdownFor(timed.Row(), now + 2s).kind == TimerKind::None);

  std::vector<Round> rounds{{"later", 1, now + 48h + 1s, {"Later", "50 left", 300}},
                            {"tie1", 1, now + 48h, {"First", "100 left", 200}},
                            {"tie2", 1, now + 48h - 1ms, {"Second", "1 left", 200}},
                            {"season", 1, now + 10h, {"Season", "1/1", 100, FinalReward::Unknown}},
                            {"ready", 1, now + 15 * 24h, {"Reward", "Ready to Claim", 400, FinalReward::Ready}},
                            {"claimed", 1, now + 2h, {"Done", "Complete", 90, FinalReward::Claimed}},
                            {"expired", 1, now, {"Expired", "Ready to Claim", 50, FinalReward::Ready}}};
  MapView            map;
  MapFilter          filter{true, 2, true};
  map.Update(rounds, filter, now);
  assert(map.rows.size() == 4 && map.rows[0].title == "Season" && map.rows[1].title == "First"
         && map.rows[2].title == "Second" && map.rows[3].title == "Reward");
  // The clicked row follows the sort. Equal deadlines and recurring names do not identify an event.
  assert(map.rows[1].HasEvent() && map.rows[1].id == "tie1" && map.rows[2].id == "tie2");
  assert(!map.rows[1].SameEvent(map.rows[2]));
  auto different = map.rows[1];
  different.reached++;
  assert(different.SameEvent(map.rows[1]));
  different.start++;
  assert(!different.SameEvent(map.rows[1]));
  different = map.rows[1];
  different.end++;
  assert(!different.SameEvent(map.rows[1]));
  different.id = DailyKey("tie1");
  assert(!different.HasEvent());
  different      = map.rows[1];
  different.type = "DAILY";
  assert(!different.HasEvent());
  different       = map.rows[1];
  different.start = 0;
  assert(!different.HasEvent());
  assert(rounds.front().id == "later" && map.next_change == now + 1s);
  map.Update(rounds, filter, now + 999ms);
  assert(map.rows.size() == 4);
  map.Update(rounds, filter, now + 1s);
  assert(map.rows.size() == 5 && map.rows[3].title == "Later");
  map.Update(rounds, {false, 0, false}, now + 1s);
  assert(map.rows.size() == 6 && map.rows.front().title == "Later" && map.rows.back().title == "Done");
  map.Update(rounds, {true, 0, false}, now + 2h);
  assert(map.rows.size() == 5 && map.rows.front().title == "Season");

  // A final claim can empty the HUD. It never edits a checkmark or changes how a choice was made.
  Choices kept{{"season"}, {{"season", Source::All}}};
  rounds = {{"season", 1, now + 10h, {"Season", "Ready to Claim", 100, FinalReward::Ready}}};
  map.Invalidate();
  map.Update(rounds, filter, now);
  assert(map.rows.size() == 1 && map.rows[0].reward == FinalReward::Ready);
  rounds[0].row.reward = FinalReward::Claimed;
  map.Invalidate();
  map.Update(rounds, filter, now);
  assert(map.rows.empty() && kept.Selected("season") && kept.Origin("season") == Source::All);
  rounds = {{"season", 2, now + 72h, {"Season", "6 left", 500}}};
  map.Invalidate();
  map.Update(rounds, filter, now);
  assert(map.rows.empty());
  map.Update(rounds, filter, now + 24h);
  assert(map.rows.size() == 1 && map.rows[0].progress == "6 left");
  map.Update(rounds, filter, now + 72h);
  assert(map.rows.empty());
}

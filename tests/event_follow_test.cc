// Local fixture: zig c++ -std=c++23 -Isrc/mod tests/event_follow_test.cc -o event_follow_test
#include "features/event_follow.h"
#include "features/event_milestones.h"

#include <cassert>

int main()
{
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
  assert(!Apply(root, root, {Action::Toggle, 2}, 4, saved));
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
  saved.ids.push_back(complete.id);
  assert(Apply(root, root, {Action::Toggle, 2}, 5, saved));
  assert(!saved.Selected(complete.id));
  auto after_uncheck = root;
  after_uncheck.PruneCompleted(saved);
  assert(after_uncheck.items.size() == 3 && after_uncheck.items[2].id == direct.id);
  Choices again{{complete.id}, {}};
  auto    completed_visible = root;
  completed_visible.PruneCompleted(again);
  assert(completed_visible.items.size() == 4);
  assert(Apply(completed_visible, completed_visible, {Action::Clear}, 5, again));
  completed_visible.PruneCompleted(again);
  assert(Apply(completed_visible, after_uncheck, {Action::Alliance}, 5, again));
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
  assert(EventTrack(0) == Track::Milestones && EventTrack(20) == Track::Milestones);
  assert(sms.Label() == "SMS" && ams.Label() == "AMS");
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
  assert(progress && progress->reached == 3 && progress->points_to_next == 0);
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
}

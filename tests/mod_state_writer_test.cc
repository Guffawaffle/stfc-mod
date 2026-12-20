#include "mod_state_writer.h"
#include "pending_pin_order.h"
#include <condition_variable>
#include <iostream>
#include <map>
#include <stdexcept>

using namespace mod_state;
using namespace std::chrono_literals;
void Check(bool value)
{
  if (!value)
    throw std::runtime_error("state writer fixture failed");
}
int main()
{
  std::mutex              mutex;
  std::condition_variable wake;
  bool                    first_started = false, release = false;
  std::vector<StateEdit>  committed;
  const auto              owner = std::this_thread::get_id();
  StateWriter             writer(
      [&](const StateEdit& edit) {
        Check(std::this_thread::get_id() != owner);
        std::unique_lock lock(mutex);
        if (!first_started) {
          first_started = true;
          wake.notify_all();
          wake.wait(lock, [&] { return release; });
        }
        if (!edit.ids.empty() && edit.ids.front() == -1)
          return false;
        committed.push_back(edit);
        return true;
      },
      0ms);
  struct Unblock {
    std::mutex&              mutex;
    std::condition_variable& wake;
    bool&                    release;
    ~Unblock()
    {
      {
        std::lock_guard lock(mutex);
        release = true;
      }
      wake.notify_all();
    }
  } unblock{mutex, wake, release};
  pinned_ship_state::PendingPinOrder intent;
  StateEdit                          reserved{Group::ShipPins, {}, {}};
  reserved.ids.reserve(512);
  reserved.ids.push_back(1);
  reserved.legacy_names.reserve(32);
  reserved.legacy_names.emplace_back("unresolved");
  reserved.legacy_names.front().reserve(4096);
  const auto reserved_charge = sizeof(StateEdit) + reserved.ids.capacity() * sizeof(int64_t)
                               + reserved.legacy_names.capacity() * sizeof(std::string)
                               + reserved.legacy_names.front().capacity() + 1;
  Check(StateWriter::Charge(reserved) == reserved_charge);
  const auto first = writer.Submit(std::move(reserved));
  intent.Queue({{1}, {"unresolved"}}, first);
  {
    std::unique_lock lock(mutex);
    Check(wake.wait_for(lock, 3s, [&] { return first_started; }));
  }
  Check(writer.RetainedBytes() == reserved_charge); // Includes unused capacity while in flight.
  auto desired = *intent.Desired();
  desired.ids.push_back(2); // Second input composes against pending, not applied.
  auto latest = writer.Submit({Group::ShipPins, desired.ids, desired.legacy_names});
  intent.Queue(std::move(desired), latest);
  for (int index = 0; index < 1000; ++index) {
    auto next         = *intent.Desired();
    next.legacy_names = {"latest-" + std::to_string(index)};
    latest            = writer.Submit({Group::ShipPins, next.ids, next.legacy_names});
    Check(latest != 0 && writer.RetainedBytes() <= StateWriter::MaximumRetainedBytes);
    intent.Queue(std::move(next), latest);
  }
  const auto officer = writer.Submit({Group::OfficerOrder, {9, 8}, {}});
  const auto opacity = writer.Submit({Group::ConsoleOpacity, {}, {}, 91});
  Check(opacity);
  StateEdit follow{Group::EventFollows, {}, {}};
  using event_follow::Source;
  follow.event_follows        = {"first"};
  follow.event_follow_sources = {Source::Sms};
  follow.event_follow_days    = {{event_follow::Today()}};
  const auto old_follow       = writer.Submit(follow);
  follow.event_follows.reserve(16);
  follow.event_follows.front().reserve(4096);
  follow.event_follows.emplace_back("second");
  Check(!StateWriter::Charge(follow));
  follow.event_follow_sources = {Source::Manual, Source::All};
  Check(!StateWriter::Charge(follow));
  follow.event_follow_days.push_back({event_follow::Today()});
  follow.event_follow_sources.reserve(64);
  const auto follow_charge = sizeof(StateEdit) + follow.event_follows.capacity() * sizeof(std::string)
                             + follow.event_follow_sources.capacity() * sizeof(Source)
                             + follow.event_follow_days.capacity() * sizeof(event_follow::SeenDate)
                             + follow.event_follows.front().capacity() + follow.event_follows.back().capacity() + 2;
  Check(StateWriter::Charge(follow) == follow_charge);
  const auto latest_follow = writer.Submit(std::move(follow));
  Check(old_follow && latest_follow > old_follow && writer.Status(Group::EventFollows).revision == latest_follow);
  Check(officer && writer.Status(Group::ShipPins).revision == latest);
  Check(intent.Observe({first, SaveOutcome::Saved}) == decltype(intent)::Completion::Waiting);
  Check(intent.Observe(writer.Status(Group::ShipPins)) == decltype(intent)::Completion::Waiting);
  Check(!writer.Submit({Group::ShipPins, std::vector<int64_t>(StateWriter::MaximumEntries + 1), {}}));
  Check(!writer.Submit({Group::ShipPins, {}, {std::string(StateWriter::MaximumEditBytes, 'x')}}));
  const auto retained_before_rejections = writer.RetainedBytes();
  StateEdit  large_ids{Group::ShipPins, {}, {}};
  large_ids.ids.reserve(StateWriter::MaximumEditBytes / sizeof(int64_t) + 1);
  large_ids.ids.push_back(1);
  Check(!StateWriter::Charge(large_ids) && !writer.Submit(std::move(large_ids)));
  StateEdit large_slots{Group::ShipPins, {}, {}};
  large_slots.legacy_names.reserve(StateWriter::MaximumEditBytes / sizeof(std::string) + 1);
  large_slots.legacy_names.emplace_back("x");
  Check(!StateWriter::Charge(large_slots) && !writer.Submit(std::move(large_slots)));
  StateEdit large_string{Group::ShipPins, {}, {"x"}};
  large_string.legacy_names.front().reserve(StateWriter::MaximumEditBytes);
  Check(!StateWriter::Charge(large_string) && !writer.Submit(std::move(large_string)));
  StateEdit large_follow{Group::EventFollows, {}, {}};
  large_follow.event_follows.emplace_back("a");
  large_follow.event_follow_sources.push_back(Source::Manual);
  large_follow.event_follow_days.push_back({event_follow::Today()});
  large_follow.event_follows.front().reserve(StateWriter::MaximumEditBytes);
  Check(!StateWriter::Charge(large_follow) && !writer.Submit(std::move(large_follow)));
  StateEdit large_sources{Group::EventFollows, {}, {}};
  large_sources.event_follow_sources.reserve(StateWriter::MaximumEditBytes);
  Check(!StateWriter::Charge(large_sources) && !writer.Submit(std::move(large_sources)));
  Check(writer.RetainedBytes() == retained_before_rejections);
  {
    std::lock_guard lock(mutex);
    release = true;
  }
  wake.notify_all();
  const auto until = std::chrono::steady_clock::now() + 3s;
  while ((writer.Status(Group::ShipPins).outcome == SaveOutcome::Pending
          || writer.Status(Group::OfficerOrder).outcome == SaveOutcome::Pending
          || writer.Status(Group::EventFollows).outcome == SaveOutcome::Pending
          || writer.Status(Group::ConsoleOpacity).outcome == SaveOutcome::Pending)
         && std::chrono::steady_clock::now() < until)
    std::this_thread::yield();
  Check(intent.Observe(writer.Status(Group::ShipPins)) == decltype(intent)::Completion::Saved);
  Check(writer.Status(Group::EventFollows).outcome == SaveOutcome::Saved);
  auto applied = intent.Take();
  Check(applied.ids == std::vector<int64_t>({1, 2})
        && applied.legacy_names == std::vector<std::string>({"latest-999"}));
  Check(!intent.Desired());
  {
    std::lock_guard lock(mutex);
    Check(committed.size() == 5);
    Check(committed[0].ids == std::vector<int64_t>({1}));
    Check(committed[1].ids == applied.ids && committed[1].legacy_names == applied.legacy_names);
    Check(committed[2].group == Group::OfficerOrder);
    Check(committed[3].group == Group::ConsoleOpacity && committed[3].opacity_percent == 91);
    Check(committed[4].group == Group::EventFollows
          && committed[4].event_follows == std::vector<std::string>({"first", "second"})
          && committed[4].event_follow_sources == std::vector<Source>({Source::Manual, Source::All}));
  }
  const auto failed = writer.Submit({Group::ShipPins, {-1}, {}});
  intent.Queue({{-1}, {}}, failed);
  const auto failed_until = std::chrono::steady_clock::now() + 3s;
  while (writer.Status(Group::ShipPins).outcome == SaveOutcome::Pending
         && std::chrono::steady_clock::now() < failed_until)
    std::this_thread::yield();
  Check(intent.Observe(writer.Status(Group::ShipPins)) == decltype(intent)::Completion::Failed);
  intent.Take(); // Native applied remains {1,2} on failure.
  Check(applied.ids == std::vector<int64_t>({1, 2}));
  // Quit bypasses long debounce, closes admission before checking pending work and never waits for the commit.
  // Resume after a native veto permits later edits; failed writes still settle without becoming Saved.
  {
    std::mutex              quit_mutex;
    std::condition_variable quit_wake;
    bool                    entered = false, let_finish = false;
    StateWriter             quit_writer(
        [&](const StateEdit&) {
          std::unique_lock lock(quit_mutex);
          entered = true;
          quit_wake.notify_all();
          quit_wake.wait(lock, [&] { return let_finish; });
          return false;
        },
        30s);
    struct Release {
      std::mutex&              mutex;
      std::condition_variable& wake;
      bool&                    flag;
      ~Release()
      {
        {
          std::lock_guard lock(mutex);
          flag = true;
        }
        wake.notify_all();
      }
    } release_on_failure{quit_mutex, quit_wake, let_finish};
    const auto revision = quit_writer.Submit({Group::OfficerOrder, {3, 2, 1}, {}});
    Check(revision && !quit_writer.Drained());
    quit_writer.BeginDrain();
    Check(!quit_writer.Submit({Group::ShipPins, {2}, {}}));
    {
      std::unique_lock lock(quit_mutex);
      Check(quit_wake.wait_for(lock, 3s, [&] { return entered; }));
    }
    Check(!quit_writer.Drained()); // BeginDrain returned while native commit is deterministically paused.
    {
      std::lock_guard lock(quit_mutex);
      let_finish = true;
    }
    quit_wake.notify_all();
    const auto drain_deadline = std::chrono::steady_clock::now() + 3s;
    while (!quit_writer.Drained() && std::chrono::steady_clock::now() < drain_deadline)
      std::this_thread::yield();
    Check(quit_writer.Drained() && quit_writer.Status(Group::OfficerOrder).revision == revision
          && quit_writer.Status(Group::OfficerOrder).outcome == SaveOutcome::Failed);
    quit_writer.Resume();
    Check(quit_writer.Submit({Group::ShipPins, {2}, {}}));
    quit_writer.BeginDrain();
  }
  std::cout << "State writer: bounded active/latest pending, group ordering, exact durable receipts, composition and "
               "failure, normal quit drain and veto resumption passed\n";
}

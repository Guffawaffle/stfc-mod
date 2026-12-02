#include "runtime_config_writer.h"
#include <chrono>
#include <iostream>
#include <source_location>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace config_edit;
using namespace std::chrono_literals;
namespace
{
std::mutex                                         gate;
std::condition_variable                            changed;
bool                                               entered = false, released = false;
Outcome                                            first_result = Outcome::Saved;
std::vector<Request>                               requests;
std::thread::id                                    save_thread;
std::vector<std::chrono::steady_clock::time_point> save_times;
int                                                reports      = 0;
bool                                               block_report = false, release_report = false;
bool                                               fail_thread_start = false;

void Check(bool value, std::source_location location = std::source_location::current())
{
  if (!value)
    throw std::runtime_error("worker fixture failed at line " + std::to_string(location.line()));
}
Outcome Save(TomlEditor&, const std::filesystem::path&, const Request& request)
{
  std::unique_lock lock(gate);
  save_thread = std::this_thread::get_id();
  save_times.push_back(std::chrono::steady_clock::now());
  requests.push_back(request);
  if (requests.size() == 1) {
    entered = true;
    changed.notify_all();
    if (!changed.wait_for(lock, 5s, [] { return released; }))
      throw std::runtime_error("fixture timed out");
    return first_result;
  }
  return Outcome::Saved;
}
void Report(std::string_view, std::string_view, Outcome)
{
  std::unique_lock lock(gate);
  ++reports;
  changed.notify_all();
  if (block_report)
    Check(changed.wait_for(lock, 5s, [] { return release_report; }));
}
void Begin(Outcome result)
{
  entered = released = false;
  requests.clear();
  save_times.clear();
  reports      = 0;
  first_result = result;
  block_report = release_report = false;
}
void AwaitSave()
{
  std::unique_lock lock(gate);
  Check(changed.wait_for(lock, 5s, [] { return entered; }));
}
void Release()
{
  std::lock_guard lock(gate);
  released = true;
  changed.notify_all();
}
void AwaitCompletion(RuntimeConfigWriter& writer, std::uint64_t revision)
{
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  while (writer.LastCompletion().revision != revision || writer.HasWork()) {
    Check(std::chrono::steady_clock::now() < deadline);
    std::this_thread::yield();
  }
}
template <typename Function, typename Owner> std::thread StartWorker(Function function, Owner* owner)
{
  if (std::exchange(fail_thread_start, false))
    throw std::runtime_error("fixture thread-start failure");
  return std::thread(function, owner);
}
} // namespace

// Block at the real worker's save boundary to exercise scheduling deterministically.
#define CONFIG_EDIT_SAVE(editor, path, request) Save(editor, path, request)
#define CONFIG_EDIT_START_WORKER(...) StartWorker(__VA_ARGS__)
#include "../src/mod/runtime_config_writer.cc"

int main()
{
  try {
    for (auto outcome : {Outcome::Saved, Outcome::AlreadySaved, Outcome::Conflict, Outcome::IoError}) {
      Begin(outcome);
      RuntimeConfigWriter writer("unused", Report);
      Check(writer.Register("ui", "auto_confirm_instant_warp", Value{std::string("none")}));
      Check(writer.Submit("ui", "unregistered", std::string("invalid")) == 0);
      Check(writer.Submit("ui", "auto_confirm_instant_warp", std::string("warp")) == 1);
      AwaitSave();
      Check(writer.HasWork());
      Check(writer.GetStatus("ui", "auto_confirm_instant_warp").pending);
      Check(writer.GetStatus("ui", "auto_confirm_instant_warp").subject == Value{std::string("warp")});
      const auto status_sequence = writer.StatusSequence();
      // A duplicated definition never replaces the acknowledged comparison base.
      Check(writer.Register("ui", "auto_confirm_instant_warp", std::string("external")));
      Check(writer.Submit("ui", "auto_confirm_instant_warp", std::string("jump")) == 2);
      Check(writer.Submit("ui", "auto_confirm_instant_warp", std::string("none")) == 3);
      Check(writer.GetStatus("ui", "auto_confirm_instant_warp").subject == Value{std::string("none")});
      writer.Stop(false);
      Check(!writer.PollStopped());
      Check(writer.Submit("ui", "auto_confirm_instant_warp", std::string("warp")) == 0);
      Release();
      auto deadline = std::chrono::steady_clock::now() + 5s;
      while (!writer.PollStopped()) {
        Check(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
      }
      Check(!writer.HasWork());
      Check(requests.size() == 2);
      Check(requests[1].desired == Value{std::string("none")});
      const bool success = outcome == Outcome::Saved || outcome == Outcome::AlreadySaved;
      Check(requests[1].expected == std::optional<Value>{std::string(success ? "warp" : "none")});
      Check(reports == (success ? 0 : 1));
      Check(save_thread != std::this_thread::get_id());
      Check(writer.LastCompletion().revision == 3);
      Check(writer.LastCompletion().outcome == Outcome::Saved);
      const auto status = writer.GetStatus("ui", "auto_confirm_instant_warp");
      Check(status.revision == 3 && !status.pending && status.outcome == Outcome::Saved);
      Check(status.subject == Value{std::string("none")}); // Older in-flight warp cannot label the latest value.
      Check(writer.StatusSequence() > status_sequence);
    }
    Begin(Outcome::Saved);
    {
      RuntimeConfigWriter writer("unused");
      Check(writer.Register("ui", "auto_confirm_instant_warp", Value{std::string("none")}));
      writer.Submit("ui", "auto_confirm_instant_warp", std::string("warp"));
      AwaitSave();
      writer.Submit("ui", "auto_confirm_instant_warp", std::string("jump"));
      writer.Stop(false); // Force-close may arrive during an orderly drain.
      writer.RequestCancelPending();
      Check(writer.Submit("ui", "auto_confirm_instant_warp", std::string("none")) == 0);
      // Hold the force-close caller before Stop(true), while the active save
      // completes. Publication alone must prevent the queued save from starting.
      Release();
      auto deadline = std::chrono::steady_clock::now() + 5s;
      while (!writer.PollStopped()) {
        Check(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
      }
      Check(requests.size() == 1);
      Check(writer.LastCompletion().revision == 2);
      Check(writer.LastCompletion().outcome == Outcome::Cancelled);
      Check(writer.GetStatus("ui", "auto_confirm_instant_warp").subject == Value{std::string("jump")});
      writer.Stop(true);
    }
    Begin(Outcome::IoError);
    {
      RuntimeConfigWriter writer("unused", Report);
      Check(writer.Register("ui", "auto_confirm_instant_warp", Value{std::string("none")}));
      Check(writer.Register("graphics", "threshold", Value{0.5}));
      const auto failed = writer.Submit("ui", "auto_confirm_instant_warp", std::string("warp"));
      AwaitSave();
      Release();
      AwaitCompletion(writer, failed);
      Check(writer.HasFailures());
      Check(writer.GetStatus("ui", "auto_confirm_instant_warp").outcome == Outcome::IoError);
      AwaitCompletion(writer, writer.Submit("graphics", "threshold", 0.7));
      Check(writer.HasFailures()); // Saving B cannot hide A's failed save.
      Check(writer.GetStatus("graphics", "threshold").outcome == Outcome::Saved);
      Check(writer.GetStatus("ui", "auto_confirm_instant_warp").outcome == Outcome::IoError);
      AwaitCompletion(writer, writer.Submit("ui", "auto_confirm_instant_warp", std::string("jump")));
      Check(!writer.HasFailures()); // A later successful save of A clears it.
      Check(reports == 1);
    }
    Begin(Outcome::Saved);
    {
      RuntimeConfigWriter writer("unused");
      Check(writer.Register("ui", "auto_confirm_instant_warp", Value{std::string("none")}));
      fail_thread_start = true;
      Check(!writer.Submit("ui", "auto_confirm_instant_warp", std::string("warp")));
      Check(writer.HasFailure("ui", "auto_confirm_instant_warp") && writer.HasFailures() && !writer.HasWork());
      Check(writer.GetStatus("ui", "auto_confirm_instant_warp").subject == Value{std::string("warp")});
      Check(!writer.HasFailure("other", "unregistered"));
      const auto retry = writer.Submit("ui", "auto_confirm_instant_warp", std::string("jump"));
      AwaitSave();
      Release();
      AwaitCompletion(writer, retry);
      Check(!writer.HasFailures() && !writer.HasFailure("ui", "auto_confirm_instant_warp"));
    }
    Begin(Outcome::IoError);
    {
      block_report = true;
      RuntimeConfigWriter writer("unused", Report);
      Check(writer.Register("ui", "auto_confirm_instant_warp", Value{std::string("none")}));
      writer.Submit("ui", "auto_confirm_instant_warp", std::string("warp"));
      AwaitSave();
      Release();
      {
        std::unique_lock lock(gate);
        Check(changed.wait_for(lock, 5s, [] { return reports == 1; }));
        Check(writer.HasWork()); // Logging still executing must not look idle.
        writer.Stop(false);
        Check(!writer.PollStopped());
        release_report = true;
        changed.notify_all();
      }
    }
    Begin(Outcome::Saved);
    {
      RuntimeConfigWriter writer("unused");
      Check(writer.Register("ui", "auto_confirm_instant_warp", Value{std::string("none")}));
      Check(writer.Register("graphics", "threshold", Value{0.5}));
      Check(!writer.Submit("other", "unregistered", true));
      writer.Submit("ui", "auto_confirm_instant_warp", std::string("warp"));
      AwaitSave();
      Check(writer.Register("graphics", "late", Value{true})); // Lazy controls register after first use.
      writer.Submit("graphics", "threshold", 0.6, 150ms);
      writer.Submit("ui", "auto_confirm_instant_warp", std::string("jump"));
      writer.Submit("graphics", "threshold", 0.7, 150ms);
      writer.Stop(false); // Drain also flushes a slider whose delay has not expired.
      Release();
      const auto deadline = std::chrono::steady_clock::now() + 5s;
      while (!writer.PollStopped()) {
        Check(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
      }
      Check(requests.size() == 3);
      Check(requests[1].key == "auto_confirm_instant_warp" && requests[1].desired == Value{std::string("jump")});
      Check(requests[1].expected == std::optional<Value>{std::string("warp")});
      Check(requests[2].key == "threshold" && requests[2].desired == Value{0.7});
      Check(requests[2].expected == std::optional<Value>{0.5});
    }
    Begin(Outcome::Saved);
    std::chrono::steady_clock::time_point initial_submitted, replacement_submitted;
    {
      RuntimeConfigWriter writer("unused");
      Check(writer.Register("graphics", "threshold", Value{0.5}));
      initial_submitted = std::chrono::steady_clock::now();
      writer.Submit("graphics", "threshold", 0.6, 300ms);
      {
        std::unique_lock lock(gate);
        changed.wait_for(lock, 75ms, [] { return entered; });
      }
      replacement_submitted = std::chrono::steady_clock::now();
      const auto revision   = writer.Submit("graphics", "threshold", 0.7, 300ms);
      Release();
      AwaitCompletion(writer, revision); // Ordinary expiration, without Stop/quit flushing the delay.
    }
    // The test thread may resume after the first deadline on a busy runner.
    // Validate actual entry times, not a negative assertion made by a late observer.
    // Both an already-active first write and a coalesced replacement are valid;
    // the gated test above independently requires queued same-key coalescing.
    Check(requests.size() == 1 || requests.size() == 2);
    Check(requests.back().desired == Value{0.7});
    if (requests.size() == 2)
      Check(requests.front().desired == Value{0.6});
    for (std::size_t i = 0; i < requests.size(); ++i) {
      const auto submitted = requests[i].desired == Value{0.6} ? initial_submitted : replacement_submitted;
      Check(save_times[i] >= submitted + 300ms);
    }
    Begin(Outcome::Saved);
    {
      RuntimeConfigWriter writer("unused");
      Check(writer.Register("graphics", "threshold", Value{0.5}));
      writer.Submit("graphics", "threshold", 0.9, 10s);
      writer.Stop(true); // Cancellation must wake a delayed writer promptly.
      const auto deadline = std::chrono::steady_clock::now() + 5s;
      while (!writer.PollStopped()) {
        Check(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
      }
      Check(requests.empty());
    }
    Begin(Outcome::Saved);
    {
      RuntimeConfigWriter writer("unused");
      Check(writer.Register("ui", "mode", Value{std::string("none")}));
      const auto first = writer.Submit("ui", "mode", std::string("warp"));
      AwaitSave();
      Release();
      AwaitCompletion(writer, first);
      writer.Stop(false);
      const auto deadline = std::chrono::steady_clock::now() + 5s;
      while (!writer.PollStopped()) {
        Check(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
      }
      Check(writer.Resume() && !writer.Resume());
      const auto second = writer.Submit("ui", "mode", std::string("jump"));
      AwaitCompletion(writer, second);
      Check(second > first && writer.GetStatus("ui", "mode").outcome == Outcome::Saved);
      Check(requests.size() == 2 && requests.back().expected == std::optional<Value>{std::string("warp")});
      writer.Stop(false);
      while (!writer.PollStopped()) {
        Check(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
      }
    }
    // Accepted manual file values establish the next optimistic comparison
    // base, without manufacturing a UI save receipt or bypassing owned work.
    Begin(Outcome::Saved);
    {
      RuntimeConfigWriter writer("unused");
      Check(writer.Register("ui", "mode", Value{std::string("none")}));
      const auto initial = writer.ObserveReload("ui", "mode");
      Check(initial.registered && !initial.busy && initial.version != 0
            && initial.acknowledged == Value{std::string("none")} && initial.owned_values.size() == 1);
      Check(!writer.ObserveReload("ui", "missing").registered);
      std::vector<RuntimeConfigWriter::ExternalValue> external{
          {{"ui", "mode"}, initial.version, Value{std::string("manual")}}};
      Check(writer.CanAdoptExternal(external) && writer.AdoptExternal(external));
      Check(!writer.CanAdoptExternal(external)); // Adoption invalidates the old observation.
      const auto adopted = writer.ObserveReload("ui", "mode");
      Check(adopted.acknowledged == Value{std::string("manual")} && adopted.version > initial.version
            && adopted.acknowledgement > initial.acknowledgement && writer.GetStatus("ui", "mode").revision == 0
            && !writer.HasFailures());
      const auto active = writer.Submit("ui", "mode", std::string("next"));
      AwaitSave();
      const auto during = writer.ObserveReload("ui", "mode");
      Check(during.busy && during.owned_values.size() == 2 && during.owned_values[0] == Value{std::string("manual")}
            && during.owned_values[1] == Value{std::string("next")} && during.status.pending
            && during.status.subject == Value{std::string("next")}
            && during.acknowledgement == adopted.acknowledgement);
      std::vector<RuntimeConfigWriter::ExternalValue> busy{
          {{"ui", "mode"}, during.version, Value{std::string("external")}}};
      Check(!writer.CanAdoptExternal(busy) && !writer.AdoptExternal(busy));
      const auto queued  = writer.Submit("ui", "mode", std::string("last"), 10s);
      const auto pending = writer.ObserveReload("ui", "mode");
      Check(queued > active && pending.busy && pending.owned_values.size() == 3
            && pending.owned_values[2] == Value{std::string("last")});
      writer.Stop(false);
      Release();
      AwaitCompletion(writer, queued);
      Check(requests.size() == 2 && requests[0].expected == Value{std::string("manual")}
            && requests[1].expected == Value{std::string("next")});
      const auto completed = writer.ObserveReload("ui", "mode");
      Check(!completed.busy && completed.owned_values.size() == 1
            && completed.acknowledged == Value{std::string("last")} && completed.version > pending.version
            && !completed.status.pending && completed.status.subject == completed.acknowledged
            && completed.acknowledgement > pending.acknowledgement);
    }
    Begin(Outcome::Saved);
    {
      RuntimeConfigWriter writer("unused");
      Check(writer.Register("ui", "mode", false));
      const auto                                      before = writer.ObserveReload("ui", "mode");
      std::vector<RuntimeConfigWriter::ReloadVersion> old{{{"ui", "mode"}, before.version}};
      const auto                                      revision = writer.Submit("ui", "mode", true);
      AwaitSave();
      Check(!writer.CanAdoptExternal({}, old));
      Release();
      AwaitCompletion(writer, revision);
      const auto after = writer.ObserveReload("ui", "mode");
      Check(!after.busy && !writer.CanAdoptExternal({}, old) && !writer.AdoptExternal({}, old));
      std::vector<RuntimeConfigWriter::ReloadVersion> current{{{"ui", "mode"}, after.version}};
      Check(writer.CanAdoptExternal({}, current) && writer.AdoptExternal({}, current)
            && writer.GetStatus("ui", "mode").revision == revision);
    }
    Begin(Outcome::Saved);
    {
      RuntimeConfigWriter writer("unused");
      Check(writer.Register("ui", "first", false) && writer.Register("ui", "second", true));
      Check(writer.Register("ui", "blocker", std::int64_t{0}));
      writer.Submit("ui", "blocker", std::int64_t{1});
      AwaitSave(); // The queued first-key edit cannot reach I/O while another key is held here.
      const auto first = writer.ObserveReload("ui", "first"), second = writer.ObserveReload("ui", "second");
      std::vector<RuntimeConfigWriter::ExternalValue> duplicate{{{"ui", "first"}, first.version, true},
                                                                {{"ui", "first"}, first.version, true}};
      Check(!writer.CanAdoptExternal(duplicate) && !writer.AdoptExternal(duplicate));
      std::vector<RuntimeConfigWriter::ExternalValue> batch{{{"ui", "first"}, first.version, true},
                                                            {{"ui", "second"}, second.version, false}};
      writer.Submit("ui", "first", true);
      Check(!writer.CanAdoptExternal(batch) && !writer.AdoptExternal(batch));
      Check(writer.ObserveReload("ui", "second").acknowledged == Value{true}
            && writer.ObserveReload("ui", "second").version == second.version);
      writer.Stop(true);
      Release();
      const auto deadline = std::chrono::steady_clock::now() + 5s;
      while (!writer.PollStopped()) {
        Check(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
      }
      Check(requests.size() == 1 && requests.front().key == "blocker");
    }
    Begin(Outcome::IoError);
    {
      RuntimeConfigWriter writer("unused", Report);
      Check(writer.Register("ui", "mode", Value{std::string("none")}));
      Check(writer.Register("graphics", "scale", 0.5));
      const auto failed = writer.Submit("ui", "mode", std::string("warp"));
      AwaitSave();
      Release();
      AwaitCompletion(writer, failed);
      const auto mode = writer.ObserveReload("ui", "mode"), scale = writer.ObserveReload("graphics", "scale");
      std::vector<RuntimeConfigWriter::ExternalValue> other{{{"graphics", "scale"}, scale.version, 0.8}};
      Check(writer.AdoptExternal(other) && writer.HasFailures() && writer.HasFailure("ui", "mode"));
      std::vector<RuntimeConfigWriter::ExternalValue> superseded{
          {{"ui", "mode"}, mode.version, Value{std::string("manual")}}};
      Check(writer.AdoptExternal(superseded) && !writer.HasFailures() && writer.GetStatus("ui", "mode").revision == 0);
      const auto subsequent = writer.Submit("ui", "mode", std::string("jump"));
      AwaitCompletion(writer, subsequent);
      Check(requests.back().expected == Value{std::string("manual")});
    }
    Begin(Outcome::Saved);
    {
      RuntimeConfigWriter writer("unused");
      Check(writer.Register("ui", "mode", Value{std::string("none")}));
      const auto                                      original = writer.ObserveReload("ui", "mode");
      std::vector<RuntimeConfigWriter::ExternalValue> unsupported{{{"ui", "mode"}, original.version, {}, false}};
      Check(writer.AdoptExternal(unsupported));
      const auto adopted = writer.ObserveReload("ui", "mode");
      Check(!adopted.acknowledged_representable && adopted.owned_values.empty()
            && writer.GetStatus("ui", "mode").revision == 0);
      Check(!writer.Submit("ui", "mode", std::string("warp")) && writer.HasFailures()
            && writer.GetStatus("ui", "mode").outcome == Outcome::Unsupported && requests.empty());
      const auto                                      rejected = writer.ObserveReload("ui", "mode");
      std::vector<RuntimeConfigWriter::ExternalValue> missing{{{"ui", "mode"}, rejected.version, {}, true}};
      Check(writer.AdoptExternal(missing) && !writer.HasFailures());
      Check(writer.ObserveReload("ui", "mode").owned_values == std::vector<std::optional<Value>>{std::nullopt});
      const auto created = writer.Submit("ui", "mode", std::string("warp"));
      AwaitSave();
      Release();
      AwaitCompletion(writer, created);
      Check(requests.size() == 1 && !requests[0].expected);
    }
    RuntimeConfigWriter idle("unused");
    idle.Stop(false);
    Check(idle.PollStopped());
    std::cout << "Runtime writer coalescing/drain/cancel and accepted external comparison-base fixtures passed\n";
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}

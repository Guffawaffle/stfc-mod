// Actual production uploader/CPR over the owned Python fixture listener only.
// No configuration files, game hooks, profile/account stores or game server.
#include "sync_diagnostics.h"
#define STFC_SYNC_FIXTURE_BATTLELOGS 1
#include "sync_fixture_state.h"

#include <cpr/cpr.h>

#include <algorithm>
#include <charconv>
#include <iostream>
#include <thread>

using namespace data_sync;
using sync_fixture::Check;
using sync_fixture::state;
using namespace std::chrono_literals;

namespace
{
std::string base, key;

json Control(const char* path, bool post = false)
{
  const cpr::Url    url{base + path};
  const cpr::Header headers{{"stfc-sync-token", key}};
  const auto        response =
      post ? cpr::Post(url, headers, cpr::Timeout{2000}, cpr::ConnectTimeout{500}, cpr::Redirect{false})
           : cpr::Get(url, headers, cpr::Timeout{2000}, cpr::ConnectTimeout{500}, cpr::Redirect{false});
  Check(response.status_code == 200, "owned loopback control failed");
  return json::parse(response.text);
}

template <typename Predicate> void Wait(Predicate&& predicate, const char* message)
{
  const auto deadline = Clock::now() + 8s;
  while (!predicate()) {
    Check(Clock::now() < deadline, message);
    std::this_thread::sleep_for(10ms);
  }
}

class Uploader
{
public:
  std::shared_ptr<Destination> destination = std::make_shared<Destination>();

  explicit Uploader(const std::string& path, uint64_t account = 0)
  {
    SyncTargetConfig options;
    options.url         = base + '/' + path;
    options.token       = key; // Generated synthetic fixture key, never a user token.
    options.account_generation = account;
    options.resources   = true;
    options.diagnostics = true;
    destination->delivery.Configure(options);
    {
      std::scoped_lock lock(state.mutex);
      state.targets.emplace(path, destination);
    }
    worker_ = std::thread(UploadTarget, std::weak_ptr(destination), path);
  }

  void Retire()
  {
    {
      std::scoped_lock lock(state.mutex);
      destination->delivery.Retire();
      std::erase_if(state.targets, [&](const auto& entry) { return entry.second == destination; });
      // Match the registry's ownership release. The in-flight production worker
      // alone keeps this retired destination alive until its response returns.
      destination.reset();
    }
    state.ready.notify_all();
  }

  void Join()
  {
    if (worker_.joinable())
      worker_.join();
  }

  ~Uploader()
  {
    if (destination) {
      std::scoped_lock lock(state.mutex);
      destination->unavailable = true;
      destination->delivery.Retire();
      destination->diagnostics.Close();
      std::erase_if(state.targets, [&](const auto& entry) { return entry.second == destination; });
    }
    state.ready.notify_all();
    Join();
  }

private:
  std::thread worker_;
};

void Resource(int amount)
{
  {
    std::scoped_lock lock(state.mutex);
    state.records.Apply(Stream::kResources, {{7, {{"rid", 7}, {"amount", amount}}}}, Update::kFull);
  }
  state.ready.notify_all();
}

bool Accepted(Destination& destination)
{
  std::scoped_lock lock(state.mutex);
  // Test-only planner observation can advance attempted bookkeeping, never ACK.
  // Bypass backoff: a future retry deadline must not masquerade as acceptance.
  // This fixture's sole resource key has already been attempted by the worker.
  return !destination.delivery.Next(state.records, Clock::time_point::max());
}

void RetryAndBestEffort()
{
  sync_fixture::Fresh();
  state.confirmed_account = 0;
  Uploader upload("retry", state.generation.load());
  Resource(10);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  Check(Control("/control/state").at("retry").at("ordinary").get<int>() == 0, "no uploads before owner confirmation");
  state.confirmed_account = state.generation.load();
  state.ready.notify_all();
  Wait([] { return Control("/control/state").at("retry").at("ordinary").get<int>() >= 2; }, "ordinary retry missing");
  Wait([&] { return Accepted(*upload.destination); }, "successful ordinary response was not acknowledged");
  PublishDiagnosticEvent("fixture", json{{"seq", uint64_t{1}}, {"session", "synthetic"}, {"event", "sample"}});
  Wait([] { return Control("/control/state").at("retry").at("diagnostic").get<int>() == 1; },
       "diagnostic attempt missing");
  Wait([&] { return upload.destination->diagnostics.Stats().count == 0; }, "diagnostic HTTP lease did not release");
  Check(state.diagnostic_drops.load() > 0, "failed best-effort diagnostic was not counted");
  Resource(11);
  Wait([] { return Control("/control/state").at("retry").at("ordinary").get<int>() >= 3; },
       "ordinary delivery stalled");
  Wait([&] { return Accepted(*upload.destination); }, "ordinary delivery after diagnostic did not acknowledge");
  Check(Control("/control/state").at("retry").at("diagnostic") == 1, "diagnostic failure was retried/coalesced");
}

void SealDuringResponse()
{
  sync_fixture::Fresh();
  Uploader upload("blocked");
  Resource(20);
  Wait([] { return Control("/control/state").at("blocked").at("entered").get<bool>(); },
       "response barrier not reached");
  const auto generation = state.generation.load();
  SealOrdinarySession(generation);
  Control("/control/release", true);
  // This tail observation is processed by the same uploader only after the
  // held ordinary response returns. It proves diagnostics remain independent.
  PublishDiagnosticEvent("fixture", json{{"seq", uint64_t{2}}, {"session", "synthetic"}, {"event", "tail"}});
  Wait([] { return Control("/control/state").at("blocked").at("diagnostic").get<int>() == 1; },
       "diagnostic tail missing");
  Wait([&] { return upload.destination->diagnostics.Stats().count == 0; }, "tail HTTP lease did not release");
  Check(!Accepted(*upload.destination), "held response acknowledged after the generation was sealed");
  Check(!OrdinarySessionOpen(generation), "sealed ordinary generation reopened");
}

void ConfigureDuringResponse()
{
  sync_fixture::Fresh();
  Uploader upload("configure");
  Resource(30);
  Wait([] { return Control("/control/state").at("configure").at("entered").get<bool>(); },
       "configuration response barrier not reached");
  {
    std::scoped_lock lock(state.mutex);
    auto             options = upload.destination->delivery.Config();
    options.url              = base + "/configured";
    upload.destination->delivery.Configure(options);
  }
  state.ready.notify_all();
  Control("/control/release/configure", true);
  // Keep the record and version unchanged: accepting the old response into the
  // new revision would incorrectly suppress this baseline altogether.
  Wait([] { return Control("/control/state").at("configured").at("ordinary").get<int>() == 1; },
       "changed target did not receive its own baseline");
  Wait([&] { return Accepted(*upload.destination); }, "new target configuration was not acknowledged");
}

void RetireDuringResponse()
{
  sync_fixture::Fresh();
  Uploader retired("retire");
  Resource(40);
  Wait([] { return Control("/control/state").at("retire").at("entered").get<bool>(); },
       "retirement response barrier not reached");
  const std::weak_ptr<Destination> old = retired.destination;
  retired.Retire();
  Check(!old.expired(), "issued request must retain its retired destination until the response returns");
  Uploader replacement("retire");
  Wait([] { return Control("/control/state").at("retire").at("ordinary").get<int>() == 2; },
       "re-added target did not receive a fresh baseline");
  Wait([&] { return Accepted(*replacement.destination); }, "re-added target baseline was not acknowledged");
  // The old HTTP attempt was already issued and may finish. It must not keep a
  // retired worker alive or share acknowledgements with the replacement.
  Control("/control/release/retire", true);
  retired.Join();
  Check(old.expired(), "retired uploader retained its destination after completing the issued request");
  Resource(41);
  Wait([] { return Control("/control/state").at("retire").at("ordinary").get<int>() == 3; },
       "replacement delivery stalled after the retired response returned");
  Wait([&] { return Accepted(*replacement.destination); }, "replacement delta was not acknowledged");
}
} // namespace

#include "battlelogs_cases.h"

int main(int argc, char** argv)
{
  try {
    Check(argc == 3 || argc == 4, "fixture requires its owned loopback URL and key, and optional local case");
    base                              = argv[1];
    key                               = argv[2];
    constexpr std::string_view prefix = "http://127.0.0.1:";
    Check(base.starts_with(prefix) && key.size() == 32
              && std::all_of(key.begin(), key.end(),
                             [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }),
          "only the generated local fixture selector is accepted");
    const auto port   = std::string_view(base).substr(prefix.size());
    unsigned   number = 0;
    const auto parsed = std::from_chars(port.data(), port.data() + port.size(), number);
    Check(parsed.ec == std::errc{} && parsed.ptr == port.data() + port.size() && number > 0 && number <= 65535,
          "invalid loopback port");
    Check(Control("/control/state").at("fixture") == key, "listener is not this owned synthetic fixture");
    if (argc == 4) {
      BattleLogsCases(argv[3]);
      Check(state.targets.empty(), "battle fixture target ownership did not drain");
      return 0;
    }
    RetryAndBestEffort();
    SealDuringResponse();
    ConfigureDuringResponse();
    RetireDuringResponse();
    BattleLogsCases("battle-native");
    Check(state.targets.empty() && state.diagnostic_budget.Count() == 0, "fixture ownership did not drain");
    std::cout << "Production sync uploader loopback checks passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}

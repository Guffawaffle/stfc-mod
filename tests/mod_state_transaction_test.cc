#include "config_save_fixture.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <nlohmann/json.hpp>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#if !_WIN32
#include <sys/wait.h>
#endif

std::filesystem::path fixture_path;
#define MOD_STATE_FIXTURE_PATH fixture_path
#include "../src/mod/mod_state.cc"

void Check(bool value, std::source_location where = std::source_location::current())
{
  if (!value)
    throw std::runtime_error("state transaction fixture failed at " + std::string(where.file_name()) + ":"
                             + std::to_string(where.line()));
}
void Child(const std::string& key)
{
  bool reported_contention = false;
  for (int index = 0; index < 30; ++index) {
    // Update deliberately gives up after a short lock wait. A competing writer
    // may still be busy; the fixture needs eventual commits, not immediate
    // success from every bounded attempt. Keep failures bounded as well.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!mod_state::Update([&](auto& state) { state[key] = state.value(key, 0) + 1; })) {
      if (!reported_contention) {
        std::ofstream marker(fixture_path.parent_path() / (key + ".contended"));
        marker.exceptions(std::ios::badbit | std::ios::failbit);
        marker << "contended";
        marker.close();
        reported_contention = true;
      }
      Check(std::chrono::steady_clock::now() < deadline);
      std::this_thread::yield();
    }
  }
}
bool AwaitContention()
{
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (std::chrono::steady_clock::now() < deadline) {
    if (std::filesystem::exists(fixture_path.parent_path() / "writerA.contended")
        && std::filesystem::exists(fixture_path.parent_path() / "writerB.contended"))
      return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return false;
}
std::string Bytes(const std::filesystem::path& path)
{
  std::ifstream file(path, std::ios::binary);
  Check(file.is_open());
  return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
void Write(std::string_view bytes)
{
  std::ofstream file(fixture_path, std::ios::binary | std::ios::trunc);
  file.exceptions(std::ios::badbit | std::ios::failbit);
  file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  file.close();
}
void ReadAndUpdatePolicy()
{
  Check(!mod_state::Read());
  Check(!mod_state::QueueShipPins({1}, {}) && !mod_state::QueueOfficerOrder({1}) && !mod_state::QueueConsoleOpacity(50)
        && !mod_state::QueueEventFollows({"demo"}));
  Check(mod_state::Status(mod_state::Group::ShipPins).outcome == mod_state::SaveOutcome::None);
  for (const auto malformed : {"{invalid", "[1,2]", "null"}) {
    Write(malformed);
    Check(!mod_state::Read() && Bytes(fixture_path) == malformed);
    Check(mod_state::Update([](auto& data) { data["recovered"] = true; }));
    const auto state = mod_state::Read();
    Check(state && state->at("version") == 1 && state->at("recovered") == true);
  }
  Write(R"({"unrelated":{"exact":"9223372036854775807"}})");
  Check(mod_state::Read().has_value());
  Check(mod_state::Update([](auto& data) { data["added"] = true; }));
  const auto accepted = mod_state::Read();
  Check(accepted && accepted->at("version") == 1 && accepted->at("unrelated").at("exact") == "9223372036854775807");
  for (const auto unsupported : {R"({"version":999,"future":"preserve"})", R"({"version":"1","future":"preserve"})",
                                 R"({"version":1.0,"future":"preserve"})"}) {
    Write(unsupported);
    Check(!mod_state::Read());
    Check(!mod_state::Update([](auto& data) { data["must_not_write"] = true; }));
    Check(Bytes(fixture_path) == unsupported);
  }
  Write(R"({"version":1,"unrelated":"preserve"})");
  const auto original = Bytes(fixture_path);
  Check(!mod_state::Update([](auto& data) {
    data["unrelated"] = "changed";
    throw std::runtime_error("synthetic update refusal");
  }));
  Check(Bytes(fixture_path) == original);
}
void EventFollowPolicy()
{
  using namespace mod_state;
  using json = nlohmann::json;
  Check(ReadEventFollows(json::object()).empty());
  Check(ReadEventFollows({{"event_follows", "invalid"}}).empty());
  Check(ReadEventFollows({{"version", 2}, {"event_follows", json::array({"future"})}}).empty());
  const std::string longest(StateWriter::MaximumEventIdBytes, 'x');
  const auto        too_long = longest + "x";
  auto entries = json::array({"abc", "", nullptr, 37, "abc", too_long, "ABC", std::string("a\0b", 3), longest});
  Check(ReadEventFollows({{"event_follows", entries}}) == std::vector<std::string>({"abc", "ABC", longest}));

  using event_follow::Source;
  const json legacy = {{"event_follows", json::array({"abc", "ABC", "third", "manual"})}};
  const auto picks  = ReadEventFollows(legacy);
  Check(ReadEventFollowSources(legacy, picks).empty());
  Check(ReadEventFollowSources({{"event_follow_sources", json::array({"sms"})}}, picks).empty());
  auto marked                    = legacy;
  marked["event_follow_sources"] = {
      {"abc", "sms"}, {"ABC", "ams"}, {"third", "all"}, {"orphan", "all"}, {"manual", "future"}};
  Check(ReadEventFollowSources(marked, picks)
        == event_follow::Sources{{"abc", Source::Sms}, {"ABC", Source::Ams}, {"third", Source::All}});
  marked["event_follow_sources"] = {{"abc", true}, {"ABC", nullptr}, {"third", 1}, {"manual", "SMS"}};
  Check(ReadEventFollowSources(marked, picks).empty());
  marked["event_follow_sources"] = {{"abc", "all"}};
  marked["version"]              = 2;
  Check(ReadEventFollowSources(marked, picks).empty());

  std::vector<std::string> ids{longest};
  while (ids.size() < StateWriter::MaximumEventFollows)
    ids.push_back(std::to_string(ids.size()));
  const auto revision = QueueEventFollows(ids);
  Check(revision != 0);
  auto excess = ids;
  excess.push_back("extra");
  Check(ReadEventFollows({{"event_follows", excess}}) == ids);
  Check(!QueueEventFollows(excess) && !QueueEventFollows({"valid", ""}) && !QueueEventFollows({too_long})
        && !QueueEventFollows({std::string("a\0b", 3)}));
  Check(Status(Group::EventFollows).revision == revision);
}
#if _WIN32
struct ChildProcess {
  PROCESS_INFORMATION process;
  ~ChildProcess()
  {
    // Reap only the process this fixture created before its private directory is removed.
    if (WaitForSingleObject(process.hProcess, 10000) != WAIT_OBJECT_0) {
      TerminateProcess(process.hProcess, 1);
      WaitForSingleObject(process.hProcess, 10000);
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
  }
  ChildProcess(const ChildProcess&) = delete;
  explicit ChildProcess(PROCESS_INFORMATION value)
      : process(value)
  {
  }
};
ChildProcess Start(const std::wstring& role, const std::wstring& nonce)
{
  wchar_t executable[32768];
  Check(GetModuleFileNameW(nullptr, executable, 32768) != 0);
  std::wstring command =
      L"\"" + std::wstring(executable) + L"\" --child \"" + fixture_path.native() + L"\" " + role + L" " + nonce;
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  Check(CreateProcessW(executable, command.data(), nullptr, nullptr, false, CREATE_NO_WINDOW, nullptr, nullptr,
                       &startup, &process));
  return ChildProcess(process);
}
void Finish(const ChildProcess& child)
{
  const auto& process = child.process;
  Check(WaitForSingleObject(process.hProcess, 10000) == WAIT_OBJECT_0);
  DWORD code = 1;
  Check(GetExitCodeProcess(process.hProcess, &code) && code == 0);
}
#endif
void AwaitDrain()
{
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (!mod_state::QuitDrained() && std::chrono::steady_clock::now() < deadline)
    std::this_thread::yield();
  Check(mod_state::QuitDrained());
}
void QuitDrainTransactions()
{
  using namespace mod_state;
  using event_follow::Source;
  uint64_t pins = 0, officers = 0, opacity = 0, follows = 0;
  {
    // An actual OS lock keeps all four admitted groups from committing before
    // the shared quit API closes admission. No game process or native quit is involved.
    StateFileLock held(fixture_path, 1);
    Check(held.acquired());
    EventFollowPolicy();
    pins     = QueueShipPins({8, 7}, {"unresolved-after-quit"});
    officers = QueueOfficerOrder({1, 2});
    opacity  = QueueConsoleOpacity(71);
    follows  = QueueEventFollows({"alpha/2026", "gamma", "alpha/2026", "beta", "manual"}, {{"alpha/2026", Source::Sms},
                                                                                           {"gamma", Source::All},
                                                                                           {"beta", Source::Ams},
                                                                                           {"manual", Source::Manual},
                                                                                           {"orphan", Source::All}});
    Check(pins && officers && opacity && follows);
    BeginQuitDrain();
    Check(!QuitDrained());
    Check(!QueueShipPins({99}, {}) && !QueueOfficerOrder({99}) && !QueueConsoleOpacity(99)
          && !QueueEventFollows({"late"}));
  }
  AwaitDrain();
  for (const auto [group, revision] : {std::pair{Group::ShipPins, pins},
                                       {Group::OfficerOrder, officers},
                                       {Group::ConsoleOpacity, opacity},
                                       {Group::EventFollows, follows}}) {
    const auto status = Status(group);
    Check(status.revision == revision && status.outcome == SaveOutcome::Saved);
  }
  const auto saved = Read();
  Check(saved && saved->at("pinned_ship_ids") == nlohmann::json::array({"8", "7"})
        && saved->at("event_follows") == nlohmann::json::array({"alpha/2026", "gamma", "beta", "manual"})
        && saved->at("event_follow_sources") == nlohmann::json{{"alpha/2026", "sms"}, {"gamma", "all"}, {"beta", "ams"}}
        && saved->at("legacy_pinned_ship_names") == nlohmann::json::array({"unresolved-after-quit"})
        && saved->at("officer_preset_order") == nlohmann::json::array({"1", "2"})
        && saved->at("dev_console").at("background_opacity_percent") == 71);
  Check(saved->at("writerA") == 30 && saved->at("writerB") == 30 && saved->at("unrelated").at("external") == "preserve"
        && saved->at("dev_console").at("other") == "keep");
  Check(ReadEventFollowSources(*saved, ReadEventFollows(*saved))
        == event_follow::Sources{{"alpha/2026", Source::Sms}, {"gamma", Source::All}, {"beta", Source::Ams}});
  // A direct re-selection of an old bulk ID clears its old origin, even when no IDs are left to add.
  ResumeAfterQuitVeto();
  Check(QueueEventFollows({"alpha/2026"}) > follows);
  BeginQuitDrain();
  AwaitDrain();
  const auto manual = Read();
  Check(manual && manual->at("event_follows") == nlohmann::json::array({"alpha/2026"})
        && !manual->contains("event_follow_sources"));

  // Passive updates must distinguish a transient sharing violation from a deleted selection file.
  const std::vector<std::string> picks{"alpha/2026"};
  auto                           seen = ReadEventLastSeen(*manual, picks);
  Check(seen.dates.size() == 1);
  const auto next_day = seen.dates.at(picks.front()).day + std::chrono::days{1};
  Check(seen.Observe(picks.front(), next_day));
#if _WIN32
  ResumeAfterQuitVeto();
  const auto locked = CreateFileW(fixture_path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  Check(locked != INVALID_HANDLE_VALUE);
  Check(QueueEventLastSeen(picks, seen));
  BeginQuitDrain();
  AwaitDrain();
  CloseHandle(locked);
  Check(Status(Group::EventLastSeen).outcome == SaveOutcome::Failed && Read() == manual);
#endif
  ResumeAfterQuitVeto();
  Check(QueueEventLastSeen(picks, seen));
  BeginQuitDrain();
  AwaitDrain();
  Check(Status(Group::EventLastSeen).outcome == SaveOutcome::Saved);
  Check(ReadEventLastSeen(*Read(), picks).dates.at(picks.front()).day == next_day);

  // A native veto reopens the existing owner. A refused future-version write
  // settles as Failed, remains byte-identical, and must not block the quit drain.
  ResumeAfterQuitVeto();
  const std::string future = R"({"version":2,"unrelated":"future"})";
  Write(future);
  const auto failed  = QueueShipPins({9}, {});
  const auto refused = QueueEventFollows({});
  Check(failed > pins && refused > follows);
  BeginQuitDrain();
  AwaitDrain();
  Check(Status(Group::ShipPins).revision == failed && Status(Group::ShipPins).outcome == SaveOutcome::Failed);
  Check(Status(Group::EventFollows).revision == refused && Status(Group::EventFollows).outcome == SaveOutcome::Failed);
  Check(Bytes(fixture_path) == future);

  ResumeAfterQuitVeto();
  Write(saved->dump());
  const auto retried = QueueShipPins({9}, {});
  const auto cleared = QueueEventFollows({});
  Check(retried > failed && cleared > refused);
  BeginQuitDrain();
  AwaitDrain();
  Check(Status(Group::ShipPins).revision == retried && Status(Group::ShipPins).outcome == SaveOutcome::Saved);
  Check(Status(Group::EventFollows).revision == cleared && Status(Group::EventFollows).outcome == SaveOutcome::Saved);
  const auto retried_state = Read();
  Check(retried_state && retried_state->at("pinned_ship_ids") == nlohmann::json::array({"9"})
        && retried_state->at("event_follows") == nlohmann::json::array()
        && !retried_state->contains("event_follow_sources"));
  ResumeAfterQuitVeto();
  std::cout << "State quit drain: real file groups, closed admission, failed receipt and veto recovery passed\n";
}
void RunTransaction()
{
  ConfigSaveFixtureDirectory fixture;
  fixture_path = fixture.Root() / "state.json";
  ReadAndUpdatePolicy();
  const auto nonce = std::to_string(static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()));
  {
    std::ofstream owner(fixture.Root() / "state-fixture-owner", std::ios::binary);
    owner.exceptions(std::ios::badbit | std::ios::failbit);
    owner << nonce;
    owner.close();
  }
  Write(R"({"version":1,"unrelated":{"external":"preserve"},"dev_console":{"other":"keep","background_opacity":0.5}})");
  {
    StateFileLock held(fixture_path, 1);
    Check(held.acquired());
    Check(!mod_state::TryUpdate([](auto& state) { state["must_not_write"] = true; }));
  }
#if _WIN32
  const std::wstring wide_nonce(nonce.begin(), nonce.end());
#endif
  // Both writers must first observe a real bounded lock refusal. Release only
  // after their acknowledgements, rather than relying on scheduler timing.
  auto held = std::make_unique<StateFileLock>(fixture_path, 1);
  Check(held->acquired());
#if _WIN32
  auto       first     = Start(L"writerA", wide_nonce);
  auto       second    = Start(L"writerB", wide_nonce);
  const auto contended = AwaitContention();
  held.reset();
  Finish(first);
  Finish(second);
  Check(contended);
#else
  const auto first = fork();
  Check(first >= 0);
  if (!first) {
    try {
      Child("writerA");
      _exit(0);
    } catch (...) {
      _exit(1);
    }
  }
  const auto second = fork();
  if (second < 0) {
    int status = 0;
    waitpid(first, &status, 0);
    Check(false);
  }
  if (!second) {
    try {
      Child("writerB");
      _exit(0);
    } catch (...) {
      _exit(1);
    }
  }
  int        first_status = 0, second_status = 0;
  const auto contended = AwaitContention();
  held.reset();
  const auto first_wait  = waitpid(first, &first_status, 0);
  const auto second_wait = waitpid(second, &second_status, 0);
  Check(contended);
  Check(first_wait == first && first_status == 0 && second_wait == second && second_status == 0);
#endif
  const auto state = mod_state::Read();
  Check(state && state->at("writerA") == 30 && state->at("writerB") == 30);
  Check(state->at("unrelated").at("external") == "preserve" && !state->contains("must_not_write"));
  Check(mod_state::PrepareAsync());
  Check(mod_state::PrepareAsync());
  Check(!mod_state::QueueConsoleOpacity(-1) && !mod_state::QueueConsoleOpacity(101));
  Check(mod_state::QueueShipPins({7, 8}, {"unresolved"}));
  Check(mod_state::QueueOfficerOrder({2, 1}));
  Check(mod_state::QueueConsoleOpacity(70));
  Check(mod_state::Update([](auto& data) {
    data["mod_update_checks"]["pre"]["last_attempt"]       = 17;
    data["mod_update_checks"]["pre"]["last_available_tag"] = "v1.1.9.5-guffa.8";
    data["mod_update_checks"]["release"]["ignored_tag"]    = "v1.1.9.5-guffa.9";
  }));
  const auto pre = mod_updates::Channel::Pre;
  Check(!mod_state::QueueUpdateIgnore("mod_update_checks", mod_updates::Channel::Release, "v2.6.0-rc.1"));
  Check(mod_state::QueueUpdateIgnore("mod_update_checks", pre, "v2.6.0"));
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while ((mod_state::Status(mod_state::Group::ShipPins).outcome == mod_state::SaveOutcome::Pending
          || mod_state::Status(mod_state::Group::OfficerOrder).outcome == mod_state::SaveOutcome::Pending
          || mod_state::Status(mod_state::Group::ConsoleOpacity).outcome == mod_state::SaveOutcome::Pending
          || mod_state::Status(mod_state::Group::UpdateIgnore).outcome == mod_state::SaveOutcome::Pending)
         && std::chrono::steady_clock::now() < deadline)
    std::this_thread::yield();
  Check(mod_state::Status(mod_state::Group::ConsoleOpacity).outcome == mod_state::SaveOutcome::Saved);
  const auto saved = mod_state::Read();
  Check(saved && saved->at("writerA") == 30 && saved->at("writerB") == 30);
  Check(saved->at("dev_console").at("other") == "keep");
  Check(saved->at("dev_console").at("background_opacity_percent") == 70);
  Check(!saved->at("dev_console").contains("background_opacity"));
  Check(saved->at("officer_preset_order") == nlohmann::json::array({"2", "1"}));
  Check(saved->at("pinned_ship_ids") == nlohmann::json::array({"7", "8"}));
  Check(mod_state::Status(mod_state::Group::UpdateIgnore).outcome == mod_state::SaveOutcome::Saved);
  Check(saved->at("mod_update_checks").at("pre").at("last_attempt") == 17);
  Check(saved->at("mod_update_checks").at("pre").at("ignored_tag") == "v2.6.0");
  Check(saved->at("mod_update_checks").at("release").at("ignored_tag") == "v1.1.9.5-guffa.9");
  Check(saved->at("mod_update_checks").at("pre").at("last_available_tag") == "v1.1.9.5-guffa.8");
  Check(mod_state::QueueUpdateIgnore("mod_update_checks", pre, ""));
  const auto clear_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (mod_state::Status(mod_state::Group::UpdateIgnore).outcome == mod_state::SaveOutcome::Pending
         && std::chrono::steady_clock::now() < clear_deadline)
    std::this_thread::yield();
  const auto cleared = mod_state::Read();
  Check(cleared && cleared->at("mod_update_checks").at("pre").at("last_attempt") == 17);
  Check(!cleared->at("mod_update_checks").at("pre").contains("ignored_tag"));
  Check(cleared->at("mod_update_checks").at("pre").at("last_available_tag") == "v1.1.9.5-guffa.8");
  QuitDrainTransactions();
  Check(!mod_state::Update([](auto& data) { data["version"] = 999; }));
  std::ofstream(fixture_path) << R"({"version":999,"unrelated":"future"})";
  Check(!mod_state::Update([](auto& data) { data["new"] = 1; }));
  std::ifstream read(fixture_path);
  const auto    future = nlohmann::json::parse(read);
  Check(future.at("version") == 999 && future.at("unrelated") == "future" && !future.contains("new"));
  std::cout << "State transaction: bounded lock refusals, two-process latest RMW, unrelated fields and version refusal "
               "passed\n";
}

#if _WIN32
int wmain(int count, wchar_t** arguments)
{
  try {
    if (count == 5 && std::wstring_view(arguments[1]) == L"--child") {
      const auto supplied  = std::filesystem::path(arguments[2]);
      const auto directory = std::filesystem::canonical(supplied.parent_path());
      const auto temporary = std::filesystem::canonical(std::filesystem::temp_directory_path());
      Check(directory.parent_path() == temporary
            && directory.filename().string().starts_with("stfc-config-save-fixture-")
            && supplied.filename() == "state.json");
      const std::wstring_view role = arguments[3];
      Check(role == L"writerA" || role == L"writerB");
      const std::wstring_view proof = arguments[4];
      Check(!proof.empty() && proof.find_first_not_of(L"0123456789") == std::wstring_view::npos);
      const std::string nonce(proof.begin(), proof.end());
      Check(Bytes(directory / "state-fixture-owner") == nonce);
      fixture_path = directory / "state.json";
      Child(role == L"writerA" ? "writerA" : "writerB");
      return 0;
    }
    Check(count == 1);
    RunTransaction();
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
#else
int main(int count, char**)
{
  try {
    Check(count == 1);
    RunTransaction();
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
#endif

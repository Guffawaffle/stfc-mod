// Isolated native frontend fixture. Production parsing, release selection,
// window procedure and shared presentation run against disposable data. The
// filesystem/package and HTTP boundaries below cannot reach a game or network.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef STFC_PROFILES_HOST
#define STFC_PROFILES_HOST 1
#endif
#include "mod_update_windows.h"
#include <Windows.h>
#include <algorithm>
#include <atomic>
#include <filesystem>
#include <future>
#include <iostream>
#include <map>
#include <mutex>
#include <stdexcept>
#include <stfc_profiles/windows_maintenance.h>
#include <thread>

namespace fixture
{
using namespace std::chrono_literals;
enum class Network {
  Full,
  FeedOffline,
  HistoryOffline,
  Offline,
  BadManifest,
  HistoryPreviews,
  HistoryPreviewsNoFeed,
  HistoryBudget,
  HistoryBudgetNoFeed,
  HistoryLatePublication,
  PreviewSelection,
  NewerPreview,
  WrongPreManifest,
  CompatibleRecommendation
};
std::filesystem::path    game;
std::atomic<Network>     network     = Network::Full;
std::atomic_bool         hold_lookup = false, allow_lookup = true, hold_reinstall = false, allow_reinstall = true;
std::atomic_bool         incomplete_install = false;
std::atomic_int          observations = 0, reinstalls = 0, backups = 0, network_calls = 0;
std::atomic_int          shortcut_repairs = 0, profile_repairs = 0;
std::string              interrupted_id;
std::size_t              games_running     = 0;
std::atomic_int          reopen_reviews    = 0;
std::atomic_int          history_responses = 0;
std::string              installed = "2.8.0", details = "Fixture: actual disk state; no recovery record is required.";
std::string              observed_state   = "recognized signed release";
bool                     signed_publisher = true, local_test_build = false, retained_pre_backup = false;
std::string              restore_version = "2.6.2";
std::string              last_tag;
std::atomic_bool         backup_available = false, needs_handoff = false, hold_backup = false, allow_backup = true;
bool                     retained_backups = false;
std::atomic_int          handoffs = 0, waits = 0;
std::wstring             relayed_arguments;
std::atomic_bool         last_newer_only = false;
std::mutex               network_mutex;
std::vector<std::string> urls;

void Check(bool condition, const char* message)
{
  if (!condition)
    throw std::runtime_error(message);
}
template <class Predicate> void Wait(Predicate&& predicate, const char* message)
{
  const auto deadline = GetTickCount64() + 10000;
  while (GetTickCount64() < deadline) {
    if (predicate())
      return;
    std::this_thread::sleep_for(10ms);
  }
  throw std::runtime_error(message);
}

std::wstring Text(HWND control)
{
  std::wstring text(GetWindowTextLengthW(control) + 1, L'\0');
  text.resize(GetWindowTextW(control, text.data(), static_cast<int>(text.size())));
  return text;
}

struct Directory {
  std::filesystem::path parent, path;
  Directory()
  {
    wchar_t    temporary[32768]{};
    const auto length = GetTempPathW(32768, temporary);
    Check(length && length < 32768, "Could not locate the fixture temporary directory.");
    parent = std::filesystem::canonical(temporary);
    path   = parent
             / (L"stfc-mod-maintenance-fixture-" + std::to_wstring(GetCurrentProcessId()) + L"-"
                + std::to_wstring(GetTickCount64()));
    Check(std::filesystem::create_directory(path), "Could not create a unique fixture directory.");
    game = path;
  }
  ~Directory()
  {
    // Delete only this generated fixture, with its resolved parent checked.
    std::error_code error;
    const auto      resolved = std::filesystem::canonical(path, error);
    if (!error && resolved.parent_path() == parent
        && resolved.filename().native().starts_with(L"stfc-mod-maintenance-fixture-"))
      std::filesystem::remove_all(resolved, error);
  }
};
} // namespace fixture

namespace stfc::profiles
{
// Fixture boundary for the native repair wizard; it never loads a real catalog.
void ShowWindowsProfileRecovery(const std::filesystem::path& directory, HWND)
{
  fixture::Check(directory == fixture::game, "Profile repair selected an unintended game.");
  ++fixture::profile_repairs;
}
WindowsInterruptedReopen InspectWindowsInterruptedReopen(const std::filesystem::path& directory)
{
  fixture::Check(directory == fixture::game, "Restart inspection selected another installation.");
  return {fixture::interrupted_id, {}, fixture::games_running, fixture::interrupted_id.empty() ? 0u : 2u};
}
std::string ShowWindowsInterruptedReopen(const std::filesystem::path& directory, std::string_view id,
                                         const std::function<bool()>&, HWND)
{
  fixture::Check(directory == fixture::game && id == fixture::interrupted_id,
                 "Restart review lost the exact saved group or installation.");
  ++fixture::reopen_reviews;
  return "Restart review closed.";
}
} // namespace stfc::profiles

#include "../src/mod/mod_maintenance_windows.cc"

namespace mod_updates
{
std::string FetchReleaseBodyCancellable(std::string url, size_t limit, bool redirects,
                                        const std::function<bool()>& cancelled)
{
  using namespace fixture;
  ++network_calls;
  {
    std::lock_guard lock(network_mutex);
    urls.push_back(url);
  }
  const auto interrupted = [&] { return cancelled && cancelled(); };
  while (hold_lookup && !allow_lookup && !interrupted())
    std::this_thread::sleep_for(10ms);
  if (interrupted())
    throw std::runtime_error("Fixture preparation cancelled.");
  const auto  mode = network.load();
  std::string result;
  if (url == "https://raw.githubusercontent.com/Guffawaffle/stfc-mod/play/releases/update-index-v2.json") {
    Check(!redirects, "Feed discovery unexpectedly accepted asset redirects.");
    if (mode == Network::FeedOffline || mode == Network::Offline || mode == Network::HistoryPreviewsNoFeed
        || mode == Network::HistoryBudgetNoFeed)
      throw std::runtime_error("Fixture recommendation service unavailable.");
    result = mode == Network::CompatibleRecommendation
                 ? R"({"schema":1,"channels":{"release":"v2.9.0"}})"
                 : R"({"schema":1,"channels":{"release":"v2.6.2"},"currentChannels":{"release":"v2.6.2"}})";
  } else if (url.starts_with("https://api.github.com/repos/Guffawaffle/stfc-mod/releases?per_page=100&page=")) {
    const auto page = std::stoi(url.substr(url.find("&page=") + 6));
    Check(page >= 1 && page <= 10, "Release discovery exceeded the page budget.");
    Check(!redirects, "Release discovery unexpectedly accepted asset redirects.");
    if (mode == Network::HistoryOffline || mode == Network::Offline)
      throw std::runtime_error("Fixture release history unavailable.");
    auto list = nlohmann::json::array();
    for (const auto& [tag, date] : {std::pair{"v2.8.0", "2026-12-06T08:00:00Z"},
                                    {"v2.7.1", "2026-12-05T08:00:00Z"},
                                    {"v2.7.0", "2026-12-04T08:00:00Z"},
                                    {"v2.6.2", "2026-12-03T08:00:00Z"},
                                    {"v2.6.1", "2026-12-02T08:00:00Z"}})
      list.push_back({{"tag_name", tag}, {"published_at", date}, {"draft", false}, {"prerelease", false},
                      {"body", tag == std::string_view("v2.8.0") ? "Officer preview controls and DM sounds."
                                                               : ""}});
    if (mode == Network::PreviewSelection || mode == Network::WrongPreManifest)
      list.push_back({{"tag_name", "v2.9.0-rc.1"},
                      {"published_at", "2026-12-08T08:00:00Z"},
                      {"draft", false},
                      {"prerelease", true}});
    if (mode == Network::NewerPreview)
      list.push_back({{"tag_name", "v2.9.0-rc.2"},
                      {"published_at", "2026-12-08T09:00:00Z"},
                      {"draft", false},
                      {"prerelease", true}});
    if (((mode == Network::HistoryPreviews || mode == Network::HistoryPreviewsNoFeed) && page == 1)
        || mode == Network::HistoryBudget || mode == Network::HistoryBudgetNoFeed) {
      list.clear();
      for (int i = 1; i <= 100; ++i)
        list.push_back({{"tag_name", "v2.9.0-rc." + std::to_string(i)},
                        {"published_at", "2026-12-07T08:00:00Z"},
                        {"draft", false},
                        {"prerelease", true}});
    }
    if (mode == Network::HistoryLatePublication) {
      if (page == 1) {
        for (int i = 1; i <= 95; ++i)
          list.push_back({{"tag_name", "v2.9.0-rc." + std::to_string(i)}, {"draft", false}, {"prerelease", true}});
      } else
        list.push_back({{"tag_name", "v2.8.1"},
                        {"published_at", "2026-12-07T08:00:00Z"},
                        {"draft", false},
                        {"prerelease", false}});
    }
    result = list.dump();
    ++history_responses;
  } else {
    Check(redirects && url.starts_with(package_release_root), "Frontend requested an unapproved package URL.");
    const auto suffix    = std::string_view(url).substr(package_release_root.size());
    const auto separator = suffix.find('/');
    Check(separator != suffix.npos, "Frontend requested a malformed package URL.");
    const auto tag     = suffix.substr(0, separator);
    const auto channel = PublishedChannel(tag);
    Check(bool(channel), "Frontend constructed a URL from an invalid release tag.");
    const bool pre = *channel == Channel::Pre && mode != Network::WrongPreManifest;
    if (suffix.substr(separator + 1) == "release-manifest.json") {
      result =
          nlohmann::json{{"repository", mode == Network::BadManifest ? "WrongOwner/not-this-mod" : package_repository},
                         {"tag", tag},
                         {"sourceBranch", pre ? "play" : "main"},
                         {"prerelease", pre},
                         {"sourceCommit", std::string(40, 'a')},
                         {"profilesRevision", std::string(40, 'c')},
                         {"featureSelection", {{"profiles", true}, {"aai", false}, {"uiLab", false}}},
                         {"payloadSha256", {{"version.dll", std::string(64, 'b')}}}}
              .dump();
    } else {
      Check(suffix.substr(separator + 1) == "version.dll", "Frontend requested an unexpected asset.");
      result = "signed-fixture-payload";
    }
  }
  Check(result.size() <= limit, "Frontend supplied a response bound smaller than the fixture payload.");
  return result;
}
std::string FetchReleaseBody(std::string url, size_t limit, bool redirects)
{ return FetchReleaseBodyCancellable(std::move(url), limit, redirects, {}); }
} // namespace mod_updates

namespace mod_updates::windows
{
std::filesystem::path MaintenanceInstallation()
{ return fixture::game; }
InstallationObservation ObserveInstallation(const std::filesystem::path& directory)
{
  fixture::Check(directory == fixture::game, "Frontend observed an unintended installation.");
  ++fixture::observations;
  return {fixture::observed_state,
          fixture::installed,
          std::string(64, 'd'),
          fixture::details,
          fixture::signed_publisher,
          fixture::backup_available.load(),
          fixture::backup_available ? "backup-identity" : "",
          fixture::backup_available ? fixture::restore_version : "",
          fixture::local_test_build};
}
MaintenanceResult ReinstallRelease(const std::filesystem::path& directory, std::string_view bytes,
                                   const Package& package, bool newer_only)
{
  fixture::Check(directory == fixture::game && bytes == "signed-fixture-payload",
                 "Frontend admitted an unintended installation or payload.");
  fixture::Check(package.source_commit == std::string(40, 'a') && package.sha256 == std::string(64, 'b')
                     && package.profiles_revision == std::string(40, 'c'),
                 "Frontend lost the verified package selection.");
  fixture::last_tag        = package.tag;
  fixture::last_newer_only = newer_only;
  ++fixture::reinstalls;
  while (fixture::hold_reinstall && !fixture::allow_reinstall)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  if (fixture::incomplete_install)
    return {.message = package.version + " is installed. Some games may still be closed.", .changed = true, .ok = false};
  return fixture::hold_reinstall ? MaintenanceResult{"Update cancelled.", false, true}
                                 : MaintenanceResult{package.version + " is installed.", true};
}
bool ShowMaintenance()
{ return false; }
void RunCachedProfilesMaintenanceWindow()
{
  // The SDK's launcher fixture exercises the shared Play/Mod host and its
  // alias. This fixture exercises the real Mod producer in isolation.
  stfc::profiles::ShowWindowsMaintenancePanel(fixture::game, MakeMaintenancePanelOptions(fixture::game));
}
std::string OpenMaintenance(std::wstring_view arguments)
{
  ++fixture::handoffs;
  fixture::relayed_arguments = arguments;
  return {};
}
bool MaintenanceRequiresHandoff()
{ return fixture::needs_handoff; }
void AwaitMaintenanceHostExit(uint32_t, uint64_t)
{ ++fixture::waits; }
MaintenanceResult RestoreMaintenanceBackup(const std::filesystem::path& game, std::string_view identity)
{
  fixture::Check(
      game == fixture::game
          && (identity == "backup-identity" || identity == std::string(64, 'a') || identity == std::string(64, 'b')),
      "Backup selection identity was lost.");
  ++fixture::backups;
  while (fixture::hold_backup && !fixture::allow_backup)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  if (fixture::incomplete_install)
    return {.message = "The saved version is installed. The update window couldn’t finish.", .changed = true, .ok = false};
  return {"Update cancelled.", false, true};
}
std::vector<RecoveryInfo> LocalMaintenanceBackups(const std::filesystem::path& directory)
{
  fixture::Check(directory == fixture::game, "Local backup inspection selected an unintended game.");
  if (!fixture::retained_backups)
    return {};
  std::vector<RecoveryInfo> result{{"2.6.2", "Retained signed package", std::string(64, 'a')},
                                   {"2.5.0", "Retained signed package", std::string(64, 'b')}};
  if (fixture::retained_pre_backup)
    result.push_back({"2.9.0-rc.1", "Retained signed package", std::string(64, 'c')});
  return result;
}
std::string RepairMaintenanceShortcuts(const std::filesystem::path& directory)
{
  fixture::Check(directory == fixture::game, "Shortcut repair selected an unintended game.");
  ++fixture::shortcut_repairs;
  return "Generated shortcuts repaired; previous links retained.";
}
} // namespace mod_updates::windows

namespace fixture
{
struct Reply {
  int            code = -1;
  nlohmann::json value;
};
Reply Command(std::wstring_view arguments)
{
  HANDLE reader = nullptr, writer = nullptr;
  Check(CreatePipe(&reader, &writer, nullptr, 65536), "Could not capture command output.");
  struct Close {
    HANDLE value;
    ~Close()
    {
      if (value)
        CloseHandle(value);
    }
  } read{reader}, write{writer};
  const auto previous = GetStdHandle(STD_OUTPUT_HANDLE);
  Check(SetStdHandle(STD_OUTPUT_HANDLE, writer), "Could not redirect command output.");
  Reply result;
  try {
    result.code = mod_updates::windows::RunMaintenanceCommand(arguments);
  } catch (...) {
    SetStdHandle(STD_OUTPUT_HANDLE, previous);
    throw;
  }
  SetStdHandle(STD_OUTPUT_HANDLE, previous);
  CloseHandle(writer);
  write.value = nullptr;
  std::string text;
  char        buffer[4096];
  DWORD       count = 0;
  while (ReadFile(reader, buffer, sizeof(buffer), &count, nullptr) && count)
    text.append(buffer, count);
  result.value = nlohmann::json::parse(text, nullptr, false);
  Check(result.value.is_object(), "Command did not emit a structured reply.");
  return result;
}

void Commands()
{
  auto reply = Command(L"--status --json");
  Check(reply.code == 0 && reply.value["ok"] == true && reply.value["version"] == "2.8.0"
            && reply.value["restoreAvailable"] == false && network_calls == 0 && reinstalls == 0,
        "Status was not a read-only observation independent of recovery records.");
  reply = Command(L"--help --json");
  Check(reply.code == 0 && reply.value.contains("usage") && network_calls == 0, "Help touched network state.");
  reply = Command(L"--releases --json");
  Check(reply.code == 0 && reply.value["releases"].size() == 5, "Release discovery lost recent stable choices.");
  Check(reply.value["releases"][0]["tag"] == "v2.8.0" && reply.value["releases"][0]["recommended"] == false
            && reply.value["releases"][3]["tag"] == "v2.6.2" && reply.value["releases"][3]["recommended"] == false,
        "Newest publication was confused with the pinned recommendation.");
  network = Network::HistoryPreviews;
  reply   = Command(L"--releases --json");
  Check(reply.code == 0 && reply.value["releases"].size() == 5 && reply.value["releases"][0]["tag"] == "v2.8.0",
        "A full page of prereleases hid the older stable repair choices.");
  {
    std::lock_guard lock(network_mutex);
    Check(std::any_of(urls.begin(), urls.end(), [](const auto& url) { return url.ends_with("per_page=100&page=2"); }),
          "Stable history discovery did not request the second page.");
  }
  network = Network::HistoryPreviewsNoFeed;
  reply   = Command(L"--releases --json");
  Check(reply.code == 0 && reply.value["releases"].size() == 5,
        "A preview-only first page required an online recommendation feed.");
  history_responses              = 0;
  const auto calls_before_cancel = network_calls.load();
  bool       cancelled           = false;
  try {
    (void)mod_updates::windows::MaintenanceReleases([] { return history_responses >= 1; });
  } catch (const std::exception&) {
    cancelled = true;
  }
  Check(cancelled && network_calls == calls_before_cancel + 2,
        "Cancellation after the first history page fetched another page or returned usable choices.");
  network = Network::HistoryBudget;
  reply   = Command(L"--releases --json");
  Check(reply.code == 0 && reply.value["releases"].size() == 1
            && reply.value["notes"].get<std::string>().find("Some older versions may not be listed") != std::string::npos,
        "Exhausted history discovery silently claimed a complete stable selection.");
  network = Network::HistoryBudgetNoFeed;
  reply   = Command(L"--releases --json");
  Check(reply.code != 0 && reply.value["error"].get<std::string>().find("Some older versions may not be listed") != std::string::npos,
        "An empty bounded search lost its explanation when the recommendation feed was offline.");
  network = Network::HistoryLatePublication;
  reply   = Command(L"--releases --json");
  Check(reply.code == 0 && reply.value["releases"][0]["tag"] == "v2.8.1",
        "Discovery assumed API page order established publication-date order.");
  network = Network::Full;
  reply   = Command(L"--check --json");
  Check(reply.code == 0 && reply.value["updateAvailable"] == false && reply.value["recommended"].is_null(),
        "Check offered an automatic downgrade.");
  reply = Command(L"--update --json");
  Check(reply.code == 0 && reply.value["changed"] == false && reinstalls == 0,
        "Update admitted an automatic downgrade.");
  network = Network::FeedOffline;
  reply   = Command(L"--releases --json");
  Check(reply.code == 0 && reply.value["releases"].size() == 5, "History repair depended on an available feed.");
  reply = Command(L"--update --json");
  Check(reply.code == 0 && reply.value["changed"] == false && reinstalls == 0,
        "Update invented a recommendation during a feed outage.");
  reply = Command(L"--reinstall v2.7.1 --json");
  Check(reply.code == 0 && reply.value["changed"] == true && reinstalls == 1 && last_tag == "v2.7.1",
        "Explicit selected-release repair failed during a feed outage.");
  reply = Command(L"--reinstall v2.7.1/../../evil --json");
  Check(reply.code != 0 && reply.value["ok"] == false && reinstalls == 1,
        "An invalid release selector reached repair admission.");
  network = Network::BadManifest;
  reply   = Command(L"--reinstall v2.7.1 --json");
  Check(reply.code != 0 && reply.value["ok"] == false && reinstalls == 1,
        "An unsupported package manifest reached repair admission.");
  network = Network::HistoryOffline;
  reply   = Command(L"--releases --json");
  Check(reply.code == 0 && reply.value["releases"].size() == 1 && reply.value["releases"][0]["tag"] == "v2.6.2",
        "A history outage hid the available feed recommendation.");
  network = Network::Offline;
  reply   = Command(L"--releases --json");
  Check(reply.code != 0 && reply.value["ok"] == false && reinstalls == 1,
        "Total discovery failure was reported as usable release history.");
  const auto calls = network_calls.load();
  reply            = Command(L"--status --json");
  Check(reply.code == 0 && network_calls == calls, "Offline status required release discovery.");
  for (const auto* arguments : {L"--unknown --json", L"--reinstall --json", L"--status extra --json", L"--json"}) {
    reply = Command(arguments);
    Check(reply.code != 0 && reply.value["ok"] == false, "Invalid command did not produce a structured refusal.");
  }
  Check(reinstalls == 1 && backups == 0, "Read-only command cases entered an unexpected mutation boundary.");
  network   = Network::CompatibleRecommendation;
  installed = "2.6.1";
  reply     = Command(L"--check --json");
  Check(reply.code == 0 && reply.value["updateAvailable"] == true && reinstalls == 1,
        "Check did not recognize a newer recommended version without applying it.");
  reply = Command(L"--update --json");
  Check(reply.code == 0 && reply.value["changed"] == true && reinstalls == 2 && last_tag == "v2.9.0",
        "Update did not route the newer pinned recommendation through repair admission once.");
  Check(last_newer_only, "Normal update lost the under-lease newer-only admission policy.");
  network   = Network::Full;
  installed = "2.6.2";
  reply     = Command(L"--reinstall \"v2.6.2\" --json");
  Check(reply.code == 0 && reply.value["changed"] == true && reinstalls == 3 && last_tag == "v2.6.2",
        "Explicit same-version reinstall was incorrectly blocked by update monotonicity.");
  Check(!last_newer_only, "Explicit reinstall incorrectly requested automatic-update monotonicity.");
  incomplete_install = true;
  reply              = Command(L"--reinstall v2.6.2 --json");
  incomplete_install = false;
  Check(reply.code != 0 && reply.value["ok"] == false && reply.value["changed"] == true
            && reply.value["cancelled"] == false && reply.value.contains("error"),
        "Reinstall must report an incomplete restart separately from the installed change.");
  observed_state         = "unavailable";
  const auto final_calls = network_calls.load(), final_reinstalls = reinstalls.load();
  reply                  = Command(L"--status --json");
  Check(reply.code != 0 && reply.value["ok"] == false && network_calls == final_calls,
        "Unavailable installation state was reported as healthy or triggered network access.");
  observed_state = "recognized signed release";
  for (const auto& arguments : {std::wstring(L"--status --json --json"), std::wstring(4100, L'x') + L" --json",
                                std::wstring(L"--status ") + wchar_t(0xd800) + L" --json"}) {
    reply = Command(arguments);
    Check(reply.code != 0 && reply.value["ok"] == false && reinstalls == final_reinstalls && network_calls == final_calls,
          "Malformed CLI syntax escaped structured refusal or reached network/package work.");
  }
}

void HandoffCommands()
{
  installed                   = "2.6.1";
  network                     = Network::CompatibleRecommendation;
  needs_handoff               = true;
  const auto prior_reinstalls = reinstalls.load();
  auto       reply            = Command(L"--update --json");
  Check(reply.code == 0 && reply.value["started"] == true && reply.value["installed"] == false && handoffs == 1
            && relayed_arguments == L"--update --json" && reinstalls == prior_reinstalls,
        "Installed-DLL update did not hand off before mutation or falsely reported completion.");
  needs_handoff = false;
  reply         = Command(L"--status --wait-for-host 123 456 --json");
  Check(reply.code == 0 && waits == 1 && reinstalls == prior_reinstalls,
        "Retained-host wait was not parsed separately from the action.");
  reply = Command(L"--status --wait-for-host 0 456 --json");
  Check(reply.code != 0 && waits == 1 && reinstalls == prior_reinstalls,
        "An invalid host wait acquired handoff state.");
}

void HandoffWithoutOutput()
{
  // A valid read-only handle makes output fail without falling back to an
  // attached console. The actual relay must still return without a modal ack.
  const auto output =
      CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
  Check(output != INVALID_HANDLE_VALUE && SetStdHandle(STD_OUTPUT_HANDLE, output), "Could not isolate failed output.");
  installed       = "2.6.1";
  network         = Network::CompatibleRecommendation;
  needs_handoff   = true;
  const auto code = mod_updates::windows::RunMaintenanceCommand(L"--update --json");
  Check(code == 0 && handoffs == 1 && reinstalls == 0, "The failed-output handoff did not return without mutation.");
  CloseHandle(output);
}

void MaintenancePanelProducer()
{
  network                     = Network::Full;
  installed                   = "2.8.0";
  observed_state              = "signed";
  backup_available            = false;
  const auto prior_reinstalls = reinstalls.load();
  const auto options          = mod_updates::windows::MakeMaintenancePanelOptions(game);
  auto       snapshot         = options.inspect({}, [] { return false; });
  const auto selected = std::ranges::find_if(snapshot.choices, [](const auto& row) { return row.key == "v2.6.2"; });
  const auto current = std::find_if(snapshot.choices.begin(), snapshot.choices.end(),
                                    [](const auto& row) { return row.key == "v2.8.0"; });
  Check(selected != snapshot.choices.end() && !selected->selected && selected->action_label == "Install older version"
            && selected->confirmation.find("This replaces your installed 2.8.0 with an older version.")
                   != std::string::npos
            && selected->confirmation.find("This version uses older launcher controls") != std::string::npos,
        "The panel confused the held recommendation with an automatic upgrade.");
  Check(current != snapshot.choices.end() && current->action_label == "Reinstall" && current->published
            && current->hint.find("taskbar") != std::string::npos
            && current->notes.find("Officer preview controls and DM sounds.") != std::string::npos
            && reinstalls == prior_reinstalls,
        "The panel lost same-version reinstall or prepared an install during inspection.");
  Check(selected->published && selected->notes.empty() && !snapshot.summary.empty() && !snapshot.warning,
        "A release without published notes borrowed another version's notes.");
  network = Network::Offline;
  installed.clear();
  observed_state   = "missing";
  backup_available = true;
  snapshot         = options.inspect({}, [] { return false; });
  Check(snapshot.choices.size() == 1 && snapshot.choices.front().key == "local-backup:backup-identity"
            && !snapshot.choices.front().published && snapshot.choices.front().notes.empty() && snapshot.warning
            && snapshot.summary.find("Refresh") != std::string::npos
            && snapshot.choices.front().confirmation.find("2.6.2") != std::string::npos && !options.show_restore_button
            && snapshot.installed == "Mod not installed" && reinstalls == prior_reinstalls,
        "The producer hid its verified offline backup when online discovery and installed DLL were absent.");
  restore_version = "2.8.0";
  snapshot        = options.inspect({}, [] { return false; });
  Check(snapshot.choices.size() == 1 && snapshot.choices.front().hint.find("taskbar") != std::string::npos
            && snapshot.choices.front().confirmation.find(snapshot.choices.front().hint) != std::string::npos,
        "The offline backup lost the taskbar warning for its release.");
  restore_version = "2.6.2";
  interrupted_id = "fixture-group";
  games_running  = 1;
  snapshot       = options.inspect({}, [] { return false; });
  Check(snapshot.secondary_action_key == "reopen:fixture-group" && snapshot.secondary_action_label == "Reopen games"
            && snapshot.warning && snapshot.summary.starts_with("1 of 2 games")
            && snapshot.details.find("load the release list") != std::string::npos && reopen_reviews == 0,
        "Offline Mod did not offer a reopen-only review for its unfinished group.");
  options.secondary_action(snapshot.secondary_action_key, [] { return false; });
  Check(reopen_reviews == 1 && reinstalls == prior_reinstalls, "Reopen entered package admission.");
  games_running = 2;
  snapshot      = options.inspect({}, [] { return false; });
  Check(!snapshot.secondary_action_key.starts_with("reopen:"), "Already running games were offered for reopening.");
  interrupted_id.clear();
}

void RecoveryCommands()
{
  network          = Network::Offline;
  retained_backups = true;
  needs_handoff    = false;
  const auto calls = network_calls.load(), restores = backups.load();
  auto       reply = Command(L"--backups --json");
  Check(reply.code == 0 && reply.value["backups"].size() == 2 && network_calls == calls && backups == restores,
        "Local backup discovery touched the network or mutated files.");
  reply = Command(L"--restore-backup not-a-selection --json");
  Check(reply.code != 0 && backups == restores, "Unknown local backup entered restore admission.");
  reply = Command(L"--restore-backup " + std::wstring(64, L'a') + L" --json");
  Check(reply.code == 0 && backups == restores + 1 && network_calls == calls,
        "Explicit local backup restore depended on online release discovery.");
  incomplete_install = true;
  reply              = Command(L"--restore-backup " + std::wstring(64, L'a') + L" --json");
  incomplete_install = false;
  Check(reply.code != 0 && reply.value["ok"] == false && reply.value["changed"] == true
            && reply.value["cancelled"] == false && reply.value.contains("error"),
        "Backup restore must report an incomplete outcome after the installed change.");
  reply = Command(L"--repair-shortcuts --json");
  Check(reply.code != 0 && shortcut_repairs == 0, "Shortcut repair ran without explicit confirmation.");
  reply = Command(L"--repair-shortcuts --confirm --json");
  Check(reply.code == 0 && shortcut_repairs == 1 && network_calls == calls,
        "Confirmed shortcut repair did not use the local repair boundary.");
  for (const auto* command :
       {L"--status --confirm --json", L"--repair-shortcuts --confirm --confirm --json", L"--profiles-repair --json"}) {
    reply = Command(command);
    Check(reply.code != 0 && shortcut_repairs == 1 && profile_repairs == 0,
          "Malformed recovery flags reached a mutation boundary.");
  }
  Check(mod_updates::windows::RunMaintenanceCommand(L"--profiles-repair") == 0 && profile_repairs == 1,
        "External profile repair did not reach shared inspection.");
  const auto options  = mod_updates::windows::MakeMaintenancePanelOptions(game);
  const auto snapshot = options.inspect({}, [] { return false; });
  Check(snapshot.choices.size() == 2 && snapshot.secondary_action_key == "repair-shortcuts"
            && !snapshot.secondary_action_confirmation.empty(),
        "Offline version selection mixed repair tools with signed backups or hid shortcut repair.");
  const auto invoke = [&](std::string_view key) {
    const auto row = std::ranges::find_if(snapshot.choices, [&](const auto& choice) { return choice.key == key; });
    Check(row != snapshot.choices.end() && !row->confirmation.empty(), "A recovery row lacks its explicit review.");
    return options.install(*row, [] { return false; });
  };
  const auto offline_calls = network_calls.load(), offline_restores = backups.load();
  invoke(std::string("local-backup:") + std::string(64, 'b'));
  options.secondary_action(snapshot.secondary_action_key, [] { return false; });
  Check(backups == offline_restores + 1 && shortcut_repairs == 2 && profile_repairs == 1 && network_calls == offline_calls,
        "A local recovery row fetched online release data or lost its backend dispatch.");
  incomplete_install = true;
  bool displayed_incomplete = false;
  try {
    invoke(std::string("local-backup:") + std::string(64, 'b'));
  } catch (const std::runtime_error& error) {
    displayed_incomplete = std::string_view(error.what()).starts_with("The saved version is installed.");
  }
  incomplete_install = false;
  Check(displayed_incomplete, "The shared panel must display the partial install as a failure with recovery guidance.");
  needs_handoff             = true;
  const auto before_handoff = handoffs.load();
  const auto before_restore = backups.load();
  reply                     = Command(L"--restore-backup " + std::wstring(64, L'a') + L" --json");
  Check(reply.code == 0 && reply.value["started"] == true && reply.value["installed"] == false
            && handoffs == before_handoff + 1
            && relayed_arguments == L"--restore-backup " + std::wstring(64, L'a') + L" --json"
            && backups == before_restore,
        "Installed-DLL local restore did not release its mapping through retained-host handoff.");
  needs_handoff    = false;
  retained_backups = false;
  network          = Network::Full;
}

using Geometry = std::map<int, RECT>;
Geometry Capture(HWND window)
{
  Geometry result;
  for (const auto id : {501, 502, 503, 504, 505, 506, 507, 508, 509}) {
    RECT rectangle{};
    Check(GetWindowRect(GetDlgItem(window, id), &rectangle), "A maintenance control was missing.");
    result.emplace(id, rectangle);
  }
  return result;
}
void Unchanged(HWND window, const Geometry& before)
{
  const auto after = Capture(window);
  for (const auto& [id, rectangle] : before) {
    const auto& current = after.at(id);
    Check(EqualRect(&rectangle, &current), "Dynamic maintenance content shifted a control.");
  }
}
HWND Confirmation(const wchar_t* title = L"Confirm installation")
{
  const auto window = FindWindowW(L"#32770", title);
  DWORD      pid    = 0;
  if (window)
    GetWindowThreadProcessId(window, &pid);
  return pid == GetCurrentProcessId() ? window : nullptr;
}

void Window(std::string_view mode)
{
  const bool backup_mode = mode == "backup-repeat" || mode == "backup-close";
  if (mode == "offline" || backup_mode)
    network = Network::Offline;
  backup_available = backup_mode;
  if (backup_mode) {
    installed.clear();
    observed_state = "missing";
  }
  hold_lookup  = mode == "layout" || mode == "cancel";
  allow_lookup = !hold_lookup.load();
  std::exception_ptr controller_error;
  auto               controller = std::async(std::launch::async, [&] {
    HWND window = nullptr;
    try {
      Wait([&] { return (window = FindWindowW(L"STFCProfilesMaintenancePanelV1", nullptr)) != nullptr; },
           "The real maintenance window was not created.");
      Wait([&] { return IsWindowVisible(window); }, "Maintenance remained hidden after inherited SW_HIDE.");
      const auto geometry = Capture(window);
      if (mode == "cancel") {
        Wait([&] { return network_calls > 0; }, "Preparation did not begin.");
        PostMessageW(window, WM_CLOSE, 0, 0);
      } else {
        allow_lookup = true;
        Wait([&] { return IsWindowEnabled(GetDlgItem(window, 506)); }, "Maintenance lookup did not complete.");
        DWORD_PTR completed = 0;
        Check(SendMessageTimeoutW(window, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 2000, &completed),
              "The maintenance UI did not finish publishing its control state.");
        Unchanged(window, geometry);
        if (backup_mode) {
          Check(!IsWindowEnabled(GetDlgItem(window, 507)) && SendDlgItemMessageW(window, 503, CB_GETCOUNT, 0, 0) == 1,
                "Offline missing-DLL state hid its verified local restore.");
          const int attempts = mode == "backup-repeat" ? 2 : 1;
          for (int attempt = 1; attempt <= attempts; ++attempt) {
            hold_backup  = mode == "backup-close";
            allow_backup = !hold_backup.load();
            const HWND picker = GetDlgItem(window, 503);
            SendMessageW(picker, CB_SETCURSEL, 0, 0);
            SendMessageW(window, WM_COMMAND, MAKEWPARAM(503, CBN_SELCHANGE), reinterpret_cast<LPARAM>(picker));
            PostMessageW(window, WM_COMMAND, MAKEWPARAM(507, BN_CLICKED), 0);
            Wait([] { return Confirmation() != nullptr; }, "Backup confirmation did not open.");
            PostMessageW(Confirmation(), WM_COMMAND, IDOK, 0);
            Wait([&] { return backups == attempt; }, "Verified local restore did not reach coordinated admission.");
            Check(!FindWindowW(L"STFCModRecoveryV1", nullptr), "Restore created the nested legacy recovery window.");
            if (mode == "backup-close") {
              PostMessageW(window, WM_CLOSE, 0, 0);
              Wait([&] { return Text(GetDlgItem(window, 505)).find(L"Close requested") != std::wstring::npos; },
                   "Parent close did not wait for safe worker completion.");
              Check(IsWindow(window), "Closing the repair parent destroyed active backup state.");
              allow_backup = true;
            } else {
              Wait([&] { return IsWindowEnabled(GetDlgItem(window, 506)); }, "Backup result did not return to repair.");
              Check(SendMessageTimeoutW(window, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 2000, &completed),
                    "The maintenance UI did not finish publishing the backup result.");
              Unchanged(window, geometry);
            }
          }
        } else if (mode == "offline") {
          Check(!IsWindowEnabled(GetDlgItem(window, 507)) && SendDlgItemMessageW(window, 503, CB_GETCOUNT, 0, 0) == 0
                    && Text(GetDlgItem(window, 505)).find(L"We couldn't load the release list") != std::wstring::npos
                    && Text(GetDlgItem(window, 502)).find(L"2.8.0") != std::wstring::npos,
                "Offline maintenance did not retain read-only observed state.");
        } else {
          Check(SendDlgItemMessageW(window, 503, CB_GETCOUNT, 0, 0) == 5,
                "Real maintenance picker did not receive release history.");
          const HWND picker = GetDlgItem(window, 503);
          SendMessageW(picker, CB_SETCURSEL, 0, 0);
          SendMessageW(window, WM_COMMAND, MAKEWPARAM(503, CBN_SELCHANGE), reinterpret_cast<LPARAM>(picker));
          if (mode == "layout") {
            details = std::string(7000, 'x');
            PostMessageW(window, WM_COMMAND, MAKEWPARAM(506, BN_CLICKED),
                         reinterpret_cast<LPARAM>(GetDlgItem(window, 506)));
            Wait([&] { return observations >= 2 && IsWindowEnabled(GetDlgItem(window, 506)); },
                 "Long-content refresh did not finish.");
            Unchanged(window, geometry);
            Check(Text(GetDlgItem(window, 505)).size() < 200, "The picker showed the full recovery report.");
            SendMessageW(window, WM_COMMAND, MAKEWPARAM(512, BN_CLICKED),
                         reinterpret_cast<LPARAM>(GetDlgItem(window, 512)));
            Check(IsWindowVisible(GetDlgItem(window, 514)) && Text(GetDlgItem(window, 514)).size() > 6000,
                  "Long recovery details were truncated.");
            SendMessageW(window, WM_COMMAND, MAKEWPARAM(515, BN_CLICKED),
                         reinterpret_cast<LPARAM>(GetDlgItem(window, 515)));
            Unchanged(window, geometry);
          } else if (mode == "confirm-cancel") {
            PostMessageW(window, WM_COMMAND, MAKEWPARAM(507, BN_CLICKED),
                         reinterpret_cast<LPARAM>(GetDlgItem(window, 507)));
            Wait([] { return Confirmation() != nullptr; }, "Reinstall confirmation did not appear.");
            PostMessageW(Confirmation(), WM_COMMAND, IDCANCEL, 0);
            Wait([] { return Confirmation() == nullptr; }, "Reinstall confirmation did not cancel.");
          } else if (mode == "reveal") {
            ShowWindow(window, SW_HIDE);
            Wait([&] { return !IsWindowVisible(window); }, "Fixture could not hide its own window.");
            const auto reply = Command(L"--show --json");
            Check(reply.code == 0 && reply.value["shown"] == true && IsWindowVisible(window),
                  "External show did not recover the real hidden maintenance window.");
            Check(mod_updates::windows::RunMaintenanceCommand(L"--resume") == 0,
                  "Resume did not reveal the existing view.");
            Check(FindWindowW(L"STFCProfilesMaintenancePanelV1", nullptr) == window && observations == 1,
                  "Duplicate activation repeated maintenance preparation.");
          } else if (mode == "duplicate") {
            hold_reinstall  = true;
            allow_reinstall = false;
            PostMessageW(window, WM_COMMAND, MAKEWPARAM(507, BN_CLICKED),
                         reinterpret_cast<LPARAM>(GetDlgItem(window, 507)));
            Wait([] { return Confirmation() != nullptr; }, "Reinstall confirmation did not appear.");
            PostMessageW(Confirmation(), WM_COMMAND, IDOK, 0);
            Wait([] { return reinstalls == 1; }, "Confirmed repair did not reach package admission.");
            PostMessageW(window, WM_COMMAND, MAKEWPARAM(507, BN_CLICKED),
                         reinterpret_cast<LPARAM>(GetDlgItem(window, 507)));
            PostMessageW(window, WM_CLOSE, 0, 0);
            allow_reinstall = true;
          }
        }
        if (mode != "duplicate")
          PostMessageW(window, WM_CLOSE, 0, 0);
      }
      Wait([&] { return !IsWindow(window); }, "The maintenance window did not close safely.");
    } catch (...) {
      controller_error = std::current_exception();
      allow_lookup     = true;
      allow_reinstall  = true;
      allow_backup     = true;
      if (const auto confirmation = Confirmation())
        PostMessageW(confirmation, WM_COMMAND, IDCANCEL, 0);
      if (const auto confirmation = Confirmation(L"Restore backup"))
        PostMessageW(confirmation, WM_COMMAND, IDCANCEL, 0);
      if (window)
        PostMessageW(window, WM_CLOSE, 0, 0);
    }
  });
  mod_updates::windows::RunMaintenanceWindow();
  controller.get();
  if (controller_error)
    std::rethrow_exception(controller_error);
  Check(reinstalls == (mode == "duplicate" ? 1 : 0)
            && backups
                   == (mode == "backup-repeat"  ? 2
                       : mode == "backup-close" ? 1
                                                : 0),
        "A read-only or cancelled window entered repair admission, or repeated it.");
}

void PrereleaseSelection()
{
  network            = Network::PreviewSelection;
  installed          = "2.8.0";
  needs_handoff      = false;
  const auto prior   = reinstalls.load();
  const auto options = mod_updates::windows::MakeMaintenancePanelOptions(game);
  Check(options.supports_prerelease_filter, "Mod did not expose explicit preview filtering.");
  auto snapshot = options.inspect({}, [] { return false; });
  Check(std::ranges::none_of(snapshot.choices, [](const auto& choice) { return choice.key == "v2.9.0-rc.1"; }),
        "Default panel discovery included previews.");
  snapshot = options.inspect({.include_prereleases = true}, [] { return false; });
  const auto preview =
      std::ranges::find_if(snapshot.choices, [](const auto& choice) { return choice.key == "v2.9.0-rc.1"; });
  Check(preview != snapshot.choices.end() && preview->label.find("Pre-release") != std::string::npos
            && preview->hint.find("For testing") != std::string::npos
            && preview->confirmation.find("prerelease for testing") != std::string::npos && !preview->selected,
        "Explicit preview was missing its testing label or displaced the recommendation.");
  Check(reinstalls == prior, "Changing preview discovery entered install admission.");
  auto reply = Command(L"--releases --include-prereleases --json");
  Check(reply.code == 0 && reply.value["releases"][0]["tag"] == "v2.9.0-rc.1"
            && reply.value["releases"][0]["channel"] == "pre" && reinstalls == prior,
        "Explicit CLI preview listing lost its actual channel or installed anything.");
  reply = Command(L"--check --json");
  Check(reply.code == 0 && reply.value["recommended"].is_null() && reply.value["updateAvailable"] == false,
        "Preview inspection changed stable automatic update selection.");
  reply = Command(L"--update --include-prereleases --json");
  Check(reply.code != 0 && reinstalls == prior, "Preview flag expanded automatic-update authority.");
  reply = Command(L"--reinstall v2.9.0-rc.1 --json");
  Check(reply.code == 0 && reinstalls == prior + 1 && last_tag == "v2.9.0-rc.1" && !last_newer_only,
        "Explicit RC reinstall did not use its Pre manifest and normal repair boundary.");
  network = Network::WrongPreManifest;
  reply   = Command(L"--reinstall v2.9.0-rc.1 --json");
  Check(reply.code != 0 && reinstalls == prior + 1, "RC selection admitted a Release-channel manifest.");
  network = Network::Full;
}

void PresentationLabels()
{
  network                    = Network::PreviewSelection;
  installed                  = "2.9.0-rc.1";
  observed_state             = "signed";
  signed_publisher           = true;
  local_test_build           = false;
  backup_available           = true;
  retained_backups           = true;
  retained_pre_backup        = true;
  restore_version            = "2.9.0-rc.1";
  const auto        prior    = reinstalls.load();
  const auto        options  = mod_updates::windows::MakeMaintenancePanelOptions(game);
  auto              snapshot = options.inspect({.include_prereleases = true}, [] { return false; });
  const std::string label    = "v2.9.0-rc.1 \u00b7 Pre-release";
  Check(snapshot.installed.find(label) != std::string::npos, "Installed RC lost its explicit label.");
  for (const auto& key : {std::string("v2.9.0-rc.1"), std::string("local-backup:") + std::string(64, 'c')}) {
    const auto row = std::ranges::find_if(snapshot.choices, [&](const auto& item) { return item.key == key; });
    Check(row != snapshot.choices.end() && row->label.find(label) != std::string::npos
              && row->confirmation.find(label) != std::string::npos,
          "Online or retained RC choice was not explicitly labeled in display and confirmation.");
  }
  network  = Network::NewerPreview;
  snapshot = options.inspect({.include_prereleases = true}, [] { return false; });
  const auto next_rc =
      std::ranges::find_if(snapshot.choices, [](const auto& item) { return item.key == "v2.9.0-rc.2"; });
  Check(next_rc != snapshot.choices.end() && next_rc->action_label == "Update" && !next_rc->selected,
        "A newer RC with the same base version was treated as a reinstall or auto-selected.");
  installed        = "2.9.0";
  observed_state   = "unrecognized";
  signed_publisher = false;
  local_test_build = true;
  snapshot         = options.inspect({}, [] { return false; });
  Check(snapshot.installed.find("Local test build") != std::string::npos
            && snapshot.installed.find("Pre-release") == std::string::npos,
        "Local provenance invented an RC identity from its numeric base.");
  Check(std::ranges::none_of(snapshot.choices,
                             [](const auto& item) { return item.label.find("Pre-release") != std::string::npos; }),
        "The default stable picker listed a retained prerelease backup.");
  local_test_build = false;
  snapshot         = options.inspect({}, [] { return false; });
  Check(snapshot.installed.find("2.9.0 \u00b7 Unverified") != std::string::npos
            && snapshot.installed.find("Local test build") == std::string::npos,
        "Unrecognized provenance was presented as a local test build.");
  Check(reinstalls == prior, "Version labeling changed installation authority.");
  signed_publisher    = true;
  backup_available    = false;
  retained_backups    = false;
  retained_pre_backup = false;
  restore_version     = "2.6.2";
}

void Child(const wchar_t* mode)
{
  wchar_t executable[32768]{};
  Check(GetModuleFileNameW(nullptr, executable, 32768), "Could not locate the fixture executable.");
  auto         command = L"\"" + std::wstring(executable) + L"\" " + mode;
  STARTUPINFOW startup{sizeof(startup)};
  startup.dwFlags     = STARTF_USESHOWWINDOW;
  startup.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION child{};
  Check(CreateProcessW(executable, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &child),
        "Could not launch the exact hidden-start fixture.");
  CloseHandle(child.hThread);
  const auto complete = WaitForSingleObject(child.hProcess, 20000);
  if (complete != WAIT_OBJECT_0) {
    TerminateProcess(child.hProcess, 2); // Only this exact disposable child handle.
    WaitForSingleObject(child.hProcess, 5000);
  }
  DWORD code = 1;
  GetExitCodeProcess(child.hProcess, &code);
  CloseHandle(child.hProcess);
  Check(complete == WAIT_OBJECT_0 && code == 0, "A native hidden-start maintenance fixture failed.");
}
} // namespace fixture

int main(int argc, char** argv)
try {
  fixture::Directory directory;
  if (argc == 2) {
    if (std::string_view(argv[1]) == "no-console-handoff") {
      fixture::HandoffWithoutOutput();
      return 0;
    }
    fixture::Window(argv[1]);
    std::cout << "Native maintenance frontend passed: " << argv[1] << '\n';
    return 0;
  }
  fixture::Commands();
  fixture::HandoffCommands();
  fixture::RecoveryCommands();
  fixture::MaintenancePanelProducer();
  fixture::PrereleaseSelection();
  fixture::PresentationLabels();
  for (const auto* mode : {L"layout", L"offline", L"cancel", L"confirm-cancel", L"reveal", L"duplicate",
                           L"backup-repeat", L"backup-close", L"no-console-handoff"})
    fixture::Child(mode);
  std::cout << "Maintenance frontend command and native window tests passed.\n";
  return 0;
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}

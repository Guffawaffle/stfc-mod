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
enum class Network { Full, FeedOffline, HistoryOffline, Offline, BadManifest };
std::filesystem::path    game;
std::atomic<Network>     network     = Network::Full;
std::atomic_bool         hold_lookup = false, allow_lookup = true, hold_reinstall = false, allow_reinstall = true;
std::atomic_int          observations = 0, reinstalls = 0, backups = 0, network_calls = 0;
std::string              installed = "2.8.0", details = "Fixture: actual disk state; no recovery record is required.";
std::string              observed_state = "recognized signed release";
std::string              last_tag;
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
    if (mode == Network::FeedOffline || mode == Network::Offline)
      throw std::runtime_error("Fixture recommendation service unavailable.");
    result = R"({"schema":1,"channels":{"release":"v2.6.2"},"currentChannels":{"release":"v2.6.2"}})";
  } else if (url == "https://api.github.com/repos/Guffawaffle/stfc-mod/releases?per_page=30") {
    Check(!redirects, "Release discovery unexpectedly accepted asset redirects.");
    if (mode == Network::HistoryOffline || mode == Network::Offline)
      throw std::runtime_error("Fixture release history unavailable.");
    auto list = nlohmann::json::array();
    for (const auto& [tag, date] : {std::pair{"v2.8.0", "2026-12-06T08:00:00Z"},
                                    {"v2.7.1", "2026-12-05T08:00:00Z"},
                                    {"v2.7.0", "2026-12-04T08:00:00Z"},
                                    {"v2.6.2", "2026-12-03T08:00:00Z"},
                                    {"v2.6.1", "2026-12-02T08:00:00Z"}})
      list.push_back({{"tag_name", tag}, {"published_at", date}, {"draft", false}, {"prerelease", false}});
    result = list.dump();
  } else {
    Check(redirects && url.starts_with(package_release_root), "Frontend requested an unapproved package URL.");
    const auto suffix    = std::string_view(url).substr(package_release_root.size());
    const auto separator = suffix.find('/');
    Check(separator != suffix.npos, "Frontend requested a malformed package URL.");
    const auto tag = suffix.substr(0, separator);
    Check(maintenance_detail::StableTag(tag), "Frontend constructed a URL from an invalid release tag.");
    if (suffix.substr(separator + 1) == "release-manifest.json") {
      result =
          nlohmann::json{{"repository", mode == Network::BadManifest ? "WrongOwner/not-this-mod" : package_repository},
                         {"tag", tag},
                         {"sourceBranch", "main"},
                         {"prerelease", false},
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
  return {fixture::observed_state, fixture::installed, std::string(64, 'd'), fixture::details, true, false};
}
std::string ReinstallRelease(const std::filesystem::path& directory, std::string_view bytes, const Package& package)
{
  fixture::Check(directory == fixture::game && bytes == "signed-fixture-payload",
                 "Frontend admitted an unintended installation or payload.");
  fixture::Check(package.source_commit == std::string(40, 'a') && package.sha256 == std::string(64, 'b')
                     && package.profiles_revision == std::string(40, 'c'),
                 "Frontend lost the verified package selection.");
  fixture::last_tag = package.tag;
  ++fixture::reinstalls;
  while (fixture::hold_reinstall && !fixture::allow_reinstall)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  return fixture::hold_reinstall ? "Reinstall cancelled; no sessions were closed."
                                 : "Installed signed " + package.version;
}
bool ShowMaintenance()
{ return stfc::profiles::ShowExistingWindowsMaintenanceView(fixture::game, "repair"); }
void RunBackupRecoveryWindow()
{ ++fixture::backups; }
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
            && reply.value["releases"][3]["tag"] == "v2.6.2" && reply.value["releases"][3]["recommended"] == true,
        "Newest publication was confused with the pinned recommendation.");
  reply = Command(L"--check --json");
  Check(reply.code == 0 && reply.value["updateAvailable"] == false && reply.value["recommended"] == "v2.6.2",
        "Check offered an automatic downgrade.");
  reply = Command(L"--update --json");
  Check(reply.code == 0 && reply.value["changed"] == false && reinstalls == 0,
        "Update admitted an automatic downgrade.");
  network = Network::FeedOffline;
  reply   = Command(L"--releases --json");
  Check(reply.code == 0 && reply.value["releases"].size() == 5, "History repair depended on an available feed.");
  reply = Command(L"--update --json");
  Check(reply.code != 0 && reply.value["ok"] == false && reinstalls == 0,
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
  network   = Network::Full;
  installed = "2.6.1";
  reply     = Command(L"--check --json");
  Check(reply.code == 0 && reply.value["updateAvailable"] == true && reinstalls == 1,
        "Check did not recognize a newer recommended version without applying it.");
  reply = Command(L"--update --json");
  Check(reply.code == 0 && reply.value["changed"] == true && reinstalls == 2 && last_tag == "v2.6.2",
        "Update did not route the newer pinned recommendation through repair admission once.");
  installed = "2.6.2";
  reply     = Command(L"--reinstall \"v2.6.2\" --json");
  Check(reply.code == 0 && reply.value["changed"] == true && reinstalls == 3 && last_tag == "v2.6.2",
        "Explicit same-version reinstall was incorrectly blocked by update monotonicity.");
  observed_state         = "unavailable";
  const auto final_calls = network_calls.load();
  reply                  = Command(L"--status --json");
  Check(reply.code != 0 && reply.value["ok"] == false && network_calls == final_calls,
        "Unavailable installation state was reported as healthy or triggered network access.");
  observed_state = "recognized signed release";
  for (const auto& arguments : {std::wstring(L"--status --json --json"), std::wstring(4100, L'x') + L" --json",
                                std::wstring(L"--status ") + wchar_t(0xd800) + L" --json"}) {
    reply = Command(arguments);
    Check(reply.code != 0 && reply.value["ok"] == false && reinstalls == 3 && network_calls == final_calls,
          "Malformed CLI syntax escaped structured refusal or reached network/package work.");
  }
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
HWND Confirmation()
{
  const auto window = FindWindowW(L"#32770", L"Reinstall STFC Mod");
  DWORD      pid    = 0;
  if (window)
    GetWindowThreadProcessId(window, &pid);
  return pid == GetCurrentProcessId() ? window : nullptr;
}

void Window(std::string_view mode)
{
  if (mode == "offline")
    network = Network::Offline;
  hold_lookup  = mode == "layout" || mode == "cancel";
  allow_lookup = !hold_lookup.load();
  std::exception_ptr controller_error;
  auto               controller = std::async(std::launch::async, [&] {
    HWND window = nullptr;
    try {
      Wait([&] { return (window = FindWindowW(L"STFCModMaintenanceV1", nullptr)) != nullptr; },
           "The real maintenance window was not created.");
      Wait([&] { return IsWindowVisible(window); }, "Maintenance remained hidden after inherited SW_HIDE.");
      const auto geometry = Capture(window);
      if (mode == "cancel") {
        Wait([&] { return network_calls > 0; }, "Preparation did not begin.");
        PostMessageW(window, WM_CLOSE, 0, 0);
      } else {
        allow_lookup = true;
        Wait([&] { return IsWindowEnabled(GetDlgItem(window, 506)); }, "Maintenance lookup did not complete.");
        Unchanged(window, geometry);
        if (mode == "offline") {
          Check(!IsWindowEnabled(GetDlgItem(window, 507))
                    && Text(GetDlgItem(window, 505)).find(L"Release lookup failed") != std::wstring::npos
                    && Text(GetDlgItem(window, 502)).find(L"2.8.0") != std::wstring::npos,
                "Offline maintenance did not retain read-only observed state.");
        } else {
          Check(SendDlgItemMessageW(window, 503, CB_GETCOUNT, 0, 0) == 5,
                "Real maintenance picker did not receive release history.");
          Check(!IsWindowEnabled(GetDlgItem(window, 509)), "Missing recovery history exposed Restore backup.");
          if (mode == "layout") {
            details = std::string(7000, 'x');
            PostMessageW(window, WM_COMMAND, MAKEWPARAM(506, BN_CLICKED),
                         reinterpret_cast<LPARAM>(GetDlgItem(window, 506)));
            Wait([&] { return observations >= 2 && IsWindowEnabled(GetDlgItem(window, 506)); },
                 "Long-content refresh did not finish.");
            Unchanged(window, geometry);
            Check(Text(GetDlgItem(window, 505)).size() > 6000, "Long recovery details were truncated.");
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
            Check(FindWindowW(L"STFCModMaintenanceV1", nullptr) == window && observations == 1,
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
      if (const auto confirmation = Confirmation())
        PostMessageW(confirmation, WM_COMMAND, IDCANCEL, 0);
      if (window)
        PostMessageW(window, WM_CLOSE, 0, 0);
    }
  });
  mod_updates::windows::RunMaintenanceWindow();
  controller.get();
  if (controller_error)
    std::rethrow_exception(controller_error);
  Check(reinstalls == (mode == "duplicate" ? 1 : 0) && backups == 0,
        "A read-only or cancelled window entered repair admission, or repeated it.");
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
    fixture::Window(argv[1]);
    std::cout << "Native maintenance frontend passed: " << argv[1] << '\n';
    return 0;
  }
  fixture::Commands();
  for (const auto* mode : {L"layout", L"offline", L"cancel", L"confirm-cancel", L"reveal", L"duplicate"})
    fixture::Child(mode);
  std::cout << "Maintenance frontend command and native window tests passed.\n";
  return 0;
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}

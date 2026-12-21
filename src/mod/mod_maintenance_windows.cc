// The graphical recovery shortcut and the rundll32 command use the same
// observed installation, published-release selection and verified apply path.
#include "mod_update_windows.h"

#if _WIN32
#include "maintenance_releases.h"
#include "wine_compat.h"
#include "release_package.h"
#include <Windows.h>
#include <shellapi.h>
#if STFC_PROFILES_HOST
#include <stfc_profiles/windows_launcher.h>
#include <stfc_profiles/windows_maintenance.h>
#include <stfc_profiles/windows_maintenance_panel.h>
#endif
#include <algorithm>
#include <exception>
#include <functional>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace mod_updates::windows
{
namespace
{
  constexpr std::string_view maintenance_index =
      "https://raw.githubusercontent.com/Guffawaffle/stfc-mod/play/releases/update-index-v2.json";
  constexpr std::string_view local_backup_prefix = "local-backup:";
  constexpr std::string_view reopen_prefix       = "reopen:";

  std::wstring MaintenanceWide(std::string_view value)
  {
    if (value.empty())
      return {};
    const auto count =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (!count)
      throw std::runtime_error("Maintenance text is not valid UTF-8.");
    std::wstring result(count, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), result.data(),
                        count);
    return result;
  }

  std::string MaintenanceUtf8(std::wstring_view value)
  {
    if (value.empty())
      return {};
    const auto count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (!count)
      throw std::runtime_error("Maintenance arguments are not valid Unicode.");
    std::string result(count, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), result.data(),
                        count, nullptr, nullptr);
    return result;
  }

  std::string MaintenanceVersionLabel(std::string_view version)
  {
    const auto tag = version.starts_with('v') ? std::string(version) : "v" + std::string(version);
    return PublishedChannel(tag) == Channel::Pre ? tag + " \u00b7 Pre-release" : std::string(version);
  }

  std::vector<ReleaseChoice> MaintenanceReleases(const std::function<bool()>& cancelled           = {},
                                                 std::string*                 discovery_note      = nullptr,
                                                 bool                         include_prereleases = false)
  {
    std::string local_note;
    auto&       note = discovery_note ? *discovery_note : local_note;
    note.clear();
    std::string index;
    try {
      index = FetchReleaseBodyCancellable(std::string(maintenance_index), max_index_bytes, false, cancelled);
    } catch (const std::exception&) { /* Explicit history repair can work while the recommendation feed is offline. */
    }
    if (!index.empty()) {
      const auto channels = detail::IndexChannels(index);
      const auto release  = channels.is_object() ? channels.find("release") : channels.end();
      if (!channels.is_object() || release == channels.end() || !release->is_string()
          || !ParseReleaseTag(release->get_ref<const std::string&>(), Channel::Release))
        index.clear();
    }
    auto   releases = nlohmann::json::array();
    size_t received = 0;
    bool   complete = false;
    for (size_t page = 1; page <= max_maintenance_release_pages; ++page) {
      if (received >= max_maintenance_releases_bytes)
        break;
      std::string body;
      try {
        body = FetchReleaseBodyCancellable(
            "https://api.github.com/repos/Guffawaffle/stfc-mod/releases?per_page=100&page=" + std::to_string(page),
            max_maintenance_releases_bytes - received, false, cancelled);
      } catch (const std::exception&) {
        if (index.empty() && releases.empty())
          throw;
        note = "Some releases couldn't be loaded. Choose an available version, or Refresh to try again.";
        break;
      }
      if (cancelled && cancelled())
        throw std::runtime_error("Preparation cancelled; no sessions were closed.");
      const bool last = maintenance_detail::AppendPage(releases, received, body);
      (void)SelectMaintenanceReleases(releases.dump(), index, 5, true, include_prereleases);
      // API page order does not establish publication-date order. Read the
      // bounded history before selecting its five most recently published rows.
      if (last) {
        complete = true;
        break;
      }
    }
    if (cancelled && cancelled())
      throw std::runtime_error("Preparation cancelled; no sessions were closed.");
    if (!complete && note.empty())
      note = "Showing the releases found so far. Some older versions may not be listed.";
    try {
      return SelectMaintenanceReleases(releases.dump(), index, 5, false, include_prereleases);
    } catch (const std::exception& error) {
      if (note.empty())
        throw;
      throw std::runtime_error(note + " " + error.what());
    }
  }

  Package MaintenancePackage(std::string_view tag, const std::function<bool()>& cancelled)
  {
    const auto channel = PublishedChannel(tag);
    if (!channel)
      throw std::runtime_error("Choose a published Release or Pre tag, for example v2.8.0 or v2.9.0-rc.1.");
    const auto manifest =
        FetchReleaseBodyCancellable(std::string(package_release_root) + std::string(tag) + "/release-manifest.json",
                                    max_package_manifest_bytes, true, cancelled);
    const auto asset = SelectReleaseAsset(manifest, tag, *channel, "version.dll");
    if (!asset)
      throw std::runtime_error("This release has no supported signed Windows package manifest.");
    return {asset->tag, asset->version, asset->source_commit, asset->sha256, asset->profiles_revision};
  }

  MaintenanceResult InstallMaintenanceChoice(const std::filesystem::path& game, const ReleaseChoice& choice,
                                             const std::function<bool()>& cancelled = {}, bool newer_only = false)
  {
    Package package;
    try {
      package = MaintenancePackage(choice.tag, cancelled);
    } catch (const std::exception& error) {
      if (cancelled && cancelled())
        return {"Update cancelled.", false, true};
      throw std::runtime_error("Couldn’t find the files for " + MaintenanceVersionLabel(choice.tag)
                               + ". Choose Refresh to check again.\r\n\r\nDetails for support\r\n" + error.what());
    }
    std::string bytes;
    try {
      bytes = FetchReleaseBodyCancellable(std::string(package_release_root) + choice.tag + "/version.dll",
                                          max_windows_update_bytes, true, cancelled);
    } catch (const std::exception& error) {
      if (cancelled && cancelled())
        return {"Update cancelled.", false, true};
      throw std::runtime_error("Couldn’t download " + MaintenanceVersionLabel(choice.tag)
                               + ". Select the same version and try again.\r\n\r\nDetails for support\r\n"
                               + error.what());
    }
    if (cancelled && cancelled())
      return {"Update cancelled.", false, true};
    return ReinstallRelease(game, bytes, package, newer_only);
  }

  std::string MaintenanceNotes(std::string_view tag)
  {
    // These published releases remain valid explicit repair choices. They are
    // never confused with the stable recommendation while its feed is held.
    if (tag == "v2.7.0" || tag == "v2.7.1" || tag == "v2.8.0")
      return "The update window may open behind the game. Check the taskbar.";
    return {};
  }

#if STFC_PROFILES_HOST
  std::string MaintenanceReleaseNotes(const ReleaseChoice& release)
  {
    if (release.release_notes.find_first_not_of(" \t\r\n") == std::string::npos)
      return {};
    std::string result;
    if (!release.published_at.empty())
      result = "Published " + release.published_at.substr(0, 10) + "\r\n\r\n";
    for (const auto c : release.release_notes) {
      if (c == '\n' && (result.empty() || result.back() != '\r'))
        result += '\r';
      result += c;
    }
    return result;
  }

  stfc::profiles::WindowsMaintenancePanelSnapshot
  InspectModMaintenance(const std::filesystem::path&                          game,
                        const stfc::profiles::WindowsMaintenancePanelRequest& request,
                        const std::function<bool()>&                          cancelled)
  {
    const auto                                      observation = ObserveInstallation(game);
    stfc::profiles::WindowsMaintenancePanelSnapshot snapshot;
    snapshot.installed = observation.state == "missing" ? "Mod not installed"
                         : observation.version.empty()  ? "Installed version unknown"
                         : observation.local_test_build ? "Installed: Local test build \u00b7 " + observation.version
                         : observation.signed_publisher ? "Installed: " + MaintenanceVersionLabel(observation.version)
                                                        : "Installed: " + observation.version + " \u00b7 Unverified";
    std::string support_details;
    // Show one action on the picker. Preserve any other warnings in the reader.
    const auto warn = [&](const std::string& message) {
      if (snapshot.warning)
        snapshot.details += "\r\n\r\n" + message;
      else {
        snapshot.summary = message;
        snapshot.warning = true;
      }
    };
    snapshot.summary = "You can review running games before installation.";
    if (observation.state == "unavailable") {
      warn("We couldn't check the installed mod. Choose Refresh to try again.");
      support_details = observation.details;
    } else {
      snapshot.details = observation.details;
      if (observation.state == "missing")
        snapshot.summary = "Choose a signed version to install the mod.";
      else if (observation.state == "unrecognized" && !observation.local_test_build)
        warn("We couldn't verify this copy. You can reinstall a signed release.");
    }
    std::vector<ReleaseChoice> releases;
    try {
      std::string discovery_note;
      releases = MaintenanceReleases(cancelled, &discovery_note, request.include_prereleases);
      if (!discovery_note.empty())
        warn(discovery_note);
      if (std::none_of(releases.begin(), releases.end(), [](const auto& choice) { return choice.recommended; }))
        snapshot.details +=
            "\r\nThere is no recommended release for this launcher yet. You can choose a version yourself.";
    } catch (const std::exception& error) {
      warn("We couldn't load the release list. Choose Refresh to try again.");
      support_details += (support_details.empty() ? "" : "\r\n") + std::string(error.what());
    }
    const auto installed = mod_version::Parse(observation.version);
    for (const auto& release : releases) {
      stfc::profiles::WindowsMaintenancePanelChoice choice;
      choice.key       = release.tag;
      choice.label     = MaintenanceVersionLabel(release.tag) + (release.recommended ? " \u00b7 Recommended" : "")
                         + (release.version == observation.version ? " \u00b7 Installed" : "");
      choice.selected  = release.recommended;
      choice.notes     = MaintenanceReleaseNotes(release);
      const auto notes = MaintenanceNotes(release.tag);
      if (!notes.empty())
        choice.hint = notes;
      else if (release.channel == Channel::Pre)
        choice.hint = "For testing. Your automatic update channel won't change.";
      else if (!SupportsUnifiedLauncher(release.tag))
        choice.hint = "This version uses older launcher controls.";
      const auto target   = ParseReleaseTag(release.tag, release.channel);
      choice.action_label = "Install";
      std::string verb    = "Install ";
      if (installed && target) {
        if (*target == *installed) {
          choice.action_label = "Reinstall";
          verb                = "Reinstall ";
        } else if (*target > *installed) {
          choice.action_label = "Update";
          verb                = "Update to ";
        } else {
          choice.action_label = "Install older version";
          verb                = "Install older version ";
        }
      }
      choice.confirmation = verb + MaintenanceVersionLabel(release.tag) + " from Guffawaffle's fork?\n\n";
      if (release.channel == Channel::Pre)
        choice.confirmation += "This is a prerelease for testing.\n\n";
      if (!SupportsUnifiedLauncher(release.tag))
        choice.confirmation += "This version uses older launcher controls.\n\n";
      if (installed && target && *target < *installed)
        choice.confirmation += "This replaces your installed " + MaintenanceVersionLabel(observation.version)
                               + " with an older version.\n\n";
      if (!notes.empty())
        choice.confirmation += notes + "\n\n";
      choice.confirmation += "We’ll check the download first. Then you can choose when to close and reopen any games.";
      snapshot.choices.push_back(std::move(choice));
    }
    std::vector<RecoveryInfo> backups;
    try {
      backups = LocalMaintenanceBackups(game);
    } catch (const std::exception& error) {
      warn("We couldn't check all backups on this PC.");
      support_details += (support_details.empty() ? "" : "\r\n") + std::string(error.what());
    }
    // The legacy verified backup can still be used when the current history is
    // the only record of it. Keep it in the same picker as independently found backups.
    if (observation.restore_available && !observation.restore_identity.empty()
        && std::ranges::none_of(backups, [&](const auto& backup) {
             return backup.identity == observation.restore_identity || backup.version == observation.restore_version;
           }))
      backups.push_back({observation.restore_version, {}, observation.restore_identity});
    for (const auto& backup : backups) {
      if (!request.include_prereleases && PublishedChannel("v" + backup.version) == Channel::Pre)
        continue;
      stfc::profiles::WindowsMaintenancePanelChoice choice;
      const auto                                    tag = MaintenanceVersionLabel("v" + backup.version);
      choice.key                                        = std::string(local_backup_prefix) + backup.identity;
      choice.label                                      = tag + " \u00b7 Backup on this PC";
      choice.published                                  = false;
      choice.hint                                       = "Saved on this PC. Your profiles and settings will be kept.";
      choice.action_label                               = "Install backup";
      choice.confirmation =
          "Install the " + tag
          + " backup?\n\nThe backup is on this PC. You can choose when to close and reopen any games.";
      if (!SupportsUnifiedLauncher(backup.version))
        choice.confirmation += "\n\nThis version uses older launcher controls.";
      if (const auto warning = MaintenanceNotes("v" + backup.version); !warning.empty()) {
        choice.hint = warning;
        choice.confirmation += "\n\n" + warning;
      }
      snapshot.choices.push_back(std::move(choice));
    }
    snapshot.secondary_action_label        = "Fix shortcuts";
    snapshot.secondary_action_key          = "repair-shortcuts";
    snapshot.secondary_action_confirmation = "Repair the Profiles, Update and Recover shortcuts?\n\n"
                                             "Your old shortcuts will be saved. Open games will keep running.";
    if (const auto pending = stfc::profiles::InspectWindowsInterruptedReopen(game); !pending.id.empty()) {
      if (pending.running < pending.total) {
        if (snapshot.warning)
          snapshot.details = snapshot.summary + "\r\n\r\n" + snapshot.details;
        snapshot.summary                = std::to_string(pending.running) + " of " + std::to_string(pending.total)
                                          + " games restarted. Choose Reopen games to review the rest.";
        snapshot.warning                = true;
        snapshot.secondary_action_label = "Reopen games";
        snapshot.secondary_action_key   = std::string(reopen_prefix) + pending.id;
        snapshot.secondary_action_confirmation.clear();
      }
    } else if (!pending.problem.empty()) {
      warn("We couldn't check the last restart. See which games are open on Play.");
      support_details += (support_details.empty() ? "" : "\r\n") + pending.problem;
    }
    if (!support_details.empty())
      snapshot.details += "\r\n\r\nDetails for support\r\n" + support_details;
    return snapshot;
  }
#endif

  nlohmann::json ObservationJson(const InstallationObservation& observed)
  {
    return {{"state", observed.state},
            {"version", observed.version},
            {"sha256", observed.sha256},
            {"signedPublisher", observed.signed_publisher},
            {"restoreAvailable", observed.restore_available},
            {"restoreVersion", observed.restore_version},
            {"details", observed.details}};
  }

  nlohmann::json MaintenanceResultJson(const MaintenanceResult& result)
  {
    return {{"ok", result.ok},
            {"changed", result.changed},
            {"cancelled", result.cancelled},
            {result.ok ? "result" : "error", result.message}};
  }

  void MaintenanceOutput(const nlohmann::json& value, bool json, bool allow_dialog = true)
  {
    const std::string text   = (json ? value.dump() : value.dump(2)) + "\r\n";
    auto              output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!output || output == INVALID_HANDLE_VALUE) {
      AttachConsole(ATTACH_PARENT_PROCESS);
      output = GetStdHandle(STD_OUTPUT_HANDLE);
    }
    DWORD written = 0;
    DWORD mode    = 0;
    if (output && output != INVALID_HANDLE_VALUE && GetConsoleMode(output, &mode)) {
      const auto wide = MaintenanceWide(text);
      if (WriteConsoleW(output, wide.data(), static_cast<DWORD>(wide.size()), &written, nullptr))
        return;
    }
    if (output && output != INVALID_HANDLE_VALUE
        && WriteFile(output, text.data(), static_cast<DWORD>(text.size()), &written, nullptr))
      return;
    // Run-box invocations have no console. Their read-only result still remains
    // visible instead of disappearing into a detached rundll32 process.
    if (allow_dialog)
      MessageBoxW(nullptr, MaintenanceWide(text).c_str(), L"STFC Mod maintenance", MB_OK | MB_ICONINFORMATION);
  }
} // namespace

#if STFC_PROFILES_HOST
stfc::profiles::WindowsMaintenancePanelOptions MakeMaintenancePanelOptions(const std::filesystem::path& game)
{
  stfc::profiles::WindowsMaintenancePanelOptions options;
  options.title                      = L"Update & repair STFC Mod \u00b7 Guffawaffle fork";
  options.heading                    = L"Update & repair STFC Mod";
  options.supports_prerelease_filter = true;
  options.inspect                    = [game](const auto& request, const auto& cancelled) {
    return InspectModMaintenance(game, request, cancelled);
  };
  options.install = [game](const auto& choice, const auto& cancelled) {
    if (cancelled && cancelled())
      return std::string("Recovery cancelled; no files changed or sessions closed.");
    ReleaseChoice release;
    release.tag = choice.key;
    const auto result = choice.key.starts_with(local_backup_prefix)
                            ? RestoreMaintenanceBackup(game, std::string_view(choice.key).substr(local_backup_prefix.size()))
                            : InstallMaintenanceChoice(game, release, cancelled);
    if (!result.ok)
      throw std::runtime_error(result.message);
    return result.message;
  };
  options.show_restore_button     = false;
  options.require_explicit_choice = true;
  options.secondary_action        = [game](std::string_view action, const auto& cancelled) {
    if (cancelled && cancelled())
      return std::string("Cancelled. Your games and files were kept.");
    if (action == "repair-shortcuts")
      return RepairMaintenanceShortcuts(game);
    if (action.starts_with(reopen_prefix))
      return stfc::profiles::ShowWindowsInterruptedReopen(game, action.substr(reopen_prefix.size()), cancelled);
    throw std::runtime_error("This action is no longer available. Choose Refresh to check again.");
  };
  return options;
}
#endif

void RunMaintenanceWindow()
{
  HMODULE module = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(&RunMaintenanceWindow), &module))
    throw std::runtime_error("The running maintenance module could not be inspected.");
  std::wstring path(32768, L'\0');
  const auto   length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
  if (!length || length >= path.size())
    throw std::runtime_error("The running maintenance module path could not be inspected.");
  path.resize(length);
  if (CompareStringOrdinal(std::filesystem::path(path).filename().c_str(), -1, L"version.dll", -1, TRUE)
      == CSTR_EQUAL) {
    const auto error = OpenMaintenance();
    if (!error.empty())
      throw std::runtime_error(error);
    return;
  }
  if (ShowMaintenance())
    return;
#if STFC_PROFILES_HOST
  RunCachedProfilesMaintenanceWindow();
#else
  throw std::runtime_error("This package has no shared Profiles maintenance panel.");
#endif
}

int RunMaintenanceCommand(std::wstring_view command)
{
  bool json = false, confirmed = false, include_prereleases = false;
  try {
    if (command.size() > 4096)
      throw std::runtime_error("Maintenance command is too long.");
    int        count = 0;
    const auto argv  = CommandLineToArgvW((L"maintenance " + std::wstring(command)).c_str(), &count);
    if (!argv)
      throw std::runtime_error("Maintenance arguments could not be parsed.");
    struct FreeArgs {
      LPWSTR* value;
      ~FreeArgs()
      { LocalFree(value); }
    } free{argv};
    std::vector<std::string>                     arguments;
    std::optional<std::pair<uint32_t, uint64_t>> wait_host;
    for (int i = 1; i < count; ++i) {
      if (std::wstring_view(argv[i]) == L"--wait-for-host") {
        if (wait_host || i + 2 >= count)
          throw std::runtime_error("Invalid retained-host handoff.");
        const auto process = mod_version::Number(MaintenanceUtf8(argv[++i]), UINT32_MAX);
        const auto created = mod_version::Number(MaintenanceUtf8(argv[++i]), UINT64_MAX);
        if (!process || !created || !*process || !*created)
          throw std::runtime_error("Invalid retained-host process identity.");
        wait_host = std::pair{static_cast<uint32_t>(*process), *created};
      } else if (std::wstring_view(argv[i]) == L"--json") {
        if (json)
          throw std::runtime_error("Do not repeat --json.");
        json = true;
      } else if (std::wstring_view(argv[i]) == L"--confirm") {
        if (confirmed)
          throw std::runtime_error("Do not repeat --confirm.");
        confirmed = true;
      } else if (std::wstring_view(argv[i]) == L"--include-prereleases") {
        if (include_prereleases)
          throw std::runtime_error("Do not repeat --include-prereleases.");
        include_prereleases = true;
      } else
        arguments.push_back(MaintenanceUtf8(argv[i]));
    }
    if (wine_compat::Detected())
      throw std::runtime_error("STFC Profiles maintenance is disabled under Wine. Install mod updates manually.");
    if (wait_host)
      AwaitMaintenanceHostExit(wait_host->first, wait_host->second);
    if (confirmed && (arguments.empty() || arguments.front() != "--repair-shortcuts"))
      throw std::runtime_error(
          "--confirm is only valid with --repair-shortcuts; installs always require session review.");
    if (include_prereleases && (arguments.empty() || arguments.front() != "--releases"))
      throw std::runtime_error(
          "--include-prereleases is only valid with --releases. An explicit RC reinstall selects its own channel.");
    if (arguments.empty()) {
      if (json)
        throw std::runtime_error("Choose --status, --check or --releases with --json.");
      RunMaintenanceWindow();
      return 0;
    }
    const auto& action = arguments.front();
    if (action == "--help" && arguments.size() == 1) {
      MaintenanceOutput(
          {{"ok", true},
           {"usage", "rundll32 version.dll,STFCModMaintenanceV1 "
                     "[--status|--check|--releases "
                     "[--include-prereleases]|--backups|--show|--resume|--update|--reinstall vX.Y.Z[-rc.N]|"
                     "--restore-backup ID|--repair-shortcuts --confirm|--profiles-repair] [--json]"},
           {"confirmation", "Confirm in the update window before any games close."}},
          json);
      return 0;
    }
    const bool reinstall      = action == "--reinstall";
    const bool restore_backup = action == "--restore-backup";
    if (arguments.size() != (reinstall || restore_backup ? 2 : 1)
        || (action != "--status" && action != "--check" && action != "--releases" && action != "--show"
            && action != "--resume" && action != "--update" && action != "--backups" && action != "--repair-shortcuts"
            && action != "--profiles-repair" && !restore_backup && !reinstall))
      throw std::runtime_error("Unknown maintenance command. Use --help.");
    if (action == "--show") {
      bool shown = ShowMaintenance();
#if STFC_PROFILES_HOST
      if (!shown)
        shown = stfc::profiles::ShowExistingWindowsMaintenanceView(MaintenanceInstallation(), "repair");
#endif
      MaintenanceOutput({{"ok", shown},
                         {"shown", shown},
                         {"message", shown ? "Update window shown." : "No open update or restart window was found."}},
                        json);
      return shown ? 0 : 1;
    }
    if (action == "--resume") {
      if (json)
        throw std::runtime_error(
            "--resume opens update and repair. Use --status to check the installed version as JSON.");
      RunMaintenanceWindow();
      return 0;
    }
    const auto game = MaintenanceInstallation();
    if (action == "--profiles-repair") {
      if (json)
        throw std::runtime_error(
            "--profiles-repair opens native recovery inspection; use --status for JSON observation.");
#if STFC_PROFILES_HOST
      stfc::profiles::ShowWindowsProfileRecovery(game, nullptr);
      return 0;
#else
      throw std::runtime_error("Profile recovery requires the shared Profiles owner.");
#endif
    }
    if (action == "--repair-shortcuts") {
      if (!confirmed)
        throw std::runtime_error(
            "Use --repair-shortcuts --confirm to preserve and rebuild generated links, or use the repair window.");
      MaintenanceOutput({{"ok", true}, {"result", RepairMaintenanceShortcuts(game)}}, json);
      return 0;
    }
    if (action == "--backups" || restore_backup) {
      const auto backups = LocalMaintenanceBackups(game);
      if (action == "--backups") {
        auto rows = nlohmann::json::array();
        for (const auto& backup : backups)
          rows.push_back({{"version", backup.version}, {"identity", backup.identity}, {"details", backup.details}});
        MaintenanceOutput({{"ok", true}, {"backups", rows}}, json);
        return 0;
      }
      const auto selected =
          std::ranges::find_if(backups, [&](const auto& item) { return item.identity == arguments[1]; });
      if (selected == backups.end())
        throw std::runtime_error("The selected local backup is no longer available. Run --backups again.");
      if (MaintenanceRequiresHandoff()) {
        auto relay = L"--restore-backup " + MaintenanceWide(selected->identity);
        if (json)
          relay += L" --json";
        const auto error = OpenMaintenance(relay);
        if (!error.empty())
          throw std::runtime_error(error);
        MaintenanceOutput({{"ok", true},
                           {"started", true},
                           {"installed", false},
                           {"confirmationRequired", true},
                           {"message", "Checking the saved version. The update window will open when it’s ready."}},
                          json, false);
        return 0;
      }
      const auto result = RestoreMaintenanceBackup(game, selected->identity);
      MaintenanceOutput(MaintenanceResultJson(result), json);
      return result.ok ? 0 : 1;
    }
    const auto observation = ObserveInstallation(game);
    if (action == "--status") {
      auto       reply      = ObservationJson(observation);
      const bool available  = observation.state != "unavailable";
      reply["ok"]           = available;
      reply["installation"] = MaintenanceUtf8(game.native());
      MaintenanceOutput(reply, json);
      return available ? 0 : 1;
    }
    std::string discovery_note;
    const bool  selected_pre = reinstall && PublishedChannel(arguments[1]) == Channel::Pre;
    const auto  choices      = MaintenanceReleases({}, &discovery_note, include_prereleases || selected_pre);
    if (action == "--releases") {
      auto rows = nlohmann::json::array();
      for (const auto& choice : choices)
        rows.push_back({{"tag", choice.tag},
                        {"channel", ChannelKey(choice.channel)},
                        {"publishedAt", choice.published_at},
                        {"recommended", choice.recommended},
                        {"notes", MaintenanceNotes(choice.tag)}});
      MaintenanceOutput({{"ok", true}, {"releases", rows}, {"notes", discovery_note}}, json);
      return 0;
    }
    auto selected = choices.end();
    if (reinstall) {
      selected =
          std::find_if(choices.begin(), choices.end(), [&](const auto& choice) { return choice.tag == arguments[1]; });
      if (selected == choices.end())
        throw std::runtime_error("Select one of --releases (use --include-prereleases to list RCs); only recent "
                                 "published choices and the stable recommendation are accepted.");
    } else {
      selected = std::find_if(choices.begin(), choices.end(), [](const auto& choice) { return choice.recommended; });
      if (selected == choices.end()) {
        if (action == "--check")
          MaintenanceOutput(
              {{"ok", true}, {"installed", observation.version}, {"recommended", nullptr}, {"updateAvailable", false}},
              json);
        else
          MaintenanceOutput(
              {{"ok", true},
               {"changed", false},
               {"message", "No recommended update for this launcher. Use --releases to see your choices."}},
              json);
        return 0;
      }
      const auto installed = mod_version::Parse(observation.version);
      const auto target    = ParseReleaseTag(selected->tag, Channel::Release);
      const bool newer     = installed && target && *target > *installed;
      if (action == "--check") {
        MaintenanceOutput({{"ok", true},
                           {"installed", observation.version},
                           {"recommended", selected->tag},
                           {"updateAvailable", newer}},
                          json);
        return 0;
      }
      if (!newer) {
        MaintenanceOutput(
            {{"ok", true},
             {"changed", false},
             {"message", "No newer recommended release. Use --reinstall for an explicit repair or rollback."}},
            json);
        return 0;
      }
    }
    if (MaintenanceRequiresHandoff()) {
      if (ShowMaintenance()) {
        MaintenanceOutput({{"ok", true},
                           {"changed", false},
                           {"existing", true},
                           {"message", "A window for these games is already open. Look for it on the taskbar."}},
                          json);
        return 0;
      }
      auto relay = reinstall ? L"--reinstall " + MaintenanceWide(selected->tag) : std::wstring(L"--update");
      if (json)
        relay += L" --json";
      const auto error = OpenMaintenance(relay);
      if (!error.empty())
        throw std::runtime_error(error);
      MaintenanceOutput(
          {{"ok", true},
           {"started", true},
           {"installed", false},
           {"confirmationRequired", true},
           {"message", "Checking the download. The update window will open when it’s ready."}},
          json, false); // The retained worker is waiting for this host to exit; never hold it in a modal dialog.
      return 0;
    }
    const auto result = InstallMaintenanceChoice(game, *selected, {}, !reinstall);
    auto       reply   = MaintenanceResultJson(result);
    reply["target"]    = selected->tag;
    MaintenanceOutput(reply, json);
    return result.ok ? 0 : 1;
  } catch (const std::exception& error) {
    MaintenanceOutput({{"ok", false}, {"error", error.what()}}, json);
    return 1;
  }
}
} // namespace mod_updates::windows

extern "C" __declspec(dllexport) void CALLBACK STFCModMaintenanceV1W(HWND, HINSTANCE, LPWSTR command, int)
{
  try {
    ExitProcess(mod_updates::windows::RunMaintenanceCommand(command ? command : L""));
  } catch (const std::exception& error) {
    MessageBoxW(nullptr, mod_updates::windows::MaintenanceWide(error.what()).c_str(), L"STFC Mod maintenance",
                MB_OK | MB_ICONWARNING);
    ExitProcess(1);
  }
}
#endif

// The graphical recovery shortcut and the rundll32 command use the same
// observed installation, published-release selection and verified apply path.
#include "mod_update_windows.h"

#if _WIN32
#include "../platform/windows/resources.h"
#include "maintenance_releases.h"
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

  std::string InstallMaintenanceChoice(const std::filesystem::path& game, const ReleaseChoice& choice,
                                       const std::function<bool()>& cancelled = {}, bool newer_only = false)
  {
    const auto package = MaintenancePackage(choice.tag, cancelled);
    const auto bytes   = FetchReleaseBodyCancellable(std::string(package_release_root) + choice.tag + "/version.dll",
                                                     max_windows_update_bytes, true, cancelled);
    if (cancelled && cancelled())
      return "Reinstall cancelled; no sessions were closed.";
    return ReinstallRelease(game, bytes, package, newer_only);
  }

  std::string MaintenanceNotes(std::string_view tag)
  {
    // These published releases remain valid explicit repair choices. They are
    // never confused with the stable recommendation while its feed is held.
    if (tag == "v2.7.0" || tag == "v2.7.1" || tag == "v2.8.0")
      return "Known Windows updater issue: the session-review window can open hidden in this release.";
    return {};
  }

  std::string MaintenanceReleaseNotes(const ReleaseChoice& release)
  {
    if (release.release_notes.empty())
      return "Release notes aren't available for this version.";
    std::string result;
    for (const auto c : release.release_notes) {
      if (c == '\n')
        result += '\r';
      result += c;
    }
    return result;
  }

#if STFC_PROFILES_HOST
  stfc::profiles::WindowsMaintenancePanelSnapshot
  InspectModMaintenance(const std::filesystem::path&                          game,
                        const stfc::profiles::WindowsMaintenancePanelRequest& request,
                        const std::function<bool()>&                          cancelled)
  {
    const auto                                      observation = ObserveInstallation(game);
    stfc::profiles::WindowsMaintenancePanelSnapshot snapshot;
    snapshot.installed = observation.version.empty()
                             ? "Installed state: " + observation.state
                             : "Installed: "
                                   + (observation.local_test_build   ? "Local test build \u00b7 " + observation.version
                                      : observation.signed_publisher ? MaintenanceVersionLabel(observation.version)
                                                                     : "Base version " + observation.version)
                                   + " \u00b7 " + observation.state;
    snapshot.details   = observation.details;
    if (observation.restore_available && !observation.restore_identity.empty()) {
      snapshot.backup_key = observation.restore_identity;
      snapshot.backup_confirmation =
          "Restore verified local version " + MaintenanceVersionLabel(observation.restore_version)
          + "?\n\nNo download is needed. Review the running sessions before anything closes. "
            "Your profiles and settings will be kept.";
    }
    std::vector<ReleaseChoice> releases;
    try {
      std::string discovery_note;
      releases = MaintenanceReleases(cancelled, &discovery_note, request.include_prereleases);
      snapshot.details += "\r\n\r\nChoose a version above to get started. You'll review any open games before they close.";
      if (!discovery_note.empty())
        snapshot.details += "\r\n" + discovery_note;
      if (std::none_of(releases.begin(), releases.end(), [](const auto& choice) { return choice.recommended; }))
        snapshot.details +=
            "\r\nWe couldn't check the recommended version. You can still choose a published release above.";
    } catch (const std::exception& error) {
      snapshot.details += std::string("\r\nWe couldn't load the release list: ") + error.what()
                          + "\r\nYour installed files haven't changed. Choose Refresh to try again.";
    }
    const auto installed = mod_version::Parse(observation.version);
    for (const auto& release : releases) {
      stfc::profiles::WindowsMaintenancePanelChoice choice;
      choice.key      = release.tag;
      choice.label    = MaintenanceVersionLabel(release.tag) + (release.recommended ? " \u00b7 Recommended" : "")
                        + (release.version == observation.version ? " \u00b7 Installed" : "");
      choice.selected = release.recommended;
      choice.notes = "Release notes \u2014 " + MaintenanceVersionLabel(release.tag) + "\r\n\r\n"
                     + MaintenanceReleaseNotes(release)
                     + "\r\n\r\nBefore you install\r\n"
                       "This is Guffawaffle's unofficial fork. The download is verified before any game closes. "
                       "Your settings and profiles will be kept.";
      if (release.channel == Channel::Pre)
        choice.notes += "\r\nThis pre-release is for testing. Your automatic update channel won't change.";
      if (!release.published_at.empty())
        choice.notes += "\r\nPublished: " + release.published_at;
      const auto notes = MaintenanceNotes(release.tag);
      if (!notes.empty())
        choice.notes += "\r\n" + notes;
      const auto target   = ParseReleaseTag(release.tag, release.channel);
      choice.action_label = "Install selected release";
      std::string verb    = "Install ";
      if (installed && target) {
        if (*target == *installed) {
          choice.action_label = "Reinstall selected release";
          verb                = "Reinstall ";
        } else if (*target > *installed) {
          choice.action_label = "Update selected release";
          verb                = "Update to ";
        } else {
          choice.action_label = "Roll back selected release";
          verb                = "Roll back to ";
          choice.notes += "\r\nThis will replace your mod with an older version.";
        }
      }
      choice.confirmation = verb + MaintenanceVersionLabel(release.tag) + " from Guffawaffle's fork?\n\n";
      if (release.channel == Channel::Pre)
        choice.confirmation += "This is a prerelease for testing.\n\n";
      if (installed && target && *target < *installed)
        choice.confirmation += "Roll back from " + MaintenanceVersionLabel(observation.version) + " to "
                               + MaintenanceVersionLabel(release.version) + ".\n\n";
      if (!notes.empty())
        choice.confirmation += notes + "\n\n";
      choice.confirmation += "The download will be verified first. A session review will ask before any game closes. "
                             "Your profiles and settings will be kept.";
      snapshot.choices.push_back(std::move(choice));
    }
    try {
      for (const auto& backup : LocalMaintenanceBackups(game)) {
        stfc::profiles::WindowsMaintenancePanelChoice choice;
        const bool                                    same_version = backup.version == observation.version;
        choice.key                                                 = std::string(local_backup_prefix) + backup.identity;
        choice.label = "Local backup \u00b7 " + MaintenanceVersionLabel("v" + backup.version)
                       + (same_version ? " \u00b7 Installed" : "");
        choice.notes = "Release notes\r\n\r\nRelease notes aren't available for this local backup.\r\n\r\n"
                       "Local backup\r\n" + backup.details
                       + "\r\nThe backup and your installed mod will be checked again before you review any open games.";
        choice.action_label = same_version ? "Reinstall from local backup" : "Restore selected local backup";
        choice.confirmation =
            std::string(same_version ? "Reinstall signed version " : "Restore signed version ")
            + MaintenanceVersionLabel(backup.version)
            + "?\n\nNo download is needed. A fresh session review asks before any game closes. "
              "Profiles and settings are kept.";
        snapshot.choices.push_back(std::move(choice));
      }
    } catch (const std::exception& error) {
      snapshot.details += std::string("\r\nWe couldn't check local backups: ") + error.what();
    }
    snapshot.choices.push_back({"repair-shortcuts", "Repair shortcuts",
                                "Recreate the Update, Recover and Profiles shortcuts for this installation. "
                                "Copies of the old shortcuts and helper files are saved first. Your custom shortcuts are kept.",
                                "Repair shortcuts",
                                "Repair the generated shortcuts beside this game?\n\nExisting generated links are "
                                "preserved before replacement. No game closes and the installed DLL is unchanged."});
    snapshot.choices.push_back({"profiles-repair", "Repair profile data",
                                "Check your saved profiles, settings backups and unfinished updates. You can also "
                                "reopen games that didn't return after a restart. You'll review each repair before it runs.",
                                "Open profile recovery",
                                "Open profile-data recovery for this installation?\n\nInspection does not close games "
                                "or change profile data. Repair actions require their own confirmation."});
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
    if (choice.key.starts_with(local_backup_prefix))
      return RestoreMaintenanceBackup(game, std::string_view(choice.key).substr(local_backup_prefix.size()));
    if (choice.key == "repair-shortcuts")
      return RepairMaintenanceShortcuts(game);
    if (choice.key == "profiles-repair") {
      stfc::profiles::ShowWindowsProfileRecovery(game, nullptr);
      return std::string("Profile-data recovery closed. Refresh to inspect the current state.");
    }
    ReleaseChoice release;
    release.tag = choice.key;
    return InstallMaintenanceChoice(game, release, cancelled);
  };
  options.restore = [game](std::string_view identity) { return RestoreMaintenanceBackup(game, identity); };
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
  if (std::filesystem::path(path).filename() == L"version.dll") {
    const auto error = OpenMaintenance();
    if (!error.empty())
      throw std::runtime_error(error);
    return;
  }
  if (ShowMaintenance())
    return;
#if STFC_PROFILES_HOST
  const auto game = MaintenanceInstallation();
  stfc::profiles::ShowWindowsMaintenancePanel(game, MakeMaintenancePanelOptions(game),
                                              {module, STFC_MOD_BADGE_ICON, STFC_RECOVERY_APP_ID});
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
           {"confirmation", "Update and reinstall always show a session review before closing games."}},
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
                         {"message", shown ? "Update window shown." : "No active session-review window was found."}},
                        json);
      return shown ? 0 : 1;
    }
    if (action == "--resume") {
      if (json)
        throw std::runtime_error("--resume opens the review/repair window; use --status for JSON observation.");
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
                           {"message", "The retained worker will recheck the local backup and show session review."}},
                          json, false);
        return 0;
      }
      const auto result = RestoreMaintenanceBackup(game, selected->identity);
      MaintenanceOutput({{"ok", true},
                         {"changed", result.starts_with("Installed signed ")},
                         {"cancelled", result.starts_with("Reinstall cancelled")},
                         {"result", result}},
                        json);
      return 0;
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
      if (selected == choices.end())
        throw std::runtime_error("The recommendation feed is unavailable. Explicit --reinstall and --releases can "
                                 "still use release history.");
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
        MaintenanceOutput(
            {{"ok", true},
             {"changed", false},
             {"existing", true},
             {"message", "An existing session review was shown. This request has not installed another release."}},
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
           {"message",
            "The retained DLL worker will verify the release and show session review. Final results appear there."}},
          json, false); // The retained worker is waiting for this host to exit; never hold it in a modal dialog.
      return 0;
    }
    const auto result    = InstallMaintenanceChoice(game, *selected, {}, !reinstall);
    const bool changed   = result.starts_with("Installed signed ");
    const bool cancelled = result.starts_with("Reinstall cancelled");
    MaintenanceOutput(
        {{"ok", true}, {"changed", changed}, {"cancelled", cancelled}, {"result", result}, {"target", selected->tag}},
        json);
    return 0;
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

// Production catalog/models with synthetic feature readiness, registered-key saves and filesystem paths.
#include "config.h"
#include "config_filters.h"
#include "config_number.h"
#include "config_save.h"
#include "config_save_fixture.h"
#include "features/features.h"
#include "features/fleet_notification_settings.h"
#include "features/notifications.h"
#include "features/streamer_mode.h"
#include "file.h"
#include "frame.h"
#include "hook_activity.h"
#include "mod_updates.h"
#include "runtime_config.h"
#include "settings/config_settings.h"
#include "settings/confirmation_settings.h"
#include "settings/image_file_picker.h"
#include "settings/maintenance.h"
#include "settings/maintenance_pages.h"
#include "settings/mod_pages.h"
#include "settings/native_controls.h"
#include "settings/native_view_state.h"
#include "settings/settings_search.h"
#include "settings/shortcut_capture.h"
#include "settings/shortcut_catalog.h"
#include "settings/shortcut_dialog.h"
#include "settings/shortcut_settings.h"
#include "settings/sync_editor.h"
#include "settings/text_entry.h"
#include "settings/tracker_appearance.h"
#include "sync/file_destination.h"
#include "text.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <future>
#include <iostream>
#include <limits>
#include <locale>
#include <map>
#include <set>
#include <spdlog/spdlog.h>
#include <sstream>

namespace
{
const ConfigSaveFixtureDirectory               directory;
const std::string                              config_name = "settings.toml", vars_name = "runtime.vars";
size_t                                         path_reads = 0, ship_rescales = 0, queue_resets = 0;
size_t                                         fleet_label_refreshes = 0, cargo_log_resets = 0;
size_t                                         galaxy_refreshes                     = 0;
bool                                           starbase_available                   = false;
bool                                           orbit_available                      = true;
bool                                           streamer_available                   = false;
bool                                           compact_player_ship_labels_available = false;
size_t                                         system_refreshes                     = 0;
bool                                           system_mask_at_refresh               = false;
size_t                                         streamer_refreshes                   = 0;
bool                                           streamer_at_refresh                  = false;
size_t                                         save_calls                           = 0;
std::vector<FeatureInstallation>               features;
std::set<std::string>                          registered;
std::map<std::string, config_edit::Value>      saved;
std::map<std::string, mod_settings::SaveState> save_status_override;
bool                                           conflict = false;
std::optional<mod_settings::TextEntryRequest>  editor;
mod_settings::native::PageVisitToken           visit = 1;
mod_settings::ShortcutCapture::Keys            raw_held{}, raw_down{};
size_t                                         raw_queries    = 0;
ScreenManagerUpdateCallback                    image_poll     = nullptr;
bool                                           frame_delivery = false, admit_image_poll = true;
runtime_config::ReloadSnapshot                 reload_snapshot;
bool                                           update_channels_available = false;
size_t                                         update_channel_refreshes  = 0;
size_t                                         frame_queries = 0, frame_registrations = 0, picker_opens = 0;
std::promise<std::string>                      image_picked;

void Check(bool value, const char* message)
{
  if (!value) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(1);
  }
}
void Enable(const char* name)
{ features.push_back({name, InstallState::kInstalled, true, true}); }

template <class T> T* Find(const mod_settings::PageCatalog& catalog, std::string_view key)
{
  for (const auto& page : catalog.RegisteredPages())
    for (const auto& item : page.items)
      if (const auto* value = std::get_if<T*>(&item)) {
        const auto& metadata = [&]() -> const auto& {
          if constexpr (std::is_same_v<T, mod_settings::BooleanSetting>)
            return (*value)->metadata();
          else
            return (*value)->state().metadata();
        }();
        if (metadata.TomlKey() == key)
          return *value;
      }
  return nullptr;
}
template <class T> mod_settings::ValueSetting<T>* Number(std::string_view key)
{
  for (const auto& entry : mod_settings::ConfigNumberControls())
    if (auto* value = std::get_if<mod_settings::ValueSetting<T>*>(&entry.value);
        value && (*value)->metadata().TomlKey() == key)
      return *value;
  return nullptr;
}
mod_settings::ActionSetting* ExactRow(std::string_view key)
{
  for (const auto& page : mod_settings::BuildModPages().RegisteredPages())
    for (const auto& item : page.items)
      if (auto* action = std::get_if<mod_settings::ActionSetting*>(&item);
          action && (*action)->metadata && (*action)->metadata->TomlKey() == key)
        return *action;
  return nullptr;
}
mod_settings::ActionSetting* Exact(std::string_view key)
{
  if (auto* row = ExactRow(key))
    return row;
  const auto* slider = Find<mod_settings::SliderSetting>(mod_settings::BuildModPages(), key);
  return slider ? slider->exact_editor : nullptr;
}
mod_settings::ActionSetting& ShortcutRow(Action action)
{
  const auto* setting = mod_settings::ShortcutEditorSetting(action);
  Check(setting != nullptr, "registered shortcut has an editor model");
  mod_settings::ActionSetting* result = nullptr;
  for (const auto& page : mod_settings::BuildModPages().RegisteredPages()) {
    Check(page.id != setting->id(), "a shortcut does not publish a separate command page");
    for (auto* row : page.Controls<mod_settings::ActionSetting>())
      if (row->id() == setting->id()) {
        Check(!result && row->Count() == 1 && page.parent == "community_mod.shortcuts",
              "a shortcut has a single editor row in its group");
        result = row;
      }
  }
  Check(result != nullptr, "registered shortcut has an editor row");
  return *result;
}
} // namespace

namespace mod_updates
{
#if __APPLE__
static bool update_preference_mac = false;
Channel SelectedChannel()
{ return update_preference_mac ? Channel::Pre : Channel::Release; }
bool SetPreReleaseUpdatesMac(bool enabled)
{
  update_preference_mac = enabled;
  return true;
}
#endif
bool ChannelSelectionAvailable()
{ return update_channels_available; }
void ChannelPreferenceChanged()
{ ++update_channel_refreshes; }
bool Available()
{ return false; }
bool UpdateFrameAvailable()
{ return false; }
bool Downloading()
{ return false; }
bool Checking()
{ return false; }
void             CheckNow() {}
static std::string_view installed_version = "1.1.9.5-guffa.9 · Release";
std::string_view InstalledVersion()
{ return installed_version; }
std::string Status()
{ return "Update checks unavailable"; }
std::string AvailableVersion()
{ return {}; }
bool HasRelease()
{ return false; }
void ViewRelease() {}
bool DownloadAvailable()
{ return false; }
std::string DownloadStatus()
{ return "Not downloaded"; }
bool DownloadDetailsAvailable()
{ return false; }
void ViewDownloadDetails() {}
void DownloadUpdate() {}
void DownloadScienceRelease() {}
bool InstallAvailable()
{ return false; }
void                                      ConfirmInstall() {}
void                                      RestartAllSessions() {}
void                                      ManageInstallation() {}
mod_settings::ActionSetting::Presentation PrimaryUpdateAction()
{ return {"Mod update", "Check", "Unavailable", false}; }
void        RunPrimaryUpdateAction() {}
std::string PreviousVersionStatus()
{ return "No verified backup"; }
bool RestoreAvailable()
{ return false; }
void ConfirmRestore() {}
bool Ignored()
{ return false; }
bool IgnoreAvailable()
{ return false; }
uint64_t ReleaseGeneration()
{ return 0; }
bool SetIgnored(bool, uint64_t)
{ return false; }
mod_settings::SaveStatus IgnoreSaveStatus()
{ return {}; }
} // namespace mod_updates

bool FrameDeliveryAvailable() noexcept
{
  ++frame_queries;
  return frame_delivery;
}
bool RegisterFrameCallback(ScreenManagerUpdateCallback callback, const char*) noexcept
{
  ++frame_registrations;
  if (!admit_image_poll)
    return false;
  image_poll = callback;
  return true;
}
std::promise<std::string> export_folder_picked;
std::future<std::string> OpenExportFolderPicker()
{
  export_folder_picked = {};
  return export_folder_picked.get_future();
}
std::future<std::string> OpenImageFilePicker()
{
  ++picker_opens;
  image_picked = {};
  return image_picked.get_future();
}
std::future<std::string> OpenAudioFilePicker()
{
  std::promise<std::string> cancelled;
  cancelled.set_value("");
  return cancelled.get_future();
}

namespace File
{
bool                  relative_config = false;
std::filesystem::path custom_root;
const std::string& Config()
{ return config_name; }
const std::string& DefaultConfig()
{ return config_name; }
const std::string& Vars()
{ return vars_name; }
std::filesystem::path FromUtf8(std::string_view text)
{ return std::u8string(text.begin(), text.end()); }
std::string ProfileHeader()
{ return {}; }
std::filesystem::path Path(std::string_view name, bool)
{
  ++path_reads;
  if (relative_config)
    return std::filesystem::path(name);
  if (!custom_root.empty())
    return custom_root / name;
  return directory.Root() / name;
}
void MigrateLegacyFiles() {}
} // namespace File
namespace unity::Key
{
void ClearNavigationMouse() noexcept {}
bool TextInputOwnsEnter()
{ return false; }
bool IsInputFocused()
{ return false; }
bool Pressed(KeyCode key)
{
  ++raw_queries;
  return raw_held[static_cast<int>(key)];
}
bool ModifierHeld(KeyCode key)
{ return Pressed(key); }
bool Down(KeyCode key)
{
  ++raw_queries;
  return raw_down[static_cast<int>(key)];
}
bool IsModified()
{ return false; }
} // namespace unity::Key
#if __APPLE__
bool MacNavigationMouseAvailable() noexcept
{ return false; }
#endif
std::span<const FeatureInstallation> FeatureInstallations()
{ return features; }
namespace streamer_mode
{
bool GeneralAccountIdsAvailable()
{ return streamer_available; }
bool GeneralAccountIdsDegraded()
{ return false; }
bool StandaloneIdAvailable()
{ return false; }
bool SystemDegraded()
{ return false; }
bool BookmarksDegraded()
{ return false; }
bool StandaloneIdDegraded()
{ return false; }
bool SelfProfileAvailable()
{ return false; }
bool SelfProfileDegraded()
{ return false; }
bool ChatNamesAvailable()
{ return false; }
bool ChatNamesDegraded()
{ return false; }
bool ChatAlliancesAvailable()
{ return false; }
bool ChatAlliancesDegraded()
{ return false; }
bool CompactPlayerShipLabelsAvailable()
{ return compact_player_ship_labels_available; }
void RefreshSystemPrivacy()
{
  ++system_refreshes;
  system_mask_at_refresh = Config::Get().ui.streamer_mode && Config::Get().ui.streamer_hide_system;
}
void RefreshGeneralAccountIds()
{
  ++streamer_refreshes;
  streamer_at_refresh = Config::Get().ui.streamer_mode;
}
} // namespace streamer_mode
bool IncomingPlayerAttackAvailable()
{ return false; }
bool PrivateMessageAudioAvailable()
{ return false; }
#if __APPLE__
// Notification authorization belongs to the native host, outside this catalog fixture.
void InitializeDesktopNotifications() {}
#endif
bool ToastAudioAvailable()
{
  return std::ranges::any_of(features, [](const auto& f) { return std::string_view(f.name) == "Toasts"; });
}
bool FleetNotificationAudioAvailable(FleetNotificationKind)
{ return false; }
void RefreshFleetNotificationAudio() {}
void ResetQueueRecoveryTracking()
{ ++queue_resets; }
void ResetCargoDiagnostics()
{ ++cargo_log_resets; }
void RefreshFleetLabelControls()
{ ++fleet_label_refreshes; }
bool SetUiShipScale(float value)
{
  ++ship_rescales;
  Config::Get().graphics.ui_scale_ship = value;
  return true;
}
namespace galaxy_controls
{
bool LabelsAvailable()
{ return false; }
bool SelectionAvailable()
{ return false; }
bool HousingAvailable()
{ return false; }
bool StarbaseAvailable()
{ return starbase_available; }
void Refresh()
{ ++galaxy_refreshes; }
void SetOverlay(int32_t, bool) {}
} // namespace galaxy_controls
namespace navigation_orbit
{
bool Available()
{ return orbit_available; }
} // namespace navigation_orbit
namespace mission_hud
{
bool available = false;
bool Available() noexcept
{ return available; }
bool CanChange() noexcept
{ return available; }
void Refresh() noexcept {}
} // namespace mission_hud
namespace runtime_config
{
struct ReloadAcceptance {
};
void           Configure(const toml::table&) {}
ReloadSnapshot CaptureReload()
{ return reload_snapshot; }
ReloadAcceptancePlan PrepareReloadAcceptance(const toml::table&, const ReloadSnapshot&)
{ return std::make_shared<ReloadAcceptance>(); }
bool CommitReloadAcceptance(const ReloadAcceptancePlan& plan) noexcept
{ return bool(plan); }
std::optional<std::uint64_t> ActiveQuitVote() noexcept
{ return 0; }
bool RegisterSetting(const char* section, const char* key) noexcept
{
  registered.insert(std::string(section) + "." + key);
  return true;
}
void SaveSetting(const char* section, const char* key, config_edit::Value value, std::chrono::milliseconds) noexcept
{
  ++save_calls;
  saved.insert_or_assign(std::string(section) + "." + key, std::move(value));
  if (CanSaveSetting(section, key))
    save_status_override.erase(std::string(section) + "." + key);
}
mod_settings::SaveStatus GetSaveStatus(const char* section, const char* key, const config_edit::Value&) noexcept
{
  if (const auto found = save_status_override.find(std::string(section) + "." + key);
      found != save_status_override.end())
    return {found->second};
  return {conflict ? mod_settings::SaveState::Conflict : mod_settings::SaveState::Saved};
}
bool HasSaveFailures() noexcept
{ return conflict; }
bool SavingEnabled() noexcept
{ return Config::Get().control.save_settings; }
bool CanSaveSetting(const char* section, const char* key) noexcept
{
  return (section && key && std::string_view(section) == "control" && std::string_view(key) == "save_settings")
         || SavingEnabled();
}
} // namespace runtime_config
namespace sync_settings
{
void TestLogin();
void TestSwitchDuringSave(const Draft&);
void TestFilePause();
bool Follow();
} // namespace sync_settings
namespace mod_settings
{
#if defined(STFC_SETTINGS_TEXT_ENTRY_FIXTURE) || (defined(_WIN32) && defined(_M_X64)) || defined(__APPLE__)
bool OpenTextEntry(TextEntryRequest request)
{
  editor = std::move(request);
  return true;
}
void CloseTextEntry()
{
  auto closing = std::move(editor);
  editor.reset();
  if (closing && closing->cancel)
    closing->cancel();
}
bool TextEntryActive()
{ return editor.has_value(); }
static bool preview_available = true;
bool        NativePreviewAvailable()
{ return preview_available; }
#endif
// The native confirmation backend is independently qualified; this fixture never asks it to access the game.
BooleanSetting& ForbiddenTechConfirmationSetting()
{
  static BooleanSetting setting(
      {"community_mod.ft_confirmation",
       "Ask before upgrading Forbidden Tech",
       [] { return ReadResult{}; },
       [](bool, uint64_t) { return ApplyResult::Rejected; },
       {"ui", "auto_confirm_ft_upgrade", "Ask before upgrading Forbidden Tech.", "", ApplyTiming::Live},
       true});
  return setting;
}
} // namespace mod_settings
namespace mod_settings::native
{
PageVisitToken CurrentPageVisit()
{ return visit; }
bool IsPageVisitCurrent(PageVisitToken expected)
{ return expected != 0 && expected == visit; }
void RequestPageRefresh() {}
bool SettingsSearchAvailable()
{ return false; }
bool FocusSettingsSearch()
{ return false; }
bool QueueSettingsPage(std::string_view, std::string_view, bool)
{ return false; }
} // namespace mod_settings::native

int main()
{
  using namespace mod_settings;
  {
    using namespace mod_updates;
    PrimaryUpdateState state;
    Check(!DecidePrimaryUpdate(state).presentation.actionable(), "unavailable updater offers no command");
    state.frame_available = state.can_check = state.can_download = state.has_release = true;
    state.installed                                                                  = "2.5.0 · Release";
    state.available_version                                                          = "2.6.0";
    auto choice                                                                      = DecidePrimaryUpdate(state);
    Check(choice.command == PrimaryUpdateCommand::ViewRelease && choice.presentation.actionable()
              && choice.presentation.label.find("Mac launcher") != std::string::npos
              && choice.presentation.value == "2.6.0",
          "Mac available updates preserve version and launcher guidance");
    state.windows = true;
    Check(DecidePrimaryUpdate(state).command == PrimaryUpdateCommand::Download,
          "eligible Windows releases offer the download execution path");
    {
      auto local = state;
      local.has_release = local.published = local.can_check = false;
      local.installed = "2.13.1 · CI local";
      local.channel   = Channel::Pre;
      const auto preview = DecidePrimaryUpdate(local);
      Check(preview.command == PrimaryUpdateCommand::CurrentRelease && preview.presentation.actionable()
                && preview.presentation.value == "2.13.1 · Release or Pre",
            "a local Windows build can download from its Pre subscription without a published offer");
      local.channel = Channel::Release;
      Check(DecidePrimaryUpdate(local).presentation.value == "2.13.1 · Current Release",
            "a stable-only local download does not promise previews");
    }
    {
      auto wine = state;
      wine.manual_only = true;
      wine.can_download = false;
      for (auto channel : {Channel::Release, Channel::Pre}) {
        wine.channel      = channel;
        const auto manual = DecidePrimaryUpdate(wine);
        Check(manual.command == PrimaryUpdateCommand::ViewRelease && manual.presentation.actionable()
                  && manual.presentation.label.find("manual install") != std::string::npos,
              "Wine shows the release page for both Windows channels");
      }
      wine.has_release = wine.published = wine.can_check = false;
      const auto local                                   = DecidePrimaryUpdate(wine);
      Check(local.command == PrimaryUpdateCommand::Check && !local.presentation.actionable(),
            "an unpublished Wine build offers neither an enabled check nor the Windows installer");
    }
    state.operation_status = "Ready";
    Check(DecidePrimaryUpdate(state).presentation.button == "Download",
          "an earlier maintenance action does not turn a fresh download into a retry");
    state.download_failed = true;
    Check(DecidePrimaryUpdate(state).presentation.button == "Try again", "a failed download offers a retry");
    state.download_failed = false;
    state.operation_status.clear();
    state.channel = Channel::Dev;
    Check(DecidePrimaryUpdate(state).command == PrimaryUpdateCommand::ViewRelease,
          "DEV updates offer manual release viewing rather than a guaranteed download refusal");
    state.staged = true;
    state.staged_version = "2.6.0";
    Check(DecidePrimaryUpdate(state).command == PrimaryUpdateCommand::Restart,
          "an immutable staged package takes precedence over a later subscription");
    Check(DecidePrimaryUpdate(state).presentation.value == "2.5.0 → 2.6.0 · Ready to install",
          "the update row distinguishes installed and staged versions");
    state.existing_review = true;
    Check(DecidePrimaryUpdate(state).command == PrimaryUpdateCommand::ShowReview
              && DecidePrimaryUpdate(state).presentation.value == "2.5.0 · Another window is open",
          "a duplicate reveals a same-installation window without a claim about its purpose or target");
    state.existing_review  = false;
    state.operation_status = "Update cancelled";
    Check(DecidePrimaryUpdate(state).presentation.button == "Install update",
          "a cancelled review leaves the verified update ready for another review");
    state.checking = true;
    Check(!DecidePrimaryUpdate(state).presentation.actionable(), "checking cannot issue another command");
    state.closing = true;
    Check(DecidePrimaryUpdate(state).command == PrimaryUpdateCommand::None,
          "restart admission closes all primary commands");
    state.closing = state.checking = false;
    state.working = state.review_pending = true;
    Check(DecidePrimaryUpdate(state).command == PrimaryUpdateCommand::ShowReview
              && DecidePrimaryUpdate(state).presentation.actionable(),
          "a visible pending review offers Show window while its worker waits");
    state.review_pending = false;
    Check(!DecidePrimaryUpdate(state).presentation.actionable(),
          "machine preparation does not issue a second update command");
  }
  spdlog::set_level(spdlog::level::off);
  {
    std::ofstream settings(directory.Root() / config_name);
    settings << "# SYNTHETIC catalog fixture\n[graphics]\nui_scale = 3.25\nui_scale_menu = 100\n"
                "[audio]\nalert_victory = 'missing-custom.wav'\n";
  }
  auto& catalog = BuildModPages();
  Check(&BuildModPages() == &catalog && path_reads == 0 && saved.empty(),
        "catalog registration is stable and never loads, mutates or saves live configuration");
  Check(frame_queries == 0 && frame_registrations == 0 && picker_opens == 0,
        "loading image catalog registration does not acquire native or worker services");
  auto*      save_settings = Find<BooleanSetting>(catalog, "control.save_settings");
  const auto root_page = std::ranges::find(catalog.RegisteredPages(), "community_mod.settings", &PageCatalog::Page::id);
  Check(save_settings && save_settings->label() == "Save changes to TOML" && save_settings->default_value() == true
            && save_settings->metadata().timing == ApplyTiming::Live && registered.contains("control.save_settings")
            && root_page != catalog.RegisteredPages().end()
            && std::ranges::any_of(root_page->Controls<BooleanSetting>(),
                                   [&](const auto* setting) { return setting == save_settings; })
            && path_reads == 0 && saved.empty(),
        "the default-on live save switch is registered directly on the Mod Settings root without reading or saving");
  {
    toml::table mode_effective;
    const auto  normal = Config::Parse(toml::table{}, mode_effective, false);
    Check(normal->patches.eventmilestonehooks && normal->ui.show_event_milestones
              && normal->ui.show_event_bucket_summaries && normal->ui.show_event_tracker
              && normal->ui.event_tracker_style == EventTrackerStyle::kPhD && normal->ui.event_tracker_rows == 0
              && normal->ui.event_tracker_next_position == EventTrackerNext::kTop
              && normal->ui.event_tracker_skin == EventTrackerSkin::kGreen && normal->ui.event_tracker_artwork
              && normal->ui.event_tracker_labels == EventTrackerLabels::kStripe && normal->ui.event_tracker_border
              && normal->ui.event_tracker_pips == EventTrackerPips::kProportional
              && normal->ui.event_tracker_daily_progress == EventTrackerTaskProgress::kBar
              && normal->ui.event_tracker_at_progress == EventTrackerTaskProgress::kBar
              && normal->ui.event_tracker_strip == EventTrackerStrip::kBand && normal->ui.event_tracker_rounded
              && !normal->ui.event_tracker_phd_filled && normal->ui.event_tracker_background_opacity == 100
              && normal->ui.event_tracker_soonest_first && normal->ui.event_tracker_days == 0
              && normal->ui.event_tracker_hide_completed && normal->ui.event_tracker_alliance_task
              && normal->ui.event_tracker_keep_on_target && !normal->diagnostics.event_milestones
              && !normal->diagnostics.event_timers,
          "the tracker defaults to Green PhD with proportional bars and automatic paging, with diagnostics off");
    const auto timers = Config::Parse(
        toml::table{{"diagnostics", toml::table{{"event_timers", true}}},
                    {"ui", toml::table{{"show_event_tracker", false}}}},
        mode_effective, false);
    Check(timers->diagnostics.event_timers && mode_effective["diagnostics"]["event_timers"].value<bool>() == true
              && !timers->diagnostics.event_milestones && !timers->ui.show_event_tracker,
          "timer diagnostics can be enabled independently of event milestones and the tracker display");
    const auto tracking = Config::Parse(
        toml::table{{"ui", toml::table{{"show_event_tracker", false}, {"event_tracker_alliance_task", false},
                                      {"event_tracker_keep_on_target", false}}}},
        mode_effective, false);
    Check(!tracking->ui.show_event_tracker && mode_effective["ui"]["show_event_tracker"].value<bool>() == false
              && !tracking->ui.event_tracker_alliance_task && !tracking->ui.event_tracker_keep_on_target
              && mode_effective["ui"]["event_tracker_keep_on_target"].value<bool>() == false
              && mode_effective["ui"]["event_tracker_alliance_task"].value<bool>() == false,
          "a saved tracker preference overrides the default");
    const auto check_style = [](const char* name, EventTrackerStyle expected, const char* canonical) {
      toml::table effective;
      const auto  parsed =
          Config::Parse(toml::table{{"ui", toml::table{{"event_tracker_style", name}}}}, effective, false);
      Check(parsed->ui.event_tracker_style == expected
                && effective["ui"]["event_tracker_style"].value<std::string>() == canonical,
            "tracker style reads canonical names and falls back to PhD for unknown values");
    };
    check_style("compact", EventTrackerStyle::kCompact, "compact");
    check_style("Detailed", EventTrackerStyle::kDetailed, "detailed");
    check_style("slim", EventTrackerStyle::kSlim, "slim");
    check_style("Grouped", EventTrackerStyle::kGrouped, "grouped");
    check_style("Cards", EventTrackerStyle::kCards, "cards");
    check_style("PhD", EventTrackerStyle::kPhD, "phd");
    check_style("PhD_Classic", EventTrackerStyle::kPhDClassic, "phd_classic");
    check_style("other", EventTrackerStyle::kPhD, "phd");
    const auto check_skin = [](const char* name, EventTrackerSkin expected, const char* canonical) {
      toml::table effective, reread;
      const auto  parsed =
          Config::Parse(toml::table{{"ui", toml::table{{"event_tracker_skin", name}}}}, effective, false);
      Check(parsed->ui.event_tracker_skin == expected
                && effective["ui"]["event_tracker_skin"].value<std::string>() == canonical
                && Config::Parse(effective, reread, false)->ui.event_tracker_skin == expected,
            "tracker skin normalizes its saved name and falls back to Green");
    };
    check_skin("default", EventTrackerSkin::kDefault, "default");
    check_skin("MJ_Hat", EventTrackerSkin::kMjHat, "mj_hat");
    check_skin("phd", EventTrackerSkin::kGreen, "green");
    check_skin("PhD", EventTrackerSkin::kGreen, "green");
    check_skin("phdx", EventTrackerSkin::kGreen, "green");
    check_skin("Green", EventTrackerSkin::kGreen, "green");
    check_skin("Picard", EventTrackerSkin::kPicard, "picard");
    check_skin("quasel", EventTrackerSkin::kGreen, "green");
    check_skin("slim", EventTrackerSkin::kGreen, "green");
    for (const char* skin : {"phd", " PhDX "}) {
      toml::table effective, reread;
      const auto  loaded = Config::Parse(
          toml::table{{"ui", toml::table{{"event_tracker_style", "Cards"}, {"event_tracker_skin", skin}}}}, effective,
          false);
      const auto again = Config::Parse(effective, reread, false);
      Check(loaded->ui.event_tracker_style == EventTrackerStyle::kPhD
                && loaded->ui.event_tracker_skin == EventTrackerSkin::kGreen
                && again->ui.event_tracker_style == EventTrackerStyle::kPhD
                && again->ui.event_tracker_skin == EventTrackerSkin::kGreen
                && effective["ui"]["event_tracker_style"].value<std::string>() == "phd"
                && effective["ui"]["event_tracker_skin"].value<std::string>() == "green",
            "old Cards plus PhD becomes the PhD style with Green");
    }
    const auto check_labels = [](const char* name, EventTrackerLabels expected, const char* canonical) {
      toml::table effective;
      const auto  parsed =
          Config::Parse(toml::table{{"ui", toml::table{{"event_tracker_labels", name}}}}, effective, false);
      Check(parsed->ui.event_tracker_labels == expected
                && effective["ui"]["event_tracker_labels"].value<std::string>() == canonical,
            "tracker label styles save canonical names and fall back to stripe");
    };
    check_labels("badge", EventTrackerLabels::kBadge, "badge");
    check_labels("Stripe", EventTrackerLabels::kStripe, "stripe");
    check_labels("text", EventTrackerLabels::kText, "text");
    check_labels("unknown", EventTrackerLabels::kStripe, "stripe");
    const auto check_pips = [](const char* name, EventTrackerPips expected, const char* canonical) {
      toml::table effective, reread;
      const auto  parsed =
          Config::Parse(toml::table{{"ui", toml::table{{"event_tracker_pips", name}}}}, effective, false);
      Check(parsed->ui.event_tracker_pips == expected
                && effective["ui"]["event_tracker_pips"].value<std::string>() == canonical
                && Config::Parse(effective, reread, false)->ui.event_tracker_pips == expected,
            "milestone pip widths round-trip independently of style and fall back to proportional");
    };
    check_pips("equal", EventTrackerPips::kEqual, "equal");
    check_pips("Proportional", EventTrackerPips::kProportional, "proportional");
    check_pips("Fraction", EventTrackerPips::kFraction, "fraction");
    check_pips("unknown", EventTrackerPips::kProportional, "proportional");
    for (bool daily : {true, false}) {
      toml::table effective, reread;
      const auto  parsed =
          Config::Parse(toml::table{{"ui", toml::table{{"event_tracker_daily_progress", daily ? "Count" : "unknown"},
                                                       {"event_tracker_at_progress", daily ? "unknown" : "COUNT"}}}},
                        effective, false);
      const auto restored = Config::Parse(effective, reread, false);
      Check(parsed->ui.event_tracker_daily_progress
                    == (daily ? EventTrackerTaskProgress::kCount : EventTrackerTaskProgress::kBar)
                && parsed->ui.event_tracker_at_progress
                       == (daily ? EventTrackerTaskProgress::kBar : EventTrackerTaskProgress::kCount)
                && effective["ui"]["event_tracker_daily_progress"].value<std::string>() == (daily ? "count" : "bar")
                && effective["ui"]["event_tracker_at_progress"].value<std::string>() == (daily ? "bar" : "count")
                && restored->ui.event_tracker_daily_progress == parsed->ui.event_tracker_daily_progress
                && restored->ui.event_tracker_at_progress == parsed->ui.event_tracker_at_progress,
            "task progress choices round-trip independently and unknown values fall back to bar");
    }
    const auto square = Config::Parse(
        toml::table{{"ui", toml::table{{"event_tracker_strip", "Line"}, {"event_tracker_rounded", false}}}},
        mode_effective, false);
    Check(square->ui.event_tracker_strip == EventTrackerStrip::kLine && !square->ui.event_tracker_rounded
              && mode_effective["ui"]["event_tracker_strip"].value<std::string>() == "line"
              && mode_effective["ui"]["event_tracker_rounded"].value<bool>() == false,
          "Cards parses and records independent strip and corner preferences");
    const auto invalid_strip =
        Config::Parse(toml::table{{"ui", toml::table{{"event_tracker_strip", "unknown"}}}}, mode_effective, false);
    Check(invalid_strip->ui.event_tracker_strip == EventTrackerStrip::kBand
              && mode_effective["ui"]["event_tracker_strip"].value<std::string>() == "band",
          "an unknown card strip falls back to a band");
    const auto colors = Config::Parse(
        toml::table{{"ui", toml::table{{"event_tracker_skin", "mj_hat"}, {"event_tracker_artwork", false}}}},
        mode_effective, false);
    Check(colors->ui.event_tracker_skin == EventTrackerSkin::kMjHat && !colors->ui.event_tracker_artwork
              && mode_effective["ui"]["event_tracker_artwork"].value<bool>() == false,
          "MJ_Hat can load with the portrait off");
    const auto borderless =
        Config::Parse(toml::table{{"ui", toml::table{{"event_tracker_border", false}}}}, mode_effective, false);
    Check(!borderless->ui.event_tracker_border && mode_effective["ui"]["event_tracker_border"].value<bool>() == false
              && borderless->ui.event_tracker_artwork && borderless->ui.event_tracker_background_opacity == 100,
          "the tracker border can be disabled in TOML independently of artwork and opacity");
    for (const int opacity : {-1, 0, 37, 100, 101}) {
      toml::table effective;
      const auto parsed = Config::Parse(toml::table{{"ui", toml::table{{"event_tracker_background_opacity", opacity}}}},
                                        effective, false);
      const int  expected = opacity >= 0 && opacity <= 100 ? opacity : 100;
      Check(parsed->ui.event_tracker_background_opacity == expected
                && effective["ui"]["event_tracker_background_opacity"].value<int>() == expected,
            "tracker background opacity accepts whole percentages and falls back to the original style");
    }
    for (const int rows : {-1, 0, 1, 3, 10, 11}) {
      toml::table effective;
      const auto  parsed =
          Config::Parse(toml::table{{"ui", toml::table{{"event_tracker_rows", rows}}}}, effective, false);
      const int expected = rows >= 0 && rows <= 10 ? rows : 0;
      Check(parsed->ui.event_tracker_rows == expected && effective["ui"]["event_tracker_rows"].value<int>() == expected,
            "tracker page size accepts Auto and saved row limits and falls back to Auto");
    }
    for (const auto* value : {"top", "bottom", "invalid"}) {
      toml::table effective;
      const auto  parsed =
          Config::Parse(toml::table{{"ui", toml::table{{"event_tracker_next_position", value}}}}, effective, false);
      const bool top = std::string_view(value) != "bottom";
      Check(parsed->ui.event_tracker_next_position == (top ? EventTrackerNext::kTop : EventTrackerNext::kBottom)
                && effective["ui"]["event_tracker_next_position"].value<std::string>() == (top ? "top" : "bottom"),
            "tracker Next position accepts top and bottom and defaults to top");
    }
    for (const int days : {-1, 0, 7, 365, 366}) {
      toml::table effective;
      const auto  parsed =
          Config::Parse(toml::table{{"ui", toml::table{{"event_tracker_days", days}}}}, effective, false);
      const int expected = days >= 0 && days <= 365 ? days : 0;
      Check(parsed->ui.event_tracker_days == expected && effective["ui"]["event_tracker_days"].value<int>() == expected,
            "tracker accepts 0 through 365 days and falls back to no limit outside the range");
    }
    Check(normal->control.save_settings && mode_effective["control"]["save_settings"].value<bool>() == true,
          "compiled defaults and the effective configuration expose the enabled save preference");
    const auto temporary =
        Config::Parse(toml::table{{"control", toml::table{{"save_settings", false}}}}, mode_effective, false);
    Check(!temporary->control.save_settings && mode_effective["control"]["save_settings"].value<bool>() == false
              && path_reads == 0 && saved.empty(),
          "the primary TOML reader accepts an explicit session-only preference without activating or writing it");
  }
  auto* auto_update = Find<BooleanSetting>(catalog, "ui.check_for_mod_updates");
  Check(auto_update && auto_update->default_value() == false && !auto_update->Observe().state.known(),
        "automatic update checks default off and require an eligible package");
  {
    std::vector<std::string_view> categories;
    for (const auto& page : catalog.RegisteredPages())
      if (page.parent == "community_mod.settings")
        categories.push_back(page.label);
    Check(categories.size() >= 5 && categories.front() == "Updates"
              && std::is_sorted(categories.begin() + 1, categories.end() - 3)
              && categories[categories.size() - 3] == "Advanced & Configuration"
              && categories[categories.size() - 2] == "Diagnostics" && categories.back() == "Defaults & Help",
          "Mod Settings puts Updates first, then alphabetical categories, then configuration, diagnostics and help");
  }
  const auto& update_pages = catalog.RegisteredPages();
  const auto  update_page  = std::ranges::find(update_pages, "community_mod.updates", &PageCatalog::Page::id);
  const auto  update_more  = std::ranges::find(update_pages, "community_mod.updates.more", &PageCatalog::Page::id);
  Check(update_page != update_pages.end()
            && update_page->ControlRows() == 2 + (mod_updates::kChannelSelectionEnabled ? 1 : 0)
            && update_more != update_pages.end() && update_more->parent == "community_mod.updates"
            && std::ranges::any_of(update_page->Controls<ActionSetting>(),
                                   [](const auto* row) { return row->id() == "community_mod.updates.action"; }),
        "Updates keeps its primary action and automatic checks, with one prerelease toggle when enabled");
  const auto published_version = mod_updates::installed_version;
  mod_updates::installed_version = "2.13.1 · CI local";
  Check(!update_page->IsVisible(auto_update->id()), "local CI hides unavailable scheduled checks");
  mod_updates::installed_version = published_version;
  Check(update_page->IsVisible(auto_update->id()), "published builds retain the automatic check preference");
#if !__APPLE__
  auto* update_channel = Find<BooleanSetting>(catalog, "ui.mod_update_channel");
  if constexpr (mod_updates::kChannelSelectionEnabled) {
    Check(update_channel && update_channel->label() == "Include pre-release" && update_channel->default_value() == false
              && registered.contains("ui.mod_update_channel") && !update_channel->Observe().state.known()
              && path_reads == 0,
          "enabled update subscription defaults to Release and stays unavailable without its owner");
  } else {
    Check(!update_channel && !registered.contains("ui.mod_update_channel"),
          "disabled channel selection has neither a menu control nor a settings writer");
  }
#else
  auto* update_channel = [&]() -> BooleanSetting* {
    for (auto* setting : update_page->Controls<BooleanSetting>())
      if (setting->id() == "community_mod.updates.include_pre_release")
        return setting;
    return nullptr;
  }();
  Check(!registered.contains("ui.mod_update_channel")
            && (mod_updates::kChannelSelectionEnabled
                    ? update_channel && update_channel->label() == "Include pre-release"
                          && update_channel->default_value() == false && !update_channel->Observe().state.known()
                    : !update_channel),
        "Mac prerelease toggle uses the launcher preference without registering a TOML writer");
#endif
  {
    toml::table effective;
    const auto  preview =
        Config::Parse(toml::table{{"ui", toml::table{{"mod_update_channel", "pre"}}}}, effective, false);
    Check(preview->ui.mod_update_channel == "pre",
          "saved Pre preference is preserved independently of the rollout flag");
    const auto invalid =
        Config::Parse(toml::table{{"ui", toml::table{{"mod_update_channel", "unknown"}}}}, effective, false);
    Check(invalid->ui.mod_update_channel == "release"
              && effective["ui"]["mod_update_channel"].value<std::string>() == "release",
          "unknown update subscriptions safely use Release");
  }
  Check(registered.contains("control.hotkeys_extended") && registered.contains("audio.alert_fleet_miner_opc")
            && registered.contains("graphics.galaxy_label_minor_threshold"),
        "original control keys register with the existing writer");
  auto* cargo = Find<BooleanSetting>(catalog, "ui.show_player_cargo");
  Check(cargo && !cargo->Observe().state.known() && path_reads == 0,
        "unavailable owners stay unavailable without initializing Config");
  auto* streamer_mode = Find<BooleanSetting>(catalog, "ui.streamer_mode");
  Check(streamer_mode && streamer_mode->default_value() == false
            && streamer_mode->metadata().timing == ApplyTiming::Live && registered.contains("ui.streamer_mode")
            && streamer_mode->Observe().state.reason == UnavailableReason::ProtectionUnavailable && path_reads == 0,
        "Streamer Mode defaults off and requires an available native adapter");
  const auto& pages        = catalog.RegisteredPages();
  const auto  privacy_page = std::ranges::find(pages, "community_mod.streamer", &PageCatalog::Page::id);
  Check(privacy_page != pages.end() && privacy_page->ControlRows() == 11,
        "Streamer Mode has one master, nine independent privacy choices and compact ship labels");
  auto* streamer_player_id  = Find<BooleanSetting>(catalog, "ui.streamer_hide_player_id");
  auto* streamer_account_id = Find<BooleanSetting>(catalog, "ui.streamer_hide_account_id");
  struct PrivacyControl {
    const char* key;
    const char* label;
    bool        default_value;
  };
  const PrivacyControl privacy_controls[]{
      {"ui.streamer_hide_player_id", "Hide my player ID", true},
      {"ui.streamer_hide_account_id", "Hide my account identifier", true},
      {"ui.streamer_hide_my_name", "Hide my name", true},
      {"ui.streamer_hide_my_alliance", "Hide my alliance", true},
      {"ui.streamer_hide_system", "Hide my system", false},
      {"ui.streamer_keep_chat_closed", "Keep chat closed on login", true},
      {"ui.streamer_hide_bookmarks", "Hide chat bookmark names", false},
      {"ui.streamer_hide_chat_sender_names", "Hide chat sender names", false},
      {"ui.streamer_hide_chat_alliances", "Hide chat alliance tags", false},
  };
  for (const auto& item : privacy_controls) {
    const auto* control = Find<BooleanSetting>(catalog, item.key);
    Check(control && control->label() == item.label && control->default_value() == item.default_value
              && control->metadata().timing == ApplyTiming::Live && registered.contains(item.key),
          "each split privacy choice has its exact canonical key, label, default and live save registration");
    bool on_privacy_page = false;
    for (auto* row : privacy_page->Controls<BooleanSetting>())
      on_privacy_page |= row == control;
    Check(on_privacy_page, "each split privacy choice stays on the Streamer Mode page");
  }
  for (const auto* key : {"ui.streamer_hide_account", "ui.streamer_hide_chat_names", "ui.streamer_hide_chat"})
    Check(!Find<BooleanSetting>(catalog, key) && !registered.contains(key),
          "legacy aggregate privacy keys are reader aliases, not menu controls or save keys");
  auto* compact_ship_labels = Find<BooleanSetting>(catalog, "ui.streamer_compact_player_ship_labels");
  Check(compact_ship_labels && compact_ship_labels->label() == "Compact player ship labels"
            && registered.contains("ui.streamer_compact_player_ship_labels"),
        "compact ship labels are registered with their save key and display label");
  Check(compact_ship_labels->default_value() == false && compact_ship_labels->metadata().timing == ApplyTiming::Live,
        "compact ship labels default off and apply live");
  Check(compact_ship_labels->Observe().state.reason == UnavailableReason::ProtectionUnavailable && path_reads == 0,
        "compact ship labels require the live label capability");
  auto* research           = Find<BooleanSetting>(catalog, "ui.show_alliance_games_research");
  bool  research_on_claims = false;
  for (const auto& page : catalog.RegisteredPages())
    if (page.id == "community_mod.claims" && page.label == "Claims & Confirmations")
      for (auto* setting : page.Controls<BooleanSetting>())
        research_on_claims |= setting == research;
  Check(research && research_on_claims && research->label() == "Show View Research in stores"
            && research->metadata().timing == ApplyTiming::Live && research->default_value() == true
            && registered.contains("ui.show_alliance_games_research") && !research->Observe().state.known()
            && path_reads == 0,
        "research visibility registers its default-on live Claims control without initializing an unavailable owner");
  Enable("Hotkeys");
  Enable("UiScale");
  Enable("HyperthermicDecay");
  for (const char* key : {"ui.hyperthermic_decay_tracker", "ui.mantis_buff_tracker"}) {
    auto* tracker = Find<BooleanSetting>(catalog, key);
    features.back().frame_ready = false;
    Check(tracker && !tracker->Observe().state.known(), "System trackers require frame delivery");
    features.back().frame_ready = true;
    Check(tracker->Observe().state.known(), "System trackers use the same active frame handler");
  }
  Enable("ShipIconScale");
  features.back().frame_ready = false;
  auto* icon_scale            = Number<float>("graphics.ui_scale_ship_icon");
  Check(icon_scale && !icon_scale->Observe().state.known(), "live ship icon scale requires frame delivery");
  features.back().frame_ready = true;
  auto* label_scale           = Number<float>("graphics.ui_scale_ship_label");
  Check(label_scale && label_scale->label() == "Ship label scale" && label_scale->metadata().timing == ApplyTiming::Live
            && !label_scale->Observe().state.known(),
        "ship label scale requires its own live feature");
  Enable("ShipLabelScale");
  features.back().frame_ready = false;
  Check(!label_scale->Observe().state.known(), "live ship label scale requires frame delivery");
  features.back().frame_ready = true;
  Enable("Zoom");
  Enable("Pan");
  Enable("Toasts");
  Enable("DailyClaimFilter");
  Enable("FleetLabels");
  auto* highlight = Find<BooleanSetting>(catalog, "ui.highlight_opc_fleets");
  auto* eta       = Find<BooleanSetting>(catalog, "ui.fleet_hud_opc_eta");
  Check(highlight && eta && !highlight->Observe().state.known() && !eta->Observe().state.known(),
        "own fleet cargo controls require their own indicator feature");
  auto* mining_target = Find<BooleanSetting>(catalog, "ui.mining_target_opc");
#if defined(STFC_DEVELOPMENT_PACKAGE) && STFC_DEVELOPMENT_PACKAGE
  Check(mining_target && mining_target->default_value() == false
            && mining_target->metadata().timing == ApplyTiming::Live && registered.contains("ui.mining_target_opc")
            && !mining_target->Observe().state.known(),
        "DEV registers a default-off live opponent control that requires its own feature");
#else
  Check(!mining_target && !registered.contains("ui.mining_target_opc"),
        "public builds expose no opponent mining control or save registration");
#endif
  Enable("MiningTargetOpc");
  Check(!highlight->Observe().state.known() && !eta->Observe().state.known(),
        "the opponent mining feature cannot expose own fleet cargo controls");
#if defined(STFC_DEVELOPMENT_PACKAGE) && STFC_DEVELOPMENT_PACKAGE
  Check(mining_target->Observe().state.known() && !Config::Get().ui.mining_target_opc,
        "an available DEV opponent feature stays off until explicitly enabled");
#endif
  features.pop_back();
  Enable("OpcIndicators");
  Check(highlight->Observe().state.known() && eta->Observe().state.known(),
        "the fleet bar alone exposes both cargo controls");
#if defined(STFC_DEVELOPMENT_PACKAGE) && STFC_DEVELOPMENT_PACKAGE
  Check(!mining_target->Observe().state.known(), "own fleet indicators cannot expose the DEV opponent control");
#endif
  features.pop_back();
  auto* image = Exact("graphics.loader_image");
  Check(image && !image->Read(0).actionable(), "loading image remains unavailable without a renderer owner");
  Enable("LoginScreen");
  const auto active_image = Config::Get().graphics.loader_image;
  const auto image_path   = (directory.Root() / "loading.png").string();
  std::ofstream(image_path) << "SYNTHETIC regular-file fixture; not a decoded image";
  image->invoke(0); // No polling delivery: use the source's exact-entry fallback.
  Check(editor && picker_opens == 0, "missing polling delivery selects exact path entry");
  Check(!editor->validate("  ").size(), "empty exact path uses the embedded fallback");
  const auto await_validation = [&] {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!editor->validate(image_path).empty() && std::chrono::steady_clock::now() < end)
      std::this_thread::yield();
    Check(editor->validate(image_path).empty(), "owned asynchronous path validation completed");
  };
  await_validation();
  Check(editor->validation_changed && editor->validation_changed(), "completion notifies an unchanged editor draft");
  auto stale_image_commit = editor->commit;
  ++visit;
  Check(!stale_image_commit(image_path) && !saved.contains("graphics.loader_image"),
        "departed-page exact intent cannot save its delayed validation result");
  CloseTextEntry();
  frame_delivery   = true;
  admit_image_poll = false;
  image->invoke(0);
  Check(editor && frame_registrations == 1 && picker_opens == 0, "rejected polling admission also uses exact entry");
  await_validation();
  Check(editor->commit("  " + image_path + "  ")
            && std::get<std::string>(saved.at("graphics.loader_image")) == image_path
            && Config::Get().graphics.loader_image == active_image,
        "exact image intent trims and persists the registered key without changing active restart state");
  CloseTextEntry();
  image->reset();
  Check(std::get<std::string>(saved.at("graphics.loader_image")).empty(), "image reset persists the original default");
  admit_image_poll = true;
  image->invoke(0);
  image->invoke(0);
  Check(image_poll && picker_opens == 1 && !image->Read(0).actionable(), "picker admission is lazy and bounded");
  image_picked.set_value(image_path);
  const auto image_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  do {
    image_poll();
    std::this_thread::yield();
  } while (!image->Read(0).actionable() && std::chrono::steady_clock::now() < image_deadline);
  Check(image->Read(0).actionable() && std::get<std::string>(saved.at("graphics.loader_image")) == image_path
            && Config::Get().graphics.loader_image == active_image,
        "the production catalog polling adapter applies the source picker model's verified restart intent");
  auto before = cargo->Observe();
  Check(before.state.value == true, "live boolean reads active Config");
  Check(cargo->SetFromUser(false, before).outcome == Outcome::AppliedVerified && !Config::Get().ui.show_player_cargo
            && std::get<bool>(saved.at("ui.show_player_cargo")) == false,
        "verified live writes use the actual nested field and registered-key serializer");
  conflict = true;
  Check(cargo->status_text().find("file changed externally") != std::string::npos,
        "writer conflicts remain visible through the model");
  conflict = false;

  compact_player_ship_labels_available = true;
  Check(streamer_mode->Observe().state.value == false,
        "compact ship labels alone make the default-off Streamer Mode switch available");
  streamer_available = true;
  Check(streamer_mode->SetFromUser(true, streamer_mode->Observe()).outcome == Outcome::AppliedVerified
            && streamer_refreshes == 1 && streamer_at_refresh && std::get<bool>(saved.at("ui.streamer_mode")),
        "enabling Streamer Mode refreshes the native row synchronously with masking active and persists the setting");
  Enable("StreamerSystem");
  auto* system_mask = Find<BooleanSetting>(catalog, "ui.streamer_hide_system");
  Check(system_mask && system_refreshes == 1 && !system_mask_at_refresh,
        "the master immediately reconciles the currently unselected system mask");
  Check(system_mask->SetFromUser(true, system_mask->Observe()).outcome == Outcome::AppliedVerified
            && system_refreshes == 2 && system_mask_at_refresh,
        "selecting Hide my system covers an existing HUD before settings returns");
  Check(system_mask->SetFromUser(false, system_mask->Observe()).outcome == Outcome::AppliedVerified
            && system_refreshes == 3 && !system_mask_at_refresh,
        "clearing the system mask restores the HUD immediately");
  Check(system_mask->SetFromUser(true, system_mask->Observe()).outcome == Outcome::AppliedVerified
            && system_refreshes == 4 && system_mask_at_refresh,
        "a second toggle can cover the same HUD again");
  Check(::streamer_mode::HidePlayerId() && ::streamer_mode::HideAccountId() && ::streamer_mode::HideMyName()
            && ::streamer_mode::HideMyAlliance() && !::streamer_mode::HideChatNames()
            && !::streamer_mode::HideChatAlliances(),
        "the four personal masks retain their defaults while broader chat masks remain opt-in");
  Check(streamer_player_id->SetFromUser(false, streamer_player_id->Observe()).outcome == Outcome::AppliedVerified
            && !::streamer_mode::HidePlayerId() && ::streamer_mode::HideAccountId() && ::streamer_mode::HideMyName()
            && ::streamer_mode::HideMyAlliance() && !std::get<bool>(saved.at("ui.streamer_hide_player_id")),
        "the Player ID control leaves account identification, name and alliance protection selected");
  Check(streamer_account_id->SetFromUser(false, streamer_account_id->Observe()).outcome == Outcome::AppliedVerified
            && streamer_player_id->SetFromUser(true, streamer_player_id->Observe()).outcome == Outcome::AppliedVerified
            && ::streamer_mode::HidePlayerId() && !::streamer_mode::HideAccountId()
            && std::get<bool>(saved.at("ui.streamer_hide_player_id"))
            && !std::get<bool>(saved.at("ui.streamer_hide_account_id")),
        "the two ID menu controls save and activate independently in either direction");
  Check(streamer_account_id->Reset(streamer_account_id->Observe()).outcome == Outcome::AppliedVerified
            && ::streamer_mode::HidePlayerId() && ::streamer_mode::HideAccountId()
            && !saved.contains("ui.streamer_hide_account"),
        "reset restores only the account identifier preference under its canonical key");
  Config::Get().ui.streamer_hide_my_name     = false;
  Config::Get().ui.streamer_hide_my_alliance = false;
  Check(::streamer_mode::HidePlayerId() && ::streamer_mode::HideAccountId() && !::streamer_mode::HideMyName()
            && !::streamer_mode::HideMyAlliance() && !::streamer_mode::HideChatNames()
            && !::streamer_mode::HideChatAlliances(),
        "ID-only masking leaves names, alliances and broader chat preferences visible");
  const auto usual_player_detail = Config::Get().graphics.zoom_label_player.detail;
  Check(compact_ship_labels->Observe().state.value == false
            && compact_ship_labels->SetFromUser(true, compact_ship_labels->Observe()).outcome
                   == Outcome::AppliedVerified
            && Config::Get().ui.streamer_compact_player_ship_labels
            && std::get<bool>(saved.at("ui.streamer_compact_player_ship_labels"))
            && Config::Get().graphics.zoom_label_player.detail == usual_player_detail
            && !saved.contains("graphics.zoom_label_player_detail"),
        "compact ship labels save their own preference and preserve graphics detail");
  Config::Get().ui.streamer_hide_player_id   = false;
  Config::Get().ui.streamer_hide_account_id  = false;
  Config::Get().ui.streamer_hide_my_name     = false;
  Config::Get().ui.streamer_hide_my_alliance = false;
  Check(privacy_page->summary() == "On", "the available compact protection is ready");
  compact_player_ship_labels_available = false;
  Check(privacy_page->summary() == "On · Check protections", "selected unavailable compact protection is reported");
  compact_player_ship_labels_available       = true;
  Config::Get().ui.streamer_hide_player_id   = true;
  Config::Get().ui.streamer_hide_account_id  = true;
  Config::Get().ui.streamer_hide_my_name     = true;
  Config::Get().ui.streamer_hide_my_alliance = true;
  toml::table       startup_output;
  const toml::table startup_input{{"ui", toml::table{{"streamer_mode", std::get<bool>(saved.at("ui.streamer_mode"))},
                                                     {"streamer_compact_player_ship_labels", true},
                                                     {"streamer_hide_identity", true},
                                                     {"streamer_hide_locations", true},
                                                     {"streamer_hide_reports", true},
                                                     {"streamer_hide_balances", true}}}};
  const auto        parsed_startup = Config::Parse(startup_input, startup_output, false);
  Check(parsed_startup->ui.streamer_mode && parsed_startup->ui.streamer_compact_player_ship_labels,
        "the reader restores the master switch and compact-label preference");
  const auto* effective_ui = startup_output["ui"].as_table();
  Check(effective_ui && !effective_ui->contains("streamer_hide_identity")
            && !effective_ui->contains("streamer_hide_locations") && !effective_ui->contains("streamer_hide_reports")
            && !effective_ui->contains("streamer_hide_balances"),
        "retired gameplay masks are omitted from effective settings");
  Config::Get().ui.streamer_hide_chat_sender_names = true;
  Config::Get().ui.streamer_hide_chat_alliances    = true;
  const auto refreshes_before_streamer_off         = streamer_refreshes;
  Check(streamer_mode->Reset(streamer_mode->Observe()).outcome == Outcome::AppliedVerified
            && streamer_refreshes == refreshes_before_streamer_off + 1 && !streamer_at_refresh && system_refreshes == 5
            && !system_mask_at_refresh && Config::Get().ui.streamer_hide_system
            && !std::get<bool>(saved.at("ui.streamer_mode")) && Config::Get().ui.streamer_compact_player_ship_labels
            && Config::Get().ui.streamer_hide_player_id && Config::Get().ui.streamer_hide_account_id
            && Config::Get().ui.streamer_hide_my_name && Config::Get().ui.streamer_hide_my_alliance
            && Config::Get().ui.streamer_hide_chat_sender_names && Config::Get().ui.streamer_hide_chat_alliances,
        "turning Streamer Mode off refreshes the native row and preserves the selected options");
  Check(!::streamer_mode::HidePlayerId() && !::streamer_mode::HideAccountId() && !::streamer_mode::HideMyName()
            && !::streamer_mode::HideMyAlliance() && !::streamer_mode::HideChatNames()
            && !::streamer_mode::HideChatAlliances(),
        "the master switch suspends selected protections without changing preferences");
  Config::Get().ui.streamer_hide_chat_sender_names = false;
  Config::Get().ui.streamer_hide_chat_alliances    = false;

  Check(!research->Observe().state.known(), "unrelated ready features cannot expose the Alliance Games control");
  Enable("AllianceGamesStore");
  Check(research->Observe().state.value == true && Config::Get().patches.alliancegamesstorehooks,
        "installed Alliance Games owner exposes the enabled research preference");
  const auto research_save_calls = save_calls;
  const auto research_saved_keys = saved.size();
  Check(research->SetFromUser(false, research->Observe()).outcome == Outcome::AppliedVerified
            && !Config::Get().ui.show_alliance_games_research && Config::Get().patches.alliancegamesstorehooks
            && std::get<bool>(saved.at("ui.show_alliance_games_research")) == false
            && !saved.contains("patches.alliancegamesstorehooks") && saved.size() == research_saved_keys + 1
            && save_calls == research_save_calls + 1,
        "live research opt-out persists only its UI key without changing the installed hook switch");
  features.back().state = InstallState::kNotAttempted;
  Check(!research->Observe().state.known()
            && research->SetFromUser(true, research->Observe()).outcome == Outcome::Rejected
            && !Config::Get().ui.show_alliance_games_research && save_calls == research_save_calls + 1,
        "lost Alliance Games ownership rejects changes without rewriting the preference or persistence");
  features.back().state = InstallState::kInstalled;
  Check(research->Reset(research->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().ui.show_alliance_games_research && Config::Get().patches.alliancegamesstorehooks
            && std::get<bool>(saved.at("ui.show_alliance_games_research")) == true
            && !saved.contains("patches.alliancegamesstorehooks") && saved.size() == research_saved_keys + 1
            && save_calls == research_save_calls + 2,
        "research reset restores and saves its enabled default without altering emergency hook installation");

  auto* starbase = Find<BooleanSetting>(catalog, "graphics.galaxy_starbase_systems");
  Check(starbase && registered.contains("graphics.galaxy_starbase_systems") && !starbase->Observe().state.known(),
        "Alliance Starbase setting is registered but unavailable without its own catalog");
  starbase_available = true;
  Check(starbase->Observe().state.value == true, "Alliance Starbase marker defaults to enabled");
  // Exercise live enabling and cleanup from explicit off preferences.
  Config::Get().graphics.galaxy_starbase_systems = false;
  Config::Get().graphics.galaxy_station_housing  = false;
  const auto galaxy_before                       = galaxy_refreshes;
  Check(starbase->SetFromUser(true, starbase->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().graphics.galaxy_starbase_systems && !Config::Get().graphics.galaxy_station_housing
            && std::get<bool>(saved.at("graphics.galaxy_starbase_systems")) && galaxy_refreshes == galaxy_before + 1,
        "Alliance Starbase toggle persists its exact key and refreshes independently of Housing");
  starbase_available = false;
  Check(!starbase->Observe().state.known() && Config::Get().graphics.galaxy_starbase_systems,
        "unavailable starbase evidence does not rewrite the stored preference");
  starbase_available = true;
  Check(starbase->SetFromUser(false, starbase->Observe()).outcome == Outcome::AppliedVerified
            && galaxy_refreshes == galaxy_before + 2,
        "disabling Alliance Starbase markers requests live cleanup");
  starbase_available = false;

  auto* queue_guard = Find<BooleanSetting>(catalog, "control.primary_protects_queue");
  Check(queue_guard && registered.contains("control.primary_protects_queue")
            && queue_guard->Observe().state.value == false,
        "primary queue protection is discoverable and opt-in");
  Check(queue_guard->SetFromUser(true, queue_guard->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().control.primary_protects_queue
            && std::get<bool>(saved.at("control.primary_protects_queue")),
        "primary queue protection applies live and persists its exact key");
  Check(queue_guard->SetFromUser(false, queue_guard->Observe()).outcome == Outcome::AppliedVerified
            && !Config::Get().control.primary_protects_queue
            && !std::get<bool>(saved.at("control.primary_protects_queue")),
        "primary queue protection can restore ordinary shortcut behavior live");

  auto* extended       = Find<BooleanSetting>(catalog, "control.hotkeys_extended");
  auto* restart_number = Number<float>("graphics.loader_logo_scale");
  auto* restart_editor = Exact("graphics.loader_logo_scale");
  auto* live_timer     = Number<int>("control.select_timer");
  auto* live_scale     = Number<float>("graphics.ui_scale_step");
  Check(save_settings->Observe().state.value == true && runtime_config::SavingEnabled() && extended && restart_number
            && restart_editor && live_timer && live_scale && live_scale->metadata().timing == ApplyTiming::Live,
        "the root save mode and representative Live and Restart controls are available to the catalog");
  const auto extended_before_mode = extended->Observe();
  const auto restart_before_mode  = restart_number->Observe();
  const auto active_logo          = Config::Get().graphics.loader_logo_scale;
  Check(extended_before_mode.state.known() && restart_before_mode.state.known()
            && save_settings->SetFromUser(false, save_settings->Observe()).outcome == Outcome::AppliedVerified
            && !Config::Get().control.save_settings && !runtime_config::SavingEnabled()
            && std::get<bool>(saved.at("control.save_settings")) == false,
        "the root switch changes live and sends its own disabled preference through its registered save key");
  const auto mode_off_saves = save_calls;
  Check(extended->Observe().state.reason == UnavailableReason::SavingDisabled && !extended->Observe().state.known()
            && extended->SetFromUser(false, extended_before_mode).outcome == Outcome::Rejected
            && extended->Reset(extended->Observe()).outcome == Outcome::Rejected
            && Config::Get().control.hotkeys_extended && save_calls == mode_off_saves,
        "session mode blocks captured and fresh Restart boolean edits and Reset without changing active settings");
  Check(restart_number->Observe().state.reason == UnavailableReason::SavingDisabled
            && !restart_number->Observe().state.known()
            && restart_number->SetFromUser(2.0f, restart_before_mode).outcome == Outcome::Rejected
            && restart_number->Reset(restart_number->Observe()).outcome == Outcome::Rejected
            && Config::Get().graphics.loader_logo_scale == active_logo && save_calls == mode_off_saves,
        "session mode blocks Restart numeric edits and Reset without publishing an inactive future request");
  Check(!image->Read(0).actionable() && image->Read(0).value.find("Enable saving") != std::string::npos,
        "the specialized loading-image path gives the same saving-disabled explanation as other Restart controls");
  NativeViewState disabled_restart(*extended);
  disabled_restart.Bind();
  Check(!disabled_restart.known() && !disabled_restart.enabled()
            && disabled_restart.presentation_label().find("Enable saving") != std::string::npos
            && !restart_editor->Read(0).actionable()
            && (restart_editor->Read(0).label + restart_editor->Read(0).value).find("saving") != std::string::npos,
        "Restart controls and exact editors explain their disabled state while saving is off");
#if defined(STFC_SETTINGS_TEXT_ENTRY_FIXTURE) || (defined(_WIN32) && defined(_M_X64)) || defined(__APPLE__)
  CloseTextEntry();
  restart_editor->invoke(0);
  Check(!editor && Config::Get().graphics.loader_logo_scale == active_logo && save_calls == mode_off_saves,
        "a direct Restart editor invocation cannot open an actionable draft while saving is disabled");
#endif
  const auto active_timer = Config::Get().control.select_timer;
  const auto active_scale = Config::Get().graphics.ui_scale_step;
  Check(live_timer->SetFromUser(active_timer + 1, live_timer->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().control.select_timer == active_timer + 1
            && live_scale->SetFromUser(.125f, live_scale->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().graphics.ui_scale_step == .125f,
        "session mode keeps Live scales and timers usable through their existing mutation adapters");
  Check(live_timer->SetFromUser(active_timer, live_timer->Observe()).outcome == Outcome::AppliedVerified
            && live_scale->SetFromUser(active_scale, live_scale->Observe()).outcome == Outcome::AppliedVerified
            && save_settings->SetFromUser(true, save_settings->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().control.save_settings && runtime_config::SavingEnabled()
            && std::get<bool>(saved.at("control.save_settings")) == true && extended->Observe().state.value == true
            && restart_number->Observe().state.known() && restart_editor->Read(0).actionable(),
        "reenabling saving restores Restart editing and leaves active values intact");
  Check(extended && extended->SetFromUser(false, extended->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().control.hotkeys_extended && extended->restart_pending(),
        "restart intent saves the requested value without changing the active field");
  auto* preset = Find<BooleanSetting>(catalog, "ui.allow_officer_preset_reordering");
  Check(preset && !preset->Observe().state.known(), "unqualified officer preset native owner stays disabled");
  auto* officer_preview = Find<BooleanSetting>(catalog, "graphics.officer_preview_controls");
  Check(officer_preview && registered.contains("graphics.officer_preview_controls")
            && !officer_preview->Observe().state.known(),
        "officer preview control is registered but unavailable without its own hooks");
  const auto diagnostics =
      std::ranges::find(catalog.RegisteredPages(), "community_mod.diagnostics", &PageCatalog::Page::id);
  Check(diagnostics != catalog.RegisteredPages().end(), "Diagnostics has its own page");
  auto*          activity = Find<BooleanSetting>(catalog, "diagnostics.hook_activity");
  ActionSetting* dump     = nullptr;
  for (auto* action : diagnostics->Controls<ActionSetting>())
    if (action->id() == "community_mod.diagnostics.dump_hook_activity")
      dump = action;
  Check(activity && activity->default_value() == false && activity->metadata().timing == ApplyTiming::Live
            && std::ranges::contains(diagnostics->Controls<BooleanSetting>(), activity) && dump
            && !dump->Read(0).actionable(),
        "monitor is opt-in and dump respects disabled logging");
  spdlog::set_level(spdlog::level::info);
  Check(dump->Read(0).actionable() && dump->Read(0).value == "Installation only",
        "installation snapshot is available before monitoring starts");
  Check(activity->SetFromUser(true, activity->Observe()).outcome == Outcome::AppliedVerified
            && hook_activity::monitor.Enabled() && std::get<bool>(saved.at("diagnostics.hook_activity")),
        "monitor starts immediately and saves its preference");
  const auto before_dump = save_calls;
  dump->invoke(0);
  Check(dump->Read(0).value.contains("1 logged") && save_calls == before_dump,
        "manual snapshot reports completion without saving a setting");
  spdlog::set_level(spdlog::level::off);
  Check(activity->SetFromUser(false, activity->Observe()).outcome == Outcome::AppliedVerified
            && !hook_activity::monitor.Enabled(),
        "monitor stops immediately");
  auto* tracker = Find<BooleanSetting>(catalog, "ui.show_event_tracker");
  Enable("EventTracker");
  features.back().frame_ready = false;
  Check(tracker && !tracker->Observe().state.known(), "tracker requires its frame callback");
  features.back().frame_ready = true;
  Check(tracker->Observe().state.known() && tracker->default_value() == true, "ready HUD tracker defaults on");
  Check(!Find<SliderSetting>(catalog, "ui.event_tracker_rows") && !ExactRow("ui.event_tracker_rows")
            && !Find<ChoiceSetting>(catalog, "ui.event_tracker_next_position"),
        "paging preferences have no duplicate standalone controls");
  {
    auto* soonest = Find<BooleanSetting>(catalog, "ui.event_tracker_soonest_first");
    auto* hide    = Find<BooleanSetting>(catalog, "ui.event_tracker_hide_completed");
    auto* task    = Find<BooleanSetting>(catalog, "ui.event_tracker_alliance_task");
    auto* keep    = Find<BooleanSetting>(catalog, "ui.event_tracker_keep_on_target");
    Check(keep && keep->default_value() == true && keep->metadata().timing == ApplyTiming::Live,
          "keeping the tracker visible when targeting defaults on and can change live");
    Check(task && task->default_value() == true && task->metadata().timing == ApplyTiming::Live,
          "Alliance Tournament auto-follow defaults on and can change live");
    auto* days       = Find<SliderSetting>(catalog, "ui.event_tracker_days");
    auto* style      = Find<ChoiceSetting>(catalog, "ui.event_tracker_style");
    auto* skin       = Find<ChoiceSetting>(catalog, "ui.event_tracker_skin");
    auto* artwork    = Find<BooleanSetting>(catalog, "ui.event_tracker_artwork");
    auto* border     = Find<BooleanSetting>(catalog, "ui.event_tracker_border");
    auto* opacity    = Find<SliderSetting>(catalog, "ui.event_tracker_background_opacity");
    auto* appearance = ExactRow("ui.event_tracker_labels");
    Check(appearance && appearance->Read(0).actionable(), "the tracker preview is available by default");
    {
      auto preview = appearance->make_text_entry();
      Check(preview && preview->tracker && preview->tracker->style == EventTrackerStyle::kPhD
                && preview->tracker->skin == EventTrackerSkin::kGreen && preview->tracker->artwork
                && preview->tracker->ShowMilestoneWidths() && preview->tracker->pips == EventTrackerPips::kProportional
                && preview->tracker->next_position == EventTrackerNext::kTop && preview->tracker->rows == 0
                && preview->tracker->labels == EventTrackerLabels::kStripe && !preview->tracker->phd_filled
                && preview->tracker->strip == EventTrackerStrip::kBand,
            "a fresh preview opens with the Green PhD preset");
      preview->cancel();
    }
    // Exercise the existing saved preferences through disable, re-enable, edits and reset.
    Check(tracker->SetFromUser(false, tracker->Observe()).outcome == Outcome::AppliedVerified
              && !std::get<bool>(saved.at("ui.show_event_tracker")),
          "players can disable the tracker");
    auto& ui                        = Config::Get().ui;
    ui.event_tracker_style          = EventTrackerStyle::kCompact;
    ui.event_tracker_skin           = EventTrackerSkin::kDefault;
    ui.event_tracker_labels         = EventTrackerLabels::kText;
    ui.event_tracker_pips           = EventTrackerPips::kEqual;
    ui.event_tracker_strip          = EventTrackerStrip::kLine;
    ui.event_tracker_next_position  = EventTrackerNext::kBottom;
    ui.event_tracker_alliance_task  = false;
    ui.event_tracker_keep_on_target = false;
    Check(appearance && registered.contains("ui.event_tracker_labels") && registered.contains("ui.event_tracker_strip")
              && registered.contains("ui.event_tracker_rounded") && registered.contains("ui.event_tracker_pips")
              && registered.contains("ui.event_tracker_daily_progress")
              && registered.contains("ui.event_tracker_at_progress") && appearance->label == "Tracker appearance"
              && registered.contains("ui.event_tracker_rows") && registered.contains("ui.event_tracker_next_position")
              && appearance->default_label().contains("pages Auto, Next Top")
              && appearance->default_label().contains("Proportional pips")
              && appearance->default_label().contains("progress Bar") && !appearance->Read(0).actionable()
              && !appearance->make_text_entry(),
          "the tracker preview owns the label and card settings and requires an enabled tracker");
    Check(soonest && hide && days && days->exact_editor, "all three HUD filters have settings controls");
    Check(
        style && !style->multiple()
            && style->labels()
                   == std::vector<std::string>{"Compact", "Detailed", "Slim", "Grouped", "Cards", "PhD", "PhD Classic"}
            && style->state().metadata().timing == ApplyTiming::Live,
        "tracker styles are live single-choice options");
    Check(skin && !skin->multiple()
              && skin->labels() == std::vector<std::string>{"Default", "MJ_Hat", "Green", "Picard"}
              && skin->state().metadata().timing == ApplyTiming::Live,
          "tracker skins are live single-choice options");
    Check(artwork && artwork->default_value() && artwork->metadata().timing == ApplyTiming::Live,
          "tracker artwork is a live toggle that defaults on");
    Check(border && border->default_value() == true && border->metadata().timing == ApplyTiming::Live,
          "the tracker border is a live toggle that defaults on");
    Check(opacity && opacity->exact_editor && opacity->minimum() == 0 && opacity->maximum() == 100
              && opacity->Snap(36.7f) == 37 && opacity->label() == SliderLabel::Value
              && opacity->state().metadata().unit == "%" && opacity->state().metadata().timing == ApplyTiming::Live
              && opacity->exact_editor->default_label() == "100%",
          "tracker background opacity uses a live whole-percent slider and exact editor");
    NativeViewState sort_view(*soonest), hide_view(*hide), days_view(*days), style_view(*style, 1);
    NativeViewState skin_view(*skin, 1), artwork_view(*artwork), opacity_view(*opacity);
    NativeViewState task_view(*task), border_view(*border), keep_view(*keep);
    const auto      bind = [&] {
      task_view.Bind();
      keep_view.Bind();
      sort_view.Bind();
      hide_view.Bind();
      days_view.Bind();
      style_view.Bind();
      skin_view.Bind();
      artwork_view.Bind();
      border_view.Bind();
      opacity_view.Bind();
    };
    bind();
    const auto disabled_revision = style->state().Observe().revision;
    Check(!style_view.enabled() && style_view.presentation_label().starts_with("<color=#9AAAB4>")
              && style_view.presentation_label().find("HUD tracker off") != std::string::npos
              && style_view.Request(true) == Outcome::Rejected,
          "disabled tracker style choices show the same gray explanation as the HUD filters");
    Check(!skin_view.enabled() && skin_view.Request(true) == Outcome::Rejected && !artwork_view.enabled()
              && artwork_view.Request(false) == Outcome::Rejected,
          "tracker skin and artwork are disabled while following is off");
    Check(!border_view.enabled() && border_view.presentation_label().find("HUD tracker off") != std::string::npos
              && border_view.Request(false) == Outcome::Rejected && Config::Get().ui.event_tracker_border,
          "the border toggle explains why it is disabled when the tracker is off");
    Check(!opacity_view.enabled() && !opacity->exact_editor->Read(0).actionable()
              && opacity_view.presentation_label().find("HUD tracker off") != std::string::npos
              && opacity_view.Request(0.0f) == Outcome::Rejected,
          "turning off the tracker disables both ways to edit background opacity");
    Check(!task_view.enabled() && task_view.Request(true) == Outcome::Rejected,
          "auto-follow is disabled while the tracker is off");
    Check(!keep_view.enabled() && keep_view.Request(true) == Outcome::Rejected,
          "the target preference is disabled when the tracker is off");
    Check(!sort_view.enabled() && !hide_view.enabled() && !days_view.enabled()
              && !days->exact_editor->Read(0).actionable() && !sort_view.parentChanged()
              && hide_view.presentation_label().find("HUD tracker off") != std::string::npos,
          "tracker controls remain visible but disabled while following is off");
    Check(tracker->SetFromUser(true, tracker->Observe()).outcome == Outcome::AppliedVerified
              && sort_view.parentChanged() && hide_view.parentChanged()
              && style->state().Observe().revision != disabled_revision,
          "enabling tracking requests an in-place refresh of dependent toggles and style choices");
    bind();
    Check(task_view.enabled() && task_view.Request(true) == Outcome::AppliedVerified
              && Config::Get().ui.event_tracker_alliance_task
              && std::get<bool>(saved.at("ui.event_tracker_alliance_task")),
          "auto-follow saves its own setting once tracking is enabled");
    Check(keep_view.enabled() && keep_view.Request(true) == Outcome::AppliedVerified
              && Config::Get().ui.event_tracker_keep_on_target
              && std::get<bool>(saved.at("ui.event_tracker_keep_on_target")),
          "keeping the tracker visible saves independently of other HUD preferences");
    Check(style_view.enabled() && style_view.selected() == 0 && style_view.Request(true) == Outcome::AppliedVerified
              && Config::Get().ui.event_tracker_style == EventTrackerStyle::kDetailed
              && std::get<std::string>(saved.at("ui.event_tracker_style")) == "detailed",
          "the rebound tracker style keeps Compact and saves Detailed immediately");
    Check(opacity_view.enabled() && opacity_view.number() == 100 && opacity->exact_editor->Read(0).actionable()
              && opacity_view.Request(-1.0f) == Outcome::Rejected && opacity_view.Request(101.0f) == Outcome::Rejected
              && opacity_view.Request(0.0f) == Outcome::AppliedVerified
              && Config::Get().ui.event_tracker_background_opacity == 0
              && std::get<int64_t>(saved.at("ui.event_tracker_background_opacity")) == 0
              && opacity->exact_editor->Read(0).value == "0%",
          "transparent tracker backgrounds save as zero while invalid percentages are rejected");
    Check(opacity->state().Reset(opacity->state().Observe()).outcome == Outcome::AppliedVerified
              && Config::Get().ui.event_tracker_background_opacity == 100
              && std::get<int64_t>(saved.at("ui.event_tracker_background_opacity")) == 100,
          "resetting tracker opacity restores the original background");
    opacity_view.Bind();
    Check(opacity_view.Request(36.7f) == Outcome::AppliedVerified
              && std::get<int64_t>(saved.at("ui.event_tracker_background_opacity")) == 37
              && opacity->exact_editor->Read(0).value == "37%",
          "dragging the opacity slider saves the nearest whole percentage");
    const auto& registered_pages = catalog.RegisteredPages();
    const auto  page             = std::ranges::find(registered_pages, "community_mod.claims", &PageCatalog::Page::id);
    Check(page != registered_pages.end() && !page->IsVisible(artwork->id()), "the Default skin omits the artwork row");
    Check(skin_view.enabled() && skin_view.selected() == 0 && skin_view.Request(true) == Outcome::AppliedVerified
              && Config::Get().ui.event_tracker_skin == EventTrackerSkin::kMjHat
              && std::get<std::string>(saved.at("ui.event_tracker_skin")) == "mj_hat"
              && Config::Get().ui.event_tracker_style == EventTrackerStyle::kDetailed
              && Config::Get().ui.event_tracker_background_opacity == 37,
          "MJ_Hat saves immediately and keeps Detailed and the selected opacity");
    Check(page->IsVisible(artwork->id()) && artwork_view.enabled()
              && artwork_view.Request(false) == Outcome::AppliedVerified && !Config::Get().ui.event_tracker_artwork
              && !std::get<bool>(saved.at("ui.event_tracker_artwork"))
              && Config::Get().ui.event_tracker_skin == EventTrackerSkin::kMjHat
              && Config::Get().ui.event_tracker_background_opacity == 37,
          "hiding the portrait saves the preference and keeps MJ_Hat and opacity");
    Check(border_view.enabled() && border_view.value() == true && border_view.Request(false) == Outcome::AppliedVerified
              && !Config::Get().ui.event_tracker_border && !std::get<bool>(saved.at("ui.event_tracker_border"))
              && !Config::Get().ui.event_tracker_artwork
              && Config::Get().ui.event_tracker_skin == EventTrackerSkin::kMjHat
              && Config::Get().ui.event_tracker_background_opacity == 37,
          "hiding the tracker border saves immediately and preserves the skin, artwork and opacity");
    Check(style->state().Reset(style->state().Observe()).outcome == Outcome::AppliedVerified
              && Config::Get().ui.event_tracker_style == EventTrackerStyle::kPhD
              && std::get<std::string>(saved.at("ui.event_tracker_style")) == "phd",
          "Use Default restores and saves PhD");
    NativeViewState slim_view(*style, 2);
    slim_view.Bind();
    Check(slim_view.Request(true) == Outcome::AppliedVerified
              && Config::Get().ui.event_tracker_style == EventTrackerStyle::kSlim
              && std::get<std::string>(saved.at("ui.event_tracker_style")) == "slim",
          "Slim applies immediately and saves its canonical name");
    Check(Config::Get().ui.event_tracker_skin == EventTrackerSkin::kMjHat
              && skin->state().Reset(skin->state().Observe()).outcome == Outcome::AppliedVerified
              && Config::Get().ui.event_tracker_skin == EventTrackerSkin::kGreen
              && std::get<std::string>(saved.at("ui.event_tracker_skin")) == "green"
              && Config::Get().ui.event_tracker_style == EventTrackerStyle::kSlim
              && Config::Get().ui.event_tracker_background_opacity == 37,
          "switching layouts keeps the skin and resetting the skin preserves layout and opacity");
    artwork_view.Bind();
    Check(artwork_view.enabled() && artwork_view.value() == false
              && artwork->Reset(artwork->Observe()).outcome == Outcome::AppliedVerified
              && Config::Get().ui.event_tracker_artwork && std::get<bool>(saved.at("ui.event_tracker_artwork")),
          "Green retains the artwork preference and the toggle can restore its default");
    Check(sort_view.enabled() && hide_view.enabled() && days_view.enabled() && days->exact_editor->Read(0).actionable()
              && sort_view.Request(false) == Outcome::AppliedVerified
              && hide_view.Request(false) == Outcome::AppliedVerified
              && days_view.Request(7.0f) == Outcome::AppliedVerified
              && !std::get<bool>(saved.at("ui.event_tracker_soonest_first"))
              && !std::get<bool>(saved.at("ui.event_tracker_hide_completed"))
              && std::get<int64_t>(saved.at("ui.event_tracker_days")) == 7,
          "tracker controls save booleans and an integer day count");
    NativeViewState grouped_view(*style, 3), default_view(*skin, 0);
    grouped_view.Bind();
    default_view.Bind();
    Check(grouped_view.Request(true) == Outcome::AppliedVerified
              && Config::Get().ui.event_tracker_style == EventTrackerStyle::kGrouped
              && std::get<std::string>(saved.at("ui.event_tracker_style")) == "grouped"
              && Config::Get().ui.event_tracker_skin == EventTrackerSkin::kGreen && sort_view.parentChanged(),
          "Grouped uses the current skin and requests a refresh of the sort control");
    sort_view.Bind();
    Check(!sort_view.enabled() && sort_view.unavailableReason() == "Style sorts by time"
              && sort_view.Request(true) == Outcome::Rejected && !Config::Get().ui.event_tracker_soonest_first,
          "Grouped disables manual sort changes without editing the saved preference");
    Check(default_view.Request(true) == Outcome::AppliedVerified
              && Config::Get().ui.event_tracker_skin == EventTrackerSkin::kDefault
              && std::get<std::string>(saved.at("ui.event_tracker_skin")) == "default"
              && Config::Get().ui.event_tracker_style == EventTrackerStyle::kGrouped
              && Config::Get().ui.event_tracker_background_opacity == 37 && Config::Get().ui.event_tracker_artwork,
          "the Default palette saves immediately and keeps the layout, opacity and portrait preference");
    {
      auto draft            = appearance->make_text_entry();
      draft->tracker->style = EventTrackerStyle::kPhD;
      draft->tracker->skin  = EventTrackerSkin::kMjHat;
      Check(draft->commit("") && appearance->Read(0).value == "PhD · Thin"
                && std::get<std::string>(saved.at("ui.event_tracker_style")) == "phd"
                && std::get<std::string>(saved.at("ui.event_tracker_skin")) == "mj_hat"
                && Config::Get().ui.event_tracker_strip == EventTrackerStrip::kLine
                && Config::Get().ui.event_tracker_labels == EventTrackerLabels::kText
                && Config::Get().ui.event_tracker_rounded && Config::Get().ui.event_tracker_background_opacity == 37,
            "PhD saves independently with the player's normal Cards preferences intact");
      draft                      = appearance->make_text_entry();
      draft->tracker->phd_filled = true;
      draft->tracker->skin       = EventTrackerSkin::kPicard;
      Check(draft->commit("") && appearance->Read(0).value == "PhD · Filled"
                && std::get<bool>(saved.at("ui.event_tracker_phd_filled"))
                && std::get<std::string>(saved.at("ui.event_tracker_skin")) == "picard",
            "PhD saves the rail independently from its palette");
      draft                 = appearance->make_text_entry();
      draft->tracker->style = EventTrackerStyle::kPhDClassic;
      Check(draft->commit("") && appearance->Read(0).value == "PhD Classic"
                && std::get<std::string>(saved.at("ui.event_tracker_style")) == "phd_classic"
                && Config::Get().ui.event_tracker_phd_filled,
            "Classic has its own style and preserves the other PhD rail");
      draft                 = appearance->make_text_entry();
      draft->tracker->style = EventTrackerStyle::kPhD;
      draft->tracker->skin = EventTrackerSkin::kGreen;
      Check(draft->commit("") && appearance->Read(0).value == "PhD · Filled"
                && Config::Get().ui.event_tracker_style == EventTrackerStyle::kPhD,
            "changing palettes preserves the PhD style");
      draft                 = appearance->make_text_entry();
      draft->tracker->style = EventTrackerStyle::kCards;
      Check(draft->commit("") && appearance->Read(0).value == "Text"
                && std::get<std::string>(saved.at("ui.event_tracker_skin")) == "green",
            "switching back to Cards restores the selected label style");
      draft                 = appearance->make_text_entry();
      draft->tracker->style = EventTrackerStyle::kGrouped;
      Check(draft->commit(""), "restore Grouped for the preview lifecycle checks");
    }
    {
      const auto before = save_calls;
      auto       draft  = appearance->make_text_entry();
      Check(draft && draft->tracker && draft->tracker->rows == 0
                && draft->tracker->next_position == EventTrackerNext::kBottom,
            "preview opens at Auto and Bottom");
      draft->tracker->rows          = 4;
      draft->tracker->next_position = EventTrackerNext::kTop;
      draft->cancel();
      Check(!draft->commit("") && save_calls == before && Config::Get().ui.event_tracker_rows == 0
                && Config::Get().ui.event_tracker_next_position == EventTrackerNext::kBottom,
            "cancelling discards both paging changes");
      for (int invalid : {-1, 11}) {
        draft                         = appearance->make_text_entry();
        draft->tracker->rows          = invalid;
        draft->tracker->next_position = EventTrackerNext::kTop;
        Check(!draft->commit("") && save_calls == before, "invalid page limit prevents partial Apply");
      }
      draft                         = appearance->make_text_entry();
      draft->tracker->rows          = 1;
      draft->tracker->next_position = EventTrackerNext(2);
      Check(!draft->commit("") && save_calls == before, "invalid Next position prevents partial Apply");
      auto stale           = appearance->make_text_entry();
      auto reset           = appearance->prepare_reset();
      draft                = appearance->make_text_entry();
      draft->tracker->rows = 10;
      Check(draft->commit("") && save_calls == before + 1 && !stale->commit("") && !reset.current()
                && Config::Get().ui.event_tracker_rows == 10
                && std::get<int64_t>(saved.at("ui.event_tracker_rows")) == 10,
            "applying the maximum writes one value and invalidates stale drafts and resets");
      stale                         = appearance->make_text_entry();
      reset                         = appearance->prepare_reset();
      draft                         = appearance->make_text_entry();
      draft->tracker->next_position = EventTrackerNext::kTop;
      Check(draft->commit("") && !stale->commit("") && !reset.current() && save_calls == before + 2
                && std::get<std::string>(saved.at("ui.event_tracker_next_position")) == "top",
            "applying only the position keeps the selected count");
      draft = appearance->make_text_entry();
      Check(draft->tracker->rows == 10 && draft->tracker->next_position == EventTrackerNext::kTop,
            "reopening restores both paging preferences");
      save_status_override["ui.event_tracker_rows"] = SaveState::Failed;
      Check(appearance->save_status().state == SaveState::Failed, "the appearance row surfaces a paging save failure");
      appearance->retry();
      Check(appearance->save_status().state == SaveState::Saved && save_calls == before + 3,
            "retry saves only the failed paging preference");
      draft->tracker->rows          = 0;
      draft->tracker->next_position = EventTrackerNext::kBottom;
      Check(draft->commit("") && save_calls == before + 5 && std::get<int64_t>(saved.at("ui.event_tracker_rows")) == 0
                && std::get<std::string>(saved.at("ui.event_tracker_next_position")) == "bottom",
            "Apply persists Auto and Bottom together");
    }
    {
      const auto preview_saves = save_calls;
      preview_available        = false;
      Check(!appearance->Read(0).actionable() && appearance->Read(0).value == "Game dialog unavailable"
                && !appearance->make_text_entry() && style->state().Observe().state.known(),
            "missing native dialogs disable only the preview and explain why");
      preview_available        = true;
      auto       draft         = appearance->make_text_entry();
      Check(
          appearance->Read(0).actionable() && draft && draft->tracker && draft->native_dialog && !draft->apply_on_enter
              && draft->title == "Tracker appearance" && draft->tracker->style == EventTrackerStyle::kGrouped
              && draft->tracker->skin == EventTrackerSkin::kGreen && draft->tracker->labels == EventTrackerLabels::kText
              && draft->tracker->opacity == 37 && !draft->tracker->border && draft->tracker->artwork
              && draft->tracker->strip == EventTrackerStrip::kLine && draft->tracker->rounded
              && draft->tracker->pips == EventTrackerPips::kEqual
              && draft->tracker->daily_progress == EventTrackerTaskProgress::kBar
              && draft->tracker->at_progress == EventTrackerTaskProgress::kBar,
          "the native appearance preview starts from all current preferences");
      const auto original     = *draft->tracker;
      draft->tracker->skin    = EventTrackerSkin::kDefault;
      draft->tracker->strip   = EventTrackerStrip::kBand;
      draft->tracker->rounded = false;
      draft->tracker->pips    = EventTrackerPips::kProportional;
      draft->tracker->SetProgress(EventTrackerTaskProgress::kCount);
      draft->cancel();
      Check(!draft->commit("") && Config::Get().ui.event_tracker_skin == original.skin && save_calls == preview_saves
                && Config::Get().ui.event_tracker_pips == original.pips
                && Config::Get().ui.event_tracker_daily_progress == original.daily_progress
                && Config::Get().ui.event_tracker_at_progress == original.at_progress
                && Config::Get().ui.event_tracker_strip == original.strip && Config::Get().ui.event_tracker_rounded,
            "cancelling a preview never mutates live appearance and revokes a late Apply");
      draft                   = appearance->make_text_entry();
      draft->tracker->style   = EventTrackerStyle::kCompact;
      draft->tracker->opacity = 101;
      Check(!draft->commit("") && Config::Get().ui.event_tracker_style == original.style && save_calls == preview_saves,
            "invalid opacity blocks the entire preview before any field is applied");
      draft                   = appearance->make_text_entry();
      draft->tracker->strip   = static_cast<EventTrackerStrip>(2);
      draft->tracker->rounded = false;
      Check(!draft->commit("") && Config::Get().ui.event_tracker_rounded && save_calls == preview_saves,
            "invalid strip selection blocks the entire preview");
      draft                 = appearance->make_text_entry();
      draft->tracker->style = EventTrackerStyle::kCards;
      draft->tracker->pips  = static_cast<EventTrackerPips>(3);
      Check(!draft->commit("") && Config::Get().ui.event_tracker_style == original.style && save_calls == preview_saves,
            "invalid pip widths block the entire preview before changing the style");
      for (auto field : {&TrackerAppearance::daily_progress, &TrackerAppearance::at_progress}) {
        draft                    = appearance->make_text_entry();
        draft->tracker->style    = EventTrackerStyle::kCards;
        (*draft->tracker).*field = static_cast<EventTrackerTaskProgress>(2);
        Check(!draft->commit("") && Config::Get().ui.event_tracker_style == original.style
                  && save_calls == preview_saves,
              "invalid task progress blocks the entire preview before changing the style");
      }
      auto stale             = appearance->make_text_entry();
      draft                  = appearance->make_text_entry();
      draft->tracker->labels = EventTrackerLabels::kStripe;
      Check(draft->commit("") && !draft->commit("") && save_calls == preview_saves + 1
                && Config::Get().ui.event_tracker_labels == EventTrackerLabels::kStripe
                && std::get<std::string>(saved.at("ui.event_tracker_labels")) == "stripe",
            "Apply writes just the changed appearance preference once");
      stale->tracker->skin = EventTrackerSkin::kDefault;
      Check(!stale->commit("") && save_calls == preview_saves + 1
                && Config::Get().ui.event_tracker_skin == original.skin,
            "a stale appearance draft cannot overwrite newer settings");
      draft           = appearance->make_text_entry();
      *draft->tracker = {EventTrackerStyle::kCards,
                         EventTrackerSkin::kMjHat,
                         EventTrackerLabels::kBadge,
                         0,
                         true,
                         false,
                         EventTrackerStrip::kBand,
                         false,
                         EventTrackerPips::kProportional};
      draft->tracker->SetProgress(EventTrackerTaskProgress::kCount);
      Check(draft->commit("") && save_calls == preview_saves + 13
                && !std::get<bool>(saved.at("ui.event_tracker_phd_filled"))
                && std::get<std::string>(saved.at("ui.event_tracker_style")) == "cards"
                && std::get<std::string>(saved.at("ui.event_tracker_skin")) == "mj_hat"
                && std::get<std::string>(saved.at("ui.event_tracker_labels")) == "badge"
                && std::get<int64_t>(saved.at("ui.event_tracker_background_opacity")) == 0
                && std::get<bool>(saved.at("ui.event_tracker_border"))
                && !std::get<bool>(saved.at("ui.event_tracker_artwork"))
                && std::get<std::string>(saved.at("ui.event_tracker_strip")) == "band"
                && std::get<std::string>(saved.at("ui.event_tracker_pips")) == "proportional"
                && std::get<std::string>(saved.at("ui.event_tracker_daily_progress")) == "count"
                && std::get<std::string>(saved.at("ui.event_tracker_at_progress")) == "count"
                && !std::get<bool>(saved.at("ui.event_tracker_rounded")),
            "the preview uses each existing setting's canonical save path");
      draft = appearance->make_text_entry();
      Check(draft->tracker->SharedProgress() == EventTrackerTaskProgress::kCount
                && !draft->tracker->ShowMilestoneWidths() && draft->tracker->strip == EventTrackerStrip::kBand
                && !draft->tracker->rounded && draft->tracker->pips == EventTrackerPips::kProportional
                && draft->tracker->daily_progress == EventTrackerTaskProgress::kCount
                && draft->tracker->at_progress == EventTrackerTaskProgress::kCount,
            "the preview reopens in Count and retains the saved Bar widths");
      draft->tracker->SetProgress(EventTrackerTaskProgress::kBar);
      Check(draft->tracker->ShowMilestoneWidths() && draft->tracker->pips == EventTrackerPips::kProportional,
            "Bar recovers proportional segments after applying and reopening Count");
      *draft->tracker = original;
      Check(draft->commit("") && save_calls == preview_saves + 25
                && std::get<bool>(saved.at("ui.event_tracker_phd_filled")),
            "appearance edits round-trip all twelve changed settings");
      const auto restored_saves = save_calls;
      draft                     = appearance->make_text_entry();
      draft->tracker->opacity   = 85;
      ++visit;
      Check(!draft->commit("") && save_calls == restored_saves, "leaving the page revokes an appearance draft");
      stale                 = appearance->make_text_entry();
      auto reset            = appearance->prepare_reset();
      draft                 = appearance->make_text_entry();
      draft->tracker->strip = EventTrackerStrip::kBand;
      Check(draft->commit("") && !stale->commit("") && !reset.current() && Config::Get().ui.event_tracker_rounded
                && save_calls == restored_saves + 1,
            "changing only the strip invalidates earlier previews and resets without changing corners");
      save_status_override["ui.event_tracker_strip"] = SaveState::Failed;
      Check(appearance->save_status().state == SaveState::Failed && !appearance->status().empty(),
            "the preview exposes failed saves for card preferences");
      appearance->retry();
      Check(appearance->save_status().state == SaveState::Saved && save_calls == restored_saves + 2,
            "retry only saves the failed card preference");
      stale                = appearance->make_text_entry();
      reset                = appearance->prepare_reset();
      draft                = appearance->make_text_entry();
      draft->tracker->pips = EventTrackerPips::kProportional;
      Check(draft->commit("") && !stale->commit("") && !reset.current() && save_calls == restored_saves + 3
                && Config::Get().ui.event_tracker_pips == EventTrackerPips::kProportional,
            "changing pip widths alone invalidates earlier previews and resets");
      save_status_override["ui.event_tracker_pips"] = SaveState::Failed;
      Check(appearance->save_status().state == SaveState::Failed, "the preview exposes a failed pip save");
      appearance->retry();
      Check(appearance->save_status().state == SaveState::Saved && save_calls == restored_saves + 4
                && std::get<std::string>(saved.at("ui.event_tracker_pips")) == "proportional",
            "a pip retry leaves the other preferences alone");
      stale                          = appearance->make_text_entry();
      reset                          = appearance->prepare_reset();
      draft                          = appearance->make_text_entry();
      draft->tracker->daily_progress = EventTrackerTaskProgress::kCount;
      Check(draft->commit("") && !stale->commit("") && !reset.current() && save_calls == restored_saves + 5
                && std::get<std::string>(saved.at("ui.event_tracker_daily_progress")) == "count"
                && std::get<std::string>(saved.at("ui.event_tracker_at_progress")) == "bar",
            "changing only Daily Goals leaves Alliance Tournament alone and invalidates earlier previews and resets");
      stale                       = appearance->make_text_entry();
      reset                       = appearance->prepare_reset();
      draft                       = appearance->make_text_entry();
      Check(!draft->tracker->SharedProgress(), "an existing mixed choice is preserved until a shared mode is selected");
      draft->tracker->SetProgress(EventTrackerTaskProgress::kCount);
      Check(draft->commit("") && !stale->commit("") && !reset.current() && save_calls == restored_saves + 6
                && Config::Get().ui.event_tracker_daily_progress == EventTrackerTaskProgress::kCount
                && std::get<std::string>(saved.at("ui.event_tracker_at_progress")) == "count",
            "applying Count to mixed settings saves only the changed task and invalidates earlier previews and resets");
      save_status_override["ui.event_tracker_at_progress"] = SaveState::Failed;
      Check(appearance->save_status().state == SaveState::Failed, "the preview exposes a failed task progress save");
      appearance->retry();
      Check(appearance->save_status().state == SaveState::Saved && save_calls == restored_saves + 7,
            "retry only saves the failed task progress preference");
      Config::Get().control.save_settings = false;
      stale                               = appearance->make_text_entry();
      draft                               = appearance->make_text_entry();
      draft->tracker->rounded             = false;
      Check(draft->commit("") && !stale->commit("") && !Config::Get().ui.event_tracker_rounded
                && Config::Get().ui.event_tracker_strip == EventTrackerStrip::kBand,
            "changing only corners invalidates earlier previews and keeps the strip");
      draft                         = appearance->make_text_entry();
      draft->tracker->labels        = EventTrackerLabels::kBadge;
      draft->tracker->pips          = EventTrackerPips::kEqual;
      draft->tracker->strip         = EventTrackerStrip::kLine;
      draft->tracker->rows          = 1;
      draft->tracker->next_position = EventTrackerNext::kBottom;
      Check(draft->commit("") && !runtime_config::CanSaveSetting("ui", "event_tracker_labels")
                && Config::Get().ui.event_tracker_labels == EventTrackerLabels::kBadge,
            "tracker labels can change for this session while saving is disabled");
      appearance->reset();
      Config::Get().control.save_settings = true;
      Check(Config::Get().ui.event_tracker_labels == EventTrackerLabels::kStripe
                && Config::Get().ui.event_tracker_skin == original.skin
                && Config::Get().ui.event_tracker_style == original.style
                && Config::Get().ui.event_tracker_pips == EventTrackerPips::kProportional
                && Config::Get().ui.event_tracker_daily_progress == original.daily_progress
                && Config::Get().ui.event_tracker_at_progress == original.at_progress
                && Config::Get().ui.event_tracker_strip == EventTrackerStrip::kBand
                && Config::Get().ui.event_tracker_rounded && Config::Get().ui.event_tracker_rows == 0
                && !Config::Get().ui.event_tracker_phd_filled
                && Config::Get().ui.event_tracker_next_position == EventTrackerNext::kTop,
            "the preview row resets paging, labels, progress, strip, rail and corners");
      const auto session_saves = save_calls;
      appearance->reset();
      Check(save_calls == session_saves + 9 && !std::get<bool>(saved.at("ui.event_tracker_phd_filled"))
                && std::get<std::string>(saved.at("ui.event_tracker_strip")) == "band"
                && std::get<int64_t>(saved.at("ui.event_tracker_rows")) == 0
                && std::get<std::string>(saved.at("ui.event_tracker_next_position")) == "top"
                && std::get<std::string>(saved.at("ui.event_tracker_labels")) == "stripe"
                && std::get<std::string>(saved.at("ui.event_tracker_pips")) == "proportional"
                && std::get<std::string>(saved.at("ui.event_tracker_daily_progress")) == "bar"
                && std::get<std::string>(saved.at("ui.event_tracker_at_progress")) == "bar"
                && std::get<bool>(saved.at("ui.event_tracker_rounded")),
            "an explicit reset with saving on writes even defaults already active for this session");
    }
    NativeViewState cards_view(*style, 4);
    cards_view.Bind();
    Check(cards_view.Request(true) == Outcome::AppliedVerified
              && Config::Get().ui.event_tracker_style == EventTrackerStyle::kCards
              && std::get<std::string>(saved.at("ui.event_tracker_style")) == "cards"
              && Config::Get().ui.event_tracker_skin == EventTrackerSkin::kGreen,
          "Cards is the fifth tracker style and preserves the skin");
    sort_view.Bind();
    Check(!sort_view.enabled() && sort_view.unavailableReason() == "Style sorts by time"
              && sort_view.Request(true) == Outcome::Rejected && !Config::Get().ui.event_tracker_soonest_first,
          "Cards also sorts by deadline and keeps the player's saved sort preference");
    slim_view.Bind();
    Check(slim_view.Request(true) == Outcome::AppliedVerified && sort_view.parentChanged(),
          "switching back to Slim requests a refresh of the sort control");
    bind();
    Check(sort_view.enabled() && sort_view.value() == false
              && !std::get<bool>(saved.at("ui.event_tracker_soonest_first"))
              && Config::Get().ui.event_tracker_skin == EventTrackerSkin::kGreen,
          "Slim restores follow order and keeps Green");
    Check(tracker->SetFromUser(false, tracker->Observe()).outcome == Outcome::AppliedVerified
              && sort_view.parentChanged() && hide_view.parentChanged() && hide_view.Request(true) == Outcome::Rejected
              && days_view.Request(4.0f) == Outcome::Rejected && !Config::Get().ui.event_tracker_hide_completed
              && task_view.Request(false) == Outcome::Rejected && Config::Get().ui.event_tracker_alliance_task
              && border_view.Request(true) == Outcome::Rejected && !Config::Get().ui.event_tracker_border
              && style_view.Request(true) == Outcome::Rejected && opacity_view.Request(0.0f) == Outcome::Rejected
              && skin_view.Request(true) == Outcome::Rejected && Config::Get().ui.event_tracker_background_opacity == 37
              && Config::Get().ui.event_tracker_style == EventTrackerStyle::kSlim
              && Config::Get().ui.event_tracker_days == 7,
          "disabling tracking rejects stale edits and leaves the player's HUD style and filters intact");
    Config::Get().ui.event_tracker_days = 31;
    days_view.Bind();
    Check(!days_view.enabled() && days_view.presentation_label().find("HUD tracker off") != std::string::npos,
          "a saved exact value above the slider maximum does not suggest editing a disabled control");
    Config::Get().ui.event_tracker_days = 7;
  }
  features.pop_back();
  auto* arena_retry = Find<BooleanSetting>(catalog, "diagnostics.arena_retry_once");
  Check(arena_retry && !arena_retry->Observe().state.known(), "Arena Retry needs working quit protection");
  Enable("RuntimeConfig");
  for (const char* key : {"diagnostics.arena_login", "diagnostics.arena_retry_once"}) {
    auto* row = Find<BooleanSetting>(catalog, key);
    Check(row && registered.contains(key) && row->default_value() == false
              && row->metadata().timing == ApplyTiming::Restart
              && std::ranges::any_of(diagnostics->Controls<BooleanSetting>(), [&](auto* item) { return item == row; }),
          "Arena login controls are opt-in restart settings on the Diagnostics page");
    Check(row->SetFromUser(true, row->Observe()).outcome == Outcome::AppliedVerified && row->restart_pending()
              && std::get<bool>(saved.at(key)) && !Config::Get().diagnostics.arena_login
              && !Config::Get().diagnostics.arena_retry_once,
          "saving an Arena option leaves both startup values unchanged");
    Check(row->SetFromUser(false, row->Observe()).outcome == Outcome::AppliedVerified && !row->restart_pending()
              && !std::get<bool>(saved.at(key)),
          "an Arena opt-in can be cancelled before restarting");
  }
  for (const bool log : {false, true}) {
    for (const bool retry : {false, true}) {
      toml::table effective;
      const auto  parsed =
          Config::Parse(toml::table{{"diagnostics", toml::table{{"arena_login", log}, {"arena_retry_once", retry}}}},
                        effective, false);
      Check(parsed->diagnostics.arena_login == log && parsed->diagnostics.arena_retry_once == retry,
            "Arena login logging and automatic Retry are independent");
    }
  }
  for (const auto* value : {"1", "-1", "'true'"}) {
    toml::table effective;
    const auto  file =
        toml::parse(std::string("[diagnostics]\narena_login = ") + value + "\narena_retry_once = " + value);
    const auto parsed = Config::Parse(file, effective, false);
    Check(!parsed->diagnostics.arena_login && !parsed->diagnostics.arena_retry_once
              && !effective["diagnostics"]["arena_retry_once"].value_or(true),
          "non-boolean values cannot opt in to an Arena login action or log");
  }
  auto* hook_log = Find<BooleanSetting>(catalog, "diagnostics.hook_failures");
  Check(hook_log && hook_log->default_value() && hook_log->metadata().timing == ApplyTiming::Restart
            && std::ranges::contains(diagnostics->Controls<BooleanSetting>(), hook_log),
        "startup hook details default on under Diagnostics");
  Check(hook_log->SetFromUser(false, hook_log->Observe()).outcome == Outcome::AppliedVerified
            && hook_log->restart_pending() && Config::Get().diagnostics.hook_failures
            && !std::get<bool>(saved.at("diagnostics.hook_failures")),
        "turning off startup hook details takes effect on the next launch");
  {
    toml::table effective;
    const auto  defaults = Config::Parse(toml::table{}, effective, false);
    Check(defaults->diagnostics.hook_failures && !defaults->diagnostics.hook_activity
              && !defaults->diagnostics.event_milestones && !defaults->diagnostics.cargo
              && !defaults->diagnostics.system_buffs,
          "startup hook details do not enable activity monitoring or feature logs");
    toml::table settings{{"diagnostics", toml::table{{"hook_failures", false}, {"hook_activity", true}}}};
    const auto  parsed = Config::Parse(settings, effective, false);
    Check(!parsed->diagnostics.hook_failures && parsed->diagnostics.hook_activity
              && effective["diagnostics"]["hook_failures"].value<bool>() == false,
          "an explicit startup opt-out is preserved independently of live monitoring");
  }
  auto* preview_log = Find<BooleanSetting>(catalog, "graphics.officer_preview_logging");
  Check(preview_log && !preview_log->Observe().state.known(), "preview logging requires its own installed feature");
  Enable("OfficerPreviewControls");
  Enable("Audio");
  auto* cargo_log = Find<BooleanSetting>(catalog, "diagnostics.cargo");
  Check(cargo_log && !cargo_log->Observe().state.known(), "cargo logging requires an installed cargo feature");
  Enable("CargoIndicators");
  features.back().frame_ready = false;
  Check(cargo_log->SetFromUser(true, cargo_log->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().diagnostics.cargo
            && cargo_log->SetFromUser(false, cargo_log->Observe()).outcome == Outcome::AppliedVerified
            && !Config::Get().diagnostics.cargo,
        "panel and fleet logging can be toggled without the legacy counter");
  features.pop_back();
  Enable("InstantCargo");
  features.back().frame_ready = false;
  Check(cargo_log->Observe().state.known(), "counter redraws can log without the selected-ship frame sampler");
  features.back().frame_ready = true;
  auto* timer_log             = Find<BooleanSetting>(catalog, "diagnostics.event_timers");
  Check(timer_log && !timer_log->Observe().state.known(), "timer logging requires an installed event tracker");
  Enable("EventTracker");
  Check(timer_log->Observe().state.reason == UnavailableReason::ParentOff
            && tracker->SetFromUser(true, tracker->Observe()).outcome == Outcome::AppliedVerified,
        "enable the HUD tracker before testing its timer logger");
  features.back().frame_ready = false;
  Check(!timer_log->Observe().state.known(), "timer logging requires event tracker frame delivery");
  features.back().frame_ready = true;
  const auto resets = cargo_log_resets;
  for (const char* key : {"graphics.ui_scale_logging", "graphics.officer_preview_logging", "audio.trace_events",
                          "diagnostics.cargo", "diagnostics.event_milestones", "diagnostics.event_timers",
                          "diagnostics.system_buffs"}) {
    auto* row = Find<BooleanSetting>(catalog, key);
    Check(row && registered.contains(key) && row->default_value() == false
              && row->metadata().timing == ApplyTiming::Live
              && std::ranges::any_of(diagnostics->Controls<BooleanSetting>(),
                                     [&](const auto* item) { return item == row; }),
          "a local logging control is live, opt-in and filed under Diagnostics");
    Check(row->SetFromUser(true, row->Observe()).outcome == Outcome::AppliedVerified && std::get<bool>(saved.at(key))
              && row->SetFromUser(false, row->Observe()).outcome == Outcome::AppliedVerified
              && !std::get<bool>(saved.at(key)),
          "diagnostic changes persist to the existing key and can be turned off");
  }
  Check(tracker->SetFromUser(false, tracker->Observe()).outcome == Outcome::AppliedVerified
            && timer_log->Observe().state.reason == UnavailableReason::ParentOff,
        "timer logging follows the HUD tracker setting");
  features.pop_back();
  Check(cargo_log_resets == resets + 2, "both cargo logging changes reset the baseline even without a render");
  Check(officer_preview->Observe().state.known() && officer_preview->Observe().state.value == false,
        "qualified officer preview owner exposes an opt-in default");
  Check(officer_preview->SetFromUser(true, officer_preview->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().graphics.officer_preview_controls
            && std::get<bool>(saved.at("graphics.officer_preview_controls")),
        "officer preview controls apply live and persist their graphics key");
  Check(officer_preview->SetFromUser(false, officer_preview->Observe()).outcome == Outcome::AppliedVerified
            && !Config::Get().graphics.officer_preview_controls,
        "officer preview controls can be disabled live");
  auto* aai = Find<BooleanSetting>(catalog, "ui.battle_log_summary_preview");
  Check(aai && !aai->Observe().state.known(), "AAI control stays unavailable without its compiled/runtime owner");
  Enable("BattleLogSummary");
  features.back().frame_ready = false;
  Check(!aai->Observe().state.known(), "AAI registration alone does not establish frame delivery");
  features.back().frame_ready = true;
  Check(aai->Observe().state.known() && Config::Get().ui.battle_log_summary_preview,
        "ready native AAI retains the existing enabled default");
  Check(aai->SetFromUser(false, aai->Observe()).outcome == Outcome::AppliedVerified
            && !Config::Get().ui.battle_log_summary_preview
            && !std::get<bool>(saved.at("ui.battle_log_summary_preview")),
        "AAI live toggle retains the registered TOML owner and exact key");
  Check(!Find<BooleanSetting>(catalog, "graphics.borderless_fullscreen"), "dormant borderless behavior is not revived");

  auto* base_detail    = Find<ChoiceSetting>(catalog, "graphics.zoom_label_base_detail");
  auto* base_threshold = Number<float>("graphics.zoom_label_base_threshold");
  auto* player_detail  = Find<ChoiceSetting>(catalog, "graphics.zoom_label_player_detail");
  Check(base_detail && base_threshold && player_detail && !base_detail->state().Observe().state.known()
            && !base_threshold->Observe().state.known() && player_detail->state().Observe().state.known(),
        "an unavailable base owner leaves ship label controls available");
  Enable("BaseLabels");
  struct LabelProfileFixture {
    const char*       prefix;
    FleetLabelProfile Config::Graphics::* profile;
  };
  const LabelProfileFixture label_profiles[]{{"zoom_label_player", &Config::Graphics::zoom_label_player},
                                             {"zoom_label_non_player", &Config::Graphics::zoom_label_non_player},
                                             {"zoom_label_base", &Config::Graphics::zoom_label_base}};
  for (const auto& item : label_profiles) {
    const auto detail_key    = std::string("graphics.") + item.prefix + "_detail";
    const auto threshold_key = std::string("graphics.") + item.prefix + "_threshold";
    auto*      detail        = Find<ChoiceSetting>(catalog, detail_key);
    auto*      threshold     = Number<float>(threshold_key);
    Check(detail && threshold, "ship and base label profiles have independent production controls");
    const std::array before{Config::Get().graphics.zoom_label_player, Config::Get().graphics.zoom_label_non_player,
                            Config::Get().graphics.zoom_label_base};
    const auto       refreshes = fleet_label_refreshes;
    Check(detail->state().SetFromUser(int(FleetLabelDetail::kExpanded), detail->state().Observe()).outcome
                  == Outcome::AppliedVerified
              && fleet_label_refreshes == refreshes + 1,
          "changing fleet-label detail requests its installed gameplay owner refresh");
    Check(detail->state().SetFromUser(int(FleetLabelDetail::kExpanded), detail->state().Observe()).outcome
                  == Outcome::Unchanged
              && fleet_label_refreshes == refreshes + 1,
          "an unchanged fleet-label preference does not enqueue more owner work");
    Check(detail->state().SetFromUser(int(FleetLabelDetail::kNative), detail->state().Observe()).outcome
                  == Outcome::AppliedVerified
              && fleet_label_refreshes == refreshes + 2,
          "returning the final fleet-label override to Native still requests restoration");
    Check(threshold->SetFromUser(.75f, threshold->Observe()).outcome == Outcome::AppliedVerified
              && fleet_label_refreshes == refreshes + 3,
          "exact threshold writes share the gameplay refresh path");
    Check(threshold->SetFromUser(std::numeric_limits<float>::quiet_NaN(), threshold->Observe()).outcome
                  == Outcome::Rejected
              && fleet_label_refreshes == refreshes + 3,
          "rejected threshold writes never request native refresh work");
    Check(std::get<std::string>(saved.at(detail_key)) == "native" && std::get<double>(saved.at(threshold_key)) == .75,
          "each profile persists its own canonical detail and threshold keys");
    for (size_t i = 0; i < std::size(label_profiles); ++i)
      if (label_profiles[i].profile != item.profile) {
        const auto& current = Config::Get().graphics.*label_profiles[i].profile;
        Check(current.detail == before[i].detail && current.zoom_threshold == before[i].zoom_threshold,
              "changing one label profile leaves every other ship/base profile unchanged");
      }
  }

  auto* system_pan = Number<float>("graphics.system_pan_speed");
  auto* galaxy_pan = Number<float>("graphics.galaxy_pan_speed");
  Check(system_pan && galaxy_pan
            && system_pan->SetFromUser(.5f, system_pan->Observe()).outcome == Outcome::AppliedVerified,
        "System pan speed is a separate live setting");
  Check(galaxy_pan->SetFromUser(2.5f, galaxy_pan->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().graphics.system_pan_speed == .5f && Config::Get().graphics.galaxy_pan_speed == 2.5f,
        "Galaxy pan editing leaves the System speed unchanged");
  for (auto* speed : {system_pan, galaxy_pan}) {
    for (float invalid : {0.0f, -0.1f, 0.05f, std::numeric_limits<float>::denorm_min(), 10.01f})
      Check(speed->SetFromUser(invalid, speed->Observe()).outcome == Outcome::Rejected,
            "both pan speed editors reject zero, near-zero and out-of-range values");
    Check(speed->SetFromUser(.1f, speed->Observe()).outcome == Outcome::AppliedVerified,
          "both pan speed editors accept the advertised minimum");
  }
  for (const auto* key : {"graphics.system_pan_speed", "graphics.galaxy_pan_speed"}) {
    auto* control = Find<SliderSetting>(catalog, key);
    Check(control && control->minimum() == .1f && control->maximum() == 3.0f
              && control->state().label().find("Slider: 0.1–3 · Edit: 0.1–10") != std::string::npos,
          "pan sliders publish their real bounds separately from the exact-entry bounds");
    NativeViewState view(*control);
    view.Bind();
    Check(view.Request(.101f) == Outcome::Unchanged && view.displayNumber() == .1f,
          "near-minimum pan dragging snaps and displays a usable positive value");
    Check(view.Request(0.0f) == Outcome::Rejected, "pan sliders cannot select zero");
  }
  Check(Exact("graphics.system_pan_speed")->Read(0).label == "System pan speed",
        "slider range annotation leaves the canonical Edit row label clean");
  auto* scale_step                     = Number<float>("graphics.ui_scale_step");
  auto* step_slider                    = Find<SliderSetting>(catalog, "graphics.ui_scale_step");
  Config::Get().graphics.ui_scale_step = .005f;
  const auto step_observation_saves    = save_calls;
  Check(scale_step && step_slider && scale_step->Observe().state.value == .005f
            && step_slider->state().Observe().state.reason == UnavailableReason::OutsideRange
            && Config::Get().graphics.ui_scale_step == .005f && save_calls == step_observation_saves,
        "an advanced loaded step remains authoritative without rounding, clamping or saving during observation");
  Check(scale_step->SetFromUser(.006f, scale_step->Observe()).outcome == Outcome::Rejected
            && scale_step->SetFromUser(.51f, scale_step->Observe()).outcome == Outcome::Rejected
            && Config::Get().graphics.ui_scale_step == .005f && save_calls == step_observation_saves,
        "new step edits obey the practical range without changing an advanced loaded preference");
  Check(scale_step->Reset(scale_step->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().graphics.ui_scale_step == .05f,
        "Reset restores the shared scale step from an advanced preference");
  for (const auto& page : catalog.RegisteredPages())
    for (auto* control : page.Controls<SliderSetting>())
      Check(control->state().label().find("Slider: ") != std::string::npos
                && (control->minimum() <= 0 || control->DisplayValue(control->minimum()) > 0),
            "every slider declares its range and a positive minimum never displays as zero");
  auto* system_glide = Number<float>("graphics.system_pan_glide");
  auto* galaxy_glide = Number<float>("graphics.galaxy_pan_glide");
  for (auto* glide : {system_glide, galaxy_glide}) {
    Check(glide && glide->metadata().timing == ApplyTiming::Live, "both pan glides are editable live");
    Check(glide->SetFromUser(1.0f, glide->Observe()).outcome == Outcome::Rejected,
          "neither glide editor permits non-decaying motion");
  }
  Check(system_glide->SetFromUser(0.0f, system_glide->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().graphics.system_pan_glide == 0.0f && Config::Get().graphics.galaxy_pan_glide == .8f,
        "System glide can stop immediately without changing Galaxy glide");
  Check(galaxy_glide->SetFromUser(.99f, galaxy_glide->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().graphics.system_pan_glide == 0.0f && Config::Get().graphics.galaxy_pan_glide == .99f
            && std::get<double>(saved.at("graphics.system_pan_glide")) == 0.0
            && std::get<double>(saved.at("graphics.galaxy_pan_glide")) == .99,
        "Galaxy can use the longest glide while each view saves its own setting");

  struct ScaleControl {
    const char* key;
    float       minimum, maximum, default_value;
    const char* default_label;
  };
  const ScaleControl scale_controls[]{
      {"graphics.ui_scale", 0, 2, 0, "0"},
      {"graphics.ui_scale_menu", 0, 2, 0, "0"},
      {"graphics.ui_scale_side_chat", 0, 2, 0, "Follow HUD"},
      {"graphics.ui_scale_ship", .05f, 20, 1, "1× (100%)"},
      {"graphics.ui_scale_ship_icon", .05f, 20, 1, "1× (100%)"},
      {"graphics.ui_scale_ship_label", 0, 20, 0, "Follow HUD"},
      {"graphics.ui_scale_step", .01f, .5f, .05f, "0.05× (5%)"},
      {"graphics.system_backdrop_scale", .1f, 4, 2, "2× (200%)"},
      {"graphics.loader_logo_scale", .1f, 3, 1, "1× (100%)"},
      {"graphics.interior_zoom_scale", 1, 4, 2, "2× (200%)"},
  };
  for (const auto& expected : scale_controls) {
    const auto* setting = Number<float>(expected.key);
    const auto* action  = Exact(expected.key);
    const auto  entry   = std::ranges::find_if(ConfigNumberControls(), [&](const ConfigNumberControl& control) {
      const auto* value = std::get_if<ValueSetting<float>*>(&control.value);
      return value && *value == setting;
    });
    Check(setting && action && entry != ConfigNumberControls().end() && entry->minimum == expected.minimum
              && entry->maximum == expected.maximum && setting->default_value() == expected.default_value
              && action->default_label && action->default_label() == expected.default_label,
          "scale editors expose practical bounds and multiplier defaults rather than float storage limits");
  }
  auto* side_chat_slider = Find<SliderSetting>(catalog, "graphics.ui_scale_side_chat");
  Check(side_chat_slider && side_chat_slider->minimum() == 0 && side_chat_slider->maximum() == 2
            && side_chat_slider->state().label().find("0 = Follow HUD") != std::string::npos,
        "the side chat slider advertises Follow HUD and uses the same bounds as its exact editor");
  auto*      canonical               = Number<float>("graphics.ui_scale");
  auto*      menu                    = Number<float>("graphics.ui_scale_menu");
  const auto scale_observation_saves = save_calls;
  Check(canonical && menu && !Find<SliderSetting>(catalog, "graphics.ui_scale")
            && !Find<SliderSetting>(catalog, "graphics.ui_scale_menu") && canonical->Observe().state.value == 3.25f
            && menu->Observe().state.value == 100.0f && save_calls == scale_observation_saves
            && !saved.contains("graphics.ui_scale") && !saved.contains("graphics.ui_scale_menu"),
        "loaded HUD and menu preferences stay known without saving or live sliders that move Settings during dragging");
  Check(menu->SetFromUser(100.5f, menu->Observe()).outcome == Outcome::Rejected
            && Config::Get().graphics.ui_scale_menu == 100.0f && save_calls == scale_observation_saves,
        "an out-of-range new menu edit cannot replace or save the loaded advanced preference");
#if defined(STFC_SETTINGS_TEXT_ENTRY_FIXTURE) || (defined(_WIN32) && defined(_M_X64)) || defined(__APPLE__)
  auto* menu_editor = Exact("graphics.ui_scale_menu");
  menu_editor->invoke(0);
  Check(editor && editor->value == "100" && !editor->validate("100").empty() && !editor->commit("100")
            && editor->help.find("Allowed range: 0 to 2.") != std::string::npos
            && editor->help.find("1.0 = 100%") != std::string::npos && Config::Get().graphics.ui_scale_menu == 100.0f
            && save_calls == scale_observation_saves,
        "the real menu editor rejects 100 even when that advanced value was loaded, without a save");
  CloseTextEntry();
  Check(Config::Get().graphics.ui_scale_menu == 100.0f && save_calls == scale_observation_saves,
        "canceling an advanced menu edit preserves the loaded preference");
#endif
  Check(menu->Reset(menu->Observe()).outcome == Outcome::AppliedVerified && Config::Get().graphics.ui_scale_menu == 0.0f
            && std::get<double>(saved.at("graphics.ui_scale_menu")) == 0.0 && Config::Get().graphics.ui_scale == 3.25f,
        "Reset recovers native menu size from an oversized preference without changing HUD scaling");
  Check(canonical->SetFromUser(1.175f, canonical->Observe()).outcome == Outcome::AppliedVerified
            && std::get<double>(saved.at("graphics.ui_scale")) == 1.175,
        "numeric writes use short TOML values that preserve the float on reload");
  Check(menu->SetFromUser(1.125f, menu->Observe()).outcome == Outcome::AppliedVerified
            && std::get<double>(saved.at("graphics.ui_scale_menu")) == 1.125
            && Config::Get().graphics.ui_scale == 1.175f,
        "a valid smaller menu edit saves without changing HUD scaling");
  auto*      ship             = Number<float>("graphics.ui_scale_ship");
  const auto ship_scale_saves = save_calls;
  Check(ship && ship->SetFromUser(.049f, ship->Observe()).outcome == Outcome::Rejected
            && ship->SetFromUser(20.01f, ship->Observe()).outcome == Outcome::Rejected && ship_rescales == 0
            && save_calls == ship_scale_saves,
        "out-of-range ship scale edits never rescale loaded models or save");
  Check(ship && ship->SetFromUser(1.5f, ship->Observe()).outcome == Outcome::AppliedVerified && ship_rescales == 1,
        "ship scale calls its loaded-model owner");
  auto* icon = Number<float>("graphics.ui_scale_ship_icon");
  Check(icon && icon->SetFromUser(2.0f, icon->Observe()).outcome == Outcome::AppliedVerified
            && std::get<double>(saved.at("graphics.ui_scale_ship_icon")) == 2.0 && ship_rescales == 1
            && Config::Get().graphics.ui_scale_ship == 1.5f,
        "ship icon edits persist independently of ship hull scale");
  Check(label_scale->SetFromUser(1.25f, label_scale->Observe()).outcome == Outcome::AppliedVerified
            && std::get<double>(saved.at("graphics.ui_scale_ship_label")) == 1.25
            && Config::Get().graphics.ui_scale_ship_icon == 2.0f && Config::Get().graphics.ui_scale_ship == 1.5f
            && Config::Get().graphics.ui_scale == 1.175f && Config::Get().graphics.ui_scale_menu == 1.125f,
        "ship label edits save their own multiplier and preserve the other scales");
  auto* label_slider = Find<SliderSetting>(catalog, "graphics.ui_scale_ship_label");
  Check(label_scale->Reset(label_scale->Observe()).outcome == Outcome::AppliedVerified
            && std::get<double>(saved.at("graphics.ui_scale_ship_label")) == 0.0
            && Exact("graphics.ui_scale_ship_label")->Read(0).value == "Follow HUD" && label_slider
            && label_slider->state().Observe().state.value == 0.0f
            && label_slider->state().metadata().zero_label == "Follow HUD",
        "reset saves Follow HUD and exposes its label on both settings controls");
  auto* backdrop = Number<float>("graphics.system_backdrop_scale");
  Check(backdrop && backdrop->metadata().timing == ApplyTiming::Restart
            && backdrop->metadata().description.find("scenery layer in System View") != std::string::npos
            && backdrop->SetFromUser(std::numeric_limits<float>::quiet_NaN(), backdrop->Observe()).outcome
                   == Outcome::Rejected
            && backdrop->SetFromUser(0, backdrop->Observe()).outcome == Outcome::Rejected
            && backdrop->SetFromUser(4.01f, backdrop->Observe()).outcome == Outcome::Rejected,
        "restart numeric requests validate finite values and the canonical allowed range");
  Check(backdrop && backdrop->SetFromUser(1.25f, backdrop->Observe()).outcome == Outcome::AppliedVerified
            && backdrop->restart_pending() && Config::Get().graphics.system_backdrop_scale == 2.0f
            && std::get<double>(saved.at("graphics.system_backdrop_scale")) == 1.25
            && !saved.contains("graphics.fr_scale"),
        "backdrop edits persist the new key and keep the running value until restart");
  Check(Number<int>("ui.extend_donation_max") && ExactRow("ui.extend_donation_max")
            && !Find<SliderSetting>(catalog, "ui.extend_donation_max"),
        "integer controls without an explicit slider range remain exact-entry only");
  auto* interval        = Number<int>("control.select_timer");
  auto* interval_slider = Find<SliderSetting>(catalog, "control.select_timer");
  Check(interval && interval_slider && interval_slider->minimum() == 100 && interval_slider->maximum() == 1500
            && interval_slider->Snap(526) == 550 && interval_slider->state().metadata().unit == "ms"
            && interval_slider->state().SetFromUser(550.5f, interval_slider->state().Observe()).outcome
                   == Outcome::Rejected
            && interval_slider->state().SetFromUser(550, interval_slider->state().Observe()).outcome
                   == Outcome::AppliedVerified
            && Config::Get().control.select_timer == 550 && std::get<int64_t>(saved.at("control.select_timer")) == 550,
        "the ship selection slider steps in milliseconds and saves a TOML integer");
  Check(interval->SetFromUser(321, interval->Observe()).outcome == Outcome::AppliedVerified
            && std::get<int64_t>(saved.at("control.select_timer")) == 321,
        "integer exact-entry models retain integer saves");
#if defined(STFC_SETTINGS_TEXT_ENTRY_FIXTURE) || (defined(_WIN32) && defined(_M_X64)) || defined(__APPLE__)
  auto* exact = Exact("control.select_timer");
  Check(exact && interval_slider->exact_editor == exact && exact->Read(0).actionable()
            && !ExactRow("control.select_timer"),
        "the slider owns the canonical integer editor without publishing a duplicate action row");
  SettingsSearch search;
  search.Build(catalog.RegisteredPages());
  const auto appearance_hits = search.Find("ui.event_tracker_labels");
  Check(std::ranges::count_if(appearance_hits, [](const auto* hit) { return hit->key == "ui.event_tracker_labels"; })
                == 1
            && appearance_hits.front()->label == "Tracker appearance"
            && appearance_hits.front()->page == "community_mod.claims",
        "tracker label preferences lead directly to the single appearance preview");
  for (const auto* term : {"ui.event_tracker_strip",
                           "ui.event_tracker_phd_filled",
                           "ui.event_tracker_rounded",
                           "Square",
                           "Band",
                           "ui.event_tracker_pips",
                           "Milestone pips",
                           "Equal",
                           "Proportional",
                           "Fraction",
                           "scaled pips",
                           "ui.event_tracker_daily_progress",
                           "ui.event_tracker_at_progress",
                           "Daily Goals",
                           "Alliance Tournament",
                           "Bar or Count",
                           "solo leaderboard",
                           "alliance leaderboard",
                           "XSLB",
                           "XALB",
                           "gap to the leader"}) {
    const auto matches = search.Find(term);
    Check(std::ranges::count_if(matches, [](const auto* hit) { return hit->key == "ui.event_tracker_labels"; }) == 1,
          "searching for a card option finds the single appearance row");
  }
  for (const auto* term :
       {"Events per HUD page", "Next button position", "ui.event_tracker_rows", "ui.event_tracker_next_position"}) {
    const auto matches = search.Find(term);
    Check(std::ranges::count_if(matches, [](const auto* hit) { return hit->key == "ui.event_tracker_labels"; }) == 1,
          "paging searches lead to Tracker appearance");
  }
  const auto cards_hits = search.Find("cards");
  Check(std::ranges::any_of(cards_hits, [](const auto* hit) { return hit->key == "ui.event_tracker_style"; }),
        "searching for Cards finds the tracker style control");
  const auto audio_hits = search.Find("audio.alert_victory");
  // Broader matches (including Armada victory) may follow the exact cue.
  Check(std::ranges::count_if(audio_hits, [](const auto* hit) { return hit->key == "audio.alert_victory"; }) == 1
            && audio_hits.front()->page == "community_mod.audio.alert_victory" && audio_hits.front()->item.empty()
            && std::ranges::any_of(
                catalog.RegisteredPages(),
                [](const auto& page) { return page.id == "community_mod.audio.alert_victory.defaults"; }),
        "audio search opens the full editor and keeps Defaults & Help");
  const auto notification_hits = search.Find("ui.notify_incoming_player_attack");
  Check(!notification_hits.empty()
            && notification_hits.front()->item == "community_mod.ui.notify_incoming_player_attack",
        "the incoming attack sound editor also exposes its independent desktop toggle to search");
  const auto hud_hits = search.Find("ui.hud_missions");
  Check(hud_hits.size() == 1 && hud_hits.front()->item == "community_mod.ui.hud_missions",
        "a HUD search result targets the single choice directly");
  const auto timer_matches = search.Find("control.select_timer");
  Check(std::ranges::any_of(
            timer_matches,
            [&](const auto* hit) { return hit->item == interval_slider->state().id() && hit->label == exact->label; }),
        "slider search uses its native row ID and the canonical label without the slider range markup");
  exact->invoke(0);
  Check(editor && editor->value == "321" && !editor->validate("12.5").empty() && !editor->validate("2147483648").empty()
            && editor->validate(" 1000 ").empty(),
        "integer editing validates whole tokens, overflow and allowed range without mutation");
  Check(Config::Get().control.select_timer == 321 && editor->commit("1000")
            && Config::Get().control.select_timer == 1000,
        "accepted integer edit mutates and persists its canonical model");
  exact->invoke(0);
  Check(editor->commit("0") && Config::Get().control.select_timer == 0
            && interval_slider->state().Observe().state.reason == UnavailableReason::OutsideRange,
        "the exact editor can turn repeated-press Locate off without clamping it to the slider range");
  auto slider_request = exact->make_text_entry();
  Check(slider_request && slider_request->value == "0" && slider_request->commit("2000")
            && std::get<int64_t>(saved.at("control.select_timer")) == 2000
            && interval_slider->state().Observe().state.reason == UnavailableReason::OutsideRange,
        "the slider editor accepts exact integer timings outside its own range");
  const auto slider_help = SettingMaintenanceFor(PageCatalog::Item{interval_slider});
  Check(slider_help && slider_help->label == exact->label && slider_help->prepare_reset().current(),
        "slider maintenance uses the canonical model even when the current value is outside the slider range");
  exact->invoke(0);
  Config::Get().control.select_timer = 1001;
  Check(!editor->commit("2000") && Config::Get().control.select_timer == 1001,
        "stale exact editor cannot replace changed live settings");
  exact->invoke(0);
  ++visit;
  Check(!editor->commit("2000"), "page departure revokes deferred numeric commits");
  auto* float_editor = Exact("graphics.ui_scale");
  float_editor->invoke(0);
  Check(editor && !editor->validate("nan").empty() && !editor->validate("inf").empty()
            && !editor->validate("1e-1000").empty() && !editor->validate("3.25").empty()
            && !editor->validate("100").empty() && editor->validate("0").empty() && editor->validate("2").empty()
            && editor->help.find("Allowed range: 0 to 2.") != std::string::npos
            && editor->help.find("3.402823") == std::string::npos,
        "float exact editing rejects unsafe new scale values and advertises a practical range");
  const auto exact_before = Config::Get().graphics.ui_scale;
  Check(editor->commit(editor->value) && Config::Get().graphics.ui_scale == exact_before,
        "accepting unchanged initial text preserves the exact float");
  // Exercise the production readout and exact editor independently. Presentation
  // may suppress residue, but submitting untouched text must preserve every bit.
  for (const auto& [value, display] : std::initializer_list<std::pair<float, const char*>>{
           {.52f, "0.52× (52%)"}, {std::nextafter(.26f, 0.0f), "0.26× (26%)"}, {0.0f, "0"}}) {
    const auto result = canonical->SetFromUser(value, canonical->Observe()).outcome;
    Check(result == Outcome::AppliedVerified || result == Outcome::Unchanged, "fixture precision value applied");
    const auto calls = save_calls;
    Check(float_editor->Read(0).value == display && save_calls == calls,
          "Edit-row readout explains scale percentages, hides float residue and keeps the native zero sentinel");
    float_editor->invoke(0);
    float              seed{};
    std::istringstream input(editor->value);
    input.imbue(std::locale::classic());
    input >> seed;
    Check(input && input.peek() == std::char_traits<char>::eof()
              && std::bit_cast<uint32_t>(seed) == std::bit_cast<uint32_t>(value),
          "modal seed is shortest round-trip text rather than an approximately rounded readout");
    Check(editor->commit(editor->value) && save_calls == calls + 1
              && std::bit_cast<uint32_t>(Config::Get().graphics.ui_scale) == std::bit_cast<uint32_t>(value)
              && std::get<double>(saved.at("graphics.ui_scale")) == config_number::ForToml(value)
              && std::bit_cast<uint32_t>(static_cast<float>(std::get<double>(saved.at("graphics.ui_scale"))))
                     == std::bit_cast<uint32_t>(value),
          "unchanged modal submission preserves float bits and the existing explicit-save/retry contract");
  }
  for (const float value : {.1234567f, 1e-8f}) {
    Check(canonical->SetFromUser(value, canonical->Observe()).outcome == Outcome::AppliedVerified,
          "valid exact scale edits retain meaningful custom precision and tiny positive values");
    const auto         display = float_editor->Read(0).value;
    float              displayed_value{};
    std::istringstream display_input(display.substr(0, display.find("× (")));
    display_input.imbue(std::locale::classic());
    display_input >> displayed_value;
    Check(display.find("× (") != std::string::npos && display.ends_with("%)") && display_input
              && display_input.peek() == std::char_traits<char>::eof()
              && std::bit_cast<uint32_t>(displayed_value) == std::bit_cast<uint32_t>(value),
          "multiplier readouts preserve meaningful precision without requiring rounded text as the editor seed");
    float_editor->invoke(0);
    float              seed{};
    std::istringstream input(editor->value);
    input.imbue(std::locale::classic());
    input >> seed;
    const auto calls = save_calls;
    Check(input && input.peek() == std::char_traits<char>::eof()
              && std::bit_cast<uint32_t>(seed) == std::bit_cast<uint32_t>(value) && editor->commit(editor->value)
              && save_calls == calls + 1
              && std::bit_cast<uint32_t>(Config::Get().graphics.ui_scale) == std::bit_cast<uint32_t>(value)
              && std::get<double>(saved.at("graphics.ui_scale")) == config_number::ForToml(value),
          "decorated readouts leave exact editor seeds and explicit-save float values unchanged");
  }
  Config::Get().graphics.ui_scale = std::numeric_limits<float>::max();
  const auto advanced_scale_saves = save_calls;
  Check(canonical->Observe().state.value == std::numeric_limits<float>::max() && !float_editor->Read(0).value.empty()
            && save_calls == advanced_scale_saves,
        "an advanced loaded scale remains visible and authoritative without implicit migration or save");
  float_editor->invoke(0);
  float              advanced_seed{};
  std::istringstream advanced_input(editor->value);
  advanced_input.imbue(std::locale::classic());
  advanced_input >> advanced_seed;
  Check(advanced_input && advanced_input.peek() == std::char_traits<char>::eof()
            && advanced_seed == std::numeric_limits<float>::max() && !editor->validate(editor->value).empty()
            && !editor->commit(editor->value) && Config::Get().graphics.ui_scale == std::numeric_limits<float>::max()
            && save_calls == advanced_scale_saves,
        "out-of-range initial text is retained exactly but Apply cannot resave it through the bounded editor");
  CloseTextEntry();
  Check(canonical->Reset(canonical->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().graphics.ui_scale == 0.0f,
        "Reset recovers native HUD size from an advanced loaded scale");
  const std::string reopen = "Reopen the affected screen after changing this setting.";
  Check(!Number<float>("graphics.ui_scale_viewer") && !Exact("graphics.ui_scale_viewer"),
        "map target cards are included in HUD scale without a separate viewer control");
  Check(interval->SetFromUser(std::numeric_limits<int>::max(), interval->Observe()).outcome == Outcome::AppliedVerified
            && exact->Read(0).value == "2147483647",
        "integer readouts retain every digit");
  editor.reset();
#endif

  auto* icons = Find<ChoiceSetting>(catalog, "ui.diplomacy_icons");
  Check(icons && !icons->multiple() && !icons->state().Observe().state.known(),
        "Diplomacy icons require the marker hooks");
  Enable("DiplomacyMarkers");
  Check(icons->labels() == std::vector<std::string>{"Game symbols", "Round badges", "Abaldron's Icons"}
            && icons->state().Observe().state.value == 2,
        "Diplomacy icons default to Abaldron's Icons");
  constexpr std::array icon_names{"native", "round", "abaldron"};
  for (int index : {0, 2, 1})
    Check(icons->state().SetFromUser(index, icons->state().Observe()).outcome == Outcome::AppliedVerified
              && icons->state().Observe().state.value == index
              && std::get<std::string>(saved.at("ui.diplomacy_icons")) == icon_names[index],
          "Each diplomacy style applies live and saves its canonical name");
  Check(icons->state().Reset(icons->state().Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().ui.diplomacy_icons == DiplomacyIcons::kAbaldron
            && std::get<std::string>(saved.at("ui.diplomacy_icons")) == "abaldron",
        "Use Default restores and saves Abaldron's Icons");

  mission_hud::available = true;
  for (const auto* key : {"ui.hud_q_trials", "ui.hud_field_training", "ui.hud_outposts", "ui.hud_missions"}) {
    auto* button = Find<ChoiceSetting>(catalog, key);
    Check(button && !button->multiple() && button->labels() == std::vector<std::string>{"Auto", "Always", "Never"},
          "each HUD button offers one choice in drawer order");
    constexpr std::array names{"auto", "always", "never"};
    for (int index : {1, 2, 0}) {
      Check(button->state().SetFromUser(index, button->state().Observe()).outcome == Outcome::AppliedVerified
                && button->state().Observe().state.value == index
                && std::get<std::string>(saved.at(key)) == names[index],
            "the HUD choice reads back and saves the corresponding visibility");
    }
  }
  mission_hud::available = false;
  auto* factions         = Find<ChoiceSetting>(catalog, "ui.daily_bulk_claim_factions");
  Config::Get().ui.daily_bulk_claim_factions.clear();
  Check(factions && factions->multiple() && *factions->state().Observe().state.value == 7,
        "blank/native faction context displays all selected");
  for (int mask = 0; mask < 8; ++mask) {
    const auto outcome = factions->state().SetFromUser(mask, factions->state().Observe()).outcome;
    Check((outcome == Outcome::AppliedVerified || outcome == Outcome::Unchanged)
              && *factions->state().Observe().state.value == mask,
          "each source faction combination applies and reads back exactly");
    toml::table input{{"ui", toml::table{{"daily_bulk_claim_factions",
                                          std::get<std::string>(saved.at("ui.daily_bulk_claim_factions"))}}}},
        parsed;
    auto        reopened = Config::Parse(input, parsed, false);
    const auto& values   = reopened->ui.daily_bulk_claim_factions;
    for (int i = 0; i < 3; ++i) {
      constexpr std::array names{"federation", "klingon", "romulan"};
      Check(bool(mask & (1 << i)) == (values.empty() || std::ranges::contains(values, names[i])),
            "each persisted faction mask survives the actual startup parser");
    }
  }
  Check(std::get<std::string>(saved.at("ui.daily_bulk_claim_factions")).empty(),
        "all factions uses source blank encoding");
  std::vector<std::string> parsed_factions;
  Check(!ParseFactionFilter("none, federation", parsed_factions) && parsed_factions == std::vector<std::string>{"none"},
        "contradictory none is invalid to strict editors and preserves a nonempty sentinel");
  Check(factions && factions->multiple()
            && factions->state().SetFromUser(0, factions->state().Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().ui.daily_bulk_claim_factions == std::vector<std::string>{"none"}
            && std::get<std::string>(saved.at("ui.daily_bulk_claim_factions")) == "none",
        "empty faction selection preserves explicit none semantics");
  auto* sound = Find<ChoiceSetting>(catalog, "audio.alert_victory");
  Check(sound && sound->state().Observe().state.value == int(NotificationSound::kCount),
        "custom audio remains represented");
  Check(sound->state().SetFromUser(int(NotificationSound::kInfo), sound->state().Observe()).outcome
                == Outcome::AppliedVerified
            && sound->state().SetFromUser(int(NotificationSound::kCount), sound->state().Observe()).outcome
                   == Outcome::AppliedVerified
            && Config::Get().audio.alert_victory.source == "missing-custom.wav",
        "choosing a builtin does not discard the retained custom source");

#if (defined(_WIN32) && defined(_M_X64)) || defined(__APPLE__)
  auto* routes = Exact("ui.instant_warp_auto_jump");
  Check(routes && !routes->Read(0).actionable(), "route editor requires the actual installed consumer");
  Enable("InstantWarp");
  const auto check_timer = [](auto raw, int expected) {
    toml::table effective;
    const auto  config =
        Config::Parse(toml::table{{"ui", toml::table{{"instant_warp_jump_after", raw}}}}, effective, false);
    Check(config->ui.instant_warp_jump_after == expected
              && effective["ui"]["instant_warp_jump_after"].value_exact<int64_t>() == expected,
          "only nonnegative TOML integer seconds can opt into resource spending");
  };
  check_timer(true, 0);
  check_timer(-1, 0);
  check_timer(1.0, 0);
  check_timer(int64_t{2147483648}, 0);
  check_timer(0, 0);
  check_timer(1, 1);
  check_timer(60, 60);
  auto* timer = Exact("ui.instant_warp_jump_after");
  Check(timer && Config::Get().ui.instant_warp_jump_after == 0, "time-based jump starts disabled");
  timer->invoke(0);
  Check(editor && !editor->commit("-1") && editor->commit("63") && Config::Get().ui.instant_warp_jump_after == 63,
        "travel timer accepts exact seconds and rejects negative values");
  timer->invoke(0);
  Check(editor->commit("0") && Config::Get().ui.instant_warp_jump_after == 0, "zero disables time-based jumps");
  routes->invoke(0);
  Check(editor && editor->help.starts_with(routes->metadata->description)
            && editor->help.find(reopen) != std::string::npos
            && editor->help.find("Reopen", editor->help.find(reopen) + reopen.size()) == std::string::npos
            && editor->help.ends_with("Configuration key: ui.instant_warp_auto_jump"),
        "text-editor help describes fleet-management rules before one reopen instruction and the configuration key");
  Check(editor && !editor->validate("*, Enterprise").empty()
            && editor->validate(" U.S.S. Enterprise-D, D'Vor ").empty(),
        "route editor normalizes names and rejects mixed wildcard intent");
  Check(editor->commit(" U.S.S. Enterprise-D, D'Vor ")
            && std::get<std::string>(saved.at("ui.instant_warp_auto_jump")) == "ENTERPRISE D, DVOR",
        "per-ship route edits save canonical names through the existing key");
  Check(ShipNameMatches(ShipNameWords("USS Enterprise-D"), Config::Get().ui.instant_warp_auto_jump.names[0]),
        "saved route editor words feed the existing matching implementation");
  routes->invoke(0);
  auto delayed_route = editor->commit;
  routes->reset();
  Check(!delayed_route("Relativity"), "reset invalidates an older route draft");
  routes->invoke(0);
  ++visit;
  Check(!editor->commit("*"), "departed route editor cannot publish");
  routes->invoke(0);
  Check(editor->commit("* ") && Config::Get().ui.instant_warp_auto_jump.all, "standalone wildcard remains supported");
  auto* warp = Exact("ui.instant_warp_auto_warp");
  auto* ask  = Exact("ui.instant_warp_always_ask");
  Check(warp && ask, "all three independently owned source filters are registered");
  for (auto* route : {routes, warp, ask})
    route->reset();
  auto* banners = Exact("ui.disabled_banner_types");
  Check(banners && banners->Read(0).actionable(), "existing toast owner exposes the banner editor");
  banners->invoke(0);
  Check(!editor->validate("Victory, MADE_UP_BANNER").empty() && editor->validate(" victory, Victory, defeat ").empty(),
        "banner editor rejects unknown labels and accepts source casing/duplicates");
  Check(editor->commit(" victory, Victory, defeat ")
            && std::get<std::string>(saved.at("ui.disabled_banner_types")) == "Victory, Defeat",
        "banner editor writes catalog-ordered distinct names");
  banners->invoke(0);
  Check(editor->commit("All"), "All expands existing known banner types");
  {
    toml::table input{{"ui", toml::table{{"disabled_banner_types", "All"}}}}, parsed;
    Check(Config::Parse(input, parsed, false)->ui.disabled_banner_types == Config::Get().ui.disabled_banner_types,
          "editor All and existing startup All have identical concrete consumer sets");
  }
  banners->invoke(0);
  Config::Get().ui.disabled_banner_types.clear();
  Check(!editor->commit("Defeat"), "newer external banner state invalidates a draft");
#if _WIN32 || __APPLE__
  auto* forwarding = Exact("ui.notify_banner_types");
  Check(forwarding && forwarding != banners, "desktop allowlist has its own canonical model");
  forwarding->invoke(0);
  Check(editor->commit("Victory") && Config::Get().ui.disabled_banner_types.empty(),
        "desktop forwarding preference never changes banner visibility");
  forwarding->reset();
#endif
  banners->reset();
  CloseTextEntry();
#endif
  Check(registered.contains("shortcuts.move_left") && registered.contains("shortcuts.show_lookup") && raw_queries == 0,
        "all shortcut keys register without sampling input or initializing recording");
  constexpr auto action    = Action::kMoveLeft;
  auto*          shortcuts = ShortcutEditorSetting(action);
  const auto     replace   = [](Action selected, ShortcutList list) {
    return Shortcut::Replace(selected, list, Shortcut::Read(selected).generation);
  };
  Check(shortcuts && replace(action, {"LCTRL-G", "F8"}), "shortcut model shares the live dispatcher's binding owner");
  auto first = shortcuts->Observe();
  Check(first.state.value == ShortcutList{"LCTRL-G", "F8"},
        "shortcut observation preserves alternative order and sides");
  for (const auto& entry : Shortcut::Catalog())
    ShortcutRow(entry.action);
#if defined(STFC_SETTINGS_TEXT_ENTRY_FIXTURE) || (defined(_WIN32) && defined(_M_X64)) || defined(__APPLE__)
  const std::string save_key      = "shortcuts.move_left";
  const auto        shortcut_hits = search.Find(save_key);
  Check(!shortcut_hits.empty() && shortcut_hits.front()->page == "community_mod.shortcuts.camera"
            && shortcut_hits.front()->item == shortcuts->id(),
        "search targets the shortcut editor row directly in its group");
  const auto first_match = [&](std::string_view query, std::string_view key) {
    const auto hits = search.Find(query);
    return !hits.empty() && hits.front()->key == key;
  };
  Check(first_match("lctrl-g", save_key) && first_match("Lctrl+G", save_key) && first_match("F8", save_key)
            && first_match("camera lctrl+g", save_key) && first_match("pgup", "shortcuts.ui_scaleup")
            && first_match("-", "shortcuts.zoom_max"),
        "search matches live alternatives, modifier separators and combinations with page names");
  const auto finds_left = [&](std::string_view query) {
    return std::ranges::any_of(search.Find(query), [&](const auto* hit) { return hit->key == save_key; });
  };
  Check(!finds_left("LCTRL-F8") && !finds_left("LCTRL+F8"), "joined keys must match one alternative");
  Check(finds_left("LCTRL F8") && finds_left("camera LCTRL F8") && first_match("LCTRL G", save_key),
        "spaced search terms can match different bindings and still prioritize an exact combination");
  Check(!finds_left("camera -") && !finds_left("camera .") && !finds_left("camera _")
            && first_match("camera\t-", "shortcuts.zoom_max") && first_match("zoom-max -", "shortcuts.zoom_max"),
        "standalone separator keys stay required while names can include separators");
  SetSettingsSearchQuery("SHIFT-F14");
  const auto before_binding_save = SettingsSearchRevision();
  Check(CurrentSettingsSearchMatches().empty() && raw_queries == 0,
        "searching for a new binding never samples raw keyboard input");
  const auto open_shortcut = [&] {
    auto& row = ShortcutRow(action);
    Check(!editor && row.Read(0).actionable(), "the available shortcut has one actionable row");
    row.invoke(0);
    Check(editor && editor->native_dialog && !editor->apply_on_enter && editor->shortcut && editor->commit
              && editor->cancel && editor->shortcut->bindings() == Shortcut::Read(action).alternatives,
          "the native shortcut dialog opens with the complete live list");
    return editor->shortcut;
  };
  const auto save_shortcut = [&] {
    const auto prior_saves = save_calls;
    Check(editor->shortcut->can_save() && editor->commit("") && save_calls == prior_saves + 1,
          "Save commits the draft and submits the shortcut key exactly once");
    editor.reset();
  };
  auto       dialog        = open_shortcut();
  const auto initial_saves = save_calls;
  Check(!dialog->can_save() && !dialog->can_undo() && dialog->can_add(),
        "a new draft accepts additions and starts without Save or Undo");
  dialog->Click(ShortcutCommand::Type);
  dialog->Click(ShortcutCommand::Submit, 0, "F8 | F9");
  Check(dialog->typing() && !dialog->warning().empty() && dialog->bindings() == *first.state.value,
        "manual entry rejects multiple chords and stays open for correction");
  dialog->Click(ShortcutCommand::Submit, 0, "F8");
  Check(dialog->typing() && !dialog->warning().empty() && dialog->bindings() == *first.state.value,
        "manual entry rejects an existing alternative without losing the draft");
  dialog->Click(ShortcutCommand::Submit, 0, "SHIFT-F14");
  const ShortcutList accepted{"LCTRL-G", "F8", "SHIFT-F14"};
  Check(!dialog->typing() && dialog->bindings() == accepted && Shortcut::Read(action).alternatives == *first.state.value
            && !saved.contains(save_key) && save_calls == initial_saves,
        "typing a valid shortcut changes only the draft");
  Check(CurrentSettingsSearchMatches().empty() && SettingsSearchRevision() == before_binding_save,
        "an uncommitted shortcut stays out of search results");
  save_shortcut();
  Check(SettingsSearchRevision() != before_binding_save && SettingsSearchQuery() == "SHIFT-F14"
            && CurrentSettingsSearchMatches().size() == 1 && CurrentSettingsSearchMatches().front().key == save_key,
        "Save updates the current search without changing the query");
  Check(Shortcut::Read(action).alternatives == accepted
            && std::get<std::string>(saved.at(save_key)) == "LCTRL-G | F8 | SHIFT-F14",
        "Save applies alternatives in order and persists their canonical spelling");

  const auto accepted_saves   = save_calls;
  const auto binding_revision = SettingsSearchRevision();
  Check(replace(Action::kMoveRight, {"F15"}), "prepare an overlapping shortcut");
  Check(SettingsSearchRevision() == binding_revision, "unrelated rebinding preserves current search rows");
  dialog = open_shortcut();
  dialog->Click(ShortcutCommand::Type);
  dialog->Click(ShortcutCommand::Submit, 0, "F15");
  Check(dialog->bindings().size() == accepted.size() + 1 && dialog->bindings().back() == "F15"
            && dialog->warning().find("Pan right") != std::string::npos && dialog->can_save(),
        "an overlapping shortcut names the other action and leaves Save available");
  const auto cancelled_save = editor->commit;
  CloseTextEntry();
  Check(!cancelled_save("") && Shortcut::Read(action).alternatives == accepted && save_calls == accepted_saves,
        "Cancel discards the draft and revokes its delayed Save");

  dialog = open_shortcut();
  dialog->Click(ShortcutCommand::Change, 0);
  Check(dialog->recording() && dialog->replacing(), "selecting a binding records a replacement");
  dialog->Click(ShortcutCommand::Clear);
  Check(dialog->bindings() == accepted, "Clear all cannot change the list during recording");
  dialog->Frame();
  raw_held[static_cast<int>(unity::KeyCode::F7)] = raw_down[static_cast<int>(unity::KeyCode::F7)] = true;
  dialog->Frame();
  raw_held = raw_down = {};
  const ShortcutList changed_first{"F7", "F8", "SHIFT-F14"};
  Check(!dialog->recording() && !dialog->replacing() && dialog->bindings() == changed_first
            && Shortcut::Read(action).alternatives == accepted && save_calls == accepted_saves,
        "recording a replacement for the first binding preserves the order and only changes the draft");
  dialog->Click(ShortcutCommand::Clear);
  dialog->Click(ShortcutCommand::Clear);
  Check(dialog->bindings().empty() && dialog->can_save() && Shortcut::Read(action).alternatives == accepted,
        "Clear all stages an empty list without unbinding the live shortcut");
  dialog->Click(ShortcutCommand::Undo);
  Check(dialog->bindings() == changed_first, "one Undo reverses Clear all and retains prior staged changes");
  dialog->Click(ShortcutCommand::Undo);
  Check(dialog->bindings() == accepted && !dialog->can_save() && !dialog->can_undo() && save_calls == accepted_saves,
        "Undo also restores the changed binding without writing");
  CloseTextEntry();

  dialog = open_shortcut();
  dialog->Click(ShortcutCommand::Remove, 0);
  Check(dialog->can_save(), "a removal stages a page-owned change");
  ++visit;
  Check(!editor->commit("") && Shortcut::Read(action).alternatives == accepted && save_calls == accepted_saves,
        "a departed page cannot commit its draft");
  CloseTextEntry();

  dialog = open_shortcut();
  dialog->Click(ShortcutCommand::Remove, 0);
  Check(replace(Action::kMoveRight, {"F12"}), "another action advances the global shortcut generation");
  Check(!editor->commit("") && Shortcut::Read(action).alternatives == accepted && save_calls == accepted_saves,
        "an unrelated global replacement invalidates the open shortcut draft");
  CloseTextEntry();

  for (auto mode : {ShortcutCommand::Add, ShortcutCommand::Type}) {
    dialog = open_shortcut();
    dialog->Click(mode);
    Check(replace(Action::kMoveRight, {mode == ShortcutCommand::Add ? "F13" : "F12"}), "reload bindings during input");
    dialog->Click(ShortcutCommand::Stop);
    Check(!dialog->recording() && !dialog->typing() && !dialog->can_save() && !dialog->warning().empty()
              && save_calls == accepted_saves,
          "a stale dialog can leave input mode without changing the new bindings");
    CloseTextEntry();
  }

  dialog = open_shortcut();
  dialog->Click(ShortcutCommand::Add);
  raw_held[static_cast<int>(unity::KeyCode::Mouse0)] = raw_down[static_cast<int>(unity::KeyCode::Mouse0)] = true;
  dialog->Frame();
  Check(dialog->recording() && dialog->bindings() == accepted, "recording ignores the opening mouse click");
  raw_held = raw_down = {};
  dialog->Frame();
  raw_held[static_cast<int>(unity::KeyCode::Return)] = raw_down[static_cast<int>(unity::KeyCode::Return)] = true;
  dialog->Frame();
  auto recorded = accepted;
  recorded.push_back("RETURN");
  Check(!dialog->recording() && dialog->bindings() == recorded && save_calls == accepted_saves,
        "Return records an alternative without committing the dialog");
  raw_held = raw_down                                = {};
  raw_held[static_cast<int>(unity::KeyCode::Mouse0)] = raw_down[static_cast<int>(unity::KeyCode::Mouse0)] = true;
  dialog->Frame();
  Check(dialog->bindings() == recorded, "a click after recording leaves the captured alternative intact");
  dialog->Click(ShortcutCommand::Add);
  dialog->Frame();
  Check(dialog->recording() && dialog->bindings() == recorded, "a new recording drains its own opening click");
  raw_held = raw_down = {};
  dialog->Frame();
  dialog->Click(ShortcutCommand::Stop);
  Check(!dialog->recording() && dialog->bindings() == recorded, "Stop cancels only the current recording");
  dialog->Click(ShortcutCommand::Add);
  dialog->Frame();
  raw_held[static_cast<int>(unity::KeyCode::LeftControl)] = true;
  raw_held[static_cast<int>(unity::KeyCode::LeftShift)]   = true;
  raw_held[static_cast<int>(unity::KeyCode::I)] = raw_down[static_cast<int>(unity::KeyCode::I)] = true;
  dialog->Frame();
  raw_held = raw_down = {};
  recorded.push_back("CTRL-SHIFT-I");
  Check(dialog->bindings() == recorded && Shortcut::Read(action).alternatives == accepted
            && save_calls == accepted_saves,
        "raw recording uses canonical generic modifiers without applying or saving the draft");
  const auto delayed_recording = editor->commit;
  ++visit;
  CloseTextEntry();
  Check(!delayed_recording("") && Shortcut::Read(action).alternatives == accepted && save_calls == accepted_saves,
        "page departure revokes a delayed Save after recording");

  const ShortcutList pair{"F8", "F9"};
  Check(replace(action, pair), "prepare shortcut removal");
  dialog = open_shortcut();
  dialog->Click(ShortcutCommand::Remove, 0);
  Check(dialog->bindings() == ShortcutList{"F9"} && dialog->can_undo() && Shortcut::Read(action).alternatives == pair,
        "removing one alternative affects only the draft");
  dialog->Click(ShortcutCommand::Undo);
  Check(dialog->bindings() == pair && !dialog->can_save() && !dialog->can_undo(),
        "Undo restores the original draft in order");
  dialog->Click(ShortcutCommand::UseDefault);
  Check(dialog->bindings() == *shortcuts->default_value() && Shortcut::Read(action).alternatives == pair,
        "Use default stages the registered action defaults");
  dialog->Click(ShortcutCommand::Undo);
  Check(dialog->bindings() == pair && save_calls == accepted_saves, "undoing defaults never submits a write");
  dialog->Click(ShortcutCommand::UseDefault);
  save_shortcut();
  Check(Shortcut::Read(action).alternatives == *shortcuts->default_value(), "Save applies the staged defaults");
  Check(CurrentSettingsSearchMatches().empty() && first_match("a", save_key),
        "restoring defaults removes outdated binding matches and promotes a single bound key above text matches");
  SetSettingsSearchQuery({});

  Check(replace(action, pair), "prepare a temporary shortcut list");
  Check(save_settings->SetFromUser(false, save_settings->Observe()).outcome == Outcome::AppliedVerified,
        "prepare temporary shortcut editing");
  save_status_override[save_key] = SaveState::SessionOnly; // The actual disk gate has separate integration coverage.
  dialog                         = open_shortcut();
  dialog->Click(ShortcutCommand::Clear);
  Check(dialog->bindings().empty() && Shortcut::Read(action).alternatives == pair,
        "clearing the list leaves the live bindings intact until Save");
  save_shortcut();
  const auto empty = Shortcut::Read(action);
  Check(empty.alternatives.empty(), "Save applies an empty list for this session");
  const auto temporary_saves = save_calls;
  dialog                     = open_shortcut();
  Check(!dialog->can_save() && !editor->commit("") && save_calls == temporary_saves
            && Shortcut::Read(action).generation == empty.generation,
        "unchanged temporary bindings cannot be resubmitted while saving is disabled");
  CloseTextEntry();
  Check(save_settings->SetFromUser(true, save_settings->Observe()).outcome == Outcome::AppliedVerified
            && save_status_override.at(save_key) == SaveState::SessionOnly,
        "enabling saving preserves the temporary receipt without replaying it");
  dialog = open_shortcut();
  Check(dialog->can_save() && dialog->bindings().empty(), "reopening offers explicit Save for temporary bindings");
  save_shortcut();
  Check(std::get<std::string>(saved.at(save_key)) == "NONE" && !save_status_override.contains(save_key)
            && Shortcut::Read(action).generation == empty.generation && Shortcut::Read(action).alternatives.empty(),
        "explicitly saving NONE persists the shortcut without replacing live bindings");

  {
    toml::table configured{{"shortcuts", toml::table{{"move_left", "LCTRL-G | F8 | LCTRL-G"}}}}, parsed;
    SetSettingsSearchQuery("LCTRL-G");
    Check(CurrentSettingsSearchMatches().empty(), "an unbound shortcut is absent from a key search");
    Shortcut::Set(Shortcut::Parse(configured, parsed, true, true));
    Check(CurrentSettingsSearchMatches().size() == 1 && CurrentSettingsSearchMatches().front().key == save_key,
          "a reload updates an existing key search once per action, even with duplicate alternatives");
    SetSettingsSearchQuery({});
    Check(first_match("f", "shortcuts.show_factions") && first_match("W", "shortcuts.move_up"),
          "the shortcut behind a common letter is visible in the first result page");
    ShortcutRow(Action::kActionView).invoke(0);
    Check(editor && editor->shortcut && editor->shortcut->warning().empty(),
          "View and mining preview share keys intentionally");
    CloseTextEntry();
    ShortcutRow(Action::kMoveUp).invoke(0);
    Check(editor && editor->shortcut && editor->shortcut->bindings() == ShortcutList{"W", "UP"}
              && !editor->shortcut->can_restore(),
          "Pan up opens with its two built-in alternatives and Use default disabled");
    dialog = editor->shortcut;
    dialog->Click(ShortcutCommand::Add);
    dialog->Frame();
    raw_held[static_cast<int>(unity::KeyCode::Mouse0)] = true;
    raw_held[static_cast<int>(unity::KeyCode::F)] = raw_down[static_cast<int>(unity::KeyCode::F)] = true;
    dialog->Frame();
    Check(dialog->recording(), "recording does not change a dialog button while it is pressed");
    raw_held = raw_down = {};
    dialog->Frame();
    raw_held[static_cast<int>(unity::KeyCode::F)] = raw_down[static_cast<int>(unity::KeyCode::F)] = true;
    dialog->Frame();
    raw_held = raw_down = {};
    Check(dialog->bindings() == ShortcutList{"W", "UP", "F"} && dialog->can_save() && dialog->can_restore()
              && dialog->warning() == "F is also used by Open factions.",
          "the Pan up dialog names the action sharing F without blocking Save");
    dialog->Click(ShortcutCommand::Undo);
    Check(dialog->warning().empty() && !dialog->can_save() && !dialog->can_restore(),
          "Undo removes the overlap and disables Use default again");
    CloseTextEntry();
    const auto         duplicate_saves = save_calls;
    const auto         original        = Shortcut::Read(action);
    const ShortcutList mixed{"LCTRL-G", "F8", "LCTRL-G", "F9"};
    dialog = open_shortcut();
    dialog->Click(ShortcutCommand::Type);
    dialog->Click(ShortcutCommand::Submit, 0, "F9");
    Check(!dialog->typing() && dialog->bindings() == mixed && !dialog->can_save() && !dialog->warning().empty(),
          "adding a key alongside existing TOML duplicates stages the draft with a warning and disables Save");
    dialog->Click(ShortcutCommand::Remove, 2);
    Check(dialog->bindings() == ShortcutList{"LCTRL-G", "F8", "F9"} && dialog->can_save(),
          "removing the duplicate enables Save for the mixed edit");
    dialog->Click(ShortcutCommand::Undo);
    Check(dialog->bindings() == mixed && !dialog->can_save() && !dialog->warning().empty(),
          "Undo restores the duplicate and its Save restriction");
    CloseTextEntry();
    Check(save_calls == duplicate_saves && Shortcut::Read(action).generation == original.generation
              && Shortcut::Read(action).alternatives == original.alternatives,
          "cancelling a mixed duplicate edit leaves live bindings and persistence untouched");

    dialog = open_shortcut();
    dialog->Click(ShortcutCommand::Remove, 1);
    Check(dialog->bindings() == ShortcutList{"LCTRL-G", "LCTRL-G"}, "deletion retains existing TOML duplicates");
    dialog->Click(ShortcutCommand::Undo);
    Check(dialog->bindings() == ShortcutList{"LCTRL-G", "F8", "LCTRL-G"},
          "draft Undo preserves duplicate alternatives and their original order");
    dialog->Click(ShortcutCommand::Remove, 1);
    save_shortcut();
    Check(Shortcut::Read(action).alternatives == ShortcutList{"LCTRL-G", "LCTRL-G"}
              && std::get<std::string>(saved.at(save_key)) == "LCTRL-G | LCTRL-G",
          "Save retains the exact ordered subset of duplicate alternatives");

    configured = toml::table{{"shortcuts", toml::table{{"move_left", "CTRL-CTRL-G | F8"}}}};
    parsed     = {};
    Shortcut::Set(Shortcut::Parse(configured, parsed, true, true));
    dialog = open_shortcut();
    dialog->Click(ShortcutCommand::Remove, 1);
    Check(!dialog->can_save() && !dialog->warning().empty() && dialog->can_undo(),
          "an old malformed key blocks Save without dropping the draft");
    dialog->Click(ShortcutCommand::Undo);
    dialog->Click(ShortcutCommand::Remove, 0);
    Check(dialog->bindings() == ShortcutList{"F8"} && dialog->can_save(),
          "removing the unsupported key fixes the draft");
    CloseTextEntry();

    ShortcutList distinct;
    for (const auto* modifier : {"CTRL-", "ALT-", "SHIFT-", "CMD-", "WIN-"})
      for (int number = 1; number <= 12; ++number)
        distinct.push_back(std::string(modifier) + "F" + std::to_string(number));
    Check(replace(action, distinct), "prepare a long list of different shortcuts");
    dialog = open_shortcut();
    Check(!dialog->can_add(), "an oversized list cannot grow");
    dialog->Click(ShortcutCommand::Change, 0);
    dialog->Click(ShortcutCommand::Type);
    Check(dialog->typing() && dialog->replacing(), "an oversized list can switch from recording to typing a replacement");
    dialog->Click(ShortcutCommand::Submit, 0, distinct[1]);
    Check(dialog->typing() && dialog->bindings() == distinct && !dialog->can_undo(),
          "a duplicate replacement stays in typed entry without changing the draft");
    dialog->Click(ShortcutCommand::Submit, 0, "CTRL-F13");
    distinct.front() = "CTRL-F13";
    Check(dialog->bindings() == distinct && !dialog->can_add(), "a typed replacement respects the opening size and order");
    save_shortcut();
    Check(Shortcut::Read(action).alternatives == distinct, "Save keeps the rest of the oversized list");

    std::string oversized = "F8";
    for (size_t count = 1; count < ShortcutBindingDisplayLimit + 2; ++count)
      oversized += " | F8";
    configured = toml::table{{"shortcuts", toml::table{{"move_left", oversized}}}};
    parsed     = {};
    Shortcut::Set(Shortcut::Parse(configured, parsed, true, true));
    dialog = open_shortcut();
    Check(dialog->bindings().size() == ShortcutBindingDisplayLimit + 2 && !dialog->can_add()
              && ShortcutRow(action).Count() == 1,
          "an oversized list opens intact from one native row without allowing growth");
    dialog->Click(ShortcutCommand::Remove, 0);
    Check(dialog->bindings().size() == ShortcutBindingDisplayLimit + 1, "an oversized draft permits deletion");
    dialog->Click(ShortcutCommand::Undo);
    Check(dialog->bindings() == Shortcut::Read(action).alternatives && !dialog->can_save(),
          "draft Undo restores the original oversized list");
    dialog->Click(ShortcutCommand::Remove, 0);
    save_shortcut();
    Check(Shortcut::Read(action).alternatives.size() == ShortcutBindingDisplayLimit + 1,
          "saving a shortened oversized list preserves every remaining binding");
    dialog = open_shortcut();
    Check(!dialog->can_add() && !dialog->can_undo() && !dialog->can_save(),
          "a reopened oversized list retains its size restriction and starts with a clean draft");
    CloseTextEntry();
  }
#endif
  Config::Get().control.hotkeys_extended = false;
  Check(!ShortcutEditorSetting(Action::kShowAlliance)->Observe().state.known(),
        "extended action availability follows the active tier");
  Config::Get().control.hotkeys_extended = true;
  Check(!ShortcutEditorSetting(Action::kNavigationOrbitDrag)->Observe().state.known(),
        "system rotation shortcuts require their own installed owner");
  auto* orbit = Find<BooleanSetting>(catalog, "graphics.system_camera_orbit");
  Check(orbit && registered.contains("graphics.system_camera_orbit") && !orbit->Observe().state.known(),
        "system rotation setting is registered but unavailable without its own hooks");
  Enable("NavigationOrbit");
  Check(orbit->Observe().state.known() && orbit->Observe().state.value == true,
        "qualified system rotation owner exposes an enabled default preference");
  Check(ShortcutEditorSetting(Action::kNavigationOrbitDrag)->Observe().state.known()
            && ShortcutEditorSetting(Action::kNavigationOrbitReset)->Observe().state.known(),
        "default-enabled system rotation exposes both shortcut editors");
  Check(orbit->SetFromUser(false, orbit->Observe()).outcome == Outcome::AppliedVerified
            && !Config::Get().graphics.system_camera_orbit && !std::get<bool>(saved.at("graphics.system_camera_orbit")),
        "system rotation can be explicitly disabled and persisted despite its enabled default");
  Check(!ShortcutEditorSetting(Action::kNavigationOrbitDrag)->Observe().state.known(),
        "system rotation shortcuts remain inactive while the feature is off");
  Check(orbit->SetFromUser(true, orbit->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().graphics.system_camera_orbit && std::get<bool>(saved.at("graphics.system_camera_orbit")),
        "system rotation preference applies live and persists its own graphics key");
  Check(ShortcutEditorSetting(Action::kNavigationOrbitDrag)->Observe().state.known()
            && ShortcutEditorSetting(Action::kNavigationOrbitReset)->Observe().state.known(),
        "enabled system rotation exposes both shortcut editors");
  features.back().frame_ready = false;
  Check(!orbit->Observe().state.known()
            && !ShortcutEditorSetting(Action::kNavigationOrbitDrag)->Observe().state.known(),
        "unavailable system rotation frame delivery disables setting and shortcuts");
  features.back().frame_ready = true;
  orbit_available             = false;
  Check(!orbit->Observe().state.known() && !ShortcutEditorSetting(Action::kNavigationOrbitDrag)->Observe().state.known()
            && !ShortcutEditorSetting(Action::kNavigationOrbitReset)->Observe().state.known(),
        "runtime orbit failure disables setting and shortcuts despite a successful startup record");
  orbit_available                       = true;
  Config::Get().control.hotkeys_enabled = false;
  Check(!ShortcutEditorSetting(Action::kNavigationOrbitDrag)->Observe().state.known(),
        "system rotation shortcut availability follows mod shortcut enablement");
  Config::Get().control.hotkeys_enabled = true;
  Check(orbit->SetFromUser(false, orbit->Observe()).outcome == Outcome::AppliedVerified
            && !Config::Get().graphics.system_camera_orbit,
        "system rotation can be disabled live independently of hook installation");
  Config::Get().control.use_scopely_hotkeys = true;
  Check(!shortcuts->Observe().state.known(), "native shortcut mode disables mod shortcut editing");
  Config::Get().control.use_scopely_hotkeys = false;
  auto published_pages                      = catalog.Build();
  AppendMaintenanceNotices(published_pages);
  for (const auto& page : published_pages) {
    size_t rows = page.ControlRows();
    for (auto* action : page.Controls<ActionSetting>())
      rows += action->Count() ? action->Count() - 1 : 0;
    Check(rows <= PageCatalog::NativeChildLimit,
          "final published pages including oversized shortcuts and shared notices fit the native child budget");
  }
  if constexpr (mod_updates::kChannelSelectionEnabled) {
    update_channels_available = true;
#if !__APPLE__
    Config::Get().ui.mod_update_channel = "release";
    Check(update_channel->SetFromUser(true, update_channel->Observe()).outcome == Outcome::AppliedVerified
              && Config::Get().ui.mod_update_channel == "pre"
              && std::get<std::string>(saved.at("ui.mod_update_channel")) == "pre" && update_channel_refreshes == 1,
          "the preview toggle saves the existing Pre subscription");
    Check(update_channel->Reset(update_channel->Observe()).outcome == Outcome::AppliedVerified
              && Config::Get().ui.mod_update_channel == "release"
              && std::get<std::string>(saved.at("ui.mod_update_channel")) == "release" && update_channel_refreshes == 2,
          "reset returns to stable subscriptions and refreshes discovery");
#else
    Check(update_channel->SetFromUser(true, update_channel->Observe()).outcome == Outcome::AppliedVerified
              && mod_updates::SelectedChannel() == mod_updates::Channel::Pre && update_channel_refreshes == 1,
          "the Mac toggle changes the launcher subscription");
    Check(update_channel->Reset(update_channel->Observe()).outcome == Outcome::AppliedVerified
              && mod_updates::SelectedChannel() == mod_updates::Channel::Release && update_channel_refreshes == 2
              && !saved.contains("ui.mod_update_channel"),
          "reset restores the shared stable subscription without changing TOML");
#endif
  }
  {
    auto*      ship   = Number<float>("graphics.ui_scale_ship");
    const auto before = ship->Observe();
    Check(ship->SetFromUser(4.f, before).outcome == Outcome::AppliedVerified,
          "ship exact editor admits existing shortcut-supported scales above the convenience slider");
    Check(ship->SetFromUser(*before.state.value, ship->Observe()).outcome == Outcome::AppliedVerified,
          "ship scale fixture restores its original value");

    const auto initial     = Config::Startup().graphics.loader_logo_scale;
    const auto captured    = restart_number->Observe();
    const auto reload_logo = [&](float value) {
      {
        std::ofstream file(directory.Root() / config_name);
        file << "[graphics]\nloader_logo_scale=" << value << "\n";
      }
      Check(Config::Reload(), "accept synthetic manual restart-setting edit");
    };
    reload_logo(1.5f);
    Check(restart_number->Observe().state.value == 1.5f
              && restart_number->SetFromUser(2.f, captured).outcome == Outcome::Conflict
              && restart_number->restart_pending(),
          "accepted TOML value replaces cached restart intent and rejects a stale editor");
    Check(Config::Startup().graphics.loader_logo_scale == initial, "startup-active settings remain immutable");
    reload_logo(initial);
    const auto at_initial = restart_number->Observe();
    reload_logo(1.25f);
    reload_logo(initial); // No intervening observation may erase this accepted change's identity.
    Check(restart_number->SetFromUser(1.75f, at_initial).outcome == Outcome::Conflict
              && !restart_number->restart_pending(),
          "A-to-B-to-A reload rejects stale restart drafts");
    Check(restart_number->SetFromUser(2.f, restart_number->Observe()).outcome == Outcome::AppliedVerified,
          "prepare unsaved restart intent");
    reload_snapshot = {{"graphics", "loader_logo_scale", 2.0}};
    reload_logo(initial);
    Check(restart_number->Observe().state.value == 2.f && restart_number->restart_pending(),
          "an unrelated accepted reload preserves the persistence owner's protected restart intent");
    reload_snapshot.clear();
    reload_logo(initial);
    Check(restart_number->Observe().state.value == initial && !restart_number->restart_pending(),
          "an authoritative external return to startup retires the future restart request");
  }
  {
    const auto page    = std::ranges::find(catalog.RegisteredPages(), "community_mod.sync", &PageCatalog::Page::id);
    auto*      account = Find<BooleanSetting>(catalog, "local_export.account");
    auto*      battles = Find<BooleanSetting>(catalog, "local_export.battlelogs");
    auto*      chests  = Find<BooleanSetting>(catalog, "local_export.chests");
    auto*      limit   = Exact("local_export.battle_limit");
    auto*      folder  = Exact("local_export.folder");
    Check(page != catalog.RegisteredPages().end() && page->parent == "community_mod.settings" && page->label == "Sync"
              && account && battles && chests && limit && folder,
          "Sync is a root category with all five local settings");
    Check(!folder->Read(0).actionable() && !account->Observe().state.known(), "Sync requires installed hooks");
    Enable("Sync");
    features.back().frame_ready = false;
    Check(!battles->Observe().state.known() && !limit->Read(0).actionable(), "Sync also needs frame delivery");
    features.back().frame_ready = true;
    frame_delivery = admit_image_poll = true;
    const auto reload                 = [](std::string_view contents) {
      std::ofstream(directory.Root() / config_name) << contents;
      Check(Config::Reload(), "load local export fixture");
    };
    reload("[sync]\nresolver_cache_ttl = 413\n[local_export]\n");
    {
      const auto vars    = toml::parse(ReadConfigText(directory.Root() / vars_name));
      const auto targets = vars["sync"]["targets"].as_table();
      Check(targets && targets->size() == 2
                && (*targets)["stfcdata"]["url"] == "https://sync.stfcdata.de"
                && (*targets)["nextspocksclub"]["url"] == "https://next.spocks.club/sync/ingress/",
            "generated Sync examples match the two supported destinations");
    }
    preview_available  = true;
    File::relative_config = true;
    for (auto* row : page->Controls<ActionSetting>())
      if (row->id() == "community_mod.sync.info")
        row->invoke(0);
    File::relative_config = false;
    Check(editor && File::FromUtf8(editor->value) == std::filesystem::current_path() / "exports",
          "Details resolves the ordinary Windows path");
    CloseTextEntry();
    ActionSetting* web = nullptr;
    for (auto* row : page->Controls<ActionSetting>())
      if (row->id() == "community_mod.sync.web")
        web = row;
    sync_settings::TestLogin();
    Check(web && web->Read(0).actionable(), "Sync Config uses the native preview");
    web->invoke(0);
    Check(editor && editor->sync && editor->Preview() && editor->native_dialog && !editor->apply_on_enter,
          "web editor captures dialog clicks");
    using SyncEditor = sync_settings::Editor;
    using Step       = SyncEditor::Result;
    using Screen     = SyncEditor::Page;
    const auto paste = []() { return std::string("synthetic-value"); };
    auto&      draft = *editor->sync;
    {
      sync_settings::Draft custom;
      auto*                route = custom.Add("https://journals.example.long-domain.test/sync");
      Check(route != nullptr, "long custom URL");
      route->target.resources = route->target.battlelogs = true;
      SyncEditor confirm(custom);
      confirm.page = Screen::ConfirmAdd;
      auto shown   = confirm.Preview();
      std::erase(shown, '\n');
      Check(shown.contains("journals.example.long-domain.test") && confirm.Guidance().contains("2 categories")
                && confirm.Guidance().contains("Journals")
                && confirm.Guidance().contains("Resources (incl. alliance bank)"),
            "a wrapped host keeps both selections and the bank disclosure");
      for (auto& field : SyncOptions)
        route->target.*field.option = true;
      Check(confirm.Guidance().contains("23 categories") && confirm.Guidance().contains("alliance bank")
                && confirm.Guidance().contains("Back"),
            "a long selection retains the bank warning and a way to review the full list");
    }
    {
      sync_settings::Draft preview;
      SyncEditor           setup(preview);
      setup.Footer(true);
      Check(setup.Control(0).label == "STFC Data" && setup.Control(1).label == "Next Spock's Club"
                && setup.Control(2).label == "Paste URL" && setup.Control(3).label.empty(),
            "the picker offers only the two supported presets and custom URLs");
      setup.Click(0, paste);
      Check(setup.Preview().contains("4 default categories") && setup.Preview().contains("Ships")
                && !setup.Preview().contains("Resources"),
            "STFC Data default preview");
      setup.Click(1, paste);
      Check(preview.rows.empty() && setup.Preview().contains("12 default categories")
                && setup.Preview().contains("Resources (incl. alliance bank)")
                && setup.Preview().contains("Ships") && !setup.Preview().contains("Journals"),
            "switching presets only changes the preview");
      setup.Footer(true);
      Check(!setup.On() && !setup.HasToken() && !setup.Control(SyncEditor::defaults).active && setup.Warning().empty()
                && setup.Preview().contains("Defaults"),
            "start paused with guide defaults");
      setup.Click(SyncEditor::groups_begin + 1, paste);
      setup.Click(SyncEditor::choices, paste);
      Check(setup.Preview().contains("Journals!") && setup.Guidance().contains("guide") && setup.Primary().active,
            "a guide-off selection warns without blocking");
      setup.Click(SyncEditor::groups_begin + 3, paste);
      setup.Click(SyncEditor::choices, paste);
      Check(setup.Preview().contains("Diagnostics?") && setup.Guidance().contains("unverified")
                && setup.Data().diagnostics && setup.Data().battlelogs,
            "unlisted choices are distinct from guide-off");
      setup.Footer(true);
      Check(setup.page == Screen::ConfirmAdd && setup.Guidance().contains("guide")
                && setup.Guidance().contains("unverified") && setup.Primary().active,
            "confirmation retains both warnings and allows an override");
      setup.Footer(false);
      setup.Click(SyncEditor::connection, paste);
      setup.Click(SyncEditor::defaults, paste);
      Check(setup.Warning().empty() && !setup.On() && !setup.HasToken() && !setup.Data().battlelogs
                && !setup.Data().diagnostics && sync_settings::SelectedCount(setup.Data()) == 12,
            "Use defaults restores only categories, including clearing diagnostics");
      setup.Footer(false);
      setup.Click(0, paste);
      setup.Footer(true);
      setup.Click(SyncEditor::groups_begin + 1, paste);
      setup.Click(SyncEditor::choices, paste);
      Check(setup.Data().battlelogs && setup.Warning().empty() && sync_settings::SelectedCount(setup.Data()) == 5,
            "journals are documented but opt-in on STFC Data");
      setup.Footer(false);
      setup.Click(sync_settings::services.size(), [] { return std::string("https://next.spocks.club/another/path"); });
      setup.Footer(true);
      Check(!setup.Guide() && setup.Control(SyncEditor::defaults).label.empty() && !setup.On()
                && sync_settings::SelectedCount(setup.Data()) == 0 && setup.Guidance().contains("service"),
            "custom paths get neither preset categories nor a made-up guide");
      setup.Footer(false);
      setup.Footer(false);
      Check(!preview.Changed() && preview.rows.empty(), "all preset previews cancel cleanly");
    }
    {
      // Use the same polling path as the native dialog, including two reads
      // of one press and the last sample before leaving a tab.
      sync_settings::Draft                   checks;
      SyncEditor                             panel(checks);
      bool                                   changed = false;
      size_t                                 reads   = 0;
      std::array<bool, SyncEditor::controls> values{};
      auto                                   sample = [&](size_t n) -> std::optional<bool> {
        ++reads;
        Check(SyncEditor::IsCheckbox(n), "only checkboxes can be read");
        return values.at(n);
      };
      Check(panel.ReadChecks(sample, changed) && !changed && !reads, "hidden checks stay idle");
      Check(panel.Control(SyncEditor::connection).label.empty() && panel.SectionCount().empty(),
            "the destination list has no section navigation");
      panel.Footer(true);
      panel.Click(1, paste);
      panel.Footer(true);
      Check(panel.Control(SyncEditor::connection).selected && panel.SectionCount().empty(),
            "Connection opens without a category count");
      const auto preset = checks.rows;
      for (size_t group = 0; group < sync_settings::groups.size(); ++group) {
        const auto tab = SyncEditor::groups_begin + group;
        panel.Click(tab, paste);
        Check(panel.Section() == sync_settings::groups[group] && panel.Section() == panel.Control(tab).label,
              "the heading follows the selected tab");
        for (size_t i = SyncEditor::connection; i < SyncEditor::choices; ++i)
          Check(panel.Control(i).selected == (i == tab), "exactly one tab is underlined");
      }
      panel.Click(SyncEditor::connection, paste);
      Check(checks.rows == preset && panel.Control(SyncEditor::connection).selected && panel.Section().empty(),
            "browsing tabs leaves categories and upload consent alone");
      Check(panel.Control(SyncEditor::power).label == "Enable uploads" && !panel.Control(SyncEditor::power).active,
            "the upload checkbox is disabled without a token");
      values[SyncEditor::power] = true;
      Check(!panel.ReadChecks(sample, changed) && !panel.On() && reads == 1, "ignore a disabled upload change");
      panel.Click(SyncEditor::token, paste);
      Check(panel.ReadChecks(sample, changed) && changed && panel.On(), "read enabled uploads");
      Check(panel.ReadChecks(sample, changed) && !changed && panel.On(), "repeated reads leave uploads on");
      panel.Click(SyncEditor::groups_begin + 1, paste);
      Check(panel.Section() == "Activity" && panel.SectionCount() == "1 of 7 selected",
            "Activity only counts its own preset categories");
      values[SyncEditor::choices + 1] = true; // Missions
      values[SyncEditor::choices + 4] = true; // Jobs
      Check(panel.ReadChecks(sample, changed) && changed && panel.SectionCount() == "2 of 7 selected"
                && panel.Preview().contains("13 categories selected"),
            "a checkbox updates the section count and the destination total");
      for (size_t group = 0; group < sync_settings::groups.size(); ++group) {
        panel.Click(SyncEditor::groups_begin + group, paste);
        const size_t count = sync_settings::boundaries[group + 1] - sync_settings::boundaries[group];
        reads              = 0;
        values.fill(true);
        Check(panel.ReadChecks(sample, changed) && reads == count, "read only slots visible in this group");
        Check(panel.ReadChecks(sample, changed) && !changed, "steady checks do not request a repaint");
      }
      Check(sync_settings::SelectedCount(panel.Data()) == 23 && panel.Preview().contains("Diagnostics?"),
            "shared checkbox slots cover all categories and preserve advisory markers");
      for (size_t group = 0; group < sync_settings::groups.size(); ++group) {
        panel.Click(SyncEditor::groups_begin + group, paste);
        values.fill(false);
        Check(panel.ReadChecks(sample, changed) && changed, "clear a checked group");
      }
      panel.Click(SyncEditor::connection, paste);
      Check(!sync_settings::SelectedCount(panel.Data()) && !panel.On() && !panel.Control(SyncEditor::power).active,
            "unchecking the last category pauses the destination");
      panel.Click(SyncEditor::defaults, paste);
      Check(panel.Control(SyncEditor::power).active && !panel.On() && panel.Data().officers,
            "restoring defaults re-enables the control without checking it");
      Check(!panel.ReadChecks([](size_t) { return std::optional<bool>{}; }, changed) && !panel.On(),
            "a missing native toggle cannot be interpreted as a player choice");
      panel.Footer(true);
      reads = 0;
      Check(panel.page == Screen::ConfirmAdd && panel.ReadChecks(sample, changed) && !reads && !changed
                && panel.Control(SyncEditor::connection).label.empty() && panel.SectionCount().empty(),
            "confirmation ignores hidden toggles");
      panel.Footer(false);
      panel.Footer(false);
      Check(!checks.Changed() && checks.rows.empty(), "cancel discards all checkbox changes");
    }
    SyncEditor model(draft);
    Check(model.page == Screen::List && model.Primary().label == "ADD DESTINATION", "empty list still requires Add");
    model.Footer(true);
    model.Click(0, paste);
    Check(draft.rows.empty() && model.page == Screen::Services, "choosing a preset does not add it");
    model.Footer(true);
    Check(draft.rows.size() == 1 && !draft.rows[0].enabled && model.page == Screen::Add, "new service starts paused");
    model.Click(SyncEditor::token, paste);
    model.Click(SyncEditor::groups_begin, paste);
    model.Click(SyncEditor::choices, paste);
    model.Click(SyncEditor::connection, paste);
    model.Click(SyncEditor::power, paste);
    Check(draft.rows.front().enabled && draft.rows.front().target.profile
              && model.Preview().find("synthetic-value") == std::string::npos,
          "token hidden and categories editable");
    Check(!editor->commit("") && model.Footer(true) == Step::Stay && model.page == Screen::ConfirmAdd
              && !editor->commit(""),
          "Add needs its own confirmation");
    model.Footer(false);
    Check(model.page == Screen::Add && !draft.reviewed, "back from confirmation retains only the draft");
    model.Footer(true);
    Check(model.Footer(true) == Step::Commit && editor->commit(""), "explicitly confirm one add");
    sync_settings::TestSwitchDuringSave(draft);
    sync_settings::Draft saved_draft;
    saved_draft.rows = saved_draft.original = draft.rows;
    CloseTextEntry();
    SyncEditor existing(saved_draft);
    {
      auto routes = saved_draft;
      routes.rows.push_back(routes.rows.front());
      routes.rows.back().id           = 42;
      routes.rows.back().target.token = "another-fixture-token";
      routes.original                 = routes.rows;
      SyncEditor same_service(routes);
      Check(same_service.Control(1).label.starts_with("#42 "), "same service uses stable route numbers");
      routes.files.emplace_back();
      same_service.Click(2, paste);
      same_service.Click(SyncEditor::remove, paste);
      Check(same_service.page == Screen::Remove && same_service.Preview().starts_with("#42 ")
                && !same_service.Preview().contains("another-fixture-token"),
            "shared destinations cannot renumber an account removal confirmation");
    }
    Check(existing.Primary().label == "EDIT" && existing.Control(SyncEditor::remove).label == "Remove…",
          "edit and remove are distinct");
    existing.Click(SyncEditor::remove, paste);
    Check(existing.page == Screen::Remove && !saved_draft.Changed() && existing.Left() == "KEEP",
          "remove names a destination first");
    existing.Footer(false);
    existing.Footer(true);
    Check(existing.page == Screen::Edit && !existing.Primary().active
              && existing.Control(SyncEditor::remove).label.empty() && existing.Control(SyncEditor::add).label.empty(),
          "edit never adds or removes");
    existing.Click(SyncEditor::groups_begin + 2, paste);
    Check(existing.Section() == "Economy" && !existing.Primary().active && !saved_draft.Changed() && existing.On(),
          "switching tabs while editing an enabled destination is not a change");
    existing.Click(SyncEditor::choices, paste);
    Check(existing.Primary().label == "SAVE CHANGES" && existing.Footer(true) == Step::Commit
              && saved_draft.rows[0].target.inventory,
          "edit only the chosen destination");
    saved_draft.reviewed = false;
    saved_draft.original = saved_draft.rows;
    SyncEditor removing(saved_draft);
    removing.Click(SyncEditor::remove, paste);
    Check(removing.Footer(true) == Step::Commit && saved_draft.rows.empty(), "confirmed removal");
    const std::string file_text =
        "[sync]\nprofile = "
        "true\n[sync.targets.'service.one']\nurl='https://next.spocks.club/sync/ingress/"
        "'\ntoken='fake-file-token'\ninventory=true # keep comment\n[local_export]\naccount=true\n";
    reload(file_text);
#ifndef _WIN32
    // The reader follows the symlink before "..". Both settings files contain
    // identical targets, so checking the recipient alone cannot catch a wrong write.
    const auto real = directory.Root() / "real";
    const auto link = directory.Root() / "linked";
    std::filesystem::create_directories(real / "child");
    std::filesystem::create_directory_symlink(real / "child", link);
    std::ofstream(real / config_name) << file_text;
    File::custom_root = link / "..";
    for (auto* row : page->Controls<ActionSetting>())
      if (row->id() == "community_mod.sync.info")
        row->invoke(0);
    Check(editor && File::FromUtf8(editor->value) == File::custom_root / "exports",
          "local export details preserve symlink traversal");
    CloseTextEntry();
#endif
    sync_settings::TestFilePause();
#ifndef _WIN32
    File::custom_root.clear();
    Check(ReadConfigText(directory.Root() / config_name) == file_text
              && Config::Sync::ReadDestinations(toml::parse(ReadConfigText(real / config_name))).paused.size() == 1,
          "pause updates only the file read through the symlink");
#endif
    reload(file_text);
    Check(sync_settings::Follow(), "reload of a shared destination refreshes the current account");
    Check(web->Read(0).value == "Next Spock's Club · On · TOML" && page->summary() == "Local and web",
          "file destinations count in both summaries");
    web->invoke(0);
    auto&                file_draft = *editor->sync;
    sync_settings::Draft copied;
    auto*                duplicate = copied.Add("https://next.spocks.club/sync/ingress/");
    Check(duplicate && copied.SetToken(0, "fake-file-token")
              && sync_settings::MatchesFile(*Config::Sync::Get(), *duplicate),
          "a file destination cannot be accidentally enabled twice");
    SyncEditor shared(file_draft);
    Check(shared.Size() == 1 && shared.Shared() && shared.page == Screen::List
              && shared.Preview().contains("Next Spock's Club") && shared.Preview().contains("Inventory")
              && shared.Preview().contains("Profile") && !shared.Preview().contains("fake-file-token"),
          "open on current file destination with effective categories");
    Check(shared.Preview().contains("Profile?") && shared.Guidance().contains("unverified"),
          "existing settings receive guidance without changed choices");
    shared.Footer(true);
    shared.Click(SyncEditor::defaults, paste);
    Check(shared.On() && shared.Shared() && shared.Warning().empty() && !shared.Data().profile
              && sync_settings::SelectedCount(shared.Data()) == 12 && !file_draft.Changed(),
          "TOML defaults change only the preview and preserve the upload switch");
    shared.Footer(true);
    Check(shared.page == Screen::ConfirmFile, "applying file defaults still requires confirmation");
    shared.Footer(false);
    shared.Footer(false);
    Check(shared.Data().profile && shared.Data().inventory && !file_draft.Changed(),
          "cancel restores all custom file categories");
    shared.Footer(true);
    Check(shared.Control(SyncEditor::token).label.empty() && shared.Control(SyncEditor::clear).label.empty(),
          "file secrets stay file-managed");
    shared.Click(SyncEditor::groups_begin + 2, paste);
    shared.Click(SyncEditor::choices, paste);
    Check(shared.Footer(true) == Step::Stay && shared.page == Screen::ConfirmFile && !file_draft.Changed(),
          "shared edit discloses scope before saving");
    shared.Footer(false);
    shared.Footer(false);
    Check(shared.page == Screen::List && shared.Preview().contains("Inventory") && !file_draft.Changed(),
          "cancel restores original file choices");
    shared.Footer(true);
    shared.Click(SyncEditor::groups_begin + 2, paste);
    shared.Click(SyncEditor::choices, paste);
    shared.Footer(true);
    Check(shared.Footer(true) == Step::Commit && file_draft.file_change && file_draft.rows.empty(),
          "save only one shared edit");
    const auto snapshot  = Config::Sync::Get();
    const auto edit_data = *file_draft.file_change;
    const auto edited    = sync_settings::PrepareFileEdit(file_text, *snapshot, edit_data);
    Check(edited.contains("# keep comment") && edited.contains("token='fake-file-token'")
              && edited.contains("account=true")
              && !Config::Sync::ReadDestinations(toml::parse(edited)).targets.at("service.one").inventory,
          "preserve unrelated settings and credential");
    auto try_stale = [&](std::string data) {
      try {
        sync_settings::PrepareFileEdit(data, *snapshot, edit_data);
        return false;
      } catch (...) {
        return true;
      }
    };
    std::string changed = file_text;
    changed.replace(changed.find("fake-file-token"), 15, "different-token");
    Check(try_stale(changed), "reject a changed recipient");
    CloseTextEntry();
    auto pause             = edit_data;
    pause.row.paused       = true;
    Config::Sync parsed_file;
    const auto   paused_text   = sync_settings::PrepareFileEdit(file_text, *snapshot, pause, &parsed_file);
    const auto   settings_path = directory.Root() / config_name;
    const auto   before_write  = ReadConfigText(settings_path);
    Check(ReplaceConfigText(settings_path, paused_text, before_write), "persist a confirmed file edit");
    // Model a loader which read the old document before the writer replaced it.
    const auto generation_before = Config::ActivationGeneration();
    reload(file_text);
    Check(Config::ActivationGeneration() != generation_before, "full activation overtook pending result");
    Check(ReplaceConfigText(settings_path, paused_text, ReadConfigText(settings_path)), "preserve staged pause");
    Check(sync_settings::ActivateFileEdit(*snapshot, parsed_file), "reload of pre-edit settings cannot discard save");
    Check(sync_settings::ActivateFileEdit(*snapshot, parsed_file),
          "activation after reload of saved settings is idempotent");
    Check(Config::Sync::Get()->targets.empty() && Config::Sync::Get()->local.account,
          "apply pause without requiring full reload");
    Check(!ReplaceConfigText(settings_path, file_text, before_write), "stale writer cannot revert the pause");
    Check(Config::SetLocalExport(Config::Sync::Get()->local) && Config::Sync::Get()->targets.empty(),
          "local edits cannot undo a saved pause");
    Check(Config::Reload(), "reload paused settings");
    Check(web->Read(0).value.contains("Paused") && page->summary() == "Local export on"
              && Config::Sync::Get()->targets.empty(),
          "paused targets stay visible but stop delivery");
    pause.row.paused   = false;
    const auto resumed = sync_settings::PrepareFileEdit(paused_text, *Config::Sync::Get(), pause);
    reload(resumed);
    Check(Config::Sync::Get()->targets.at("service.one").profile, "resume preserved selections");
    Check(!sync_settings::ActivateFileEdit(*snapshot, parsed_file) && !Config::Sync::Get()->targets.empty(),
          "different file data takes precedence over a late result");
    web->invoke(0);
    SyncEditor delete_file(*editor->sync);
    delete_file.Click(SyncEditor::remove, paste);
    Check(!editor->sync->file_change && delete_file.Explain().contains("all accounts")
              && delete_file.Footer(true) == Step::Commit,
          "confirm a shared removal separately");
    const auto cleared = sync_settings::PrepareFileEdit(resumed, *Config::Sync::Get(), *editor->sync->file_change);
    Check(!cleared.contains("fake-file-token") && Config::Sync::ReadDestinations(toml::parse(cleared)).targets.empty(),
          "remove disables the chosen file destination");
    CloseTextEntry();
    const std::string custom = "[sync.targets.z]\nurl='https://second.example/"
                               "private'\ntoken='fake-two'\nprofile=true\n[sync.targets.a]\nurl='https://first.example/"
                               "private'\ntoken='fake-one'\nprofile=true\n";
    reload(custom);
    web->invoke(0);
    SyncEditor first_custom(*editor->sync);
    Check(first_custom.Control(0).label.contains("first.example") && first_custom.Scope().contains("line 6")
              && first_custom.Control(1).label.contains("second.example"),
          "custom recipients are identifiable and key-ordered");
    first_custom.Footer(true);
    first_custom.Click(SyncEditor::power, paste);
    first_custom.Footer(true);
    Check(first_custom.Footer(true) == Step::Commit, "confirm shared pause");
    auto custom_paused = sync_settings::PrepareFileEdit(custom, *Config::Sync::Get(), *editor->sync->file_change);
    CloseTextEntry();
    reload(custom_paused);
    web->invoke(0);
    SyncEditor reopened(*editor->sync);
    reopened.Click(SyncEditor::remove, paste);
    Check(reopened.Control(0).label.empty() && reopened.Preview().contains("first.example")
              && !reopened.Preview().contains("private") && !reopened.Preview().contains("fake-")
              && reopened.Summary().contains("Paused"),
          "pause keeps the same recipient first and removal identifies only the host");
    CloseTextEntry();
    const std::string legacy = "[sync]\nurl='https://spocks.club/sync/ingress/"
                               "'\ntoken='legacy-placeholder'\nprofile=true\n[sync.targets.other]\nurl='https://"
                               "example.test/upload'\ntoken='other-placeholder'\n";
    const auto both              = Config::Sync::ReadDestinations(toml::parse(legacy));
    auto       rows              = sync_settings::FileRows(both);
    Check(!rows.at(0).guide && rows.at(0).name == "spocks.club" && !rows.at(0).paused,
          "a saved classic destination remains editable without preset guidance");
    auto       legacy_edit       = sync_settings::FileChange{0, rows.at(0), false};
    legacy_edit.row.data.profile = false;
    const auto after =
        Config::Sync::ReadDestinations(toml::parse(sync_settings::PrepareFileEdit(legacy, both, legacy_edit)));
    Check(!after.targets.at("default").profile && after.targets.at("other").profile,
          "legacy changes do not change other defaults");
    Check(after.targets.at("default").url == "https://spocks.club/sync/ingress/"
              && after.targets.at("default").token == "legacy-placeholder",
          "editing a classic destination never redirects its token to Next");
    {
      const std::string target = "[sync.targets.fixed]\nurl='https://service.invalid'\ntoken='fixture'\n"
                                 "proxy=''\nverify_ssl=true\nresources=true\n";
      reload("[sync]\nproxy='http://active.invalid'\nverify_ssl=true\n" + target);
      const auto active = Config::Sync::Get();
      const auto disk   = "[sync]\nproxy='http://pending.invalid'\nverify_ssl=false\n" + target;
      auto       change = sync_settings::FileChange{0, sync_settings::FileRows(*active).at(0), false};
      change.row.paused = true;
      Config::Sync saved;
      sync_settings::PrepareFileEdit(disk, *active, change, &saved);
      Check(!saved.options.verify_ssl && saved.options.proxy == "http://pending.invalid"
                && sync_settings::ActivateFileEdit(*active, std::move(saved)),
            "a file pause can complete while a global transport change awaits full reload");
      const auto current = Config::Sync::Get();
      Check(current->paused.contains("fixed") && !current->options.resources && current->options.verify_ssl
                && current->options.proxy == "http://active.invalid",
            "a destination edit cannot activate pending transport settings for game requests");
    }
    for (std::string value : {"", "false", "true", "'true'", "1", "0", "[]"}) {
      const auto setting = value.empty() ? "" : "paused = " + value + "\n";
      const auto parsed  = Config::Sync::ReadDestinations(
          toml::parse("[sync]\nurl='https://legacy.invalid'\ntoken='fixture'\nresources=true\n[sync.legacy]\n" + setting
                      + "[sync.targets.named]\nurl='https://named.invalid'\ntoken='fixture'\n" + setting));
      const bool paused = !value.empty() && value != "false";
      Check(parsed.paused.size() == (paused ? 2 : 0) && parsed.targets.size() == (paused ? 0 : 2)
                && parsed.options.resources == !paused,
            "only a missing pause or boolean false permits named and legacy uploads");
    }
    Check(Config::Sync::ReadDestinations(
              toml::parse("[sync]\nurl='https://legacy.invalid'\ntoken='fixture'\nlegacy='paused'\n"))
              .paused.contains("default"),
          "malformed legacy table cannot resume a destination");
    reload("[sync]\nresolver_cache_ttl = 413\n[local_export]\n");
    preview_available = false;
    Check(!web->Read(0).actionable() && !web->make_text_entry(), "no plain text fallback for secrets");
    preview_available   = true;
    SyncTargetConfig bound;
    bound.account_generation = 1;
    bound.store_orders       = true;
    Config::PublishAccountTargets({{"bound", bound}});
    Check(Config::Sync::Get()->OptionsFor(1).store_orders && !Config::Sync::Get()->OptionsFor(2).store_orders,
          "only the owning generation inherits protected subscriptions");
    auto local    = Config::Sync::Get()->local;
    local.account = true;
    Check(Config::SetLocalExport(local) && Config::Sync::Get()->targets.contains("bound")
              && Config::Sync::Get()->options.store_orders,
          "a local edit preserves account uploads before the next frame");
    reload("[sync]\nresolver_cache_ttl = 413\n[local_export]\n");
    Check(Config::Sync::Get()->targets.contains("bound") && Config::Sync::Get()->options.store_orders,
          "reload keeps account-only categories");
    Config::PublishAccountTargets({});
    const auto original = Config::Sync::Get();
    Check(!original->local.account && !original->local.battlelogs && !original->local.chests
              && original->local.battle_limit == 300 && folder->Read(0).value.starts_with("Default")
              && chests->Observe().state.value == false,
          "exports start off");
    Check(chests->SetFromUser(true, chests->Observe()).outcome == Outcome::AppliedVerified
              && !Config::Sync::Get()->local.battlelogs && !Config::Sync::Get()->local.account,
          "the chest preference alone does not enable any export");
    Check(account->SetFromUser(true, account->Observe()).outcome == Outcome::AppliedVerified
              && battles->SetFromUser(true, battles->Observe()).outcome == Outcome::AppliedVerified
              && std::get<bool>(saved.at("local_export.account")) && std::get<bool>(saved.at("local_export.battlelogs"))
              && std::get<bool>(saved.at("local_export.chests")),
          "persist independent opt-ins using the real TOML keys");
    const auto edit = limit->make_text_entry();
    Check(edit && !edit->validate("0").empty() && !edit->validate("10001").empty() && !edit->commit("1.5")
              && edit->commit("10000") && std::get<int64_t>(saved.at("local_export.battle_limit")) == 10000,
          "exact battle retention bounds");
    const auto updated = Config::Sync::Get();
    Check(!original->local.account && original->local.battle_limit == 300 && updated->local.account
              && updated->local.battlelogs && updated->local.chests && updated->local.battle_limit == 10000
              && updated->resolver_cache_ttl == 413,
          "new immutable snapshot keeps remote sync and old readers intact");
    const auto selected = (directory.Root() / "Private exports").string();
    folder->invoke(0);
    Check(!folder->Read(0).actionable(), "only one picker at a time");
    export_folder_picked.set_value(selected);
    image_poll();
    Check(Config::Sync::Get()->local.folder == File::FromUtf8(selected)
              && std::get<std::string>(saved.at("local_export.folder")) == selected,
          "chosen folder applies live");
    folder->invoke(0);
    export_folder_picked.set_value("");
    image_poll();
    Check(Config::Sync::Get()->local.folder == File::FromUtf8(selected), "cancel preserves chosen folder");
    folder->invoke(0);
    ActionSetting* use_default = nullptr;
    for (auto* row : page->Controls<ActionSetting>())
      if (row->id() == "community_mod.sync.default_folder")
        use_default = row;
    Check(use_default && use_default->Read(0).actionable(), "Use default cancels an outstanding choice");
    use_default->invoke(0);
    export_folder_picked.set_value(selected);
    image_poll();
    Check(Config::Sync::Get()->local.Directory(directory.Root()) == directory.Root() / "exports"
              && std::get<std::string>(saved.at("local_export.folder")).empty(),
          "reset defeats late picker completion");
    folder->invoke(0);
    ++visit;
    export_folder_picked.set_value(selected);
    image_poll();
    Check(Config::Sync::Get()->local.folder.empty(), "leaving Sync discards a late folder selection");
    folder->invoke(0);
    reload("[local_export]\nfolder = 'Profile exports'\n");
    export_folder_picked.set_value(selected);
    image_poll();
    Check(Config::Sync::Get()->local.folder == "Profile exports", "reload defeats stale native folder selection");
    const auto defaults =
        std::ranges::find(catalog.RegisteredPages(), "community_mod.sync.defaults", &PageCatalog::Page::id);
    Check(defaults != catalog.RegisteredPages().end(), "Sync has Defaults & Help");
    ActionSetting* reset_page = nullptr;
    for (auto* row : defaults->Controls<ActionSetting>())
      if (row->id() == "community_mod.sync.defaults.reset")
        reset_page = row;
    Check(reset_page != nullptr, "Sync page reset is available");
    for (const bool journals : {true, false}) {
      for (const bool include : {false, true}) {
        reload(
            std::string("[local_export]\nfolder = 'Test Folder'\naccount = true\nbattle_limit = 10000\nbattlelogs = ")
            + (journals ? "true" : "false") + "\nchests = " + (include ? "true\n" : "false\n"));
        saved["local_export.chests"]     = include;
        saved["local_export.battlelogs"] = journals;
        reset_page->invoke(0);
        Check(editor && editor->commit(""), "Sync Defaults & Help resets the full page");
        CloseTextEntry();
        Check(Config::Sync::Get()->local == Config::Sync::Local{} && !std::get<bool>(saved.at("local_export.account"))
                  && !std::get<bool>(saved.at("local_export.battlelogs"))
                  && !std::get<bool>(saved.at("local_export.chests"))
                  && std::get<int64_t>(saved.at("local_export.battle_limit")) == 300
                  && std::get<std::string>(saved.at("local_export.folder")).empty(),
              "Sync reset restores folder, opt-ins and retention regardless of the prior journal settings");
      }
    }
    reload("[local_export]\nbattlelogs = true\nbattle_limit = 0\n");
    Check(!battles->Observe().state.known() && account->Observe().state.known()
              && !Config::Sync::Get()->local.battlelogs,
          "invalid limit cannot resume trimming with the default");
    reload("[local_export]\nfolder = 42\naccount = true\n");
    Check(!account->Observe().state.known() && !folder->Read(0).actionable() && !Config::Sync::Get()->local.account,
          "invalid destination cannot silently fall back to exports");
    features.pop_back();
  }
  std::cout << "Production configuration catalog ownership, range, restart and persistence checks passed\n";
}

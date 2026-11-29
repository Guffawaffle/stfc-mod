// Production catalog/models with synthetic feature readiness, registered-key saves and filesystem paths.
#include "config.h"
#include "config_filters.h"
#include "config_number.h"
#include "config_save_fixture.h"
#include "features/features.h"
#include "features/fleet_notification_settings.h"
#include "features/notifications.h"
#include "features/streamer_mode.h"
#include "file.h"
#include "frame.h"
#include "mod_updates.h"
#include "runtime_config.h"
#include "settings/config_settings.h"
#include "settings/confirmation_settings.h"
#include "settings/image_file_picker.h"
#include "settings/mod_pages.h"
#include "settings/native_controls.h"
#include "settings/native_view_state.h"
#include "settings/shortcut_capture.h"
#include "settings/shortcut_catalog.h"
#include "settings/shortcut_settings.h"
#include "settings/text_entry.h"
#include "text.h"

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
const ConfigSaveFixtureDirectory              directory;
const std::string                             config_name = "settings.toml", vars_name = "runtime.vars";
size_t                                        path_reads = 0, ship_rescales = 0, queue_resets = 0;
size_t                                        fleet_label_refreshes = 0;
size_t                                        galaxy_refreshes      = 0;
bool                                          starbase_available    = false;
bool                                          orbit_available                      = true;
bool                                          streamer_available                   = false;
bool                                          compact_player_ship_labels_available = false;
size_t                                        streamer_refreshes                   = 0;
bool                                          streamer_at_refresh                  = false;
size_t                                        save_calls                           = 0;
std::vector<FeatureInstallation>              features;
std::set<std::string>                         registered;
std::map<std::string, config_edit::Value>     saved;
bool                                          conflict = false;
std::optional<mod_settings::TextEntryRequest> editor;
mod_settings::native::PageVisitToken          visit = 1;
mod_settings::ShortcutCapture::Keys           raw_held{}, raw_down{};
size_t                                        raw_queries    = 0;
ScreenManagerUpdateCallback                   image_poll     = nullptr;
bool                                          frame_delivery = false, admit_image_poll = true;
size_t                                        frame_queries = 0, frame_registrations = 0, picker_opens = 0;
std::promise<std::string>                     image_picked;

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
mod_settings::ActionSetting* Exact(std::string_view key)
{
  for (const auto& page : mod_settings::BuildModPages().RegisteredPages())
    for (const auto& item : page.items)
      if (auto* action = std::get_if<mod_settings::ActionSetting*>(&item);
          action && (*action)->metadata && (*action)->metadata->TomlKey() == key)
        return *action;
  return nullptr;
}
mod_settings::ActionSetting& ShortcutRow(Action action, std::string_view suffix)
{
  const auto* setting = mod_settings::ShortcutEditorSetting(action);
  Check(setting != nullptr, "registered shortcut has an editor model");
  const auto id = setting->id() + "." + std::string(suffix);
  for (const auto& page : mod_settings::BuildModPages().RegisteredPages())
    for (auto* row : page.Controls<mod_settings::ActionSetting>())
      if (row->id() == id)
        return *row;
  Check(false, "registered shortcut has its concrete command row");
  std::abort();
}
} // namespace

namespace mod_updates
{
bool Available()
{ return false; }
bool Checking()
{ return false; }
void             CheckNow() {}
std::string_view InstalledVersion()
{ return "1.1.9.5-guffa.9 Â· Release"; }
std::string Status()
{ return "Update checks unavailable"; }
bool HasRelease()
{ return false; }
void ViewRelease() {}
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
const std::string& Config()
{ return config_name; }
const std::string& DefaultConfig()
{ return config_name; }
const std::string& Vars()
{ return vars_name; }
std::string ProfileHeader()
{ return {}; }
std::filesystem::path Path(std::string_view name, bool)
{
  ++path_reads;
  return directory.Root() / name;
}
void MigrateLegacyFiles() {}
} // namespace File
namespace unity::Key
{
void ClearNavigationMouse() noexcept {}
bool IsInputFocused()
{ return false; }
bool Pressed(KeyCode key)
{
  ++raw_queries;
  return raw_held[static_cast<int>(key)];
}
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
void RefreshGeneralAccountIds()
{
  ++streamer_refreshes;
  streamer_at_refresh = Config::Get().ui.streamer_mode;
}
} // namespace streamer_mode
bool IncomingPlayerAttackAvailable()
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
bool Available() noexcept
{ return false; }
bool CanChange() noexcept
{ return false; }
void Refresh() noexcept {}
} // namespace mission_hud
namespace runtime_config
{
void           Configure(const toml::table&) {}
ReloadSnapshot CaptureReload()
{ return {}; }
bool RegisterSetting(const char* section, const char* key) noexcept
{
  registered.insert(std::string(section) + "." + key);
  return true;
}
void SaveSetting(const char* section, const char* key, config_edit::Value value, std::chrono::milliseconds) noexcept
{
  ++save_calls;
  saved.insert_or_assign(std::string(section) + "." + key, std::move(value));
}
mod_settings::SaveStatus GetSaveStatus(const char*, const char*, const config_edit::Value&) noexcept
{ return {conflict ? mod_settings::SaveState::Conflict : mod_settings::SaveState::Saved}; }
bool HasSaveFailures() noexcept
{ return conflict; }
} // namespace runtime_config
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
#endif
// The native confirmation backend is independently qualified; this fixture never asks it to access the game.
BooleanSetting& ForbiddenTechConfirmationSetting()
{
  static BooleanSetting setting(
      {"community_mod.ft_confirmation",
       "Confirm Forbidden Tech upgrades",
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
  spdlog::set_level(spdlog::level::off);
  {
    std::ofstream settings(directory.Root() / config_name);
    settings << "# SYNTHETIC catalog fixture\n[graphics]\nui_scale = 3.25\n"
                "[audio]\nalert_victory = 'missing-custom.wav'\n";
  }
  auto& catalog = BuildModPages();
  Check(&BuildModPages() == &catalog && path_reads == 0 && saved.empty(),
        "catalog registration is stable and never loads, mutates or saves live configuration");
  Check(frame_queries == 0 && frame_registrations == 0 && picker_opens == 0,
        "loading image catalog registration does not acquire native or worker services");
  auto* auto_update = Find<BooleanSetting>(catalog, "ui.check_for_mod_updates");
  Check(auto_update && auto_update->default_value() == false && !auto_update->Observe().state.known(),
        "automatic update checks default off and require an eligible package");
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
  Check(privacy_page != pages.end() && privacy_page->ControlRows() == 8,
        "Streamer Mode has one master, six independent personal-info choices and compact ship labels");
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
  Check(research && research_on_claims && research->label() == "Show View Research in Alliance Games Store"
            && research->metadata().timing == ApplyTiming::Live && research->default_value() == true
            && registered.contains("ui.show_alliance_games_research") && !research->Observe().state.known()
            && path_reads == 0,
        "research visibility registers its default-on live Claims control without initializing an unavailable owner");
  Enable("Hotkeys");
  Enable("UiScale");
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
            && mining_target->metadata().timing == ApplyTiming::Live
            && registered.contains("ui.mining_target_opc") && !mining_target->Observe().state.known(),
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
  Check(privacy_page->summary() == "On Â· Check protections", "selected unavailable compact protection is reported");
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
            && streamer_refreshes == refreshes_before_streamer_off + 1 && !streamer_at_refresh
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

  auto* extended = Find<BooleanSetting>(catalog, "control.hotkeys_extended");
  Check(extended && extended->SetFromUser(false, extended->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().control.hotkeys_extended && extended->restart_pending(),
        "restart intent saves the requested value without changing the active field");
  auto* preset = Find<BooleanSetting>(catalog, "ui.allow_officer_preset_reordering");
  Check(preset && !preset->Observe().state.known(), "unqualified officer preset native owner stays disabled");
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
              && control->state().label().find("Slider: 0.1â€“3 Â· Edit: 0.1â€“10") != std::string::npos,
          "pan sliders publish their real bounds separately from the exact-entry bounds");
    NativeViewState view(*control);
    view.Bind();
    Check(view.Request(.101f) == Outcome::Unchanged && view.displayNumber() == .1f,
          "near-minimum pan dragging snaps and displays a usable positive value");
    Check(view.Request(0.0f) == Outcome::Rejected, "pan sliders cannot select zero");
  }
  Check(Exact("graphics.system_pan_speed")->Read(0).label == "System pan speed",
        "slider range annotation leaves the canonical Edit row label clean");
  auto* scale_step  = Number<float>("graphics.ui_scale_step");
  auto* step_slider = Find<SliderSetting>(catalog, "graphics.ui_scale_step");
  Check(scale_step && step_slider
            && scale_step->SetFromUser(.005f, scale_step->Observe()).outcome == Outcome::AppliedVerified
            && step_slider->state().Observe().state.reason == UnavailableReason::OutsideRange
            && Config::Get().graphics.ui_scale_step == .005f,
        "a practical slider minimum preserves smaller valid exact-entry preferences without rounding or overwriting");
  for (const auto& page : catalog.RegisteredPages())
    for (auto* control : page.Controls<SliderSetting>())
      Check(control->state().label().find("Slider: ") != std::string::npos
                && (control->minimum() <= 0 || control->DisplayValue(control->minimum()) > 0),
            "every slider declares its range and a positive minimum never displays as zero");
  auto* glide = Number<float>("graphics.system_pan_momentum_falloff");
  Check(glide && glide->SetFromUser(1.0f, glide->Observe()).outcome == Outcome::Rejected,
        "exact pan glide editing cannot select non-decaying motion");
  Check(glide->SetFromUser(.99f, glide->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().graphics.system_pan_momentum_falloff == .99f,
        "the longest allowed pan glide applies through the production setting model");
  Check(glide->SetFromUser(0.0f, glide->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().graphics.system_pan_momentum_falloff == 0.0f,
        "pan glide exact editing still permits immediate stopping");

  auto* canonical = Number<float>("graphics.ui_scale");
  auto* slider    = Find<SliderSetting>(catalog, "graphics.ui_scale");
  Check(canonical && slider && canonical->Observe().state.value == 3.25f
            && slider->state().Observe().state.reason == UnavailableReason::OutsideRange,
        "full-range canonical values survive convenience slider limits");
  Check(canonical->SetFromUser(1.175f, canonical->Observe()).outcome == Outcome::AppliedVerified
            && std::get<double>(saved.at("graphics.ui_scale")) == 1.175,
        "numeric writes use short TOML values that preserve the float on reload");
  auto* menu = Number<float>("graphics.ui_scale_menu");
  Check(menu && menu->Observe().state.value == 0.0f
            && menu->SetFromUser(1.125f, menu->Observe()).outcome == Outcome::AppliedVerified
            && std::get<double>(saved.at("graphics.ui_scale_menu")) == 1.125
            && Config::Get().graphics.ui_scale == 1.175f,
        "menu scaling has an independent native default and saves without changing HUD scaling");
  auto* ship = Number<float>("graphics.ui_scale_ship");
  Check(ship && ship->SetFromUser(1.5f, ship->Observe()).outcome == Outcome::AppliedVerified && ship_rescales == 1,
        "ship scale calls its loaded-model owner");
  auto* backdrop = Number<float>("graphics.fr_scale");
  Check(backdrop
            && backdrop->SetFromUser(std::numeric_limits<float>::quiet_NaN(), backdrop->Observe()).outcome
                   == Outcome::Rejected
            && backdrop->SetFromUser(0, backdrop->Observe()).outcome == Outcome::Rejected,
        "restart numeric requests validate finite values and the canonical allowed range");
  auto* interval = Number<int>("control.select_timer");
  Check(interval && !Find<SliderSetting>(catalog, "control.select_timer")
            && interval->SetFromUser(321, interval->Observe()).outcome == Outcome::AppliedVerified
            && std::get<int64_t>(saved.at("control.select_timer")) == 321,
        "integer exact-entry models retain integer saves without inventing sliders");
#if defined(STFC_SETTINGS_TEXT_ENTRY_FIXTURE) || (defined(_WIN32) && defined(_M_X64)) || defined(__APPLE__)
  auto* exact = Exact("control.select_timer");
  Check(exact && exact->Read(0).actionable(), "canonical integer has a real Edit command");
  exact->invoke(0);
  Check(editor && editor->value == "321" && !editor->validate("12.5").empty() && !editor->validate("2147483648").empty()
            && editor->validate(" 1000 ").empty(),
        "integer editing validates whole tokens, overflow and allowed range without mutation");
  Check(Config::Get().control.select_timer == 321 && editor->commit("1000")
            && Config::Get().control.select_timer == 1000,
        "accepted integer edit mutates and persists its canonical model");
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
            && !editor->validate("1e-1000").empty() && editor->validate("3.25").empty(),
        "float exact editing rejects nonfinite/underflow values while accepting values beyond slider range");
  const auto exact_before = Config::Get().graphics.ui_scale;
  Check(editor->commit(editor->value) && Config::Get().graphics.ui_scale == exact_before,
        "accepting unchanged initial text preserves the exact float");
  // Exercise the production readout and exact editor independently. Presentation
  // may suppress residue, but submitting untouched text must preserve every bit.
  for (const auto& [value, display] : std::initializer_list<std::pair<float, const char*>>{
           {.52f, "0.52"}, {std::nextafter(.26f, 0.0f), "0.26"}, {.1234567f, "0.1234567"}, {0.0f, "0"}}) {
    const auto result = canonical->SetFromUser(value, canonical->Observe()).outcome;
    Check(result == Outcome::AppliedVerified || result == Outcome::Unchanged, "fixture precision value applied");
    const auto calls = save_calls;
    Check(float_editor->Read(0).value == display && save_calls == calls,
          "Edit-row readout hides float residue without a save or losing meaningful custom precision");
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
  for (const float value : {1e-8f, std::numeric_limits<float>::max()}) {
    Check(canonical->SetFromUser(value, canonical->Observe()).outcome == Outcome::AppliedVerified,
          "tiny and very large exact values remain accepted outside the convenience slider range");
    float              parsed_value{};
    const auto         text = float_editor->Read(0).value;
    std::istringstream input(text);
    input.imbue(std::locale::classic());
    input >> parsed_value;
    Check(input && input.peek() == std::char_traits<char>::eof()
              && std::bit_cast<uint32_t>(parsed_value) == std::bit_cast<uint32_t>(value)
              && std::get<double>(saved.at("graphics.ui_scale")) == config_number::ForToml(value)
              && std::bit_cast<uint32_t>(static_cast<float>(std::get<double>(saved.at("graphics.ui_scale"))))
                     == std::bit_cast<uint32_t>(value),
          "readout retains tiny/large values and persistence keeps the original float, not display rounding");
    float_editor->invoke(0);
    const auto calls = save_calls;
    Check(editor->commit(editor->value) && save_calls == calls + 1
              && std::get<double>(saved.at("graphics.ui_scale")) == config_number::ForToml(value),
          "unchanged tiny/large exact-editor values retain the existing exact-value save contract");
  }
  Check(interval->SetFromUser(std::numeric_limits<int>::max(), interval->Observe()).outcome == Outcome::AppliedVerified
            && exact->Read(0).value == "2147483647",
        "integer readouts retain every digit");
  editor.reset();
#endif

  auto* factions = Find<ChoiceSetting>(catalog, "ui.daily_bulk_claim_factions");
  Config::Get().ui.daily_bulk_claim_factions.clear();
  Check(factions && *factions->state().Observe().state.value == 7,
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
  routes->invoke(0);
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
#if _WIN32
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
  const auto save_key = std::string("shortcuts.move_left");
#if defined(STFC_SETTINGS_TEXT_ENTRY_FIXTURE) || (defined(_WIN32) && defined(_M_X64)) || defined(__APPLE__)
  ShortcutRow(action, "type").invoke(0);
  Check(editor && !editor->read_only && !editor->validate("F8 | F9").empty() && editor->validate("SHIFT-F14").empty(),
        "exact shortcut entry uses the strict dispatch parser");
  Check(editor->commit("SHIFT-F14") && !saved.contains(save_key)
            && Shortcut::Read(action).alternatives == ShortcutList{"LCTRL-G", "F8"},
        "staging a shortcut proposal never mutates bindings or saves");
  editor.reset();
  ShortcutRow(action, "confirm").invoke(0);
  Check(Shortcut::Read(action).alternatives == ShortcutList{"LCTRL-G", "F8", "SHIFT-F14"}
            && std::get<std::string>(saved.at(save_key)) == "LCTRL-G | F8 | SHIFT-F14",
        "explicit confirmation verifies the live replacement before registering the canonical save");

  const auto accepted_before_cancel = Shortcut::Read(action).alternatives;
  const auto saves_before_cancel    = save_calls;
  ShortcutRow(action, "type").invoke(0);
  Check(editor && editor->commit("F15"), "a cancellable proposal stages");
  editor.reset();
  ShortcutRow(action, "cancel").invoke(0);
  Check(Shortcut::Read(action).alternatives == accepted_before_cancel && save_calls == saves_before_cancel
            && !ShortcutRow(action, "confirm").Read(0).visible,
        "explicit proposal cancellation preserves live bindings and performs no save");
  ShortcutRow(action, "type").invoke(0);
  Check(editor && editor->commit("F15"), "a page-owned proposal stages");
  editor.reset();
  const auto delayed_confirm = ShortcutRow(action, "confirm").invoke;
  const auto proposal_page   = std::ranges::find(catalog.RegisteredPages(), shortcuts->id(), &PageCatalog::Page::id);
  proposal_page->leave();
  delayed_confirm(0);
  Check(Shortcut::Read(action).alternatives == accepted_before_cancel && save_calls == saves_before_cancel
            && !ShortcutRow(action, "confirm").Read(0).visible,
        "page departure revokes a staged proposal and its delayed confirm without saving");
  ShortcutRow(action, "type").invoke(0);
  Check(editor && editor->commit("F15"), "a second proposal stages");
  editor.reset();
  const auto accepted = Shortcut::Read(action).alternatives;
  Check(replace(Action::kMoveRight, {"F12"}), "unrelated action advances the global replacement generation");
  ShortcutRow(action, "confirm").invoke(0);
  Check(Shortcut::Read(action).alternatives == accepted,
        "global generation changes invalidate a pending shortcut proposal");

  ShortcutRow(action, "binding").invoke(0);
  Check(editor && editor->read_only && editor->record_frame && editor->record_again,
        "Change opens the actual native recording request with an explicit reset");
  raw_held[static_cast<int>(unity::KeyCode::Mouse0)] = raw_down[static_cast<int>(unity::KeyCode::Mouse0)] = true;
  Check(!editor->record_frame(), "the opening click cannot become a recorded shortcut");
  raw_held = raw_down = {};
  Check(!editor->record_frame(), "recording waits for the opening input release");
  raw_held[static_cast<int>(unity::KeyCode::Return)] = raw_down[static_cast<int>(unity::KeyCode::Return)] = true;
  const auto recorded = editor->record_frame();
  Check(recorded == "RETURN" && editor->validate(*recorded).empty(),
        "Return records as a chord rather than applying itself");
  raw_held = raw_down                                = {};
  raw_held[static_cast<int>(unity::KeyCode::Mouse0)] = raw_down[static_cast<int>(unity::KeyCode::Mouse0)] = true;
  Check(!editor->record_frame(), "a recorded candidate is latched before the confirmation click");
  editor->record_again();
  Check(!editor->record_frame(), "Record again drains its own opening click");
  raw_held = raw_down = {};
  editor->record_frame();
  raw_held[static_cast<int>(unity::KeyCode::LeftControl)] = true;
  raw_held[static_cast<int>(unity::KeyCode::LeftShift)]   = true;
  raw_held[static_cast<int>(unity::KeyCode::I)] = raw_down[static_cast<int>(unity::KeyCode::I)] = true;
  const auto modified = editor->record_frame();
  Check(modified == "CTRL-SHIFT-I" && Shortcut::Read(action).alternatives == accepted,
        "raw recording uses canonical generic modifiers and still stages without mutation");
  auto        delayed = editor->commit;
  const auto* page    = &*std::ranges::find(catalog.RegisteredPages(), shortcuts->id(), &PageCatalog::Page::id);
  page->leave();
  Check(!editor && !delayed(*modified) && Shortcut::Read(action).alternatives == accepted,
        "page departure cancels recording and revokes its delayed commit");
  raw_held = raw_down = {};
#endif
  Check(replace(action, {"F8", "F9"}), "prepare removal fixture");
  ShortcutRow(action, "remove").invoke(0);
  Check(Shortcut::Read(action).alternatives == ShortcutList{"F9"} && ShortcutRow(action, "status").Read(0).actionable(),
        "per-binding removal applies immediately and offers Undo");
  ShortcutRow(action, "status").invoke(0);
  Check(Shortcut::Read(action).alternatives == ShortcutList{"F8", "F9"}, "Undo restores the exact observed list");
  ShortcutRow(action, "unbind").invoke(0);
  Check(Shortcut::Read(action).alternatives.empty() && std::get<std::string>(saved.at(save_key)) == "NONE",
        "unbinding the final alternative persists explicit NONE");
  ShortcutRow(action, "status").invoke(0);
  ShortcutRow(action, "default").invoke(0);
  Check(Shortcut::Read(action).alternatives == *shortcuts->default_value(),
        "Restore default uses the registered action default");
  ShortcutRow(action, "status").invoke(0);
  Check(Shortcut::Read(action).alternatives == ShortcutList{"F8", "F9"}, "default restoration has exact Undo");
  ShortcutRow(action, "remove").invoke(0);
  Check(replace(Action::kMoveRight, {"F11"}), "prepare unrelated edit during Undo");
  ShortcutRow(action, "status").invoke(0);
  Check(Shortcut::Read(action).alternatives == ShortcutList{"F9"},
        "Undo cannot overwrite an unrelated newer global replacement");
  {
    toml::table configured{{"shortcuts", toml::table{{"move_left", "LCTRL-G | F8 | LCTRL-G"}}}}, parsed;
    Shortcut::Set(Shortcut::Parse(configured, parsed, true, true));
    ShortcutRow(action, "remove").invoke(1);
    Check(Shortcut::Read(action).alternatives == ShortcutList{"LCTRL-G", "LCTRL-G"},
          "deletion retains an exact ordered subset including existing TOML duplicates");
    ShortcutRow(action, "status").invoke(0);
    Check(Shortcut::Read(action).alternatives == ShortcutList{"LCTRL-G", "F8", "LCTRL-G"},
          "Undo preserves existing duplicate alternatives and their original order");
    std::string oversized = "F8";
    for (size_t count = 1; count < ShortcutBindingDisplayLimit + 2; ++count)
      oversized += " | F8";
    configured = toml::table{{"shortcuts", toml::table{{"move_left", oversized}}}};
    parsed     = {};
    Shortcut::Set(Shortcut::Parse(configured, parsed, true, true));
    Check(ShortcutRow(action, "binding").Count() == ShortcutBindingDisplayLimit,
          "oversized source lists retain their live values while presenting a bounded prefix");
    ShortcutRow(action, "remove").invoke(0);
    Check(Shortcut::Read(action).alternatives.size() == ShortcutBindingDisplayLimit + 1,
          "oversized observed duplicate lists allow deletion");
    ShortcutRow(action, "status").invoke(0);
    Check(Shortcut::Read(action).alternatives.size() == ShortcutBindingDisplayLimit + 2,
          "exact removal Undo may recover the original oversized list without granting ordinary growth");
  }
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
  for (const auto& page : catalog.Build()) {
    size_t rows = page.ControlRows();
    for (auto* action : page.Controls<ActionSetting>())
      rows += action->Count() ? action->Count() - 1 : 0;
    Check(rows <= PageCatalog::NativeChildLimit,
          "catalog pages including repeated shortcut actions fit the native child budget");
  }
  std::cout << "Production configuration catalog ownership, range, restart and persistence checks passed\n";
}

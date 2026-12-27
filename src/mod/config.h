#pragma once
#include "galaxy_policy.h"

// User settings from the settings TOML. Each struct is a TOML section and each member is named after its key,
// with its default as the initializer: Config::Get().graphics.ui_scale is [graphics] ui_scale. They are read at
// startup and again whenever the file changes; a few are also toggled at runtime by hotkeys. Everything runs on
// the game thread except sync, whose workers retain immutable snapshots.

#include "features/event_tracker_style.h"
#include "features/fleet_notification_types.h"
#include "features/notification_audio_types.h"
#include "shortcuts.h"

#include <toml++/impl/forward_declarations.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// Which categories of game data are uploaded, globally ([sync]) or for one target ([sync.targets.<name>]).
struct SyncConfig {
  struct Option {
    std::string_view key;
    bool SyncConfig::* option;
    // The key's name in older releases, still read when the new one is missing.
    std::string_view old_name = {};
  };

  std::string proxy;
  bool        verify_ssl       = true;
  bool        alliance             = false;
  bool        away_assignments = false;
  bool        battlelogs       = false;
  bool        buffs            = false;
  bool        buildings        = false;
  bool        diagnostics      = false;
  bool        haven            = false;
  bool        inventory        = false;
  bool        jobs             = false;
  bool        mission_requirements = false;
  bool        missions         = false;
  bool        officers         = false;
  bool        profile          = false;
  bool        research         = false;
  bool        resources        = false;
  bool        ships            = false;
  bool        slots            = false;
  bool        store_bundles        = false;
  bool        store_offers     = false;
  bool        store_orders         = false;
  bool        tech             = false;
  bool        territories          = false;
  bool        traits           = false;

  bool operator==(const SyncConfig&) const = default;
};

// Every category, as [sync] and [sync.targets.<name>] spell it.
constexpr auto SyncOptions = std::to_array<SyncConfig::Option>({
    {"alliance", &SyncConfig::alliance},
    {"away_assignments", &SyncConfig::away_assignments},
    {"battlelogs", &SyncConfig::battlelogs},
    {"buffs", &SyncConfig::buffs},
    {"buildings", &SyncConfig::buildings},
    {"diagnostics", &SyncConfig::diagnostics},
    {"haven", &SyncConfig::haven},
    {"inventory", &SyncConfig::inventory},
    {"jobs", &SyncConfig::jobs},
    {"mission_requirements", &SyncConfig::mission_requirements},
    {"missions", &SyncConfig::missions},
    {"officers", &SyncConfig::officers, "officer"},
    {"profile", &SyncConfig::profile},
    {"research", &SyncConfig::research},
    {"resources", &SyncConfig::resources},
    {"ships", &SyncConfig::ships},
    {"slots", &SyncConfig::slots},
    {"store_bundles", &SyncConfig::store_bundles},
    {"store_offers", &SyncConfig::store_offers},
    {"store_orders", &SyncConfig::store_orders},
    {"tech", &SyncConfig::tech},
    {"territories", &SyncConfig::territories},
    {"traits", &SyncConfig::traits},
});

struct SyncTargetConfig : SyncConfig {
  std::string url;
  std::string token;
  uint64_t    account_generation                        = 0; // Nonzero only for account-bound destinations.
  bool        operator==(const SyncTargetConfig&) const = default;
};

enum class MissionHudVisibility {
  kAuto,
  kAlways,
  kNever,
};

enum class InstantWarpConfirmation {
  kNone,
  kWarp,
  kJump,
};

enum class DiplomacyIcons {
  kNative,
  kRound,
  kAbaldron,
};

enum class FleetLabelDetail {
  kNative,
  kExpanded,
  kCompact,
  kThreshold,
};

struct FleetLabelProfile {
  FleetLabelDetail detail         = FleetLabelDetail::kNative;
  float            zoom_threshold = 0.5f;
};

// Ship names from a comma list, each split by ShipNameWords, or every ship for "*".
struct ShipFilter {
  std::vector<std::vector<std::string>> names;
  bool                                  all = false;
};

class Config final
{
public:
  // Game thread only. Call it again rather than keeping the reference: a reload replaces the settings.
  [[nodiscard]] static Config& Get();
  // Immutable parsed startup values and accepted activation identity, for restart-only editors.
  [[nodiscard]] static const Config& Startup();
  [[nodiscard]] static std::uint64_t ActivationGeneration() noexcept;
  // Re-reads the settings file and makes it current, rebinding shortcuts. A file that does not parse keeps the
  // current settings. [patches] decides which hooks are installed, so its changes wait for a restart. Game thread.
  static bool Reload();
  // The frame tick's check: reloads once the settings file has changed and then stayed unchanged for a second.
  static void ReloadIfChanged();

  Config(const Config&)            = delete;
  Config& operator=(const Config&) = delete;

  // Hook groups, one per [patches] key in alphabetical order. Users switch one off when another mod (such as a
  // BepInEx plugin) hooks the same methods, or a game update breaks it. Read once: hooks install at startup.
  struct Patches {
    bool abilitybuttonrecoveryhooks = true;
    bool actionqueuerecoveryhooks   = true;
    bool alliancegamesstorehooks    = true;
    bool artifactexchangehooks      = true;
    bool artifactsearchhooks        = true;
    bool audioeventhooks            = true;
    bool basecardhooks              = true;
    bool battlelogsummaryhooks      = true;
    bool bufffixhooks               = true;
    bool cargoformathooks           = true;
    bool chatpatches                = true;
    bool chattitledisplayhooks      = true;
    bool cosmeticsorthooks          = true;
    bool dailyfactionbulkclaimhooks = true;
    bool diplomacymarkerhooks       = true;
    bool doubleclickassignshiphooks = true;
    bool eventmilestonehooks        = true;
    bool battlelogsearchhooks       = true;
    bool havenbuildingnamehooks     = true;
    bool exocompsearchhooks         = true;
    bool storesearchhooks           = true;
    bool canbuildfilterhooks        = true;
    bool techsearchhooks            = true;
    bool forbiddentechconfirmhooks  = true;
    bool forbiddentechshipnamehooks = true;
    bool freeresizehooks            = true;
    bool galacticanomalytimerhooks  = true;
    bool game_version               = true;
    bool giftsbulkclaimhooks        = true;
    bool havenhistoryhooks          = true;
    bool havenzoomhooks             = true;
    bool hotkeyhooks                = true;
    bool instantcargocounterhooks   = true;
    bool instantrepairbuttonhooks   = true;
    bool interiorzoomhooks          = true;
    bool loadingscreenhooks         = true;
    bool loadingtiphooks            = true;
    bool lowerdeckshooks            = true;
    bool miscpatches                = true;
    bool missionhudtweakshooks      = true;
    bool navigationorbithooks       = true;
    bool objecttracker              = true;
    bool officerpresetreorderhooks  = true;
    bool officerpreviewhooks        = true;
    bool officerhidemaxhooks        = true;
    bool officerresethooks          = true;
    bool officerunavailablehooks    = true;
    bool officersorthooks           = true;
    bool opcindicatorhooks          = true;
    bool panhooks                   = true;
    bool pinnedshipclicktoggle      = true;
    bool pinnedshiphooks            = true;
    bool queueaddressguardhooks     = true;
    bool revealconfirmhooks         = true;
    bool errornoticehooks           = true;
    bool rewardtooltipprogresshooks = true;
    bool runtimeconfighooks         = true;
    bool shiptechindicatorhooks     = true;
    bool syncpatches                = true;
    bool systemshipcounterhooks     = true;
    bool tempcrashfixes             = true;
    bool testpatches                = true;
    bool thinqueueprotectionhooks   = true;
    bool toastbannerhooks           = true;
    bool fleetnotificationhooks     = true;
    bool nativesettingshooks        = true;
    bool streamermodehooks          = true;
    bool transitionscreenhooks      = true;
    bool shipiconscalehooks         = true;
    bool uiscalehooks               = true;
    bool zoomhooks                  = true;

    bool operator==(const Patches&) const = default;
  } patches;

  struct Control {
    bool        save_settings                   = true;
    bool        primary_requires_visible_target = false;
    bool        primary_protects_queue          = false;
    bool        kirshara_fixes                  = true;
    bool        queue_enabled                   = true;
    bool        hotkeys_enabled                 = true;
    bool        hotkeys_extended                = true;
    bool        use_scopely_hotkeys             = false;
    bool        macos_navigation_mouse          = false;
    std::string keyboard_layout_mode            = "physical";
    // A repeated selection of the same ship locates it strictly before this many milliseconds.
    // Zero disables only repeated-press locate.
    int  select_timer        = 500;
    bool repair_speedups     = false;
    bool enable_experimental = false;
  } control;

  struct Diagnostics {
    bool arena_login      = false;
    bool arena_retry_once = false;
    bool cargo            = false;
    bool event_milestones = false;
    bool event_timers     = false;
    bool hook_failures    = true;
    bool hook_activity    = false;
    bool system_buffs     = false;
  } diagnostics;

  struct Graphics {
    float ui_scale            = 0.0f;
    float ui_scale_menu       = 0.0f;
    float ui_scale_side_chat  = 0.0f; // Follow HUD.
    float ui_scale_step       = 0.05f;
    float ui_scale_ship       = 1.0f;
    float ui_scale_ship_icon  = 1.0f;
    float ui_scale_ship_label = 0.0f; // Follow HUD.
    bool  ui_scale_logging    = false;
    // Show the active mod ship shortcut on local-player fleet labels in system view.
    bool                         ship_hotkey_badges        = true;
    bool                         galaxy_extended_selection = true;
    bool                         galaxy_multi_select       = true;
    bool                         galaxy_station_housing    = true;
    bool                         galaxy_starbase_systems   = true;
    std::array<bool, 4>          galaxy_overlays{true, false, false, false}; // Default, Mining, Hostiles, Hazards.
    galaxy_controls::ZoomProfile galaxy_label_major{galaxy_controls::ZoomMode::Native, .5f};
    galaxy_controls::ZoomProfile galaxy_label_minor{galaxy_controls::ZoomMode::Native, .5f};
    // The farthest system zoom; presets and zoom shortcuts are in the same unit.
    float zoom             = 5000.0f;
    float haven_zoom       = 4000.0f;
    bool  hide_haven_water = false;
    // System rotation is on by default; hook installation remains a separate restart-only compatibility switch.
    bool system_camera_orbit     = true;
    bool station_camera_orbit = true;
    // Opt-in: direct mouse controls for the officer's 3D showcase.
    bool officer_preview_controls = false;
    bool officer_preview_logging  = false;
    // A multiple of the station interior's own zoom-out distance, at least 1.
    float             interior_zoom_scale   = 2.0f;
    float             system_backdrop_scale = 2.0f;
    FleetLabelProfile zoom_label_player;
    FleetLabelProfile zoom_label_non_player;
    FleetLabelProfile zoom_label_base;
    bool              free_resize         = true;
    bool              allow_cursor        = true;
    float             keyboard_zoom_speed = 350.0f;
    float             system_pan_speed    = 1.0f;
    float             galaxy_pan_speed    = 1.0f;
    // Retained for frozen configuration compatibility; this legacy setting has no runtime effect.
    float system_pan_momentum = 0.4f;
    // The legacy shared glide seeds both map settings and still supplies the value on other camera views.
    float system_pan_momentum_falloff = 0.8f;
    // Fraction of movement retained per update after a drag or key is released.
    float system_pan_glide            = 0.8f;
    float galaxy_pan_glide            = 0.8f;
    bool  disable_target_camera_lock  = false;
    // Retained compatibility key; PLAY never activates its F11 hook. Do not revive it during migration.
    bool borderless_fullscreen = true;
    // TODO(tashcan): read but nothing applies it.
    float transition_time        = 0.01f;
    float default_system_zoom    = 1750.0f;
    float system_zoom_preset_1   = 50.0f;
    float system_zoom_preset_2   = 500.0f;
    float system_zoom_preset_3   = 1250.0f;
    float system_zoom_preset_4   = 2750.0f;
    float system_zoom_preset_5   = 5000.0f;
    bool  use_presets_as_default = true;
    // Replace the login background, and the transition (section change) backgrounds.
    bool loader_enabled    = true;
    bool loader_transition = true;
    // Transitions keep the game's black background and only get the logos.
    bool loader_transition_black = false;
    // A PNG to use instead of the embedded loading image.
    std::string loader_image;
    float       loader_logo_scale      = 1.0f;
    bool        loader_tip_enabled     = true;
    bool        galactic_anomaly_timer = true;
    bool        mirror_space_timer     = true;
  } graphics;

  struct Buffs {
    bool use_out_of_dock_power = true;
  } buffs;

  struct Audio {
    bool                     trace_events = false;
    std::vector<std::string> disabled_events;
    bool                     disable_all_events = false;
    AudioCoalescing          coalescing         = AudioCoalescing::Same;
    NotificationAudioCue     alert_victory;
    NotificationAudioCue     alert_defeat;
    NotificationAudioCue     alert_incoming_player_attack;
    NotificationAudioCue     alert_private_message;
    NotificationAudioCue     alert_armada_created;
    NotificationAudioCue     alert_armada_battle_won;
    NotificationAudioCue     alert_armada_battle_lost;
    NotificationAudioCue     alert_fleet_arrived_in_system;
    NotificationAudioCue     alert_fleet_arrived_at_destination;
    NotificationAudioCue     alert_fleet_started_mining;
    NotificationAudioCue     alert_fleet_node_depleted;
    NotificationAudioCue     alert_fleet_docked;
    NotificationAudioCue     alert_fleet_repair_complete;
    NotificationAudioCue     alert_fleet_miner_opc;
  } audio;

  struct Ui {
    static constexpr int32_t kMaxEventTrackerRows = 10;
    static constexpr int32_t kMaxEventTrackerDays = 365;

    bool streamer_mode                       = false;
    bool streamer_hide_player_id             = true;
    bool streamer_hide_account_id            = true;
    bool streamer_hide_my_name               = true;
    bool streamer_hide_my_alliance           = true;
    bool streamer_hide_system                = false;
    bool streamer_hide_bookmarks             = false;
    bool streamer_keep_chat_closed           = true;
    bool streamer_hide_chat_sender_names     = false;
    bool streamer_hide_chat_alliances        = false;
    bool streamer_compact_player_ship_labels = false;
    bool disable_escape_exit                 = true;
    // With Escape exit blocked, distinct presses up to this many ms apart may open it; zero keeps exit blocked.
    int   disable_escape_exit_timer       = 0;
    bool  disable_preview_locate          = false;
    bool  disable_preview_recall          = false;
    bool keep_base_card_open             = false;
    bool keep_player_ship_card_open      = false;
    bool only_show_first_popup           = false;
    bool show_alliance_games_research    = true;
    bool show_event_milestones           = true;
    bool show_event_bucket_summaries     = true;
    bool show_event_tracker              = true;

    EventTrackerStyle  event_tracker_style              = EventTrackerStyle::kPhD;
    EventTrackerSkin   event_tracker_skin               = EventTrackerSkin::kGreen;
    EventTrackerLabels event_tracker_labels             = EventTrackerLabels::kStripe;
    EventTrackerPips   event_tracker_pips               = EventTrackerPips::kProportional;
    EventTrackerStrip  event_tracker_strip              = EventTrackerStrip::kBand;
    bool               event_tracker_rounded            = true;
    bool               event_tracker_phd_filled         = false;
    bool               event_tracker_artwork            = true;
    bool               event_tracker_border             = true;
    int32_t            event_tracker_background_opacity = 100;
    int32_t            event_tracker_rows               = 0; // Auto
    EventTrackerNext   event_tracker_next_position      = EventTrackerNext::kTop;
    bool               event_tracker_soonest_first      = true;
    int32_t            event_tracker_days               = 0;
    bool               event_tracker_hide_completed     = true;
    bool               event_tracker_alliance_task      = true;
    bool               event_tracker_keep_on_target     = true;

    EventTrackerTaskProgress event_tracker_daily_progress = EventTrackerTaskProgress::kBar;
    EventTrackerTaskProgress event_tracker_at_progress    = EventTrackerTaskProgress::kBar;

    bool reverse_haven_history           = true;
    bool disable_toast_banners           = false;
    bool disable_move_keys               = false;
    bool disable_galaxy_chat             = false;
    bool disable_veil_chat               = false;
    bool show_player_title               = true;
    bool auto_open_chat                  = false;
    float default_chat_width             = 0.0f;
    bool allow_officer_preset_reordering = true;
    // Only player ships received by this client for the viewed system are counted.
    bool system_player_ship_counter = true;
    DiplomacyIcons diplomacy_icons = DiplomacyIcons::kAbaldron;
    bool hyperthermic_decay_tracker = true;
    bool mantis_buff_tracker        = true;
    // The optional private native product reads this live, including teardown.
    bool battle_log_summary_preview = true;

    bool                     auto_open_bulk_claim_flyout = false;
    std::vector<std::string> daily_bulk_claim_factions{"federation", "klingon", "romulan"};
    bool                     daily_bulk_claim_toggle_default_on = false;

    InstantWarpConfirmation               auto_confirm_instant_warp = InstantWarpConfirmation::kNone;
    int                                   instant_warp_jump_after   = 0;
    ShipFilter                            instant_warp_auto_jump;
    ShipFilter                            instant_warp_auto_warp;
    ShipFilter                            instant_warp_always_ask;
    std::vector<std::vector<std::string>> pinned_ships;

    bool double_click_to_assign_ship = false;
    // On the ship management screen, select the managed ship's dock slot as well.
    bool dock_syncmanagement = true;
    bool focus_search        = true;
    // Adds a search box and a Hide max checkbox to the Artifact Gallery, to filter its artifacts.
    bool artifact_search = true;
    // Adds a search box to the Exocomps screen that filters the owned exocomps by name.
    bool battlelog_search         = true;
    bool show_dock_letters        = true;
    bool show_haven_building_name = true;
    bool exocomp_search = true;
    // Adds a search box to the stores, such as the faction stores, that filters their offers by name.
    bool store_search = true;
    // Adds a "Can build" checkbox to ship construction that hides the hulls whose blueprints are not all there.
    bool ship_can_build = true;
    // Adds a search box to the Forbidden Tech and Chaos Tech screen that filters the techs by name.
    bool tech_search = true;
    // Abbreviated cargo values use cargo_significant_decimals.
    bool format_cargo_values  = true;
    bool highlight_opc_fleets = true;
    bool fleet_hud_opc_eta    = true;
    // Opponent mining indicators are available only in development packages.
    bool mining_target_opc = false;
    bool new_cosmetics_first = false;
    bool lower_decks         = true;
    // Restores the Below Deck Ability officer sort option.
    bool officer_hide_max                     = true;
    bool officer_grey_unavailable             = true;
    bool officer_reset_crew                   = true;
    bool officer_reset_filters                = true;
    bool officer_preset_search                = true;
    bool officer_sort                         = true;
    bool show_ship_tech_indicators            = true;
    bool show_ship_tech_indicator_backgrounds = false;
    bool arrow_keys_to_select_ship            = true;
    bool auto_confirm_ft_upgrade              = false;
    // Shows the equipped ship below the Forbidden Tech header, including ships without a dock.
    bool forbidden_tech_ship_name           = true;
    bool auto_confirm_alliance_contribution = false;
    bool auto_confirm_reveal_ability        = false;
    bool error_notices                      = true;

    int  extend_chest_purchase_max = 160;
    bool extend_donation_slider    = true;
    int  extend_donation_max       = 80;

    bool show_cargo_default    = true;
    bool show_player_cargo     = true;
    bool show_station_cargo    = true;
    bool show_hostile_cargo    = true;
    bool show_armada_cargo     = true;
    bool instant_cargo_counter = true;
    bool show_cargo_full       = true;

    // Occupied mining-node cycle: node -> cargo -> ship -> node, or ship before cargo when false.
    bool mining_preview_cargo_first = true;

    // Decimal places in abbreviated cargo values such as 1.25M.
    int cargo_significant_decimals = 2;

    bool always_skip_reveal_sequence = true;
    // Hides the artifact shards popup's Exchange All button; single exchanges stay. Takes effect on the next popup.
    bool                 disable_exchange_all       = false;
    bool                 hide_instant_repair_button = false;
    MissionHudVisibility hud_q_trials               = MissionHudVisibility::kAuto;
    MissionHudVisibility hud_field_training         = MissionHudVisibility::kAuto;
    MissionHudVisibility hud_outposts               = MissionHudVisibility::kAuto;
    MissionHudVisibility hud_missions               = MissionHudVisibility::kAuto;

    // ToastState values.
    std::vector<int>      disabled_banner_types;
    std::vector<int>      notify_banner_types;
    bool                  notify_incoming_player_attack = false;
    FleetNotificationMask notify_fleet_events           = 0;

    bool check_for_mod_updates = false;
    std::string mod_update_channel    = "release";
  } ui;

  struct Sync {
    // Local files never participate in the HTTP target option union.
    struct Local {
      bool                  battlelogs   = false;
      bool                  account      = false;
      bool                  chests       = false;
      int                   battle_limit = 300;
      std::filesystem::path folder;

      // A fully qualified path replaces the settings directory on both platforms.
      std::filesystem::path Directory(const std::filesystem::path& settings_dir) const
      { return folder.empty() ? settings_dir / "exports" : settings_dir / folder; }

      bool operator==(const Local&) const = default;
    } local;

    // Retain parse failures so live controls cannot reactivate an unsafe fallback.
    bool local_folder_valid = true;
    bool local_limit_valid  = true;

    // Workers keep this snapshot alive while reading; reloads publish a separate immutable copy.
    [[nodiscard]] static std::shared_ptr<const Sync> Get();

    bool debug   = false;
    bool logging = false;
    // Seconds that resolved player and alliance names stay cached.
    int resolver_cache_ttl = 300;
    // The previous account overlay can outlive a login until the next frame. Only the
    // matching generation may use it for admission, including required-input failures.
    SyncConfig        options, file_options;
    uint64_t          overlay_generation = 0;
    const SyncConfig& OptionsFor(uint64_t generation) const noexcept
    { return overlay_generation && overlay_generation != generation ? file_options : options; }
    std::map<std::string, SyncTargetConfig> targets;
    // Paused file entries stay editable without starting delivery or contributing categories.
    std::map<std::string, SyncTargetConfig> paused;
    bool                                    legacy_default = false;
    std::map<std::string, uint32_t>         target_lines;
    static Sync                             ReadDestinations(const toml::table& file);
  };

  // Game-thread edits publish a new snapshot without mutating a worker's view of [sync].
  static bool SetLocalExport(Sync::Local value);
  // Apply just the settings-file destinations after a successful preserving write.
  static void PublishFileDestinations(Sync saved);
  // Game thread only. Leave the parsed file snapshot and generated runtime vars untouched.
  static void PublishAccountTargets(const std::map<std::string, SyncTargetConfig>& targets);

  // [config], named Game because Config is taken: overrides for the game's own server settings.
  struct Game {
    std::string settings_url;
    std::string assets_url_override;
  } game;

  // Settings from a parsed settings file; an empty table gives the defaults. `effective` receives every value
  // used, which becomes the runtime vars file. Logs what it rejects, and each value at debug level when
  // `log_values`. Does not change the live settings or shortcuts.
  static std::unique_ptr<Config> Parse(const toml::table& file, toml::table& effective, bool log_values);

private:
  // Held until Activate, so Parse can build a candidate without changing the live bindings or the workers' snapshot.
  Shortcut::Bindings          shortcuts_;
  std::shared_ptr<const Sync> sync_;

  Config() = default;
  void Read(const toml::table& file, toml::table& effective, bool log_values);
  // Makes `next` current: binds its shortcuts and publishes its sync snapshot to the workers.
  static void Activate(std::unique_ptr<Config> next);
};

#pragma once
#include "shortcuts.h"
#include <algorithm>
#include <array>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace mod_settings
{
// Keep the existing limit on adding bindings. Longer lists from a config file
// may still be edited in place or shortened without dropping any keys.
inline constexpr std::size_t ShortcutBindingDisplayLimit = 59;
constexpr bool               ShortcutCountFitsEdit(std::size_t before, std::size_t after)
{ return after <= ShortcutBindingDisplayLimit || after <= before; }
enum class ShortcutGroup {
  Screens,
  Previews,
  Interface,
  Fleet,
  Travel,
  Camera,
  Chat,
  Client,
  Uncategorized,
  Diagnostics
};
struct ShortcutGroupInfo {
  ShortcutGroup    group;
  std::string_view id, label;
};
// Category registration is display order: alphabetized, with Diagnostics last.
inline constexpr auto ShortcutGroups = std::to_array<ShortcutGroupInfo>({
    {ShortcutGroup::Camera, "camera", "Camera"},
    {ShortcutGroup::Chat, "chat", "Chat"},
    {ShortcutGroup::Client, "client", "Client"},
    {ShortcutGroup::Fleet, "fleet", "Fleet Controls"},
    {ShortcutGroup::Screens, "screens", "Game Screens"},
    {ShortcutGroup::Interface, "interface", "Interface Controls"},
    {ShortcutGroup::Travel, "travel", "Map & Travel"},
    {ShortcutGroup::Previews, "previews", "Previews & Cargo"},
    {ShortcutGroup::Uncategorized, "uncategorized", "Uncategorized"},
    {ShortcutGroup::Diagnostics, "diagnostics", "Diagnostics"},
});
struct ShortcutInfo {
  Action           action;
  ShortcutGroup    group;
  std::string_view label;
  std::string_view explanation = {};
};

inline constexpr std::string_view kSelectShipShortcutHelp =
    "Select this ship in the fleet bar or Manage Ships. On the map, press twice quickly to locate it.";
inline constexpr std::string_view kSideChatShortcutHelp =
    "Open alliance chat at the side of the screen or focus its message box if already open.";
inline constexpr std::string_view kUseZoomShortcutHelp  = "Use this preset's saved zoom level in System View.";
inline constexpr std::string_view kSaveZoomShortcutHelp = "Save the current system zoom to this preset.";

// Optional presentation overrides. Missing actions use their registered config
// key for a fallback label in Uncategorized. Config/defaults/dispatch/save
// identities remain owned by the parser/config; opening a screen is a UI action.
inline constexpr auto ShortcutCatalog = std::to_array<ShortcutInfo>({
    {Action::kMoveLeft, ShortcutGroup::Camera, "Pan left",
     "Hold to pan left or rotate the station exterior. Press to select the previous item on supported screens."},
    {Action::kMoveRight, ShortcutGroup::Camera, "Pan right",
     "Hold to pan right or rotate the station exterior. Press to select the next item on supported screens."},
    {Action::kMoveUp, ShortcutGroup::Camera, "Pan up", "Hold to pan up on the system or galaxy map."},
    {Action::kMoveDown, ShortcutGroup::Camera, "Pan down", "Hold to pan down on the system or galaxy map."},
    {Action::kSelectChatAlliance, ShortcutGroup::Chat, "Switch to alliance chat",
     "Switch to the alliance channel while chat is open."},
    {Action::kSelectChatGlobal, ShortcutGroup::Chat, "Switch to global chat",
     "Switch to the global channel while chat is open."},
    {Action::kSelectChatPrivate, ShortcutGroup::Chat, "Switch to private chat",
     "Show private messages while chat is open."},
    {Action::kSelectShip1, ShortcutGroup::Fleet, "Select ship 1", kSelectShipShortcutHelp},
    {Action::kSelectShip2, ShortcutGroup::Fleet, "Select ship 2", kSelectShipShortcutHelp},
    {Action::kSelectShip3, ShortcutGroup::Fleet, "Select ship 3", kSelectShipShortcutHelp},
    {Action::kSelectShip4, ShortcutGroup::Fleet, "Select ship 4", kSelectShipShortcutHelp},
    {Action::kSelectShip5, ShortcutGroup::Fleet, "Select ship 5", kSelectShipShortcutHelp},
    {Action::kSelectShip6, ShortcutGroup::Fleet, "Select ship 6", kSelectShipShortcutHelp},
    {Action::kSelectShip7, ShortcutGroup::Fleet, "Select ship 7", kSelectShipShortcutHelp},
    {Action::kSelectShip8, ShortcutGroup::Fleet, "Select ship 8", kSelectShipShortcutHelp},
    {Action::kSelectCurrent, ShortcutGroup::Fleet, "Locate selected ship", "Move the camera to the selected ship."},
    {Action::kShowAlliance, ShortcutGroup::Screens, "Open alliance", "Open your alliance's main screen."},
    {Action::kShowAllianceArmada, ShortcutGroup::Screens, "Open alliance armadas", "View your alliance's armadas."},
    {Action::kShowAllianceHelp, ShortcutGroup::Screens, "Open alliance help",
     "View help requests from alliance members."},
    {Action::kShowArtifacts, ShortcutGroup::Screens, "Open artifacts", "Open the Artifact Gallery."},
    {Action::kShowOfficers, ShortcutGroup::Screens, "Open officers", "View your officer roster."},
    {Action::kShowOfficerPresets, ShortcutGroup::Screens, "Open officer presets",
     "Open saved crews for the selected ship."},
    {Action::kShowOfficerSwap, ShortcutGroup::Fleet, "Swap officers", "Choose officers for the selected ship."},
    {Action::kShowShipSwap, ShortcutGroup::Fleet, "Swap ship", "Choose a different ship for the selected dock."},
    {Action::kShowHaven, ShortcutGroup::Screens, "Open Haven", "Go to your Haven."},
    {Action::kShowCommander, ShortcutGroup::Screens, "Open Fleet Commanders", "Open the Fleet Commanders screen."},
    {Action::kShowRefinery, ShortcutGroup::Screens, "Open refinery", "Open the refinery to convert resources."},
    {Action::kShowQTrials, ShortcutGroup::Screens, "Open Q's Trials", "Open the challenge selection for Q's Trials."},
    {Action::kShowBookmarks, ShortcutGroup::Travel, "Open bookmarks", "View your saved map locations."},
    {Action::kShowLookup, ShortcutGroup::Travel, "Find coordinates", "Open the coordinate search in Bookmarks."},
    {Action::kShowExoComp, ShortcutGroup::Screens, "Open Exocomps", "View available Exocomps."},
    {Action::kShowFactions, ShortcutGroup::Screens, "Open factions", "Open the faction store."},
    {Action::kShowGifts, ShortcutGroup::Screens, "Open gifts", "Open the gifts section of the store."},
    {Action::kShowDaily, ShortcutGroup::Screens, "Open daily goals", "View today's goals and rewards."},
    {Action::kShowAwayTeam, ShortcutGroup::Screens, "Open Away Teams", "Open Away Team assignments."},
    {Action::kShowMissions, ShortcutGroup::Screens, "Open missions", "View your accepted missions."},
    {Action::kShowResearch, ShortcutGroup::Screens, "Open research", "Open the research trees."},
    {Action::kShowScrapYard, ShortcutGroup::Screens, "Open scrapyard", "Open the Scrapyard to choose a ship to scrap."},
    {Action::kShowShips, ShortcutGroup::Screens, "Manage selected ship", "Open Manage Ships for the selected ship."},
    {Action::kShowInventory, ShortcutGroup::Screens, "Open inventory", "View the items in your inventory."},
    {Action::kShowStationInterior, ShortcutGroup::Travel, "View station interior", "Go inside your station."},
    {Action::kShowStationExterior, ShortcutGroup::Travel, "View station exterior", "View your station from outside."},
    {Action::kShowGalaxy, ShortcutGroup::Travel, "View galaxy", "Go directly to the galaxy map."},
    {Action::kNativeShortcutGalaxy, ShortcutGroup::Travel, "View galaxy (native shortcut)",
     "Open the galaxy map using the game's own shortcut action."},
    {Action::kShowSystem, ShortcutGroup::Travel, "View system", "Switch to System View."},
    {Action::kShowChat, ShortcutGroup::Chat, "Open chat",
     "Open alliance chat full screen. If side chat is already open, focus its message box."},
    {Action::kShowChatSide1, ShortcutGroup::Chat, "Open side chat 1", kSideChatShortcutHelp},
    {Action::kShowChatSide2, ShortcutGroup::Chat, "Open side chat 2", kSideChatShortcutHelp},
    {Action::kShowEvents, ShortcutGroup::Screens, "Open events", "Open the list of events."},
    {Action::kNativeShortcutEvents, ShortcutGroup::Screens, "Open events (native shortcut)",
     "Open events using the game's own shortcut action."},
    {Action::kShowSettings, ShortcutGroup::Screens, "Open settings", "Open the game's Settings menu."},
    {Action::kToggleShortcutHints, ShortcutGroup::Interface, "Toggle shortcut hints",
     "Show or hide shortcut keys next to the game's buttons."},
    {Action::kToggleEventTracker, ShortcutGroup::Interface, "Toggle event tracker",
     "Hide or show the HUD tracker in System, Galaxy, the station interior and exterior, and Haven. "
     "Hidden events keep updating. The tracker returns on restart."},
    {Action::kZoomPreset1, ShortcutGroup::Camera, "Use zoom preset 1", kUseZoomShortcutHelp},
    {Action::kZoomPreset2, ShortcutGroup::Camera, "Use zoom preset 2", kUseZoomShortcutHelp},
    {Action::kZoomPreset3, ShortcutGroup::Camera, "Use zoom preset 3", kUseZoomShortcutHelp},
    {Action::kZoomPreset4, ShortcutGroup::Camera, "Use zoom preset 4", kUseZoomShortcutHelp},
    {Action::kZoomPreset5, ShortcutGroup::Camera, "Use zoom preset 5", kUseZoomShortcutHelp},
    {Action::kZoomIn, ShortcutGroup::Camera, "Zoom in", "Hold to zoom in toward the pointer."},
    {Action::kZoomOut, ShortcutGroup::Camera, "Zoom out", "Hold to zoom out around the pointer."},
    {Action::kZoomMin, ShortcutGroup::Camera, "Zoom to minimum", "Zoom the system map all the way out."},
    {Action::kZoomMax, ShortcutGroup::Camera, "Zoom to maximum", "Zoom the system map all the way in."},
    {Action::kHavenOrbitDrag, ShortcutGroup::Camera, "Orbit Haven or station interior (hold)",
     "Hold and drag in Haven or inside the station to rotate or tilt the camera. Release to keep the view."},
    {Action::kHavenOrbitReset, ShortcutGroup::Camera, "Reset Haven or station interior orbit",
     "Restore the original camera angle in Haven or inside the station."},
    {Action::kNavigationOrbitDrag, ShortcutGroup::Camera, "Rotate and tilt system (hold)",
     "Hold and drag sideways to rotate the system map or vertically to tilt it from 5 to 90 degrees."},
    {Action::kNavigationOrbitReset, ShortcutGroup::Camera, "Reset system rotation and tilt",
     "Restore the original camera angle in System View."},
    {Action::kZoomReset, ShortcutGroup::Camera, "Reset zoom", "Return to the default system zoom."},
    {Action::kUiScaleUp, ShortcutGroup::Interface, "Increase active screen size",
     "Enlarge the active menu or map HUD by one step."},
    {Action::kUiScaleDown, ShortcutGroup::Interface, "Decrease active screen size",
     "Shrink the active menu or map HUD by one step."},
    {Action::kUiShipScaleUp, ShortcutGroup::Interface, "Increase 3D ship size",
     "Make the 3D ships in System View one step larger."},
    {Action::kUiShipScaleDown, ShortcutGroup::Interface, "Decrease 3D ship size",
     "Make the 3D ships in System View one step smaller."},
    {Action::kUiShipIconScaleUp, ShortcutGroup::Interface, "Increase ship icon size",
     "Enlarge the ship icons shown when you zoom out in System View."},
    {Action::kUiShipIconScaleDown, ShortcutGroup::Interface, "Decrease ship icon size",
     "Shrink the ship icons shown when you zoom out in System View."},
    {Action::kUiShipLabelScaleUp, ShortcutGroup::Interface, "Increase ship label size",
     "Enlarge whole ship labels by one step in System View. This switches Follow HUD to a custom size."},
    {Action::kUiShipLabelScaleDown, ShortcutGroup::Interface, "Decrease ship label size",
     "Shrink whole ship labels by one step in System View. This switches Follow HUD to a custom size."},
    {Action::kUiSideChatScaleUp, ShortcutGroup::Interface, "Increase side chat size",
     "Enlarge docked side chat by one step. This switches Follow HUD to a custom size."},
    {Action::kUiSideChatScaleDown, ShortcutGroup::Interface, "Decrease side chat size",
     "Shrink docked side chat by one step. This switches Follow HUD to a custom size."},
    {Action::kActionPrimary, ShortcutGroup::Fleet, "Primary action",
     "Use the selected target's main action, such as Attack, Mine or Warp."},
    {Action::kActionSecondary, ShortcutGroup::Fleet, "Secondary action",
     "Use the selected target's second action, such as Scan."},
    {Action::kActionQueue, ShortcutGroup::Fleet, "Queue action",
     "Add the selected target to the ship's Kir'Shara queue."},
    {Action::kActionQueueClear, ShortcutGroup::Fleet, "Clear action queue",
     "Clear the selected ship's queued targets. An attack already underway continues."},
    {Action::kActionView, ShortcutGroup::Fleet, "View target details", "View details for the selected target."},
    {Action::kCycleMiningPreview, ShortcutGroup::Previews, "Cycle mining node / ship / cargo",
     "Cycle through another player's ship, cargo and mining node. Choose ship or cargo first in Previews & Cargo."},
    {Action::kActionRecall, ShortcutGroup::Fleet, "Recall selected ship",
     "Send the selected ship back to your station."},
    {Action::kActionRecallCancel, ShortcutGroup::Fleet, "Cancel recall",
     "Use Cancel while the selected ship is charging or in warp."},
    {Action::kActionRepair, ShortcutGroup::Fleet, "Repair selected ship",
     "Repair the selected ship. This can spend speedups if you enable that option in Controls."},
    {Action::kSetZoomPreset1, ShortcutGroup::Camera, "Save zoom preset 1", kSaveZoomShortcutHelp},
    {Action::kSetZoomPreset2, ShortcutGroup::Camera, "Save zoom preset 2", kSaveZoomShortcutHelp},
    {Action::kSetZoomPreset3, ShortcutGroup::Camera, "Save zoom preset 3", kSaveZoomShortcutHelp},
    {Action::kSetZoomPreset4, ShortcutGroup::Camera, "Save zoom preset 4", kSaveZoomShortcutHelp},
    {Action::kSetZoomPreset5, ShortcutGroup::Camera, "Save zoom preset 5", kSaveZoomShortcutHelp},
    {Action::kSetZoomDefault, ShortcutGroup::Camera, "Save default zoom",
     "Use the current zoom whenever you enter a system."},
    {Action::kDisableHotKeys, ShortcutGroup::Client, "Disable mod shortcuts",
     "Turn off mod shortcuts. Use Enable mod shortcuts to turn them back on."},
    {Action::kEnableHotKeys, ShortcutGroup::Client, "Enable mod shortcuts", "Turn the mod's shortcuts back on."},
    {Action::kToggleQueue, ShortcutGroup::Fleet, "Toggle action queue", "Turn the Kir'Shara action queue on or off."},
    {Action::kToggleAutoConfirmInstantWarp, ShortcutGroup::Travel, "Cycle instant warp mode",
     "Cycle the instant warp choice between Ask, Warp and Jump."},
    {Action::kTogglePreviewLocate, ShortcutGroup::Previews, "Toggle Locate on previews",
     "Allow or block double-pressing a ship shortcut to locate it while a target card is open."},
    {Action::kTogglePreviewRecall, ShortcutGroup::Previews, "Toggle Recall on previews",
     "Allow or block the Recall shortcut while a target card is open."},
    {Action::kToggleCargoDefault, ShortcutGroup::Previews, "Toggle automatic cargo previews",
     "Choose whether previews show cargo automatically when they open."},
    {Action::kToggleCargoPlayer, ShortcutGroup::Previews, "Toggle player cargo previews",
     "Show or hide cargo in player ship previews."},
    {Action::kToggleCargoStation, ShortcutGroup::Previews, "Toggle station cargo previews",
     "Show or hide cargo in station previews."},
    {Action::kToggleCargoHostile, ShortcutGroup::Previews, "Toggle hostile cargo previews",
     "Show or hide cargo in hostile ship previews."},
    {Action::kToggleCargoArmada, ShortcutGroup::Previews, "Toggle armada cargo previews",
     "Show or hide cargo in armada previews."},
    {Action::kLogLevelDebug, ShortcutGroup::Diagnostics, "Set logging to Debug",
     "Include debugging details in the mod log."},
    {Action::kLogLevelInfo, ShortcutGroup::Diagnostics, "Set logging to Info",
     "Log normal activity, warnings and errors."},
    {Action::kLogLevelTrace, ShortcutGroup::Diagnostics, "Set logging to Trace",
     "Include the most detailed diagnostic messages in the mod log."},
    {Action::kLogLevelError, ShortcutGroup::Diagnostics, "Set logging to Error",
     "Log only errors and critical failures."},
    {Action::kLogLevelWarn, ShortcutGroup::Diagnostics, "Set logging to Warning",
     "Log warnings, errors and critical failures."},
    {Action::kLogLevelOff, ShortcutGroup::Diagnostics, "Turn logging off", "Stop writing messages to the mod log."},
    {Action::kReloadSettings, ShortcutGroup::Client, "Reload settings",
     "Reload the mod's settings from the configuration file."},
    {Action::kRestart, ShortcutGroup::Client, "Clear localization cache and reload",
     "Clear the game's cached text and reload the game."},
    {Action::kResync, ShortcutGroup::Client, "Refresh game state",
     "Ask the game server for fresh data without reloading. Wait 60 seconds between requests."},
    {Action::kQuit, ShortcutGroup::Client, "Force close client",
     "Close the game without asking. On Windows, pending settings saves have up to half a second to finish."},
    {Action::kFocusSearch, ShortcutGroup::Interface, "Focus search",
     "Move the cursor to the search box on a supported screen so you can start typing."},
    {Action::kShowShipConstruction, ShortcutGroup::Screens, "Open ship construction",
     "Open the shipyard's Build Ship screen."},
    {Action::kShowShields, ShortcutGroup::Screens, "Open shields", "Open your station's peace shield options."},
    {Action::kShowBattlelogs, ShortcutGroup::Screens, "Open battle logs", "Open battle reports in your inbox."},
});

static_assert(std::ranges::all_of(ShortcutCatalog, [](const auto& info) { return !info.explanation.empty(); }),
              "Each listed shortcut needs player-facing help");

constexpr std::string_view ShortcutExplanation(Action action)
{
  const auto info = std::ranges::find(ShortcutCatalog, action, &ShortcutInfo::action);
  return info == ShortcutCatalog.end() ? std::string_view{} : info->explanation;
}

constexpr bool ValidShortcutCatalog(std::span<const ShortcutInfo> catalog)
{
  std::array<bool, std::to_underlying(Action::kCount)> seen{};
  for (const auto& info : catalog) {
    if (std::to_underlying(info.action) >= std::to_underlying(Action::kCount) || info.label.empty()
        || seen[std::to_underlying(info.action)])
      return false;
    bool groupFound = false;
    for (const auto& group : ShortcutGroups)
      groupFound |= group.group == info.group;
    if (!groupFound)
      return false;
    seen[std::to_underlying(info.action)] = true;
  }
  return true;
}
static_assert(ValidShortcutCatalog(ShortcutCatalog), "Shortcut overrides need unique valid actions, labels and groups");

inline std::string HumanizeShortcutKey(std::string_view key)
{
  std::string label;
  bool        space = false;
  for (char c : key) {
    if (c == '_' || c == '-' || c == ' ') {
      space = !label.empty();
      continue;
    }
    if (space)
      label += ' ';
    space = false;
    label += label.empty() && c >= 'a' && c <= 'z' ? static_cast<char>(c - ('a' - 'A')) : c;
  }
  return label.empty() ? "Shortcut" : label;
}

// Own generated text: descriptions survive sorting and never borrow temporary
// labels. The same resolver names editors, summaries and overlap warnings.
struct ShortcutDescription {
  Action        action;
  ShortcutGroup group;
  std::string   label;
  bool          fallback;
};
inline ShortcutDescription DescribeShortcut(Action action, std::string_view key,
                                            std::span<const ShortcutInfo> catalog = ShortcutCatalog)
{
  if (std::to_underlying(action) >= std::to_underlying(Action::kCount))
    throw std::out_of_range("shortcut action");
  for (const auto& info : catalog)
    if (info.action == action)
      return {action, info.group, std::string(info.label), false};
  return {action, ShortcutGroup::Uncategorized, HumanizeShortcutKey(key), true};
}

// Discover registered actions once at startup, including unbound (NONE) actions.
// An empty key excludes an unregistered or unavailable action. This never scans
// TOML or infers a setting type from its value.
inline std::vector<ShortcutDescription> DiscoverShortcuts(const auto&                   registeredKey,
                                                          std::span<const ShortcutInfo> catalog = ShortcutCatalog)
{
  std::vector<ShortcutDescription> result;
  for (int i = 0; i < std::to_underlying(Action::kCount); ++i) {
    const auto action = static_cast<Action>(i);
    const auto key    = registeredKey(action);
    if (!key.empty())
      result.push_back(DescribeShortcut(action, key, catalog));
  }
  // ASCII folding preserves existing English label ordering (Away Teams, etc.).
  std::stable_sort(result.begin(), result.end(), [](const auto& first, const auto& second) {
    return std::lexicographical_compare(
        first.label.begin(), first.label.end(), second.label.begin(), second.label.end(), [](char a, char b) {
          const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
          return lower(a) < lower(b);
        });
  });
  return result;
}
} // namespace mod_settings

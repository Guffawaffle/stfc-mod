# Keyboard shortcuts

Set bindings under `[shortcuts]` in `community_patch_settings.toml`.
Names are case-insensitive. The mod writes the parsed bindings and their source to
`[shortcuts]` and `[shortcuts_source]` in `community_patch_runtime.vars`.

## macOS swipe gestures

Enable **Mac horizontal swipe shortcuts** under **Mod Settings > Controls**, or set
`control.macos_navigation_mouse = true`, to map app-local horizontal Back/Forward swipes to `MOUSE3`/`MOUSE4`.
This is off by default and requires mod shortcuts. Trackpads and mouse drivers must emit AppKit swipe events;
it does not add support for every physical side button. Wheel click remains `MOUSE2`.

Existing bindings decide the action: by default, `MOUSE3` recalls or repairs and `MOUSE4` performs the alternate
action. Vertical and cancelled gestures do nothing. Gestures do not carry across shortcut capture, focus loss,
settings changes or reload. Mouse alternatives keep their existing text-field interaction rules.

## Binding format

| Value | Meaning |
| --- | --- |
| `"Q"` | Q with no modifier held |
| `"SHIFT-Q"` | Either Shift key and Q |
| `"ALT-LSHIFT-T"` | Either Alt key, left Shift, and T |
| `"SPACE\|MOUSE1"` | Space or the right mouse button |
| `"NONE"` or `""` | Disable this binding |

Use `-` between modifiers and one key. Use `|` between alternative bindings.
A modified binding requires its listed modifiers. A plain binding does not fire while a modifier is held.
After a modified binding fires, its plain-key action waits until you release the key.

For example:

```toml
[shortcuts]
action_primary = "SPACE|MOUSE1"
action_recall = "R|MOUSE3"
move_left = "LEFT"
```

An invalid alternative is ignored. If no alternative is valid, the action uses its default and logs a warning.
Escape's close and focus behavior is fixed, even though `ESCAPE` is also a valid key name for bindings.

## Default controls

These are mod hotkeys. `[control].use_scopely_hotkeys = true` selects the game's controls instead.
Keyboard shortcuts wait while you type in a text field, except chat-channel switching and the hotkey on/off
controls. Mouse bindings keep the current view's interaction rules, including when an action also has a keyboard
binding. Escape can still clear text focus. Opening Settings with its shortcut during a tutorial temporarily releases the
tutorial mask and input restrictions until Settings closes. Typing and shortcut capture keep their normal priority.

### Camera and scale

| Action | Default | Setting |
| --- | --- | --- |
| Move up, down, left, right | `W\|UP`, `S\|DOWN`, `A\|LEFT`, `D\|RIGHT` | `move_up`, `move_down`, `move_left`, `move_right` |
| Zoom in, out | `Q`, `E` | `zoom_in`, `zoom_out` |
| Maximum, minimum, default zoom | `MINUS`, `BACKSPACE`, `=` | `zoom_max`, `zoom_min`, `zoom_reset` |
| Zoom presets 1 to 5 | `F1` to `F5` | `zoom_preset1` to `zoom_preset5` |
| HUD or menu scale up, down | `PGUP`, `PGDOWN` | `ui_scaleup`, `ui_scaledown` |
| Ship scale up, down | `CTRL-PGUP`, `CTRL-PGDOWN` | `ui_scaleshipup`, `ui_scaleshipdown` |
| Ship icon scale up, down | `SHIFT-PGUP`, `SHIFT-PGDOWN` | `ui_scaleshipiconup`, `ui_scaleshipicondown` |
| Set or adjust a custom ship label size | `ALT-PGUP`, `ALT-PGDOWN` | `ui_scaleshiplabelup`, `ui_scaleshiplabeldown` |

`[ui].disable_move_keys = true` disables keyboard panning.
Existing bindings take precedence, so `move_left = "LEFT"` keeps movement on the left arrow only.

Page Up and Page Down adjust the HUD in map views, including target cards and docked chat. They adjust menus in menu views. A scale of `0.0` starts from the game's native size.
HUD, menu, ship hull, ship icon, and ship label scale are in Mod Settings → Interface & Scale. Each press of a scale shortcut applies one step. A scale step toward 100% stops at exactly `1.0` when it reaches or crosses that value.

HUD scale sizes map target cards. In System View, Shift+Page Up and Shift+Page Down adjust the zoomed-out ship icons. Alt+Page Up and Alt+Page Down adjust the ship labels.

### Ships and combat

Actions depend on the selected ship and target.

| Action | Default | Setting |
| --- | --- | --- |
| Select or locate ship 1 to 8 | `1` to `8` | `select_ship1` to `select_ship8` |
| Locate the selected ship | `CTRL-SPACE` | `select_current` |
| Primary action or add to queue | `SPACE\|MOUSE1` | `action_primary`, `action_queue` |
| Alternate action | `TAB\|MOUSE4` | `action_secondary` |
| Recall or repair | `R\|MOUSE3` | `action_recall`, `action_repair` |
| Cancel warp | `SPACE\|MOUSE1` | `action_recall_cancel` |
| Toggle cargo view | `V\|MOUSE2` | `action_view` |
| Toggle Kir'Shara queue | `CTRL-Q` | `toggle_queue` |
| Clear the queue | `CTRL-C` | `action_queue_clear` |
| Cycle instant-warp confirmation | `ALT-I` | `toggle_instant_warp` |

The Kir'Shara queue requires the artifact.
`[control].select_timer` sets the **Ship locate double-press window** in milliseconds, defaulting to 500.
In Manage Ships, the ship selection shortcuts switch to the docked ship in the corresponding fleet-bar slot.
An empty or unavailable dock leaves the current ship selected.

With a speedup popup open, press the primary action key or right-click its one-click speedup button.
With **Repair shortcut uses speedups** (`[control].repair_speedups = true`), the selected ship finishes
repairing automatically when less than five minutes remain and the game offers **Free**. This includes repairs
started with the mouse. You can leave that repair’s speedup list open. Smart Speed-Up Details and other
dialogs pause the automatic finish. Switching ships moves the check to the newly selected ship.
The option is off by default.

For a longer repair, press **Repair** (`R` by default) to open speedups. Press it again for **Smart Speed-Up**.
If **Smart Speed-Up Details** appears, review the cost and press Repair again for **OK**. Skipping Details
lets Smart Speed-Up spend tokens immediately. For a mouse binding, point at the button for the current step.
Waiting or holding the shortcut never confirms a paid step.

The first press selects immediately. A repeat of the same selected ship strictly before the window expires locates
it, subject to the preview-locate setting. Zero disables repeat locate; legacy negative values are treated as zero.
Each successful ship-selection press starts the next window, including a successful locate.

The separate **Escape exit double-press window**, `[ui].disable_escape_exit_timer`, defaults to zero and matters
only while **Block Escape exit prompt** (`disable_escape_exit`) is on. Two distinct Escape presses up to and
including that interval may reach the exit prompt. Zero keeps Escape exit blocked; legacy negatives mean zero.
Holding Escape is not a second press. An accepted pair is consumed, so the third press starts a new pair. Changing
the block/window setting or handing input to chat, a text field, shortcut capture or native hotkeys resets the pair.

Both windows accept nonnegative whole milliseconds, including values above one second for slower presses. Larger
windows can make ordinary repeat presses trigger locate or exit; neither setting delays the first input.

### Screens and chat

With mod hotkeys enabled, use unmodified **↑** and **↓** in the Refinery sidebar. **Space**,
**Enter** or **Numpad Enter** activates the available Bulk Claim button. Changing categories
does not claim anything. A focused search box or open dialog takes priority.
In your own or a visited Haven, **Escape** clears a selected building before normal exit handling.

| Screen or action | Default | Setting |
| --- | --- | --- |
| Full-screen chat | `C` | `show_chat` |
| Side chat | `ALT-C`, backtick | `show_chatside1`, `show_chatside2` |
| Galaxy, Alliance, Private chat tabs | `CTRL-1`, `CTRL-2`, `CTRL-3` | `select_chatglobal`, `select_chatalliance`, `select_chatprivate` |
| Galaxy, System | `G`, `H` | `show_galaxy`, `show_system` |
| Native Galaxy, Events | `CTRL-G`, `CTRL-E` | `show_galaxy_native`, `show_events_native` |
| Station exterior, interior | `SHIFT-G`, `SHIFT-H` | `show_stationexterior`, `show_stationinterior` |
| Haven | `ALT-H` | `show_haven` |
| Away Teams, Gifts | `T`, `/` | `show_awayteam`, `show_gifts` |
| Artifact Gallery, Command Center | `SHIFT-I`, `O` | `show_artifacts`, `show_commander` |
| Daily Missions, active Missions | `Z`, `M` | `show_daily`, `show_missions` |
| Events, ExoComp | `SHIFT-E`, `X` | `show_events`, `show_exocomp` |
| Factions, Inventory | `F`, `I` | `show_factions`, `show_inventory` |
| Research, Scrap Yard | `U`, `Y` | `show_research`, `show_scrapyard` |
| Refinery, Q Trials | `SHIFT-F`, `SHIFT-Q` | `show_refinery`, `show_qtrials` |
| Settings, Officers | `SHIFT-S`, `SHIFT-O` | `show_settings`, `show_officers` |
| Officer Presets, Officer Swap | `CTRL-O`, `ALT-O` | `show_officerpresets`, `show_officerswap` |
| Manage ship, build ship, swap ship | `N`, `SHIFT-N`, `ALT-N` | `show_ships`, `show_shipconstruction`, `show_shipswap` |
| Peace Shield selection | `CTRL-S` | `show_shields` |
| Battle Reports | `SHIFT-B` | `show_battlelogs` |
| Focus search | `CTRL-F` | `focus_search` |
| Toggle shortcut hints | `HOME` | `toggle_shortcut_hints` |
| Hide or show the event tracker on the HUD | `SHIFT-T` | `toggle_event_tracker` |

**Shift+T** works in System, Galaxy, the station interior and exterior, and Haven when **Follow events on the HUD**
is enabled in **Claims & Confirmations** (on by default). Hiding the tracker keeps your follows and score updates active.
The panel returns when you press the shortcut again or restart the game.

The shield shortcut opens the selection popup. You still choose the shield.
Ship Swap, Officer Swap, and Officer Presets wait for their destination button while a screen opens.
A new screen shortcut replaces the pending request. Disabling mod hotkeys or selecting native hotkeys cancels it.

### Extended controls

These require `[control].hotkeys_extended = true`, which is the default.

| Action | Default | Setting |
| --- | --- | --- |
| Alliance, Bookmarks | `ALT-'`, `B` | `show_alliance`, `show_bookmarks` |
| Save zoom preset 1 to 5 | `SHIFT-F1` to `SHIFT-F5` | `set_zoom_preset1` to `set_zoom_preset5` |
| Save current zoom as default | `CTRL-=` | `set_zoom_default` |
| Toggle locate, recall while previews are open | `CTRL-R`, `CTRL-T` | `toggle_preview_locate`, `toggle_preview_recall` |
| Toggle default, player, station, hostile, armada cargo | `ALT-1` to `ALT-5` | `toggle_cargo_default`, `toggle_cargo_player`, `toggle_cargo_station`, `toggle_cargo_hostile`, `toggle_cargo_armada` |

Alliance Help, Alliance Armada, and Lookup also require `[control].enable_experimental = true`.
Their defaults are `SHIFT-'`, `CTRL-'`, and `L`, with settings `show_alliance_help`, `show_alliance_armada`, and `show_lookup`.

### Session and diagnostics

| Action | Default | Setting |
| --- | --- | --- |
| Disable, enable mod hotkeys | `CTRL-ALT-MINUS`, `CTRL-ALT-=` | `set_hotkeys_disabled`, `set_hotkeys_enabled` |
| Reload settings | `CTRL-SHIFT-F6` | `reload_settings` |
| Refresh game state (60-second cooldown) | `ALT-F5` | `resync` |
| Restart the game | `F9` | `restart` |
| Quit the game | `F10` | `quit` |
| Log trace, debug, info | `CTRL-SHIFT-F7`, `CTRL-SHIFT-F9`, `CTRL-SHIFT-F8` | `log_trace`, `log_debug`, `log_info` |
| Log warnings, errors, off | `CTRL-SHIFT-F10`, `CTRL-SHIFT-F11`, `CTRL-SHIFT-F12` | `log_warn`, `log_error`, `log_off` |

Hotkey enable and disable bindings are checked before the hotkey-mode switch.
The complete definitions are in [`shortcuts.def`](../src/mod/shortcuts.def).

## Accepted key names

### Modifiers

| Modifier | Either side | Left only | Right only |
| --- | --- | --- | --- |
| Shift | `SHIFT` | `LSHIFT` | `RSHIFT` |
| Control | `CTRL` | `LCTRL` | `RCTRL` |
| Alt | `ALT` | `LALT` | `RALT` |
| Windows | `WIN` | `LWIN` | `RWIN` |
| Command | `CMD` or `APPLE` | `LCOM` or `LAPPLE` | `RCOM` or `RAPPLE` |

`ALTGR` selects AltGr. On macOS, `CTRL` means Control; use `CMD` for Command.

### Letters, numbers, and function keys

| Group | Names |
| --- | --- |
| Letters | `A` to `Z` |
| Number row | `0` to `9` |
| Function keys | `F1` to `F15` |
| Number pad | `KEY0` to `KEY9` |
| Number-pad operations | `KEYDIVIDE`, `KEYENTER`, `KEYEQUAL`, `KEYMINUS`, `KEYMULTI`, `KEYPERIOD`, `KEYPLUS`, `NUMLOCK` |

### Navigation and mouse

| Group | Names |
| --- | --- |
| Arrows | `LEFT`, `RIGHT`, `UP`, `DOWN` |
| Navigation | `HOME`, `END`, `PGUP`, `PGDOWN`, `INSERT`, `DELETE` |
| Common keys | `BACKSPACE`, `ESCAPE`, `RETURN`, `SPACE`, `TAB` |
| Other keys | `BREAK`, `CAPS`, `CLEAR`, `HELP`, `MENU`, `PAUSE`, `PRINT`, `SCROLL`, `SYSREQ` |
| Mouse buttons | `MOUSE0` to `MOUSE6`. `MOUSE0` is left, `MOUSE1` is right, and `MOUSE2` is middle. |

### Punctuation

Use `MINUS` for the minus key because `-` separates modifiers.
The pipe character `|` separates alternatives and cannot be bound as a key.

Other accepted symbols are:

```text
_ , ; : ! ? . ' ( ) [ ] { } @ * / " \ & # % ` ^ + < = > ~ $
```

TOML double-quoted strings need escapes for a backslash or double quote.
Literal strings avoid those escapes:

```toml
[shortcuts]
show_gifts = '\'
show_chat = '"'
```

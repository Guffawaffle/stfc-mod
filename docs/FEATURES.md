# Features

The mod adds controls and display options to the desktop game.
Change them in `community_patch_settings.toml`; the
[English example](configuration/example_community_patch_settings_en.toml) lists the settings and defaults.
See [installation](INSTALL.md#change-settings) for file locations and [keyboard shortcuts](KEYMAPPING.md) for controls.

Features depend on the game client. A client update can break a hook until the mod is updated.

## Mod updates and recovery (2.6 preview)

Windows can download a verified mod update from Mod Settings and restart the
same profile to install it. Mac updates the complete app through the launcher's
Mod update panel. Update checks follow stable Release versions. A verified previous version can be restored;
Windows also provides a recovery shortcut beside the game.

See [updating and recovery](INSTALL.md#updating-and-recovery) for controls,
compatibility limits and the manual-download fallback.

## Display and camera

| Area | Controls |
| --- | --- |
| HUD scale | `graphics.ui_scale` controls map controls, target cards and docked chat. Page Up and Page Down adjust it in map views. `0.0` uses the game's HUD size. |
| Menu scale | `graphics.ui_scale_menu` controls menus, Settings and stores. Page Up and Page Down adjust it in menu views. `0.0` uses the game's menu size. A wider docked chat panel can change the available space for store columns. |
| Ship scale | `graphics.ui_scale_ship` controls 3D ship hulls in System View. Ctrl+Page Up and Ctrl+Page Down adjust it. `1.0` uses the game's hull size. |
| Ship icon scale | `graphics.ui_scale_ship_icon` controls zoomed-out ship triangles in System View. Shift+Page Up and Shift+Page Down change it one step per press. Find it in Mod Settings → Interface & Scale. `1.0` uses the game size. |
| Ship label scale | Whole ship labels in System View follow HUD scale by default. Set a custom size in Mod Settings → Interface & Scale, or press Alt+Page Up or Alt+Page Down to step from the current size. In TOML, `graphics.ui_scale_ship_label = 0.0` follows the HUD and `1.0` fixes the labels at the game's native size. |
| System backdrop layer scale | `graphics.system_backdrop_scale` adjusts one authored scenery layer in System View to cover more of the screen at far zoom. The layer varies by system. Find it in Mod Settings → Camera. `1.0` uses the authored size and `2.0` doubles it. Restart to apply the change. Older TOMLs can use `graphics.fr_scale` when the new key is absent. |
| System zoom | Set the maximum range, entry zoom, keyboard speed, and five presets. Save a preset or the current zoom as the default. |
| Camera movement | Set **System pan glide** and **Galaxy pan glide** separately in Mod Settings → Camera. Use `0` to stop immediately or `0.99` for a long glide. Pan with configurable keys and turn off keyboard movement or target following when needed. |
| Station interior | Zoom further out inside the station. `graphics.interior_zoom_scale` multiplies the native distance; `1.0` keeps it. |
| Haven | Extend camera range while keeping road surfaces above the ground. `graphics.haven_zoom = 0.0` uses the native range. |
| Fleet labels | Choose native, expanded, compact, or zoom-threshold detail separately for player and non-player fleets. |
| Window and cursor | Resize the game window freely on Windows and control whether the game replaces the system cursor. |
| Anomaly timer | Show the remaining time in a Galactic Anomaly system. Enabled by default. |
| Manage Ship buffs | In System view, see the selected ship’s active Manage Ship effects to the left of the tracker. Active abilities such as Seek and Destroy use the game’s timer icons. The Mirror timer stays separate. Click a buff icon for details. **Mod Settings → Map & Travel** has separate switches for Manage Ship buffs, Mantis buffs and Hyperthermic Decay. Beam Amplifiers stay visible when you change ships. |
| Mirror Space timer | Show the earliest active ship countdown in the viewed Mirror system below Help All, Engage and Claim. Enabled by default; change `graphics.mirror_space_timer` in Settings or TOML. A Mirror countdown takes priority over the Anomaly timer in their shared panel. |

The code reads `transition_time`, `system_pan_momentum`, and `borderless_fullscreen`, but does not currently apply them.
F11 does not toggle borderless mode in this build.

## Keyboard controls

- Choose mod hotkeys or the game's native hotkeys. Remap actions, including alternatives for the same action.
- On macOS, optionally map app-local horizontal swipe gestures to existing `MOUSE3`/`MOUSE4` actions with
  `control.macos_navigation_mouse`. It is off by default and requires mod hotkeys; physical mouse-button support
  is separate.
- Open screens, select chat tabs, and focus a search field by shortcut.
- Select ships 1 through 8. Configure the double-tap interval that locates a selected ship.
- Use context-sensitive attack, warp, recall, repair, cancel, and cargo actions. The primary action also joins a wave
  defense from its course or viewer card.
- Clear text focus with Escape and control whether Escape opens the exit prompt, including an optional double press.
- In the Refinery, press **↑** or **↓** to move between available categories. **Space** and **Enter**
  press Bulk Claim when the button is available. The game handles costs and any confirmation.
  Focused text fields and dialogs take priority.
- In Haven, **Escape** clears the selected building before leaving the map. Dismiss open dialogs first.

Extended shortcuts add controls such as cargo toggles and zoom-preset saving.
Experimental shortcuts require both extended and experimental controls to be enabled.
The [shortcut reference](KEYMAPPING.md) lists the defaults.

## Combat, cargo, and fleets

| Area | Behavior |
| --- | --- |
| Kir'Shara queue | Start with queuing enabled, add targets, clear the queue, or toggle it. Requires ownership of the artifact. |
| Kir'Shara fixes | Keep a queue moving when its target vanishes mid-course or the watchdog prunes it (Windows), and keep it from being cleared when moving another ship briefly misreports the fleet's position. `control.kirshara_fixes = false` turns all three off. |
| Instant warp | Show the confirmation, use regular warp, or jump automatically. Ship-name filters can override the choice. |
| Target previews | Show cargo by target type, toggle cargo view, and close viewers with Escape. Locate and recall can remain enabled while previews are open. |
| Unprotected cargo | **Highlight unprotected cargo** marks your own fleet tiles and selected fleet panel. **Time until unprotected cargo** estimates when your mining cargo will exceed protection. |
| Opponent mining OPC (DEV only) | Standard builds exclude opponent mining-node badges and ship-card outlines. DEV packages offer a separate, default-off **DEV: Opponent mining OPC indicator** setting (`ui.mining_target_opc`). It uses fresh game scan data for the selected miner; no indicator does not confirm protected cargo. |
| Cargo numbers | Choose decimal places for abbreviated totals. Supported Windows clients can skip the count-up animation. |
| Ship assignment | Select adjacent ships with arrow keys, double-click to assign, and pin named ships while preserving sort order. Shift+click a ship tile to pin or unpin it; only the `pinned_ships` line of the settings file changes. |
| Officer sorting | Restore **Below Deck Ability** in roster and assignment screens. |
| Below-deck officers | Show below-deck seats on scans, battle reports and the ship screen. Battle reports also show the Forbidden Tech and Chaos Tech identified in their data. |
| New cosmetics first | List new avatars, frames, and player titles first on the avatar selection screen. Off by default. |
| Ship power | Show out-of-dock power while a ship is docked. |
| Forbidden Tech | The selected item shows the ship it is equipped on, including ships without a dock. |
| Confirmations | Skip the confirmation for Forbidden Tech upgrades, the Alliance contribution max-level warning, and the U.S.S. Excelsior's Decloaking Deflector. Each is off by default. |
| Refresh game state | Press **Alt+F5** to request fresh game data without reloading. A second notice tells you when the refresh succeeds or fails. Wait for pending actions to finish. The shortcut has a 60-second cooldown after a manual refresh or automatic error recovery. Rebind **Refresh game state** under Client shortcuts. |
| Brief error notices | Errors with only a standard **Confirm** button can appear as brief notices while you keep playing. If Confirm normally refreshes game data, the refresh runs automatically and a second notice reports the result. Retries, costs and other decisions keep their dialogs. Turn off **Show brief error notices** under **Interface & Scale** to restore the original popups. |

## Rewards and interface

### Pulls Ahead

In the Refinery and Faction Store, each chest strip shows how many times you can afford
the selected quantity for that offer alone. For example, **3 chests | 5 pulls** means
you can afford five purchases of three chests. Cooldowns and purchase limits still apply.

When selected offers share a material, the total beside **Bulk Refine** or **Bulk Claim**
shows how many full sets that material covers. Select it to see what the next batch costs,
which offers are in it and how much you’ll have left. In the Faction Store, the totals move
above the buttons when space is tight. Use the page arrow to see more currencies.

Under **Claims & Confirmations**, **Show pulls left in the Refinery and Faction Store**
is on by default. Reopen the store after changing it. While enabled, the mod saves local
price and cooldown observations in `science/claims/*.cooldowns.jsonl` beside your settings.
An order alone does not establish a cooldown. The mod also checks the refreshed offer.

### Claim Guard (preview)

Choose your offers in the game's bulk editor. **Confirm** saves your choices for this account and store on this PC.
You still choose when to claim.

- Tap a warning like **Price increased** on an offer to review just that offer beside its card.
  The **Claim Guard** button opens the full list, including offers missing from the store and **Manage Backup**.
- After a pull or a save, Claim Guard checks the offers and quantities in your bulk list.
  While the game checks your list, you can see the names and quantities of saved offers it hasn't found yet.
  You can review verified choices one at a time. Rows still being checked are read-only.
  Replacing the whole list requires a complete match between the game and its saved selections.
- If you already have selections, open **Claim Guard** and choose **Keep My Selections**. **Later** skips
  setup for this store until you restart. Opening a store for the first time won’t save a list for you.
- A check inside the panel means the saved list matches the game. The number counts offers. An offer set to ×3 counts once.
- The store name beside each offer tells you where to find it. If an item is full, you may
  need to use some before you can select the offer again. **Keep for Later** saves the old choice.
- If an exchange drops its grade from the name and the price rises, review the cost and
  improved rewards before you decide. Claim Guard won’t accept that change automatically.
- **Always Keep** adds the selection back and keeps that quantity on future visits, even if the price changes.
  If the bulk list is empty, still loading, or the match is uncertain, you may need to review it yourself.
- When two versions differ by one fixed reward at the same price, open **Rewards changed** to compare them.
  **Always Keep Both ×2** remembers both versions at ×2. If the store switches back, Claim Guard can
  restore the returning version. Existing price limits still apply. A third version needs its own review.
  **Add Once ×2** selects the current version without changing the previous version’s rule.
  **Later** leaves the selection alone. These actions never claim the offer or spend currency.
- Some upgrades keep the same offer name. When Claim Guard can match one replacement with a higher
  price and better rewards, it shows the old and new costs for your saved quantity.
- Open the arrow beside **Always Keep** for two other choices. **At This Price** adds it back and keeps
  it while price and currency match, even if the rewards, tier or research level change.
  **Add Back Once** adds it back this time without setting a rule. If you choose a different version just
  this once, the original keeps its saved quantity and rule. Choosing **Always Keep** or **At This Price**
  for the replacement moves your choice to that version.
- **Always Keep 108** applies to those 108 unchanged selections. The arrow offers the same alternatives
  for the group. **Details** lets you decide one at a time. Changed offers stay separate.
- **Not in store** means your choice stays saved. **Keep for Later** hides it on this PC until the
  offer returns, even after you restart the game. You can check **saved for later** any time without
  bringing the reminder back. Claim Guard still shows replacements that need your approval.
- If the store stops offering a quantity or takes an offer out of bulk selection, **Check Again** looks
  for it again. **Remove** forgets just that saved choice after you confirm.
- **Remove** asks you to confirm before forgetting the choice. **Undo** reverses the last verified
  change while the list still matches. After a single offer closes, open **Claim Guard** in the same
  store to find **Undo**. If other selections are still loading, check for **No Undo** before you decide.
  Edits you confirm in the game take priority.
- For an alert on an offer already selected, **Keep** leaves it selected. **Remember my choice** hides
  that same warning. Removing an already selected offer from this alert has no **Undo**.
  Check unexpected quantities in the game's bulk editor.
- If a save was interrupted, Claim Guard may ask about a missing choice. To keep it, select it in the
  game and press **Confirm**. To stop tracking it, choose **Forget** and confirm. Your other choices stay saved.
- **Manage Backup** lets you save the game's current choices again. Resolve differences first so a missing
  offer can't be erased by mistake. **Mod Settings → Claims & Confirmations → Claim Guard** lets you clear
  saved selections or an older local backup separately. Clearing saved selections also forgets prior removals.
  These files live in `bulk-copies` beside the settings file.
- For troubleshooting, `science/claims` beside your settings keeps the latest catalog, offer changes and
  available claim receipts by account and store. A quoted price does not establish what was spent.

#### Copy selections between installations

1. In the Refinery or Faction Store, open **Claim Guard → Manage Backup → Export**.
   Choose a folder accessible to both installations or copy the dated .snapshot file.
2. In the same store on the other installation, open **Claim Guard → Manage Backup → Import**.
   Both games must use the same in-game account and client version. Windows profiles can differ.
3. Compare **Here** and **In file**. A dash means the offer is absent from that list. Filters only
   change what you see. Choose **Cancel** to leave the list alone, or **Done** if the lists match.
4. Choose **Replace Saved List** and confirm **Replace List** to apply every change. Claim Guard backs
   up the current nonempty list first. The file covers the current in-game selections.
   Offers saved for later on this PC stay saved here.
   Repeat for the other store. Keep rules stay local to each
   installation. Removed choices and changed quantities lose their old rules.

Each export contains the account key, client version, store, time, offer IDs and quantities. Keep it private.
Import and export use the list you saw when you opened the file picker. If that list changes while you
choose a file or folder, start again. The comparison ends when you leave Claim Guard.
To undo a replacement, import the dated backup from `bulk-copies/before-mirror` in the same profile and review it the same way.
If an offer or quantity is unavailable, you can compare the lists. You can replace the list once the game
can verify every offer and quantity.

### Other rewards and interface controls

- The Exocomps search field sits beside **Info** in the title bar, independent of the selected slot.
- Alliance broadcasts ask for confirmation. **Cancel** leaves the draft intact. Regular chat is unchanged.
- Haven building cards show owned shards when known, with the next cost when it matches that building.
  In the Artifact Converter, a small icon on the item shows the result when the game has matching artwork.

- **Follow events on the HUD** is on by default under **Mod Settings → Claims & Confirmations**.
  The tracker starts with the **PhD** style, **Green** skin and **Proportional** progress bars.
  Saved settings take precedence.
  The tracker appears in System, Galaxy, the station interior and exterior, and Haven. It uses the same
  HUD scale as the controls in those views.
  On **Events** or **Season Passes**, choose **Follow Events** or use **Follow** on an active event card.
  On an active event's full details screen, choose **Follow** or **Unfollow** by the title to change
  your pick without leaving the screen. This also works when you open details from the HUD.
  You can follow events with a single milestone, too.
  To track a leaderboard, check **Follow** beside its score or rank, or select it in **Follow Events**.
  **SLB** shows your own standing and **ALB** shows your alliance’s standing.
  **XSLB** and **XALB** are their cross-server equivalents. You can follow each board independently,
  even when the events share a name. **Slim** shows only the place. **Add All** includes leaderboards, while
  **Add All SMS** and **Add All AMS** stay limited to milestones.
  Group cards show how many events you follow, including those hidden by tracker filters.
  When space is tight, claims and milestone progress take priority over the tracked count.
  The HUD can show how many points you need to catch #1 before you open the standings.
  It uses the leader's last known score, so the gap can lag as other players score.
  Opening the standings can refresh the gap.
  In **Cards**, **Bar** shows your progress toward the leader's score when both scores are available.
  A full bar with **Tied** means you have equal points, even if your places differ.
  Normal game updates also refresh progress for followed alliance milestones (**AMS**).
  The tracker never requests score updates on its own.
  On Season Passes, **Add All** includes unfinished scoring tasks and skips the pass reward tracks.
  On **Missions → Daily Goals**, check **Follow** below a goal's points award. The HUD shows that goal's
  progress and time until reset. **Detailed** also shows how much remains. The chest track stays separate.
  Daily Goals are manual picks. **Clear Bulk** keeps them and **Clear All** forgets them.
  **Auto-follow Alliance Tournament task** shows your active task's score and target on the HUD by default.
  The countdown, time filter and sort order use the next task board refresh. If the board's timer is
  unavailable, the score stays visible without a countdown.
  Starting a different task replaces the row. Browsing tasks leaves it alone. If the task is missing after
  login, open **Alliance Tournaments → Alliance Tasks** once. **Clear All** only affects saved picks.
  Under **Tracker style**, **Compact** shows the event type and title above the milestone count,
  points to the next milestone and countdown. **Detailed** uses a taller layout like the Faction Store's Favors
  menu. **Slim** skips the points line to save space.
  **Grouped**, **Cards** and both PhD styles show the earliest deadline first, with one countdown below the events that share it.
  Season Pass tasks (BP) come first within each deadline. In **Grouped**, consecutive rows of the same type
  share a label even across countdowns. **Cards** and both PhD styles start a new panel and label for each deadline.
  In **Bar** mode on **Cards** and both PhD styles, a single milestone has one bar. Events with two to six milestones
  have one segment per milestone. The current segment fills as you score toward the next milestone.
  Longer events keep their exact counts. Daily Goals and Alliance Tournament tasks show one bar and the amount left.
  A new page always starts with a label.
  Solo milestones with the English title prefix `Ticketed Event: ` share a **TICKET** label in place of
  that prefix. They still count as SMS in **Follow Events**.
  Under **Tracker style**, **PhD** and **PhD Classic** use curved panels with a 24-hour time bar.
  Choose **PhD Classic** for the earlier rounded header, narrow stripes, right-aligned ranks and dark countdown.
  Switching to Classic preserves your **Thin** or **Filled** choice for **PhD**.
  Under **Tracker skin**, choose **Default**, **MJ_Hat** (purple), **Green** or **Picard** (slate and red) with any style.
  Older PhD and PhDX skins become **Green**. If you used either skin with **Cards**, your style becomes **PhD**.
  Choose **Cards** and **Green** for the original adjustable layout.
  Open **Tracker appearance → Preview** to try these combinations on sample events. Use the arrows beside
  **Style** and **Skin** to cycle through choices, or click a name to open the list.
  Click the arrow beside the tracker to fold it into a list tab. Its badge shows the total across all pages.
  Click the tab to reopen the same page. You can try this in Preview without changing the HUD.
  Closing the Claim drawer leaves the tracker and its tab alone. Selecting a target keeps your current page
  or folded tab in place by default. To hide it when selecting a target, turn off **Keep tracker visible
  when targeting** in **Claims & Confirmations**. Auto still reserves space above Fleet Commander.
  Open **Pages** in any style to set **Events per HUD page**.
  **Auto** fits the preview pane. On the HUD it fits complete entries above Fleet Commander.
  Choose 1–10 to set a maximum. The preview scales to show your choice, even if fewer entries fit on the HUD.
  Try **Next** on the sample to page through it without changing which events you follow.
  **Next** cycles back to the first page. Both PhD styles keep the count at the top and add **Next** when needed.
  Other styles show **Next button position**. Choose **Top** (the default) or **Bottom** to move the button
  and range together. Switching to either PhD style preserves that choice.
  Existing TOML values still work. Set `ui.event_tracker_rows` to 0 for Auto and `ui.event_tracker_next_position`
  to `"bottom"` or `"top"` for the paging controls.
  In both PhD styles, the bar stays full with 24 hours or more left.
  During the last day, the marker moves left as time runs out. Events with the same deadline share one bar.
  In **PhD**, open **Layout** and choose **Thin** (default) for a stripe beside each type label or **Filled**
  to color the whole type column. Both fit the same number of entries and work with every skin.
  Use **Panel** to adjust opacity and the fading right border. In **PhD** and **PhD Classic**,
  **Background opacity** also controls the elapsed part of the bar between the marker and the timer.
  **Grouped** and **Cards** offer **Text**, **Badge** or **Stripe** (the default) under **Layout**.
  Switching back to those styles restores your layout choices.
  In **Cards** and both PhD styles, open **Progress** and choose **Bar** or **Count** for all events.
  **Count** shows milestones and tasks as fractions, such as 3/4 or 75/125, and hides progress bars.
  Both modes show how much is left for tasks and your rank, score and any known gap for leaderboards.
  Countdown bars stay visible in either mode.
  If Daily Goals and Alliance Tournament both use **Count**, milestones now show numbers too.
  Different task modes, or the old **Fraction** option with task bars, keep their previous display
  until you choose a shared mode and press **Apply**.
  **Bar** reveals **Milestone segments** below the switch. **Count** hides it and remembers your last choice.
  **Equal** gives each milestone the same width.
  **Proportional** sizes each segment by the extra points needed to earn it. Targets of 100, 500 and 1,000
  take 10%, 40% and 50% of the bar. If the costs are missing, disagree or make a segment too small to read,
  that event keeps equal widths.
  With **Cards** selected, use **Layout** to choose a thin **Line** or a full **Band** (the default)
  for the countdown and **Rounded** or **Square** corners. **Panel** includes the border and background opacity.
  Switching apps or clicking outside the preview keeps your draft open. **Apply** updates the HUD.
  **Cancel** or **X** discards the draft.
  With **MJ_Hat** selected, turn off **Skin artwork** in the preview to keep the colors without the portrait.
  Adjust **Tracker background opacity** to see more of the view behind the panel. Text stays bright.
  Turn off **Show tracker border** to hide the outer edge and keep the lines between rows.
  Hold **Alt** on Windows or **Option** on Mac and click a tracker row to open an active leaderboard,
  solo or alliance milestone event, or Season Pass task. For a Daily Goal, this opens **Missions → Daily Goals**
  and scrolls to the goal when the game can locate it in the current list. It leaves **Go** and **Claim** alone.
  On an **AT** row, this opens **Alliance Tournaments → Alliance Tasks** without selecting or starting a task.
  Hold **Ctrl** on Windows or **Command** on Mac and click a tracker row to see the game's scoring
  objectives. A Daily Goal or AT task shows its description and current progress. The tooltip uses text
  available for the current round.
  Press **Shift+T** on the HUD to hide the tracker. Press it again to bring it back.
  Hidden events keep updating and the panel returns on restart. Change the key under
  **Mod Settings → Shortcuts → Interface Controls → Toggle event tracker**.
  **Compact**, **Detailed** and **Slim** show soonest-ending events first, with ties in follow order.
  Turn off **Show events ending soonest first** to use follow order. **Grouped** and **Cards** remember
  this preference for when you switch back. **Maximum days remaining** limits the tracker to events ending within that many days.
  Zero shows all durations. An event enters the window automatically, even if the score hasn't changed.
  **Ready to Claim** stays visible in green when a final reward is available, even outside the window.
  **Compact**, **Detailed**, **Grouped** and **Cards** keep the countdown until scoring ends. If a reward is still
  available, you see **Ready to Claim** without a timer. **Slim** always hides the timer on ready rows.
  **Mod Settings → Diagnostics → Log event milestones** helps investigate stale progress. Turn it on before
  reproducing the problem. With the tracker enabled, the log includes Events visits and how many followed
  alliance milestones and leaderboards the tracker checked and updated. A check can reuse the same
  cached scores. Turn logging off when finished.
  **Mod Settings → Diagnostics → Log event timers** records scoring and schedule expiry for followed
  milestone events in `community_patch.log`. Rewards can stop being claimable before the schedule expires.
  **Auto-hide completed tracked events** hides a round once the game confirms collection. It stays checked
  for the next round. Manage event follows in the drawer and daily follows on their individual rows.
  You can also check **Follow** on a completed task while its event is active. **Add All SMS**, **Add All AMS**
  and **Add All** still skip completed tasks.
  After startup, the tracker waits for the HUD to settle, then looks for your saved picks in the game's data.
  It checks again when a tracked round expires. If a pick is missing, open **Events**, **Season Passes** or
  **Daily Goals**. A returning task needs the same game ID to match your saved choice.
- Skip chest reveals, open bulk gift claims, and leave the section after the supported gift-collection flow.
- Extend Alliance donations and, on Windows, supported tagged chest-purchase sliders.
- Limit Daily Goals **Claim All** to selected Federation, Klingon, or Romulan goals. Its toggle can start enabled each session.
  `ui.daily_bulk_claim_factions` lists the factions; blank means all three, and `none` by itself excludes all of them. Other dailies stay eligible.
- Hide Galaxy or Veil Chat, and player titles under chat names. Set supported HUD buttons to automatic, always shown, or always hidden.
- Open alliance side chat once per login with `ui.auto_open_chat`, and choose its initial width with
  `ui.default_chat_width`. Both preserve the game's behavior by default. These controls are also in Mod Settings → Chat.
  **Streamer Mode → Keep chat closed on login** (`ui.streamer_keep_chat_closed`, on by default) skips automatic
  opening while streaming. You can still open chat manually. Turning on Streamer Mode leaves open chat visible.
- Hide **Exchange All** and its footer in the artifact-shards popup while retaining single exchanges.

The supported HUD buttons are Field Training, Missions, Outposts, and Q Trials.
Other options show the newest Haven help-history entries first, limit ads to the first popup each session, and confirm Discovery prompts.

## Banners and audio

- Hide selected banner types or use the experimental global banner switch.
- Send desktop notifications for selected banners on Windows.
- Play optional victory, defeat, and Armada sounds on Windows and macOS.
- Under **Mod Settings → Notifications → Audio Alerts → Private message**, turn on **Desktop notification**,
  choose a sound, or use both. Both start off. Messages from muted players are skipped. Messages that arrive
  together at login share one alert.
- **Hide Sender** and **Hide Message** start on. Turn either off to show that detail on Windows or Mac.
  Previews can appear on your lock screen and in notification history. Streamer Mode hides both details in
  new notifications without changing your choices.
- Under **Mod Settings → Notifications → Audio Alerts → Wave Defense start**, choose a sound,
  turn on desktop notifications, or use both. Both start off. Joining the queue alone won't trigger the alert.
- In the 2.6 preview, selecting an alert sound auditions it once; **Play** repeats the preview. A chosen custom file previews after it loads.
- Suppress named audio events, or use `All` to block named events that start or resume audio.
- Log audio event names to help build a suppression list.

If a notification's text binding is unavailable, unresolved placeholders remain visible and the mod logs a warning.
The log retains five previous sessions as `.log.1` through `.log.5`.

## Loading screens

Replace the login background with the embedded artwork or a custom image.
Adjust logo scale and show rotating mod tips.
Transitions can reuse the artwork or use a black background with logos.

## Local export

Use `[local_export]` in your settings TOML to give a local reader access to battle journals and account progress.
All three export switches default to `false`. They use the existing `syncpatches` hooks and need no web sync target or token.

| Setting | Files |
| --- | --- |
| `battlelogs` | Downloads journals from the game server as it reports recent and new battles. Saves each one in `battles/<id>.json` using [sudo’s v4 format](https://github.com/Guffawaffle/stfc-mod/pull/626). |
| `battle_limit` | Keeps the newest 300 local battle files by default, ordered by journal ID. Accepts an integer from 1 to 10,000. |
| `chests` | With `battlelogs`, adds matching inventory items to the battle’s `inventory_chests` by `refId`. A late match updates the same file. |
| `account` | Replaces `account.json` after the main login records arrive and checks for changes about every two seconds. |

Set `folder` to choose where the mod writes all local exports. This example enables battles and account updates on Windows.

```toml
[local_export]
folder = 'D:\STFC\PhD'
battlelogs = true
battle_limit = 300
chests = true
account = true
```

On macOS, use a path such as `'/Users/alex/Documents/STFC/PhD'`. A relative path such as
`'PhD/live'` starts beside the active settings file. An omitted or empty `folder` uses `exports` there.
The mod creates a separate subfolder for each profile and account pair. Point your reader at that subfolder.
Changing the folder or turning off export leaves existing files in place. Recent battles can appear again in
the new location.

While battle export is on, the mod removes older journals above the limit on startup, on settings reload
and after saving a new battle. Copy any battles you want to keep elsewhere before lowering the limit.
Raising it lets the archive grow as you play. The game controls how much history is available to download.
An invalid limit pauses local battle export until corrected. Account updates continue independently.

Chest details are available only when the game shows the mod the unclaimed chest. Unmatched observations
stay in memory for the current session. Readers need only the battle file, including for late matches.

Choose a private location and share only the intended subfolder with a trusted reader. Battle reports can
identify other players, and your account file contains progression and inventory.

**Reading the first account snapshot.** The game loads some account details after login.
`loyalty[].emerald_chain` can show `0` while alliance data is still loading, even when the Syndicate level
is correct. If you already have an Emerald Chain level, open Emerald Chain in the game and check
`account.json` again after a few seconds. The exporter refreshes the file when the game supplies the tier.

Fleet Commander skills can also arrive after the first snapshot. Each `fleet_commanders` row pairs a commander
`id` with a selected `skill`. The `enabled` flag indicates whether that commander is currently slotted.
Swapping commanders can change several flags at once. Compare snapshots from the same time using both
`id` and `skill` to match rows.

Readers should scan on startup, watch for new or replaced JSON files and ignore temporary files.
Use a lossless JSON parser for numeric IDs in `account.json`. Rounding to floating point can make distinct
ship or Haven building IDs look identical. In protobuf battle journals,
64-bit IDs are strings. The feed updates as the game supplies data. It has no live ship positions.

## Data sync

Sync selected data to STFC Data, Spock's Club, Next Spock's Club, or custom endpoints.
Each target has its own options and access token.

| Category | Data |
| --- | --- |
| Progress | Research, buffs, traits, jobs, and missions |
| Assets | Buildings, inventory, resources, officers, ships, Forbidden Tech, and slots |
| Haven | Owned building pieces and map buildings, with status and position. Maps identified as another player's are ignored. |
| Battles | Up to 300 recent battle journals per session |
| Store | Faction store offers: favor level prices, requirements and remaining purchases. Off unless a target sets `store_offers`. |
| Store bundles and orders | Opt in to bundle snapshots from Refinery and Alliance Games with `store_bundles`, or refining order history with `store_orders`. Order prices are inferred from matching offers in a received bundle snapshot. |
| Mission requirements | `mission_requirements` sends mission acceptance requirements the client receives. Off by default. |
| Alliance and territories | `alliance` sends your own alliance's league and level. `territories` sends territories controlled by your own alliance. Both are off by default. |
| Profile | Your own level, XP, Power and Haven unlock. Other players' records are never sent. Off unless a target sets `profile`. |

Failed uploads retry with the latest observed values.
Target changes apply on reload. Cached categories can send a fresh snapshot then. Newly enabled categories may need the next game response.
Unacknowledged battle journals can replay after a restart or login. Acknowledgements are remembered per profile and destination.
Proxy, certificate verification, name-cache, and diagnostic options are in the settings example.

## Troubleshoot a feature that stops responding

If the problem starts at launch, check **Mod Settings → Diagnostics → Log hook failures at startup**.
It defaults to on. If you had it off, turn it on and restart to capture failure details in `community_patch.log`.

If the feature stops working during play, compare two snapshots before restarting.

1. Turn on **Diagnostics → Monitor hook activity**.
2. Use the feature, then select **Dump hook activity now**. Repeat both steps when the feature stops responding.
3. Save `community_patch.log` with the time, screen and action you tried. Turn monitoring off to clear the counters.

Look for `[HookHealth]` in the log. Each dump lists selected hooks, how often they ran and roughly how long ago
they last ran. With monitoring off, a dump only shows installation status. Dumps need info logging or more detail.
The toggle is live and defaults off (`diagnostics.hook_activity`). Counts cover frame updates, camera movement,
system changes, fleet events, label updates, ship tile clicks and fleet state changes handled by the queue guard.

Warnings need a working baseline. Use the feature while the map has focus. Changing views, losing focus or a long
pause resets that baseline. System-change checks also need the system ship counter enabled. After at least 30 seconds
of silence during related activity, the monitor can report a suspected gap. It logs when callbacks resume.

Quiet ship clicks and queue events are normal. If frame and camera updates stop together, automatic checks stop too.
An unsampled hit shows as `pending`. After a sampling gap its timing can be `unknown`. A callback can still run
even if the feature doesn't work as expected.

## Compatibility switches

During an in-process game restart, the mod pauses frame work and shortcuts, discards session-owned UI requests,
and waits for the game's screen transition to settle for three seconds before resuming. The game continues updating
throughout. The log records these steps under `[Reload]`; this does not repair a failed connection or asset download.

`[patches]` keys disable hook groups in every build. Changes require a restart.
Use them to isolate a broken hook or a conflict with another mod.
Normal feature settings remain separate and can change during play.

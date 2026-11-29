# Profiles

Normal downstream Pre and Release installers include Profiles and its matching
helper. On Mac, install the DMG app in Applications and use **Profiles** or the
arrow beside the launch button. Ordinary launch keeps your existing login and
settings. The Windows Profiles ZIP includes the CLI; the standard DLL-only ZIP
remains available for ordinary installs and existing updaters.

On Mac, the launch button names the selected target, including **Default** for your existing login (or its custom
launcher name). Use the black arrow beside it to choose another profile; the whole arrow section opens the menu.
**Mod settings → Open TOML** and **Open Config Folder** use that selection.
**View → View Mod Folder** opens the same folder. Named profiles use their own
`config.toml`. Ordinary play uses `community_patch_settings.toml`.

For a normal downstream DEV release, use its **stfc-community-mod-installer.dmg** on Mac.
Open it and drag the app to Applications, keeping your ordinary launcher available.
The DEV app includes AAI, Profiles and the matching helper; open **Profiles…** to test accounts.
See [DEV releases](development-releases.md) for the complete package contents.

Profiles-enabled packages combine downstream mod code with the pinned Profiles component and its matching
helper. Standalone CI previews include `manifest.json` with source and file hashes. Normal DEV releases
include AAI and publish `dev-release.json` plus `SHA256SUMS` alongside their download assets.
These test builds do not establish that every game subsystem is isolated. PlayerPrefs and the normal sign-in browser are
separated; shared game caches and other SDK storage are outside that guarantee. The opt-in Incognito test below shares
the browser's private session and does not provide per-profile browser isolation.

Start with two new test profiles. Importing an existing Windows user's saved login is a separate feature and
is not needed for these checks. Keep this package's runtime and helper together.

## Windows

Quit games using the installation you intend to test. Preserve its existing `version.dll` somewhere outside
the game directory, then place this package's `version.dll` beside `prime.exe`. Keep `stfc-profiles.exe` in
the extracted package. Use a game installation supported by the downstream mod. Standalone CI previews
contain the core mod without AAI; normal DEV packages include AAI and UI Lab.

In PowerShell, replace the two paths below. The helper creates immutable IDs; a profile name is not a launch ID.

```powershell
$game = 'C:\Games\Star Trek Fleet Command\default\game'
$cli = 'C:\path\to\extracted-preview\stfc-profiles.exe'
$a = (& $cli create 'Net test A' --game $game --json | ConvertFrom-Json).profile
$b = (& $cli create 'Net test B' --game $game --json | ConvertFrom-Json).profile
& $cli list --json
& $cli launch --profile $a.id --game $game --json
& $cli launch --profile $b.id --game $game --json
& $cli sessions --json
```

Stop if a command reports an error. `readiness: ready` confirms runtime admission, not which game account
is signed in. The helper handles launch coordination, per-profile Unity logs and readiness reporting.

Once a profile exists, a launcher can invoke the game directly with the supporting mod installed:

```powershell
Start-Process -FilePath (Join-Path $game 'prime.exe') -WorkingDirectory $game -ArgumentList @(
  '-stfc-profile', $a.id, '-logFile', ('"' + (Join-Path $a.directory 'logs\Player.log') + '"')
)
```

Do not run this second launch while that same profile is already open. Direct flags use the same admission
and isolation rules but do not give a launcher the helper's structured readiness reply.

## Mac

Use the complete app, which supports Intel and Apple Silicon on macOS 14.6 or newer.
Normal Pre and Release installers use Developer ID signing and notarization. Raw CI and DEV previews
are signed ad hoc and are not notarized; macOS may require explicit approval to open those test apps.
Keep your ordinary launcher available so you can return to it afterward.

Open the preview launcher and choose **Profiles** below the launch button or in the View menu (Command–Shift–P). Choose
the exact `Star Trek Fleet Command.app` to test, create `Net test A` and `Net test B`, then use **Launch
Profile** for each. The helper, runtime and browser guardian are bundled; Terminal is optional. Normal
**Launch Default** continues to launch ordinary play when **Default** is selected in the launch dropdown.
Choose **Rename ordinary game…** from that dropdown or **Mod settings** to give your existing login a
recognizable launcher name. The name is saved between launches; leave it blank to restore the default.

Drag the launcher's window edges to resize it. It starts at 560 × 520 and can shrink to 360 × 360;
controls stack and the middle section scrolls when needed, while the version stays visible below.

Install Chrome or Edge in `/Applications` for profile sign-in. The first launch asks which browser to use and highlights
your macOS default when it is supported. If your default is another browser, choose an installed Chrome or Edge;
the launcher does not silently switch browsers. It remembers the choice for that game profile. Use
**Profiles → Sign-in Browser…** to change it before the next launch. Normal sign-in uses separate storage for each
profile and browser, preserving any older sign-in folder.

To compare private-window login, select **Try Incognito / InPrivate (experimental)** in that dialog on a test profile.
This opens the chosen browser's usual private session. Other private windows can share its login; game profiles still
keep their separate saved game login and settings. Check that the chosen account returns to the intended game, repeat
with another test profile and an already-open private window, then restart the games in reverse order. Report any wrong
account or failed return. Switch the option off to return to separate browser storage on the next launch.

Finder's ordinary `.DS_Store` files no longer produce invalid-profile-ID warnings. Other catalog issues appear separately
from operation failures, with the affected entry named; valid profiles remain usable.

Use **Archive Profile…** to remove a profile from quick launch while keeping its saved login, browser data, settings
and logs. Choose **Archived profiles** to restore it. **Delete Permanently…** requires typing the displayed profile
name and removes the archived profile's local data. Quit that profile's game and isolated sign-in browser before
archiving, restoring or deleting it; the helper checks whether its files are still in use.

**Open Profile Folder** refreshes a readable `Profile - NAME.txt` label before opening Finder. New profiles and profile
renames also update that label. The immutable folder ID and `metadata.json` remain authoritative; the label is a
convenience for recognizing the folder. `config.toml` and `runtime.toml` keep their filenames and show the admitted
profile's name and ID in advisory comments. The mod's startup log identifies that same profile. These names identify
the local launch profile, not an authenticated game account.

If a launch reports a process-inspection error, expand **Diagnostic details** and use **Copy details**. The details
identify the startup step, process and macOS inspection results. A successful retry does not explain the initial
failure; include whether a game window appeared when reporting it. The launcher does not retry or treat an
uninspectable process as safely stopped.
If the game exits before it can return a diagnostic response, the same process details are retained in the Mac
system log under `stfc-community-mod`. Console can show those early startup messages.

If the game needs loader entitlements, the launcher uses its normal authorization flow to prepare
the selected app. Quit games using that installation before allowing it to change the game signature or update.

For another launcher's integration, the same helper accepts JSON commands. No shell parsing is required;
pass each argument separately. For a manual Terminal check:

```bash
contents='/Applications/STFC Community Mod.app/Contents'
game='/path/to/Star Trek Fleet Command.app/Contents/MacOS'
"$contents/stfc-profiles" create 'Net test A' --game "$game" --json
"$contents/stfc-profiles" list --json
# Replace PROFILE_ID with the immutable ID returned above.
"$contents/stfc-profiles" launch --profile PROFILE_ID --game "$game" \
  --runtime "$contents/libstfc-community-mod.dylib" --json
"$contents/stfc-profiles" sessions --json
```

Keep `stfc-profiles` immediately beside `libstfc-community-mod.dylib`, including when embedding them in another
app. The game uses that helper for isolated browser handoff. A launcher that also updates or re-signs the game
must hold the Profiles installation update lease in the process performing the writes; a CLI pre-check alone
does not reserve the installation. See the pinned component's C API for that lease.

## Check separation

1. Sign profile A and B into distinct test accounts. Verify the account and server in each game window and
   verify the browser sign-in returns to its intended game. Both profiles should remain usable concurrently.
2. Choose distinguishable local settings and bookmarks in each. Switch between windows and confirm they
   remain separate. Account-backed changes alone do not prove local storage isolation.
3. Try launching the same profile again. It must refuse a second session instead of opening ordinary play.
4. Quit both games and their isolated sign-in browser windows. Restart B, then A; verify each retains its own
   account and local state. Also check your ordinary game setup is unchanged.

On Mac, also check your ordinary launch from the preview launcher. Launch and update operations must refuse
overlap on the same installation, including from another preview launcher window. Leave that update check
pending if no game update is available; do not force an update to test it.

On failure, record the package manifest, OS/architecture, game version, command/error or panel message,
and which profile/game/browser was open. Logs can contain account information: share only redacted excerpts.
Use **Open Profile Folder** on Mac, or `directory` from the helper's list on Windows, to locate profile logs.
Do not remove catalog files or use `--root` to work around a failed live launch.

## Build selection

Profiles support is an explicit `-Dprofiles=true` build option. Normal DEV packages select it alongside AAI;
ordinary core/release builds keep their existing selection. This separate CI preview includes the downstream core without AAI.
The Mac app retains the downstream version/channel display and ordinary launch path.

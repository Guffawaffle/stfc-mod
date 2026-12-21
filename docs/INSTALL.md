# Install the mod

Download the [latest signed fork release](https://github.com/Guffawaffle/stfc-mod/releases/latest).
Expand **Assets** to see the files. Versioned and unversioned ZIPs contain the same files.

If a game update breaks the release, check **#info** in the
[STFC Community Mod Discord](https://discord.gg/PrpHgs7Vjs) for a hotfix.

Choose your platform: [Windows](#install-on-windows), [macOS](#install-on-macos), or [Wine](#install-under-wine).

## Install on Windows

Close the game before you replace an existing mod.

1. Download `stfc-community-mod.zip` and extract `version.dll`.
2. Open the game folder that contains `prime.exe`.
3. Put `version.dll` beside `prime.exe`.
4. Start the game. A loaded mod creates `community_patch.log`, a settings file if one is missing,
   and the **STFC Profiles**, **Update STFC Mod** and **Recover STFC Mod** shortcuts beside `prime.exe`.
5. To change the defaults, follow [Change settings](#change-settings).

The usual game folder is:

```text
C:\Games\Star Trek Fleet Command\Star Trek Fleet Command\default\game
```

If your game is elsewhere, use [Find the Windows game folder](#find-the-windows-game-folder).
Keep `version.dll` out of the official launcher's folder. A DLL there can stop the launcher and game updates from working.

To verify an attested download, see [Windows DLL verification](WINDOWS_DLL_PROVENANCE.md).
For signed reinstall, release selection, hidden-window recovery and commands,
see [Update and repair](UPDATE_REPAIR.md).

### Choose a Windows profile

Start the game normally once after installing, then open **STFC Profiles.lnk** in
the game folder. Choose **Default (existing setup)** for your ordinary Windows
login and settings, or choose a named profile and press **Play**. The picker also
creates and renames profiles. It does not launch a game until you choose Play.

Profiles support and the picker are included in `version.dll`; no additional
launcher download is needed. The separate Profiles CLI package is optional.
Running named profiles are marked, and their status updates automatically when
the game closes. Named game windows show the profile name.

Supported in-game updates refresh the shortcuts beside the game. Normal startup
also retries shortcut setup. A copied shortcut for an older mod version may
refuse to open; use the refreshed game-folder link. Existing unrelated shortcuts
are preserved. See [Profiles and shared sessions](PROFILES_LAUNCHER.md) for details.

## Install on macOS

Current source builds require **macOS 14.6 or later**.
Check the requirements of the release you download.

1. Download `stfc-community-mod-installer.dmg`.
2. Open the DMG and drag **STFC Community Mod** to **Applications**.
3. Open **STFC Community Mod**. If macOS blocks the app, use **System Settings > Privacy & Security > Open Anyway**.
4. Start the game from this launcher. If prompted, let it re-sign the game to add the entitlements needed by the mod.
5. To change the defaults, follow [Change settings](#change-settings).

Use the Community Mod launcher each time. Starting the game from the official launcher does not load the mod.
A game update can remove the required entitlements, so the Community Mod launcher may ask to re-sign it again.

## Install under Wine

Use the Windows ZIP and place `version.dll` beside `prime.exe`. Launch the game normally.
The mod automatically disables STFC Profiles when it detects Wine, including Wine-based Proton runners.
No settings change is needed. Existing profiles stay on disk. A named profile shortcut cannot switch you
to the ordinary account, so launch without `-stfc-profile` and avoid shortcuts left by older versions.

**Mod Settings > Updates** still checks for releases. Choose **View release**, close the game and
replace `version.dll` manually. Update & repair, restore and managed restart depend on Profiles.

The game folder is inside your Wine prefix, usually at:

```text
drive_c/Games/Star Trek Fleet Command/Star Trek Fleet Command/default/game
```

Set the `version` DLL override to **native, then builtin** in `winecfg` or your launcher's runner settings.
You can also set this environment variable before launch:

```sh
export WINEDLLOVERRIDES="version.dll=n,b"
```

## Change settings

Edit **`community_patch_settings.toml`**. The other files are outputs.

| File | Purpose |
| --- | --- |
| `community_patch_settings.toml` | Your settings. Missing keys use defaults. |
| `community_patch_runtime.vars` | Parsed values, including defaults. Edits here have no effect. |
| `community_patch.log` | Startup, settings errors, and diagnostics. |

By default, these files are beside `prime.exe` on Windows and Wine.
On macOS, they are in:

```text
~/Library/Preferences/com.stfcmod.startrekpatch
```

For commented settings, copy an example to that folder and name it `community_patch_settings.toml`.
Back up an existing settings file before replacing it.

| Language | Example |
| --- | --- |
| English | [Current settings reference](configuration/example_community_patch_settings_en.toml) |
| German | [German example](configuration/example_community_patch_settings_de.toml) |
| French | [French example](configuration/example_community_patch_settings_fr.toml) |
| Dutch | [Dutch example](configuration/example_community_patch_settings_nl.toml) |

The English example tracks the current code. Translations can lag behind.

Settings reload after you save the file. To reload manually, press `CTRL-SHIFT-F6`.
Changes under `[patches]` require a game restart.
Mod Settings and supported adjustment shortcuts use the current saving mode.
Session-only mode keeps new edits in memory; switching back to saving applies
only to later edits. Manual TOML edits still reload in either mode.

## Updating and recovery

Check for mod updates under **Settings → Mod Settings → Updates** on Windows
or **Profiles → Mod** in the Mac launcher. Checks follow stable releases by
default. Enable **Include pre-release** in the game or select **Pre-release**
under **Automatic updates** on Mac to also check for newer previews.
Ordinary checks never offer a downgrade.

Existing 2.6.x installations receive the **2.6.2 updater fix** first. Install it
through **Check → Download → Restart**, then check again for 2.7.0 or later.
While still on 2.6.x, close other game windows using that installation before
restarting. No manual DLL replacement is needed for this upgrade.

On Windows, choose **Download**, then **Restart** once a supported signed package
is verified, and confirm the update. If this is the only running session and
uses the ordinary login, no extra session review is needed when automatic
reopening is supported. Otherwise a preview lists the ordinary and named
sessions using that installation. Review whether
to reopen them, then confirm; cancellation leaves them running. The mod closes
those games normally, updates the shared DLL once, and reopens only the captured
sessions if selected. A refused close blocks installation. A new or changed
session set requires review rather than silently closing additional games.
Versions 2.7.0 through 2.8.0 always use the session preview.

**More options → Restart open games → Show games** opens the session preview
without installing an update. If a game stays open after you confirm, see
[Windows close diagnostics](UPDATE_REPAIR.md#windows-close-diagnostics).

On Mac, download and verify
the complete signed launcher, quit all copies of STFC, install, then reopen the
launcher. Checks and downloads offer **Cancel transfer** until verification
starts. The game updater remains a separate control.

Automatic checks are optional. You choose when to download and install.
Showing prereleases in the version list affects only that list.

In **Mod**, choose a saved version to restore a verified backup.
On Mac, **Installation details** shows the latest backup. A successful
install or restore moves [older verified backups](UPDATE_REPAIR.md#macos)
for this launcher to the Trash.
Windows also creates **Recover STFC
Mod.lnk** beside `prime.exe`: close all game sessions, open it, and restore a
verified backup without starting the game. After a refusal, fix the reported
issue and choose **Check again** to revalidate. It does not relaunch the game for
you. If a verified restore is unavailable, reinstall an official download using
the platform steps above. Keep your existing profile folders and TOML files.

The new package's Profiles source revision does not have to match the installed
version. Package bytes, publisher, product, platform and version are still
verified. Mac replaces its bundled component with the complete app and checks
each retained app against its own verified receipt. DEV builds remain manual
installs. The Windows single-DLL manual download remains supported.
Interruption and power-loss recovery are still being qualified;
atomic replacement alone does not guarantee usable restore history.
Mac update and restore still need a player check. Restore between two different
published releases is also awaiting verification.

## Fix installation problems

Start with the log and runtime values.

| Problem | Check |
| --- | --- |
| No mod log on Windows | Put `version.dll` beside the running game's `prime.exe`. Check **Properties > General > Unblock** on the DLL. |
| Mod does not load on macOS | Start the game through **STFC Community Mod** and accept its entitlement repair prompt. |
| Mod does not load under Wine | Set the `version` DLL override to `n,b`. |
| A setting has no effect | Check its section, spelling, and value type. Compare `community_patch_runtime.vars` and read the log for parse errors. |

### Find the Windows game folder

1. Start the game and open **Task Manager**.
2. Find the game process. Expand its group if needed.
3. Right-click `prime.exe` and choose **Open file location**.
4. Check that the folder contains `prime.exe`, then close the game before installing the DLL.

### Open the macOS settings folder

In Finder, press `Command-Shift-G` and enter:

```text
~/Library/Preferences/com.stfcmod.startrekpatch
```

This works even when Finder hides `Library`.

### Find a missing game on macOS

If Quick Launch says **Game unavailable**, open **Profiles → Play** and select
the affected profile. If you see **Missing game**, restore the app to its
original location and choose **Refresh**. Otherwise install or repair the game
in Xsolla and choose **Refresh**.
For **Default**, you can also [return to the Xsolla game](PROFILES_LAUNCHER.md#game-apps-on-macos).

For **Game build unknown** or **Game not installed**, check the managed game
in Xsolla and repair it there if needed, then reopen the mod launcher.

For further help, use the [Discord server](https://discord.gg/PrpHgs7Vjs).

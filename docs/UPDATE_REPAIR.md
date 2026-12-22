# Update and repair the mod

These controls manage **Guffawaffle's unofficial fork**. They do not update the
official STFC client. Profiles, account data and settings stay outside mod
replacement.

## Windows

Under [Wine](INSTALL.md#install-under-wine), use **View release** and update manually.
The following installation and recovery controls require native Windows.

After normal startup, open **STFC Profiles.lnk** beside `prime.exe` and choose
**Mod**. **Update STFC Mod.lnk**, **Recover STFC Mod.lnk** and the in-game
**Mod Settings > Updates > More options > Update & repair** action all open
the same tab. Your games keep running while you browse versions. The shortcuts
use a retained copy of `version.dll` and need no separate launcher download.

The view inspects the actual DLL, its hash and publisher, and available local
history. A missing, stale or damaged recovery record does not prevent an
explicit signed reinstall. Unrecognized current bytes are preserved as evidence
and are never offered as a trusted restore package.
An intact signed Profiles helper can also open its Mod tab without that cache
record; launching profiles still checks the installed runtime independently.

Choose one of the five most recently published stable releases, or the current
recommendation. **Include prereleases** is off by default. Enable it to include
published and saved pre-releases in the picker. Automatic updates keep their
current channel. Changing the filter clears the previous selection.
The launcher only marks a stable release **Recommended** starting at v2.9.0,
the first version with these controls. Older signed versions can still be
chosen for repair or rollback. The confirmation explains that they use older
launcher controls. Known updater issues appear below the selected version
and in **Installation details**. The action changes between **Install**, **Update**,
**Reinstall** and **Install older version** to match the selected release. Every selected package still requires
its release manifest, SHA-256, publisher, source and version checks before any
game closes.

Choose **Release notes** to read the selected release's published notes.
The button is unavailable for local backups or releases without notes.
**Installation details** opens the full report, including errors you can copy.
Each opens in the same window. Use **Back to Mod** to return to your selection.

After download and verification, review the ordinary and named sessions that
will close. The coordinator rechecks the installation and session set, requests
normal closure, then installs once under exclusive access. It reopens only the
captured sessions when that release supports reopening. A refused close prevents
installation. Cancellation before commit keeps the installed files. If some games
didn't reopen, Mod shows how many are running and offers **Reopen games**. The
review checks again and leaves already running games open.

The Play and Mod tabs share a fixed window. The current status and any action
you need to take stay on Mod. Profile launches and catalog changes remain
separate from installation maintenance.
After replacing the DLL, reopen the refreshed Profiles shortcut before launching
another profile through that window.

The release picker also lists versions marked **Backup on this PC**. Select one
and choose **Install backup**. These work offline and
remain discoverable from retained transaction metadata when the active recovery
record is missing, damaged or stale. Every choice rechecks its signed publisher,
source, version and bytes, plus the actual installed DLL and physical game
folder. A same-version reinstall keeps the last distinct verified backup.

Shortcuts to an older intact signed DLL can still be refreshed when that DLL's
helper record is missing or unreadable.
Choose **Fix shortcuts** if an older shortcut's cached worker has disappeared.
This explicit action preserves existing generated links and rebuilds them from
the current signed DLL. It can also rebuild a missing or damaged derived worker
cache. Custom shortcuts and links for another installation are kept.

Use the repair action on **Play** if a saved profile is missing or won't open.
You can check your profile, saved settings or an unfinished game-client update
even when the profile list is unavailable. You'll review each repair before it runs.

### Show a hidden window

Open the shortcut again. An existing repair or session-review window is reused,
restored from minimization, and fitted onto an available monitor. Opening it
does not authorize an install. An in-game update waiting for confirmation offers
**Show window** instead of remaining at generic **Preparing**.

Windows may decline foreground focus; check the taskbar for the restored window.
Older helpers that predate this reveal protocol cannot be upgraded in memory by
these commands. A manual DLL installation may be needed to acquire the fix.

### Commands

From Command Prompt in the game folder:

```bat
rundll32.exe ".\version.dll",STFCModMaintenanceV1 --status --json
rundll32.exe ".\version.dll",STFCModMaintenanceV1 --check --json
rundll32.exe ".\version.dll",STFCModMaintenanceV1 --releases --json
rundll32.exe ".\version.dll",STFCModMaintenanceV1 --releases --include-prereleases --json
rundll32.exe ".\version.dll",STFCModMaintenanceV1 --backups --json
rundll32.exe ".\version.dll",STFCModMaintenanceV1 --show
rundll32.exe ".\version.dll",STFCModMaintenanceV1 --update
rundll32.exe ".\version.dll",STFCModMaintenanceV1 --reinstall v2.8.0
rundll32.exe ".\version.dll",STFCModMaintenanceV1 --repair-shortcuts --confirm
rundll32.exe ".\version.dll",STFCModMaintenanceV1 --profiles-repair
```

`--update` installs only a newer recommendation. `--reinstall` explicitly selects
one of the listed published releases, including the same or an older version.
An explicit RC tag, such as `--reinstall v2.9.0-rc.1`, selects that prerelease's
own channel. Development builds and drafts are not release choices.
Both retain the graphical session confirmation. An installed-DLL install command
starts the retained worker and returns `started: true, installed: false`; the
worker waits for that original host to exit, verifies the release and reports
the final result in its review flow. This releases the installed DLL's image
mapping before replacement. Without arguments, the command
opens Update & repair. `--resume` shows an active operation or opens fresh
inspection; it never replays an old shutdown plan as authority.

`--backups` lists verified retained local packages without network access.
Use `--restore-backup ID`, copying the exact `identity` from that fresh list, to
select one through normal session review. A changed backup or installed DLL
invalidates that selection. `--repair-shortcuts` requires `--confirm`; it repairs
generated links without closing games or replacing the installed DLL.
`--profiles-repair` opens the shared profile-data recovery inspection.

Use an absolute DLL path in the Windows Run box. With no console, read-only
results appear in a dialog. If the installed DLL is missing or cannot load, use
the generated shortcut to its retained copy instead of the installed-DLL command.

### Windows close diagnostics

If an update reports **Some games are still running**, exit the listed games
normally. If the update has already stopped, refresh the Mod tab and retry.
**Fix shortcuts** can rebuild launcher links and their cached worker. It
cannot close a running game or replace the installed mod DLL.

The installed updater handles shutdown. Once a version with these diagnostics
is installed, a confirmed update or restart tries to record the close attempt
in `%LOCALAPPDATA%\STFC Profiles\session-close.log`. An older updater cannot log
the attempt to install this version. To check without installing another update,
use **Mod Settings → Updates → More options → Restart open games → Show games**.
Review the list first. Confirming asks the listed games to close and restart.

For support, share only the lines around the failed attempt for the PID shown
in the session list. They distinguish a missing eligible window, a Windows
error sending the request and a game that remained open after the request.
Window titles, paths, profile names and launch arguments are omitted.

## macOS

In **Profiles → Mod**, choose a version. In the standalone update panel,
expand **More options** to reach the same picker. **Release notes** opens
the selected release's notes when available. **Installation details** shows
the latest backup, diagnostics and a link to official downloads. Use **Back to Mod**
to return to the same selection. The same signed/notarized
package engine handles ordinary updates, same-version reinstalls and explicitly
selected older releases. Normal update checks still never offer a downgrade.
**Include prereleases in this list** shows published and saved RCs and is
off by default. **Check for updates** still follows the channel under **Automatic updates**.
Changing the list filter
clears the previous choice and any prepared replacement.
You can browse and download while playing. Installing or restoring replaces
the launcher shared by all profiles, so quit every running copy of STFC first.
The launcher leaves Mac game sessions open for you to close.

After installation or restore, choose **Reopen launcher** once. The current
launcher starts the installed copy as it quits. If the launcher reports
another copy is open, quit the other copy first. If the launcher closes and no new
window appears, open **STFC Community Mod** from Finder.

If the launcher can’t check a download, open **Installation details** and
choose **Copy support details**. The report names the failed step, the launcher
and target versions, and any available error code. It omits local paths,
download links and the full technical message. The launcher keeps the most
recent failed check on this Mac across restarts and manual installations.
**Saved history** includes the date of the failure and the versions involved,
even when you copy the report. A successful in-app installation or restore
clears that saved failure. Checking or downloading a version keeps it available.

To repeat just the check, select the published version you already have and
click **Download version**. Stop at **Ready to install** or **Quit all copies
of STFC**. You can close the launcher without choosing **Reinstall**.
If the launcher can’t confirm the disk image was
ejected, it keeps the working files and shows their location in the current
technical details.

**Latest backup** offers one verified launcher for offline restore. After an
update, downgrade or restore, this is the launcher you just replaced. Reinstalling
the same version keeps the last distinct verified backup when available. If the
record is missing or stale, the launcher checks the saved apps directly, starting
with the newest recovery folder.

Moving the game or renaming the folder that contains the launcher can hide a
backup from **Latest backup**. The launcher leaves that copy on disk when it
cannot confirm which installation it belongs to. If you need to restore it,
return the game and launcher to their original locations before checking again.

After a successful install or restore, the launcher moves older verified backups
for this installation to the Mac Trash. You can recover them there until you
empty it. Folders with extra files, uncertain ownership or an app still in use
stay in place. This includes older backups without a matching record inside
their folder. A repair can leave an extra copy until a later successful update
because the old launcher is still running.

An explicit reinstall or local restore can repair damaged launcher resources
when the running host can still authenticate its pinned publisher. The launcher
checks the replacement's signature, notarization and contents and preserves the
damaged copy.

The launcher's executable also accepts:

```sh
"/Applications/STFC Community Mod.app/Contents/MacOS/macOSLauncher" \
  --mod-maintenance --status --game "/path/to/Star Trek Fleet Command.app" --json
```

Replace `--status` with `--check`, `--releases`, `--update`, or
`--reinstall v2.8.0`. Update and reinstall prepare and verify the package, then
open the existing panel for explicit installation confirmation. The selected
game is explicit; the launcher replacement target remains the running launcher.
Use `--releases --include-prereleases` to list RC choices, or an explicit
`--reinstall v2.9.0-rc.1` for that published RC. The additional listing flag is
only valid with `--releases`.

Older launchers without prerelease selection need an initial manual installation
of the signed preview DMG. Publishing a prerelease tag alone does not make it
appear in those older launchers. See [preview testing](PREVIEW_TESTING.md) for
the test sequence and useful observations to report.

## Interrupted work and limits

Recovery history describes what was attempted; actual signed files establish
what is installed. Fresh inspection reconciles retained transaction evidence
with disk contents. An old journal grants no permission to close games or
overwrite a replacement installed afterward. Retained backups and evidence are
kept when an operation cannot finish safely.

Release discovery searches up to 1,000 recent entries, including prereleases,
within an 8 MiB metadata limit, then selects the five most recently published
releases matching the selected filter. Stable is the default; RCs require the
explicit prerelease choice. If the list is incomplete or offline, check the
status in **Mod** and open **Installation details**. **Refresh** retries
discovery without changing the installed files.

The Windows single-DLL design still requires one intact, loadable installed or
retained worker and its native dependencies. It cannot repair every copy of
itself or a damaged game installation. The Mac launcher likewise cannot repair
a completely missing or unloadable copy of itself through that missing copy.
Use a manually downloaded signed package in those cases.

Automatic continuation after process death or power loss is not claimed. Resume
starts with observation and fresh admission; arbitrary old session plans are
never replayed. Windows **Repair profile data** can review an authenticated
interrupted reopen group and explicitly reopen its stopped members. Existing
games remain running, and the saved group grants no shutdown permission.
Profiles **Repair** also inspects interrupted catalog writes, retained entries,
preference backups and official-game update journals. Native fixtures, platform builds and player tests establish
different evidence and must remain attached to the exact candidate tested.

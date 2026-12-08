# Update and repair the mod

These controls manage **Guffawaffle's unofficial fork**. They do not update the
official STFC client. Profiles, account data and settings stay outside mod
replacement.

## Windows

After normal startup, open **Update STFC Mod.lnk** beside `prime.exe`, or choose
**Mod Settings > Updates > More options > Update & repair**. **Recover STFC
Mod.lnk** opens the same repair view in builds with these controls. The **Mod**
tab in **STFC Profiles** contains the same release picker, install controls and
verified-backup restore. No separate launcher download is needed: the shortcuts
use a retained copy of `version.dll`
through Windows' system DLL host.

The view inspects the actual DLL, its hash and publisher, and available local
history. A missing, stale or damaged recovery record does not prevent an
explicit signed reinstall. Unrecognized current bytes are preserved as evidence
and are never offered as a trusted restore package.
An intact signed Profiles helper can also open its Mod tab without that cache
record; launching profiles still checks the installed runtime independently.

Choose one of the five most recently published stable releases, or the current
recommendation. **Include prereleases** is off by default. Enable it to include
published release candidates (`-rc.N`) in this explicit picker; it does not
subscribe ordinary update checks to previews. Changing the filter clears the
previous selection and requires a fresh choice.
**Recommended** and **newest published** are separate: a stable
hold can recommend an older release. Same-version reinstall and an explicitly
confirmed older release are supported. Known updater issues are shown beside
affected choices in Notes. The action changes between Install, Update, Reinstall
and Roll back to match the selected release. Every selected package still requires
its release manifest, SHA-256, publisher, source and version checks before any
game closes.

The selected version's published release notes appear in **Release notes &
details**. Installation checks and available backups appear separately in
**Installation status**. Both areas keep their size and scroll independently;
changing versions or showing longer notes does not move the controls. When notes
are unavailable, the panel says so rather than showing another version's notes.

After download and verification, review the ordinary and named sessions that
will close. The coordinator rechecks the installation and session set, requests
normal closure, then installs once under exclusive access. It reopens only the
captured sessions when that release supports reopening. A refused close prevents
installation. Cancellation before commit keeps the installed files.

The Profiles and Mod tabs share a fixed window. Changing the selected release,
status or progress does not move the controls; long details scroll. Profile
launches and catalog changes remain separate from installation maintenance.
After replacing the DLL, reopen the refreshed Profiles shortcut before launching
another profile through that window.

The release picker also lists **Local backup** choices. These work offline and
remain discoverable from retained transaction metadata when the active recovery
record is missing, damaged or stale. Every choice rechecks its signed publisher,
source, version and bytes, plus the actual installed DLL and physical game
folder. A same-version reinstall keeps the last distinct verified backup.
**Restore verified backup** remains a convenient shortcut to one verified local
choice. An unavailable backup does not disable online reinstall.

Shortcuts to an older intact signed DLL can still be refreshed when that DLL's
helper record is missing or unreadable.
Choose **Repair shortcuts** if an older shortcut's cached worker has disappeared.
This explicit action preserves existing generated links and rebuilds them from
the current signed DLL. It can also rebuild a missing or damaged derived worker
cache. Custom shortcuts and links for another installation are kept.

Choose **Repair profile data** to open shared inspection for interrupted catalog
writes, preference backups, game-update journals and interrupted session
reopening. Inspection does not itself change data or close games. Each repair
uses its own fresh confirmation.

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

## macOS

Open the existing Mac launcher update panel, expand **More options**, refresh
recent releases and prepare the selected reinstall. The same signed/notarized
package engine handles ordinary updates, same-version reinstalls and explicitly
selected older releases. Normal update checks still never offer a downgrade.
The Profiles sheet also offers a **Mod** tab with these shared controls and uses
the game selected in that Profiles sheet.
**Include prereleases** adds published RC choices to explicit selection and is
off by default. It does not change ordinary update subscriptions. Changing it
clears the previous choice and any prepared replacement.
The game must be closed before installation; these controls do not automatically
close Mac game sessions.

An explicit reinstall or local restore can repair damaged launcher resources
when the running host can still authenticate its pinned publisher. The
replacement retains full signature, notarization and content validation; the
old contents are preserved. Local backup selection inspects retained signed
apps directly, so missing or stale history does not hide a usable offline
backup. Same-version repair preserves the last distinct verified backup.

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
explicit prerelease choice. A search limit or network failure is shown in Notes; Refresh
retries discovery without changing the installed files.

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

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
recommendation. **Recommended** and **newest published** are separate: a stable
hold can recommend an older release. Same-version reinstall and an explicitly
confirmed older release are supported. Known updater issues are shown beside
affected choices in Notes. The action changes between Install, Update, Reinstall
and Roll back to match the selected release. Every selected package still requires
its release manifest, SHA-256, publisher, source and version checks before any
game closes.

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

**Restore verified backup** remains a separate offline operation. Its history
must still match the verified local backup. An unavailable backup does not
disable online reinstall.

Missing or unreadable helper records do not prevent refreshing the shortcuts
when their retained DLLs still pass the signed-worker checks.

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
rundll32.exe ".\version.dll",STFCModMaintenanceV1 --show
rundll32.exe ".\version.dll",STFCModMaintenanceV1 --update
rundll32.exe ".\version.dll",STFCModMaintenanceV1 --reinstall v2.8.0
```

`--update` installs only a newer recommendation. `--reinstall` explicitly selects
one of the listed stable releases, including the same or an older version.
Both retain the graphical session confirmation. An installed-DLL install command
starts the retained worker and returns `started: true, installed: false`; the
worker waits for that original host to exit, verifies the release and reports
the final result in its review flow. This releases the installed DLL's image
mapping before replacement. Without arguments, the command
opens Update & repair. `--resume` shows an active operation or opens fresh
inspection; it never replays an old shutdown plan as authority.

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
The game must be closed before installation; these controls do not automatically
close Mac game sessions.

The launcher's executable also accepts:

```sh
"/Applications/STFC Community Mod.app/Contents/MacOS/macOSLauncher" \
  --mod-maintenance --status --game "/path/to/Star Trek Fleet Command.app" --json
```

Replace `--status` with `--check`, `--releases`, `--update`, or
`--reinstall v2.8.0`. Update and reinstall prepare and verify the package, then
open the existing panel for explicit installation confirmation. The selected
game is explicit; the launcher replacement target remains the running launcher.

## Interrupted work and limits

Recovery history describes what was attempted; actual signed files establish
what is installed. Fresh inspection reconciles retained transaction evidence
with disk contents. An old journal grants no permission to close games or
overwrite a replacement installed afterward. Retained backups and evidence are
kept when an operation cannot finish safely.

Release discovery searches up to 1,000 recent entries, including prereleases,
within an 8 MiB metadata limit, then selects the five most recently published
stable releases. A search limit or network failure is shown in Notes; Refresh
retries discovery without changing the installed files.

The Windows single-DLL design still requires one intact, loadable installed or
retained worker and its native dependencies. It cannot repair every copy of
itself or a damaged game installation. The Mac launcher likewise cannot repair
a completely missing or unloadable copy of itself through that missing copy.
Use a manually downloaded signed package in those cases.

Automatic continuation after process death or power loss is not claimed. Resume
starts with observation and fresh admission; arbitrary old session plans are
never replayed. Native fixtures, platform builds and player tests establish
different evidence and must remain attached to the exact candidate tested.

# Mod updates and recovery

Release target: `2.6.0`, prepared after 2.5.0.

Published release assets and feed entries
advance separately through the release workflow; automatic checks keep their
existing opt-in. See [installation](INSTALL.md#updating-and-recovery) for the
player instructions.

## Update channels and availability

The first updater release always follows stable Release versions. Channel controls
are hidden, and existing saved choices remain intact but inactive. Installed Pre
identity and version ordering are preserved, so previews can advance to a newer
stable release without offering a downgrade.

Current builds enable channel selection by default. The build option
`-Dupdate-channel-selection=false` disables the controls in the mod and Mac
launcher together, including universal-build children and the native fixtures.

Choose Release for stable versions or Pre-release for stable versions plus
previews, whichever is newer. A stale Pre feed cannot hide a newer stable
release: `2.6.0` is offered over `2.6.0-rc.1` on either subscription. Selecting
Release while running a newer preview waits for stable to catch up; ordinary
checks never offer a downgrade. Restore remains an explicit, verified action.

Windows Mod Settings saves the choice as `[ui] mod_update_channel = "release"`
or `"pre"` through the existing settings writer, including session-only mode.
On Mac, choose the channel in the launcher's update panel; the in-game checker
reads that same launcher preference. The Windows TOML choice is ignored on Mac.
Both default to Release; installed package identity remains separate from the choice.

The existing in-game update badge and Updates status report newer eligible
versions. Automatic checks still require the existing opt-in; Check remains
available manually. After a Mac launcher check finds a newer package, its main
Mod update control also says Update mod. No new automatic-download behavior is
introduced.

## Windows: keep the single-DLL download

Players can continue to install `version.dll` manually. The proposed restart
worker is code inside that same DLL, hosted from an owned temporary copy; it
does not require another player download or a separate updater application.

Local builds can inspect the current signed Release when it is not older than
their compiled base version. The 2.6 candidate therefore refuses an install of
stable 2.5.0 through that route. Ordinary update selection uses the chosen
subscription and rejects downgrades. The Windows updater accepts signed
independent Release and Pre DLLs, with the currently pinned Profiles revision.
It refuses a package that would require changing the separately installed
Profiles helper. DEV and incompatible helper revisions remain manual installs.

Preparation bounds downloads, restricts redirects to known GitHub HTTPS asset
hosts, checks the release manifest, hashes the bytes, verifies the pinned Windows
publisher and timestamp, and checks the PE source/version identity plus the exact
authenticated Release/Pre version label. Downloading
does not replace the active mod or close the game.

The Updates page combines the installed version and short status with one action:
Check, Download or Restart. Automatic checks keep their existing preference.
More options contains release notes, full details and the previous verified
version. Details uses the existing scrollable read-only popup. An unsuccessful
restart remains visible and can be retried with the staged package.

The restart operation acknowledges a ready worker before closing the game. The
worker waits for the exact originating process to exit, acquires the existing
Profiles exclusive installation lease, rechecks the prepared files, and atomically
replaces the DLL while retaining the previous bytes for recovery. A concurrent
session prevents replacement. The relaunch preserves the captured working
directory and profile/configuration/Unity log arguments. Configuration, profile stores and
account preferences are outside the transaction.

Applying requires a Profiles-enabled build (`-Dprofiles=true`). The replacement
must declare the existing Profiles launch contract as well as the compatible
Profiles revision. Preparation may inspect a package in a base build, but that
build cannot launch the update worker.

The single-DLL worker-host approach has a specific runtime qualification gate:
the existing mod imports `GameAssembly.dll`. Loading it in a system DLL host must
be demonstrated without starting mod hooks. A failed host load or handshake must
leave the current game running. Do not infer this result from compilation.

Transaction descriptors and retained files are operational update state, not
science trace logs. Keep them separate from log cleanup.

## Restore the previous verified version

The user-facing restore option requires a durable update record for the exact
installation and intact, publisher-verified previous bytes. Raw emergency copies,
including unsigned science builds, are retained without being offered as trusted
versions. A manual replacement, changed backup, incompatible Profiles revision,
or incomplete record makes restore unavailable.

Restore prepares the retained package through the same verification and staging
path. Installing it uses the normal confirmation, exclusive admission and atomic
replacement. It captures the current profile, working directory and log routing.
It never selects the profile that happened to be active during an earlier update.
An older signed version may not include these update controls.

This study implements one previous version. Selecting arbitrary older releases
remains separate work.

## Windows recovery without starting the game

The recovery entry keeps the single-DLL manual download. A successful setup
retains a separate copy of the recovery code and creates a clearly named
recovery shortcut beside the game. The shortcut uses Windows' system DLL host;
it does not start the game or install another updater application.
An existing shortcut that cannot be authenticated for this Windows user is
preserved; setup reports the conflict instead of replacing another user's entry.

The recovery window shows the installation and any verified previous version.
After a refusal, fix the reported issue and choose **Check again**. This checks
the current installation and backup afresh; restoring still requires a new confirmation.
Close every game session using that installation before restoring. Recovery
rechecks the signed backup and takes the same exclusive installation reservation
as the updater. It preserves the replaced bytes, does not change TOML or account
data, and leaves launching the game to the player afterward.

Ordinary in-game Restore requires an intact installed DLL. Offline repair has
separate admission for a damaged or missing installed DLL: it must still verify
the installation and previous signed package, bind the observed target or its
absence, and preserve changed files rather than treating them as trusted code.
Links, redirected paths, stale selections and unverified backups are refused.
A different signed installed image or uncertain certificate trust is preserved;
neither is treated as proof that the installed DLL is damaged.

Recovery requires a successful setup and a usable verified backup. Missing or
damaged recovery files require a manual download. The retained recovery DLL
still depends on the installed game's native libraries; it does not repair a
damaged game installation. The shortcut is a local recovery entry, not a claim
that its cached code can survive arbitrary corruption or malicious modification.
Restoring local bytes needs no download, but Windows must still validate the
signature using its cached certificate and revocation evidence. Missing or
expired trust evidence is a refusal, not a reason to skip verification.

## Mac: use the existing launcher

`Mod update` is separate from `Game update`. The launcher downloads the installer
DMG for the selected Release or Pre, verifies its checksum and asks macOS to assess
the image before mounting it. It checks the app's signature, notarization,
source, build and Profiles metadata on the mounted image and again on the copy.
Applying requires a trusted installed launcher on a writable local volume, the selected
game to be closed, and exclusive installation admission. The whole app is
exchanged atomically with a verified staged app. Validation failure triggers
atomic rollback. The latest verified backup lives in a visible
`STFC-Mod-recovery-*` folder. A same-version repair keeps the last distinct
verified rollback. After publishing the new recovery record, the launcher
moves older verified folders linked to this launcher and game to the Trash.
It skips unrecognized folders and the running launcher. A cleanup failure
leaves the successful install in place. Profile data stays in its existing
folders. Inspection folders retain their ownership identity through retirement.

Unsigned/local/CI launchers may inspect packages but cannot replace themselves.
**Cancel transfer** stops a check or download and leaves the installed app intact.
Verification, installation and restore finish before another operation can start.
Reopening the installed launcher is an explicit action. There are no silent
background installs.

If the game will not open, use Restore in the launcher's Mod update panel. When
no verified local restore is available, More options links to the official
release download. If the launcher itself will not open, download and reinstall
the complete signed launcher; keep the existing profile folders and TOML files.
Repairing a broken launcher from a separate installer recovery mode remains
future work.

## Local checks

The metadata policy fixture is an explicit local target, outside existing CI
test aggregates:

```sh
zig build test-update-packages -Dtarget=x86_64-windows-msvc -Doptimize=ReleaseFast
zig build test-update-windows -Dtarget=x86_64-windows-msvc -Doptimize=ReleaseFast
```

The Windows fixture uses disposable files for atomic replacement/rollback and
directory retention. Its first optional argument selects the published 2.5.0
DLL for the real publisher/timestamp/version fixture. Two further optional
arguments select the 2.4.0 DLL and its manifest to check the same signing profile
across certificate renewals. Alternatively, supply a rotated DLL followed by its
explicit tag, version, source commit and SHA256 to check admission and disposable
current/previous recovery across two signing certificates. The updater pins the
Microsoft root and our Artifact Signing profile, rather than a short-lived leaf.
The distinct-byte recovery fixture uses an Authenticode-valid checksum variant
of 2.5.0; that is not evidence of rollback between two published versions.
The fixture never launches the game or updater and never modifies an installation.

On a Mac, the standalone launcher parsing/policy fixture can be built with:

```sh
xcrun swiftc -parse-as-library src/launcher/macos/LauncherBuildIdentity.swift \
  src/launcher/macos/ModUpdate.swift tests/launcher_mod_update.swift \
  -o /tmp/mod-update-tests
/tmp/mod-update-tests
```

Atomic replacement keeps the installed filename occupied. An interruption
between payload activation and recovery-record publication can still make
automatic restore unavailable; retained backup bytes then need manual recovery.
Abrupt termination and power-loss recovery remain unqualified.

Native signature, installation, interruption recovery, concurrent-session and
same-profile restart checks require exact-artifact results. This document does
not assert they have passed. Public portal copy remains tied to published 2.5.0
until a reviewed update is promoted and released.

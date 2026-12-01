# Manual mod update study

Branch: `science/in-mod-updates`, based on PLAY after 2.5.0.

This is a science prototype, not a published updater. Existing release assets,
channels and automatic-check preferences are unchanged.

## Windows: keep the single-DLL download

Players can continue to install `version.dll` manually. The proposed restart
worker is code inside that same DLL, hosted from an owned temporary copy; it
does not require another player download or a separate updater application.

The Updates page can explicitly download and inspect the current signed Release
even from a local science build. Ordinary update selection retains the installed
channel and rejects downgrades. The first Windows native study accepts signed
independent Release DLLs only, with the currently pinned Profiles revision.
It refuses a package that would require changing the separately installed
Profiles helper. DEV and incompatible helper revisions remain manual installs.

Preparation bounds downloads, restricts redirects to known GitHub HTTPS asset
hosts, checks the release manifest, hashes the bytes, verifies the pinned Windows
publisher and timestamp, and checks the PE source/version identity. Downloading
does not replace the active mod or close the game.

Once a package is staged, Download stays disabled and Install remains available.
The Updates page shows one short status row; its Details button uses the existing
scrollable read-only popup for verification information and complete errors.
An unsuccessful restart remains visible and can be retried with the staged package.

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

## Mac: use the existing launcher

`Mod update` is separate from `Game update`. The new panel checks Release or Pre,
downloads the complete installer DMG, verifies its digest and the signed,
notarized app, and compares its source, build and Profiles metadata. Applying
requires a trusted installed launcher on a writable local volume, the selected
game to be closed, and exclusive installation admission. The whole app is
exchanged atomically with a verified staged app. The previous app stays in a
visible `STFC-Mod-recovery-*` folder, with atomic rollback if validation fails;
profile data stays in its existing folders. Inspection folders retain their
ownership identity through retirement.

Unsigned/local/CI launchers may inspect packages but cannot replace themselves.
Reopening the installed launcher is an explicit action. There are no silent
background installs.

## Local checks

The metadata policy fixture is an explicit local target, outside existing CI
test aggregates:

```sh
zig build test-update-packages -Dtarget=x86_64-windows-msvc -Doptimize=ReleaseFast
zig build test-update-windows -Dtarget=x86_64-windows-msvc -Doptimize=ReleaseFast
```

The Windows fixture uses disposable files for atomic replacement/rollback and
directory retention. An optional sole argument to `mod-update-windows-tests.exe`
selects the published 2.5.0 DLL for the real publisher/timestamp/version fixture.
It never launches the game or updater and never modifies an installation.

On a Mac, the standalone launcher parsing/policy fixture can be built with:

```sh
xcrun swiftc -parse-as-library src/launcher/macos/LauncherBuildIdentity.swift \
  src/launcher/macos/ModUpdate.swift tests/launcher_mod_update.swift \
  -o /tmp/mod-update-tests
/tmp/mod-update-tests
```

Native signature, installation, interruption recovery, concurrent-session and
same-profile restart checks require exact-artifact results. This document does
not assert they have passed. Public portal copy remains tied to published 2.5.0
until a reviewed update is promoted and released.

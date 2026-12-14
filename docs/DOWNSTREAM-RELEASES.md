# Downstream releases

| Channel | Source | Package |
| --- | --- | --- |
| Release | `main` | Signed full release marked Latest |
| Pre | `play` | Signed pre-release |
| DEV | `play-dev` | Development package with optional AAI/UI Lab |

## Independent versions

The fork uses independent versions starting at `2.2.0`. It has an existing 2.x history.
Its version advances with this product's changes. Record verified upstream
coverage and the supported game client in release notes.

| Package | Tag |
| --- | --- |
| Release from `main` | `v2.2.0` |
| Pre from `play` | `v2.2.0-rc.1` |
| DEV from `play-dev` | `v2.2.0-dev.1` |

Increment the patch for compatible fixes, the minor for compatible features,
and the major for breaking changes to supported configuration, profile or
integration contracts. Keep released tags immutable. Prerelease sequences are
positive integers. A tag must match its declared channel and producing version.
CI keeps its producing run and attempt in the package identity.

Compatibility packages accept both version formats and read
`releases/update-index-v2.json`. The Pre bridge is `v1.1.9.5-guffa.12`; the full
Release bridge is `v1.1.9.5-guffa.13`. Older installations keep reading
`releases/update-index.json`, so retain the matching legacy compatibility entry
there after advancing the v2 feed. Do not relabel or move either published tag.

Each channel needs its own compatibility package before moving to independent
versions. DEV retains legacy numbering until its separate compatibility package
is published.

Roll out the updated identity helpers to the trusted signing controller before
signing an independent version. Update the DEV publisher and its source/tag
checks when integrating this contract into `play-dev`. Verify the generated
Windows version resource and each Mac launcher's metadata in CI. Keep the
platform signing, source, artifact and producer-attempt checks in place.

Integrate changes through `play`. Existing PR checks, reviews, and player
test results can support individual merges. For a named Pre (RC), select the
successful **push** Build for the intended `play` commit and have the assigned
player smoke its full combined, signed core Windows DLL in step 4 below
before publishing the RC. For a
full Release, fast-forward `main` to the reviewed `play` commit and select the
successful **push** Build from `main` for that exact commit. Build eligibility
includes the producing branch, even when both branches point to the same SHA.
Normal core CI excludes optional AAI/UI Lab. Follow the separate package
workflow for [DEV builds](development-releases.md).
The downstream Windows and Mac jobs enable the pinned Profiles host and matching
helper. Upstream builds retain their ordinary defaults. Profiles does not change
ordinary launch: account isolation starts only when a named profile is selected.

The Mac installer includes the helper beside its library, plus source and license
notices. The standalone Mac archive must retain that same adjacent helper and
`notices/` directory. Windows retains its DLL-only updater download; the separate
`stfc-community-mod-profiles-windows-x64.zip` supplies the matching CLI and notices.
Do not replace the canonical Windows ZIP with the larger Profiles package.

## Signed publication

Signing stays on the existing trusted `ci/macos-signing-play` controller. The
generic upstream tag publisher is disabled for `Guffawaffle/stfc-mod`; pushing
a version tag must not publish the ordinary unsigned/ad-hoc CI payloads.

1. Verify the intended `main` or `play` push commit, successful platform jobs, run attempt and
   retained Windows and universal Mac installer artifacts.
   Retain the `stfc-community-mod-profiles-windows` artifact from that same run
   and attempt. Named Pre and Release signing require it; the controller verifies
   its manifest, pinned Profiles revision and exact match to the selected DLL.
2. Dispatch `validate-macos-signing.yaml` on the trusted controller with
   `operation=sign-run`, `platform=both`, the exact `build_run_id`, and
   `expected_head_sha`. Verify the signing run's controller commit before
   approving the existing `windows-release` and `macos-release` environments.
   Keep their reviewers and deployment policies intact. The controller checks the
   named channel's source branch again before signing. Use a planned tag with
   `prerelease=false` for Release and `prerelease=true` for Pre. An untagged
   `sign-run` remains available for signed CI test downloads.
3. The controller produces signed test-download artifacts without publishing.
   Keep those original input/signature receipts, including their purpose labels.
   Promotion to a release is a separate explicit operation after the remaining
   checks below; signing alone does not establish release readiness.
4. Verify the downloaded Windows publisher, timestamp and embedded build
   identity. Verify the Mac signing/notarization result, source/input identity,
   both architectures, final installer and matching signed library archive.
   Verify the Profiles helper's timestamped publisher signature on Windows and
   both helper slices' Developer ID signatures and Apple ticket coverage on Mac.
   Every helper must match the signed package's source receipt. Never execute a
   producer-supplied helper or script inside a signing job.
   Use the signed Windows core payload for the assigned player's exact-artifact
   smoke check. Do not substitute a locally built host-enabled DLL.
5. Package those same verified signed bytes under the stable Windows ZIP and
   native archive names, with checksums and original provenance. Preserve the
   controller's final notarized DMG; do not repack or re-sign it.
   Include the controller's additional signed Profiles ZIP as a separate download;
   its refreshed manifest records signed hashes and retains the unsigned input
   manifest and signing provenance. Do not reconstruct it from another build.
6. Create a new immutable `vX.Y.Z` Release or `vX.Y.Z-rc.N` Pre tag on the tested source commit
   from the matching channel's push Build.
   Upload the complete signed assets to a draft release, verify the asset set,
   then publish with `prerelease=false` and explicitly mark it Latest. For a
   pre-release, use a fresh tag in the same format with `prerelease=true` and
   `make_latest=false`. The compatibility release uses its legacy tag. Use those same identity inputs when signing. A later
   Release needs a new tag if its identity or signed bytes change.

Never move an existing published tag. Recheck source, run attempt and artifact
identity after any CI retry or approval delay. The controller refuses artifacts
from an earlier attempt; a successful job reused by a partial rerun is not a
newly produced artifact for the current attempt. Rebuild the required platform
payloads when needed rather than weakening that check.

Apple pending submissions retain their existing evidence/recovery path. Inspect
the saved submission before any new upload; do not automatically resubmit.
Mac gameplay testing remains separate from signing and notarization.

## Advance the in-game update index

Once the release is public and its Windows ZIP and Mac DMG are uploaded, run this
from a checkout based on the current `play` branch:

```sh
python3 scripts/update-release-index.py release v2.2.0
```

Use `pre` for a signed Pre release and `dev` for a tagged DEV release. The script
checks the public GitHub release and manifest, including both asset digests,
then updates the corresponding entry in `releases/update-index-v2.json`.
Legacy tags select `releases/update-index.json`. Merge that
index change into `play` to publish it. Advance the DEV entry from `play` after
the DEV workflow publishes the exact `-dev.N` tag.

The v2 feed retains its schema and legacy `channels` table for older clients.
Keep its Release entry on the signed 2.6.2 compatibility updater, whose Profiles
component matches 2.6.x. Clients with that updater and later releases prefer the
optional `currentChannels` table. Normal modern publication advances that table;
use `--compatibility` only when deliberately advancing the older-client table.
Both tables retain publication, channel and no-backwards-movement validation.
The legacy v1 feed remains separate. This lets older clients update through
2.6.2 to the latest package without a manual installation.

Players can check from **Settings → Mod Settings → Updates**. By default,
the updater offers stable releases. Turn on **Include pre-release** to
also check for signed previews. The Mac launcher and the in-game Updates
menu share this preference. With **Check automatically** enabled in the game,
the updater checks once a day for stable releases or once an hour with
**Include pre-release** on.

In-game update checks and ordinary Mac launcher checks require a higher logical version than the
installed version and a publication time at least as recent as the installed
release. A final release can replace a preview of the same base version when
it meets both conditions. Turning previews off keeps the installed version
until an eligible stable release is available. The Windows maintenance CLI's
recommended update compares logical versions. **Update & Repair** also lets you
deliberately choose a version.

Windows offers **Download**, then **Restart** after verification. Mac installs
the complete signed app through the launcher's **Mod update** panel. **View release**
opens the release notes in the browser. A manual or automatic check can show
the mod badge across from the level on the HUD portrait. The mod icon in your
**Player Profile** opens **Updates** while an update is flagged and opens
**Mod Settings** otherwise. **Ignore this version** hides the indicator for
the available version on that subscription. A newer version brings it back.
**More options** offers Restore only when the retained previous package can be
verified. See [updating and recovery](INSTALL.md#updating-and-recovery) for the
manual fallback and Windows recovery shortcut.
On macOS the app supplies the installed
package identity when launching the game. A standalone dylib without that
identity has no published update channel.

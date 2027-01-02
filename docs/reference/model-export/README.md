# Model and texture export reference

This snapshot accompanies [the journal discussion](https://github.com/Guffawaffle/stfc-mod/pull/626).
It includes source code only. The files stay outside the build on `play`.

## How a model becomes a GLB

1. [Asset bindings](src/mod/game/assets.h) expose the streamed models. The [exporter](src/mod/features/model_export.cc)
   waits for the live object's materials because the bundle can contain placeholders.
2. [Unity graphics helpers](src/libs/unity/include/unity/graphics.h) read back mesh buffers and encode textures as PNG.
   The exporter embeds diffuse and emissive maps in a GLB and captures supported looping animations.
3. Under `exports/models/`, `hulls.json` maps hull IDs to art IDs. Ships and hostiles use `<art id>.glb`.
   Skins, buildings and stations have separate subdirectories. `stations.json` maps station cases to their models.
4. `models.json` tracks the saved quality. When the client loads a more detailed version, the exporter can replace
   the earlier file. GPU readback and encoding can briefly pause the game.

## Settings and optional fetching

Both settings default to false. With `[exports] save_models = true`, the exporter captures models the client loads.
Adding `fetch_models = true` lets the client load requested art IDs from `wanted.json`, for example `[14, 344]`.
The client can download missing data. Progress goes to `fetch.json`.

The optional [Windows helper](scripts/model-run.ps1) starts a real client session, which can replace an active
session on another device. It overwrites and removes `wanted.json` and stops the client it started.
Review the paths and session behavior before using it.

## Comparing with the journal exporter

The [optional queue patch](journal-queue.patch) shows where the local journal writer passes hull IDs to
`QueueModelHulls`. It depends on the journal writer and is separate from the standalone build below.
It and the helper's `-LogsDir` mode expect legacy `hull_ids` arrays. Schema v4 uses `hullIds` with decimal strings,
and the newer CSV embeds base64. Those readers need updating before relying on automatic selection from v4.
A shared hull-to-art lookup would let replay tools request models without parsing each journal format independently.

## Reproducing the standalone build

Start from [STFC-Mod/mod at 544109d](https://github.com/STFC-Mod/mod/tree/544109d791334c71eaa04cb34a38b1c18f8b3002).
Copy this directory's `src/` tree into the checkout's `src/` tree. The [integration patch](integration.patch)
adds the settings, feature registration, bindings, hull lookup and file helpers for that revision.
It uses the default export directory and omits unrelated local exports. Apply it separately from the journal
reference because the two patches share file helpers.

From the checkout root in a Windows x64 Visual Studio developer shell with Zig 0.16, run

```sh
git apply --check /path/to/integration.patch
git apply /path/to/integration.patch
zig build test-sync test-mod mods -Dtarget=x86_64-windows-msvc
```

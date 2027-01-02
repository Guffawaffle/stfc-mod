# Battle journal export reference

This snapshot is for comparing implementations. Nothing here is compiled into `play`.

Start with the [JSON format and examples](docs/battle_journal_format.md). The [field table generator](zig/tools/proto_table.zig)
reads the same descriptors used for protobuf-lite. The [decoder](src/mod/sync/proto_json.cc) uses that table to write
JSON while keeping 64-bit IDs as strings. The [CSV hooks](src/mod/features/battle_report.cc) optionally append the
same document as base64.

## Following a chest

The [integration patch](integration.patch) contains the changes to existing files, including the synthetic tests.
Search for these functions in order.

1. `HandleEntityGroup` queues inventory data when a sync target wants battle logs or local journal export is on.
2. `ChestsFromInventory` extracts the inventory items. `ProcessChests` caches them by `refId` and appends previously unseen IDs to `chests.jsonl`.
3. `JournalExport` looks up each chest the journal names and writes the matches under `inventory_chests`. If the journal comes first, readers can join it to a later line in `chests.jsonl`. The exporter skips previously saved journals.

Two decisions to align on are whether sync alone should write the chest file and whether late chests should update saved journals. The current code writes the file for sync alone and leaves earlier journals unchanged.

## Reproducing the snapshot

Use a clean checkout of [STFC-Mod/mod at 544109d](https://github.com/STFC-Mod/mod/tree/544109d791334c71eaa04cb34a38b1c18f8b3002).
The patch targets that revision. The queue and session handling on `play` have diverged.

From the checkout root, copy this directory's `src/`, `zig/` and `docs/` trees into the matching directories.
Then run the following in a Windows x64 Visual Studio developer shell with Zig 0.16.

```sh
git apply --check /path/to/integration.patch
git apply /path/to/integration.patch
zig build test-sync test-mod mods -Dtarget=x86_64-windows-msvc
```

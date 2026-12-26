# Battle journal export format

`[battlereport] auto_journal_export` saves each battle as `<battle id>.json`. With `csv_battle_json`, a battle
report's CSV ends with the same document, base64-encoded. This page describes that document for parsers.

The game server sends a journal as the protobuf message `JournalResponse`
([schema](https://github.com/STFC-Mod/mod/blob/544109d791334c71eaa04cb34a38b1c18f8b3002/src/mod/game/proto/Digit.PrimeServer.Models.proto)). The mod writes that message as protobuf JSON,
the standard mapping protoc and every protobuf library implement. A parser can read it with plain JSON, or decode
it into generated classes with any protobuf JSON parser.

## The document

```json
{
  "schema_version": 4,
  "journal_format": "pb-json-1",
  "mod_version": "1.1.9.2",
  "source": "server_journal",
  "journal_id": "2872239108398048434",
  "journal": { "id": "2872239108398048434", "battleTime": "2026-05-11T05:54:30Z", "battleLog": ["-96", "5.0"] },
  "inventory_chests": { "77": { "type": 2, "commonParams": { "refId": "77", "id": "0" }, "chestParams": {} } }
}
```

| Key | Holds |
| --- | --- |
| `schema_version` | `4`. Check it first; earlier versions are described below. |
| `journal_format` | `pb-json-1`: `journal` is a `JournalResponse` in protobuf JSON. `server-json` only for a server that answers with JSON. |
| `journal_id` | The battle id, as a string. |
| `journal` | The battle. |
| `inventory_chests` | The chests the battle gave, by `refId`, as `InventoryItem` messages. See [Chests](#chests). |

## Reading `pb-json-1`

The keys are the schema's field names, which are already lowerCamelCase: `initiatorFleetData`, `battleLog`.
Values follow the protobuf JSON mapping:

| Field type | JSON |
| --- | --- |
| `int64`, `uint64`, `sint64`, `fixed64`, `sfixed64` | String: `"2872239108398048434"`. JavaScript numbers lose ids this large. |
| Other integers | Number. |
| Enums | Their number, such as `2`. Names are in the schema. |
| `float`, `double` | Number in its shortest form (`1.1`), or `"NaN"`, `"Infinity"`, `"-Infinity"`. |
| `bool`, `string` | As is. |
| `bytes` | Base64. |
| `google.protobuf.Timestamp` | RFC 3339 in UTC: `"2026-05-11T05:54:30Z"`, with 3, 6 or 9 fractional digits when the time has them. |
| Wrappers such as `Int64Value` | Their value, typed as above. |
| `map<K, V>` | Object. Keys are text, `int64` keys included: `{"-5": "100"}`. |
| `repeated` | Array. |

Presence follows the schema:

- Scalars, repeated fields and maps are always written. A value the server left out reads as its zero: `0`, `"0"`,
  `false`, `""`, `[]` or `{}`. proto3 cannot tell a zero from a missing value.
- A message field is written only when the server sent it. Test for the key, not for `null`.
- Of a `oneof`, only the member the server set is written. `InventoryItem` has `chestParams` or `resourceParams`.

`battleLog` stays an array of strings, as the server sends it: each element is one number in Python's text form,
such as `"-96"`, `"1.2000000000000002"` or `"5.0"`.

A field the game adds after the mod's schema was updated is left out of the JSON, and the mod logs its number once.
So is a field the mod cannot read; the rest of the battle is still written.

## Chests

A journal names each chest the battle gave (`journal.chestDrop.chestsGained[].commonParams.refId`) without its
contents. The contents are in the player's inventory while the chest is unclaimed. The mod keeps every chest it sees
in the inventory, and `inventory_chests` holds the ones this battle names, keyed by that `refId`. A chest claimed
before the mod saw it is missing from `inventory_chests`.

The mod also adds each chest it sees, once, to `chests.jsonl` in the same folder. It reads the file on first use in each folder,
so a battle saved after a restart still gets chests seen before it. Each line is one chest:

```json
{"format": "pb-json-1", "refId": "77", "seen": 1778478870, "item": {"type": 2, "commonParams": {"refId": "77"}}}
```

`seen` is in Unix seconds. Lines without `format` come from earlier versions and hold `ref_id` and the chest in the
version 3 journal shape.

## Earlier versions

| `schema_version` | Content |
| --- | --- |
| 3 | `data.journal`: the message rebuilt in the shape of the JSON the server sent before 2026-11-19, with `"journal_src": "pb1"`. Chest contents inside the journal. |
| 2 | `data.journal`: the message decoded field by field under snake_case field names. |
| 1 | `data`: the server's JSON reply, before the server switched to protobuf. |

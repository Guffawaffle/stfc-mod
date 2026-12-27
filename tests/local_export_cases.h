#pragma once

// Included by sync_logic.cc. The wire mapping fixture follows chenid0's v4 reference in #626.
// The protobuf JSON mapping, from the generated field table.
void ProtoJsonMapping()
{
  constexpr std::string_view kJournal = "Digit.PrimeServer.Models.JournalResponse";
  game::JournalResponse      journal;
  journal.set_id(2872239108398048434);
  journal.set_battletype(3);
  journal.set_initiatorid("abc");
  journal.mutable_battletime()->set_seconds(1778478870);
  journal.mutable_battletime()->set_nanos(5000000);
  journal.mutable_coords()->set_x(1.1f);
  journal.mutable_coords()->set_y(std::numeric_limits<float>::quiet_NaN());
  journal.add_battlelog("-96");
  journal.add_battlelog("1.2000000000000002");
  (*journal.mutable_resourcesdropped())[-5] = 9007199254740993;
  auto* chest                               = journal.mutable_chestdrop()->add_chestsgained();
  chest->set_type(game::INVENTORYITEMTYPE_INVENTORYCHEST);
  chest->mutable_commonparams()->set_refid(77);
  chest->mutable_chestparams()->set_buyerid("x");

  ProtoJsonNotes notes;
  const auto     converted = ProtoJson(kJournal, journal.SerializeAsString(), nullptr, &notes);
  Check(converted.has_value(), "a journal converts");
  if (!converted)
    return;
  const auto& j = *converted;
  Check(j["id"] == "2872239108398048434" && j["systemId"] == "0" && j["battleType"] == 3 && j["initiatorWins"] == false,
        "64-bit integers are strings, 32-bit ones numbers, and zeros are written");
  Check(j["battleTime"] == "2026-05-11T05:54:30.005Z", "a timestamp is RFC 3339 in UTC");
  Check(j["coords"]["x"].dump() == "1.1" && j["coords"]["y"] == "NaN", "floats are shortest, NaN is text");
  Check(j["battleLog"] == json::array({"-96", "1.2000000000000002"}), "repeated strings stay strings");
  Check(j["resourcesDropped"] == json{{"-5", "9007199254740993"}}, "map keys are text and 64-bit values strings");
  Check(!j.contains("initiatorFleetData") && j["resourcesTransferred"] == json::object(),
        "an unsent message is left out, an empty map is written");
  const auto& item = j["chestDrop"]["chestsGained"][0];
  Check(item["commonParams"]["refId"] == "77" && item["chestParams"]["buyerId"] == "x"
            && !item.contains("resourceParams") && item["chestParams"]["chestItems"] == json::array(),
        "a oneof writes only the member that is set");
  Check(notes.skipped.empty() && notes.unknown.empty(), "a well-formed journal has nothing to note");

  // A newer client's field, a field sent with another wire type, and a message whose own bytes are bad.
  auto bytes = journal.SerializeAsString();
  bytes += std::string("\x98\x06\x01", 3);     // field 99, varint
  bytes += std::string("\x22\x01\x00", 3);     // field 4 (battleType), length-delimited
  bytes += std::string("\x62\x02\xff\xff", 4); // field 12 (initiatorFleetData), a bad varint inside
  const auto drifted = ProtoJson(kJournal, bytes, nullptr, &notes);
  Check(drifted && (*drifted)["battleType"] == 3 && !drifted->contains("initiatorFleetData")
            && (*drifted)["id"] == "2872239108398048434",
        "fields the schema cannot read are left out and the rest converts");
  Check(notes.unknown == "Digit.PrimeServer.Models.JournalResponse#99", "an unknown field is named");
  Check(notes.skipped.contains("JournalResponse.battleType")
            && notes.skipped.contains("JournalResponse.initiatorFleetData"),
        "a field left out is named");

  std::string error;
  Check(!ProtoJson(kJournal, bytes.substr(0, bytes.size() - 1), &error) && !error.empty(),
        "bytes that end mid-field are refused");
  Check(!ProtoJson("No.Such.Message", "", &error), "an unknown type is refused");
  Check(ProtoJson(kJournal, "") == ProtoJson(kJournal, game::JournalResponse{}.SerializeAsString()),
        "an empty message has every field at its zero");
}

void LocalExports()
{
  const auto always = [] { return true; };
  const auto stamp  = Clock::now().time_since_epoch().count();
  const auto temp   = std::filesystem::temp_directory_path() / ("stfc_local_export_" + std::to_string(stamp));
  Check(std::filesystem::create_directory(temp), "exclusive test folder");
  struct Cleanup {
    std::filesystem::path owned;
    ~Cleanup()
    {
      std::error_code ec;
      std::filesystem::remove_all(owned, ec);
    }
  } cleanup{temp};
  const auto          settings_dir = temp / "profile";
  Config::Sync::Local options{.battlelogs = true, .account = true, .chests = true};
  Check(options.Directory(settings_dir) == settings_dir / "exports", "default folder follows active settings");
  options.folder = "nested/PhD data";
  Check(options.Directory(settings_dir) == settings_dir / "nested" / "PhD data", "preserve a relative folder");
  options.folder = temp / u8"PhD \u00e9xports";
  Check(options.Directory(settings_dir) == options.folder, "absolute Unicode folder replaces the settings directory");
  const auto root = options.Directory(settings_dir) / DestinationFingerprint("profile", "private");
  LocalFeed  feed(store.Generation(), options, root);
  Check(!LocalAccount::Capture(store, {}, {}, {}), "a partial login must not overwrite the last snapshot");
  Check(LocalAccount::Owner(store).empty(), "no export identity before the own profile");
  store.Apply(Stream::kProfile, {{"private", {{"uid", "private"}}}}, Update::kFull);
  Check(LocalAccount::Owner(store) == "private", "local profile qualifies one account");
  store.Apply(Stream::kBuildings, {{0, {{"bid", 0}, {"level", 4}}}});
  store.Apply(Stream::kResearch, {{9, {{"rid", 9}, {"level", 1}}}});
  store.Apply(Stream::kResources, {{8, {{"rid", 8}, {"amount", 9007199254740993LL}}}}, Update::kFull);
  store.Apply(Stream::kAllianceResources, {{8, {{"rid", 8}, {"amount", 777}}}}, Update::kFull);
  store.Apply(Stream::kOfficers, {{6, {{"oid", 6}, {"rank", 2}, {"level", 5}, {"shard_count", 7}}}});
  store.Apply(Stream::kTech, {{8, {{"fid", 8}, {"tier", 2}, {"level", 5}, {"shard_count", 8}}}});
  store.Apply(Stream::kTraits, {{json::array({6, 3}), {{"tid", 3}, {"oid", 6}, {"level", 5}}}});
  store.Apply(Stream::kInventory, {{json::array({2, 11}), {{"item_type", 2}, {"refid", 11}, {"count", 4}}}},
              Update::kFull);
  store.Apply(Stream::kShips,
              {{9007199254740997LL,
                {{"psid", 9007199254740997LL},
                 {"hull_id", 44},
                 {"tier", 3},
                 {"level", 9},
                 {"components", json::array({1, 2})},
                 {"level_percentage", 0.51}}}},
              Update::kFull);
  store.Apply(Stream::kHaven, {{61, {{"id", 61}, {"sid", 23}, {"level", 2}, {"status", 1}, {"position", 12}}}});
  store.Apply(Stream::kHavenProsperity, {{nullptr, {{"prosperity", 42}}}});
  store.Apply(Stream::kActiveMissions, {{nullptr, json::array({{{"mid", 9}}, {{"mid", 10}}})}});
  store.Apply(Stream::kCompletedMissions, {{9, {{"mid", 9}}}});
  store.Apply(Stream::kSlots, {{1, {{"slot_type", 3}, {"item_id", 6}, {"spec_id", 8}}},
                               {2, {{"slot_type", 4}, {"item_id", 9}, {"spec_id", 19}}},
                               {3, {{"slot_type", 4}, {"item_id", 44}, {"spec_id", 20}}}});
  Check(LocalAccount::MissingSpecs(store, {}) == std::vector<int64_t>{19, 20}, "selected skills only");
  const AccountDetails details{12, 3, {{19, 6}, {20, 7}}};
  {
    LocalAccount::SkillLookup lookup;
    Check(LocalAccount::RefreshSkills(store, {}, lookup) && lookup.pending == std::vector<int64_t>{19, 20},
          "initial selective skill scan");
    AccountDetails partial;
    partial.skill_owners.emplace(19, 6);
    Check(!LocalAccount::RefreshSkills(store, partial, lookup) && lookup.pending == std::vector<int64_t>{20},
          "retry unresolved skills without a new slot scan");
    Check(!LocalAccount::RefreshSkills(store, details, lookup) && lookup.pending.empty(),
          "stop successful lookups on unchanged records");
    RecordStore changed_slots;
    changed_slots.Reset();
    changed_slots.Apply(Stream::kSlots, {{1, {{"slot_type", 4}, {"item_id", 12}, {"spec_id", 27}}}});
    LocalAccount::SkillLookup changed_lookup;
    Check(LocalAccount::RefreshSkills(changed_slots, {}, changed_lookup) && changed_lookup.pending.size() == 1,
          "feed owns its own lookup");
    changed_slots.Apply(Stream::kSlots, {{1, {{"slot_type", 3}}}});
    Check(LocalAccount::RefreshSkills(changed_slots, {}, changed_lookup) && changed_lookup.pending.empty(),
          "slot changes retire unresolved IDs");
    changed_slots.Reset();
    changed_slots.Apply(Stream::kSlots, {{1, {{"slot_type", 4}, {"item_id", 12}, {"spec_id", 28}}}});
    changed_slots.Apply(Stream::kSlots, {{1, {{"slot_type", 4}, {"item_id", 12}, {"spec_id", 29}}}});
    Check(LocalAccount::RefreshSkills(changed_slots, {}, changed_lookup)
              && changed_lookup.pending == std::vector<int64_t>{29},
          "same revision in a new generation invalidates the old lookup");
  }
  const auto           copy = LocalAccount::Capture(store, details, {}, {});
  Check(copy && !LocalAccount::Capture(store, details, copy->versions, details), "unchanged snapshot coalesces");
  const auto now = ExportTimestamp();
  {
    // The manager can populate Emerald Chain after login without another Publish.
    auto login    = details;
    login.emerald = 0;
    Check(login.RecheckAfter(false, false) == std::chrono::seconds(2)
              && !LocalAccount::Capture(store, login, copy->versions, login),
          "recheck a provisional zero without rewriting unchanged data");
    const auto late = LocalAccount::Capture(store, details, copy->versions, login);
    Check(late && late->rows.size() == 1 && late->rows.contains(Stream::kEmerald),
          "a manager-only tier change updates just loyalty");
    json result;
    late->UpdateDocument(result, now, now);
    Check(result["loyalty"][0]["emerald_chain"] == 3
              && details.RecheckAfter(false, false) == std::chrono::seconds(30)
              && !LocalAccount::Capture(store, details, late->versions, details),
          "continue occasional tier checks after recovery without duplicate writes");
  }
  json       account;
  copy->UpdateDocument(account, now, now);
  auto saved = account;
  Check(LocalAccount::Tracks(Stream::kResources) && !LocalAccount::Tracks(Stream::kBattles)
            && !LocalAccount::Tracks(Stream::kAlliance),
        "only account sections trigger a refresh");
  store.Apply(Stream::kResources, {{8, {{"rid", 8}, {"amount", 1}}}});
  const auto resources = LocalAccount::Capture(store, details, copy->versions, details);
  Check(resources && resources->rows.size() == 1 && resources->rows.contains(Stream::kResources),
        "one resource update leaves all other streams alone");
  resources->UpdateDocument(saved, now, now);
  store.Apply(Stream::kActiveMissions, {{nullptr, json::array({{{"mid", nullptr}}})}});
  const auto changed = LocalAccount::Capture(store, details, resources->versions, details);
  Check(changed && changed->rows.size() == 2, "mission changes capture both input streams together");
  changed->UpdateDocument(saved, now, now);
  Check(saved["missions"] == json::array({{{"id", 9}, {"active", false}, {"completed", true}}}),
        "active mission sentinel clears only active flags");
  json rebuilt;
  LocalAccount::Capture(store, details, {}, {})->UpdateDocument(rebuilt, now, now);
  Check(saved == rebuilt, "incremental updates match a complete account rebuild");
  auto supplemental      = details;
  supplemental.syndicate = 13;
  supplemental.skill_owners.clear();
  auto retry = LocalAccount::Capture(store, supplemental, changed->versions, details);
  Check(retry && retry->rows.size() == 2, "tier and spec retries update only dependent sections");
  retry->UpdateDocument(rebuilt, now, now);
  Check(rebuilt["loyalty"][0]["syndicate"] == 13 && rebuilt["fleet_commanders"].empty(),
        "late tier and slot information refresh their sections");
  auto       expected = json::parse(R"({
    "buildings":[{"id":0,"level":4}],"research":[{"id":9,"level":1}],
    "resources":[{"id":8,"amount":9007199254740993}],"tech":[{"id":8,"tier":2,"level":5,"shards":8}],
    "missions":[{"id":9,"active":true,"completed":true},{"id":10,"active":true,"completed":false}],
    "officers":[{"id":6,"level":5,"rank":2,"shards":7}],"traits":[{"id":3,"officer_id":6,"level":5}],
    "ships":[{"id":9007199254740997,"hull_id":44,"tier":3,"level":9,"components":[1,2]}],
    "loyalty":[{"emerald_chain":3,"syndicate":12}],
    "fleet_commanders":[{"id":6,"skill":9,"enabled":true},{"id":7,"skill":44,"enabled":false}],
    "inventory_items":[{"type":2,"ref_id":11,"count":4}],
    "haven_structures":[{"player_building_id":61,"spec_id":23,"level":2,"status":1,"position":12}],
    "haven_prosperity":42
  })");
  expected["meta"]    = {{"exported_at", now}, {"last_synced_at", now}};
  Check(account == expected && now.ends_with("+00:00"), "exact account projection, no profile or alliance records");
  const auto path = root / "account.json";
  Check(feed.Write(path, account, always), "first snapshot");
  std::error_code link_error;
  const auto      link = temp / "linked-account";
  std::filesystem::create_directory_symlink(root, link, link_error);
  if (!link_error) {
    LocalFeed redirected(store.Generation(), options, link);
    Check(!redirected.Write(link / "account.json", json::object(), always)
              && json::parse(std::ifstream(path)) == expected,
          "a redirect inside the selected folder cannot replace another profile's account");
  }
  Check(std::filesystem::is_regular_file(path) && !std::filesystem::exists(settings_dir),
        "only the selected export tree is created");
  int checks = 0;
  Check(!feed.Write(path, json::object(), [&] { return ++checks == 1; })
            && json::parse(std::ifstream(path)) == expected,
        "session change before rename preserves the previous complete file");
  Check(feed.Write(path, saved, always) && json::parse(std::ifstream(path))["resources"][0]["amount"] == 1,
        "delta replaces the file");
  game::JournalResponse wire;
  wire.set_id(9007199254740997LL);
  wire.add_battlelog("5.0");
  auto* chest = wire.mutable_chestdrop()->add_chestsgained();
  chest->set_type(game::INVENTORYITEMTYPE_INVENTORYCHEST);
  chest->mutable_commonparams()->set_refid(77);
  const auto message = JournalMessage(BattleReportBody(wire)).value();
  Check(message == wire.SerializeAsString(), "extract original protobuf");
  Check(!JournalDocument(1, message, {}) && !JournalDocument(1, "", {{"id", 2}}), "journal identity is mandatory");
  auto doc = JournalDocument(wire.id(), message, {});
  Check(doc && doc->at("schema_version") == 4 && doc->at("journal_id") == "9007199254740997"
            && doc->at("journal_format") == "pb-json-1" && doc->at("journal").at("battleLog")[0] == "5.0"
            && doc->at("inventory_chests").empty(),
        "reference battle envelope");
  Check(JournalDocument(1, "", {{"id", 1}})->at("journal_format") == "server-json", "legacy server envelope");
  chest->mutable_chestparams()->add_chestitems()->set_count(5);
  Check(feed.SaveBattle(wire.id(), *doc, always), "journal precedes chest");
  const auto battle = feed.BattlePath(wire.id());
  LocalFeed  next(store.Generation(), options, root);
  next.UpdateBattles({{77, chest->SerializeAsString()}}, always);
  const auto updated = json::parse(std::ifstream(battle));
  Check(updated.at("inventory_chests").contains("77") && updated.at("journal") == doc->at("journal"),
        "a late chest updates the original battle after restart");
  chest->mutable_commonparams()->set_refid(78);
  next.UpdateBattles({{78, chest->SerializeAsString()}}, always);
  auto reconfigured         = options;
  reconfigured.battle_limit = 12;
  LocalFeed resized(store.Generation(), reconfigured, root, &next);
  wire.set_id(wire.id() + 1);
  doc = JournalDocument(wire.id(), wire.SerializeAsString(), {});
  Check(resized.SaveBattle(wire.id(), *doc, always)
            && json::parse(std::ifstream(next.BattlePath(wire.id()))).at("inventory_chests").contains("78")
            && json::parse(std::ifstream(battle)) == updated
            && !std::filesystem::exists(root / "battles" / "chests.jsonl"),
        "an early chest survives limit reload and joins only its own journal without a separate archive");
  const auto legacy     = json::parse(R"({"id":42,"chest_drop":{"chests_gained":[{"params":{"ref_id":78}}]}})");
  auto       legacy_doc = JournalDocument(42, "", legacy);
  Check(resized.SaveBattle(42, *legacy_doc, always) && legacy_doc->at("inventory_chests").contains("78"),
        "legacy server JSON matches numeric chest references");
  LocalFeed other(store.Generation(), reconfigured, temp / "other", &resized);
  auto      isolated = JournalDocument(42, "", legacy);
  Check(other.SaveBattle(42, *isolated, always) && isolated->at("inventory_chests").empty(),
        "a different profile cannot inherit chest observations");
#if _WIN32
  LocalFeed  reader(store.Generation(), reconfigured, other.root);
  const auto held = other.BattlePath(42);
  {
    std::unique_ptr<FILE, decltype(&std::fclose)> locked(_wfsopen(held.c_str(), L"rb", _SH_DENYRW), &std::fclose);
    Check(locked && !std::ifstream(held), "hold a real exclusive reader during indexing");
    reader.UpdateBattles({}, always);
  }
  reader.UpdateBattles({{78, chest->SerializeAsString()}}, always);
  Check(json::parse(std::ifstream(held)).at("inventory_chests").contains("78"),
        "an unlocked journal receives its late chest without restarting");
  reconfigured.battle_limit = 1;
  LocalFeed pruning(store.Generation(), reconfigured, other.root);
  pruning.UpdateBattles({}, always);
  {
    std::unique_ptr<FILE, decltype(&std::fclose)> locked(_wfsopen(held.c_str(), L"rb", _SH_DENYRW), &std::fclose);
    auto                                          newer = JournalDocument(43, "", {{"id", 43}});
    Check(locked && pruning.SaveBattle(43, *newer, always), "an exclusive reader cannot block new battle writes");
  }
  pruning.UpdateBattles({}, always);
  Check(!std::filesystem::exists(held) && std::filesystem::exists(pruning.BattlePath(43)),
        "pruning resumes after the oldest journal is unlocked");
#endif

  // Use a fresh profile. A backfill and late chest updates need not be in battle order.
  const auto archive = temp / "retention";
  LocalFeed  history(store.Generation(), options, archive);
  std::filesystem::create_directories(archive / "battles");
  std::ofstream(history.BattlePath(1)) << "unrelated";
  std::ofstream(history.BattlePath(2)) << JournalDocument(42, "", {{"id", 42}})->dump();
  std::filesystem::create_directory(history.BattlePath(3));
  for (uint64_t id = 310; id >= 10; --id)
    std::ofstream(history.BattlePath(id)) << JournalDocument(id, "", {{"id", id}})->dump();
  history.UpdateBattles({}, always);
  Check(!std::filesystem::exists(history.BattlePath(10)) && std::filesystem::exists(history.BattlePath(11))
            && !history.NeedsBattle(10, always) && history.NeedsBattle(311, always),
        "startup keeps the newest 300 and skips subsequent downloads below the retained window");
  options.battle_limit = 2;
  LocalFeed reduced(store.Generation(), options, archive);
  reduced.UpdateBattles({}, [] { return false; });
  Check(std::filesystem::exists(history.BattlePath(11)), "a retired writer cannot prune");
  reduced.UpdateBattles({}, always);
  auto more = JournalDocument(311, "", {{"id", 311}});
  Check(!std::filesystem::exists(history.BattlePath(308)) && std::filesystem::exists(history.BattlePath(309))
            && !reduced.SaveBattle(311, *more, [] { return false; }) && std::filesystem::exists(history.BattlePath(309))
            && reduced.SaveBattle(311, *more, always) && !std::filesystem::exists(history.BattlePath(309))
            && std::filesystem::exists(history.BattlePath(310)) && std::filesystem::exists(history.BattlePath(311)),
        "lowering the limit works without a new battle, then a successful write advances the window");
  Check(std::filesystem::is_regular_file(history.BattlePath(1))
            && std::filesystem::is_regular_file(history.BattlePath(2))
            && std::filesystem::is_directory(history.BattlePath(3)) && json::parse(std::ifstream(battle)) == updated,
        "unrelated files, mismatched envelopes, directories and other profiles survive retention");
  store.Apply(Stream::kProfile, {{"other", {{"uid", "other"}}}}, Update::kFull);
  Check(LocalAccount::Owner(store).empty(), "conflicting profile fails closed");
  settings->options.battlelogs = false;
  settings->local.battlelogs   = true;
  Check(ProcessorFor(EntityGroup::Kind::BattleResultHeaders) && !ProcessorFor(EntityGroup::Kind::AllianceProfiles)
            && !ProcessorFor(EntityGroup::Kind::UserProfiles),
        "local-only capture never enables name caches");
  settings->local              = {};
  settings->options.battlelogs = true;
}

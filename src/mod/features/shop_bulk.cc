#include "features/bulk_menu.h"
#include "features/bulk_probe.h"
#include "features/features.h"
#include "features/search_focus.h"
#include "features/store_prompt.h"
#include "file.h"
#include "frame.h"
#include "game/shop_choices.h"
#include "local_files.h"

#include <chrono>
#include <fstream>
#include <il2cpp/hook.h>
#include <spdlog/fmt/chrono.h>
#include <spdlog/spdlog.h>

namespace bulk_copy
{
namespace
{
  using namespace shop_choices;
  namespace fs = std::filesystem;
  struct State {
    Scope     scope;
    Choices   live, persisted;
    bool      settled{};
    Context*  context{};
    Manager*  shop{};
    SectionID section{};
    bool      operator==(const State&) const = default;
  };

  struct Ribbon {
    Menu                                  menu;
    Retry                                 retry;
    bool                                  observed{};
    SectionID                             section{};
    std::optional<State>                  shown;
    il2cpp::GcHandle                      header, canvas;
    int                                   layout_frames{};
    std::chrono::steady_clock::time_point next_tab_check{};
  };
  auto&                  ribbon = *new Ribbon;
  RefineSelectionHeader* Header()
  { return ribbon.header.Get<RefineSelectionHeader>(); }

  std::string Checksum(std::string_view bytes)
  { return data_sync::DestinationFingerprint("bulk-copy-1", bytes); }
  fs::path Path(const Scope& scope)
  { return File::Path(File::Config()).parent_path() / "bulk-copies" / (scope.owner + "-" + scope.key + ".snapshot"); }

  std::optional<std::string> ReadBytes(const fs::path& path, size_t limit)
  {
    std::error_code ec;
    auto            length = fs::file_size(path, ec);
    if (ec || !length || length > limit)
      return {};
    std::ifstream stream(path, std::ios::binary);
    std::string   bytes(length, '\0');
    if (!stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size())) || stream.peek() != EOF)
      return {};
    return bytes;
  }

  std::optional<Snapshot> ReadSnapshot(const Scope& scope)
  {
    auto bytes = ReadBytes(Path(scope), MaxBytes);
    return bytes ? Decode(scope, *bytes, Checksum) : std::nullopt;
  }

  fs::path HistoryPath(const Scope& scope)
  { return Path(scope).replace_extension(".history"); }

  std::optional<History> ReadHistory(const Scope& scope)
  {
    std::error_code ec;
    const auto      path = HistoryPath(scope);
    if (!fs::exists(path, ec) && !ec)
      return History{};
    auto bytes = ReadBytes(path, HistoryBytes);
    return bytes ? DecodeHistory(scope, *bytes, Checksum) : std::nullopt;
  }

  bool WriteHistory(const Scope& scope, const History& before, const History& rows)
  {
    if (rows == before)
      return true;
    auto            bytes = EncodeHistory(scope, rows, Checksum);
    auto            path  = HistoryPath(scope);
    std::error_code ec;
    std::string     error;
    fs::create_directories(path.parent_path(), ec);
    return !ec && !bytes.empty() && ReadHistory(scope) == before && data_sync::ReplaceFileContents(path, bytes, error)
           && ReadHistory(scope) == rows;
  }

  Scope CurrentScope(std::string key)
  {
    auto user = User();
    if (user.empty())
      return {};
    return {data_sync::DestinationFingerprint(File::Config(), user), Version(), std::move(key)};
  }

  std::optional<Choices> ReadList(Strings* list, const char* which, std::string* why)
  {
    auto fail = [&](const char* detail, int row = 0) -> std::optional<Choices> {
      if (why)
        *why = fmt::format("{} list: {}{}", which, detail, row ? " at row " + std::to_string(row) : "");
      return {};
    };
    auto root = il2cpp::GcHandle::Strong(list);
    if (!root)
      return fail("not available");
    auto count = list->TryCall<"get_Count", int32_t>();
    if (!count || count.value < 0 || count.value > static_cast<int>(MaxChoices))
      return fail("invalid count");
    Choices result;
    for (int i = 0; i < count.value; i++) {
      const auto entry = list->TryCall<"get_Item", Il2CppString*(int32_t)>(i);
      if (!entry || !entry.value)
        return fail("unreadable entry", i + 1);
      auto text = il2cpp::ToUtf8(entry.value);
      if (!Add(result, text)) {
        Choices one;
        return fail(Add(one, text) ? "duplicate bundle" : "invalid ID or quantity", i + 1);
      }
    }
    return result;
  }

  // Only an open drawer can display an unsettled binding. No write, history
  // hook or confirmation may use the relaxed display path.
  std::optional<State> Observe(bool diagnostic = false, Ids* removed = nullptr, Manager* purging = nullptr,
                               std::string* why = nullptr)
  {
    const bool preview = diagnostic && why && !removed && !purging;
    auto       fail    = [&](const char* reason) -> std::optional<State> {
      if (why)
        *why = reason;
      return {};
    };
    auto       section  = Hub::CurrentSection();
    const bool refining = shop_choices::Refinery(section);
    if (!refining && section != SectionID::Shop_MainFactions)
      return fail("Waiting for a supported store.");
    auto* shop  = Manager::Existing();
    auto* prefs = Preferences::Existing();
    if (!shop || (purging && shop != purging))
      return fail("Waiting for the store manager.");
    if (!prefs)
      return fail("Waiting for saved preferences.");
    if (!Manager::Class::HasField<"_mainContext", Context*>())
      return fail("Store context field unavailable.");
    if (!Manager::Class::HasField<"_hasLoadedPersistedRefineSelection", bool>())
      return fail("Selection load flag unavailable.");
    bool loaded = shop->Field<"_hasLoadedPersistedRefineSelection", bool>();
    if (!loaded && !preview)
      return {};
    auto* main    = shop->Field<"_mainContext", Context*>();
    auto* context = purging ? main : CurrentContext(Header());
    if (!context)
      return fail("Waiting for the store header to bind.");
    if (!main)
      return fail("Waiting for the main store context.");
    if (context != main && !preview)
      return {};
    if (!diagnostic && !context->Ready())
      return {};
    auto key = shop->TryCall<"GetPersistentPrefsKey", Il2CppString*(SectionID)>(section);
    if (!key || !key.value)
      return fail("Cannot read the store preference key.");
    if (!il2cpp::Equals(key.value, refining ? bulk_copy::Refinery : Factions))
      return fail("The store preference key does not match.");
    auto selection = context->TryCall<"get_BulkSelectionContainer", Container*>();
    if (!selection || !selection.value)
      return fail("Waiting for the bulk selection container.");
    if (context != main) {
      auto shared = main->TryCall<"get_BulkSelectionContainer", Container*>();
      if (!shared || shared.value != selection.value)
        return fail("Store and header selections do not match.");
    }
    auto scope = CurrentScope(il2cpp::ToUtf8(key.value));
    if (!scope.Valid())
      return fail(scope.owner.empty() ? "Waiting for the local account." : "Waiting for the client version.");
    il2cpp::Object* filter = nullptr;
    if (refining) {
      auto categories = shop->TryCall<"get_RefineryShopCategories", il2cpp::Object*>();
      if (!categories || !categories.value)
        return fail("Waiting for Refinery categories.");
      filter = categories.value;
    }
    // Same serializer and section filter as ShopSceneManager.SaveBulkSelectionCollection.
    auto serialized = selection.value->TryCall<"GetBulkSelectionStringList", Strings*(il2cpp::Object*)>(filter);
    if (!serialized)
      return fail("Cannot read live bulk selections.");
    auto live = ReadList(serialized.value, "Live", why);
    if (!live)
      return {};
    auto persisted = prefs->TryCall<"GetStringList", Strings*(Il2CppString*, bool)>(key.value, false);
    if (!persisted)
      return fail("Cannot read saved bulk selections.");
    auto previous = persisted.value ? ReadList(persisted.value, "Saved", why) : std::optional<Choices>{Choices{}};
    if (!previous)
      return {};

    if (removed) {
      auto ids  = selection.value->TryCall<"GetDeselectedBundleIds", il2cpp::Object*(il2cpp::Object*)>(filter);
      auto root = il2cpp::GcHandle::Strong(ids ? ids.value : nullptr);
      if (!root)
        return {};
      auto n = ids.value->TryCall<"get_Count", int32_t>();
      if (!n || n.value < 0 || n.value > int(MaxChoices))
        return {};
      for (int32_t i = 0; i < n.value; ++i) {
        auto id = ids.value->TryCall<"get_Item", int64_t(int32_t)>(i);
        if (!id || id.value <= 0)
          return {};
        removed->insert(id.value);
      }
    }
    const char* reason = !loaded           ? "Waiting for the saved selection load flag."
                         : context != main ? "Waiting for the main store binding."
                                           : context->WaitReason();
    if (!reason)
      reason = selection.value->WaitReason();
    if (!reason && previous != live)
      reason = "Live and saved selections differ.";
    if (why && reason)
      *why = reason;
    bool settled = !reason;
    if (!diagnostic && !settled)
      return {};
    return State{scope, std::move(*live), std::move(*previous), settled, context, shop, section};
  }

  std::string Receipt(const Snapshot& copy)
  {
    return fmt::format("{} selections saved on {:%Y-%m-%d at %H:%M} UTC", copy.entries.size(),
                       fmt::gmtime(static_cast<std::time_t>(copy.saved)));
  }

  std::string Save(const State& state)
  {
    if (state.live.empty())
      return "No selections to save. The previous copy is unchanged.";
    auto            path = Path(state.scope);
    const Snapshot  snap{std::time(nullptr), state.live};
    auto            bytes = Encode(state.scope, snap, Checksum);
    std::string     error;
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec || bytes.empty() || !data_sync::ReplaceFileContents(path, bytes, error) || ReadSnapshot(state.scope) != snap)
      return "Could not verify a local copy. Check the settings folder permissions.";
    return Receipt(snap);
  }

  Label Describe(Bundle* item)
  {
    auto group   = item->TryCall<"get_Category", Il2CppString*()>();
    auto faction = item->TryCall<"get_FactionsID", int64_t()>();
    return {Clean(item->LocalizedName()),
            CategoryKey(group && group.value ? Clean(il2cpp::ToUtf8(group.value)) : "", faction ? faction.value : 0)};
  }

  StoreTab CurrentTab(const State& state)
  {
    auto* context = state.context;
    if (state.scope.key == Factions) {
      auto selected = context->TryCall<"get_SelectedFactionData", il2cpp::Object*()>();
      if (!selected || !selected.value)
        return {};
      auto id = selected.value->TryCall<"get_ID", int64_t()>();
      if (!id || id.value <= 0)
        return {};
      auto category = CategoryKey("factions", id.value);
      auto spec     = selected.value->TryCall<"get_Spec", il2cpp::Object*()>();
      if (spec && spec.value) {
        auto name = spec.value->TryCall<"get_Name", Il2CppString*()>();
        if (name && name.value)
          if (auto title = Clean(il2cpp::ToUtf8(name.value)); !title.empty())
            return {category, title};
      }
      return {category, CategoryTitle(category)};
    }
    auto category = context->TryCall<"get_ShopCategory", Category()>();
    if (!category)
      return {};
    auto name = Category::Class::TryCall<"EnumToKey", Il2CppString*(int32_t)>(category.value.value);
    if (!name || !name.value)
      return {};
    auto key = NameKey(CategoryKey(Clean(il2cpp::ToUtf8(name.value)), 0));
    if (!key.starts_with("refining "))
      return {};
    return {key, CategoryTitle(key)};
  }

  OfferFacts Facts(Bundle* item)
  {
    OfferFacts facts;
    auto       type = item->TryCall<"get_BundleTypeString", Il2CppString*()>();
    if (type && type.value)
      facts.type = Clean(il2cpp::ToUtf8(type.value));
    auto store       = item->TryCall<"get_StoreBundleId", int64_t()>();
    facts.store_read = bool(store);
    if (store)
      facts.store_id = store.value;
    auto native = item->TryCall<"get_Id", int64_t()>();
    if (native)
      facts.native_id = native.value;
    auto secondary = item->TryCall<"get_SecondaryBundleId", int64_t()>();
    if (secondary)
      facts.secondary = secondary.value;
    facts.groups     = probe::StoreGroups(item);
    auto requirement = item->TryCall<"get_TierRequirement", il2cpp::Object*()>();
    if (requirement && requirement.value) {
      auto index = requirement.value->TryCall<"get_RequiredTierIndex", int64_t()>();
      if (index && index.value >= 0)
        facts.standing = index.value;
    }
    return facts;
  }

  // A selection can disappear while the native list is being rebuilt. Record
  // only transitions observed across one operation on the same player and store.
  void RecordChange(const State& before, const State& after, Change source, const Ids& removed = {})
  {
    if (before.scope != after.scope || before.context != after.context || before.shop != after.shop
        || before.section != after.section)
      return;
    const auto& was = source == Change::Confirmed ? before.persisted : before.live;
    if (source == Change::Purged && was == after.live)
      return;
    auto previous = ReadHistory(after.scope);
    if (!previous)
      return;
    History rows = *previous;
    Compare(rows, after.live, was, source, removed);
    for (auto& [id, row] : rows) {
      if (row.label.name.empty() && (was.contains(id) || after.live.contains(id)))
        if (auto* bundle = after.shop->Find(id, after.scope.key))
          row.label = Describe(bundle);
    }
    if (source != Change::First && was != after.live) {
      const auto dropped = std::ranges::count_if(was, [&](auto& e) { return !after.live.contains(e.first); });
      const auto added   = std::ranges::count_if(after.live, [&](auto& e) { return !was.contains(e.first); });
      spdlog::info("[BulkSelections] {} {} dropped={} added={} explicit_removals={}", after.scope.key,
                   source == Change::Purged      ? "cleanup"
                   : source == Change::Confirmed ? "edit"
                                                 : "restore",
                   dropped, added, removed.size());
    }
    if (!WriteHistory(after.scope, *previous, rows)) {
      static bool warned = false;
      if (!std::exchange(warned, true))
        spdlog::warn("[BulkSelections] Could not update the local selection history");
    }
  }

  // Diagnostics are observers. Always run the game's callback exactly once,
  // including when an identifier, context or local file is unavailable.
  void Confirm(auto original, RefineSelectionHeader* header)
  {
    Ids                  removed;
    std::optional<State> before;
    try {
      if (!ModSessionSuspended() && Header() == header)
        before = Observe(true, &removed);
    } catch (...) {
    }
    original(header);
    try {
      if (before && !ModSessionSuspended() && Header() == header)
        if (auto after = Observe())
          RecordChange(*before, *after, Change::Confirmed, removed);
    } catch (...) {
    }
  }

  void Purge(auto original, Manager* shop, Category category, il2cpp::List<Bundle*>* available)
  {
    std::optional<State> before;
    try {
      if (!ModSessionSuspended())
        before = Observe(true, nullptr, shop);
    } catch (...) {
    }
    original(shop, category, available);
    try {
      if (before && !before->live.empty() && !ModSessionSuspended())
        if (auto after = Observe(true, nullptr, shop))
          RecordChange(*before, *after, Change::Purged);
    } catch (...) {
    }
  }

  std::string Availability(Manager* shop, Bundle* item, uint32_t q)
  {
    auto loading = item->TryCall<"get_IsLoading", bool>();
    if (loading && loading.value)
      return "Loading";
    if (q && !shop->Supports(item, q))
      return "Quantity unavailable";
    auto cooldown = item->TryCall<"get_HasActiveCooldown", bool>();
    if (cooldown && cooldown.value)
      return "On cooldown";
    auto limited = item->TryCall<"get_IsLimitedPurchase", bool>();
    if (limited && limited.value) {
      auto left = item->TryCall<"get_PurchasesRemaining", int32_t>();
      if (left && left.value == 0)
        return "Purchase limit reached";
    }
    if (q) {
      auto affordable = item->TryCall<"IsBundleSelectedAffordable", bool(uint32_t)>(q);
      if (affordable && !affordable.value)
        return "Insufficient resources";
    }
    return {};
  }

  fs::path ScienceTracePath(std::string_view group, const std::string& filename)
  { return File::Path(File::Config()).parent_path() / "science" / group / filename; }

  // Keep the latest non-empty comparison separately. If pending selections
  // resolve during the next read we still need the before/after evidence.
  bool Capture(const State& state, const Comparison& lists, const History& history, const Choices& backup,
               const Catalog& catalog, const std::map<int64_t, il2cpp::GcHandle>& retained, bool complete)
  {
    using probe::Json;
    const auto  start  = Retry::Clock::now();
    const auto& scope  = state.scope;
    const auto  prefix = scope.owner + "-" + scope.key;
    const auto  path   = ScienceTracePath("claims", prefix + ".observed.json");
    const auto  when   = std::time(nullptr);
    Json        doc{{"version", 1},        {"store", scope.key},       {"client", scope.client},
                    {"observed_at", when}, {"settled", state.settled}, {"complete", complete}};
    auto&       matches = doc["matches"] = Json::array();
    auto&       observed = doc["offers"] = Json::object();
    // A clean install has no historical labels yet. Keep a small index so
    // older lists can be compared offline without importing their state.
    auto& loaded = doc["loaded"] = Json::object();
    for (auto& [id, offer] : catalog) {
      loaded[std::to_string(id)] = {
          {"name", offer.label.name},
          {"category", offer.label.category},
          {"bulk_eligible", offer.reason == "Eligibility unknown" ? Json(nullptr) : Json(offer.eligible)}};
    }
    Ids  wanted;
    auto quantity = [](const Choices& map, int64_t id) { return map.contains(id) ? map.at(id) : 0u; };
    for (auto& [old, ids] : lists.namesakes) {
      auto& prior = history.at(old);
      matches.push_back({{"missing", old},
                         {"name", prior.label.name},
                         {"category", prior.label.category},
                         {"last", prior.last},
                         {"removed", prior.removed},
                         {"saved", quantity(state.persisted, old)},
                         {"backup", quantity(backup, old)},
                         {"candidates", ids}});
      wanted.insert(ids.begin(), ids.end());
    }
    // Only reuse an actual previous observation of this exact ID and
    // profile. Unobserved historical costs cannot be reconstructed by name.
    constexpr size_t limit = 4 * 1024 * 1024;
    if (!lists.unseen.empty()) {
      if (auto bytes = ReadBytes(path, limit)) {
        auto prior = Json::parse(*bytes, nullptr, false);
        if (prior.is_object() && prior["version"] == 1 && prior["store"] == scope.key && prior["offers"].is_object()) {
          for (auto& row : lists.unseen) {
            auto key = std::to_string(row.id);
            if (prior["offers"].contains(key))
              observed[key] = std::move(prior["offers"][key]);
          }
        }
      }
    }
    size_t captured = 0;
    auto   record   = [&](int64_t id) {
      auto key = std::to_string(id);
      if (observed.contains(key) || !catalog.contains(id))
        return;
      auto& offer  = catalog.at(id);
      auto& f      = offer.facts;
      auto& row    = observed[key];
      row          = {{"at", when},
                      {"client", scope.client},
                      {"name", offer.label.name},
                      {"category", offer.label.category},
                      {"bulk_eligible", offer.reason == "Eligibility unknown" ? Json(nullptr) : Json(offer.eligible)},
                      {"availability", offer.reason},
                      {"selected", quantity(state.live, id)},
                      {"saved", quantity(state.persisted, id)},
                      {"backup", quantity(backup, id)},
                      {"type", f.type},
                      {"store_id", f.store_read ? Json(f.store_id) : Json(nullptr)},
                      {"id", f.native_id ? Json(*f.native_id) : Json(nullptr)},
                      {"secondary", f.secondary ? Json(*f.secondary) : Json(nullptr)},
                      {"store_groups", f.groups ? Json(*f.groups) : Json(nullptr)},
                      {"standing", f.standing ? Json(*f.standing) : Json(nullptr)}};
      auto  handle = retained.find(id);
      auto* item   = handle == retained.end() ? nullptr : handle->second.Get<Bundle>();
      if (item && captured < 512) {
        row["details"] = probe::Details(item);
        ++captured;
      }
    };
    for (auto id : wanted)
      record(id);
    for (auto& [id, prior] : history)
      record(id);
    if (loaded.empty() && matches.empty())
      return true;
    auto bytes = doc.dump(-1, ' ', false, Json::error_handler_t::replace);
    if (bytes.size() > limit)
      return false;
    std::error_code ec;
    std::string     error;
    fs::create_directories(path.parent_path(), ec);
    bool ok = !ec && data_sync::ReplaceFileContents(path, bytes, error);
    if (ok && !matches.empty())
      ok = data_sync::ReplaceFileContents(ScienceTracePath("claims", prefix + ".matches.json"), bytes, error);
    spdlog::info("[BulkSelections] {} trace={} missing_ids={} candidate_ids={} details={} elapsed_ms={}", scope.key, ok,
                 matches.size(), wanted.size(), captured,
                 std::chrono::duration_cast<std::chrono::milliseconds>(Retry::Clock::now() - start).count());
    return ok;
  }

  bool observing_edits{};

  Report Review(const State& state)
  {
    Report report;
    report.title           = state.scope.key == Factions ? "Faction claims" : "Refinery claims";
    auto          snap     = ReadSnapshot(state.scope);
    const Choices backup   = snap ? snap->entries : Choices{};
    auto          previous = ReadHistory(state.scope);
    History       history  = previous.value_or(History{});
    if (snap)
      Remember(history, backup);
    else if (auto bytes = ReadBytes(Path(state.scope), MaxBytes))
      Remember(history, HistoricalChoices(state.scope, *bytes, Checksum));
    Remember(history, state.persisted);
    if (state.settled)
      Compare(history, state.live, {}, Change::First);
    else
      Remember(history, state.live);
    std::set<std::string> tracked_names;
    for (auto& [id, prior] : history)
      if (!prior.label.name.empty())
        tracked_names.insert(NameKey(prior.label.name));
    std::map<int64_t, il2cpp::GcHandle> retained;
    Catalog                             catalog;
    bool                                failed = false;
    auto                                visit  = [&](Bundle* item) {
      auto id = item->TryCall<"get_BundleId", int64_t>();
      if (!id || id.value <= 0) {
        failed = true;
        return;
      }
      auto key = id.value;
      if (catalog.contains(key) || !state.shop->InStore(item, state.scope.key))
        return;
      auto eligible = item->TryCall<"get_IsEligibleForBulkSelection", bool>();
      if (!eligible)
        failed = true;
      auto& offer    = catalog[key];
      offer.label    = Describe(item);
      offer.eligible = eligible && eligible.value;
      bool relevant =
          history.contains(key) || (!offer.label.name.empty() && tracked_names.contains(NameKey(offer.label.name)));
      if (relevant && retained.size() < 1024)
        retained.emplace(key, il2cpp::GcHandle::Strong(item));
      if (offer.eligible || relevant)
        offer.facts = Facts(item);
      uint32_t quantity = state.live.contains(key) ? state.live.at(key) : backup.contains(key) ? backup.at(key) : 0;
      if (auto it = history.find(key); it != history.end()) {
        if (!quantity)
          quantity = it->second.last;
        if (!offer.label.name.empty() || it->second.label.name.empty())
          it->second.label = offer.label;
      }
      offer.reason = !eligible         ? "Eligibility unknown"
                     : !eligible.value ? "No longer bulk eligible"
                                       : Availability(state.shop, item, quantity);
    };
    bool complete = state.shop->VisitCache(state.context, state.scope.key == bulk_copy::Refinery, visit);
    // A category may be cold. Check each historical ID individually before
    // calling it unseen. A matching title is never a substitute for the ID.
    for (const auto& [id, record] : history)
      if (!catalog.contains(id))
        if (auto* item = state.shop->Find(id, state.scope.key))
          visit(item);
    complete          = complete && !failed && !catalog.empty();
    report.lists      = Inspect(history, catalog, state.live, backup, state.persisted, state.settled, complete);
    const auto& lists = report.lists;
    spdlog::info("[BulkSelections] {} selected={} saved={} loaded={} in_list={} changes={} unseen={} "
                 "duplicate_titles={} selected_together={} unseen_with_name_match={} settled={} complete={}",
                 state.scope.key, state.live.size(), state.persisted.size(), catalog.size(), lists.available.size(),
                 lists.changes.size(), lists.unseen.size(), lists.repeated_names, lists.co_selected_names,
                 lists.unseen_name_matches, state.settled, complete);
    const OfferGroups groups(lists);
    std::string       types;
    for (auto& [kind, count] : groups.types) {
      if (types.size() > 160) {
        types += " ...";
        break;
      }
      types += fmt::format(" {}={}", kind.substr(0, 32), count);
    }
    spdlog::info("[BulkSelections] {} store_ids={} zero={} negative={} unreadable={} shared_ids={} "
                 "co_selected_groups={} varying_standing={} "
                 "standing_rules={} types={}",
                 state.scope.key, groups.with_store_id, groups.zero, groups.negative, groups.unavailable, groups.shared,
                 groups.simultaneous, groups.differing_standing, groups.standing_rules, types);
    auto aliases = [&](const char* field, const AliasGroups& g) {
      spdlog::info("[BulkSelections] {} {} positive={} unreadable={} shared={} co_selected={} mixed_titles={}",
                   state.scope.key, field, g.positive, g.missing, g.shared, g.simultaneous, g.mixed_names);
    };
    aliases("Id", groups.native);
    aliases("SecondaryBundleId", groups.secondary);
    aliases("StoreGroupIds", groups.memberships);
    spdlog::info("[BulkSelections] {} id_equals_bundle={} empty_store_groups={}", state.scope.key,
                 groups.native_is_bundle, groups.empty_groups);
    try {
      if (!Capture(state, lists, history, backup, catalog, retained, complete))
        spdlog::warn("[BulkSelections] Could not save variant evidence");
    } catch (...) {
      spdlog::warn("[BulkSelections] Could not inspect variants");
    }
    bool stored     = previous && (!state.settled || WriteHistory(state.scope, *previous, history));
    report.can_copy = state.settled && stored;
    report.status   = !observing_edits ? "Edit diagnostics unavailable. Compare selections manually."
                      : !stored        ? "History unavailable. Check the local file in Settings."
                      : !state.settled ? "Selections still resolving or unsaved. Finish editing and refresh."
                      : !complete      ? "Partial cache. Visit more categories, then refresh."
                      : snap           ? Receipt(*snap)
                                       : "No local backup for this client.";
    return report;
  }

  std::string Restore(const State& state, const Snapshot& snap, const History& history)
  {
    auto*                               context = state.context;
    std::map<int64_t, il2cpp::GcHandle> items;
    auto                                plan = Reconcile(snap, state.live, [&](int64_t id, uint32_t q) {
      if (!AllowsRestore(history, id))
        return false;
      auto root = il2cpp::GcHandle::Strong(state.shop->Compatible(id, q, state.scope.key));
      if (!root)
        return false;
      items.emplace(id, std::move(root));
      return true;
    });
    if (plan.missing.empty())
      return fmt::format("No missing selections to add. Kept {}. Skipped {} unavailable or removed choices.", plan.kept,
                         plan.skipped);
    if (Observe() != state || ReadHistory(state.scope) != history
        || !Manager::Class::Method<void(bool)>("SaveBulkSelectionCollection")
        || !Context::Class::Method<void()>("ClearBundleSelectionChanges")
        || !Context::Class::Method<void(Bundle*, uint32_t)>("SetBundleQuantityForBulkSelection"))
      return "The store changed or is unavailable. Reopen the store and try again.";
    Choices expected = state.live;
    expected.insert(plan.missing.begin(), plan.missing.end());
    for (auto [id, q] : plan.missing) {
      auto* bundle = items.at(id).Get<Bundle>();
      if (!context->TryCall<"SetBundleQuantityForBulkSelection", void(Bundle*, uint32_t)>(bundle, q)) {
        context->TryCall<"ClearBundleSelectionChanges", void()>();
        return "Selection unavailable. Reopen the store to refresh your choices.";
      }
    }
    auto saved = state.shop->TryCall<"SaveBulkSelectionCollection", void(bool)>(true);
    if (auto* header = Header(); CurrentContext(header) == context)
      header->TryCall<"RefreshDataAndAnimations", void()>();
    auto after = Observe();
    if (!saved || !after || after->scope != state.scope || after->live != expected)
      return "Could not verify every choice. Reopen the store and review your selections. Your local copy is "
             "unchanged.";
    RecordChange(state, *after, Change::Restored);
    return fmt::format(
        "Restored {} missing selections. Kept {}. Skipped {} unavailable or removed choices. Nothing was claimed.",
        plan.missing.size(), plan.kept, plan.skipped);
  }

  bool OpenCopy(const State& state)
  {
    auto history = ReadHistory(state.scope);
    if (!history || !state.settled)
      return false;
    auto            snap = ReadSnapshot(state.scope);
    std::error_code ec;
    auto            status = snap                                ? Receipt(*snap)
                             : fs::exists(Path(state.scope), ec) ? "Local copy incompatible or unreadable."
                                                                 : "No local copy for this account.";
    auto message = fmt::format("{} selections across this store. {}\n\nSave replaces the whole store backup, even when "
                               "filtered. Restore adds missing "
                               "IDs, skips confirmed removals and keeps current quantities. It never claims anything.",
                               state.live.size(), status);
    std::vector<ModDialogButton> buttons{{"cancel", "CANCEL"}};
    if (!state.live.empty())
      buttons.push_back({"save", "SAVE LOCAL COPY"});
    if (snap)
      buttons.push_back({"restore", "RESTORE LOCAL COPY"});
    if (!observing_edits)
      message += "\nEdit tracking unavailable. Review your older selections before restoring.";
    return store_prompt::Open(state.scope.key == Factions ? "All Factions" : "Entire Refinery", message,
                              std::move(buttons), [state, snap, history](std::string_view action) -> std::string {
                                try {
                                  auto now = Observe();
                                  if (!now || *now != state || ReadSnapshot(state.scope) != snap
                                      || ReadHistory(state.scope) != history)
                                    return "Selections changed. Reopen the menu and review them again.";
                                  if (action == "save")
                                    return Save(*now);
                                  if (action == "restore" && snap)
                                    return Restore(*now, *snap, *history);
                                } catch (...) {
                                }
                                return "Local selections unavailable.";
                              });
  }

  void Close()
  {
    ribbon.menu.Close();
    ribbon.shown.reset();
    ribbon.retry = {};
  }

  void Forget()
  { ribbon = {}; }

  void Release()
  {
    ribbon.menu.Clear();
    Forget();
  }

  bool ReadDrawer(bool automatic)
  {
    const auto  now = Retry::Clock::now();
    std::string why;
    auto        state     = Observe(true, nullptr, nullptr, &why);
    auto&       retry     = ribbon.retry;
    const bool  recovered = !retry.reason.empty() && why.empty();
    const bool  changed   = retry.Schedule(now, why);
    if (changed || (!automatic && !why.empty()))
      spdlog::info("[BulkSelections] {} {} reason={}", shop_choices::Refinery(ribbon.section) ? "Refinery" : "Factions",
                   state ? "preview" : "waiting", why);
    // On a persistent difference never walk the catalog or touch files
    // again just because a timer expired.
    if (automatic && !changed && state == ribbon.shown)
      return false;
    if (!state) {
      ribbon.shown.reset();
      ribbon.menu.SelectTab({});
      ribbon.menu.Set(
          {{}, why, shop_choices::Refinery(ribbon.section) ? "Refinery claims" : "Faction claims", false, true});
      return true;
    }
    auto tab    = CurrentTab(*state);
    auto report = Review(*state);
    if (!why.empty())
      report.status = "Preview only. " + why + " Checking again.";
    spdlog::info("[BulkSelections] tab={} in_tab={} recovered={}", tab.category.empty() ? "unknown" : tab.category,
                 std::ranges::count_if(report.lists.available,
                                       [&](auto& row) { return NameKey(row.label.category) == tab.category; }),
                 recovered);
    ribbon.shown = std::move(state);
    ribbon.menu.SelectTab(std::move(tab));
    ribbon.menu.Set(std::move(report));
    ribbon.next_tab_check = now + std::chrono::milliseconds(200);
    return true;
  }

  void UpdateMenu(RefineSelectionHeader* header)
  {
    if (!ribbon.menu.Expanded()) {
      if (ribbon.menu.Open())
        Close();
      return;
    }

    auto action = ribbon.menu.Open() ? ribbon.menu.Read() : Action::Open;
    if (action == Action::Close || store_prompt::Active() || ModSessionSuspended())
      return Close();
    auto* owner = ribbon.canvas.Get<CanvasController>();
    if (!unity::Alive(owner) || !owner->Visible() || Hub::CurrentSection() != ribbon.section) {
      spdlog::debug("[BulkSelections] Closing list after store changed");
      return Close();
    }
    // Only recheck the tab key while the drawer is open. Reuse the same
    // store-wide comparison while paging, typing or switching tabs.
    const auto now = std::chrono::steady_clock::now();
    if (ribbon.shown && CurrentContext(header) != ribbon.shown->context) {
      ribbon.shown.reset();
      action = Action::Refresh;
    }
    if (ribbon.shown && (now >= ribbon.next_tab_check || action == Action::Current)) {
      ribbon.next_tab_check = now + std::chrono::milliseconds(200);
      if (ribbon.menu.SelectTab(CurrentTab(*ribbon.shown)) && action == Action::None)
        action = Action::TabChanged;
    }
    const bool automatic = action == Action::None && ribbon.retry.Due(now);
    if (action == Action::None && !automatic)
      return;
    // The store's own Toggle received this pointer event. The global keyboard
    // guard also blocks non-modal canvases and isn't a pointer hit test.
    auto modal = GameMessageBox::TryCall<"get_IsMessageBoxVisible", bool()>();
    if (modal && modal.value) {
      spdlog::debug("[BulkSelections] List blocked by message box");
      return Close();
    }
    if (automatic || action == Action::Open || action == Action::Refresh) {
      if (!automatic)
        spdlog::info("[BulkSelections] {} claim list", action == Action::Open ? "Opening" : "Refreshing");
      try {
        if (!ReadDrawer(automatic))
          return;
      } catch (...) {
        ribbon.shown.reset();
        ribbon.menu.SelectTab({});
        if (ribbon.retry.Schedule(now, "Selection comparison failed."))
          spdlog::warn("[BulkSelections] Could not compare store selections");
        ribbon.menu.Set({{}, ribbon.retry.reason, "Bulk Claim", false, true});
      }
    } else if (action == Action::Backup) {
      auto state = Observe();
      if (!state || state != ribbon.shown)
        ribbon.menu.Error("Selections changed. Finish editing and refresh first.");
      else if (OpenCopy(*state))
        return Close();
      else
        ribbon.menu.Error("Cannot open confirmation. Check native settings hooks.");
    }
    auto* host = owner->transform();
    if (!host || !ribbon.menu.Draw(host->As<unity::RectTransform>(), action)) {
      spdlog::warn("[BulkSelections] Could not draw list on store canvas");
      Close();
    }
  }

  bool Layout(RefineSelectionHeader* header)
  {
    if (ribbon.canvas && ribbon.menu.Exists())
      return true;
    auto* owner   = CanvasController::Of(header);
    auto* host    = unity::Alive(owner) ? owner->transform() : nullptr;
    auto* parent  = host ? host->As<unity::RectTransform>() : nullptr;
    auto* label   = header->StatusText();
    auto* graphic = unity::Alive(label) ? label->Target() : nullptr;
    auto* text    = graphic ? graphic->As<unity::TMP_Text>() : nullptr;
    if (!parent || !unity::Alive(text) || !text->font())
      return false;
    ribbon.menu.Clear();
    ribbon.canvas = il2cpp::GcHandle::Strong(owner);
    if (!ribbon.canvas || !ribbon.menu.Create(parent, text->font())) {
      ribbon.menu.Clear();
      ribbon.canvas.Reset();
      return false;
    }
    const auto bounds = parent->rect();
    spdlog::debug("[BulkSelections] Claim list ready on {}x{} store canvas", bounds.width, bounds.height);
    return true;
  }

  void Refresh(auto original, RefineSelectionHeader* header)
  {
    original(header);
    if (ModSessionSuspended())
      return;
    auto section = Hub::CurrentSection();
    if (!shop_choices::Refinery(section) && section != SectionID::Shop_MainFactions)
      return;
    if (header != Header() || ribbon.section != section) {
      Release();
      ribbon.header  = il2cpp::GcHandle::Weak(header);
      ribbon.section = section;
    }
    ribbon.layout_frames = 3;
  }
  void Unbind(auto original, RefineSelectionHeader* header)
  {
    if (header == Header())
      Release();
    original(header);
  }

  void Frame()
  {
    if (!ribbon.header)
      return;
    auto* header = Header();
    if (!unity::ActiveAndEnabled(header)) {
      if (ribbon.layout_frames > 0)
        --ribbon.layout_frames;
      else
        Release();
      return;
    }
    try {
      if (ribbon.layout_frames > 0) {
        --ribbon.layout_frames;
        if (!Layout(header) && !ribbon.layout_frames)
          spdlog::warn("[BulkSelections] Could not attach claim list to store canvas");
        // Seed once per binding. Only opening or refreshing visits the catalog.
        if (!ribbon.observed && !ribbon.layout_frames) {
          if (auto state = Observe()) {
            ribbon.observed = true;
            if (!state->live.empty())
              RecordChange(*state, *state, Change::First);
          }
        }
      }
      if (ribbon.canvas)
        UpdateMenu(header);
    } catch (...) {
      spdlog::warn("[BulkSelections] Could not update claim list");
      Close();
    }
  }

  unity::TMP_InputField* ClaimField()
  { return ribbon.menu.Search(); }

  bool Install()
  {
    il2cpp::HookSet hooks("BulkSelections");
    IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(RefineSelectionHeader::Class::Method<void()>("UpdateSelectionWidgets")),
                    Refresh);
    IL2CPP_STAGE_AT(
        hooks, il2cpp::CheckedEntry(RefineSelectionHeader::Class::Method<void()>("OnAboutToReleaseContext")), Unbind);
    if (!hooks.Commit())
      return false;
    search_focus::Fields().RegisterDrawer(BulkClaimMenuOpen, search_focus::Request::Custom<Header, ClaimField>);
    return true;
  }

  bool InstallDiagnostics()
  {
    il2cpp::HookSet hooks("BulkSelectionHistory");
    IL2CPP_STAGE_AT(
        hooks, il2cpp::CheckedEntry(RefineSelectionHeader::Class::Method<void()>("OnConfirmSelectionButtonClicked")),
        Confirm);
    IL2CPP_STAGE_AT(
        hooks,
        il2cpp::CheckedEntry(Manager::Class::Method<void(Category, il2cpp::List<Bundle*>*)>("PurgeSelectedBundles")),
        Purge);
    observing_edits = hooks.Commit();
    return observing_edits;
  }
} // namespace
} // namespace bulk_copy

// Called from Settings. Resolve the active profile again on confirmation.
// Only a single local file is affected, never native game preferences.
void ClearBulkClaimData(bool factions, bool history)
{
  using namespace bulk_copy;
  try {
    auto scope = CurrentScope(std::string(factions ? bulk_copy::Factions : bulk_copy::Refinery));
    if (!scope.Valid()) {
      store_prompt::Open("Bulk Claim", "Sign in and try again.", {{"cancel", "CLOSE"}}, {});
      return;
    }
    auto        path  = history ? HistoryPath(scope) : Path(scope);
    auto        data  = ReadBytes(path, history ? HistoryBytes : MaxBytes);
    std::string title = std::string(factions ? "Faction " : "Refinery ") + (history ? "history" : "backup");
    if (!data) {
      store_prompt::Open(title, "No readable local file for this account.", {{"cancel", "CLOSE"}}, {});
      return;
    }
    std::string text =
        history ? "Forget previous selections and confirmed removals? An older backup may then offer removed items "
                  "again. Current and backed-up selections can reappear in history."
                : "Delete this backup? History will remain. You will need to save a new copy before restoring.";
    store_prompt::Open(title,
                       text + " This affects only this profile and account. Your store selections stay as they are.",
                       {{"cancel", "CANCEL"}, {"clear", "CLEAR"}},
                       [scope, path, data = std::move(data), history](std::string_view action) -> std::string {
                         try {
                           if (action != "clear" || CurrentScope(scope.key) != scope
                               || (history ? HistoryPath(scope) : Path(scope)) != path
                               || ReadBytes(path, history ? HistoryBytes : MaxBytes) != data)
                             return "The account or local file changed. Nothing was cleared.";
                           std::error_code ec;
                           if (std::filesystem::remove(path, ec) && !ec)
                             return "Cleared the local file. Your store selections are unchanged.";
                         } catch (...) {
                         }
                         return "Could not clear the local file.";
                       });
  } catch (...) {
  }
}

RefineSelectionHeader* CurrentBulkSelectionHeader()
{ return bulk_copy::Header(); }
bool BulkClaimMenuOpen()
{ return bulk_copy::ribbon.menu.Open(); }
void CloseBulkClaimMenu()
{ bulk_copy::Close(); }
const Feature kBulkSelectionHistory{"BulkSelectionHistory", &Config::Patches::miscpatches,
                                    bulk_copy::InstallDiagnostics, nullptr, InstallRequirement::kOptional};
const Feature kBulkSelections{"BulkSelections", &Config::Patches::miscpatches, bulk_copy::Install,
                              bulk_copy::Frame, InstallRequirement::kOptional, bulk_copy::Forget};
const Feature kStorePrompt{"StorePrompt",      nullptr, nullptr, store_prompt::Frame, InstallRequirement::kOptional,
                           store_prompt::Reset};

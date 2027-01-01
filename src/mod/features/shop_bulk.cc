#include "background_task.h"
#include "claim_file_picker.h"
#include "features/bulk_decision.h"
#include "features/bulk_indicators.h"
#include "features/bulk_menu.h"
#include "features/bulk_probe.h"
#include "features/bulk_receipts.h"
#include "features/bulk_trace.h"
#include "features/bulk_transfer.h"
#include "features/features.h"
#include "features/search_focus.h"
#include "features/store_prompt.h"
#include "file.h"
#include "frame.h"
#include "game/shop_choices.h"
#include "local_files.h"

#include <chrono>
#include <future>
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
    Scope          scope;
    Choices        live, persisted, pending;
    review::Access access{};
    Context*       context{};
    Manager*       shop{};
    SectionID      section{};
    Container*     container{}; // Identity only. Reacquire from the current context before use.
    bool           SameBinding(const State& other) const
    {
      return scope == other.scope && section == other.section && context == other.context && shop == other.shop
             && container == other.container;
    }
    bool Complete() const
    { return access == review::Access::Complete; }
    bool CanDecide(const History& history) const
    {
      return Complete()
             || (access == review::Access::Individual
                 && review::KnownPending(pending, persisted, history, scope.client));
    }
    bool operator==(const State&) const = default;
  };

  // Only these value types may cross the diagnostic queue. Publication of
  // each phase uses Findings::ready (release/acquire).
  struct Observation {
    Scope                   scope;
    Choices                 live, persisted, backup;
    bool                    settled{}, complete{}, assembled{}, oversized{};
    std::optional<Snapshot> snapshot;
    std::optional<History>  previous;
    History                 history;
    std::set<std::string>   tracked_names;
    Catalog                 catalog;
    Ids                     absent, unlisted;
    probe::Json             offers = probe::Json::object();
    probe::Json             progress;
    uint64_t                elapsed_us{}, max_slice_us{};
    size_t                  slices{};
  };
  struct ReplacementRequest {
    review::Item item;
    review::Pick pick;
    History      history;
  };
  struct CaptureJob {
    std::optional<ReplacementRequest> decision;
    Retry::Clock::time_point     started;
    State                        state;
    std::shared_ptr<Observation> sample;
    trace::Result                loading, result;
    Manager::CacheCursor         cursor;
    probe::Progress              progress;
    std::optional<int64_t>       last;
    enum class Phase { Cache, Historical, Progress, Submitted };
    Phase    phase{};
    bool     failed{}, alerted{}, deferred_keep{};
    size_t   charge{};
    uint64_t revision{};
    uint64_t setup_us{};
  };
  struct FileTransfer {
    std::optional<TransferOrigin<State>> origin;
    std::future<std::string>             picker;
    std::future<std::optional<Snapshot>> io;
    bool                                 exporting{};
    std::string                          name;
  };
  // Undo is scoped to this store binding and the exact verified post-edit state.
  struct LastEdit {
    State                          expected;
    History                        before, after;
    std::map<int64_t, probe::Json> additions;
    std::string                    receipt;
    int64_t                        parked_id{};
  };
  // Measures the observed toggle through UI construction. The GPU presents the frame later.
  struct OpenTiming {
    Retry::Clock::time_point start;
    const char*              capture{"waiting"};
    const char*              recheck{"none"};
    int64_t                  first_draw_us{-1};
    int64_t                  Elapsed(Retry::Clock::time_point now) const
    { return std::chrono::duration_cast<std::chrono::microseconds>(now - start).count(); }
  };
  // One display-only comparison per bound store. State's native pointers are
  // identity checks only. Never retain catalog handles or replay an action.
  struct RecentOverview {
    State                    state;
    uint64_t                 revision;
    Retry::Clock::time_point checked;
    Report                   report;
  };
  struct Ribbon {
    std::optional<LastEdit>                 undo;
    std::optional<RecentOverview>           recent;
    std::optional<OpenTiming>               opening;
    FileTransfer                            transfer;
    std::unique_ptr<CaptureJob>             capture;
    StoreRefresh                             refresh;
    bool                                     interrupted{};
    const char*                             last_change{"initial"};
    std::optional<Retry::Clock::time_point> first_capture;
    int                                     capture_retries{};
    Menu                                    menu;
    OfferIndicators                         indicators;
    std::optional<OfferIndicators::Pick>     pick;
    Retry::Clock::time_point                check_anchor{};
    Retry                                   retry;
    bool                                    observed{}, recheck_on_refresh{};
    SectionID                               section{};
    std::optional<State>                    shown;
    il2cpp::GcHandle                        header, canvas;
    int                                     layout_frames{};
    void                                     Changed(const char* reason)
    {
      ++refresh.revision;
      last_change = reason;
    }
    void StoreRefreshed(bool catalog = false)
    {
      const auto now = Retry::Clock::now();
      if (shown)
        refresh.Request(now);
      retry.Refreshed(now);
      // Revisit a changed catalog or incomplete comparison on a real native event.
      // A quiet, closed store has no readiness timer.
      if (!shown && !first_capture && (catalog || recheck_on_refresh) && (!capture || capture->alerted)) {
        capture_retries = 0;
        first_capture   = now + std::chrono::milliseconds(100);
      }
    }
  };
  auto&                  ribbon = *new Ribbon;
  store_input::DrawerInput drawer_input;
  RefineSelectionHeader* Header()
  { return ribbon.header.Get<RefineSelectionHeader>(); }

  std::string Checksum(std::string_view bytes)
  { return data_sync::DestinationFingerprint("bulk-copy-1", bytes); }
  fs::path Path(const Scope& scope)
  { return File::Path(File::Config()).parent_path() / "bulk-copies" / (scope.owner + "-" + scope.key + ".snapshot"); }

  using transfer::ReadBytes;

  std::optional<Snapshot> ReadSnapshot(const Scope& scope)
  {
    auto bytes = ReadBytes(Path(scope), MaxBytes);
    return bytes ? Decode(scope, *bytes, Checksum) : std::nullopt;
  }

  fs::path HistoryPath(const Scope& scope)
  { return Path(scope).replace_extension(".history"); }

  fs::path LaterPath(const Scope& scope)
  { return Path(scope).replace_extension(".later"); }

  Choices ReadLater(const Scope& scope)
  { return transfer::ReadLater(scope, LaterPath(scope), Checksum); }

  bool WriteLater(const Scope& scope, const Choices& before, const Choices& later)
  {
    if (CurrentScope(scope.key) != scope || ReadLater(scope) != before)
      return false;
    if (later == before)
      return true;
    const auto path = LaterPath(scope);
    if (later.empty()) {
      std::error_code ec;
      return fs::remove(path, ec) && !ec;
    }
    std::string error;
    auto        bytes = Encode(transfer::LaterScope(scope), Snapshot{std::time(nullptr), later}, Checksum);
    return !bytes.empty() && data_sync::ReplaceFileContents(path, bytes, error) && ReadLater(scope) == later;
  }

  std::optional<History> ReadHistoryFile(const Scope& scope, const fs::path& path)
  {
    std::error_code ec;
    if (!fs::exists(path, ec) && !ec)
      return History{};
    auto bytes = ReadBytes(path, HistoryBytes);
    return bytes ? DecodeHistory(scope, *bytes, Checksum) : std::nullopt;
  }

  std::optional<History> ReadHistory(const Scope& scope)
  { return ReadHistoryFile(scope, HistoryPath(scope)); }

  bool WriteHistory(const Scope& scope, const History& before, const History& rows, bool verify_unchanged = false)
  {
    if (rows == before)
      return !verify_unchanged || ReadHistory(scope) == rows;
    if (receipts::game_thread)
      ribbon.Changed("history");
    auto            bytes = EncodeHistory(scope, rows, Checksum);
    auto            path  = HistoryPath(scope);
    std::error_code ec;
    std::string     error;
    fs::create_directories(path.parent_path(), ec);
    return !ec && !bytes.empty() && ReadHistory(scope) == before && data_sync::ReplaceFileContents(path, bytes, error)
           && ReadHistory(scope) == rows;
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

  // Snapshot the actual pending pairs so a same-count substitution also
  // invalidates a displayed decision. No dictionary walk for an empty list.
  std::optional<Choices> ReadPending(il2cpp::Object* dictionary, int32_t count)
  {
    if (!dictionary || count <= 0 || count > static_cast<int32_t>(MaxChoices))
      return {};
    probe::DictionaryRead reader;
    if (!reader.Begin(dictionary) || reader.size != size_t(count))
      return {};
    Choices result;
    while (reader.index < reader.size) {
      int64_t  id{};
      uint32_t quantity{};
      if (!reader.ReadPair(id, quantity) || id <= 0 || !quantity || !result.emplace(id, quantity).second)
        return {};
    }
    return result;
  }

  // Every route uses the same live observation. Default callers require
  // a whole-list match. The review and native event paths may also examine
  // incomplete observations without gaining permission to save.
  struct SelectionRead {
    bool           review{};
    Ids*           removed{};
    Manager*       purging{};
    const Choices* expected{};
    const Choices* staged_pending{};
  };
  std::optional<State> Observe(SelectionRead request = {}, std::string* why = nullptr)
  {
    auto [preview, removed, purging, readback, staged] = request;
    const bool diagnostic                      = preview || removed || purging;
    if ((readback && diagnostic) || (staged && !removed))
      return {};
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
    auto* main    = shop->Field<"_mainContext", Context*>();
    auto* context = purging ? main : CurrentContext(Header());
    if (!context)
      return fail("Waiting for the store header to bind.");
    if (!main)
      return fail("Waiting for the main store context.");
    if (context != main && !preview)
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
    const char* reason = context != main ? "Waiting for the main store binding." : context->WaitReason();
    int32_t         unresolved{-1};
    il2cpp::Object* dictionary{};
    if (!reason)
      reason = staged ? selection.value->PendingReason(&unresolved, &dictionary)
                      : selection.value->WaitReason(&unresolved, &dictionary);
    auto pending = unresolved > 0 ? ReadPending(dictionary, unresolved) : std::optional<Choices>{Choices{}};
    if (staged && !review::StagedPending(*staged, unresolved, pending))
      return fail("Pending selections changed during the edit.");
    auto access = staged || unresolved < 0 || !pending ? review::Access::Blocked
                                                       : review::SelectionAccess(*live, *previous, *pending, readback);
    if (access == review::Access::Blocked && !reason)
      reason = previous != live ? "Live and saved selections differ." : "Selections differ from the requested choices.";
    if (why && reason && access == review::Access::Blocked)
      *why = reason;
    if (!diagnostic && access != review::Access::Complete)
      return {};
    return State{
        scope, std::move(*live), std::move(*previous), pending ? std::move(*pending) : Choices{}, access, context,
        shop,  section,          selection.value};
  }

  // Later quiets just this account and store until the client exits.
  std::set<fs::path> postponed;

  Label Describe(Bundle* item)
  {
    auto group   = item->TryCall<"get_Category", Il2CppString*()>();
    auto faction = item->TryCall<"get_FactionsID", int64_t()>();
    if (!group || !group.value || !faction)
      return {};
    return {Clean(item->LocalizedName()), CategoryKey(Clean(il2cpp::ToUtf8(group.value)), faction.value)};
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
    auto key = NameKey(CategoryKey(Clean(CategoryName(category.value)), 0));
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
  bool RecordChange(const State& before, const State& after, Change source, const Ids& removed = {})
  {
    if (!before.SameBinding(after))
      return false;
    const auto& was = source == Change::Confirmed ? before.persisted : before.live;
    if (source == Change::Purged && was == after.live)
      return true;
    auto previous = ReadHistory(after.scope);
    if (!previous)
      return false;
    History rows     = *previous;
    bool    verified = true;
    if (source == Change::Confirmed) {
      if (auto snap = ReadSnapshot(after.scope))
        Remember(rows, snap->entries);
      verified = review::ConfirmNative(rows, was, before.live, after.live, after.persisted, removed, after.scope.client,
                                       after.pending, after.access);
    } else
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
    if (!WriteHistory(after.scope, *previous, rows, source == Change::Confirmed)) {
      static bool warned = false;
      if (!std::exchange(warned, true))
        spdlog::warn("[BulkSelections] Could not update the local selection history");
      return false;
    }
    if (!verified) {
      spdlog::warn("[BulkSelections] A native edit was not saved as requested. Individual review required.");
      return false;
    }
    if (source == Change::Confirmed) {
      auto counts = CountMemory(rows, after.live, after.scope.client);
      ribbon.menu.Checking();
      postponed.erase(HistoryPath(after.scope));
      spdlog::info("[BulkSelections] {} remembered={} missing={}", after.scope.key, counts.total, counts.missing);
      // Confirm has no catalog yet. The next comparison will flag actionable choices.
      ribbon.menu.Saved(fmt::format("Saved · {}", counts.total));
    }
    return true;
  }

  // Trace before and after each native operation independently. Loading may
  // precede the header binding, so this observer cannot depend on Observe()
  // accepting the state for save/restore. No store mutation is performed.
  struct Sample {
    Scope       scope;
    SectionID   section;
    probe::Json data;
  };

  std::optional<Sample> SampleSelection(Manager* shop, SectionID section, const State* observed = nullptr) noexcept
  {
    using probe::Json;
    try {
      if (!receipts::game_thread || ModSessionSuspended() || !shop || Manager::Existing() != shop)
        return {};
      bool refining = shop_choices::Refinery(section);
      if (!refining && section != SectionID::Shop_MainFactions)
        return {};
      auto scope = CurrentScope(std::string(refining ? bulk_copy::Refinery : Factions));
      if (!scope.Valid())
        return {};
      Json data = {
          {"live", nullptr}, {"saved", nullptr}, {"pending", nullptr}, {"bound", Hub::CurrentSection() == section}};
      auto key = shop->TryCall<"GetPersistentPrefsKey", Il2CppString*(SectionID)>(section);
      if (!key || !key.value || !il2cpp::Equals(key.value, scope.key))
        return {};
      if (observed && observed->scope == scope && observed->shop == shop) {
        data["live"]  = observed->live;
        data["saved"] = observed->persisted;
      } else if (auto* prefs = Preferences::Existing()) {
        auto saved = prefs->TryCall<"GetStringList", Strings*(Il2CppString*, bool)>(key.value, false);
        if (saved) {
          if (!saved.value)
            data["saved"] = Json::array();
          else if (auto rows = ReadList(saved.value, "Saved", nullptr))
            data["saved"] = *rows;
        }
      }
      if (data["bound"] == true && Manager::Class::HasField<"_mainContext", Context*>()) {
        auto* ctx = shop->Field<"_mainContext", Context*>();
        auto  sel = ctx ? ctx->TryCall<"get_BulkSelectionContainer", Container*>() : il2cpp::CallResult<Container*>{};
        if (sel && sel.value) {
          auto pending = sel.value->TryCall<"get_PendingBundleQuantityDictionary", il2cpp::Object*()>();
          if (pending)
            data["pending"] = pending.value ? probe::Quantities<uint32_t>(pending.value) : Json::object();
          if (data.at("live").is_null()) {
            auto categories = refining ? shop->TryCall<"get_RefineryShopCategories", il2cpp::Object*()>()
                                       : il2cpp::CallResult<il2cpp::Object*>{true, nullptr};
            if (categories && (!refining || categories.value)) {
              auto raw = sel.value->TryCall<"GetBulkSelectionStringList", Strings*(il2cpp::Object*)>(categories.value);
              if (raw && raw.value)
                if (auto rows = ReadList(raw.value, "Live", nullptr))
                  data["live"] = *rows;
            }
          }
        }
      }
      return Sample{std::move(scope), section, std::move(data)};
    } catch (...) {
      return {};
    }
  }

  void RecordOperation(const char* event, const std::optional<Sample>& before, std::optional<Sample> after,
                       const Ids* removed = nullptr, std::optional<int32_t> category = {}) noexcept
  {
    try {
      if (!after && !before)
        return;
      if (before && after && before->scope != after->scope)
        return;
      auto&       scope = before ? before->scope : after->scope;
      probe::Json doc   = {{"event", event},
                           {"before", before ? before->data : probe::Json(nullptr)},
                           {"after", after ? std::move(after->data) : probe::Json(nullptr)}};
      if (removed)
        doc["explicit_removals"] = *removed;
      if (category)
        doc["category"] = *category;
      if (before && after && doc.at("before") != doc.at("after"))
        spdlog::info("[BulkSelections] {} {} live {} to {} saved {} to {} pending {} to {}", scope.key, event,
                     doc["before"]["live"].size(), doc["after"]["live"].size(), doc["before"]["saved"].size(),
                     doc["after"]["saved"].size(), doc["before"]["pending"].size(), doc["after"]["pending"].size());
      else if (before && after && (category || std::string_view(event) == "pending_resolution")) {
        doc["unchanged"] = true;
        doc.erase("before");
        doc.erase("after");
      }
      trace::Event(scope, std::move(doc));
    } catch (...) {
    }
  }

  template <typename F> void Operation(const char* event, Manager* shop, SectionID section, F call)
  {
    auto before = SampleSelection(shop, section);
    call();
    RecordOperation(event, before, SampleSelection(shop, section));
  }

  SectionID ObservedSection() noexcept
  {
    try {
      if (receipts::game_thread && !ModSessionSuspended())
        return Hub::CurrentSection();
    } catch (...) {
    }
    return SectionID::AppInit;
  }
  void Load(auto original, Manager* shop, SectionID section)
  {
    if (receipts::game_thread && ribbon.section == section)
      ribbon.Changed("store_load");
    Operation("load", shop, section, [&] { original(shop, section); });
    if (receipts::game_thread && ribbon.section == section && shop == Manager::Existing())
      ribbon.StoreRefreshed(true);
  }
  void Resolve(auto original, Manager* shop)
  {
    const auto section = ObservedSection();
    Operation("pending_resolution", shop, section, [&] { original(shop); });
    // Wake the normal checked read on the next frame. The callback alone
    // cannot establish that the game has finished loading or saving.
    if (section != SectionID::AppInit && section == ribbon.section && shop == Manager::Existing()) {
      ribbon.StoreRefreshed();
    }
  }
  void SaveNative(auto original, Manager* shop, bool force)
  {
    const auto section = ObservedSection();
    Operation(force ? "forced_save" : "save", shop, section, [&] { original(shop, force); });
    if (section != SectionID::AppInit && section == ribbon.section && shop == Manager::Existing())
      ribbon.StoreRefreshed();
  }

  bool observing_edits{};
  // A failed observation is scoped to the affected profile, account and store.
  // Keep an in-memory fallback only if that history could not be written.
  std::set<fs::path> unavailable_history;
  // If even account identity was unavailable, do not guess a history file.
  // Require individual decisions for that store for the rest of this session.
  std::set<std::string> unattributed_edits;
  bool                  BatchAllowed(const State& state, const History& history)
  {
    return observing_edits && !unattributed_edits.contains(state.scope.key)
           && !unavailable_history.contains(HistoryPath(state.scope)) && !NeedsReview(history, state.live);
  }

  void UnobservedEdit(const Scope& scope)
  {
    if (!scope.Valid())
      return;
    const auto path = HistoryPath(scope);
    unavailable_history.insert(path);
    auto history = ReadHistory(scope);
    if (!history)
      return;
    auto rows = *history;
    if (auto snap = ReadSnapshot(scope))
      Remember(rows, snap->entries);
    for (auto& [id, row] : rows)
      if (!row.removed) {
        row.automatic.clear();
        row.review_required = true;
      }
    if (WriteHistory(scope, *history, rows))
      unavailable_history.erase(path);
  }

  // Always call the original once, regardless of diagnostic availability.
  void Confirm(auto original, RefineSelectionHeader* header)
  {
    Ids                   removed;
    std::optional<State>  before;
    std::optional<Sample> sample;
    auto                  section = ObservedSection();
    try {
      if (!ModSessionSuspended() && Header() == header)
        before = Observe({.removed = &removed});
      if (section != SectionID::AppInit)
        sample = SampleSelection(Manager::Existing(), section, before ? &*before : nullptr);
    } catch (...) {
    }
    try {
      // Retire only explicit deselections before the native save. A crash
      // between that save and RecordChange must not revive an old approval.
      if (before && !removed.empty()) {
        if (auto rows = ReadHistory(before->scope)) {
          auto guard = review::GuardApprovals(*rows, removed, review::Pick::Leave);
          if (guard && !WriteHistory(before->scope, *rows, *guard, true))
            spdlog::warn("[BulkSelections] Could not retire automatic choices before Confirm");
        }
      }
    } catch (...) {
    }
    original(header);
    try {
      if (ModSessionSuspended() || section == SectionID::AppInit)
        return;
      if (!shop_choices::Refinery(section) && section != SectionID::Shop_MainFactions)
        return;
      std::string why;
      auto        after = Header() == header ? Observe({.review = true}, &why) : std::nullopt;
      if (!before || !after || !RecordChange(*before, *after, Change::Confirmed, removed)) {
        const auto key   = shop_choices::Refinery(section) ? bulk_copy::Refinery : Factions;
        auto       scope = before ? before->scope : sample ? sample->scope : Scope{};
        if (scope.Valid() && scope.key == key)
          UnobservedEdit(scope);
        else
          unattributed_edits.emplace(key);
        spdlog::warn("[BulkSelections] Could not verify a native edit. Review each missing choice individually.");
        if (Header() == header)
          ribbon.menu.CheckFailed();
      }
      RecordOperation("confirmation", sample, SampleSelection(Manager::Existing(), section, after ? &*after : nullptr),
                      before ? &removed : nullptr);
      if (before && after && ribbon.section == section) {
        ribbon.StoreRefreshed();
        ribbon.first_capture = Retry::Clock::now() + std::chrono::milliseconds(650);
      }
    } catch (...) {
      if (before || sample)
        unavailable_history.insert(HistoryPath(before ? before->scope : sample->scope));
      else if (section == SectionID::Shop_MainFactions || shop_choices::Refinery(section))
        unattributed_edits.emplace(shop_choices::Refinery(section) ? bulk_copy::Refinery : Factions);
    }
  }

  void Purge(auto original, Manager* shop, Category category, il2cpp::List<Bundle*>* available)
  {
    std::optional<State> before;
    auto                 section = ObservedSection();
    try {
      if (!ModSessionSuspended())
        before = Observe({.purging = shop});
    } catch (...) {
    }
    auto sample = SampleSelection(shop, section, before ? &*before : nullptr);
    original(shop, category, available);
    if (receipts::game_thread && section != SectionID::AppInit && ribbon.section == section
        && shop == Manager::Existing()) {
      ribbon.Changed("store_cleanup");
      ribbon.StoreRefreshed(true);
    }
    try {
      if (ModSessionSuspended())
        return;
      auto after = before ? Observe({.purging = shop}) : std::nullopt;
      RecordOperation("cleanup", sample, SampleSelection(shop, section, after ? &*after : nullptr), nullptr,
                      category.value);
      if (before && !before->live.empty() && after && before->live != after->live) {
        RecordChange(*before, *after, Change::Purged);
        if (ribbon.section == section) {
          ribbon.menu.Checking();
          ribbon.first_capture = Retry::Clock::now() + std::chrono::milliseconds(650);
        }
      }
    } catch (...) {
    }
  }

  std::string Availability(Manager* shop, Bundle* item, uint32_t q)
  {
    auto loading = item->TryCall<"get_IsLoading", bool>();
    if (!loading || loading.value)
      return "Loading";
    if (q) {
      auto supported = shop->CheckQuantity(item, q);
      if (!supported)
        return "Loading";
      if (!supported.value)
        return "Quantity unavailable";
    }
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

  void Prepare(Observation& state, const fs::path& snapshot, const fs::path& path)
  {
    auto  bytes = ReadBytes(snapshot, MaxBytes);
    auto& snap  = state.snapshot;
    if (bytes)
      snap = Decode(state.scope, *bytes, Checksum);
    if (snap)
      state.backup = snap->entries;
    const auto& backup = state.backup;
    state.previous     = ReadHistoryFile(state.scope, path);
    state.history      = state.previous.value_or(History{});
    auto& history      = state.history;
    if (snap)
      Remember(history, backup);
    else if (bytes)
      Remember(history, HistoricalChoices(state.scope, *bytes, Checksum));
    Remember(history, state.persisted);
    if (state.settled)
      Compare(history, state.live, {}, Change::First);
    else
      Remember(history, state.live);
    auto& tracked_names = state.tracked_names;
    for (auto& [id, prior] : history)
      if (!prior.label.name.empty())
        tracked_names.insert(NameKey(prior.label.name));
  }

  // Both the closed badge and the open list consume this one comparison.
  // Files, sorting, diagnostic grouping and document assembly run on the worker.
  void Assemble(Observation& state, trace::Job& job)
  {
    using probe::Json;
    auto&       doc      = job.data;
    const auto& catalog  = state.catalog;
    auto&       history  = state.history;
    const auto& backup   = state.backup;
    const bool  complete = state.complete;
    // Compare only changed labels, using the terms already captured for this ID.
    // Keep approval checks and serialization off the game thread.
    for (auto& [id, row] : history) {
      auto it = catalog.find(id);
      if (it == catalog.end() || it->second.label == row.label)
        continue;
      auto offer = state.offers.find(std::to_string(id));
      if (offer != state.offers.end())
        review::ObserveLabel(row, it->second.label, offer->at("details"), state.scope, Checksum);
    }
    const auto lists = Inspect(history, catalog, state.live, backup, state.persisted, state.settled, complete);
    if (complete) {
      for (const auto& row : lists.unseen) {
        if (row.selected)
          continue;
        const auto& saved = history.at(row.id);
        if (!state.settled && saved.Remembered(state.scope.client))
          state.unlisted.insert(row.id);
        else if (state.settled && !state.persisted.contains(row.id) && review::SavedAway(saved, state.scope.client))
          state.absent.insert(row.id);
      }
    }
    state.assembled  = true;
    if (state.oversized) {
      spdlog::warn("[BulkSelections] Catalog exceeds diagnostic budget. Skipping claim review.");
      state.catalog.clear();
      state.offers.clear();
      return;
    }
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
    doc          = {{"version", 2},
                    {"store", state.scope.key},
                    {"client", state.scope.client},
                    {"observed_at", std::time(nullptr)},
                    {"at_ms", trace::Time()},
                    {"settled", state.settled},
                    {"complete", complete}};
    auto& loaded = doc["loaded"] = Json::object();
    auto& offers = doc["offers"] = std::move(state.offers);
    auto& tracked = doc["tracked"] = Json::object();
    auto& matches = doc["matches"] = Json::array();
    auto  quantity                 = [](const Choices& map, int64_t id) { return map.contains(id) ? map.at(id) : 0u; };
    for (auto& [id, r] : history) {
      tracked[std::to_string(id)] = {
          {"name", r.label.name}, {"category", r.label.category},           {"quantity", r.last},
          {"removed", r.removed}, {"saved", quantity(state.persisted, id)}, {"live", quantity(state.live, id)}};
      if (!r.acknowledged.empty())
        tracked[std::to_string(id)]["acknowledged"] = r.acknowledged;
      if (state.previous) {
        auto saved = state.previous->find(id);
        if (saved != state.previous->end() && saved->second.Remembered(state.scope.client)
            && saved->second.label != r.label) {
          auto row = offers.find(std::to_string(id));
          if (row == offers.end()
              || !review::SameRefineryLabel(saved->second, r.label, row->at("details"), state.scope))
            tracked[std::to_string(id)]["review_individually"] = true;
        }
        tracked[std::to_string(id)]["always_select_on_disk"] =
            saved != state.previous->end() && !saved->second.automatic.empty();
      }
      if (r.Remembered(state.scope.client) && !r.review_required)
        tracked[std::to_string(id)]["confirmed"] = r.confirmed;
      else if (!r.removed && !backup.contains(id))
        tracked[std::to_string(id)]["observed_only"] = true;
      if (r.removed && r.review_required)
        tracked[std::to_string(id)]["watch_terms"] = true;
    }
    for (auto& [old, ids] : lists.namesakes) {
      auto row          = tracked.at(std::to_string(old));
      row["missing"]    = old;
      row["candidates"] = ids;
      matches.push_back(std::move(row));
    }
    for (auto& [id, offer] : catalog) {
      auto key    = std::to_string(id);
      loaded[key] = {{"name", offer.label.name},
                     {"category", offer.label.category},
                     {"bulk_eligible", offer.reason == "Eligibility unknown" ? Json(nullptr) : Json(offer.eligible)}};
      if (!offers.contains(key))
        continue;
      auto& f   = offer.facts;
      auto& row = offers[key];
      row.update(loaded[key]);
      row.update({{"at", doc.at("observed_at")},
                  {"client", state.scope.client},
                  {"availability", offer.reason},
                  {"selected", quantity(state.live, id)},
                  {"saved", quantity(state.persisted, id)},
                  {"backup", quantity(backup, id)},
                  {"type", f.type},
                  {"store_id", f.store_read ? Json(f.store_id) : Json(nullptr)},
                  {"id", f.native_id ? Json(*f.native_id) : Json(nullptr)},
                  {"secondary", f.secondary ? Json(*f.secondary) : Json(nullptr)},
                  {"store_groups", f.groups ? Json(*f.groups) : Json(nullptr)},
                  {"standing", f.standing ? Json(*f.standing) : Json(nullptr)}});
    }

    if (state.progress.at("ships").is_object())
      for (auto& tiers : state.progress["ships"])
        std::sort(tiers.begin(), tiers.end());
    doc["progress"]     = std::move(state.progress);
    doc["captured"]     = offers.size();
    doc["capture_us"]   = state.elapsed_us;
    doc["max_slice_us"] = state.max_slice_us;
    doc["slices"]       = state.slices;
    // Release the raw catalog on the worker after building the display rows.
    state.catalog.clear();
    state.tracked_names.clear();
    spdlog::info("[BulkSelections] {} offers={} ops={} ship_hulls={} factions={} research={} capture_us={} "
                 "max_slice_us={} slices={}",
                 state.scope.key, offers.size(), doc["progress"]["ops"].dump(), doc["progress"]["ships"].size(),
                 doc["progress"]["factions"].size(), doc["progress"]["research"].size(), state.elapsed_us,
                 state.max_slice_us, state.slices);
  }

  void BeginCapture(const State& state, Retry::Clock::time_point start)
  {
    ribbon.recheck_on_refresh = !state.Complete();
    ribbon.recent.reset();
    ribbon.menu.Checking();
    auto job      = std::make_unique<CaptureJob>();
    job->started  = start;
    job->state    = state;
    job->revision = ribbon.refresh.revision;

    auto data = job->sample = std::make_shared<Observation>();
    data->scope             = state.scope;
    data->settled           = state.Complete();
    data->live              = state.live;
    data->persisted         = state.persisted;
    job->loading            = std::make_shared<trace::Findings>();
    job->result             = std::make_shared<trace::Findings>();
    trace::Submit(
        {{}, {}, job->loading, [data, file = Path(state.scope), path = HistoryPath(state.scope)](trace::Job&) {
           Prepare(*data, file, path);
         }});
    job->setup_us  = std::chrono::duration_cast<std::chrono::microseconds>(Retry::Clock::now() - start).count();
    ribbon.capture = std::move(job);
  }

  void VisitOffer(CaptureJob& work, Bundle* item)
  {
    auto& state   = work.state;
    auto& data    = *work.sample;
    auto& history = data.history;
    auto& catalog = data.catalog;
    auto  id      = item->TryCall<"get_BundleId", int64_t>();
    if (!id || id.value <= 0) {
      work.failed = true;
      return;
    }
    auto key = id.value;
    if (catalog.contains(key))
      return;
    // A skipped competitor could make a replacement look unique. Only skip a known other store.
    auto partition = state.shop->CheckStore(item, state.scope.key);
    if (!partition)
      work.failed = true;
    if (!partition.value)
      return;
    cooldowns::OnOffer(state.scope, key, item);
    auto eligible = item->TryCall<"get_IsEligibleForBulkSelection", bool>();
    if (!eligible)
      work.failed = true;
    auto& offer    = catalog[key];
    offer.label    = Describe(item);
    if (offer.label.name.empty() || offer.label.category.empty())
      work.failed = true;
    offer.eligible = eligible && eligible.value;
    bool relevant =
        history.contains(key) || (!offer.label.name.empty() && data.tracked_names.contains(NameKey(offer.label.name)));
    if (offer.eligible || relevant)
      offer.facts = Facts(item);
    const auto quantity = SelectionQuantity(state.live, history, key);
    offer.reason = !eligible         ? "Eligibility unknown"
                   : !eligible.value ? "No longer bulk eligible"
                                     : Availability(state.shop, item, quantity);

    if (data.oversized || (!offer.eligible && !relevant))
      return;
    probe::ReadLimit limit(4096);
    auto&            row = data.offers[std::to_string(key)];
    row["details"]       = probe::Details(item);
    row["remaining"]     = probe::Value<"get_PurchasesRemaining", int32_t>(item);
    row["limited"]       = probe::Value<"get_IsLimitedPurchase", bool>(item);
    row["cooldown"]      = probe::Value<"get_HasActiveCooldown", bool>(item);
    work.charge += trace::Charge(row);
    data.oversized = work.charge > trace::Limit;
  }

  bool Advance(CaptureJob& work)
  {
    auto& state = work.state;
    auto& data  = *work.sample;
    switch (work.phase) {
      case CaptureJob::Phase::Cache:
        if (!state.shop->VisitNext(state.context, state.scope.key == bulk_copy::Refinery, work.cursor,
                                   [&](Bundle* item) { VisitOffer(work, item); }))
          work.phase = CaptureJob::Phase::Historical;
        break;
      case CaptureJob::Phase::Historical: {
        auto next = work.last ? data.history.upper_bound(*work.last) : data.history.begin();
        if (next == data.history.end()) {
          work.phase = CaptureJob::Phase::Progress;
          break;
        }
        work.last = next->first;
        if (!data.catalog.contains(next->first)) {
          auto lookup = state.shop->Lookup(next->first, state.scope.key);
          if (!lookup)
            work.failed = true;
          else if (lookup.value)
            VisitOffer(work, lookup.value);
        }
        break;
      }
      case CaptureJob::Phase::Progress:
        return data.oversized || work.progress.Step();
      case CaptureJob::Phase::Submitted:
        return true;
    }
    return false;
  }

  void FinishSlice(Observation& data, Retry::Clock::time_point start)
  {
    auto used = std::chrono::duration_cast<std::chrono::microseconds>(Retry::Clock::now() - start).count();
    data.elapsed_us += used;
    data.max_slice_us = std::max<uint64_t>(data.max_slice_us, used);
    ++data.slices;
  }

  void ContinueCapture()
  {
    auto& work = *ribbon.capture;
    if (work.phase == CaptureJob::Phase::Submitted)
      return;
    auto start = Retry::Clock::now();
    if (work.loading) {
      if (!work.loading->ready.load(std::memory_order_acquire))
        return;
      if (work.loading->failed) {
        work.result->Finish(false);
        work.phase = CaptureJob::Phase::Submitted;
        return;
      }
      work.loading.reset();
      work.sample->elapsed_us = work.sample->max_slice_us = work.setup_us;
    }
    auto& state = work.state;
    auto& data  = *work.sample;
    if (state.section != Hub::CurrentSection() || CurrentContext(Header()) != state.context
        || state.shop != Manager::Existing() || CurrentScope(state.scope.key) != state.scope
        || work.revision != ribbon.refresh.revision) {
      work.result->Finish(false);
      work.phase = CaptureJob::Phase::Submitted;
      return;
    }
    size_t steps = 0;
    while (steps++ < 128 && Retry::Clock::now() - start < std::chrono::milliseconds(2)) {
      if (data.catalog.size() > 16384) {
        work.result->Finish(false);
        work.phase = CaptureJob::Phase::Submitted;
        return;
      }
      if (!Advance(work))
        continue;
      work.phase = CaptureJob::Phase::Submitted;
      std::string reason;
      if (Observe({.review = true}, &reason) != state) {
        work.result->Finish(false);
        return;
      }
      data.complete =
          !data.oversized && work.cursor.valid && !work.failed && !data.catalog.empty() && !data.offers.empty();
      data.progress = std::move(work.progress.data);
      // The closed drawer may retain a comparison, never native lists.
      work.cursor          = {};
      work.progress.levels = {};
      FinishSlice(data, start);
      trace::Submit({data.oversized ? fs::path{} : trace::Path(state.scope, "observed.json"),
                     {},
                     work.result,
                     [sample = work.sample](trace::Job& job) { Assemble(*sample, job); }});
      return;
    }
    FinishSlice(data, start);
  }

  bool ActiveBackup(const State& state, const History& history, const Ids& unlisted)
  {
    return !state.Complete() && !state.pending.empty() && BatchAllowed(state, history)
           && MatchesActiveBackup(state.scope, history, state.live, state.persisted, unlisted,
                                  state.CanDecide(history));
  }

  bool ReadOnlyBackup(const CaptureJob& work)
  {
    const auto& state = work.state;
    const auto& data  = *work.sample;
    return !state.Complete() && data.complete && data.previous
           && review::OnlyUnlistedReplacements(work.result->review_items, data.unlisted)
           && ActiveBackup(state, *data.previous, data.unlisted) && ActiveBackup(state, data.history, data.unlisted);
  }

  Report Present(CaptureJob& work)
  {
    const auto& state    = work.state;
    auto&       data     = *work.sample;
    auto&       history  = data.history;
    auto&       previous = data.previous;
    Report      report;
    bool        complete = data.complete;
    report.title         = state.scope.key == Factions ? "Factions" : "Refinery";
    report.selected      = state.live.size();
    bool stored = previous && (!state.Complete() || !complete || WriteHistory(state.scope, *previous, history));
    report.backup_only   = ReadOnlyBackup(work);
    if (complete && !state.Complete())
      report.pending_items = review::PendingItems(history, data.unlisted, state.scope.client);
    if (report.backup_only)
      report.unlisted = std::move(data.unlisted);
    report.can_copy      = report.backup_only || (state.Complete() && stored && !state.live.empty());
    report.can_review    = state.Complete() && stored && complete;
    report.can_choose    = stored && complete && state.CanDecide(*previous) && observing_edits;
    report.batch_allowed = BatchAllowed(state, history);
    if (report.can_review && report.can_choose && report.batch_allowed)
      report.batch_history = history;
    if (report.can_choose && !state.Complete() && previous)
      review::PendingChoices(work.result->review_items, state.scope, *previous, state.live, state.persisted);
    const auto memory  = CountMemory(history, state.live, state.scope.client);
    report.postponed   = postponed.contains(HistoryPath(state.scope));
    report.saved       = memory.total;
    report.cleared     = std::ranges::any_of(history, [](const auto& row) { return row.second.removed; });
    report.list        = memory.State(state.live.size());
    report.snapshot    = data.snapshot;
    report.only_absent = memory.OnlyAbsent(data.absent.size());
    if (report.batch_history) {
      report.absent = std::move(data.absent);
      report.away_notes = std::move(work.result->away_notes);
      report.parked     = std::move(work.result->alternate_selected);
      if (ribbon.undo && ribbon.undo->expected == state && ribbon.undo->after == history)
        report.undo = ribbon.undo->receipt;
      else
        ribbon.undo.reset();
    }
    if (report.list == ListState::First && report.snapshot)
      report.list = ListState::Partial;
    if (report.list == ListState::Review && !memory.missing)
      report.status = "Check your list in the game and press Confirm to save changes.";
    if (!stored)
      report.error = "Could not check your saved selections.";
    else if (!complete)
      report.error = "Could not check all the offers in this store.";
    else if (!state.Complete() && !report.backup_only)
      report.status = "Waiting for the store…";
    else if (!report.batch_allowed)
      report.status = "Check your choices in the game.";
    return report;
  }

  using SelectionRoots = std::map<int64_t, il2cpp::GcHandle>;
  void ClearStaged(Context* context, Container* container)
  {
    if (CurrentContext(Header()) == context && context->Get<"BulkSelectionContainer", Container*>() == container)
      context->TryCall<"ClearBundleSelectionChanges", void()>();
  }

  std::string SaveSelections(const State& state, const History& history, const std::optional<History>& guard,
                             const Choices& expected, const SelectionRoots& items, const Ids& removals)
  {
    auto* context   = state.context;
    auto* container = context->Get<"BulkSelectionContainer", Container*>();
    if (!container || Observe() != state || ReadHistory(state.scope) != history
        || !Manager::Class::Method<void(bool)>("SaveBulkSelectionCollection")
        || !Context::Class::Method<void()>("ClearBundleSelectionChanges")
        || !Context::Class::Method<void(Bundle*, uint32_t)>("SetBundleQuantityForBulkSelection"))
      return "The store changed or is unavailable. Reopen the store and try again.";
    bool staged = false;
    try {
      std::map<int64_t, int32_t> additions;
      // Change quantities and add offers first, so that group sizes remain testable until the removal pass.
      auto ready = std::ranges::all_of(items, [&](const auto& entry) {
        const auto id = entry.first;
        if (removals.contains(id))
          return true;
        auto*      bundle = entry.second.template Get<Bundle>();
        const auto q      = expected.at(id);
        const auto prior  = state.live.contains(id) ? state.live.at(id) : 0u;
        return bundle && context->TryCall<"SetBundleQuantityForBulkSelection", void(Bundle*, uint32_t)>(bundle, q)
               && container->StagedQuantity(bundle, state.scope.key == Factions, id, q, &additions, prior);
      });
      if (ready)
        ready = std::ranges::all_of(removals, [&](int64_t id) {
          auto* bundle = items.at(id).Get<Bundle>();
          return bundle
                 && context->TryCall<"SetBundleQuantityForBulkSelection", void(Bundle*, uint32_t)>(bundle, 0u)
                        .succeeded;
        });
      Ids  removed;
      auto before = ready ? Observe({.removed = &removed, .staged_pending = &state.pending}) : std::nullopt;
      staged      = before && state.SameBinding(*before) && mirror::Staged(state.live, before->live, removals, removed)
                    && before->persisted == state.persisted && ReadHistory(state.scope) == history
                    && (!guard || WriteHistory(state.scope, history, *guard, true));
    } catch (...) {
    }
    const bool saved = review::SaveStaged(
        staged, [&] { return state.shop->TryCall<"SaveBulkSelectionCollection", void(bool)>(true).succeeded; },
        [&] { ClearStaged(context, container); });
    if (!staged)
      return "Could not verify the queued selections. Reopen the store before retrying.";
    if (auto* header = Header(); CurrentContext(header) == context)
      header->TryCall<"RefreshDataAndAnimations", void()>();
    std::string reason;
    auto        after = Observe({.expected = &expected}, &reason);
    if (!saved || !after || !state.SameBinding(*after)) {
      spdlog::warn("[BulkSelections] {} restore readback failed expected={} reason={}", state.scope.key,
                   expected.size(),
                   !saved           ? "save failed"
                   : reason.empty() ? "binding changed"
                                    : reason);
      return "Save unverified. Check Claim Guard before retrying. Your backup is unchanged.";
    }
    spdlog::info("[BulkSelections] {} verified edits={} total={} complete={}", state.scope.key, items.size(),
                 expected.size(), after->Complete());
    return {};
  }

  // Keep an incomplete comparison readable. Only a fresh strict pass can supply the change set for a save.
  bool CheckMirror(const State& state, mirror::Preview& preview, SelectionRoots* roots)
  {
    auto check = [&](mirror::Row& row) {
      const auto quantity = row.after ? row.after : row.before;
      auto       root     = il2cpp::GcHandle::Strong(state.shop->Compatible(row.id, quantity, state.scope.key));
      auto*      bundle   = root.Get<Bundle>();
      if (!bundle)
        return false;
      auto       label = Describe(bundle);
      auto       terms = probe::Details(bundle);
      const bool valid = !label.name.empty() && !label.category.empty() && review::Quote(terms, quantity).is_array();
      if (roots) {
        if (!valid || row.label != label || row.terms != terms)
          return false;
        roots->emplace(row.id, std::move(root));
      } else {
        row.label = std::move(label);
        if (valid)
          row.terms = std::move(terms);
      }
      return valid;
    };
    return preview.CheckOffers(state.live, roots != nullptr, check, [&](int64_t id, uint32_t quantity) {
      return state.shop->Compatible(id, quantity, state.scope.key) != nullptr;
    });
  }

  bool BackUpMirror(const State& state)
  {
    if (state.live.empty())
      return true;
    Snapshot        saved{std::time(nullptr), state.live};
    auto            bytes  = Encode(state.scope, saved, Checksum);
    auto            file   = Path(state.scope);
    auto            folder = file.parent_path() / "before-mirror" / std::to_string(saved.saved);
    std::error_code ec;
    fs::create_directories(folder, ec);
    return !ec && transfer::WriteNew(folder / file.filename(), bytes) && Decode(state.scope, bytes, Checksum) == saved;
  }

  std::string ApplyMirror(const State& state, const History& history, mirror::Preview& preview, const Ids& absent)
  {
    SelectionRoots items;
    if (!state.Complete() || !CheckMirror(state, preview, &items))
      return "An offer or quantity changed. Nothing was applied. Preview the copy again.";
    for (auto id : absent) {
      auto found = state.shop->Lookup(id, state.scope.key);
      if (!found || found.value)
        return "An offer changed. Open Claim Guard again.";
    }
    auto records = mirror::Prepare(state.scope, state.live, history, preview, Checksum, absent);
    if (!records || !BackUpMirror(state))
      return "Could not prepare the changes or verify a backup. Nothing was applied.";
    const auto& desired = preview.source.entries;
    auto        error    = SaveSelections(state, history, records->guard, desired, items, preview.removed);
    ribbon.first_capture = Retry::Clock::now() + std::chrono::milliseconds(650);
    if (!error.empty())
      return error;
    if (!WriteHistory(state.scope, records->guard, records->confirmed, true))
      return "Selections matched, but local history could not be verified. Check Claim Guard.";
    return fmt::format("{} selected. Quantities match the file.{}", desired.size(),
                       state.live.empty() ? "" : "\n\nTo undo, import the dated backup in bulk-copies/before-mirror.");
  }

  bool ConfirmMirror(const State& state, const History& history, const mirror::Preview& preview)
  {
    if (!state.Complete() || !preview.CanReplace())
      return false;
    const auto here = state.live.size(), incoming = preview.source.entries.size();
    auto       title = here == incoming ? "Replace your selections?"
                       : !here ? "Use the imported list?"
                               : fmt::format("Replace {} selection{} with {}?", here, here == 1 ? "" : "s", incoming);
    auto       message =
        fmt::format("{}   ·   {:%b %d, %Y  %H:%M}   ·   {} in file\n\n{}"
                    "{}",
                    state.scope.key == Factions ? "Factions" : "Refinery", ClaimTime(preview.source.saved), incoming,
                    ImportImpact(preview), here ? "\nYour current list will be backed up first.\n" : "\n");
    return store_prompt::Open(title, message, {{"cancel", "CANCEL"}, {"replace", "REPLACE LIST"}},
                              [state, history, preview = preview, tab = CurrentTab(state),
                               absent = ribbon.menu.Absent()](std::string_view action) mutable -> std::string {
                                if (action != "replace")
                                  return {};
                                try {
                                  auto now = Observe();
                                  if (!now || *now != state || ModSessionSuspended() || CurrentTab(*now) != tab
                                      || !BatchAllowed(state, history) || ReadHistory(state.scope) != history)
                                    return "Selections changed. Nothing was applied. Import the file again.";
                                  return ApplyMirror(*now, history, preview, absent);
                                } catch (...) {
                                  return "Could not verify the new list. Check the store before retrying.";
                                }
                              });
  }

  bool SaveCurrentList(const State& state)
  {
    const auto& history = ribbon.menu.BatchHistory();
    if (!history || !state.Complete() || !BatchAllowed(state, *history) || ModSessionSuspended()
        || !ribbon.menu.AllNotices().empty() || ReadSnapshot(state.scope) != ribbon.menu.ManualCopy())
      return false;
    auto next = SaveCurrent(state.scope, *history, state.live, state.persisted);
    if (!next || Observe() != state || !WriteHistory(state.scope, *history, *next, true))
      return false;
    postponed.erase(HistoryPath(state.scope));
    ribbon.undo.reset();
    ribbon.menu.Checking();
    ribbon.menu.ListSaved(*next);
    ribbon.refresh.Presented();
    spdlog::info("[BulkSelections] {} saved local selections={} verified=true", state.scope.key, state.live.size());
    return true;
  }

  // Removing an absent or unsupported choice edits history alone. Failed native
  // reads cannot prove either absence or loss of quantity support.
  bool CheckUnavailable(const State& state, const review::Item& item, const History& history)
  {
    if (!state.Complete() || ModSessionSuspended() || store_prompt::Active() || !BatchAllowed(state, history)
        || history != ribbon.menu.BatchHistory() || ribbon.menu.Absent().contains(item.id) != item.unavailable
        || state.persisted.contains(item.id) || !review::StillUnavailable(history, state.scope, item, state.live))
      return false;
    auto found = state.shop->Lookup(item.id, state.scope.key);
    if (!found)
      return false;
    if (item.unavailable)
      return !found.value && Observe() == state;
    auto* bundle = found.value;
    if (!bundle || Describe(bundle) != item.label)
      return false;
    auto loading = bundle->TryCall<"get_IsLoading", bool()>();
    auto allowed = bundle->TryCall<"get_IsEligibleForBulkSelection", bool()>();
    if (!loading || loading.value || !allowed)
      return false;
    if (allowed.value) {
      auto supported = state.shop->CheckQuantity(bundle, item.quantity);
      if (!supported || supported.value)
        return false;
    }
    return Observe() == state;
  }

  bool ParkUnavailable(const State& state, review::Item item)
  {
    auto history = ReadHistory(state.scope);
    if (!item.unavailable || !history || !CheckUnavailable(state, item, *history))
      return false;
    auto before    = ReadLater(state.scope);
    auto later     = before;
    later[item.id] = item.quantity;
    if (!WriteLater(state.scope, before, later))
      return false;
    spdlog::info("[BulkSelections] {} keep_for_later saved offer={} quantity={} total={}", state.scope.key, item.id,
                 item.quantity, later.size());
    return true;
  }

  bool RemoveUnavailable(const State& state, review::Item item, const History& history)
  {
    if (!CheckUnavailable(state, item, history))
      return false;
    const auto later = item.unavailable ? ReadLater(state.scope) : Choices{};
    auto next = history;
    if (!review::ForgetUnavailable(next, state.scope, item, state.live)
        || !WriteHistory(state.scope, history, next, true))
      return false;
    spdlog::info("[BulkSelections] {} removed saved unavailable offer={}", state.scope.key, item.id);
    ribbon.undo = LastEdit{state, history, std::move(next), {}, "Selection removed"};
    if (later.contains(item.id) && later.at(item.id) == item.quantity)
      ribbon.undo->parked_id = item.id;
    ribbon.menu.Saved("Selection removed");
    return true;
  }

  // A settled scan retires the display preference after removal. Put back only
  // that offer, without changing other choices parked since the removal.
  bool UndoHistory(const LastEdit& edit, const History& expected)
  {
    const auto& state = edit.expected;
    const auto  id    = edit.parked_id;
    if (!id)
      return WriteHistory(state.scope, expected, edit.before, true);
    auto found = state.shop->Lookup(id, state.scope.key);
    if (!found || found.value || Observe() != state)
      return false;
    auto before = ReadLater(state.scope);
    auto later  = before;
    auto q      = edit.before.at(id).confirmed;
    if (later.emplace(id, q).first->second != q || !WriteLater(state.scope, before, later))
      return false;
    if (WriteHistory(state.scope, expected, edit.before, true))
      return true;
    if (!WriteLater(state.scope, later, before))
      spdlog::warn("[BulkSelections] Could not roll back the saved-for-later preference");
    return false;
  }

  bool UndoLast(std::string& feedback)
  {
    auto edit = std::move(ribbon.undo);
    ribbon.undo.reset();
    if (!edit || ModSessionSuspended() || store_prompt::Active())
      return false;
    const auto& state = edit->expected;
    if (!state.Complete() || state != ribbon.shown || edit->after != ribbon.menu.BatchHistory()
        || !BatchAllowed(state, edit->after) || Observe() != state || ReadHistory(state.scope) != edit->after)
      return false;
    // Only remove the exact additions from this receipt. An interrupted save
    // must not leave an automatic rule that can replay the action.
    std::optional<History> guard;
    if (!edit->additions.empty()) {
      SelectionRoots items;
      Choices        desired = state.live;
      Ids            removals;
      guard = edit->after;
      for (const auto& [id, terms] : edit->additions) {
        auto row = guard->find(id);
        if (row == guard->end() || !desired.contains(id) || desired.at(id) != row->second.confirmed)
          return false;
        auto  root   = il2cpp::GcHandle::Strong(state.shop->Compatible(id, desired.at(id), state.scope.key));
        auto* bundle = root.Get<Bundle>();
        if (!bundle || Describe(bundle) != row->second.label || probe::Details(bundle) != terms)
          return false;
        row->second.automatic.clear();
        row->second.review_required = true;
        items.emplace(id, std::move(root));
        removals.insert(id);
        desired.erase(id);
      }
      auto error = SaveSelections(state, edit->after, guard, desired, items, removals);
      if (!error.empty()) {
        feedback = std::move(error);
        return false;
      }
    }
    if (!UndoHistory(*edit, guard ? *guard : edit->after)) {
      if (guard)
        unavailable_history.insert(HistoryPath(state.scope));
      feedback = "Couldn’t update the backup. Check your selections.";
      return false;
    }
    spdlog::info("[BulkSelections] {} undo verified additions={}", state.scope.key, edit->additions.size());
    ribbon.menu.Saved("Undone");
    return true;
  }

  const char* ChoiceName(review::Pick pick)
  {
    switch (pick) {
      case review::Pick::Forever:
        return "Always Keep";
      case review::Pick::Price:
        return "At This Price";
      case review::Pick::Once:
        return "Add Back Once";
      case review::Pick::Automatic:
        return "Auto Restore";
      case review::Pick::Leave:
        return "Remove";
      default:
        return "Restore";
    }
  }

  // The visible count and the exact same reviewed rows drive one native save.
  // Recheck each bundle before staging anything. Never replace the whole store.
  bool Recover(const State& state, const review::Draft& draft, std::string& feedback, review::Pick pick,
               const CaptureJob* work = nullptr)
  {
    if ((work != nullptr) != (pick == review::Pick::Automatic) || !state.Complete() || ModSessionSuspended()
        || !state.context->Ready() || CurrentContext(Header()) != state.context || store_prompt::Active())
      return false;
    // The native save can close the drawer and release its report. Own the verified disk read across it.
    const auto baseline = ReadHistory(state.scope);
    if (!baseline || baseline != (work ? work->sample->previous : ribbon.menu.BatchHistory())
        || !BatchAllowed(state, *baseline)
        || ReadSnapshot(state.scope) != (work ? work->sample->snapshot : ribbon.menu.ManualCopy()))
      return false;
    const auto& reviewed = work ? work->result->review_items : ribbon.menu.ItemsToReview();
    auto plan = review::PrepareRecovery(state.scope, *baseline, state.live, reviewed, draft, !work, Checksum, pick);
    if (!plan)
      return false;
    std::optional<LastEdit> undo;
    if (!work) {
      undo.emplace(LastEdit{state, *baseline, plan->history});
      undo->expected.live = undo->expected.persisted = plan->expected;
      undo->receipt = fmt::format("{} added back · {}", draft.size(), ChoiceName(pick));
    }
    SelectionRoots items;
    for (const auto& [to, from] : plan->targets) {
      const auto& item = reviewed.at(from);
      auto root = il2cpp::GcHandle::Strong(state.shop->Compatible(to, item.quantity, state.scope.key));
      auto* bundle = root.Get<Bundle>();
      if (!bundle || Describe(bundle) != item.Target() || probe::Details(bundle) != item.terms
          || !review::CanSubstitute(item, [&](int64_t id) { return state.shop->Lookup(id, state.scope.key); }))
        return false;
      if (undo)
        undo->additions.emplace(to, item.terms);
      items.emplace(to, std::move(root));
    }
    auto guard = review::GuardApprovals(*baseline, plan->affected, pick);
    auto error = SaveSelections(state, *baseline, guard, plan->expected, items, {});
    if (!error.empty()) {
      feedback = std::move(error);
      return false;
    }
    if (!WriteHistory(state.scope, guard ? *guard : *baseline, plan->history, true)) {
      unavailable_history.insert(HistoryPath(state.scope));
      feedback = "List changed. Couldn’t save it on this PC. Check your selections.";
      return false;
    }
    ribbon.undo = std::move(undo);
    spdlog::info("[BulkSelections] {} restored={} mode={} verified_total={}", state.scope.key, items.size(),
                 ChoiceName(pick), plan->expected.size());
    ribbon.menu.Saved(fmt::format("{} added back", items.size()));
    return true;
  }

  // The picker can outlive a selection change. Recheck the lists before opening
  // it and again on completion. Actual replacement still requires Observe().
  std::optional<State> TransferState()
  {
    if (!ribbon.menu.BackupOnly())
      return Observe();
    std::string reason;
    auto        state = Observe({.review = true}, &reason);
    if (!state || state != ribbon.shown)
      return {};
    auto history = ReadHistory(state->scope);
    const auto& unlisted = ribbon.menu.Unlisted();
    if (!history || !ActiveBackup(*state, *history, unlisted))
      return {};
    for (auto id : unlisted) {
      auto offer = state->shop->Lookup(id, state->scope.key);
      if (!offer || offer.value)
        return {};
    }
    return state;
  }

  // A picker belongs to this open drawer. Never carry its result to another player or store.
  void StartTransfer(bool exporting)
  {
    if (ribbon.transfer.origin)
      return;
    auto  state = TransferState();
    auto& menu  = ribbon.menu;
    if (!state || state != ribbon.shown || !ribbon.refresh.Current()
        || (exporting ? state->live.empty() : !menu.CanImport())) {
      menu.Error("Selections changed. Check the store again.");
      return;
    }
    try {
      auto& task     = ribbon.transfer;
      task.origin.emplace(std::move(*state), ribbon.refresh.revision, menu.BackupOnly());
      task.exporting = exporting;
      task.picker    = OpenClaimPicker(exporting ? ClaimPicker::ExportFolder : ClaimPicker::ImportList);
      menu.FileStatus(exporting ? "Choose a folder for your list." : "Choose a backup for this store.", true);
    } catch (...) {
      ribbon.transfer = {};
      menu.Error("Could not open the file picker.", exporting ? Action::Export : Action::Import);
    }
  }

  // External folders can be slow. Only copied data crosses the worker boundary.
  Action PollTransfer()
  {
    auto& task = ribbon.transfer;
    auto& menu = ribbon.menu;
    auto  fail = [&](std::string reason) {
      const auto retry = task.exporting ? Action::Export : Action::Import;
      task = {};
      menu.FileStatus({});
      menu.Error(std::move(reason), retry);
      return Action::TabChanged;
    };
    auto ready = [](auto& future) {
      return future.valid() && future.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    };
    if (!ready(task.picker) && !ready(task.io))
      return Action::None;
    try {
      auto state = TransferState();
      if (!state || !task.origin || !task.origin->Matches(*state, ribbon.refresh.revision, menu.BackupOnly())
          || state != ribbon.shown || !menu.Open() || ModSessionSuspended())
        return fail("Your list changed. Open Manage Backup again.");
      if (task.picker.valid()) {
        auto chosen = task.picker.get();
        if (chosen.empty()) {
          task = {};
          menu.FileStatus({});
          return Action::TabChanged;
        }
        auto path = File::FromUtf8(chosen);
        auto portable = transfer::ExportScope(state->scope, File::Config(), File::DefaultConfig(), shop_choices::User,
                                              data_sync::DestinationFingerprint);
        if (!portable.Valid())
          return fail("Account changed. Reopen Claim Guard.");
        if (task.exporting) {
          Snapshot saved{std::time(nullptr), task.origin->initial.live};
          auto     name =
              fmt::format("STFC-{}-{:%Y%m%d-%H%M%S}.snapshot", state->scope.key == Factions ? "Factions" : "Refinery",
                          ClaimTime(saved.saved));
          task.name = name;
          task.io   = mod_tasks::RunBackground([file = path / name, portable, saved = std::move(saved)] {
            return transfer::WriteNew(file, Encode(portable, saved, Checksum)) ? std::optional{saved} : std::nullopt;
          });
        } else {
          task.io = mod_tasks::RunBackground([path, scope = state->scope, owner = portable.owner] {
            return transfer::ReadList(scope, path, std::time(nullptr), Checksum, owner);
          });
        }
        menu.FileStatus(task.exporting ? "Saving your list…" : "Checking the file…", true);
        return Action::TabChanged;
      }
      auto copy = task.io.get();
      if (task.exporting) {
        if (!copy)
          return fail("Could not export your backup. Choose another folder.");
        task = {};
        menu.FileStatus("Backup exported");
        return Action::TabChanged;
      }
      if (!copy)
        return fail("Could not open this backup.");
      // The picker result belongs to this drawer. Confirmation captures the exact preview by value.
      const auto& history = menu.BatchHistory();
      if (!menu.BackupOnly() && (!history || !BatchAllowed(*state, *history) || ReadHistory(state->scope) != history))
        return fail("Selections changed. Open the backup again.");
      auto preview = mirror::Compare(state->live, std::move(*copy));
      if (!CheckMirror(*state, preview, nullptr) || TransferState() != state
          || !task.origin->Matches(*state, ribbon.refresh.revision, menu.BackupOnly()))
        return fail("Offer or quantity unavailable. Check the store.");
      task = {};
      menu.FileStatus({});
      menu.PreviewMirror(std::move(preview));
      return Action::TabChanged;
    } catch (...) {
      return fail("File unavailable. Check permissions and retry.");
    }
  }

  void FinishOpening(const char* result, int64_t result_us = -1, int64_t draw_us = -1)
  {
    if (!ribbon.opening)
      return;
    auto timing = *ribbon.opening;
    ribbon.opening.reset();
    spdlog::info("[BulkSelections] {} open result={} capture={} first_draw_us={} "
                 "result_seen_us={} draw_us={} total_us={} recheck={} button={}",
                 shop_choices::Refinery(ribbon.section) ? "Refinery" : "Factions", result, timing.capture,
                 timing.first_draw_us, result_us, draw_us, timing.Elapsed(Retry::Clock::now()), timing.recheck,
                 ribbon.menu.Painted() ? "blue" : "plain");
  }

  void Close(bool opening_toolbar = false, bool retain_undo = false)
  {
    if (!retain_undo)
      ribbon.undo.reset();
    FinishOpening("closed");
    ribbon.transfer = {};
    ribbon.interrupted = false;
    if (ribbon.capture && ribbon.capture->decision) {
      ribbon.capture.reset();
      ribbon.first_capture = Retry::Clock::now();
    }
    if (ribbon.menu.Open())
      drawer_input.blocked_frame = unity::Time::frameCount();
    ribbon.pick.reset();
    ribbon.menu.Close(opening_toolbar);
    if (ribbon.shown || !ribbon.retry.reason.empty())
      ribbon.recheck_on_refresh = !ribbon.shown || !ribbon.shown->Complete();
    if (ribbon.shown && ribbon.refresh.next && !ribbon.first_capture && !ribbon.capture)
      ribbon.first_capture = ribbon.refresh.next;
    ribbon.shown.reset();
    ribbon.refresh.next.reset();
    ribbon.retry = {};
  }

  void Forget()
  {
    receipts::Active().clear();
    cooldowns::Queue().clear();
    ribbon  = {};
  }

  void Release()
  {
    FinishOpening("unbound");
    ribbon.indicators.Clear();
    ribbon.menu.Clear();
    ribbon = {};
  }

  void LoadLater(Report& report, const Scope& scope)
  {
    if (report.absent.empty() && report.pending_items.empty())
      return;
    report.parked.merge(ReadLater(scope));
    spdlog::info("[BulkSelections] {} keep_for_later loaded={} absent={}", scope.key, report.parked.size(),
                 report.absent.size());
  }

  // Both a prepared comparison and a reopened drawer can outlive an offer's
  // absence. Limit synchronous lookups and send larger lists through the sliced scan.
  const char* RecheckReason(const State& state, const Ids& absent, Retry::Clock::duration age)
  {
    if (age >= std::chrono::seconds(90))
      return "age";
    if (absent.size() > 16)
      return "many_absent";
    for (auto id : absent) {
      auto found = state.shop->Lookup(id, state.scope.key);
      if (!found || found.value)
        return found ? "returned" : "lookup_failed";
    }
    return nullptr;
  }

  void ShowFindings(review::Items items, const State& state)
  {
    const auto& pick = ribbon.pick;
    ribbon.menu.SetFindings(
        std::move(items), pick ? pick->saved : 0, pick ? pick->offer : 0, state.scope, [&](const auto& tabs) {
          auto* owner = ribbon.canvas.Get<CanvasController>();
          return unity::Alive(owner)
                     ? OfferIndicators::Titles(owner->gameObject(), state.context, state.scope.key == Factions, tabs)
                     : TabTitles{};
        });
  }

  bool ReopenOverview(const State& state, Retry::Clock::time_point now, const char*& reason)
  {
    auto miss = [&](const char* why) {
      reason = why;
      return false;
    };
    if (!ribbon.recent || ribbon.capture)
      return miss("no_overview");
    if (ribbon.first_capture || !state.Complete())
      return miss("pending");
    if (ribbon.pick)
      return miss("offer");
    const auto& recent = *ribbon.recent;
    if (recent.revision != ribbon.refresh.revision)
      return miss(ribbon.last_change);
    if (recent.state != state)
      return miss("selection_or_context");
    if (!BatchAllowed(state, *recent.report.batch_history))
      return miss("review");
    if (auto* why = RecheckReason(state, recent.report.absent, now - recent.checked))
      return miss(why);
    if (ReadHistory(state.scope) != recent.report.batch_history || ReadSnapshot(state.scope) != recent.report.snapshot)
      return miss("files");
    auto report = recent.report;
    LoadLater(report, state.scope);
    ribbon.menu.Set(std::move(report));
    ShowFindings({}, state);
    return true;
  }

  bool ReadComparison(bool automatic, bool opening)
  {
    ribbon.refresh.next.reset();
    const auto  now = Retry::Clock::now();
    std::string why;
    auto        state     = Observe({.review = true}, &why);
    auto&       retry     = ribbon.retry;
    const bool  recovered = !retry.reason.empty() && why.empty();
    const bool  changed   = retry.Schedule(now, why);
    if (changed || (!automatic && !why.empty()))
      spdlog::info("[BulkSelections] {} {} reason={}", shop_choices::Refinery(ribbon.section) ? "Refinery" : "Factions",
                   state ? "preview" : "waiting", why);
    // On a persistent difference never walk the catalog or touch files
    // again just because a timer expired.
    if (automatic && !ribbon.refresh.NeedAssessment(changed || recovered, state == ribbon.shown))
      return false;
    if (ribbon.transfer.origin) {
      // An export already writing a file owns a frozen copy. Forget its
      // completion here, but never imply that the write was rolled back.
      ribbon.interrupted = !ribbon.transfer.exporting || ribbon.transfer.picker.valid();
      ribbon.transfer    = {};
    }
    if (!state) {
      ribbon.shown.reset();
      ribbon.capture.reset();
      ribbon.recent.reset();
      ribbon.menu.SelectTab({});
      ribbon.menu.Set({why, shop_choices::Refinery(ribbon.section) ? "Refinery claims" : "Faction claims"});
      return true;
    }
    auto tab = CurrentTab(*state);
    ribbon.menu.SelectTab(std::move(tab));
    const char* recheck   = opening ? "pending" : "refresh";
    if (opening && why.empty() && ReopenOverview(*state, now, recheck)) {
      ribbon.refresh.Presented();
      ribbon.shown = std::move(state);
      if (ribbon.opening)
        ribbon.opening->capture = "reused";
      return true;
    }
    ribbon.first_capture.reset();
    const bool matching = opening && ribbon.capture && ribbon.capture->state == *state
                          && ribbon.capture->revision == ribbon.refresh.revision;
    const bool ready = matching && ribbon.capture->result->ready.load(std::memory_order_acquire);
    // Read worker-owned data only after the acquire above.
    const char* stale = nullptr;
    if (ready && !ribbon.capture->result->failed) {
      const auto& sample = *ribbon.capture->sample;
      stale = RecheckReason(*state, state->Complete() ? sample.absent : sample.unlisted, now - ribbon.capture->started);
    }
    const bool reuse =
        matching && (!ready || (!ribbon.capture->result->failed && !stale && !ribbon.capture->deferred_keep));
    if (ribbon.opening) {
      ribbon.opening->capture = !reuse ? "new" : ready ? "cached" : "in_flight";
      if (!reuse) {
        if (opening && ribbon.capture) {
          recheck = !matching ? "selection_or_context" : stale ? stale : "failed";
          if (ribbon.capture->revision != ribbon.refresh.revision)
            recheck = ribbon.last_change;
        }
        ribbon.opening->recheck = recheck;
      }
    }
    if (!reuse)
      BeginCapture(*state, now);
    ribbon.shown = std::move(state);
    ribbon.menu.Set(
        {"Checking selections…", ribbon.shown->scope.key == Factions ? "Faction claims" : "Refinery claims"});
    return true;
  }

  il2cpp::GcHandle CurrentOffer(const State& state, const review::Item& item)
  {
    auto  root   = il2cpp::GcHandle::Strong(state.shop->Find(item.id, state.scope.key));
    auto* bundle = root.Get<Bundle>();
    if (!bundle || Describe(bundle) != item.label || probe::Details(bundle) != item.terms)
      return {};
    return root;
  }

  bool KeepNotice()
  {
    const auto* item = ribbon.menu.Notice();
    if (!item)
      return false;
    auto state = Observe();
    if (!state || state != ribbon.shown || ((item->selected || item->off) && !CurrentOffer(*state, *item)))
      return false;
    auto history = ReadHistory(state->scope);
    if (!history || !history->contains(item->id))
      return false;
    auto  next = *history;
    auto& row  = next.at(item->id);
    if (row.removed != item->off || row.last != item->quantity)
      return false;
    const bool remember = ribbon.menu.Remember();
    row.acknowledged    = remember ? item->signature : std::string{};
    if (!WriteHistory(state->scope, *history, next))
      return false;
    ribbon.menu.NoticeSaved(*history, next);
    ribbon.refresh.Presented();
    spdlog::info("[BulkSelections] {} kept offer={} quantity={} remember={}", state->scope.key, item->id,
                 item->quantity, remember);
    ribbon.menu.Saved(remember ? "Choice saved" : "Kept for now");
    return true;
  }

  std::string RemoveSelection(const State& state, const History& history, const review::Item& item, bool remember)
  {
    auto  expected = review::Without(item, state.live);
    auto  root     = CurrentOffer(state, item);
    auto* bundle   = root.Get<Bundle>();
    auto* context   = state.context;
    auto* container = context->Get<"BulkSelectionContainer", Container*>();
    Ids   existing;
    if (!expected || !bundle || !container || Observe({.removed = &existing}) != state || !existing.empty()
        || ReadHistory(state.scope) != history || !Manager::Class::Method<void(bool)>("SaveBulkSelectionCollection")
        || !Context::Class::Method<void()>("ClearBundleSelectionChanges")
        || !Context::Class::Method<void(Bundle*, uint32_t)>("SetBundleQuantityForBulkSelection"))
      return "Offer changed or unavailable. Check the store again.";
    auto next = history;
    Compare(next, *expected, state.live, Change::Confirmed, {item.id});
    auto& row = next.at(item.id);
    // Track future changes to this offer without making a deliberate removal restorable.
    row.review_required  = true;
    row.acknowledged     = remember ? item.signature : std::string{};
    const auto path      = HistoryPath(state.scope);
    // Verify the game's own deselection list before committing the staged edit.
    auto pending                        = history;
    pending.at(item.id).automatic.clear();
    pending.at(item.id).review_required = true;
    bool valid                          = false;
    try {
      if (context->TryCall<"SetBundleQuantityForBulkSelection", void(Bundle*, uint32_t)>(bundle, 0u)) {
        Ids  removed;
        auto staged = Observe({.removed = &removed, .staged_pending = &state.pending});
        valid       = staged && state.SameBinding(*staged)
                      && review::StagedRemoval(state.live, *expected, staged->live, staged->persisted, removed, item.id)
                      // If native save succeeds but verification is interrupted, even after restart this ID
                // must be reviewed individually before it can be included in a restore.
                && WriteHistory(state.scope, history, pending, true);
      }
    } catch (...) {
    }
    bool guarded = valid && unavailable_history.insert(path).second;
    bool saved   = review::SaveStaged(
        valid, [&] { return state.shop->TryCall<"SaveBulkSelectionCollection", void(bool)>(true).succeeded; },
        [&] { ClearStaged(context, container); });
    if (!valid)
      return "Couldn’t verify removal. Check bulk selections in the store.";
    if (auto* header = Header(); CurrentContext(header) == context)
      header->TryCall<"RefreshDataAndAnimations", void()>();
    auto after           = Observe({.expected = &*expected});
    ribbon.first_capture = Retry::Clock::now() + std::chrono::milliseconds(650);
    if (!saved || !after || !state.SameBinding(*after) || !WriteHistory(state.scope, pending, next)) {
      spdlog::warn("[BulkSelections] {} removal unverified", state.scope.key);
      return "Save unverified. Check Claim Guard before retrying.";
    }
    if (guarded)
      unavailable_history.erase(path);
    spdlog::info("[BulkSelections] {} removal verified total={} remember={}", state.scope.key, expected->size(),
                 remember);
    if (ribbon.menu.Saved("Selection removed"))
      return {};
    return "Removed from bulk selections.";
  }

  bool OpenRemoval()
  {
    const auto* item  = ribbon.menu.Notice(true);
    auto        state = Observe();
    if (!item || !state || state != ribbon.shown || (!item->forget_only && !review::Without(*item, state->live)))
      return false;
    auto history = ReadHistory(state->scope);
    if (!history || !history->contains(item->id))
      return false;
    if (item->forget_only) {
      auto next = *history;
      if (!review::ForgetUnresolved(next, *item, state->scope.client, state->live, state->persisted))
        return false;
      const auto message = fmt::format("{}  ×{}  ·  Offer {}\n\nClaim Guard will stop watching for this choice.",
                                       item->label.name, item->quantity, item->id);
      return store_prompt::Open("Forget this choice?", message, {{"cancel", "CANCEL"}, {"forget", "FORGET"}},
                                [before = *state, prior = std::move(*history),
                                 next = std::move(next)](std::string_view action) -> std::string {
                                  if (action != "forget")
                                    return {};
                                  try {
                                    if (!ModSessionSuspended() && Observe() == before
                                        && WriteHistory(before.scope, prior, next, true)) {
                                      ribbon.first_capture = Retry::Clock::now();
                                      return "Choice forgotten.";
                                    }
                                  } catch (...) {
                                  }
                                  return "Could not forget this choice. Check Claim Guard.";
                                });
    }
    const auto& row = history->at(item->id);
    if (row.removed || !row.present || row.last != item->quantity || row.label != item->label)
      return false;
    const auto title = state->scope.key == Factions ? "Remove from Bulk Claim?" : "Remove from Bulk Refine?";
    auto name = item->namesake
                    ? fmt::format("#{} · {} · {}", item->id, CategoryTitle(item->label.category), item->label.name)
                    : item->label.name;
    return store_prompt::Open(title,
                              fmt::format("{}  ×{}\n\n{} selected → {} selected\nThis removal cannot be undone.", name,
                                          item->quantity, state->live.size(), state->live.size() - 1),
                              {{"cancel", "CANCEL"}, {"remove", "REMOVE"}},
                              [before = *state, tab = CurrentTab(*state), history = std::move(*history), item = *item,
                               remember = ribbon.menu.Remember()](std::string_view action) -> std::string {
                                try {
                                  if (action != "remove")
                                    return {};
                                  auto now = Observe();
                                  if (ModSessionSuspended() || !now || *now != before || CurrentTab(*now) != tab)
                                    return "Selections changed. Check the store again.";
                                  return RemoveSelection(*now, history, item, remember);
                                } catch (...) {
                                  return "Could not verify removal. Check Claim Guard.";
                                }
                              });
  }

  void MarkOffers(const review::Items& items, bool settled)
  {
    auto marks = review::Indicators::From(items, settled);
    // A recycled card must never keep its last offer's badge. If the shared
    // bind/release hooks are unavailable, retain only the tab and store cues.
    if (!marks.offers.empty() && !std::ranges::any_of(FeatureInstallations(), [](const FeatureInstallation& feature) {
          return feature.frame_ready && feature.name && std::string_view(feature.name) == kAllianceGamesStore.name;
        }))
      marks.offers.clear();
    ribbon.menu.Alert(marks.count);
    ribbon.indicators.Set(std::move(marks), ribbon.canvas.Get<CanvasController>(), CurrentContext(Header()),
                          ribbon.menu.Font(), ribbon.section == SectionID::Shop_MainFactions);
  }

  // While native bulk preferences contain unresolved offers, use the game's
  // filtered serializer and keep each other pending entry in this store.
  // A normal global save serializes only the resolved part of the selection.
  bool CommitPending(const State& state, Container* container, const review::Item& item, const review::Edit& plan,
                     const Choices& supplement, const char*& step)
  {
    step          = "pending bindings";
    auto* prefs   = Preferences::Existing();
    auto  key     = state.shop->TryCall<"GetPersistentPrefsKey", Il2CppString*(SectionID)>(state.section);
    auto  pending = container->TryCall<"get_PendingBundleQuantityDictionary", il2cpp::Object*()>();
    if (!prefs || !key || !key.value || !il2cpp::Equals(key.value, state.scope.key) || !pending || !pending.value
        || !Container::Class::Method<void()>("ApplyChanges")
        || !Preferences::Class::Method<void(Il2CppString*, Strings*, bool)>("SetStringList"))
      return false;
    auto* filter =
        state.scope.key == bulk_copy::Refinery ? state.shop->Get<"RefineryShopCategories", il2cpp::Object*>() : nullptr;
    if (state.scope.key == bulk_copy::Refinery && !filter)
      return false;
    auto temp = container->TryCall<"GetBulkSelectionStringList", Strings*(il2cpp::Object*)>(filter);
    auto root = il2cpp::GcHandle::Strong(temp ? temp.value : nullptr);
    step      = "committed snapshot";
    if (!root || ReadList(temp.value, "Committed", nullptr) != state.live
        || ReadPending(pending.value, static_cast<int32_t>(state.pending.size())) != state.pending)
      return false;
    step        = "preference snapshot";
    auto before = prefs->TryCall<"GetStringList", Strings*(Il2CppString*, bool)>(key.value, false);
    if (!before || !before.value || before.value == temp.value
        || ReadList(before.value, "Saved", nullptr) != state.persisted)
      return false;
    auto preserve = il2cpp::GcHandle::Strong(before.value);
    if (!preserve)
      return false;
    step = "append selection";
    for (auto [id, q] : supplement) {
      auto* text = il2cpp::NewString(fmt::format("{}:{}", id, q));
      if (!text || !temp.value->TryCall<"Add", void(Il2CppString*)>(text))
        return false;
    }
    step = "merged snapshot";
    if (ReadList(temp.value, "Merged", nullptr) != plan.saved || CurrentScope(state.scope.key) != state.scope
        || CurrentContext(Header()) != state.context || state.shop != Manager::Existing()
        || prefs != Preferences::Existing())
      return false;
    step        = "retire pending";
    bool retire = state.pending.contains(item.id);
    if (retire) {
      auto removed = pending.value->TryCall<"Remove", bool(int64_t)>(item.id);
      if (!removed || !removed.value)
        return false;
    }
    auto write = [&](Strings* list) {
      return prefs->TryCall<"SetStringList", void(Il2CppString*, Strings*, bool)>(key.value, list, true).succeeded;
    };
    step       = "preference write";
    bool saved = write(temp.value);
    if (saved) {
      step       = "preference readback";
      auto check = prefs->TryCall<"GetStringList", Strings*(Il2CppString*, bool)>(key.value, false);
      saved      = check && check.value && ReadList(check.value, "Saved", nullptr) == plan.saved;
    }
    if (saved) {
      step = "apply selection";
      if (plan.live == state.live || container->TryCall<"ApplyChanges", void()>())
        return true;
    }
    bool restored = !retire || pending.value->TryCall<"set_Item", void(int64_t, uint32_t)>(item.id, item.quantity);
    if (!write(before.value) || !restored)
      spdlog::error("[BulkSelections] {} could not roll back pending selection", state.scope.key);
    return false;
  }

  bool ApplyChoice(State state, review::Item item, review::Pick pick, const History& history,
                   std::string* feedback = nullptr, const CaptureJob* checked = nullptr)
  {
    const bool rotate = !item.return_receipt.empty();
    if (item.CrossOffer()
        && (!checked || checked->revision != ribbon.refresh.revision || checked->state != state
            || !SameReplacement(item, rotate ? checked->result->rotations : checked->result->review_items)))
      return false;
    const auto to        = review::Tile(item);
    const auto path      = HistoryPath(state.scope);
    bool       automatic = pick == review::Pick::Automatic;
    if (!state.CanDecide(history) || !observing_edits || ModSessionSuspended() || store_prompt::Active()
        || !state.context->Ready() || !unity::ActiveAndEnabled(Header()) || CurrentContext(Header()) != state.context
        || (automatic && (state.live.empty() || !BatchAllowed(state, history) || (!rotate && !state.Complete()))))
      return false;
    if (rotate
        && (!automatic
            || !review::CanRotate(item, state.scope, history, state.live, state.persisted, state.pending, Checksum)))
      return false;
    if ((state.pending.contains(item.id) && state.pending.at(item.id) != item.quantity)
        || (to != item.id && state.pending.contains(to)))
      return false;
    auto plan = review::Select(item, pick, state.scope, history, state.live, state.persisted, Checksum);
    if (!plan)
      return false;
    auto  root   = il2cpp::GcHandle::Strong(state.shop->Compatible(to, item.quantity, state.scope.key));
    auto* bundle = root.Get<Bundle>();
    if (!bundle || Describe(bundle) != item.Target() || probe::Details(bundle) != item.terms)
      return false;
    if (!review::CanSubstitute(item, [&](int64_t id) { return state.shop->Lookup(id, state.scope.key); }))
      return false;
    auto*       container = state.context->Get<"BulkSelectionContainer", Container*>();
    std::string why;
    if (!container || Observe({.review = true}, &why) != state || ReadHistory(state.scope) != history)
      return false;
    bool add    = pick != review::Pick::Leave;
    bool                   change = plan->saved != state.persisted || state.pending.contains(item.id);
    std::optional<History> guard;
    const char*            action = rotate ? "Returning version" : ChoiceName(pick);
    if (change) {
      if (!Context::Class::Method<void()>("ClearBundleSelectionChanges")
          || !Context::Class::Method<void(Bundle*, uint32_t)>("SetBundleQuantityForBulkSelection")
          || !Manager::Class::Method<void(bool)>("SaveBulkSelectionCollection"))
        return false;
      if (feedback)
        *feedback = "Couldn’t update this selection. Nothing was saved.";
      bool committed = false;
      const char* step      = "stage quantity";
      auto        commit    = [&]() {
        if (add
            && !state.context->TryCall<"SetBundleQuantityForBulkSelection", void(Bundle*, uint32_t)>(bundle,
                                                                                                     item.quantity))
          return false;
        // Client 283 keeps the edit in VolatileBundleQuantityDictionary.
        // Its serializer still returns the previous selection at this point.
        step = "staged quantity";
        if (add && !container->StagedQuantity(bundle, state.scope.key == Factions, to, item.quantity))
          return false;
        step = "staged snapshot";
        Ids  removed;
        auto staged = Observe({.removed = &removed, .staged_pending = &state.pending});
        if (!staged || !state.SameBinding(*staged) || staged->live != state.live || staged->persisted != state.persisted
            || !removed.empty() || ReadHistory(state.scope) != history)
          return false;
        step            = "selection delta";
        auto supplement = review::Supplement(staged->live, staged->persisted, *plan, item.id, to, item.quantity, add);
        if (!supplement)
          return false;
        if (feedback)
          *feedback = "Save unverified. Check your bulk selections before retrying.";
        step  = "revoke approval";
        // A separate version never revokes the original, even if the native save fails.
        if (!item.variant)
          guard = review::GuardApprovals(history, {item.id}, pick, item.id != to);
        if (guard && !WriteHistory(state.scope, history, *guard, true))
          return false;
        step = "store save";
        return state.Complete() ? state.shop->TryCall<"SaveBulkSelectionCollection", void(bool)>(true).succeeded
                                : CommitPending(state, container, item, *plan, *supplement, step);
      };
      try {
        committed = commit();
      } catch (...) {
      }
      if (!committed) {
        if (add)
          ClearStaged(state.context, container);
        spdlog::warn("[BulkSelections] {} {} stopped at {} pending={} from={} to={} quantity={}", state.scope.key,
                     action, step, !state.Complete(), item.id, to, item.quantity);
        return false;
      }
      if (auto* header = Header(); CurrentContext(header) == state.context)
        header->TryCall<"RefreshDataAndAnimations", void()>();
      auto remaining = state.pending;
      remaining.erase(item.id);
      auto after = remaining.empty() ? Observe({.expected = &plan->live}, &why) : Observe({.review = true}, &why);
      if (!after || !after->CanDecide(plan->history) || after->pending != remaining || !state.SameBinding(*after)
          || after->live != plan->live || after->persisted != plan->saved) {
        unavailable_history.insert(path);
        spdlog::warn("[BulkSelections] {} {} readback failed: {} live={}/{} saved={}/{}", state.scope.key, action, why,
                     after ? after->live.size() : 0, plan->live.size(), after ? after->persisted.size() : 0,
                     plan->saved.size());
        return false;
      }
    }
    if (!WriteHistory(state.scope, guard ? *guard : history, plan->history, true)) {
      if (feedback)
        *feedback = change ? "Selection updated. Couldn’t remember it on this PC."
                           : "Couldn’t remember this choice on this PC.";
      spdlog::warn("[BulkSelections] {} {} history write failed", state.scope.key, action);
      unavailable_history.insert(path);
      return false;
    }
    spdlog::info("[BulkSelections] {} {} verified quantity={} replacement={} pending_kept={} offer={} always_select={}",
                 state.scope.key, action, item.quantity, item.replacement, plan->saved.size() - plan->live.size(), to,
                 add && !plan->history.at(to).automatic.empty());
    ribbon.undo.reset();
    if (!automatic && state.Complete() && BatchAllowed(state, history)) {
      LastEdit edit{state, history, plan->history};
      edit.expected.live      = plan->live;
      edit.expected.persisted = plan->saved;
      if (add)
        edit.additions.emplace(to, std::move(item.terms));
      edit.receipt = add ? fmt::format("Added back ×{} · {}", item.quantity, action) : "Selection removed";
      ribbon.undo  = std::move(edit);
    }
    ribbon.first_capture = Retry::Clock::now() + std::chrono::milliseconds(650);
    ribbon.menu.Checking();
    ribbon.menu.Saved(!add ? "Selection removed" : fmt::format("Added back ×{}", item.quantity));
    return true;
  }

  void ShowStatus(const CaptureJob& work)
  {
    const auto& state = work.state;
    const auto& data = *work.sample;
    if (!data.complete || !data.previous)
      return ribbon.menu.CheckFailed();
    if (ReadOnlyBackup(work))
      return ribbon.menu.Checked();
    if (!state.Complete())
      return ribbon.menu.Checking();
    // A complete comparison includes a lookup for every historical ID. Expire even
    // with the drawer closed, but never act on a preview or an outdated history.
    auto before = ReadLater(state.scope);
    if (!before.empty()) {
      auto later = before;
      review::PruneLater(later, data.history, data.absent, state.scope.client);
      if (later != before && ReadHistory(state.scope) == data.previous) {
        if (WriteLater(state.scope, before, later))
          spdlog::info("[BulkSelections] {} keep_for_later expired={} remaining={}", state.scope.key,
                       before.size() - later.size(), later.size());
        else
          spdlog::warn("[BulkSelections] {} could not update saved-for-later list", state.scope.key);
      }
    }
    review::AddUnresolved(work.result->review_items, data.history, state.scope.client, state.live, state.persisted);
    std::erase_if(work.result->review_items, [&](const auto& entry) {
      auto prior = data.history.find(entry.first);
      return prior != data.history.end() && review::CoversSelected(prior->second, entry.second, state.scope, Checksum);
    });
    ribbon.menu.Checked();
  }

  bool SelectionForeground(CanvasController* owner)
  {
    int layer{};
    if (const auto* reason = store_prompt::Active() ? "store_prompt" : SelectionBlocker(owner, layer)) {
      spdlog::info("[BulkSelections] Selection deferred before save reason={} layer={}", reason, layer);
      return false;
    }
    if (layer)
      spdlog::info("[BulkSelections] Selection allowed with passive overlay layer={}", layer);
    return true;
  }

  bool TryAutomatic(CaptureJob& work)
  {
    auto        sample = work.sample; // Native saves may rebind the header and retire the original capture.
    const auto& data   = *sample;
    if (work.state.live.empty() || !data.complete || !data.previous || !work.state.CanDecide(*data.previous)
        || ModSessionSuspended() || !BatchAllowed(work.state, *data.previous))
      return false;
    // Resolve one approved pair at a time. Each successful save invalidates
    // the capture, so the next pair must pass a fresh comparison and readback.
    review::Draft       batch;
    const review::Item* first = nullptr;
    for (const auto& [id, item] : work.result->rotations) {
      if (review::OfferFor(work.result->rotations, id, review::Tile(item))
          && review::CanRotate(item, work.state.scope, *data.previous, work.state.live, work.state.persisted,
                               work.state.pending, Checksum)) {
        first = &item;
        break;
      }
    }
    // Ordinary automatic recovery still requires a fully settled store.
    if (!first && work.state.Complete()) {
      for (const auto& [id, item] : work.result->review_items) {
        if (item.id != id || !review::Approved(*data.previous, item, work.state.scope, Checksum))
          continue;
        if (!first)
          first = &item;
        if (review::Original(item) && review::KeepRule(data.previous->at(id).automatic))
          batch.emplace(id, review::Decision::Restore);
      }
    }
    if (!first)
      return false;
    // A claim popup can outlive the catalog refresh. For a verified rotation
    // schedule a bounded fresh read. Never retry an attempted write.
    if (!SelectionForeground(ribbon.canvas.Get<CanvasController>())) {
      work.deferred_keep = true;
      if (!first->return_receipt.empty() && !ribbon.shown && !ribbon.first_capture && ribbon.capture_retries < 3)
        ribbon.first_capture = Retry::Clock::now() + std::chrono::seconds(++ribbon.capture_retries);
      return false;
    }
    // A shortcut polled before this write belongs to the old selection.
    drawer_input.blocked_frame = unity::Time::frameCount();
    std::string feedback;
    if (batch.size() > 1) {
      const auto state = work.state;
      if (Recover(state, batch, feedback, review::Pick::Automatic, &work)) {
        ribbon.first_capture = Retry::Clock::now() + std::chrono::milliseconds(650);
        return true;
      }
    } else if (ApplyChoice(work.state, *first, review::Pick::Automatic, *data.previous, nullptr, &work)) {
      ribbon.capture_retries = 0;
      return true;
    }
    spdlog::warn("[BulkSelections] Automatic keep deferred for individual review");
    return false;
  }

  // A verified write invalidates every displayed comparison. Keep a mixed list
  // open for the next decision, but never reuse pre-write buttons or quantities.
  void ContinueReview()
  {
    MarkOffers({}, false);
    ribbon.capture.reset();
    if (ribbon.pick) {
      // Retain a verified undo for the toolbar in this same store session.
      Close(false, true);
      ribbon.first_capture = Retry::Clock::now();
      return;
    }
    ReadComparison(false, false);
  }

  // Track only the single visible card, at layout cadence and again on
  // input. Never search the store or walk the catalog to position a popup.
  bool CheckAnchor(CanvasController* owner, RefineSelectionHeader* header, bool input)
  {
    const auto now = Retry::Clock::now();
    if (!input && now < ribbon.check_anchor)
      return true;
    ribbon.check_anchor = now + std::chrono::milliseconds(100);
    auto* context       = CurrentContext(header);
    if (!context || !context->Ready() || (ribbon.shown && context != ribbon.shown->context))
      return false;
    if (input && ribbon.shown && ribbon.menu.SelectTab(CurrentTab(*ribbon.shown)))
      return false;
    auto anchor = ribbon.pick->Bounds(owner);
    return anchor && ribbon.menu.Anchor(*anchor);
  }

  // A replacement depends on the absence of every competing candidate.
  // Reuse the normal sliced assessment only for cross-ID decisions. A
  // closed drawer, new binding or different selection cancels the request.
  bool FinishReplacement(const CaptureJob& work, const State& current, CanvasController* owner, std::string& feedback)
  {
    const auto& request = *work.decision;
    if (work.result->failed || !work.sample->assembled || !work.sample->complete
        || work.sample->previous != request.history || !SelectionForeground(owner))
      return false;
    return ApplyChoice(current, request.item, request.pick, request.history, &feedback, &work);
  }

  void UpdateMenu(RefineSelectionHeader* header)
  {
    ribbon.menu.ExpireReceipt();
    auto* owner = ribbon.canvas.Get<CanvasController>();
    // A native save can unbind the header synchronously even on failed
    // readback. Never let a retired callback paint the next drawer.
    auto still_bound = [&] {
      return Header() == header && ribbon.canvas.Get<CanvasController>() == owner && unity::Alive(owner);
    };
    if (ribbon.pick && ribbon.menu.Expanded())
      Close(true);
    if (ribbon.indicators.Active()) {
      auto pick = ribbon.indicators.Clicked(owner);
      if (pick && !ribbon.menu.Queued() && !store_prompt::Active() && !ModSessionSuspended() && unity::Alive(owner)
          && owner->Visible() && Hub::CurrentSection() == ribbon.section) {
        drawer_input.blocked_frame = unity::Time::frameCount();
        if (ribbon.menu.Open())
          Close();
        ribbon.pick = std::move(pick);
        spdlog::info("[BulkSelections] Offer popup saved={} offer={}", ribbon.pick->saved, ribbon.pick->offer);
      }
    }
    if (!ribbon.pick && !ribbon.menu.Expanded()) {
      if (ribbon.capture && ribbon.capture->decision)
        return Close();
      if (auto& work = ribbon.capture; work && !work->alerted && work->result->ready.load(std::memory_order_acquire)) {
        work->alerted = true;
        std::string reason;
        bool current = work->revision == ribbon.refresh.revision && Observe({.review = true}, &reason) == work->state;
        if (current && !work->result->failed && work->sample->assembled && !work->sample->oversized) {
          ShowStatus(*work);
          const bool restored = TryAutomatic(*work);
          if (!work || !still_bound())
            return;
          if (restored) {
            MarkOffers({}, false);
            ribbon.capture.reset();
            return;
          }
          MarkOffers(work->result->review_items, work->sample->complete && work->sample->previous
                                                     && work->state.CanDecide(*work->sample->previous)
                                                     && observing_edits);
        } else {
          MarkOffers({}, false);
          if (current)
            ribbon.menu.CheckFailed();
          else
            ribbon.menu.Checking();
        }
        if (!current || work->result->failed) {
          ribbon.capture.reset();
          if (!current && ++ribbon.capture_retries <= 3)
            ribbon.first_capture = Retry::Clock::now() + std::chrono::milliseconds(650);
        }
      }
      if (ribbon.menu.Open())
        Close();
      return;
    }

    auto action = ribbon.menu.Open() ? ribbon.menu.Read() : Action::Open;
    if (action == Action::Open)
      ribbon.opening.emplace(OpenTiming{Retry::Clock::now()});
    else if (action == Action::Refresh)
      FinishOpening("refreshed");
    if (action == Action::Close || store_prompt::Active() || ModSessionSuspended())
      return Close();
    if (!unity::Alive(owner) || !owner->Visible() || Hub::CurrentSection() != ribbon.section) {
      spdlog::debug("[BulkSelections] Closing list after store changed");
      return Close();
    }
    if (ribbon.pick && !CheckAnchor(owner, header, action != Action::None)) {
      spdlog::debug("[BulkSelections] Offer popup closed after a binding or visibility change");
      return Close();
    }
    // The toolbar survives tab changes. A card decision belongs only to its
    // current store tab and cannot follow a recycled widget.
    const auto now = std::chrono::steady_clock::now();
    if (ribbon.shown && CurrentContext(header) != ribbon.shown->context) {
      if (ribbon.pick)
        return Close();
      ribbon.shown.reset();
      action = Action::Refresh;
    }
    // Never dispatch a click from an older report against a new catalog.
    if (ribbon.shown && action != Action::None && !ribbon.refresh.Current())
      action = Action::Refresh;
    const bool refreshed   = ribbon.shown && ribbon.refresh.Due(now, ribbon.capture != nullptr);
    const bool tab_changed = refreshed && ribbon.menu.SelectTab(CurrentTab(*ribbon.shown));
    if (tab_changed && ribbon.pick)
      return Close();
    const char* result = nullptr;
    if (ribbon.shown && ribbon.capture && ribbon.capture->result->ready.load(std::memory_order_acquire)) {
      auto        work  = std::move(ribbon.capture);
      auto&       ready = work->result;
      std::string why;
      auto        current = Observe({.review = true}, &why);
      if (work->revision != ribbon.refresh.revision || current != work->state || current != ribbon.shown) {
        action = Action::Refresh;
      } else if (work->decision) {
        std::string feedback = "This offer changed. Check it again.";
        const bool  applied  = action == Action::None && (!ribbon.pick || CheckAnchor(owner, header, true))
                               && FinishReplacement(*work, *current, owner, feedback);
        if (!still_bound() || ribbon.shown != current)
          return;
        if (applied) {
          ContinueReview();
          if (!ribbon.menu.Open())
            return;
        } else {
          ribbon.menu.Error(std::move(feedback));
        }
        action = Action::TabChanged;
      } else if (!ribbon.pick && (!work->alerted || work->deferred_keep) && !ready->failed && work->sample->assembled
                 && !work->sample->oversized && TryAutomatic(*work)) {
        if (!still_bound() || ribbon.shown != current)
          return;
        MarkOffers({}, false);
        action = Action::Refresh;
      } else if (!still_bound() || ribbon.shown != current) {
        return;
      } else if (work->revision != ribbon.refresh.revision) {
        action = Action::Refresh;
      } else {
        Report report;
        if (work->sample->assembled && !ready->failed && !work->sample->oversized) {
          ShowStatus(*work);
          report = Present(*work);
        } else {
          report.title          = current->scope.key == Factions ? "Faction claims" : "Refinery claims";
          report.can_copy       = current->Complete() && !current->live.empty();
        }
        const bool unavailable = ready->failed || work->sample->oversized || !work->sample->assembled;
        if (unavailable) {
          report.can_review = report.can_choose = false;
          report.error                          = "Could not check your selections.";
        }
        if (!unavailable && current->Complete() && report.can_review) {
          report.overview = true;
          report.selected = current->live.size();
        }
        if (report.backup_only) {
          report.overview = true;
          if (!report.can_choose)
            report.status = "Check your saved choices in the bulk editor.";
        } else if (!unavailable && !current->Complete() && report.error.empty() && !current->pending.empty()) {
          report.preview = DescribeReload(current->live, current->persisted, report.saved);
          report.status  = current->CanDecide(work->sample->history) ? "Review one offer at a time."
                                                                     : "Check your choices in the bulk editor.";
        } else if (!why.empty())
          report.status = "Your bulk choices are still changing.";
        if (unavailable)
          MarkOffers({}, false);
        else
          MarkOffers(ready->review_items, report.can_choose);
        if (!ready->review_items.empty())
          spdlog::info("[BulkSelections] {} individual={} complete={} pending={} live={} saved={} actionable={}",
                       current->scope.key, report.can_choose, current->Complete(), current->pending.size(),
                       current->live.size(), current->persisted.size(),
                       std::ranges::count_if(ready->review_items, [](const auto& p) { return p.second.Individual(); }));
        result = unavailable ? "unavailable" : report.backup_only ? "backup" : report.overview ? "ready" : "preview";
        // Only quiet lists qualify. Keep large sets of native lookups on the
        // sliced capture path and keep undo strictly local to the open drawer.
        if (why.empty() && report.overview && report.batch_history && ready->review_items.empty()
            && (report.list == ListState::Saved || report.only_absent) && report.absent.size() <= 16 && !ribbon.pick) {
          ribbon.recent.emplace(RecentOverview{*current, ribbon.refresh.revision, work->started, report});
          ribbon.recent->report.undo.clear();
        }
        if (!ribbon.pick)
          LoadLater(report, current->scope);
        if (std::exchange(ribbon.interrupted, false) && report.error.empty())
          report.error = "Your list changed. Open Manage Backup again.";
        ribbon.refresh.Presented();
        ribbon.menu.Set(std::move(report));
        if (!unavailable)
          ShowFindings(std::move(ready->review_items), *current);
        // A new result can have retired the very decoration that was clicked.
        if (ribbon.pick && !CheckAnchor(owner, header, true))
          return Close();
        action = Action::TabChanged;
      }
    }
    if (action == Action::None)
      action = PollTransfer();
    const bool automatic = action == Action::None && !ribbon.capture && (ribbon.retry.Due(now) || refreshed);
    if (action == Action::None && tab_changed)
      action = Action::TabChanged;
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
      result = nullptr;
      if (!automatic)
        spdlog::info("[BulkSelections] {} Claim Guard", action == Action::Open ? "Opening" : "Refreshing");
      try {
        if (!ReadComparison(automatic, action == Action::Open) && !tab_changed)
          return;
        if (action == Action::Open && ribbon.shown && !ribbon.capture)
          result = "ready";
      } catch (...) {
        ribbon.recent.reset();
        ribbon.shown.reset();
        ribbon.menu.SelectTab({});
        if (ribbon.retry.Schedule(now, "Selection comparison failed."))
          spdlog::warn("[BulkSelections] Could not compare store selections");
        ribbon.menu.Set({ribbon.retry.reason, "Bulk Claim"});
      }
    } else if (action == Action::Import || action == Action::Export) {
      StartTransfer(action == Action::Export);
    } else if (action == Action::KeepList) {
      return Close();
    } else if (action == Action::ReviewChanges) {
      const auto& history = ribbon.menu.BatchHistory();
      const auto& preview = ribbon.menu.Mirror();
      auto        state   = Observe();
      if (!state || state != ribbon.shown || !history || ReadHistory(state->scope) != history
          || !BatchAllowed(*state, *history))
        ribbon.menu.Error("Selections changed. Reopen Claim Guard.");
      else if (preview && ConfirmMirror(*state, *history, *preview))
        return Close();
      else
        ribbon.menu.Error("List changed. Open the backup again.");
    } else if (action == Action::Park) {
      auto  state = Observe();
      auto* item  = ribbon.menu.Choice();
      if (item && state && state == ribbon.shown && ParkUnavailable(*state, *item))
        ribbon.menu.FinishNotice(true);
      else {
        spdlog::warn("[BulkSelections] Could not keep unavailable selection for later");
        ribbon.menu.Error("Couldn’t save this choice. Check the store again.");
      }
    } else if (action == Action::Undo) {
      std::string feedback = "The store changed. Check your selections again.";
      const bool  undone   = UndoLast(feedback);
      if (!still_bound())
        return;
      if (undone)
        ContinueReview();
      else
        ribbon.menu.Error(std::move(feedback));
    } else if (action == Action::Price || action == Action::Forever || action == Action::Once
               || action == Action::Leave) {
      auto*       item = ribbon.menu.Choice();
      auto        pick  = action == Action::Price     ? review::Pick::Price
                          : action == Action::Forever ? review::Pick::Forever
                          : action == Action::Once    ? review::Pick::Once
                                                      : review::Pick::Leave;
      const bool  group = ribbon.menu.GroupChoice() && pick != review::Pick::Leave;
      std::string why;
      auto        state    = group ? Observe() : Observe({.review = true}, &why);
      std::string feedback = "The store changed. Check your selections again.";
      bool        saved    = false;
      if (state && state == ribbon.shown) {
        if (group) {
          auto draft = ribbon.menu.Matches();
          saved      = draft.size() > 1 && Recover(*state, draft, feedback, pick);
        } else if (item) {
          if (auto history = ReadHistory(state->scope);
              history && (!ribbon.menu.BatchHistory() || history == ribbon.menu.BatchHistory())) {
            if (item->CrossOffer() && item->Individual()) {
              BeginCapture(*state, now);
              ribbon.capture->decision.emplace(*item, pick, std::move(*history));
              ribbon.menu.Set({"Checking selections…", "Claim Guard"});
            } else
              saved = item->LocalOnly() ? pick == review::Pick::Leave && RemoveUnavailable(*state, *item, *history)
                                        : ApplyChoice(*state, *item, pick, *history, &feedback);
          }
        }
      }
      if (!still_bound())
        return;
      if (saved) {
        ContinueReview();
        if (!ribbon.menu.Open())
          return;
      } else if (!ribbon.capture || !ribbon.capture->decision)
        ribbon.menu.Error(std::move(feedback));
    } else if (action == Action::Keep || action == Action::Later) {
      if (action == Action::Later || KeepNotice()) {
        const bool direct = ribbon.menu.Single();
        ribbon.menu.FinishNotice(action == Action::Later);
        if (action == Action::Keep) {
          if (ribbon.pick) {
            MarkOffers({}, false);
            ribbon.first_capture = Retry::Clock::now();
          } else
            MarkOffers(ribbon.menu.AllNotices(), true);
        }
        if (direct)
          return Close();
      } else
        ribbon.menu.Error("Couldn’t save this choice. Check the store again.");
    } else if (action == Action::Remove) {
      if (OpenRemoval())
        return Close();
      ribbon.menu.Error("Couldn’t verify this choice. Check the store again.");
    } else if (action == Action::NotNow) {
      if (ribbon.shown && Observe() == ribbon.shown) {
        postponed.insert(HistoryPath(ribbon.shown->scope));
        ribbon.menu.Checked();
      }
      return Close();
    } else if (action == Action::SaveList) {
      auto state = Observe();
      if (!state || state != ribbon.shown)
        ribbon.menu.Error("Your choices changed. Check your selections again.");
      else if (!SaveCurrentList(*state))
        ribbon.menu.Error("Could not save your selections.", Action::SaveList);
    }
    if (!still_bound())
      return;
    const auto draw = ribbon.opening ? Retry::Clock::now() : Retry::Clock::time_point{};
    auto*      host = owner->transform();
    if (!host || !ribbon.menu.Draw(host->As<unity::RectTransform>(), action)) {
      FinishOpening("draw_failed");
      spdlog::warn("[BulkSelections] Could not draw list on store canvas");
      Close();
    } else if (auto& timing = ribbon.opening) {
      const auto end = Retry::Clock::now();
      if (timing->first_draw_us < 0)
        timing->first_draw_us = timing->Elapsed(end);
      if (result)
        FinishOpening(result, timing->Elapsed(draw), timing->Elapsed(end) - timing->Elapsed(draw));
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
    spdlog::debug("[BulkSelections] Claim Guard ready on {}x{} store canvas", bounds.width, bounds.height);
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
    if (header == Header()) {
      // A redraw alone doesn't invalidate the active file dialog or a
      // player's decision. Retire any closed, cached comparison and let
      // the coalesced read below check the active binding and selections.
      ribbon.recent.reset();
      if (ribbon.capture && ribbon.capture->alerted)
        ribbon.Changed("header_refresh");
    }
    if (header != Header() || ribbon.section != section) {
      Release();
      ribbon.header        = il2cpp::GcHandle::Weak(header);
      ribbon.section       = section;
      ribbon.first_capture = Retry::Clock::now() + std::chrono::milliseconds(650);
    } else
      ribbon.StoreRefreshed();
    ribbon.layout_frames = 3;
    PullsAheadSelectionChanged();
  }
  void Unbind(auto original, RefineSelectionHeader* header)
  {
    if (header == Header())
      Release();
    original(header);
  }

  void Frame()
  {
    receipts::game_thread = true;
    if ((!receipts::Active().empty() || !cooldowns::Queue().empty()) && !ModSessionSuspended()) {
      try {
        receipts::Tick();
        cooldowns::Tick(CurrentScope);
      } catch (...) {
        spdlog::warn("[PullCooldown] Unable to check pending receipts or refreshed offers");
      }
    }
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
          spdlog::warn("[BulkSelections] Could not attach Claim Guard to store canvas");
        if (ribbon.layout_frames == 2 && ribbon.indicators.Active())
          ribbon.indicators.Editing(CurrentContext(header));
        if (!ribbon.layout_frames && ribbon.indicators.Active()) {
          auto* owner = ribbon.canvas.Get<CanvasController>();
          if (unity::Alive(owner))
            ribbon.indicators.Tabs(owner->gameObject(), CurrentContext(header),
                                   ribbon.section == SectionID::Shop_MainFactions);
        }
        // Seed selection history once per binding, independent of trace capture.
        if (!ribbon.observed && !ribbon.layout_frames) {
          if (auto state = Observe()) {
            ribbon.observed = true;
            if (!state->live.empty())
              RecordChange(*state, *state, Change::First);
          }
        }
      }
      if (ribbon.canvas) {
        UpdateMenu(header);
        if (!ribbon.menu.Reflow())
          Close();
      }
      if (ribbon.first_capture && Retry::Clock::now() >= *ribbon.first_capture && !ribbon.pick
          && !ribbon.menu.Expanded()) {
        ribbon.first_capture.reset();
        std::string reason;
        auto        start = Retry::Clock::now();
        if (auto state = Observe({.review = true}, &reason))
          BeginCapture(*state, start);
        else if (++ribbon.capture_retries <= 3)
          ribbon.first_capture = Retry::Clock::now() + std::chrono::seconds(1);
        else {
          ribbon.menu.CheckFailed();
          spdlog::info("[BulkSelections] Delayed catalog unavailable, open Claim Guard to retry ({})", reason);
        }
      }
      auto pending = ribbon.capture ? ribbon.capture->result : nullptr;
      try {
        if (pending)
          ContinueCapture();
      } catch (...) {
        if (pending)
          pending->Finish(false);
        if (ribbon.capture)
          ribbon.capture->phase = CaptureJob::Phase::Submitted;
        spdlog::warn("[BulkSelections] Skipped unreadable catalog sample");
      }
    } catch (...) {
      spdlog::warn("[BulkSelections] Could not update Claim Guard");
      ribbon.indicators.Clear();
      ribbon.menu.Alert(0);
      ribbon.menu.CheckFailed();
      ribbon.capture.reset();
      Close();
    }
  }

  bool Install()
  {
    il2cpp::HookSet hooks("BulkSelections");
    IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(RefineSelectionHeader::Class::Method<void()>("UpdateSelectionWidgets")),
                    Refresh);
    IL2CPP_STAGE_AT(
        hooks, il2cpp::CheckedEntry(RefineSelectionHeader::Class::Method<void()>("OnAboutToReleaseContext")), Unbind);
    if (!hooks.Commit())
      return false;
    // Keep the store underneath the open review from stealing keyboard focus.
    search_focus::Fields().RegisterDrawer(BulkClaimMenuOpen, [](search_focus::Request&) {});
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
    il2cpp::HookSet events("ClaimSelectionEvents");
    IL2CPP_STAGE_AT(
        events, il2cpp::CheckedEntry(Manager::Class::Method<void(SectionID)>("LoadBulkSelectionFromPersistentPrefs")),
        Load);
    IL2CPP_STAGE_AT(events, il2cpp::CheckedEntry(Manager::Class::Method<void()>("TryResolvePendingBulkSelection")),
                    Resolve);
    IL2CPP_STAGE_AT(events, il2cpp::CheckedEntry(Manager::Class::Method<void(bool)>("SaveBulkSelectionCollection")),
                    SaveNative);
    const bool lifecycle = events.Commit();
    const bool claims    = receipts::Install();
    spdlog::info("[BulkSelections] Diagnostics history={} lifecycle={} receipts={}", observing_edits, lifecycle,
                 claims);
    return observing_edits;
  }
} // namespace
} // namespace bulk_copy

void BulkOfferBinding(BundleDataWidget* card, bool bound)
{
  auto& ui = bulk_copy::ribbon;
  if (!ui.indicators.Active())
    return;
  try {
    ui.indicators.Bind(card, bound, ui.canvas.Get<CanvasController>());
  } catch (...) {
    ui.indicators.Clear();
  }
}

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
        history ? "Forget remembered choices and confirmed removals? An older backup may then offer removed items "
                  "again. Current and backed-up selections can reappear in history."
                : "Delete the manual copy? Your remembered choices and game selections will stay.";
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
                           if (std::filesystem::remove(path, ec) && !ec) {
                             ribbon.Changed("file_cleared");
                             if (history) {
                               unavailable_history.erase(path);
                               postponed.erase(path);
                               fs::remove(LaterPath(scope), ec);
                             }
                             return "Cleared the local file. Your store selections are unchanged.";
                           }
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
{
  return bulk_copy::drawer_input.Owns(bulk_copy::ribbon.menu.Open(), [] { return unity::Time::frameCount(); });
}
void CloseBulkClaimMenu()
{ bulk_copy::Close(); }
const Feature kBulkSelectionHistory{"BulkSelectionHistory", &Config::Patches::miscpatches,
                                    bulk_copy::InstallDiagnostics, nullptr, InstallRequirement::kOptional};
const Feature kBulkSelections{"BulkSelections", &Config::Patches::miscpatches, bulk_copy::Install,
                              bulk_copy::Frame, InstallRequirement::kOptional, bulk_copy::Forget};
const Feature kStorePrompt{
    "StorePrompt",      nullptr, store_prompt::Install, store_prompt::Frame, InstallRequirement::kOptional,
    store_prompt::Reset};

#include "features/bulk_menu.h"
#include "features/features.h"
#include "features/store_prompt.h"
#include "file.h"
#include "frame.h"
#include "game/shop_choices.h"
#include "local_files.h"
#include "settings/native_boolean_callback.h"

#include <cmath>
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
    Menu                 menu;
    bool                 observed{};
    Action               pending{};
    std::optional<State> shown;
    il2cpp::GcHandle     header, control, object;
    int                  layout_frames{};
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

  std::optional<Choices> ReadList(Strings* list)
  {
    auto root = il2cpp::GcHandle::Strong(list);
    if (!root)
      return {};
    auto count = list->TryCall<"get_Count", int32_t>();
    if (!count || count.value < 0 || count.value > static_cast<int>(MaxChoices))
      return {};
    Choices result;
    for (int i = 0; i < count.value; i++) {
      const auto entry = list->TryCall<"get_Item", Il2CppString*(int32_t)>(i);
      if (!entry || !entry.value || !Add(result, il2cpp::ToUtf8(entry.value)))
        return {};
    }
    return result;
  }

  // Diagnostics can compare unresolved state. All writes require a settled, matching native save.
  std::optional<State> Observe(bool diagnostic = false, Ids* removed = nullptr, Manager* purging = nullptr)
  {
    auto       section  = Hub::CurrentSection();
    const bool refining = shop_choices::Refinery(section);
    if (!refining && section != SectionID::Shop_MainFactions)
      return {};
    auto* shop  = Manager::Existing();
    auto* prefs = Preferences::Existing();
    if (!shop || !prefs || (purging && shop != purging) || !Manager::Class::HasField<"_mainContext", Context*>()
        || !Manager::Class::HasField<"_hasLoadedPersistedRefineSelection", bool>()
        || !shop->Field<"_hasLoadedPersistedRefineSelection", bool>())
      return {};
    // Native category cleanup can run before the ribbon binds. Only that
    // read-only observer is allowed to use the main context without a header.
    auto* context = shop->Field<"_mainContext", Context*>();
    if (!context || (!purging && CurrentContext(Header()) != context) || (!diagnostic && !context->Ready()))
      return {};
    auto key       = shop->TryCall<"GetPersistentPrefsKey", Il2CppString*(SectionID)>(section);
    auto selection = context->TryCall<"get_BulkSelectionContainer", Container*>();
    if (!key || !key.value || !il2cpp::Equals(key.value, refining ? bulk_copy::Refinery : Factions) || !selection
        || !selection.value)
      return {};
    auto scope = CurrentScope(il2cpp::ToUtf8(key.value));
    if (!scope.Valid())
      return {};
    il2cpp::Object* filter = nullptr;
    if (refining) {
      auto categories = shop->TryCall<"get_RefineryShopCategories", il2cpp::Object*>();
      if (!categories || !categories.value)
        return {};
      filter = categories.value;
    }
    // Same serializer and section filter as ShopSceneManager.SaveBulkSelectionCollection.
    auto serialized = selection.value->TryCall<"GetBulkSelectionStringList", Strings*(il2cpp::Object*)>(filter);
    auto live       = serialized ? ReadList(serialized.value) : std::nullopt;
    if (!live)
      return {};
    auto persisted = prefs->TryCall<"GetStringList", Strings*(Il2CppString*, bool)>(key.value, false);
    if (!persisted)
      return {};
    auto previous = persisted.value ? ReadList(persisted.value) : std::optional<Choices>{Choices{}};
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
    bool settled = previous == live && context->Ready() && selection.value->Ready();
    if (!previous || (!diagnostic && !settled))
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
    Label label;
    label.name = Clean(item->LocalizedName());
    auto group = item->TryCall<"get_Category", Il2CppString*>();
    if (group && group.value)
      label.category = Clean(il2cpp::ToUtf8(group.value));
    std::ranges::replace(label.category, '_', ' ');
    if (label.category.empty())
      label.category = "Other";
    auto faction = item->TryCall<"get_FactionsID", int64_t>();
    if (faction && faction.value > 0)
      label.category += " #" + std::to_string(faction.value);
    return label;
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
    Catalog catalog;
    bool    failed = false;
    auto    visit  = [&](Bundle* item) {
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
      auto& offer       = catalog[key];
      offer.label       = Describe(item);
      offer.eligible    = eligible && eligible.value;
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
    complete        = complete && !failed && !catalog.empty();
    report.lists    = Inspect(history, catalog, state.live, backup, state.persisted, state.settled, complete);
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
    auto message = fmt::format("{} current selections. {}\n\nSave replaces this store's backup. Restore adds missing "
                               "IDs, skips confirmed removals and keeps current quantities. It never claims anything.",
                               state.live.size(), status);
    std::vector<ModDialogButton> buttons{{"cancel", "CANCEL"}};
    if (!state.live.empty())
      buttons.push_back({"save", "SAVE LOCAL COPY"});
    if (snap)
      buttons.push_back({"restore", "RESTORE LOCAL COPY"});
    if (!observing_edits)
      message += "\nEdit tracking unavailable. Review your older selections before restoring.";
    return store_prompt::Open(state.scope.key == Factions ? "Faction selections" : "Refinery selections", message,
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
    ribbon.pending = Action::None;
  }

  void Click(Il2CppObject* receiver, const MethodInfo*)
  {
    if (ModSessionSuspended() || store_prompt::Active() || ribbon.pending != Action::None)
      return;
    if (receiver == ribbon.control.Get() && unity::ActiveAndEnabled(ribbon.control.Get<unity::Button>()))
      ribbon.pending = ribbon.menu.Open() ? Action::Close : Action::Open;
    else
      ribbon.pending = ribbon.menu.Read(receiver);
  }
  mod_settings::NativeCallback<void> callback;

  void UpdateMenu()
  {
    auto  action = std::exchange(ribbon.pending, Action::None);
    auto* header = Header();
    auto* button = ribbon.control.Get<unity::Button>();
    if (action == Action::Close || !unity::ActiveAndEnabled(header) || !unity::ActiveAndEnabled(button)
        || store_prompt::Active() || ModSessionSuspended())
      return Close();
    if (ribbon.shown
        && (Hub::CurrentSection() != ribbon.shown->section || CurrentContext(header) != ribbon.shown->context))
      return Close();
    if (action == Action::None)
      return;
    if (ShortcutOverlayOpen())
      return Close();
    if (action == Action::Open || action == Action::Refresh) {
      ribbon.shown = Observe(true);
      if (ribbon.shown)
        ribbon.menu.Set(Review(*ribbon.shown));
      else
        ribbon.menu.Set({{}, "Waiting for the store and account. Reopen the store or refresh.", "Bulk Claim", false});
    } else if (action == Action::Backup) {
      auto state = Observe();
      if (!state || state != ribbon.shown)
        ribbon.menu.Error("Selections changed. Finish editing and refresh first.");
      else if (OpenCopy(*state))
        return Close();
      else
        ribbon.menu.Error("Cannot open confirmation. Check native settings hooks.");
    }
    auto* label  = header->StatusText();
    auto* target = unity::Alive(label) ? label->Target() : nullptr;
    auto* text   = target ? target->As<unity::TMP_Text>() : nullptr;
    if (!unity::Alive(text) || !ribbon.menu.Draw(button->transform(), text->font(), callback.method(), action))
      Close();
  }

  void Forget()
  { ribbon = {}; }

  void Release()
  {
    Close();
    if (auto* object = ribbon.object.Get<unity::GameObject>(); unity::Alive(object))
      unity::Destroy(object);
    ribbon = {};
  }

  void Layout(RefineSelectionHeader* header)
  {
    auto* label   = header->StatusText();
    auto* graphic = unity::Alive(label) ? label->Target() : nullptr;
    auto* text    = graphic ? graphic->As<unity::TMP_Text>() : nullptr;
    auto* parent  = header->transform()->As<unity::RectTransform>();
    if (!parent || !unity::Alive(text) || !text->font())
      return;
    const auto area = parent->rect();
    if (area.width <= 0 || area.height < 30)
      return;
    const auto bounds = text->TryCall<"get_textBounds", unity::Bounds()>();
    auto*      rect   = text->transform()->As<unity::RectTransform>();
    if (!bounds || !rect)
      return;
    const auto x =
        parent->InverseTransformPoint(rect->TransformPoint({bounds.value.center.x + bounds.value.extents.x, 0, 0})).x;
    const float left = std::max(area.x + 10, x + 14);
    if (!std::isfinite(left) || left + 112 > area.x + area.width * 0.72f)
      return;
    auto* object = ribbon.object.Get<unity::GameObject>();
    if (!unity::Alive(object)) {
      if (!callback.method() && !callback.Initialize(unity::Button::Class::Method<void()>("Press").Info(), Click))
        return;
      object        = AddDialogPart(parent, "CommunityMod_BulkBackup", {112, 36}, {});
      auto* image   = AddDialogImage(object, {0.08f, 0.32f, 0.49f, 0.96f});
      auto* button  = image ? object->AddComponent<unity::Button>() : nullptr;
      auto* caption = button ? AddDialogText(object->transform(), "Caption", text->font(), 19, {110, 34}, {},
                                             unity::TMP_Text::Alignment::Center)
                             : nullptr;
      auto action = il2cpp::GcHandle::Strong(button ? unity::UnityAction::New(button, il2cpp::Method(callback.method()))
                                                    : nullptr);
      auto* clicks = button ? button->onClick() : nullptr;
      if (!action || !caption || !clicks || !button->TryCall<"set_targetGraphic">(image)
          || !clicks->AddListener(action.Get<unity::UnityAction>())) {
        if (object)
          unity::Destroy(object);
        return;
      }
      image->SetRaycastTarget(true);
      caption->SetText("Claims    ");
      // Draw the chevron with strokes so it works across fonts and locales.
      for (float side : {-1.f, 1.f}) {
        auto* line   = AddDialogPart(object->transform(), "Chevron", {10, 2}, {37 + side * 4, 0});
        auto* stroke = line ? AddDialogImage(line, {.72f, .9f, 1, 1}) : nullptr;
        if (stroke) {
          stroke->SetRaycastTarget(false);
          line->transform()->SetLocalEulerAngles({0, 0, side * 32});
        }
      }
      ribbon.control = il2cpp::GcHandle::Weak(button);
      ribbon.object  = il2cpp::GcHandle::Weak(object);
    }
    object->GetComponent<unity::RectTransform>()->Place({0, .5f}, {0, .5f}, {0, .5f}, {112, 36}, {left - area.x, 0});
  }

  void Refresh(auto original, RefineSelectionHeader* header)
  {
    original(header);
    if (ModSessionSuspended())
      return;
    auto section = Hub::CurrentSection();
    if (!shop_choices::Refinery(section) && section != SectionID::Shop_MainFactions)
      return;
    if (header != Header()) {
      Release();
      ribbon.header = il2cpp::GcHandle::Weak(header);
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
    if (ribbon.menu.Open() || ribbon.pending != Action::None) {
      try {
        UpdateMenu();
      } catch (...) {
        Close();
      }
    }
    if (ribbon.layout_frames > 0) {
      --ribbon.layout_frames;
      if (auto* header = Header(); unity::ActiveAndEnabled(header)) {
        Layout(header);
        // Seed once per bound header. While pending, retry only on a later
        // native selection update. No catalog scan or idle frame work.
        if (!ribbon.observed && !ribbon.layout_frames) {
          try {
            if (auto state = Observe()) {
              ribbon.observed = true;
              if (!state->live.empty())
                RecordChange(*state, *state, Change::First);
            }
          } catch (...) {
          }
        }
      }
    }
  }
  bool Install()
  {
    il2cpp::HookSet hooks("BulkSelections");
    IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(RefineSelectionHeader::Class::Method<void()>("UpdateSelectionWidgets")),
                    Refresh);
    IL2CPP_STAGE_AT(
        hooks, il2cpp::CheckedEntry(RefineSelectionHeader::Class::Method<void()>("OnAboutToReleaseContext")), Unbind);
    return hooks.Commit();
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

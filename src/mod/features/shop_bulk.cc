#include "features/bulk_copy.h"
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

namespace bulk_copy
{
namespace
{
  using namespace shop_choices;
  namespace fs = std::filesystem;
  struct Ribbon {
    il2cpp::GcHandle header, control, object;
    int              layout_frames{};
  };
  auto&                  ribbon = *new Ribbon;
  RefineSelectionHeader* Header()
  { return ribbon.header.Get<RefineSelectionHeader>(); }

  std::string Checksum(std::string_view bytes)
  { return data_sync::DestinationFingerprint("bulk-copy-1", bytes); }
  fs::path Path(const Scope& scope)
  { return File::Path(File::Config()).parent_path() / "bulk-copies" / (scope.owner + "-" + scope.key + ".snapshot"); }

  std::optional<Snapshot> ReadSnapshot(const Scope& scope)
  {
    std::error_code ec;
    const auto      path   = Path(scope);
    auto            length = fs::file_size(path, ec);
    if (ec || !length || length > MaxBytes)
      return {};
    std::ifstream stream(path, std::ios::binary);
    std::string   bytes(length, '\0');
    if (!stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size())) || stream.peek() != EOF)
      return {};
    return Decode(scope, bytes, Checksum);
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

  struct State {
    Scope     scope;
    Choices   live;
    Context*  context{};
    Manager*  shop{};
    SectionID section{};
    bool      operator==(const State&) const = default;
  };

  // Only read a settled native selection. The main Store has its own key and must never participate.
  std::optional<State> Observe()
  {
    auto       section  = Hub::CurrentSection();
    const bool refining = shop_choices::Refinery(section);
    if (!refining && section != SectionID::Shop_MainFactions)
      return {};
    auto* context = CurrentContext(Header());
    auto* shop    = Manager::Existing();
    auto* prefs   = Preferences::Existing();
    if (!context || !shop || !prefs || !context->Ready() || !Manager::Class::HasField<"_mainContext", Context*>()
        || shop->Field<"_mainContext", Context*>() != context
        || !Manager::Class::HasField<"_hasLoadedPersistedRefineSelection", bool>()
        || !shop->Field<"_hasLoadedPersistedRefineSelection", bool>())
      return {};
    auto key       = shop->TryCall<"GetPersistentPrefsKey", Il2CppString*(SectionID)>(section);
    auto selection = context->TryCall<"get_BulkSelectionContainer", Container*>();
    if (!key || !key.value || !il2cpp::Equals(key.value, refining ? bulk_copy::Refinery : Factions) || !selection
        || !selection.value || !selection.value->Ready())
      return {};
    auto user = User();
    if (user.empty())
      return {};
    Scope scope{data_sync::DestinationFingerprint(File::Config(), user), Version(), il2cpp::ToUtf8(key.value)};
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
    if (!previous || previous != live)
      return {};
    return State{scope, std::move(*live), context, shop, section};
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

  std::string Restore(const State& state, const Snapshot& snap)
  {
    auto*                               context = state.context;
    std::map<int64_t, il2cpp::GcHandle> items;
    auto                                plan = Reconcile(snap, state.live, [&](int64_t id, uint32_t q) {
      auto root = il2cpp::GcHandle::Strong(state.shop->Compatible(id, q, state.scope.key));
      if (!root)
        return false;
      items.emplace(id, std::move(root));
      return true;
    });
    if (plan.missing.empty())
      return fmt::format("No missing selections available. Kept {}. Skipped {} unavailable choices.", plan.kept,
                         plan.skipped);
    if (Observe() != state || !Manager::Class::Method<void(bool)>("SaveBulkSelectionCollection")
        || !Context::Class::Method<void()>("ClearBundleSelectionChanges")
        || !Context::Class::Method<void(Bundle*, uint32_t)>("SetBundleQuantityForBulkSelection"))
      return "The store changed or is unavailable. Reopen the store and try again.";
    Choices expected = state.live;
    for (auto [id, q] : plan.missing) {
      auto* bundle = items.at(id).Get<Bundle>();
      if (!context->TryCall<"SetBundleQuantityForBulkSelection", void(Bundle*, uint32_t)>(bundle, q)) {
        context->TryCall<"ClearBundleSelectionChanges", void()>();
        return "Selection unavailable. Reopen the store to refresh your choices.";
      }
      expected.emplace(id, q);
    }
    auto saved = state.shop->TryCall<"SaveBulkSelectionCollection", void(bool)>(true);
    if (auto* header = Header(); CurrentContext(header) == context)
      header->TryCall<"RefreshDataAndAnimations", void()>();
    auto after = Observe();
    if (!saved || !after || after->scope != state.scope || after->live != expected)
      return "Could not verify every choice. Reopen the store and review your selections. Your local copy is "
             "unchanged.";
    return fmt::format("Restored {} missing selections. Kept {}. Skipped {} unavailable choices. Nothing was claimed.",
                       plan.missing.size(), plan.kept, plan.skipped);
  }

  void OpenCopy(Il2CppObject* receiver, const MethodInfo*)
  {
    if (receiver != ribbon.control.Get() || !unity::ActiveAndEnabled(ribbon.control.Get<unity::Button>())
        || ModSessionSuspended() || store_prompt::Active())
      return;
    try {
      auto                         state = Observe();
      std::vector<ModDialogButton> buttons{{"cancel", "CANCEL"}};
      auto                         snap = state ? ReadSnapshot(state->scope) : std::nullopt;
      std::string message = "Finish editing selections and wait for the store to load. If it stays unavailable, check "
                            "this client version.";
      std::string title = "Bulk Claim selections";
      if (state) {
        title = state->scope.key == Factions ? "Faction selections" : "Refinery selections";
        std::error_code ec;
        auto            status = snap ? Receipt(*snap)
                                 : fs::exists(Path(state->scope), ec)
                                     ? "Local copy incompatible or unreadable. Restore unavailable."
                                     : "No local copy for this account.";
        message =
            fmt::format("{} current selections. {}\n\nSave replaces the local copy for this account. Restore adds "
                        "missing, available choices and keeps your current quantities. It never claims anything.",
                        state->live.size(), status);
        if (!state->live.empty())
          buttons.push_back({"save", "SAVE LOCAL COPY"});
        if (snap)
          buttons.push_back({"restore", "RESTORE LOCAL COPY"});
      }
      store_prompt::Open(title, message, std::move(buttons), [state, snap](std::string_view action) -> std::string {
        try {
          auto now = Observe();
          if (!state || !now || *now != *state || ReadSnapshot(state->scope) != snap)
            return "Selections changed. Reopen the menu and review them again.";
          if (action == "save")
            return Save(*now);
          if (action == "restore" && snap)
            return Restore(*now, *snap);
        } catch (...) {
        }
        return "Local selections unavailable.";
      });
    } catch (...) {
    }
  }

  void Forget()
  { ribbon = {}; }

  void Release()
  {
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
      static mod_settings::NativeCallback<void> callback;
      if (!callback.method() && !callback.Initialize(unity::Button::Class::Method<void()>("Press").Info(), OpenCopy))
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
      caption->SetText("Backup");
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
    if (ribbon.layout_frames > 0) {
      --ribbon.layout_frames;
      if (auto* header = Header(); unity::ActiveAndEnabled(header))
        Layout(header);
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
} // namespace
} // namespace bulk_copy

RefineSelectionHeader* CurrentBulkSelectionHeader()
{ return bulk_copy::Header(); }
const Feature kBulkSelections{"BulkSelections", &Config::Patches::miscpatches, bulk_copy::Install,
                              bulk_copy::Frame, InstallRequirement::kOptional, bulk_copy::Forget};
const Feature kStorePrompt{"StorePrompt",      nullptr, nullptr, store_prompt::Frame, InstallRequirement::kOptional,
                           store_prompt::Reset};

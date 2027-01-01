#pragma once
#include "game/app.h"
#include "game/inventory.h"
#include "game/search_focus.h"
#include "game/server.h"
#include <map>
#include <optional>
#include <unity/application.h>

namespace shop_choices
{
// Saving a bulk preference never buys a bundle. A passive notice above the
// store is harmless, but another input owner or an uncertain read must block.
inline const char* SelectionBlocker(CanvasController* owner, int& layer)
{
  layer = 0;
  if (!unity::Alive(owner) || !search_focus::Ready(owner))
    return "store_not_ready";
  const auto top = ScreenManager::TryGetTopCanvas(0, true);
  if (!top || top.value != owner)
    return top ? "different_screen" : "screen_unknown";
  const auto modal = GameMessageBox::TryCall<"get_IsMessageBoxVisible", bool()>();
  if (!modal || modal.value)
    return modal ? "message_box" : "message_box_unknown";
  const auto overlay = search_focus::BlockingOverlay(&layer);
  if (!overlay || overlay.value)
    return overlay ? "exclusive_overlay" : "overlay_unknown";
  return nullptr;
}

// ShopCategory wraps one int. ShopCategoryMask is eight bytes and is a
// different overload of GetBundlesFromCache.
struct Category {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.Prime.Shop", "ShopCategory">;
  int32_t value;
};
using Strings = il2cpp::List<Il2CppString*>;
struct Container : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "BulkSelectionContainer">;
  // During a faction change the old cards outlive the selected tab. Only
  // visit an existing selection and match the exact bundle within it.
  uint32_t FactionQuantity(Bundle* bundle)
  {
    auto faction = bundle->TryCall<"get_FactionsID", int64_t()>();
    auto id      = bundle->BundleId();
    if (!faction || faction.value <= 0 || id <= 0)
      return 0;
    auto has = TryCall<"HasSelectionForKey", bool(int64_t)>(faction.value);
    if (!has || !has.value)
      return 0;
    auto choices = TryCall<"GetOrAddBulkSelectionBundlesForKey", il2cpp::Object*(int64_t)>(faction.value);
    if (!choices || !choices.value)
      return 0;
    uint32_t quantity{};
    auto     found = choices.value->TryCall<"TryGetValue", bool(int64_t, uint32_t&)>(id, quantity);
    return found && found.value ? quantity : 0;
  }

  // The context quantity accessor follows the *visible* faction and reads
  // committed values outside edit mode. Check the offer's own bucket instead.
  bool StagedQuantity(Bundle* bundle, bool faction, int64_t id, uint32_t quantity,
                      std::map<int64_t, int32_t>* additions = nullptr, uint32_t previous = 0)
  {
    int64_t key{};
    if (faction) {
      auto owner = bundle->TryCall<"get_FactionsID", int64_t()>();
      if (!owner || owner.value <= 0)
        return false;
      key = owner.value;
    } else {
      auto name = bundle->TryCall<"get_Category", Il2CppString*()>();
      if (!name || !name.value)
        return false;
      auto index = Category::Class::TryCall<"KeyToEnum", int32_t(Il2CppString*)>(name.value);
      if (!index || index.value <= 0)
        return false;
      key = index.value;
    }
    auto selected = TryCall<"GetOrAddBulkSelectionBundlesForKey", il2cpp::Object*(int64_t)>(key);
    auto staged   = TryCall<"GetOrAddVolatileBulkSelectionBundlesForKey", il2cpp::Object*(int64_t)>(key);
    if (!selected || !selected.value || !staged || !staged.value || staged.value == selected.value)
      return false;
    auto     before = selected.value->TryCall<"get_Count", int32_t()>();
    auto     after  = staged.value->TryCall<"get_Count", int32_t()>();
    uint32_t value{}, original{};
    auto     prior = selected.value->TryCall<"TryGetValue", bool(int64_t, uint32_t&)>(id, original);
    auto     added = staged.value->TryCall<"TryGetValue", bool(int64_t, uint32_t&)>(id, value);
    // Several choices on different pages can belong to the same native bucket.
    const auto count = additions ? ((*additions)[key] += previous ? 0 : 1) : 1;
    return before && after && before.value >= 0 && after.value > 0 && after.value - count == before.value && prior
           && prior.value == (previous != 0) && (!previous || original == previous) && added && added.value
           && value == quantity;
  }

  const char* WaitReason(int32_t* unresolved = nullptr, il2cpp::Object** dictionary = nullptr)
  {
    const auto dirty = TryCall<"HasChanges", bool>();
    if (!dirty)
      return "Cannot read pending edits.";
    if (dirty.value)
      return "Finish editing bulk selections.";
    return PendingReason(unresolved, dictionary);
  }

  // A mod-staged edit is expected to be dirty. Its pending dictionary
  // must still match the original snapshot before any native save.
  const char* PendingReason(int32_t* unresolved, il2cpp::Object** dictionary)
  {
    auto pending = TryCall<"get_PendingBundleQuantityDictionary", il2cpp::Object*>();
    if (!pending)
      return "Cannot read pending bundles.";
    if (dictionary)
      *dictionary = pending.value;
    if (!pending.value) {
      if (unresolved)
        *unresolved = 0;
      return nullptr;
    }
    auto count = pending.value->TryCall<"get_Count", int32_t>();
    if (!count || count.value < 0)
      return "Cannot count pending bundles.";
    if (unresolved)
      *unresolved = count.value;
    return count.value ? "Some saved bundles are still pending." : nullptr;
  }
  bool Ready()
  { return !WaitReason(); }
};
struct Context : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "ShopSectionContext">;
  const char* WaitReason()
  {
    auto editing = TryCall<"get_IsInBulkSelectionMode", bool>();
    if (!editing)
      return "Cannot read bulk editing mode.";
    if (editing.value)
      return "Finish bulk selection mode.";
    auto loading = TryCall<"get_IsFetchingBundlesInProgress", bool>();
    if (!loading)
      return "Cannot read offer loading status.";
    return loading.value ? "Store offers are loading." : nullptr;
  }
  bool Ready()
  { return !WaitReason(); }
};

struct CategorySidebar : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "ShopCategoryViewController">;
};
struct FactionSidebar : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Factions", "FactionsStoreViewController">;
};
struct CategoryRow : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "SelectableDisplayElement">;
};
struct BoxedGroup : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "BundleGroupConfig">;
};
// ShopCategoryViewController binds each display element from the filtered
// IList. Its indexer boxes BundleGroupConfig even for a List<BundleGroupConfig>.
// Calling the typed get_Item as an object would use the wrong return ABI.
struct SidebarData : il2cpp::Object {
  using Class = il2cpp::Class<"mscorlib", "System.Collections", "IList">;
  il2cpp::CallResult<Category> Group(int32_t index)
  {
    auto  entry = TryCall<"get_Item", il2cpp::Object*(int32_t)>(index);
    auto* group = entry && entry.value ? entry.value->As<BoxedGroup>() : nullptr;
    return group ? group->TryCall<"get_Category", Category()>() : il2cpp::CallResult<Category>{};
  }
};
inline SidebarData* RefineryTabs(Context* context, SelectableList* list, int count, int index)
{
  if (index < 0 || index >= count)
    return nullptr;
  auto* data  = list->Get<"Data", il2cpp::Object*>();
  auto* items = data ? data->As<SidebarData>() : nullptr;
  if (!items || data->Get<"Count", int32_t>() != count)
    return nullptr;
  auto current  = context->TryCall<"get_ShopCategory", Category()>();
  auto selected = items->Group(index);
  return current && selected && selected.value.value == current.value.value ? items : nullptr;
}
struct FactionRowData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "FactionsData">;
};

inline std::string CategoryName(Category category)
{
  auto name = Category::Class::TryCall<"EnumToKey", Il2CppString*(int32_t)>(category.value);
  return name && name.value ? il2cpp::ToUtf8(name.value) : std::string{};
}

inline FactionSidebar* FactionPanel(unity::GameObject* root, Context* context)
{
  auto* panel = ScreenManager::RegisteredController<FactionSidebar, Context>(context);
  return panel || !unity::Alive(root) ? panel : root->GetComponentInChildren<FactionSidebar>();
}

// Only use the list for this visible shop. Rows can be hidden or reordered.
inline SelectableList* SidebarList(unity::GameObject* root, Context* context, bool factions)
{
  if (!factions) {
    // The selection header and the left rail can belong to different canvases.
    auto* panel = ScreenManager::RegisteredController<CategorySidebar, Context>(context);
    if (!panel)
      panel = root->GetComponentInChildren<CategorySidebar>();
    return unity::Alive(panel) ? panel->Field<"_categoryList", SelectableList*>() : nullptr;
  }
  auto* panel = FactionPanel(root, context);
  auto* owner = unity::Alive(panel) ? panel->Field<"_factionsTabController", TabBarViewController*>() : nullptr;
  return unity::Alive(owner) ? owner->tabBar() : nullptr;
}

using FactionRows = il2cpp::List<FactionRowData*>;
inline FactionRows* FactionTabs(Context* context, SelectableList* list, int count)
{
  // A tab can carry a button context instead of FactionsData. Only use the
  // parallel store list if both its size and the selected identity agree.
  auto* ext      = context->Get<"Extensions", il2cpp::Object*>();
  auto* rows     = ext ? ext->Field<"Factions", FactionRows*>() : nullptr;
  auto  index    = list->TryCall<"get_SelectedIndex", int32_t()>();
  auto  selected = context->TryCall<"get_SelectedFactionData", FactionRowData*()>();
  if (!rows || rows->Get<"Count", int32_t>() != count || !index || index.value < 0 || index.value >= count || !selected
      || !selected.value || il2cpp::At(rows, index.value) != selected.value)
    return nullptr;
  return rows;
}
struct QuantityWidget : Widget<Bundle> {
  using Class =
      il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop.RefineSelection", "BundleQuantitySelectionWidget">;

  shop_choices::Context* shopSectionContext()
  { return Field<"_shopSectionContext", shop_choices::Context*>(); }

  TextLocalizer* QuantityLabel(bool editing)
  {
    return editing ? Field<"_quantityTextLocalizer", TextLocalizer*>()
                   : Field<"_infoQuantityTextLocalizer", TextLocalizer*>();
  }
};
struct Manager : MonoSingleton<Manager> {
  using Class = ::ShopSceneManager;
  il2cpp::CallResult<bool> CheckStore(Bundle* item, std::string_view key)
  {
    auto partition = TryCall<"GetExpectedSelectionPrefsKey", Il2CppString*(Bundle*)>(item);
    if (!partition || !partition.value)
      return {};
    return {true, il2cpp::Equals(partition.value, key)};
  }
  il2cpp::CallResult<bool> CheckQuantity(Bundle* item, uint32_t quantity)
  {
    auto first = TryCall<"GetBundleNextQuantity", uint32_t(Bundle*, uint32_t)>(item, 0u);
    auto index = TryCall<"IndexOfQuantity", int32_t(Bundle*, uint32_t)>(item, quantity);
    if (!first || !index)
      return {};
    return {true, quantity == first.value || index.value >= 0};
  }
  // A successful null is the only proof of absence. A failed lookup, a
  // different identity or an unreadable partition cannot authorize a swap.
  il2cpp::CallResult<Bundle*> Lookup(int64_t id, std::string_view key)
  {
    Bundle* item  = nullptr;
    auto    found = TryCall<"TryGetBundle", bool(int64_t, Bundle*&)>(id, item);
    if (!found || found.value != (item != nullptr))
      return {};
    if (!item)
      return {true, nullptr};
    auto match = item->TryCall<"get_BundleId", int64_t>();
    if (!match || match.value != id || !CheckStore(item, key).value)
      return {};
    return {true, item};
  }
  Bundle* Find(int64_t id, std::string_view key)
  { return Lookup(id, key).value; }
  Bundle* Compatible(int64_t id, uint32_t quantity, std::string_view key)
  {
    auto* item = Find(id, key);
    if (!item)
      return nullptr;
    auto loading = item->TryCall<"get_IsLoading", bool>();
    if (!loading || loading.value)
      return nullptr;
    const auto allowed = item->TryCall<"get_IsEligibleForBulkSelection", bool>();
    return allowed && allowed.value && CheckQuantity(item, quantity).value ? item : nullptr;
  }

  // Read the native cache, independent of the currently selected tab, search
  // filter, scroll position and recycled cards. Never request a network fetch.
  struct CacheCursor {
    il2cpp::GcHandle keys, list;
    int32_t          category{}, categories{}, index{}, count{};
    bool             valid{true};
  };

  // Each call advances at most one binding, category or offer. Keep only
  // the current native list rooted. A changed list cannot certify absence.
  bool VisitNext(Context* context, bool refinery, CacheCursor& cursor, auto visit)
  {
    using Object = il2cpp::Object;
    if (cursor.list) {
      auto* list = cursor.list.Get<Object>();
      if (cursor.index < cursor.count) {
        auto item = list->TryCall<"get_Item", Bundle*(int32_t)>(cursor.index++);
        if (!item || !item.value)
          cursor.valid = false;
        else
          visit(item.value);
        return true;
      }
      auto n = list->TryCall<"get_Count", int32_t()>();
      if (!n || n.value != cursor.count)
        cursor.valid = false;
      cursor.list = {};
    }
    if (!cursor.categories) {
      cursor.categories = 1;
      if (refinery) {
        auto keys   = TryCall<"get_RefineryShopCategories", Object*()>();
        cursor.keys = il2cpp::GcHandle::Strong(keys ? keys.value : nullptr);
        if (!cursor.keys)
          return cursor.valid = false;
        auto n = keys.value->TryCall<"get_Count", int32_t()>();
        if (!n || n.value <= 0 || n.value > 1024)
          return cursor.valid = false;
        cursor.categories = n.value;
      }
    }
    if (cursor.category >= cursor.categories)
      return false;
    const auto i   = cursor.category++;
    auto       key = refinery ? cursor.keys.Get<Object>()->TryCall<"get_Item", Category(int32_t)>(i)
                              : context->TryCall<"get_ShopCategory", Category()>();
    if (key) {
      auto list   = TryCall<"GetBundlesFromCache", Object*(Category)>(key.value);
      cursor.list = il2cpp::GcHandle::Strong(list ? list.value : nullptr);
      if (cursor.list) {
        auto n = list.value->TryCall<"get_Count", int32_t()>();
        if (n && n.value >= 0 && n.value <= 65536) {
          cursor.index = 0;
          cursor.count = n.value;
          return true;
        }
        cursor.list = {};
      }
    }
    cursor.valid = false;
    return true;
  }
};
// The header and BulkClaimSelectionByCategory both ask for the first batch.
// This is a preview. Never invoke the button, purchase, or selection setters.
struct BulkTab {
  il2cpp::Object* offers;
  il2cpp::Object* quantities;
  Category        category;
  int32_t         count, selected;

  static std::optional<BulkTab> Read(Manager* shop, Context* context)
  {
    if (!shop || !context || shop->Field<"_mainContext", Context*>() != context || !context->Ready())
      return {};
    auto key = context->TryCall<"get_ShopCategory", Category()>();
    if (!key)
      return {};
    // Read the same category (and selected faction) the header just bound.
    auto* choices = context->Call<"GetOrAddBulkSelectionBundlesInCategory", il2cpp::Object*>(key.value);
    auto* list    = shop->Call<"GetBundlesFromCache", il2cpp::Object*>(key.value);
    if (!choices || !list)
      return {};
    auto n        = list->TryCall<"get_Count", int32_t()>();
    auto selected = choices->TryCall<"get_Count", int32_t()>();
    if (!n || !selected || selected.value < 2 || n.value < selected.value)
      return {};
    return BulkTab{list, choices, key.value, n.value, selected.value};
  }

  Bundle* At(int32_t i) const
  { return offers->Call<"get_Item", Bundle*>(i); }

  std::optional<uint32_t> Quantity(int64_t id) const
  {
    uint32_t q{};
    auto     found = quantities->TryCall<"TryGetValue", bool(int64_t, uint32_t&)>(id, q);
    if (!found)
      return {};
    return found.value ? q : 0u;
  }

  il2cpp::Object* FirstBatch(Manager* shop) const
  { return shop->Call<"GetFirstBatchForCategory", il2cpp::Object*>(category); }
};

inline std::string MaterialName(ResourceSpec* spec)
{
  if (!spec)
    return {};
  auto* refs     = spec->Call<"get_IdRefs", IdRefs*>();
  auto* settings = InventoryItemLocaleSettings::SharedSettings();
  auto* name     = settings ? settings->Call<"get_ResourceNameLocale", LocaleTextContext*>() : nullptr;
  if (refs && name && refs->locaId() > 0) {
    auto       id  = std::to_string(refs->locaId());
    auto       key = name->Identifier();
    const auto pos = key.find("{0}");
    if (pos != std::string::npos) {
      auto label =
          LocaleUtilities::Localize(key, name->Category(), reinterpret_cast<Il2CppObject*>(il2cpp::NewString(id)));
      if (!label.empty() && label != key && label != key.replace(pos, 3, id))
        return label;
    }
  }
  return il2cpp::ToUtf8(spec->Call<"get_Name", Il2CppString*>());
}

struct Preferences : MonoSingleton<Preferences> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PersistentPrefs", "PersistentPrefsManager">;
};

inline std::string User()
{
  auto m = UserProfileManager::TryInstance();
  if (!m || !m.value)
    return {};
  auto p = m.value->TryLocalUserProfile();
  if (!p || !p.value)
    return {};
  auto id = p.value->TryUserId();
  return id && id.value ? il2cpp::ToUtf8(id.value) : std::string{};
}
inline std::string Version()
{
  auto v = unity::Application::Class::TryCall<"get_version", Il2CppString*()>();
  return v && v.value ? il2cpp::ToUtf8(v.value) : std::string{};
}
inline bool Refinery(SectionID section)
{ return section == SectionID::Shop_Refining_List || section == SectionID::Shop_Refining_Bucket_List; }
inline Context* CurrentContext(RefineSelectionHeader* header)
{
  if (!unity::ActiveAndEnabled(header))
    return nullptr;
  auto context = header->TryCall<"get_Context", Context*>();
  return context ? context.value : nullptr;
}
} // namespace shop_choices

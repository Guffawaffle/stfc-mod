#pragma once
#include "game/app.h"
#include "game/inventory.h"
#include "game/server.h"
#include <unity/application.h>

namespace shop_choices
{
// ShopCategory wraps one int. ShopCategoryMask is eight bytes and is a
// different overload of GetBundlesFromCache.
struct Category {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.Prime.Shop", "ShopCategory">;
  int32_t value;
};
using Strings = il2cpp::List<Il2CppString*>;
struct Container : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "BulkSelectionContainer">;
  const char* WaitReason()
  {
    const auto dirty = TryCall<"HasChanges", bool>();
    if (!dirty)
      return "Cannot read pending edits.";
    if (dirty.value)
      return "Finish editing bulk selections.";
    auto pending = TryCall<"get_PendingBundleQuantityDictionary", il2cpp::Object*>();
    if (!pending)
      return "Cannot read pending bundles.";
    if (!pending.value)
      return nullptr;
    auto count = pending.value->TryCall<"get_Count", int32_t>();
    if (!count)
      return "Cannot count pending bundles.";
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
  bool InStore(Bundle* item, std::string_view key)
  {
    auto partition = TryCall<"GetExpectedSelectionPrefsKey", Il2CppString*(Bundle*)>(item);
    return partition && partition.value && il2cpp::Equals(partition.value, key);
  }
  bool Supports(Bundle* item, uint32_t quantity)
  {
    auto first = TryCall<"GetBundleNextQuantity", uint32_t(Bundle*, uint32_t)>(item, 0u);
    auto index = TryCall<"IndexOfQuantity", int32_t(Bundle*, uint32_t)>(item, quantity);
    return first && index && (quantity == first.value || index.value >= 0);
  }
  Bundle* Find(int64_t id, std::string_view key)
  {
    Bundle* item  = nullptr;
    auto    found = TryCall<"TryGetBundle", bool(int64_t, Bundle*&)>(id, item);
    if (!found || !found.value || !item)
      return nullptr;
    auto match = item->TryCall<"get_BundleId", int64_t>();
    return match && match.value == id && InStore(item, key) ? item : nullptr;
  }
  Bundle* Compatible(int64_t id, uint32_t quantity, std::string_view key)
  {
    auto* item = Find(id, key);
    if (!item)
      return nullptr;
    auto loading = item->TryCall<"get_IsLoading", bool>();
    if (!loading || loading.value)
      return nullptr;
    const auto allowed = item->TryCall<"get_IsEligibleForBulkSelection", bool>();
    return allowed && allowed.value && Supports(item, quantity) ? item : nullptr;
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

#pragma once
#include "game/app.h"
#include "game/inventory.h"
#include "game/server.h"
#include <unity/application.h>

namespace shop_choices
{
using Strings = il2cpp::List<Il2CppString*>;
struct Container : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "BulkSelectionContainer">;
  bool Ready()
  {
    const auto dirty   = TryCall<"HasChanges", bool>();
    auto       pending = TryCall<"get_PendingBundleQuantityDictionary", il2cpp::Object*>();
    if (!dirty || dirty.value || !pending)
      return false;
    if (!pending.value)
      return true;
    auto count = pending.value->TryCall<"get_Count", int32_t>();
    return count && !count.value;
  }
};
struct Context : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "ShopSectionContext">;
  bool Ready()
  {
    auto editing = TryCall<"get_IsInBulkSelectionMode", bool>();
    auto loading = TryCall<"get_IsFetchingBundlesInProgress", bool>();
    return editing && !editing.value && loading && !loading.value;
  }
};
struct Manager : MonoSingleton<Manager> {
  using Class = ::ShopSceneManager;
  Bundle* Compatible(int64_t id, uint32_t quantity, std::string_view key)
  {
    Bundle* item  = nullptr;
    auto    found = TryCall<"TryGetBundle", bool(int64_t, Bundle*&)>(id, item);
    if (!found || !found.value || !item)
      return nullptr;
    const auto match     = item->TryCall<"get_BundleId", int64_t>();
    const auto allowed   = item->TryCall<"get_IsEligibleForBulkSelection", bool>();
    auto       partition = TryCall<"GetExpectedSelectionPrefsKey", Il2CppString*(Bundle*)>(item);
    if (!match || match.value != id || !allowed || !allowed.value || !partition || !partition.value
        || il2cpp::ToUtf8(partition.value) != key)
      return nullptr;
    // Ask the native quantity stepper. A single purchase can have no roll index.
    auto first = TryCall<"GetBundleNextQuantity", uint32_t(Bundle*, uint32_t)>(item, 0u);
    auto index = TryCall<"IndexOfQuantity", int32_t(Bundle*, uint32_t)>(item, quantity);
    return first && index && (quantity == first.value || index.value >= 0) ? item : nullptr;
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

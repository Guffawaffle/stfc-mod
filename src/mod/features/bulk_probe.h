#pragma once
#include "features/bulk_history.h"
#include "game/reward_upgrade_progress.h"
#include "game/shop_choices.h"
#include <nlohmann/json.hpp>

// Local, read-only offer evidence. Never serialize a Bundle or player object.
// A failed getter is null, a successful empty collection is [].
namespace bulk_copy::probe
{
using Json   = nlohmann::json;
using Object = il2cpp::Object;

template <il2cpp::Name N, typename T> Json Value(Object* item)
{
  auto result = item->TryCall<N, T()>();
  if (!result)
    return nullptr;
  if constexpr (std::is_same_v<T, Il2CppString*>)
    return result.value ? Json(Clean(il2cpp::ToUtf8(result.value))) : Json(nullptr);
  else
    return result.value;
}

template <il2cpp::Name N> Json Child(Object* item, auto read)
{
  auto value = item->TryCall<N, Object*()>();
  if (!value)
    return nullptr;
  if (!value.value)
    return Json::array();
  auto root = il2cpp::GcHandle::Strong(value.value);
  return root ? read(value.value) : Json(nullptr);
}

template <il2cpp::Name N> Json List(Object* parent, auto read)
{
  return Child<N>(parent, [&](Object* list) -> Json {
    auto count = list->TryCall<"get_Count", int32_t()>();
    // A bulk request can contain the store's entire selection.
    if (!count || count.value < 0 || count.value > 512)
      return nullptr;
    auto result = Json::array();
    for (int32_t i = 0; i < count.value; ++i) {
      auto child = list->TryCall<"get_Item", Object*(int32_t)>(i);
      if (!child || !child.value)
        result.push_back(nullptr);
      else
        result.push_back(read(child.value));
    }
    return result;
  });
}

inline std::optional<std::vector<int64_t>> StoreGroups(Bundle* item)
{
  auto ids  = item->TryCall<"get_StoreGroupIds", Object*()>();
  auto root = il2cpp::GcHandle::Strong(ids ? ids.value : nullptr);
  if (!root)
    return std::nullopt;
  auto count = ids.value->TryCall<"get_Count", int32_t()>();
  if (!count || count.value < 0 || count.value > 128)
    return std::nullopt;
  std::vector<int64_t> groups;
  for (int32_t i = 0; i < count.value; ++i) {
    auto id = ids.value->TryCall<"get_Item", int64_t(int32_t)>(i);
    if (!id)
      return std::nullopt;
    if (std::ranges::find(groups, id.value) == groups.end())
      groups.push_back(id.value);
  }
  return groups;
}

inline Json Resource(Object* resource)
{
  return {{"type", Value<"get_Type", Il2CppString*>(resource)},
          {"id", Value<"get_Id", Il2CppString*>(resource)},
          {"amount", Value<"get_Amount", uint32_t>(resource)},
          {"amount64", Value<"get_AmountUlong", uint64_t>(resource)}};
}

inline Json Items(Object* list)
{
  return List<"get_Items">(list, [](Object* reward) -> Json {
    return {{"type", Value<"get_Type", Il2CppString*>(reward)},
            {"id", Value<"get_Id", Il2CppString*>(reward)},
            {"quantity", Value<"get_Quantity", int64_t>(reward)},
            {"level", Value<"get_Level", uint32_t>(reward)},
            {"index", Value<"get_RewardIdx", uint32_t>(reward)}};
  });
}

inline Json Content(Object* content)
{
  return {{"static", Child<"get_Static">(content, Items)},
          {"multiplied", Child<"get_Multiplied">(content, Items)},
          {"dynamic", List<"get_Dynamic">(content, Items)},
          {"showcase", Child<"get_Showcase">(content, Items)},
          {"gifts", Child<"get_Gifts">(content, Items)},
          {"inviter", Child<"get_Inviter">(content, Items)},
          {"choices", List<"get_Customized">(content, [](Object* choice) -> Json {
             return {{"set", Value<"get_SetIdx", uint32_t>(choice)}, {"items", Child<"get_Contents">(choice, Items)}};
           })}};
}

inline Json Details(Bundle* item)
{
  return {{"prices", List<"get_Cost">(item,
                                      [](Object* price) -> Json {
                                        return {{"quantity", Value<"get_Quantity", uint32_t>(price)},
                                                {"cost", List<"get_Cost_">(price, Resource)}};
                                      })},
          {"requires", List<"get_Requirements">(item, Resource)},
          {"conditions",
           List<"get_ShopRequirements">(item,
                                        [](Object* requirement) -> Json {
                                          return {{"type", Value<"get_RequirementType", Il2CppString*>(requirement)},
                                                  {"met", Value<"get_IsMet", bool>(requirement)}};
                                        })},
          {"rewards", Child<"get_Content">(item, Content)}};
}

// Read primitive-key dictionaries using their own key collection. A null
// result is unavailable, distinct from a successfully observed empty set.
template <typename T> Json Quantities(Object* dictionary)
{
  if (!dictionary)
    return nullptr;
  auto keys = dictionary->TryCall<"get_Keys", Object*()>();
  auto root = il2cpp::GcHandle::Strong(keys ? keys.value : nullptr);
  if (!root)
    return nullptr;
  auto count = keys.value->TryCall<"get_Count", int32_t()>();
  if (!count || count.value < 0 || count.value > 16384)
    return nullptr;
  Json result = Json::object();
  if (!count.value)
    return result;
  auto* type = il2cpp::PrimitiveClass<int64_t>();
  auto* ids  = type ? il2cpp::Array<int64_t>::New(type, count.value) : nullptr;
  auto  keep = il2cpp::GcHandle::Strong(ids);
  if (!keep || !keys.value->TryCall<"CopyTo", void(il2cpp::Array<int64_t>*, int32_t)>(ids, 0))
    return nullptr;
  for (auto id : *ids) {
    T    amount{};
    auto ok = dictionary->TryCall<"TryGetValue", bool(int64_t, T&)>(id, amount);
    if (!ok || !ok.value)
      return nullptr;
    result[std::to_string(id)] = amount;
  }
  return result;
}

struct Research : Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Services", "ResearchService">;
};
struct FactionsManager : MonoSingleton<FactionsManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Factions", "FactionsManager">;
};

inline Json Progress()
{
  Json out     = {{"ops", nullptr}, {"ships", nullptr}, {"factions", nullptr}, {"research", nullptr}};
  auto profile = UserProfileManager::TryInstance();
  if (profile && profile.value) {
    auto user = profile.value->TryLocalUserProfile();
    if (user && user.value)
      out["ops"] = Value<"get_Level", int32_t>(user.value);
  }
  auto* fleets = FleetsManager::Existing();
  if (fleets && fleets->HasFleetService()) {
    auto ships = fleets->TryCall<"GetAllPlayerShips", Object*()>();
    auto keep  = il2cpp::GcHandle::Strong(ships ? ships.value : nullptr);
    if (keep) {
      auto count = ships.value->TryCall<"get_Count", int32_t()>();
      if (count && count.value >= 0 && count.value <= 4096) {
        std::map<int64_t, std::vector<int32_t>> tiers;
        bool                                    ok = true;
        for (int32_t i = 0; i < count.value; ++i) {
          auto ship = ships.value->TryCall<"get_Item", Object*(int32_t)>(i);
          if (!ship || !ship.value) {
            ok = false;
            break;
          }
          auto hull = ship.value->TryCall<"get_HullId", int64_t()>();
          auto tier = ship.value->TryCall<"get_Tier", int32_t()>();
          if (!hull || !tier) {
            ok = false;
            break;
          }
          tiers[hull.value].push_back(tier.value);
        }
        if (ok) {
          out["ships"] = Json::object();
          for (auto& [id, values] : tiers) {
            std::ranges::sort(values);
            out["ships"][std::to_string(id)] = values;
          }
        }
      }
    }
  }
  if (auto* manager = FactionsManager::Existing()) {
    out["factions"] = List<"get_PrimaryFactionsData">(manager, [](Object* faction) -> Json {
      return {{"id", Value<"get_ID", int64_t>(faction)},
              {"tier", Value<"get_CurrentTierIndex", int32_t>(faction)},
              {"points", Child<"get_Points">(
                             faction, [](Object* points) -> Json { return Value<"get_Amount", int64_t>(points); })}};
    });
  }
  alliance_store_game::Roots roots;
  auto*                      research = reward_upgrade_progress::ExistingService<Research>(roots);
  if (research && Research::Class::HasField<"_dataContainer", Object*>()) {
    auto* data = roots.Keep(research->Field<"_dataContainer", Object*>());
    if (data) {
      auto levels = data->TryCall<"get_ResearchProjectStates", Object*()>();
      if (levels && levels.value)
        out["research"] = Quantities<int32_t>(levels.value);
    }
  }
  return out;
}

} // namespace bulk_copy::probe

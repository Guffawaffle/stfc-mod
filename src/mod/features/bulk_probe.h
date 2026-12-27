#pragma once
#include "features/bulk_history.h"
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
    if (!count || count.value < 0 || count.value > 128)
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
          {"rewards", Child<"get_Content">(item, [](Object* content) -> Json {
             return {{"static", Child<"get_Static">(content, Items)},
                     {"multiplied", Child<"get_Multiplied">(content, Items)},
                     {"dynamic", List<"get_Dynamic">(content, Items)},
                     {"showcase", Child<"get_Showcase">(content, Items)},
                     {"gifts", Child<"get_Gifts">(content, Items)},
                     {"inviter", Child<"get_Inviter">(content, Items)},
                     {"choices", List<"get_Customized">(content, [](Object* choice) -> Json {
                        return {{"set", Value<"get_SetIdx", uint32_t>(choice)},
                                {"items", Child<"get_Contents">(choice, Items)}};
                      })}};
           })}};
}
} // namespace bulk_copy::probe

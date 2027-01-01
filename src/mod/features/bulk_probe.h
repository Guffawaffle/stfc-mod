#pragma once
#include "features/bulk_history.h"
#include "game/reward_upgrade_progress.h"
#include "game/shop_choices.h"
#include <chrono>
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

// Nested orders and reward lists share one allowance. A failed budget read
// is represented by null, never by a valid-looking truncated reward.
struct ReadLimit {
  static inline thread_local ReadLimit* current{};
  size_t                                remaining;
  bool                                  truncated{};
  std::chrono::steady_clock::time_point deadline;
  ReadLimit*                            previous;
  explicit ReadLimit(size_t                                count,
                     std::chrono::steady_clock::time_point until = std::chrono::steady_clock::time_point::max())
      : remaining(count)
      , deadline(until)
      , previous(std::exchange(current, this))
  {
  }
  ~ReadLimit()
  { current = previous; }
  bool Take()
  {
    if (truncated || !remaining
        || (deadline != std::chrono::steady_clock::time_point::max() && std::chrono::steady_clock::now() >= deadline)) {
      truncated = true;
      return false;
    }
    --remaining;
    return true;
  }
};

template <il2cpp::Name N> Json List(Object* parent, auto read)
{
  return Child<N>(parent, [&](Object* list) -> Json {
    auto count = list->TryCall<"get_Count", int32_t()>();
    // A bulk request can contain the store's entire selection.
    if (!count || count.value < 0 || count.value > 512)
      return nullptr;
    auto result = Json::array();
    for (int32_t i = 0; i < count.value; ++i) {
      if (ReadLimit::current && !ReadLimit::current->Take())
        return nullptr;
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

inline Json Prices(Bundle* item)
{
  return List<"get_Cost">(item, [](Object* price) -> Json {
    return {{"quantity", Value<"get_Quantity", uint32_t>(price)}, {"cost", List<"get_Cost_">(price, Resource)}};
  });
}

inline Json Details(Bundle* item)
{
  return {{"prices", Prices(item)},
          {"requires", List<"get_Requirements">(item, Resource)},
          {"conditions",
           List<"get_ShopRequirements">(item,
                                        [](Object* requirement) -> Json {
                                          return {{"type", Value<"get_RequirementType", Il2CppString*>(requirement)},
                                                  {"met", Value<"get_IsMet", bool>(requirement)}};
                                        })},
          {"rewards", Child<"get_Content">(item, Content)}};
}

// Selection checks and diagnostics share the typed lookup. An empty key
// collection succeeds, while a failed copy or value read invalidates the scan.
struct DictionaryRead {
  il2cpp::GcHandle dictionary, keys;
  size_t           index{}, size{};
  bool             Begin(Object* source)
  {
    index = size = 0;
    if (!source || !(dictionary = il2cpp::GcHandle::Strong(source)))
      return false;
    auto all  = source->TryCall<"get_Keys", Object*()>();
    auto root = il2cpp::GcHandle::Strong(all ? all.value : nullptr);
    if (!root)
      return false;
    auto count = all.value->TryCall<"get_Count", int32_t()>();
    if (!count || count.value < 0 || count.value > 16384)
      return false;
    if (count.value == 0)
      return true;
    auto* type = il2cpp::PrimitiveClass<int64_t>();
    auto* ids  = type ? il2cpp::Array<int64_t>::New(type, count.value) : nullptr;
    keys       = il2cpp::GcHandle::Strong(ids);
    if (!keys || ids->size() != size_t(count.value)
        || !all.value->TryCall<"CopyTo", void(il2cpp::Array<int64_t>*, int32_t)>(ids, 0))
      return false;
    size = ids->size();
    return true;
  }
  template <typename T> bool ReadPair(int64_t& id, T& amount)
  {
    if (index >= size)
      return false;
    id      = (*keys.Get<il2cpp::Array<int64_t>>())[index++];
    auto ok = dictionary.Get<Object>()->TryCall<"TryGetValue", bool(int64_t, T&)>(id, amount);
    return ok && ok.value;
  }

  // Only diagnostics need string keys. The return value indicates more work.
  bool BeginJson(Object* source, Json& out)
  {
    if (!Begin(source)) {
      out = nullptr;
      return false;
    }
    out = Json::object();
    return size != 0;
  }
  template <typename T> bool NextJson(Json& out)
  {
    int64_t id{};
    T       amount{};
    if (!ReadPair(id, amount)) {
      out = nullptr;
      return false;
    }
    out[std::to_string(id)] = amount;
    return index < size;
  }
};

template <typename T> Json Quantities(Object* dictionary)
{
  Json           result;
  DictionaryRead reader;
  if (reader.BeginJson(dictionary, result))
    while (reader.NextJson<T>(result)) {}
  return result;
}

struct Research : Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Services", "ResearchService">;
};
struct FactionsManager : MonoSingleton<FactionsManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Factions", "FactionsManager">;
};

// One native list entry or dictionary lookup per step. Missing components
// remain unknown and do not prevent collecting unrelated progress.
struct Progress {
  enum class Stage { Profile, Ships, Factions, Research, Levels, Done };
  Stage            stage{};
  Json             data = {{"ops", nullptr}, {"ships", nullptr}, {"factions", nullptr}, {"research", nullptr}};
  il2cpp::GcHandle list;
  DictionaryRead   levels;
  int32_t          index{}, count{};
  bool             Start(Object* items, int32_t limit)
  {
    index = 0;
    list  = il2cpp::GcHandle::Strong(items);
    if (!list)
      return false;
    auto n = items->TryCall<"get_Count", int32_t()>();
    if (!n || n.value < 0 || n.value > limit) {
      list = {};
      return false;
    }
    count = n.value;
    return true;
  }

  bool Step()
  {
    switch (stage) {
      case Stage::Profile: {
        auto profile = UserProfileManager::TryInstance();
        if (profile && profile.value) {
          auto user = profile.value->TryLocalUserProfile();
          if (user && user.value)
            data["ops"] = Value<"get_Level", int32_t>(user.value);
        }
        stage = Stage::Ships;
        break;
      }
      case Stage::Ships: {
        stage = Stage::Factions;
        if (!list) {
          auto* fleets = FleetsManager::Existing();
          if (!fleets || !fleets->HasFleetService())
            break;
          auto ships = fleets->TryCall<"GetAllPlayerShips", Object*()>();
          if (!ships || !Start(ships.value, 4096))
            break;
          data["ships"] = Json::object();
        }
        if (index < count) {
          auto ship = list.Get<Object>()->TryCall<"get_Item", Object*(int32_t)>(index++);
          if (ship && ship.value) {
            auto hull = ship.value->TryCall<"get_HullId", int64_t()>();
            auto tier = ship.value->TryCall<"get_Tier", int32_t()>();
            if (hull && tier) {
              data["ships"][std::to_string(hull.value)].push_back(tier.value);
              stage = Stage::Ships;
              break;
            }
          }
          data["ships"] = nullptr;
        }
        list = {};
        break;
      }
      case Stage::Factions: {
        stage = Stage::Research;
        if (!list) {
          auto* manager = FactionsManager::Existing();
          if (!manager)
            break;
          auto items = manager->TryCall<"get_PrimaryFactionsData", Object*()>();
          if (!items || !Start(items.value, 512))
            break;
          data["factions"] = Json::array();
        }
        if (index < count) {
          auto entry = list.Get<Object>()->TryCall<"get_Item", Object*(int32_t)>(index++);
          if (entry && entry.value) {
            auto* faction = entry.value;
            data["factions"].push_back(Json{{"id", Value<"get_ID", int64_t>(faction)},
                                            {"tier", Value<"get_CurrentTierIndex", int32_t>(faction)},
                                            {"points", Child<"get_Points">(faction, [](Object* points) -> Json {
                                               return Value<"get_Amount", int64_t>(points);
                                             })}});
            stage = Stage::Factions;
            break;
          }
          data["factions"] = nullptr;
        }
        list = {};
        break;
      }
      case Stage::Research: {
        stage = Stage::Done;
        alliance_store_game::Roots roots;
        auto*                      research = reward_upgrade_progress::ExistingService<Research>(roots);
        if (research && Research::Class::HasField<"_dataContainer", Object*>()) {
          auto* container = roots.Keep(research->Field<"_dataContainer", Object*>());
          if (container) {
            auto states = container->TryCall<"get_ResearchProjectStates", Object*()>();
            if (states && levels.BeginJson(states.value, data["research"]))
              stage = Stage::Levels;
          }
        }
        break;
      }
      case Stage::Levels:
        if (!levels.NextJson<int32_t>(data["research"]))
          stage = Stage::Done;
        break;
      case Stage::Done:
        break;
    }
    return stage == Stage::Done;
  }
};

} // namespace bulk_copy::probe

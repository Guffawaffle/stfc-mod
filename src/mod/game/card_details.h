#pragma once

#include "features/card_details.h"
#include "game/haven.h"
#include "game/inventory.h"
#include "game/reward_upgrade_progress.h"

namespace card_details
{
using Roots = alliance_store_game::Roots;
struct Card : Widget<PlanetaryBaseBuildingData> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PlanetaryBase", "PlanetaryBaseInventoryItemWidget">;
};
struct Manager : MonoSingleton<Manager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PlanetaryBase", "PlanetaryBaseManager">;
};
struct Cost : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PlanetaryBase", "PlanetaryBasePiecesCostData">;
};
struct Upgrade : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PlanetaryBase", "PlanetaryBaseBuildingUpgradeInfo">;
};

inline std::string Count(PlanetaryBaseBuildingData* building, Roots& roots)
{
  auto id = building->TryCall<"get_SpecId", int64_t>();
  if (!id || id.value <= 0)
    return {};
  auto* manager = roots.Keep(Manager::Existing());
  if (!unity::Alive(manager))
    return {};
  int64_t owned = 0;
  auto    read = manager->TryCall<"TryGetOwnedPlanetaryBuildingPiecesAmount", bool(int64_t, int64_t&)>(id.value, owned);
  if (!read || !read.value)
    return {};
  auto info = building->TryCall<"get_UpgradeInfo", Upgrade*>();
  if (info && roots.Keep(info.value)) {
    auto cost = info.value->TryCall<"get_ShardCost", Cost*>();
    if (cost && roots.Keep(cost.value)) {
      auto spec   = cost.value->TryCall<"get_SpecId", int64_t>();
      auto needed = cost.value->TryCall<"get_RequiredAmount", int64_t>();
      if (spec && needed)
        return Shards(id.value, owned, spec.value, needed.value);
    }
  }
  return Shards(id.value, owned, 0, 0);
}

using PopupItem = InventoryForPopup;
using Row       = InventoryUseRowWidget;
struct Conversion : il2cpp::Object {
  using Class =
      il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "ArtifactShardsAutoConvertSpec">;
};
using ItemExtensions =
    il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "InventoryItemExtensions">;

inline std::string ResourceIcon(int64_t resourceId, Roots& roots, reward_upgrade_progress::ResourcesService* service)
{
  if (!service || resourceId <= 0)
    return {};
  auto result = service->TryCall<"GetResourceSpec", ResourceSpec*(int64_t)>(resourceId);
  if (!result || !roots.Keep(result.value))
    return {};
  auto result_id = result.value->TryCall<"get_Id", int64_t>();
  auto refs      = result.value->TryCall<"get_IdRefs", IdRefs*>();
  if (!result_id || !MatchesResource(resourceId, result_id.value) || !refs || !roots.Keep(refs.value))
    return {};
  auto art = refs.value->TryCall<"get_ArtId", int64_t>();
  // Same icon signature and resource identifier lookup as InventoryItemInfoWidget.SetImageSelector.
  using Type = alliance_store_game::RewardType;
  auto group = ItemExtensions::TryCall<"ToIdLookup", Il2CppString*(Type)>(Type::Resource);
  if (!art || !group || !roots.Keep(group.value))
    return {};
  return ResourceArt(result_id.value, art.value, il2cpp::ToUtf8(group.value));
}

inline std::string OutputIcon(PopupItem* entry, Roots& roots)
{
  // Use the same resource ID as the single-artifact conversion details. The Hall's
  // TryGet helper can request a new catalog. Only observe the existing service cache.
  using namespace reward_upgrade_progress;
  auto item = entry->TryCall<"get_InventoryItem", InventoryItem*>();
  if (!item || !roots.Keep(item.value))
    return {};
  auto resource = item.value->TryCall<"get_ResourceSpec", ResourceSpec*>();
  if (!resource || !roots.Keep(resource.value))
    return {};
  auto id = resource.value->TryCall<"get_Id", int64_t>();
  if (!id || id.value <= 0)
    return {};
  auto* service = ExistingService<ResourcesService>(roots);
  if (!service)
    return {};
  auto specs = service->TryCall<"GetArtifactShardsAutoConvertSpecs", il2cpp::Object*>();
  if (!specs || !roots.Keep(specs.value))
    return {};
  Conversion* spec  = nullptr;
  auto        found = specs.value->TryCall<"TryGetValue", bool(int64_t, Conversion*&)>(id.value, spec);
  if (!found || !found.value || !roots.Keep(spec))
    return {};
  auto from = spec->TryCall<"get_ResourceId", int64_t>();
  auto to   = spec->TryCall<"get_ConvertResourceId", int64_t>();
  if (!from || !to || !ValidConversion(id.value, from.value, to.value))
    return {};
  return ResourceIcon(to.value, roots, service);
}
} // namespace card_details

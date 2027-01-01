#pragma once

// Actual production consumers; only managed methods, Unity component creation
// and the shared test runtime are substituted. No rendered UI or purchase.
#include "../src/mod/features/alliance_store.cc"
#include "../src/mod/game/reward_upgrade_progress.h"
#include <functional>
#include <span>

// Unity's store-search fields are outside this fixture, which exercises the shared native regeneration hook.
void StoreSearchRegenerated(ShopListScrollerViewController*) {}
void BulkOfferBinding(BundleDataWidget*, bool) {}

namespace
{
struct StoreFixtureTrigger {
  Il2CppObject                header;
  store_game::OverridableBool show_header{true, true, false}, show_description{true, true, false};
  LocaleTextContext*          title           = nullptr;
  LocaleTextContext*          description     = nullptr;
  bool                        override_locale = true;
  int32_t                     anchor          = 2;
  unity::Vector2              size{210, 120}, offset{4, 8};
  unity::Transform*           target               = nullptr;
  bool                        interactable         = true;
  Il2CppString*               description_override = nullptr;
  StoreTooltipLoader*         loader               = nullptr;
  bool                        enabled              = true;
};
struct StoreFixtureWidget {
  Il2CppObject         header;
  InventoryItem*       item     = nullptr;
  StoreTooltipTrigger* trigger  = nullptr;
  StoreTooltipAction*  action   = nullptr;
  StoreActionLocale*   search   = nullptr;
  StoreActionLocale*   locale   = nullptr;
  StoreActionLocales*  settings = nullptr;
};
struct StoreFixtureSource {
  Il2CppObject        header;
  StoreSmartScroller* smart = nullptr;
};
struct StoreFixtureSmart {
  Il2CppObject                     header;
  il2cpp::List<unity::Transform*>* pool         = nullptr;
  bool                             regenerating = false;
  il2cpp::Object*                  spawning     = nullptr;
  il2cpp::Object*                  initializing = nullptr;
};
struct StoreFixtureBundle {
  Il2CppObject                    header;
  StoreInventoryTooltip*          tooltip = nullptr;
  ShopListScrollerViewController* owner   = nullptr;
};
struct StoreFixtureArray {
  Il2CppObject        header;
  Il2CppArrayBounds*  bounds = nullptr;
  il2cpp_array_size_t size   = 1;
  Il2CppObject*       items[2]{};
};

StoreFixtureTrigger store_test_plain{}, store_test_action{};
StoreFixtureWidget  store_test_widget{}, store_test_donor{};
StoreFixtureSource  store_test_source{};
StoreFixtureSmart   store_test_smart{};
StoreFixtureArray   store_test_templates{};
Il2CppObject store_test_item{}, store_test_other_item{}, store_test_spec{}, store_test_manager{}, store_test_loader{},
    store_test_search{}, store_test_locale{}, store_test_settings{}, store_test_object{}, store_test_context{},
    store_test_pool{}, store_test_currencies{}, store_test_soft{}, store_test_rect{};
struct StoreTestResearchList {
  Il2CppObject  header;
  Il2CppObject* entry = nullptr;
};
StoreTestResearchList store_test_trees{}, store_test_reloaded_trees{}, store_test_levels{}, store_test_costs{};
Il2CppObject          store_test_tree{}, store_test_tree_projects{}, store_test_projects{}, store_test_project{},
    store_test_level{};
constexpr int64_t store_test_research_resource = 9007199254740993LL;
struct StoreTestResourceCost {
  Il2CppObject header;
  int64_t      resource = 0, amount = 0;
} store_test_cost{{}, store_test_research_resource, 1};
struct StoreTestResearchData {
  Il2CppObject           header;
  StoreTestResearchList* trees    = &store_test_trees;
  Il2CppObject*          projects = &store_test_projects;
} store_test_research_data{};
struct StoreTestSpecService {
  Il2CppObject           header;
  StoreTestResearchData* data = &store_test_research_data;
} store_test_spec_service{};
struct StoreTestSpecManager {
  Il2CppObject          header;
  StoreTestSpecService* service = &store_test_spec_service;
} store_test_spec_manager{};
Il2CppClass* store_test_spec_manager_base = nullptr;
struct StoreTestArtifactCatalog {
  struct Hall {
    Il2CppObject  header;
    Il2CppObject* index = nullptr;
  } hall;
  Il2CppObject index{}, artifact{};
  Il2CppClass* base        = nullptr;
  bool         initialized = false, found = true;
  int          lookups       = 0;
  int64_t      seen_resource = 0;
} store_test_artifacts{};
bool    store_test_added = false, store_test_eligible = true, store_test_eligibility_throws = false,
        store_test_setup_throws = false, store_test_rebind = false, store_test_fetching = false,
        store_test_shop_active = true, store_test_donor_available = true;
int     store_test_adds = 0, store_test_setups = 0, store_test_currency = 0, store_test_original_releases = 0;
int     store_test_pool_count = 0, store_test_pool_reads = 0, store_test_eligibility_calls = 0;
int64_t store_test_seen_resource    = 0;
int32_t store_test_resource_subtype = 0;
std::function<void()> store_test_on_setup, store_test_on_eligibility, store_test_on_enable, store_test_on_description;
int                   store_test_context_reads = 0, store_test_release_at_context = 0;
int                   store_test_notifications           = 0;
bool                  store_test_release_on_notification = false;
bool                  store_test_regenerate_description = false, store_test_localize_throws = false;
int                   store_test_localize_calls        = 0;
Il2CppString*         store_test_native_override       = nullptr;
Il2CppString*         store_test_localized_description = nullptr;
std::function<void()> store_test_on_localize;
const MethodInfo*     store_test_position_method = nullptr;
const MethodInfo*     store_test_notify_method   = nullptr;
struct StorePositionBox {
  Il2CppObject   header;
  unity::Vector2 value{0.0f, 0.4f};
} store_test_position_box;
Il2CppObject* StoreTestInvoke(const MethodInfo* method, void*, void** args, Il2CppException**, bool& handled)
{
  handled = method == store_test_position_method || method == store_test_notify_method;
  if (!handled)
    return nullptr;
  if (method == store_test_position_method)
    return &store_test_position_box.header;
  Require(args && args[0], "same-position notification receives an owned Vector2 argument");
  const auto position = *static_cast<const unity::Vector2*>(args[0]);
  Require(position.x == 0.0f && position.y == 0.4f, "notification preserves native normalized position exactly");
  ++store_test_notifications;
  if (std::exchange(store_test_release_on_notification, false))
    AllianceStoreScroller_OnAboutToReleaseCanvasContext_Hook(
        [](AllianceStoreScroller*) {}, reinterpret_cast<AllianceStoreScroller*>(&store_test_source));
  return nullptr;
}

InventoryItem* StoreTestContext(StoreFixtureWidget* self, const MethodInfo*)
{ return self->item; }
ResourceSpec* StoreTestSpec(InventoryItem*, const MethodInfo*)
{ return reinterpret_cast<ResourceSpec*>(&store_test_spec); }
int64_t StoreTestResource(ResourceSpec*, const MethodInfo*)
{ return store_test_research_resource; }
int32_t StoreTestResourceSubtype(ResourceSpec*, const MethodInfo*)
{ return store_test_resource_subtype; }
int32_t StoreTestItemType(InventoryItem*, const MethodInfo*)
{ return static_cast<int32_t>(store_game::RewardType::Resource); }
StoreResearchManager* StoreTestResearch(const MethodInfo*)
{ return reinterpret_cast<StoreResearchManager*>(&store_test_manager); }
bool StoreTestEligible(StoreResearchManager*, int64_t id, store_game::ResearchTree tree, const MethodInfo*)
{
  ++store_test_eligibility_calls;
  Require(tree == store_game::ResearchTree::Standard, "native inventory eligibility keeps Standard research tree");
  store_test_seen_resource = id;
  if (store_test_eligibility_throws)
    throw Il2CppExceptionWrapper(&thrown);
  if (auto callback = std::exchange(store_test_on_eligibility, {}))
    callback();
  return store_test_eligible;
}

bool StoreTestSpecSingleton(FieldInfo* field, void* result)
{
  if (field->parent == store_test_artifacts.base) {
    if (std::string_view(field->name) == "s_initialized")
      std::memcpy(result, &store_test_artifacts.initialized, sizeof(store_test_artifacts.initialized));
    else {
      auto* value = &store_test_artifacts.hall.header;
      std::memcpy(result, &value, sizeof(value));
    }
    return true;
  }
  if (field->parent != store_test_spec_manager_base)
    return false;
  if (std::string_view(field->name) == "s_initialized") {
    const bool ready = true;
    std::memcpy(result, &ready, sizeof(ready));
    return true;
  }
  auto* value = &store_test_spec_manager.header;
  std::memcpy(result, &value, sizeof(value));
  return true;
}

template <typename T> struct StoreTestNativeList {
  Il2CppObject header;
  std::span<T> items;
};

template <typename Element> FakeClass& DefineStoreTestNativeList(const char* name, FakeClass& entry)
{
  auto& list = Define("Fixture", name, IL2CPP_TYPE_CLASS, &object_class);
  AddMethod(list, "get_Count", reinterpret_cast<void*>(+[](StoreTestNativeList<Element>* self, const MethodInfo*) {
              return static_cast<int32_t>(self->items.size());
            }),
            T(int_class), {});
  AddMethod(list, "get_Item",
            reinterpret_cast<void*>(+[](StoreTestNativeList<Element>* self, int32_t index, const MethodInfo*) {
              Require(index >= 0 && static_cast<size_t>(index) < self->items.size(),
                      "building catalog traversal stays within the native collection");
              return self->items[index];
            }),
            T(entry), {T(int_class)});
  return list;
}

struct StoreTestBuildingLevel {
  Il2CppObject                        header;
  StoreTestNativeList<Il2CppObject*>* resources;
};
struct StoreTestBuilding {
  Il2CppObject                        header;
  int64_t                             id;
  int32_t                             section;
  StoreTestNativeList<Il2CppObject*>* levels;
};
struct StoreTestBuildingCatalog {
  Il2CppObject                  header;
  StoreTestNativeList<int64_t>* keys;
  std::span<StoreTestBuilding>  buildings;
};

void StoreTestBuildingMaterials(FakeClass& cost)
{
  auto& catalog  = Define("Fixture", "BuildingCatalog", IL2CPP_TYPE_CLASS, &object_class);
  auto& ids      = Define("Fixture", "BuildingKeys", IL2CPP_TYPE_CLASS, &object_class);
  auto& id_array = Define("System", "Int64[]", IL2CPP_TYPE_SZARRAY, &array_class);
  auto& building = Define("Digit.PrimeServer.Models", "StarbaseSpec", IL2CPP_TYPE_CLASS, &object_class);
  auto& types    = Define("", "Types", IL2CPP_TYPE_CLASS, &object_class);
  auto& level    = Define("", "Level", IL2CPP_TYPE_CLASS, &object_class);
  id_array.klass.byval_arg.data.type = T(long_class);
  building.nested.push_back(&types.klass);
  types.nested.push_back(&level.klass);
  types.klass.declaringType = &building.klass;
  level.klass.declaringType = &types.klass;
  auto& levels              = DefineStoreTestNativeList<Il2CppObject*>("BuildingLevels", level);
  auto& resources           = DefineStoreTestNativeList<Il2CppObject*>("BuildingResources", cost);
  AddMethod(catalog, "get_Keys",
            reinterpret_cast<void*>(+[](StoreTestBuildingCatalog* self, const MethodInfo*) { return self->keys; }),
            T(ids), {});
  AddMethod(catalog, "TryGetValue",
            reinterpret_cast<void*>(
                +[](StoreTestBuildingCatalog* self, int64_t id, StoreTestBuilding*& result, const MethodInfo*) {
                  auto entry = std::ranges::find(self->buildings, id, &StoreTestBuilding::id);
                  result     = entry == self->buildings.end() ? nullptr : &*entry;
                  return result != nullptr;
                }),
            T(bool_class), {T(long_class), Ref(building)});
  AddMethod(ids, "get_Count", reinterpret_cast<void*>(+[](StoreTestNativeList<int64_t>* self, const MethodInfo*) {
              return static_cast<int32_t>(self->items.size());
            }),
            T(int_class), {});
  AddMethod(ids, "CopyTo",
            reinterpret_cast<void*>(+[](StoreTestNativeList<int64_t>* self, il2cpp::Array<int64_t>* array,
                                        int32_t offset, const MethodInfo*) {
              auto entries = il2cpp::Items(array);
              Require(offset == 0 && entries.size() == self->items.size(),
                      "building key copy fills the exact allocated Int64 vector from index zero");
              std::ranges::copy(self->items, entries.begin());
            }),
            T(void_class), {T(id_array), T(int_class)});
  AddMethod(building, "get_Id",
            reinterpret_cast<void*>(+[](StoreTestBuilding* self, const MethodInfo*) { return self->id; }),
            T(long_class), {});
  AddMethod(building, "get_Section",
            reinterpret_cast<void*>(+[](StoreTestBuilding* self, const MethodInfo*) { return self->section; }),
            T(int_class), {});
  AddMethod(building, "get_Levels",
            reinterpret_cast<void*>(+[](StoreTestBuilding* self, const MethodInfo*) { return self->levels; }),
            T(levels), {});
  AddMethod(level, "get_Resources",
            reinterpret_cast<void*>(+[](StoreTestBuildingLevel* self, const MethodInfo*) { return self->resources; }),
            T(resources), {});

  constexpr int64_t     shared = 9007199254740992LL, unique = 9007199254740993LL, unused = 4294967302LL;
  StoreTestResourceCost shared_cost{{&cost.klass}, shared, 12}, unique_cost{{&cost.klass}, unique, 24},
      zero_cost{{&cost.klass}, unused, 0};
  Il2CppObject*                      op_costs[]{&shared_cost.header, &zero_cost.header};
  Il2CppObject*                      war_costs[]{&shared_cost.header, &unique_cost.header, &unique_cost.header};
  StoreTestNativeList<Il2CppObject*> op_resources{{&resources.klass}, op_costs},
      war_resources{{&resources.klass}, war_costs}, empty_resources{{&resources.klass}, {}};
  StoreTestBuildingLevel op_level{{&level.klass}, &op_resources}, war_level_one{{&level.klass}, &war_resources},
      war_level_two{{&level.klass}, &empty_resources};
  Il2CppObject* op_level_items[]{&op_level.header};
  Il2CppObject* war_level_items[]{&war_level_one.header, &war_level_two.header, &war_level_one.header};
  StoreTestNativeList<Il2CppObject*> op_levels{{&levels.klass}, op_level_items},
      war_levels{{&levels.klass}, war_level_items};
  StoreTestBuilding modules[]{
      {{&building.klass}, 0, 0, &op_levels},
      {{&building.klass}, 78, 1, &war_levels},
      {{&building.klass}, 1000, 2, &war_levels},
  };
  int64_t                      module_ids[]{78, 0, 1000};
  StoreTestNativeList<int64_t> module_list{{&ids.klass}, module_ids};
  StoreTestBuildingCatalog     source{{&catalog.klass}, &module_list, modules};
  auto*                        source_object = reinterpret_cast<il2cpp::Object*>(&source);
  const auto                   read          = [&] {
    store_game::Roots roots;
    return reward_upgrade_progress::ReadBuildingMaterials(source_object, roots);
  };
  const auto index = read();
  Require(index && index->size() == 2 && !index->contains(unused),
          "positive building costs are indexed and zero costs stay out");
  Require(index->contains(unique) && index->at(unique).size() == 1,
          "a repeated resource across building levels yields one exact, full-width building match");
  const auto& use = index->at(unique).front();
  Require(use.module_id == 78 && use.levels == std::vector<int32_t>{1, 3},
          "one-based target levels preserve empty gaps and deduplicate repeated costs");
  Require(use.NextLevelAfter(0) == 1 && use.NextLevelAfter(1) == 3 && !use.NextLevelAfter(3),
          "the next use skips earlier levels and empty gaps, with no future use at the final target level");
  Require(index->contains(shared)
              && std::ranges::equal(index->at(shared), std::array{0, 78}, {},
                                    &reward_upgrade_progress::BuildingMaterialUse::module_id),
          "shared material keeps both sorted player building IDs and excludes the alliance module");
  source.keys = nullptr;
  Require(!read(), "unavailable native catalog keys do not produce a partial building index");
}

void InstallStoreResearchCatalogFixture()
{
  auto& base     = Define("", "MonoSingleton`1", IL2CPP_TYPE_CLASS, &object_class);
  auto& manager  = Define("Digit.Prime.Navigation.Managers", "SpecManager", IL2CPP_TYPE_CLASS, &base);
  auto& cached   = Define("Digit.Client.UI", "CachedService`1", IL2CPP_TYPE_VALUETYPE, nullptr, sizeof(void*));
  auto& service  = Define("Digit.PrimeServer.Services", "SpecService", IL2CPP_TYPE_CLASS, &object_class);
  auto& data     = Define("Digit.PrimeServer.Services", "StaticSyncDataContainer", IL2CPP_TYPE_CLASS, &object_class);
  auto& tree     = Define("Digit.PrimeServer.Models", "ResearchTreeSpec", IL2CPP_TYPE_CLASS, &object_class);
  auto& project  = Define("Digit.PrimeServer.Models", "ResearchProjectSpec", IL2CPP_TYPE_CLASS, &object_class);
  auto& level    = Define("Digit.PrimeServer.Models", "ResearchProjectLevel", IL2CPP_TYPE_CLASS, &object_class);
  auto& cost     = Define("Digit.PrimeServer.Models", "Resource", IL2CPP_TYPE_CLASS, &object_class);
  auto& projects = Define("Fixture", "ResearchProjectMap", IL2CPP_TYPE_CLASS, &object_class);
  auto& ids      = Define("Fixture", "ResearchProjectIds", IL2CPP_TYPE_CLASS, &object_class);
  auto  reference_list = [](const char* name, FakeClass& element, StoreTestResearchList& instance,
                            Il2CppObject& entry) -> FakeClass& {
    auto& list = Define("Fixture", name, IL2CPP_TYPE_CLASS, &object_class);
    instance   = {{&list.klass}, &entry};
    AddMethod(list, "get_Count", reinterpret_cast<void*>(+[](void*, const MethodInfo*) { return int32_t{1}; }),
              T(int_class), {});
    AddMethod(list, "get_Item", reinterpret_cast<void*>(+[](StoreTestResearchList* self, int32_t, const MethodInfo*) {
                return self->entry;
              }),
              T(element), {T(int_class)});
    return list;
  };
  auto& tree_list                = reference_list("ResearchTrees", tree, store_test_trees, store_test_tree);
  auto& levels                   = reference_list("ResearchLevels", level, store_test_levels, store_test_level);
  auto& costs                    = reference_list("ResearchCosts", cost, store_test_costs, store_test_cost.header);
  store_test_reloaded_trees      = store_test_trees;
  store_test_spec_manager_base   = &base.klass;
  tow_static_field_read_override = StoreTestSpecSingleton;
  AddField(base, "s_initialized", bool_class, 0, true);
  AddField(base, "s_instance", manager, 0, true);
  AddField(manager, "_specServiceCached", cached, offsetof(StoreTestSpecManager, service));
  AddField(cached, "_cachedService", service, sizeof(Il2CppObject));
  AddField(service, "_dataContainer", data, offsetof(StoreTestSpecService, data));
  AddField(data, "ResearchTreeSpecs", tree_list, offsetof(StoreTestResearchData, trees));
  AddField(data, "ResearchProjectSpecs", projects, offsetof(StoreTestResearchData, projects));
  store_test_spec_manager.header.klass  = &manager.klass;
  store_test_spec_service.header.klass  = &service.klass;
  store_test_research_data.header.klass = &data.klass;
  store_test_tree.klass                 = &tree.klass;
  store_test_tree_projects.klass        = &ids.klass;
  store_test_projects.klass             = &projects.klass;
  store_test_project.klass              = &project.klass;
  store_test_level.klass                = &level.klass;
  store_test_cost.header.klass          = &cost.klass;
  auto count_one                        = +[](void*, const MethodInfo*) { return int32_t{1}; };
  AddMethod(tree, "get_Type", reinterpret_cast<void*>(+[](void*, const MethodInfo*) { return int32_t{0}; }),
            T(int_class), {});
  AddMethod(tree, "get_Projects",
            reinterpret_cast<void*>(+[](void*, const MethodInfo*) { return &store_test_tree_projects; }), T(ids), {});
  AddMethod(ids, "get_Count", reinterpret_cast<void*>(count_one), T(int_class), {});
  AddMethod(ids, "get_Item", reinterpret_cast<void*>(+[](void*, int32_t, const MethodInfo*) { return int64_t{1}; }),
            T(long_class), {T(int_class)});
  AddMethod(projects, "get_Count", reinterpret_cast<void*>(count_one), T(int_class), {});
  AddMethod(projects, "TryGetValue",
            reinterpret_cast<void*>(+[](void*, int64_t, Il2CppObject*& result, const MethodInfo*) {
              result = &store_test_project;
              return true;
            }),
            T(bool_class), {T(long_class), Ref(project)});
  AddMethod(project, "get_Levels",
            reinterpret_cast<void*>(+[](void*, const MethodInfo*) { return &store_test_levels; }), T(levels), {});
  AddMethod(level, "get_Costs", reinterpret_cast<void*>(+[](void*, const MethodInfo*) { return &store_test_costs; }),
            T(costs), {});
  AddMethod(cost, "get_ResourceId",
            reinterpret_cast<void*>(+[](StoreTestResourceCost* self, const MethodInfo*) { return self->resource; }),
            T(long_class), {});
  AddMethod(cost, "get_Value",
            reinterpret_cast<void*>(+[](StoreTestResourceCost* self, const MethodInfo*) { return self->amount; }),
            T(long_class), {});
  StoreTestBuildingMaterials(cost);
}

ResearchUpdate ReconcileStoreTooltip(StoreInventoryTooltip* tooltip, StoreDonor& donor,
                                     store_game::Roots& roots)
{
  store_game::ResearchChecks checks{alliance_research_index};
  return ReconcileStoreTooltip(tooltip, donor, roots, checks);
}
StoreTooltipTrigger* StoreTestPlain(StoreInventoryTooltip*, Il2CppReflectionType*, const MethodInfo*)
{ return reinterpret_cast<StoreTooltipTrigger*>(&store_test_plain); }
unity::GameObject* StoreTestGameObject(StoreInventoryTooltip*, const MethodInfo*)
{ return reinterpret_cast<unity::GameObject*>(&store_test_object); }
StoreTooltipAction* StoreTestAction(unity::GameObject*, Il2CppReflectionType*, const MethodInfo*)
{ return store_test_added ? reinterpret_cast<StoreTooltipAction*>(&store_test_action) : nullptr; }
StoreTooltipAction* StoreTestAddAction(unity::GameObject*, Il2CppReflectionType*, const MethodInfo*)
{
  store_test_added = true;
  ++store_test_adds;
  return reinterpret_cast<StoreTooltipAction*>(&store_test_action);
}
bool StoreTestEnabled(StoreFixtureTrigger* self, const MethodInfo*)
{ return self->enabled; }
void StoreTestSetEnabled(StoreFixtureTrigger* self, bool enabled, const MethodInfo*)
{
  self->enabled = enabled;
  if (self == &store_test_action && enabled)
    if (auto callback = std::exchange(store_test_on_enable, {}))
      callback();
}
void StoreTestDescription(StoreFixtureWidget* self, const MethodInfo*)
{
  if (store_test_regenerate_description && self->trigger)
    reinterpret_cast<StoreFixtureTrigger*>(self->trigger)->description_override = store_test_native_override;
  if (auto callback = std::exchange(store_test_on_description, {}))
    callback();
}
LocaleTextContext* StoreTestGetDescription(StoreFixtureTrigger* self, const MethodInfo*)
{
  const auto show = self->show_description;
  return (show.modified ? show.current : show.serialized) ? self->description : nullptr;
}
Il2CppString* StoreTestLocalize(LocaleTextContext* context, bool parameters, bool invariant, const MethodInfo*)
{
  ++store_test_localize_calls;
  Require(context && !parameters && !invariant,
          "native material text uses its actual context with normal localization options");
  if (store_test_localize_throws)
    throw Il2CppExceptionWrapper(&thrown);
  if (auto callback = std::exchange(store_test_on_localize, {}))
    callback();
  return store_test_localized_description;
}
void StoreTestSetup(StoreInventoryTooltip*, const MethodInfo*)
{
  ++store_test_setups;
  if (auto callback = std::exchange(store_test_on_setup, {}))
    callback();
  Require(store_test_action.loader == reinterpret_cast<StoreTooltipLoader*>(&store_test_loader),
          "native setup receives the initialized live plain loader");
  Require(store_test_widget.trigger == reinterpret_cast<StoreTooltipTrigger*>(&store_test_action)
              && store_test_widget.action == reinterpret_cast<StoreTooltipAction*>(&store_test_action),
          "both wrapper references route description and action to the native replacement");
  if (store_test_rebind)
    store_test_widget.item = reinterpret_cast<InventoryItem*>(&store_test_other_item);
  if (store_test_setup_throws)
    throw Il2CppExceptionWrapper(&thrown);
}
AllianceStoreContext* StoreTestStoreContext(AllianceStoreScroller*, const MethodInfo*)
{
  if (++store_test_context_reads == store_test_release_at_context)
    AllianceStoreScroller_OnAboutToReleaseCanvasContext_Hook(
        [](AllianceStoreScroller*) {}, reinterpret_cast<AllianceStoreScroller*>(&store_test_source));
  return reinterpret_cast<AllianceStoreContext*>(&store_test_context);
}
bool StoreTestShopActive(AllianceStoreContext*, const MethodInfo*)
{ return store_test_shop_active; }
bool StoreTestFetching(AllianceStoreContext*, const MethodInfo*)
{ return store_test_fetching; }
int32_t StoreTestBundleCount(AllianceStoreContext*, const MethodInfo*)
{ return 120; }
int32_t StoreTestPoolCount(il2cpp::Object* self, const MethodInfo*)
{
  return self == reinterpret_cast<il2cpp::Object*>(&store_test_pool) ? store_test_pool_count
                                                                     : (store_test_currency ? 2 : 1);
}
unity::Transform* StoreTestPoolItem(il2cpp::Object* self, int32_t index, const MethodInfo*)
{
  Require(self == reinterpret_cast<il2cpp::Object*>(&store_test_pool) && index == 0 && store_test_pool_count == 1,
          "research reconciliation visits the actual current native pool card");
  ++store_test_pool_reads;
  return reinterpret_cast<unity::Transform*>(&store_test_rect);
}
StoreInventoryTooltip* StoreTestPoolTooltip(unity::Transform* self, Il2CppReflectionType*, bool include_inactive,
                                            const MethodInfo*)
{
  Require(self == reinterpret_cast<unity::Transform*>(&store_test_rect) && include_inactive,
          "pooled card lookup retains the native include-inactive contract");
  return reinterpret_cast<StoreInventoryTooltip*>(&store_test_widget);
}
int store_test_template_reads = 0;
il2cpp::ArrayObject* StoreTestTemplates(Il2CppReflectionType*, const MethodInfo*)
{
  ++store_test_template_reads;
  store_test_templates.size = store_test_donor_available ? 2 : 0;
  return reinterpret_cast<il2cpp::ArrayObject*>(&store_test_templates);
}
AllianceStoreCurrencies* StoreTestCurrencies(AllianceStoreContext*, const MethodInfo*)
{ return reinterpret_cast<AllianceStoreCurrencies*>(&store_test_currencies); }
il2cpp::List<il2cpp::Object*>* StoreTestSoft(AllianceStoreCurrencies*, const MethodInfo*)
{ return reinterpret_cast<il2cpp::List<il2cpp::Object*>*>(&store_test_soft); }
int32_t StoreTestVisible(StoreSmartScroller*, const MethodInfo*)
{ return 4; }
unity::Vector2 StoreTestNormalized(StoreSmartScroller*, const MethodInfo*)
{ return {0.0f, 0.4f}; }
void  StoreTestNotify(StoreSmartScroller*, unity::Vector2, const MethodInfo*) {}
float StoreTestPosition(StoreSmartScroller*, const MethodInfo*)
{ return 0.4f; }
void StoreTestCurrency(AllianceStoreContext*, const MethodInfo*)
{ ++store_test_currency; }

void AllianceStoreNativeCases(std::string_view mode)
{
  auto& behaviour = Define("UnityEngine", "Behaviour", IL2CPP_TYPE_CLASS, &component_class);
  auto& plain     = Define("Digit.Client.Tooltip", "TooltipTrigger", IL2CPP_TYPE_CLASS, &behaviour);
  auto& action    = Define("Digit.Client.Tooltip", "TooltipActionTrigger", IL2CPP_TYPE_CLASS, &plain);
  auto& widget =
      Define("Digit.Prime.Inventories", "InventoryTooltipTriggerWidget", IL2CPP_TYPE_CLASS, &component_class);
  auto& loader        = Define("Digit.Client.Tooltip", "TooltipLoadAndShow", IL2CPP_TYPE_CLASS, &object_class);
  auto& locale        = Define("Digit.Prime.Actions", "ActionLocaleSetting", IL2CPP_TYPE_CLASS, &object_class);
  auto& settings      = Define("Digit.Prime.Actions", "ActionLocaleSettingsList", IL2CPP_TYPE_CLASS, &object_class);
  auto& item          = Define("Digit.PrimeServer.Models", "InventoryItem", IL2CPP_TYPE_CLASS, &object_class);
  auto& spec          = Define("Digit.PrimeServer.Models", "ResourceSpec", IL2CPP_TYPE_CLASS, &object_class);
  auto& manager       = Define("Digit.Prime.Research", "ResearchManager", IL2CPP_TYPE_CLASS, &object_class);
  auto& hub           = Define("Digit.Client.Core", "Hub", IL2CPP_TYPE_CLASS, &object_class);
  auto& transform     = Define("UnityEngine", "Transform", IL2CPP_TYPE_CLASS, &component_class);
  auto& vector        = Define("UnityEngine", "Vector2", IL2CPP_TYPE_VALUETYPE, nullptr, 8);
  auto& override_bool = Define(mode == "store-fields-mismatch" ? "Foreign" : "Digit.Client.Serialization",
                               "OverridableBool", IL2CPP_TYPE_VALUETYPE, nullptr, 3);
  auto& shop = Define("Digit.Prime.Shop", "ShopListScrollerViewController", IL2CPP_TYPE_CLASS, &component_class);
  auto& source =
      Define("Digit.Prime.Alliances.Games", "AllianceGamesStoreScrollerViewController", IL2CPP_TYPE_CLASS, &shop);
  auto& context =
      Define("Digit.Prime.Alliances.Games", "AllianceGamesSectionContext", IL2CPP_TYPE_CLASS, &object_class);
  auto& currencies       = Define("Digit.Prime.HUD", "GenericHudResourcesData", IL2CPP_TYPE_CLASS, &object_class);
  auto& smart            = Define("Digit.Client.UI", "SmartScrollerBase", IL2CPP_TYPE_CLASS, &component_class);
  auto& list             = Define("System.Collections.Generic", "List`1", IL2CPP_TYPE_CLASS, &object_class);
  auto& bundle           = Define("Digit.Prime.Shop", "BundleDataWidget", IL2CPP_TYPE_CLASS, &component_class);
  auto& resources        = Define("UnityEngine", "Resources", IL2CPP_TYPE_CLASS, &object_class);
  auto& templates        = Define("UnityEngine", "Object[]", IL2CPP_TYPE_SZARRAY, &array_class);
  auto& locale_utilities = Define("Digit.Client.Localization", "LocaleUtilities", IL2CPP_TYPE_CLASS, &object_class);
  templates.klass.byval_arg.data.type = T(object_class);

  AddField(widget, "_tooltipTrigger", plain, offsetof(StoreFixtureWidget, trigger));
  AddField(widget, "_tooltipActionTrigger", action, offsetof(StoreFixtureWidget, action));
  AddField(widget, "_searchActionLocaleSetting", locale, offsetof(StoreFixtureWidget, search));
  AddField(widget, "_actionLocaleSetting", locale, offsetof(StoreFixtureWidget, locale));
  AddField(widget, "_settings", settings, offsetof(StoreFixtureWidget, settings));
  AddField(plain, "_showHeader", override_bool, offsetof(StoreFixtureTrigger, show_header));
  AddField(plain, "_showDescription", override_bool, offsetof(StoreFixtureTrigger, show_description));
  AddField(plain, "_header", warp_locale_class, offsetof(StoreFixtureTrigger, title));
  AddField(plain, "_description", warp_locale_class, offsetof(StoreFixtureTrigger, description));
  AddField(plain, "_overrideLocale", bool_class, offsetof(StoreFixtureTrigger, override_locale));
  AddField(plain, "_anchorOverride", int_class, offsetof(StoreFixtureTrigger, anchor));
  AddField(plain, "_sizeOverride", vector, offsetof(StoreFixtureTrigger, size));
  AddField(plain, "_positionOverrideTarget", transform, offsetof(StoreFixtureTrigger, target));
  AddField(plain, "_positionOverrideOffset", vector, offsetof(StoreFixtureTrigger, offset));
  AddField(plain, "_isInteractable", bool_class, offsetof(StoreFixtureTrigger, interactable));
  AddField(plain, "<DescriptionOverrideText>k__BackingField", string_class,
           offsetof(StoreFixtureTrigger, description_override));
  AddField(plain, "_loader", loader, offsetof(StoreFixtureTrigger, loader));
  AddField(shop, "_smartScroller", smart, offsetof(StoreFixtureSource, smart));
  AddField(smart, "_spawnedItems", list, offsetof(StoreFixtureSmart, pool));
  AddField(bundle, "_invTooltip", widget, offsetof(StoreFixtureBundle, tooltip));
  AddField(bundle, "_scrollerController", shop, offsetof(StoreFixtureBundle, owner));
  AddField(smart, "_regeneratingContent", bool_class, offsetof(StoreFixtureSmart, regenerating));
  AddField(smart, "_spawnerCoroutine", object_class, offsetof(StoreFixtureSmart, spawning));
  AddField(smart, "_dataHeldWhilstInitializing", object_class, offsetof(StoreFixtureSmart, initializing));
  Require(store_game::Members().Resolve() == (mode != "store-fields-mismatch"),
          "actual store schema rejects a same-sized foreign override struct");
  if (mode == "store-fields-mismatch")
    return;

  InstallStoreResearchCatalogFixture();
  auto& artifact_base  = Define("Fixture", "MonoSingleton`1", IL2CPP_TYPE_CLASS, &object_class);
  auto& artifact_hall  = Define("Digit.Prime.ArtifactHall", "ArtifactHallManager", IL2CPP_TYPE_CLASS, &artifact_base);
  auto& artifact       = Define("Digit.Prime.ArtifactHall", "Artifact", IL2CPP_TYPE_CLASS, &object_class);
  auto& artifact_index = Define("Fixture", "ArtifactResourceDictionary", IL2CPP_TYPE_CLASS, &object_class);
  store_test_artifacts.base              = &artifact_base.klass;
  store_test_artifacts.hall.header.klass = &artifact_hall.klass;
  store_test_artifacts.hall.index        = &store_test_artifacts.index;
  store_test_artifacts.index.klass       = &artifact_index.klass;
  store_test_artifacts.artifact.klass    = &artifact.klass;
  AddField(artifact_base, "s_initialized", bool_class, 0, true);
  AddField(artifact_base, "s_instance", artifact_hall, 0, true);
  AddField(artifact_hall, "_artifactsByResourceId", artifact_index, offsetof(StoreTestArtifactCatalog::Hall, index));
  AddMethod(
      artifact_index, "TryGetValue",
      reinterpret_cast<void*>(+[](Il2CppObject* self, int64_t resource, StoreArtifact*& value, const MethodInfo*) {
        const auto rooted = [](Il2CppObject* object) {
          return std::ranges::any_of(warp_roots, [object](const auto& root) { return root.second == object; });
        };
        Require(self == &store_test_artifacts.index && rooted(self) && rooted(&store_test_artifacts.hall.header),
                "artifact lookup roots the existing Hall and concrete dictionary before its native call");
        ++store_test_artifacts.lookups;
        store_test_artifacts.seen_resource = resource;
        value = store_test_artifacts.found ? reinterpret_cast<StoreArtifact*>(&store_test_artifacts.artifact) : nullptr;
        return value != nullptr;
      }),
      T(bool_class), {T(long_class), Ref(artifact)});
  static bool called_instance_getter = false;
  const auto& instance_getter =
      AddMethod(artifact_base, "get_Instance", reinterpret_cast<void*>(+[](const MethodInfo*) -> Il2CppObject* {
                  called_instance_getter = true;
                  return nullptr;
                }),
                T(artifact_hall), {}, METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddProperty(artifact_base, "Instance", &instance_getter);
  (void)StoreArtifactHall::Class::Get<"Instance", StoreArtifactHall*>();
  Require(called_instance_getter, "the fixture observes the creating getter through the native property");
  called_instance_getter         = false;
  store_test_plain.header.klass  = &plain.klass;
  store_test_action.header.klass = &action.klass;
  store_test_widget.header.klass = store_test_donor.header.klass = &widget.klass;
  store_test_item.klass = store_test_other_item.klass = &item.klass;
  store_test_spec.klass                               = &spec.klass;
  store_test_manager.klass                            = &manager.klass;
  store_test_loader.klass                             = &loader.klass;
  store_test_search.klass = store_test_locale.klass = &locale.klass;
  store_test_settings.klass                         = &settings.klass;
  store_test_object.klass                           = &game_object_class.klass;
  store_test_source.header.klass                    = &source.klass;
  store_test_context.klass                          = &context.klass;
  store_test_rect.klass                             = &transform.klass;
  store_test_smart.header.klass                     = &smart.klass;
  store_test_pool.klass = store_test_soft.klass = &list.klass;
  store_test_currencies.klass                   = &currencies.klass;
  store_test_source.smart                       = reinterpret_cast<StoreSmartScroller*>(&store_test_smart);
  store_test_smart.pool                         = reinterpret_cast<il2cpp::List<unity::Transform*>*>(&store_test_pool);
  store_test_widget.item                        = reinterpret_cast<InventoryItem*>(&store_test_item);
  store_test_widget.trigger                     = reinterpret_cast<StoreTooltipTrigger*>(&store_test_plain);
  store_test_plain.loader                       = reinterpret_cast<StoreTooltipLoader*>(&store_test_loader);
  store_test_donor.action                       = reinterpret_cast<StoreTooltipAction*>(&store_test_action);
  store_test_donor.search                       = reinterpret_cast<StoreActionLocale*>(&store_test_search);
  store_test_donor.locale                       = reinterpret_cast<StoreActionLocale*>(&store_test_locale);
  store_test_donor.settings                     = reinterpret_cast<StoreActionLocales*>(&store_test_settings);
  store_test_templates.header.klass             = &templates.klass;
  store_test_templates.items[0]                 = &store_test_widget.header;
  store_test_templates.items[1]                 = &store_test_donor.header;

  AddMethod(widget, "get_Context", reinterpret_cast<void*>(&StoreTestContext), T(item), {});
  AddMethod(widget, "GetComponent", reinterpret_cast<void*>(&StoreTestPlain), T(plain), {T(type_class)});
  AddMethod(widget, "get_gameObject", reinterpret_cast<void*>(&StoreTestGameObject), T(game_object_class), {});
  // Replace this mode's existing fake Type overload, rather than adding an
  // impossible overload distinguished only by its return type.
  for (auto* method : game_object_class.methods)
    if (std::string_view(method->name) == "GetComponent" && method->parameters_count == 1) {
      auto* mutable_method                 = const_cast<MethodInfo*>(method);
      mutable_method->methodPointer        = reinterpret_cast<Il2CppMethodPointer>(&StoreTestAction);
      mutable_method->virtualMethodPointer = mutable_method->methodPointer;
      mutable_method->return_type          = T(action);
    }
  AddMethod(game_object_class, "AddComponent", reinterpret_cast<void*>(&StoreTestAddAction), T(action),
            {T(type_class)});
  AddMethod(plain, "get_enabled", reinterpret_cast<void*>(&StoreTestEnabled), T(bool_class), {});
  AddMethod(plain, "get_Description", reinterpret_cast<void*>(&StoreTestGetDescription), T(warp_locale_class), {});
  AddMethod(locale_utilities, "Localize", reinterpret_cast<void*>(&StoreTestLocalize), T(string_class),
            {T(warp_locale_class), T(bool_class), T(bool_class)}, METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddMethod(behaviour, "set_enabled", reinterpret_cast<void*>(&StoreTestSetEnabled), T(void_class), {T(bool_class)});
  AddMethod(item, "get_ResourceSpec", reinterpret_cast<void*>(&StoreTestSpec), T(spec), {});
  AddMethod(item, "get_ItemType", reinterpret_cast<void*>(&StoreTestItemType), T(int_class), {});
  AddMethod(spec, "get_Id", reinterpret_cast<void*>(&StoreTestResource),
            mode == "store-research-bad-id" ? T(int_class) : T(long_class), {});
  AddMethod(spec, "get_Subtype", reinterpret_cast<void*>(&StoreTestResourceSubtype), T(int_class), {});
  AddMethod(hub, "get_ResearchManager", reinterpret_cast<void*>(&StoreTestResearch), T(manager), {},
            METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddMethod(manager, "IsResourceRequiredByVisibleResearches", reinterpret_cast<void*>(&StoreTestEligible),
            T(bool_class), {T(long_class), T(int_class)});
  AddMethod(widget, "UpdateTooltipDescription", reinterpret_cast<void*>(&StoreTestDescription), T(void_class), {});
  AddMethod(widget, "SetupActionTooltipTrigger", reinterpret_cast<void*>(&StoreTestSetup), T(void_class), {});
  AddMethod(source, "get_AllianceGamesContext", reinterpret_cast<void*>(&StoreTestStoreContext), T(context), {});
  AddMethod(context, "get_IsShopViewActive", reinterpret_cast<void*>(&StoreTestShopActive), T(bool_class), {});
  AddMethod(context, "get_IsFetchingBundlesInProgress", reinterpret_cast<void*>(&StoreTestFetching), T(bool_class), {});
  AddMethod(context, "get_BundlesCount", reinterpret_cast<void*>(&StoreTestBundleCount), T(int_class), {});
  AddMethod(context, "UpdateStoreCurrency", reinterpret_cast<void*>(&StoreTestCurrency), T(void_class), {});
  AddMethod(context, "get_StoreCurrency", reinterpret_cast<void*>(&StoreTestCurrencies), T(currencies), {});
  AddMethod(currencies, "get_SoftResources", reinterpret_cast<void*>(&StoreTestSoft), T(list), {});
  AddMethod(smart, "get_VisibleItemsCount", reinterpret_cast<void*>(&StoreTestVisible), T(int_class), {});
  store_test_position_box.header.klass = &vector.klass;
  extra_value_box                      = &store_test_position_box.header;
  extra_value_payload                  = &store_test_position_box.value;
  store_test_position_method =
      &AddMethod(smart, "get_NormalizedPosition", reinterpret_cast<void*>(&StoreTestNormalized), T(vector), {});
  store_test_notify_method = &AddMethod(smart, "OnValueChangedCallback", reinterpret_cast<void*>(&StoreTestNotify),
                                        T(void_class), {T(vector)});
  const_cast<MethodInfo*>(store_test_position_method)->invoker_method = &WarpInvokerSentinel;
  const_cast<MethodInfo*>(store_test_notify_method)->invoker_method   = &WarpInvokerSentinel;
  tow_runtime_invoke_override                                         = &StoreTestInvoke;
  AddMethod(smart, "get_ScrollPosition", reinterpret_cast<void*>(&StoreTestPosition), T(float_class), {});
  AddMethod(list, "get_Count", reinterpret_cast<void*>(&StoreTestPoolCount), T(int_class), {});
  AddMethod(list, "get_Item", reinterpret_cast<void*>(&StoreTestPoolItem), T(transform), {T(int_class)});
  AddMethod(transform, "GetComponentInChildren", reinterpret_cast<void*>(&StoreTestPoolTooltip), T(widget),
            {T(type_class), T(bool_class)});
  AddMethod(resources, "FindObjectsOfTypeAll", reinterpret_cast<void*>(&StoreTestTemplates), T(templates),
            {T(type_class)}, METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);

  const auto        before  = warp_roots.size();
  auto*             view    = reinterpret_cast<AllianceStoreScroller*>(&store_test_source);
  auto*             tooltip = reinterpret_cast<StoreInventoryTooltip*>(&store_test_widget);
  StoreDonor        donor   = reinterpret_cast<StoreInventoryTooltip*>(&store_test_donor);
  store_game::Roots roots;
  QueueStore(view, true);
  if (mode == "store-research-bad-id") {
    Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Unavailable && store_test_adds == 0
                && store_test_plain.enabled && !store_test_widget.action,
            "unavailable resource identity is not false eligibility or an authorization to mutate");
    alliance_store_work.source.Reset();
    return;
  }
  store_test_eligible                          = false;
  const auto research_calls_before_collectible = store_test_eligibility_calls;
  store_test_resource_subtype                  = static_cast<int32_t>(store_game::RewardResourceSubtype::CosmeticShard);
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Unchanged
              && !store_test_plain.description_override && !store_test_widget.action
              && store_test_eligibility_calls == research_calls_before_collectible,
          "a collectible shard bypasses the research button and negative notice");
  store_test_resource_subtype = static_cast<int32_t>(store_game::RewardResourceSubtype::Material);
  store_test_cost.resource    = 1;
  {
    store_game::ResearchChecks checks{alliance_research_index};
    const auto                 before = store_test_eligibility_calls;
    Require(ReconcileStoreTooltip(tooltip, donor, roots, checks) == ResearchUpdate::Unchanged
                && ReconcileStoreTooltip(tooltip, donor, roots, checks) == ResearchUpdate::Unchanged
                && !store_test_plain.description_override && !store_test_widget.action
                && store_test_eligibility_calls == before + 1,
            "unrelated materials stay plain and duplicate offers share one native search per pass");
  }
  Require(!called_instance_getter, "a passive material lookup never calls the creating Artifact Hall getter");
  const auto artifact_roots_before = warp_roots.size();
  store_test_artifacts.initialized = true;
  for (const bool found : {true, false}) {
    store_test_artifacts.found = found;
    const auto        lookups  = store_test_artifacts.lookups;
    store_game::Roots artifact_roots;
    const auto        identity = store_game::IdentifyReward(
        artifact_roots.Keep(reinterpret_cast<InventoryItem*>(&store_test_item)), artifact_roots);
    Require(
        artifact_roots.healthy && identity.resource_id == store_test_research_resource
            && identity.resource_subtype == store_game::RewardResourceSubtype::Material
            && store_test_artifacts.lookups == lookups + 1 && store_test_artifacts.seen_resource == 9007199254740993LL
            && identity.artifact == (found ? reinterpret_cast<StoreArtifact*>(&store_test_artifacts.artifact) : nullptr)
            && !called_instance_getter,
        "IdentifyReward dispatches on the concrete artifact dictionary with an exact Int64 key and no creation");
    Require(!found
                || std::ranges::any_of(warp_roots,
                                       [](const auto& root) { return root.second == &store_test_artifacts.artifact; }),
            "a found artifact remains rooted for its progress reader");
  }
  store_test_artifacts.initialized = false;
  Require(warp_roots.size() == artifact_roots_before, "artifact reward identity releases all temporary roots");
  store_test_cost.resource       = store_test_research_resource;
  store_test_research_data.trees = &store_test_reloaded_trees;
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Annotated && !store_test_added
              && !store_test_widget.action && store_test_plain.enabled
              && il2cpp::ToUtf8(store_test_plain.description_override) == "No Available Research",
          "a replaced catalog confirms research use and annotates an unavailable material without adding an action");
  Config::Get().ui.show_alliance_games_research = false;
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Restored
              && !store_test_plain.description_override && !store_test_widget.action && !store_test_adds,
          "a notice-only tooltip restores without needing an action owner");
  Config::Get().ui.show_alliance_games_research = true;
  store_test_eligible                           = true;
  {
    const auto before_reads = store_test_template_reads;
    StoreDonor missing;
    store_test_donor_available = false;
    Require(ReconcileStoreTooltip(tooltip, missing, roots) == ResearchUpdate::Unavailable
                && ReconcileStoreTooltip(tooltip, missing, roots) == ResearchUpdate::Unavailable
                && store_test_template_reads == before_reads + 1 && !store_test_adds,
            "an unavailable native template costs one lookup across a store pass");
    store_test_donor_available = true;
    store_game::Roots retry, warm, stale;
    Require(StoreTemplate(retry) == *donor && StoreTemplate(warm) == *donor
                && store_test_template_reads == before_reads + 2,
            "a new pass can recover and later passes reuse the live native template");
    auto* search = std::exchange(store_test_donor.search, nullptr);
    Require(!StoreTemplate(stale) && store_test_template_reads == before_reads + 3
                && !alliance_store_work.native_template,
            "a pooled template that lost its search action is forgotten");
    store_test_donor.search = search;
  }
  warp_root_failure                             = true;
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Unavailable && !store_test_adds,
          "failed strong custody prevents all component changes");
  warp_root_failure = false;
  weak_root_refusal = [](Il2CppObject* object) { return object == &store_test_source.header; };
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Unavailable && store_test_plain.enabled
              && !store_test_added && !store_test_widget.action,
          "failed store custody prevents creation of a replacement without a release owner");
  weak_root_refusal = nullptr;
  auto expired      = std::make_shared<OwnedStoreTooltip>();
  alliance_store_tooltips.insert(alliance_store_tooltips.begin(), expired);
  store_test_on_setup = [&] { AllianceStoreScroller_OnDidBindCanvasContext_Hook([](AllianceStoreScroller*) {}, view); };
  const auto first    = ReconcileStoreTooltip(tooltip, donor, roots);
  if (first != ResearchUpdate::Upgraded) {
    std::cerr << "store first=" << static_cast<int>(first) << " adds=" << store_test_adds
              << " resource=" << store_test_seen_resource << "\n";
    for (auto& error : errors)
      std::cerr << error << "\n";
  }
  Require(first == ResearchUpdate::Upgraded && store_test_adds == 1 && store_test_seen_resource == 9007199254740993LL
              && !store_test_plain.enabled && store_test_action.enabled,
          "actual typed consumer upgrades once with exact Int64 resource identity and native eligibility");
  {
    const auto before_reads = store_test_template_reads;
    store_game::Roots cold, warm;
    Require(StoreTemplate(cold) == *donor && StoreTemplate(warm) == *donor
                && store_test_template_reads == before_reads + 1,
            "discovery skips our upgraded card and reuses the following native template");
  }
  store_test_eligibility_throws = true;
  Require(
      ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Unavailable && !store_test_widget.action
          && store_test_widget.trigger == reinterpret_cast<StoreTooltipTrigger*>(&store_test_plain)
          && store_test_plain.enabled && !store_test_action.enabled && !store_test_plain.description_override,
      "failed eligibility restores the plain tooltip without keeping a stale action or publishing a negative notice");
  store_test_eligibility_throws = false;
  store_test_eligible           = false;
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Annotated && !store_test_widget.action
              && store_test_widget.trigger == reinterpret_cast<StoreTooltipTrigger*>(&store_test_plain)
              && store_test_plain.enabled && !store_test_action.enabled && !store_test_widget.search
              && il2cpp::ToUtf8(store_test_plain.description_override) == "No Available Research",
          "confirmed ineligible reuse restores the plain wrapper and explains its lack of research");
  store_test_eligible = true;
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Upgraded && store_test_adds == 1
              && !store_test_action.description_override,
          "eligible pooled reuse clears the notice before copying appearance to its single native action");
  store_test_setup_throws = true;
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Failed && !store_test_widget.action
              && store_test_plain.enabled && !store_test_action.enabled && !store_test_widget.search,
          "native setup failure rolls back the complete original plain wrapper");
  store_test_setup_throws = false;
  store_test_rebind       = true;
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Failed && !store_test_widget.action
              && store_test_plain.enabled && !store_test_action.enabled,
          "context replacement during native setup cannot publish the former material action");
  store_test_rebind      = false;
  store_test_widget.item = reinterpret_cast<InventoryItem*>(&store_test_item);
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Upgraded,
          "rebinding recovers after rollback");
  store_test_on_eligibility = [&] {
    AllianceStoreScroller_OnAboutToReleaseCanvasContext_Hook([](AllianceStoreScroller*) {}, view);
  };
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Unavailable && !store_test_widget.action
              && store_test_plain.enabled,
          "store release during eligibility cancels the old operation and restores the native tooltip");
  QueueStore(view, true);
  store_test_on_setup = [&] {
    AllianceStoreScroller_OnAboutToReleaseCanvasContext_Hook([](AllianceStoreScroller*) {}, view);
  };
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Failed && !store_test_widget.action
              && !store_test_action.enabled && store_test_plain.enabled,
          "store release during setup cannot publish stale action state");
  QueueStore(view, true);
  store_test_on_enable = [&] {
    AllianceStoreScroller_OnAboutToReleaseCanvasContext_Hook([](AllianceStoreScroller*) {}, view);
  };
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Failed && !store_test_widget.action
              && !store_test_action.enabled && store_test_plain.enabled,
          "store release during final enable revokes publication even for the same item");
  QueueStore(view, true);
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Upgraded, "restore after cancelled enable");
  StoreFixtureTrigger foreign{};
  foreign.header.klass      = &action.klass;
  store_test_widget.trigger = reinterpret_cast<StoreTooltipTrigger*>(&foreign);
  store_test_widget.action  = reinterpret_cast<StoreTooltipAction*>(&foreign);
  auto owned                = OwnedTooltip(tooltip);
  Require(owned && RestoreStoreTooltip(*owned)
              && store_test_widget.trigger == reinterpret_cast<StoreTooltipTrigger*>(&foreign)
              && store_test_widget.action == reinterpret_cast<StoreTooltipAction*>(&foreign) && foreign.enabled,
          "cleanup preserves a replacement native action owner");
  store_test_widget.trigger = reinterpret_cast<StoreTooltipTrigger*>(&store_test_plain);
  store_test_widget.action  = nullptr;
  store_test_plain.enabled  = true;
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Upgraded,
          "native baseline can be rebound again");
  StoreFixtureBundle card{};
  card.header.klass = &bundle.klass;
  card.tooltip      = tooltip;
  card.owner        = reinterpret_cast<ShopListScrollerViewController*>(view);
  BundleDataWidget_OnAboutToReleaseContext_Hook([](BundleDataWidget*) { ++store_test_original_releases; },
                                                reinterpret_cast<BundleDataWidget*>(&card));
  Require(store_test_original_releases == 1 && !store_test_widget.action && store_test_plain.enabled,
          "actual card release restores native behavior before forwarding exactly once");

  // Late native card bind after an earlier store pass must schedule a fresh
  // reconciliation, with the owner observed only after original bind returns.
  alliance_store_work.pending = false;
  card.owner                  = nullptr;
  BundleDataWidget_OnDidBindContext_Hook(
      [&](BundleDataWidget*) { card.owner = reinterpret_cast<ShopListScrollerViewController*>(view); },
      reinterpret_cast<BundleDataWidget*>(&card));
  Require(alliance_store_work.pending, "actual post-bind hook schedules late/recycled store cards");
  store_test_position_box.header.klass = &vec3_class.klass;
  Require(!store_game::NormalizedPosition(reinterpret_cast<StoreSmartScroller*>(&store_test_smart)),
          "foreign position box is unavailable, never a guessed scroll coordinate");
  store_test_position_box.header.klass = &vector.klass;
  store_test_smart.spawning            = reinterpret_cast<il2cpp::Object*>(&store_test_context);
  alliance_store_work.due              = Clock::time_point{};
  AllianceStoreFrame();
  Require(!store_test_notifications && !store_test_currency && alliance_store_work.pending,
          "live native spawner postpones all settled layout and currency work");
  store_test_smart.spawning = nullptr;
  alliance_store_work.due   = Clock::time_point{};
  AllianceStoreFrame();
  Require(store_test_notifications == 1, "actual settled frame delivers exactly one same-position native notification");
  Require(store_test_currency == 1 && !alliance_store_work.pending,
          "actual frame calls native currency discovery once after bundle readiness");
  AllianceStoreFrame();
  Require(store_test_currency == 1, "idle frame makes no repeated currency or scene calls");
  QueueStore(view, true);
  store_test_release_on_notification = true;
  alliance_store_work.due            = Clock::time_point{};
  AllianceStoreFrame();
  Require(!alliance_store_work.source && store_test_currency == 1,
          "source release inside scroll notification prevents subsequent stale binding/currency work");
  QueueStore(view, true);
  store_test_release_at_context = store_test_context_reads + 2;
  alliance_store_work.due       = Clock::time_point{};
  AllianceStoreFrame();
  Require(store_test_currency == 1 && !alliance_store_work.source,
          "release during final context retrieval cannot refresh the retired currency context");
  store_test_release_at_context = 0;
  store_test_fetching           = true;
  QueueStore(view, true);
  alliance_store_work.due = Clock::time_point{};
  AllianceStoreFrame();
  Require(store_test_currency == 1, "loading bundle data cannot authorize premature currency replacement");
  QueueStore(view, true);
  AllianceStoreScroller_OnAboutToReleaseCanvasContext_Hook([](AllianceStoreScroller*) {}, view);
  alliance_store_work.due = Clock::time_point{};
  AllianceStoreFrame();
  Require(store_test_currency == 1 && !alliance_store_work.source,
          "actual source release cancels pending work before native release");

  // A preference edit must reach already-bound cards without a card rebind,
  // donor acquisition, eligibility read, active store, or pending store event.
  auto& research = Config::Get().ui.show_alliance_games_research;
  Require(research && Config::Get().patches.alliancegamesstorehooks,
          "research visibility and its independent compatibility hook both start enabled");
  StoreFixtureSource ordinary{};
  ordinary.header.klass = &shop.klass;
  auto* ordinary_list   = reinterpret_cast<ShopListScrollerViewController*>(&ordinary);
  auto* offer           = reinterpret_cast<BundleDataWidget*>(&card);
  auto  visible         = [&](ShopListScrollerViewController* owner) { return owner == ordinary_list; };
  auto  bind            = [&] {
    BundleDataWidget_OnDidBindContext_Hook([&](BundleDataWidget*) { card.owner = ordinary_list; }, offer);
  };
  auto release = [&] { BundleDataWidget_OnAboutToReleaseContext_Hook([](BundleDataWidget*) {}, offer); };
  bind();
  RefreshShopResearch(SectionID::Shop_Refining_List, visible);
  RefreshShopResearch(SectionID::Shop_MainFactions, [](auto*) { return false; });
  Require(!store_test_widget.action, "refinery and hidden shop cards keep their native tooltip");
  store_test_donor_available = false;
  RefreshShopResearch(SectionID::Shop_MainFactions, visible);
  Require(!store_test_widget.action, "a cold shop waits for a native research template");
  store_test_donor_available = true;
  RefreshShopResearch(SectionID::Shop_MainFactions, visible);
  Require(store_test_widget.action && owned->store.Get() == ordinary_list && !alliance_store_work.source
              && store_test_currency == 1,
          "the Faction reward gains research without an Alliance Games source or currency change");
  const auto settled_calls = store_test_eligibility_calls;
  RefreshShopResearch(SectionID::Shop_MainFactions, visible);
  Require(settled_calls == store_test_eligibility_calls, "settled shop cards do not poll research");
  research = false;
  AllianceStoreFrame();
  Require(!store_test_widget.action && store_test_plain.enabled, "live off restores the ordinary shop reward");
  research                             = true;
  alliance_store_work.research_enabled = true;
  for (auto section : {SectionID::Shop_Holodeck, SectionID::Shop_AllianceChests, SectionID::Shop_List,
                       SectionID::Shop_Bundle_List, SectionID::Shop_Search}) {
    RefreshShopResearch(section, visible);
    Require(store_test_widget.action, "an already-bound reward follows the supported shop section");
  }
  warp_root_failure = true;
  RefreshShopResearch(SectionID::Shop_Showcase, visible);
  Require(store_test_widget.action && owned->bound, "lost custody defers restoration on shop exit");
  warp_root_failure = false;
  BundleDataWidget_RefreshBundle_Hook([](BundleDataWidget*, Bundle*) {}, offer, nullptr);
  RefreshShopResearch(SectionID::Shop_Showcase, visible);
  Require(!store_test_widget.action && store_test_plain.enabled && !owned->restore_pending,
          "a refresh between passes preserves the pending restore outside the shop");
  store_test_on_eligibility = [&] { card.owner = nullptr; };
  RefreshShopResearch(SectionID::Shop_MainFactions, visible);
  Require(!store_test_widget.action, "a recycled owner cannot publish a stale research action");
  bind();
  store_test_on_setup = [&] {
    release();
    bind();
  };
  RefreshShopResearch(SectionID::Shop_MainFactions, visible);
  Require(!store_test_widget.action, "same-item rebind during setup invalidates the first binding");
  RefreshShopResearch(SectionID::Shop_MainFactions, visible);
  Require(store_test_widget.action, "the new card binding can recover after cancellation");
  release();
  Require(!store_test_widget.action && store_test_plain.enabled && shop_research_cards.empty(),
          "card release retires ordinary shop observations and restores the native tooltip");
  store_test_fetching = false;
  QueueStore(view, false);
  const auto research_native_search   = store_test_widget.search;
  const auto research_native_locale   = store_test_widget.locale;
  const auto research_native_settings = store_test_widget.settings;
  const auto research_native_enabled  = store_test_plain.enabled;
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Upgraded,
          "live preference fixture starts with the actual owned research action");
  alliance_store_work.pending = alliance_store_work.currency = alliance_store_work.layout = false;
  alliance_store_work.due = Clock::now() + std::chrono::hours(1);
  store_test_shop_active = store_test_donor_available = false;
  store_test_eligibility_throws                       = true;
  const auto eligibility_before_off                   = store_test_eligibility_calls;
  research                                            = false;
  warp_root_failure                                   = true;
  AllianceStoreFrame();
  Require(alliance_store_work.research_pending && owned->bound && store_test_widget.action,
          "unavailable restoration custody retains live-off work for a bounded retry");
  warp_root_failure                = false;
  alliance_store_work.research_due = {};
  alliance_store_tooltips.insert(alliance_store_tooltips.begin(), std::make_shared<OwnedStoreTooltip>());
  store_test_on_description = [&] {
    AllianceStoreScroller_OnDidBindCanvasContext_Hook([](AllianceStoreScroller*) {}, view);
  };
  AllianceStoreFrame();
  Require(!alliance_store_work.research_pending && !owned->bound && !store_test_widget.action
              && store_test_widget.trigger == reinterpret_cast<StoreTooltipTrigger*>(&store_test_plain)
              && store_test_widget.search == research_native_search
              && store_test_widget.locale == research_native_locale
              && store_test_widget.settings == research_native_settings
              && store_test_plain.enabled == research_native_enabled && !store_test_action.enabled
              && store_test_eligibility_calls == eligibility_before_off,
          "idle live-off restores complete native tooltip state while inactive and prunes safely through reentry");
  StoreDonor missing_donor;
  const auto             adds_before_off = store_test_adds, setups_before_off = store_test_setups;
  Require(ReconcileStoreTooltip(tooltip, missing_donor, roots) == ResearchUpdate::Unchanged
              && store_test_eligibility_calls == eligibility_before_off && store_test_adds == adds_before_off
              && store_test_setups == setups_before_off,
          "disabled research neither acquires an absent donor nor reads throwing eligibility or creates actions");

  // The current visible pool, not a manually invoked reconciliation, proves
  // enabling the setting can recover without reopening or regenerating cards.
  alliance_store_work.pending = alliance_store_work.currency = alliance_store_work.layout = false;
  store_test_eligibility_throws                                                           = false;
  store_test_donor_available                                                              = true;
  store_test_pool_count                                                                   = 1;
  research                                                                                = true;
  AllianceStoreFrame();
  Require(alliance_store_work.research_pending && !store_test_widget.action,
          "live-on remains pending while Settings obscures the current store");
  store_test_shop_active           = true;
  store_test_smart.pool            = nullptr;
  alliance_store_work.research_due = {};
  AllianceStoreFrame();
  Require(alliance_store_work.research_pending && !store_test_widget.action,
          "a missing native pool cannot consume the live-on preference change");
  store_test_smart.pool            = reinterpret_cast<il2cpp::List<unity::Transform*>*>(&store_test_pool);
  store_test_smart.spawning        = reinterpret_cast<il2cpp::Object*>(&store_test_context);
  alliance_store_work.research_due = {};
  AllianceStoreFrame();
  Require(alliance_store_work.research_pending && !store_test_widget.action,
          "live-on waits through native asynchronous card spawning");
  store_test_smart.spawning        = nullptr;
  alliance_store_work.research_due = {};
  const auto pool_before_on = store_test_pool_reads, currency_before_on = store_test_currency,
             notifications_before_on = store_test_notifications;
  store_test_donor_available         = false;
  AllianceStoreFrame();
  Require(alliance_store_work.research_pending && !store_test_widget.action
              && store_test_pool_reads == pool_before_on + 1,
          "a temporarily unavailable donor does not consume the live-on preference");
  store_test_donor_available       = true;
  alliance_store_work.research_due = {};
  AllianceStoreFrame();
  Require(!alliance_store_work.research_pending && store_test_pool_reads == pool_before_on + 2 && owned->bound
              && store_test_widget.action == reinterpret_cast<StoreTooltipAction*>(&store_test_action)
              && store_test_action.enabled && !store_test_plain.enabled && store_test_adds == 1,
          "live-on reconciles the existing pooled card and reuses its single owned native action");
  Require(store_test_currency == currency_before_on && store_test_notifications == notifications_before_on,
          "research-only live reconciliation does not fabricate currency or layout refreshes");
  const auto setups_after_on = store_test_setups;
  AllianceStoreFrame();
  Require(store_test_pool_reads == pool_before_on + 2 && store_test_setups == setups_after_on,
          "an acknowledged live-on preference performs no repeated idle reconciliation");

  research = false;
  AllianceStoreFrame();
  research                             = true;
  store_test_donor_available           = false;
  const auto pool_before_missing_donor = store_test_pool_reads;
  for (int attempt = 0; attempt < 4; ++attempt) {
    alliance_store_work.research_due = {};
    AllianceStoreFrame();
    Require(alliance_store_work.research_pending == (attempt < 3),
            "unavailable live-on reconciliation has a finite four-pass budget");
  }
  alliance_store_work.research_due = {};
  AllianceStoreFrame();
  Require(store_test_pool_reads == pool_before_missing_donor + 4 && !store_test_widget.action,
          "a permanently missing donor cannot trigger repeated idle pool scans");
  QueueStore(view, false);
  alliance_store_work.due = {};
  AllianceStoreFrame();
  Require(alliance_store_work.research_pending && !store_test_widget.action,
          "an ordinary bind with no donor schedules a research-only retry");
  const auto waiting_reads = store_test_pool_reads;
  alliance_store_work.research_due = {};
  AllianceStoreFrame();
  Require(alliance_store_work.research_pending && store_test_pool_reads == waiting_reads,
          "a template-only retry does not walk the pool again while the donor is still absent");
  store_test_donor_available       = true;
  alliance_store_work.research_due = {};
  AllianceStoreFrame();
  Require(!alliance_store_work.research_pending && owned->bound && store_test_widget.action
              && store_test_currency == currency_before_on && store_test_notifications == notifications_before_on,
          "a late donor upgrades the current pool without rebinding or refreshing currency and layout");
  research = false;
  AllianceStoreFrame();
  research = true;
  AllianceStoreFrame();
  Require(!alliance_store_work.research_pending && owned->bound && store_test_widget.action && store_test_adds == 1,
          "a later preference change can recover after the bounded discovery budget is exhausted");

  research                                     = false;
  store_test_donor_available                   = false;
  store_test_eligibility_throws                = true;
  const auto eligibility_before_disabled_store = store_test_eligibility_calls;
  QueueStore(view, true);
  alliance_store_work.due = {};
  AllianceStoreFrame();
  Require(!owned->bound && !store_test_widget.action && store_test_plain.enabled && !store_test_action.enabled
              && store_test_eligibility_calls == eligibility_before_disabled_store
              && store_test_currency == currency_before_on + 1
              && store_test_notifications == notifications_before_on + 1 && !alliance_store_work.pending
              && Config::Get().patches.alliancegamesstorehooks,
          "disabled research preserves native same-position layout and bundle-derived currency recovery");
  store_test_eligibility_throws = false;
  store_test_donor_available    = true;

  research                  = true;
  store_test_on_eligibility = [&] { research = false; };
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Unavailable && !owned->bound
              && !store_test_widget.action && store_test_plain.enabled && !store_test_action.enabled,
          "policy-off during eligibility refuses before research publication");
  research            = true;
  store_test_on_setup = [&] { research = false; };
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Failed && !owned->bound
              && !store_test_widget.action && store_test_plain.enabled && !store_test_action.enabled,
          "policy-off during native setup rolls back the owned action");
  research             = true;
  store_test_on_enable = [&] { research = false; };
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Failed && !owned->bound
              && !store_test_widget.action && store_test_plain.enabled && !store_test_action.enabled
              && store_test_adds == 1,
          "policy-off during final enable revokes publication without adding another action");

  // Exercise the displayed plain-tooltip body, including native composite text,
  // rather than treating a false eligibility result as an empty description.
  research                              = true;
  store_test_eligible                   = false;
  store_test_regenerate_description     = true;
  store_test_native_override            = il2cpp::NewString("Material description\nMaximum reached");
  store_test_plain.description_override = store_test_native_override;
  const auto description_bits           = store_test_plain.show_description;
  const auto adds_before_notice = store_test_adds, setups_before_notice = store_test_setups;
  auto       notice_text = [&] { return il2cpp::ToUtf8(store_test_plain.description_override); };
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Annotated
              && notice_text() == "Material description\nMaximum reached\n\nNo Available Research"
              && !store_test_widget.action && store_test_plain.enabled && store_test_adds == adds_before_notice
              && store_test_setups == setups_before_notice,
          "confirmed no research preserves native material and maximum text without creating a fake action");
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Annotated
              && notice_text() == "Material description\nMaximum reached\n\nNo Available Research",
          "repeated card reconciliation appends exactly one research status");

  // Native resource notifications can refresh a bound tooltip without causing
  // any shop/card lifecycle event. Repair only the affected owned notice.
  alliance_store_work.pending = alliance_store_work.currency = alliance_store_work.layout = false;
  alliance_store_work.research_pending                                                    = false;
  alliance_store_work.research_enabled                                                    = true;
  alliance_store_work.notice_due                                                          = {};
  store_test_native_override = il2cpp::NewString("Updated native resource text");
  StoreTestDescription(&store_test_widget, nullptr);
  const auto eligibility_before_native_refresh = store_test_eligibility_calls;
  const auto localize_before_native_refresh    = store_test_localize_calls;
  const auto pool_before_native_refresh        = store_test_pool_reads;
  const auto currency_before_native_refresh    = store_test_currency;
  const auto layout_before_native_refresh      = store_test_notifications;
  AllianceStoreFrame();
  Require(notice_text() == "Updated native resource text\n\nNo Available Research"
              && store_test_eligibility_calls == eligibility_before_native_refresh + 1
              && store_test_localize_calls == localize_before_native_refresh
              && store_test_pool_reads == pool_before_native_refresh
              && store_test_currency == currency_before_native_refresh
              && store_test_notifications == layout_before_native_refresh && !alliance_store_work.pending,
          "an idle native tooltip refresh recovers its notice from fresh text without scanning cards or refreshing the "
          "store");
  alliance_store_work.notice_due = {};
  AllianceStoreFrame();
  Require(store_test_eligibility_calls == eligibility_before_native_refresh + 1
              && store_test_localize_calls == localize_before_native_refresh
              && store_test_pool_reads == pool_before_native_refresh
              && store_test_currency == currency_before_native_refresh
              && store_test_notifications == layout_before_native_refresh,
          "an unchanged owned notice performs no repeated eligibility, localization, pool or currency work");
  store_test_native_override = il2cpp::NewString("Refresh while store obscured");
  StoreTestDescription(&store_test_widget, nullptr);
  store_test_shop_active         = false;
  alliance_store_work.notice_due = {};
  AllianceStoreFrame();
  Require(notice_text() == "Refresh while store obscured"
              && store_test_eligibility_calls == eligibility_before_native_refresh + 1
              && store_test_localize_calls == localize_before_native_refresh
              && store_test_pool_reads == pool_before_native_refresh,
          "idle notice repair does not reconcile an obscured store");
  store_test_shop_active         = true;
  alliance_store_work.notice_due = {};
  AllianceStoreFrame();
  Require(notice_text() == "Refresh while store obscured\n\nNo Available Research"
              && store_test_eligibility_calls == eligibility_before_native_refresh + 2
              && store_test_pool_reads == pool_before_native_refresh
              && store_test_currency == currency_before_native_refresh
              && store_test_notifications == layout_before_native_refresh,
          "notice repair resumes for the active store without triggering a full pool pass");
  store_test_eligibility_throws = true;
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Unavailable
              && store_test_plain.description_override == store_test_native_override && !store_test_widget.action,
          "an unreadable later research result removes the previous negative notice and preserves native text");
  store_test_eligibility_throws = false;

  // The regular localized-body path must retain its native locale and visibility
  // settings when the feature is disabled again.
  Il2CppObject description_context{};
  description_context.klass        = &warp_locale_class.klass;
  store_test_plain.description     = reinterpret_cast<LocaleTextContext*>(&description_context);
  store_test_plain.override_locale = false;
  store_test_native_override = store_test_plain.description_override = nullptr;
  store_test_localized_description = il2cpp::NewString("Localized material description");
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Annotated
              && notice_text() == "Localized material description\n\nNo Available Research"
              && store_test_plain.override_locale,
          "plain localized material text is retained ahead of the passive research status");
  research = false;
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Restored
              && !store_test_plain.description_override && !store_test_plain.override_locale
              && std::memcmp(&store_test_plain.show_description, &description_bits, sizeof(description_bits)) == 0
              && store_test_plain.description == reinterpret_cast<LocaleTextContext*>(&description_context),
          "disabling the research setting restores the original description, locale and visibility fields");
  research                   = true;
  store_test_localize_throws = true;
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Unavailable
              && !store_test_plain.description_override && !store_test_plain.override_locale,
          "failed native localization leaves the ordinary material tooltip unchanged");
  store_test_localize_throws       = false;
  store_test_localized_description = nullptr;
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Unavailable
              && !store_test_plain.description_override && !store_test_plain.override_locale,
          "an unreadable localized body is not replaced by a negative research status");
  store_test_localized_description = il2cpp::NewString("Localized material description");
  store_test_on_localize           = [&] { warp_root_failure = true; };
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Unavailable
              && !store_test_plain.description_override && !store_test_plain.override_locale,
          "lost custody of localized text cannot publish an unrooted status string");
  warp_root_failure      = false;
  store_test_on_localize = [&] { research = false; };
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Unavailable
              && !store_test_plain.description_override && !store_test_plain.override_locale,
          "a preference change inside localization revokes notice publication");
  research = true;

  store_test_plain.override_locale   = false;
  store_test_plain.show_description  = {false, false, false};
  const auto hidden_description_bits = store_test_plain.show_description;
  store_test_plain.description       = reinterpret_cast<LocaleTextContext*>(&description_context);
  store_test_native_override         = nullptr;
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Annotated,
          "a hidden native description can display the passive research status");
  auto* foreign_description             = il2cpp::NewString("Native replacement description");
  store_test_plain.description_override = foreign_description;
  research                              = false;
  Require(
      ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Restored
          && store_test_plain.description_override == foreign_description && !store_test_plain.override_locale
          && std::memcmp(&store_test_plain.show_description, &hidden_description_bits, sizeof(hidden_description_bits))
                 == 0,
      "cleanup preserves replacement native text while restoring the independently owned locale and visibility fields");
  research                          = true;
  store_test_plain.show_description = description_bits;
  store_test_plain.override_locale  = true;
  store_test_plain.description      = nullptr;
  store_test_native_override        = il2cpp::NewString("First material description");
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Annotated,
          "a fresh native description can acquire notice ownership after replacement");
  store_test_widget.item     = reinterpret_cast<InventoryItem*>(&store_test_other_item);
  store_test_native_override = il2cpp::NewString("Second material description");
  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Annotated
              && notice_text() == "Second material description\n\nNo Available Research",
          "pooled reuse regenerates the new material body instead of restoring the former material text");
  const auto releases_before_notice = store_test_original_releases;
  BundleDataWidget_OnAboutToReleaseContext_Hook([](BundleDataWidget*) { ++store_test_original_releases; },
                                                reinterpret_cast<BundleDataWidget*>(&card));
  Require(store_test_original_releases == releases_before_notice + 1
              && store_test_plain.description_override == store_test_native_override && !store_test_widget.action,
          "card release restores a notice-only tooltip before forwarding native release exactly once");

  Require(ReconcileStoreTooltip(tooltip, donor, roots) == ResearchUpdate::Annotated,
          "released card can show a newly confirmed research notice");
  alliance_store_work.research_enabled = true;
  alliance_store_work.pending = alliance_store_work.currency = alliance_store_work.layout = false;
  store_test_shop_active                                                                  = false;
  store_test_eligibility_throws                                                           = true;
  research                                                                                = false;
  AllianceStoreFrame();
  Require(!alliance_store_work.research_pending && store_test_plain.description_override == store_test_native_override
              && !store_test_widget.action && store_test_plain.enabled,
          "live-off restores a plain-only notice even while the store is obscured and eligibility is unreadable");
  store_test_shop_active                = true;
  store_test_eligibility_throws         = false;
  store_test_regenerate_description     = false;
  store_test_plain.description_override = nullptr;
  store_test_widget.item                = reinterpret_cast<InventoryItem*>(&store_test_item);
  research                              = true;
  AllianceStoreScroller_OnAboutToReleaseCanvasContext_Hook([](AllianceStoreScroller*) {}, view);
  tow_runtime_invoke_override = nullptr;
  extra_value_box             = nullptr;
  extra_value_payload         = nullptr;
  owned.reset();
  alliance_store_tooltips.clear();
  roots.values.clear();
  Require(warp_roots.size() == before + 2 && alliance_research_index.trees.Get() == &store_test_reloaded_trees.header
              && alliance_research_index.projects.Get() == &store_test_projects,
          "store teardown releases all handles except the two weak catalog references");
  alliance_research_index = {};
  Require(warp_roots.size() == before, "discarding the catalog releases its weak references");
}
} // namespace

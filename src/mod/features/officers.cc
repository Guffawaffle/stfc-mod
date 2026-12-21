// [ui] officer_sort: optional Below Deck Ability compatibility for roster and assignment menus. Native clients
// have reportedly restored this option (operator, 2026-10-26); preserve native entries and the duplicate-key check.
// Future idea: player-defined sort precedence or custom sorts. This compatibility switch does not implement that.
// [ui] lower_decks: below decks seats on scans, battle reports and the ship screen, plus tech on battle reports.

#include "config.h"
#include "features/features.h"
#include "features/lower_decks_assignment.h"
#include "features/ship_officer_layout.h"
#include "officer_sort_compare.h"
#include "settings/native_boolean_callback.h"

#include "game/officers.h"
#include "game/scan.h"
#include "game/ship_tech.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/core.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
constexpr char kRosterKey[]     = "below_deck_ability";
constexpr char kAssignmentKey[] = "_below_deck_ability";

// --- Comparers ---

// The native code of SortingPredicates' static comparers. The game's own delegates call them through the managed
// signature; the ones the mod adds jump straight to CompareOfficers below, which chains them.
using OfficerComparer = officer_sort::Comparer;

il2cpp::Method  below_deck_ascending_method, below_deck_descending_method;
OfficerComparer below_deck_ascending = nullptr, below_deck_descending = nullptr;
// Tiebreakers; either may be missing, which the binding layer has already reported.
OfficerComparer unlocked_first = nullptr, by_index = nullptr;
// Func<object, object, int>, taken from the game's own options: there is no binding for the inflated generic class.
Il2CppClass* officer_func_class = nullptr;

OfficerComparer NativeComparer(il2cpp::Method method)
{ return reinterpret_cast<OfficerComparer>(method.Pointer()); }

// SortComparer.Compare always calls the _ascending delegate and negates it for Descending; _descending is never
// called. So each delegate is a complete comparator: unlocked officers first, then below-deck ability in the given
// direction, then roster index (reversed for the roster, whose default direction is Ascending).
template <OfficerComparer* BelowDeck, int kIndexSign> int CompareOfficers(void* a, void* b, void* /*method*/)
{ return officer_sort::Compare(a, b, unlocked_first, *BelowDeck, by_index, kIndexSign); }

bool ResolveComparers()
{
  below_deck_ascending_method = SortingPredicates::StaticMethod<int32_t(il2cpp::Object*, il2cpp::Object*)>(
      "OfficerSortByBelowDeckAbilityAscending");
  below_deck_descending_method = SortingPredicates::StaticMethod<int32_t(il2cpp::Object*, il2cpp::Object*)>(
      "OfficerSortByBelowDeckAbilityDescending");
  if (!below_deck_ascending_method || !below_deck_descending_method)
    return false;
  below_deck_ascending  = NativeComparer(below_deck_ascending_method);
  below_deck_descending = NativeComparer(below_deck_descending_method);
  unlocked_first        = NativeComparer(SortingPredicates::StaticMethod<int32_t(il2cpp::Object*, il2cpp::Object*)>(
      "OfficerSortByUnlockedStateAscending"));
  by_index              = NativeComparer(
      SortingPredicates::StaticMethod<int32_t(il2cpp::Object*, il2cpp::Object*)>("OfficerSortByIndexAscending"));
  // The sort function and option are allocated without a constructor, so both classes must exist.
  return below_deck_ascending && below_deck_descending && OfficerSortFieldsAvailable();
}

// The roster's default direction is Ascending, so its _ascending comparer puts below-deck officers first. The
// assignment screen defaults to Descending, so its _ascending comparer puts them last and SortComparer's negation
// brings them first.
il2cpp::GcHandle NewSortFunction(const char* key, bool roster)
{
  const auto native     = [](auto compare) { return reinterpret_cast<Il2CppMethodPointer>(compare); };
  auto       ascending  = il2cpp::GcHandle::Strong(il2cpp::NewDelegate(
      officer_func_class, below_deck_ascending_method,
      native(roster ? &CompareOfficers<&below_deck_descending, -1> : &CompareOfficers<&below_deck_ascending, 1>)));
  auto       descending = il2cpp::GcHandle::Strong(il2cpp::NewDelegate(
      officer_func_class, below_deck_descending_method,
      native(roster ? &CompareOfficers<&below_deck_ascending, -1> : &CompareOfficers<&below_deck_descending, 1>)));
  if (!ascending || !descending)
    return {};

  // SortFunction's parameterless constructor has no generated code; every field Compare reads is set here.
  auto sort = il2cpp::GcHandle::Strong(il2cpp::Allocate<SortFunction>());
  auto text = il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(il2cpp::NewString(key)));
  if (!sort || !text)
    return {};
  auto* value = sort.Get<SortFunction>();
  value->SetDisplayKey(reinterpret_cast<Il2CppString*>(text.Get()));
  value->SetAscending(ascending.Get());
  value->SetDescending(descending.Get());
  return sort;
}

// --- Sort menus ---

bool HasBelowDeckOption(il2cpp::List<ProcessingOption*>* options)
{
  return std::ranges::any_of(*options, [](ProcessingOption* option) {
    const auto key = option ? il2cpp::ToUtf8(option->displayKey()) : std::string();
    return key == kRosterKey || key == kAssignmentKey;
  });
}

// Appends the option to `options`. The roster builds its SortComparer from `sorters` rather than from the options,
// so the sort function goes there too when given.
void AddBelowDeckOption(il2cpp::List<ProcessingOption*>* options, const char* key, bool roster,
                        il2cpp::List<SortFunction*>* sorters = nullptr)
{
  if (!options) {
    spdlog::warn("[OfficerSort] the screen has no sort options; not adding Below Deck Ability");
    return;
  }
  if (!officer_func_class) {
    auto* first        = il2cpp::At(options, 0);
    auto* sort         = first ? first->sortingOption() : nullptr;
    auto* ascending    = sort ? sort->ascending() : nullptr;
    officer_func_class = ascending ? ascending->klass : nullptr;
    if (!officer_func_class) {
      spdlog::warn("[OfficerSort] no existing option shows the Func<object, object, int> class; not adding Below "
                   "Deck Ability");
      return;
    }
  }
  if (HasBelowDeckOption(options))
    return;

  auto  sort_owner = NewSortFunction(key, roster);
  auto* sort       = sort_owner.Get<SortFunction>();
  if (!sort) {
    spdlog::warn("[OfficerSort] could not create the Below Deck Ability sort function");
    return;
  }
  if (sorters)
    sorters->Add(sort);

  auto  option_owner = il2cpp::GcHandle::Strong(il2cpp::Allocate<ProcessingOption>());
  auto  text         = il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(il2cpp::NewString(key)));
  auto* option       = option_owner.Get<ProcessingOption>();
  if (!option || !text)
    return;
  option->SetDisplayKey(reinterpret_cast<Il2CppString*>(text.Get()));
  option->SetSortingOption(sort);
  options->Add(option);
}

void OfficerSortGenerators_InitializeOfficerSorters_Hook(auto original, OfficerSortGenerators* _this)
{
  original(_this);
  if (Config::Get().ui.officer_sort)
    AddBelowDeckOption(_this->rosterOptions(), kRosterKey, true, _this->rosterSorters());
}

void OfficerSortGenerators_InitializeAssignmentSorters_Hook(auto original, OfficerSortGenerators* _this)
{
  original(_this);
  if (Config::Get().ui.officer_sort)
    AddBelowDeckOption(_this->assignmentOptions(), kAssignmentKey, false);
}

bool InstallOfficerSort()
{
  if (!ResolveComparers())
    return false;
  il2cpp::HookSet hooks("OfficerSort");
  IL2CPP_STAGE(hooks, OfficerSortGenerators::Class::Method<void()>("InitializeOfficerSorters"),
               OfficerSortGenerators_InitializeOfficerSorters_Hook);
  IL2CPP_STAGE(hooks, OfficerSortGenerators::Class::Method<void()>("InitializeAssignmentSorters"),
               OfficerSortGenerators_InitializeAssignmentSorters_Hook);
  return hooks.Commit();
}

// --- Below decks on the scan screen and battle reports ---

// TargetData.Officers is the crew by seat; below decks starts at this seat (FIRST_BELOW_DECK_OFFICER_INDEX).
constexpr int32_t kFirstBelowDeckSeat = 3;
constexpr int32_t kBelowDeckSeats     = 7;
// A below decks tile's size against a bridge tile's, and the space between tiles.
constexpr float kBelowDeckTileScale = 0.45f;
constexpr float kBelowDeckTileGap   = 4.0f;
// After a side is bound, frames until its layout has settled and the row is added, then until the new tiles have
// started and can be bound.
constexpr int32_t kBelowDeckSettleFrames = 5;
constexpr int32_t kBelowDeckStartFrames  = 2;

unity::RectTransform* BelowDeckRectOf(il2cpp::Object* component)
{
  auto* as_component = component->As<unity::Component>();
  auto* transform    = as_component ? as_component->transform() : nullptr;
  return transform ? transform->As<unity::RectTransform>() : nullptr;
}

void DestroyBelowDeckObject(Il2CppObject* object)
{
  if (unity::Alive(object))
    unity::Destroy(object);
}

il2cpp::GcHandle BelowDeckComponents(unity::GameObject* object, Il2CppReflectionType* component_type,
                                     bool include_inactive = false)
{
  if (!unity::Alive(object))
    return {};
  const auto found = object->TryComponentsInChildren(component_type, include_inactive);
  auto       root  = il2cpp::GcHandle::Strong(found ? found.value : nullptr);
  if (!root || !il2cpp::TryReferenceArray<il2cpp::Object*>(root.Get()))
    return {};
  return root;
}

// The side's own widgets in EntitySlot::kShipTechSlots order. A report leaves them off.
std::array<ForbiddenTechSlotWidget*, 2> BelowDeckSlotWidgets(TargetInfoWidget* side)
{ return {side->techSlotWidget(), side->chaosTechSlotWidget()}; }

// The row that holds a side's bridge officer tiles.
unity::RectTransform* BelowDeckOfficersRow(TargetInfoWidget* side)
{
  auto* tile      = il2cpp::At(side->bridgeOfficersWidgets(), 0);
  auto* tile_rect = unity::Alive(tile) ? BelowDeckRectOf(tile) : nullptr;
  auto* parent    = tile_rect ? tile_rect->parent() : nullptr;
  return parent ? parent->As<unity::RectTransform>() : nullptr;
}

// The ship's level, from whichever fleet the side carries, else the level the screen shows by the ship's name.
int64_t BelowDeckShipLevel(TargetData* target)
{
  if (auto* fleet = target->PlayerFleetData())
    return fleet->Level();
  if (auto* fleet = target->FleetDeployedData())
    return fleet->Level();
  return target->TargetLevel();
}

// One below decks seat of a ship: its officer, if any, and the ship level that unlocks it.
struct BelowDeckSeat {
  Officer* officer      = nullptr;
  bool     locked       = false;
  int32_t  unlock_level = 0;

  bool operator==(const BelowDeckSeat&) const = default;
};

// Every below decks seat the hull has, by seat, empty and locked ones included, from the whole crew by seat. An
// officer left in a seat the hull lacks or has yet to unlock, from a ship swap, is not shown: the game does not crew
// it. Without the hull, the seats with officers; without the level, none is locked.
std::vector<BelowDeckSeat> BelowDeckSeats(il2cpp::List<Officer*>* crew, HullSpec* hull, int64_t level)
{
  std::vector<int32_t> unlock(kBelowDeckSeats, -1);
  bool                 known = false;
  // A hull lists its below decks seats only, counted from 1.
  for (auto* slot : il2cpp::Items(hull ? hull->CrewSlots() : nullptr)) {
    const int32_t index = slot ? slot->Index() - 1 : -1;
    if (index >= 0 && index < kBelowDeckSeats) {
      unlock[index] = slot->UnlockLevel();
      known         = true;
    }
  }
  std::vector<BelowDeckSeat> seats;
  const int32_t              crew_count = crew ? crew->Count() : 0;
  for (int32_t i = 0; i < kBelowDeckSeats; ++i) {
    const int32_t seat    = kFirstBelowDeckSeat + i;
    auto*         officer = seat < crew_count ? (*crew)[seat] : nullptr;
    if (known ? unlock[i] < 0 : !officer)
      continue;
    const bool locked = unlock[i] >= 0 && level > 0 && unlock[i] > level;
    seats.push_back({locked ? nullptr : officer, locked, unlock[i]});
  }
  return seats;
}

// A hostile can share a crewed hull. A station can share a player's side with defending ships.
// Decide for the displayed target before adding either seats or report tech.
bool BelowDeckPlayerShip(TargetData* target, BattleTargetData* parent, BattleResultData* report)
{
  if (target->IsStarbase() || target->IsAllianceStarbase() || target->IsOutpost())
    return false;
  if (target->isPlayer())
    return true;
  // The opposite side can be another player. A report can omit the fleet or its type.
  if (auto* fleet = target->FleetDeployedData()) {
    const auto type = fleet->TryFleetType();
    if (type && type.value != DeployedFleetType::Nonexistent)
      return type.value == DeployedFleetType::Player;
  }
  if (auto* user = target->user())
    if (const auto player = user->TryIsPlayer())
      return player.value;

  // With no identity on this side, ask the report or scan. Keep existing rows if the client cannot tell.
  if (!parent)
    return true;
  const auto player = report ? report->TryIsPlayerVersusPlayer() : parent->TryIsPlayer();
  return !player || player.value;
}

// The below decks seats of a scan or report side.
std::vector<BelowDeckSeat> BelowDeckOfficers(TargetInfoWidget* side)
{
  auto* context = side->Context();
  auto* target  = context ? context->targetData() : nullptr;
  return target ? BelowDeckSeats(target->Officers(), target->Hull(), BelowDeckShipLevel(target))
                : std::vector<BelowDeckSeat>{};
}

// The row of tiles added under one side's bridge officers. It is the mod's own object beside the game's officer
// row, so the row's layout never moves it. On a battle report, copies of the side's tech slots go beside the game's
// own, which the report leaves off. The side is held weakly; the row, the tech slot copies and their
// contexts strongly, until the mod destroys them.
struct BelowDeckRow {
  il2cpp::GcHandle              side;
  il2cpp::GcHandle              holder;
  std::vector<il2cpp::GcHandle> tiles;
  std::vector<il2cpp::GcHandle> tech_slots;
  std::vector<il2cpp::GcHandle> tech_contexts;
  std::vector<bool>             tech_known;
  std::vector<size_t>           tech_index;
  int32_t                       settle_frames = 0;
  int32_t                       place_frames  = 0;
  int32_t                       start_frames  = 0;

  TargetInfoWidget* Side() const
  { return side.Get<TargetInfoWidget>(); }
  unity::GameObject* Holder() const
  {
    auto* object = holder.Get<unity::GameObject>();
    return unity::Alive(object) ? object : nullptr;
  }
  // The below decks officers only; the tech slots stay.
  void ClearOfficers()
  {
    DestroyBelowDeckObject(holder.Get<unity::GameObject>());
    holder.Reset();
    tiles.clear();
  }
  void Clear()
  {
    ClearOfficers();
    for (const auto& slot : tech_slots)
      if (auto* copy = slot.Get<il2cpp::Object>(); unity::Alive(copy))
        if (auto* rect = BelowDeckRectOf(copy))
          DestroyBelowDeckObject(rect->gameObject());
    tech_slots.clear();
    tech_contexts.clear();
    tech_known.clear();
    tech_index.clear();
    settle_frames = place_frames = start_frames = 0;
  }
};
std::vector<BelowDeckRow> below_deck_rows;

// Which tech each buff comes from: every tech spec lists the buffs of each of its tiers. Built once the specs are in.
std::unordered_map<int64_t, int64_t> below_deck_tech_by_buff;

const std::unordered_map<int64_t, int64_t>& BelowDeckTechByBuff(SpecService* specs)
{
  if (!below_deck_tech_by_buff.empty() || !specs)
    return below_deck_tech_by_buff;
  for (auto* spec : il2cpp::Items(specs->GetForbiddenTechSpecs())) {
    if (!spec)
      continue;
    const auto tech_id = spec->Id();
    for (auto* tier : il2cpp::Items(spec->Tiers()))
      for (const auto buff_id : il2cpp::Items(tier ? tier->BuffEffectsIds() : nullptr))
        below_deck_tech_by_buff.emplace(buff_id, tech_id);
  }
  return below_deck_tech_by_buff;
}

// The report log can include every fleet in an armada. Only events naming the displayed fleet count.
std::vector<int64_t> BelowDeckLogTech(TargetData* target, BattleResultData* battle)
{
  std::vector<std::pair<int64_t, int64_t>> used; // ship, tech
  const bool                               player = target->isPlayer();
  for (auto* item : il2cpp::Items(battle->BattleLogEntries())) {
    auto* entry = item ? item->As<BattleAction>() : nullptr;
    auto* data  = entry && entry->isPlayerAction() == player ? entry->actionData() : nullptr;
    if (auto* event = data ? data->As<ForbiddenTechEvent>() : nullptr)
      used.emplace_back(event->ShipId(), event->AbilityOwnerId());
  }
  auto*                battle_fleet = target->battleFleetData();
  auto*                deployed     = target->FleetDeployedData();
  std::vector<int64_t> ships;
  ships.append_range(il2cpp::Items(battle_fleet ? battle_fleet->shipLayout() : nullptr));
  ships.append_range(il2cpp::Items(deployed ? deployed->ShipLayout() : nullptr));
  std::vector<int64_t> techs;
  for (const auto& [ship, tech] : used)
    if (ship > 0 && tech > 0 && std::ranges::contains(ships, ship) && !std::ranges::contains(techs, tech))
      techs.push_back(tech);

  return techs;
}

// Show only tech observed in the report's fleet data or log. Synthetic objects supply the icon.
auto BelowDeckReportTech(TargetData* target, BattleResultData* battle)
{
  std::array<il2cpp::GcHandle, EntitySlot::kShipTechSlots.size()> slots{};
  auto*                                                           manager = ForbiddenTechManager::Instance();
  if (!manager)
    return slots;
  std::vector<int64_t> techs;
  const auto&          index = BelowDeckTechByBuff(battle->specService());
  auto*                fleet = target->FleetDeployedData();
  for (auto* item : il2cpp::Items(fleet ? fleet->activeBuffs() : nullptr)) {
    auto* buff  = item ? item->As<BuffData>() : nullptr;
    auto  found = buff ? index.find(buff->Id()) : index.end();
    if (found != index.end() && !std::ranges::contains(techs, found->second))
      techs.push_back(found->second);
  }
  techs.append_range(BelowDeckLogTech(target, battle));
  for (const auto tech_id : techs) {
    auto* spec = manager->GetForbiddenTechSpecById(tech_id);
    if (!spec)
      continue;
    const auto slot = EntitySlot::ShipTechIndex(spec->RequiredSlotSpecId());
    if (slot && !slots[*slot])
      slots[*slot] = il2cpp::GcHandle::Strong(manager->CreateSyntheticForbiddenTech(spec, 1, 1));
  }
  return slots;
}

// On a battle report, adds a copy of each of the side's tech slot widgets beside the one the report leaves off, so
// the copies sit where the scan screen shows its slots. True when the report supplies equipment evidence.
bool AddBelowDeckTech(BelowDeckRow& row, TargetInfoWidget* side, TargetData* target, BattleResultData* battle)
{
  // The scan screen, and any report whose slots the game shows itself, need nothing.
  if (!battle)
    return false;
  const auto widgets = BelowDeckSlotWidgets(side);
  const auto shown   = [](ForbiddenTechSlotWidget* slot) {
    auto* rect = unity::Alive(slot) ? BelowDeckRectOf(slot) : nullptr;
    return rect && rect->gameObject()->activeSelf();
  };
  if (std::ranges::any_of(widgets, shown))
    return false;
  const auto slots = BelowDeckReportTech(target, battle);
  static_assert(slots.size() == widgets.size());
  if (std::ranges::none_of(slots, [](const auto& slot) { return static_cast<bool>(slot); }))
    return false;
  for (size_t i = 0; i < slots.size(); ++i) {
    auto* original      = widgets[i];
    auto* original_rect = unity::Alive(original) ? BelowDeckRectOf(original) : nullptr;
    auto* parent        = original_rect ? original_rect->parent() : nullptr;
    if (!parent)
      continue;
    // Its constructors read a ship or fleet the report does not have.
    auto  context_root = il2cpp::GcHandle::Strong(il2cpp::Allocate<ForbiddenTechSlotContext>());
    auto* slot_context = context_root.Get<ForbiddenTechSlotContext>();
    auto* copy         = slot_context ? unity::Instantiate(original, parent) : nullptr;
    auto* copy_rect    = unity::Alive(copy) ? BelowDeckRectOf(copy) : nullptr;
    if (!copy_rect) {
      if (unity::Alive(copy))
        if (auto* component = copy->As<unity::Component>())
          DestroyBelowDeckObject(component->gameObject());
      break;
    }
    copy_rect->SetSiblingIndex(original_rect->GetSiblingIndex() + 1);
    slot_context->SetSlotSpecId(EntitySlot::kShipTechSlots[i]);
    // A slot whose equipment is unknown is marked once bound.
    auto* tech = slots[i].Get<ForbiddenTech>();
    slot_context->SetState(tech ? ForbiddenTechSlotState::Equipped : ForbiddenTechSlotState::Unlocked);
    if (tech)
      slot_context->SetForbiddenTech(tech);
    copy_rect->gameObject()->SetActive(true);
    row.tech_slots.push_back(il2cpp::GcHandle::Strong(copy));
    row.tech_contexts.push_back(std::move(context_root));
    row.tech_known.push_back(tech != nullptr);
    row.tech_index.push_back(i);
  }
  if (row.tech_slots.empty())
    return false;
  // The tokens' sprites load with the ship screen; a report may be opened before it.
  auto databases = DynamicSpriteDatabase::Registered();
  for (auto* database : il2cpp::Items(databases.Get<il2cpp::Array<DynamicSpriteDatabase*>>()))
    if (unity::Alive(database) && database->Name().contains("ForbiddenTechToken"))
      database->Load(false);
  return true;
}

// Adds the row under the side's bridge officers, with a copy of the captain's tile for each below decks seat.
// The copies are bound once they have started. Null when added or not needed, otherwise what failed.
const char* AddBelowDeckRow(BelowDeckRow& row, TargetInfoWidget* side)
{
  const auto officers = BelowDeckOfficers(side);
  if (officers.empty())
    return nullptr;
  auto* bridge = side->bridgeOfficersWidgets();
  auto* tile   = il2cpp::At(bridge, 0);
  if (!unity::Alive(tile))
    return "the screen has no bridge officer tiles";
  auto* tile_rect     = BelowDeckRectOf(tile);
  auto* officers_row  = BelowDeckOfficersRow(side);
  auto* holder_parent = officers_row ? officers_row->parent() : nullptr;
  if (!tile_rect || !holder_parent)
    return "the bridge officer tiles have no layout";

  auto size = tile_rect->sizeDelta();
  if (size.x <= 1 || size.y <= 1)
    size = {100, 100};
  // The row starts under the first bridge tile shown.
  float first_tile_x = 1e9f;
  for (auto* each : il2cpp::Items(bridge)) {
    auto* rect   = unity::Alive(each) ? BelowDeckRectOf(each) : nullptr;
    auto* object = rect ? rect->gameObject() : nullptr;
    if (object && object->activeSelf())
      first_tile_x = std::min(first_tile_x, rect->anchoredPosition().x - rect->pivot().x * size.x);
  }
  if (first_tile_x == 1e9f)
    return nullptr;

  const float step     = size.x * kBelowDeckTileScale + kBelowDeckTileGap;
  const auto  row_pos  = officers_row->anchoredPosition();
  const auto  row_size = officers_row->sizeDelta();
  const auto  row_piv  = officers_row->pivot();
  auto*       holder   = unity::CreateUiObject("ModBelowDecks", holder_parent, row.holder);
  if (!holder)
    return "the below decks row could not be created";
  holder->Place(officers_row->anchorMin(), officers_row->anchorMax(), {0, 1},
                {step * kBelowDeckSeats, size.y * kBelowDeckTileScale},
                {row_pos.x - row_piv.x * row_size.x + first_tile_x, row_pos.y - row_size.y - kBelowDeckTileGap});
  holder->gameObject()->SetActive(true);
  for (size_t i = 0; i < officers.size(); ++i) {
    auto* copy = unity::Instantiate(tile, holder);
    auto* spot = unity::Alive(copy) ? BelowDeckRectOf(copy) : nullptr;
    if (!spot)
      return "a below decks officer tile could not be created";
    spot->Place({0, 1}, {0, 1}, {0, 1}, size, {static_cast<float>(i) * step, 0});
    spot->SetLocalScale({kBelowDeckTileScale, kBelowDeckTileScale, 1.0f});
    spot->gameObject()->SetActive(true);
    row.tiles.push_back(il2cpp::GcHandle::Weak(copy));
  }
  return nullptr;
}

// Centres a label in a box of a tile, given by anchors, in the font of the screen's own text under `screen` and at
// `font` times the tile's height. The tile owns it once parented.
void AddBelowDeckLabel(unity::RectTransform* tile, il2cpp::Object* screen, const char* name, std::string_view text,
                       unity::Color color, unity::Vector2 anchor_min = {0, 0}, unity::Vector2 anchor_max = {1, 1},
                       float font = 0.5f)
{
  auto* screen_rect = BelowDeckRectOf(screen);
  auto* source = screen_rect ? screen_rect->gameObject()->GetComponentInChildren<unity::TextMeshProUGUI>() : nullptr;
  auto* font_asset = unity::Alive(source) ? source->font() : nullptr;
  if (!font_asset)
    return;
  il2cpp::GcHandle object;
  auto*            rect  = unity::CreateUiObject(name, tile, object);
  auto*            label = rect ? object.Get<unity::GameObject>()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!label)
    return;
  rect->Place(anchor_min, anchor_max, {0.5f, 0.5f}, {0, 0}, {0, 0});
  label->SetFont(font_asset);
  label->SetFontSize(tile->sizeDelta().y * font);
  label->SetAlignment(unity::TMP_Text::Alignment::Center);
  label->SetColor(color);
  label->SetRaycastTarget(false);
  label->SetEnableWordWrapping(false);
  label->SetText(text);
  object.Get<unity::GameObject>()->SetActive(true);
}

// A slot whose tech the report does not tell: the "+" that would open the player's inventory is removed, and a "?"
// takes its place. The slot's animator shows the "+" of an empty slot, so hiding it would not last; the animator
// skips a removed object.
void MarkBelowDeckTechUnknown(ForbiddenTechSlotWidget* copy, TargetInfoWidget* side)
{
  if (auto* button = copy->redirectButton(); unity::Alive(button))
    button->gameObject()->SetActive(false);
  auto* copy_rect = BelowDeckRectOf(copy);
  if (!copy_rect)
    return;
  if (auto* plus = copy_rect->Find("PlusIcon"))
    DestroyBelowDeckObject(plus->gameObject());
  AddBelowDeckLabel(copy_rect, side, "ModUnknownTech", "?", {0.85f, 0.85f, 0.85f, 1});
}

// Look under this screen's two tech slots, including their inactive lock images. A missing sprite leaves the
// unlock level visible and a later row can supply the icon.
constexpr std::string_view kBelowDeckLockName = "FT_PadlockGray_Locked";
il2cpp::GcHandle           below_deck_lock_sprite;

unity::Sprite* BelowDeckLockSprite(const auto& slots)
{
  if (auto* kept = below_deck_lock_sprite.Get<unity::Sprite>(); unity::Alive(kept))
    return kept;
  for (il2cpp::Object* slot : slots()) {
    auto* component = unity::Alive(slot) ? slot->As<unity::Component>() : nullptr;
    if (!component)
      continue;
    auto images = BelowDeckComponents(component->gameObject(), unity::Image::Class::TypeObject(), true);
    for (auto* object : il2cpp::Items(images.Get<il2cpp::Array<il2cpp::Object*>>())) {
      auto* image  = object ? object->As<unity::Image>() : nullptr;
      auto* sprite = unity::Alive(image) ? image->sprite() : nullptr;
      if (!unity::Alive(sprite) || !il2cpp::Equals(sprite->Get<"name", Il2CppString*>(), kBelowDeckLockName))
        continue;
      below_deck_lock_sprite = il2cpp::GcHandle::Strong(sprite);
      return sprite;
    }
  }
  return nullptr;
}

// A seat the ship's level has yet to unlock, as the game marks one: dimmed, with `lock`, the padlock, and the level
// that unlocks it. Without a padlock, the level alone.
void MarkBelowDeckSeatLocked(OfficerWidget* tile, il2cpp::Object* screen, unity::Sprite* lock, int32_t unlock_level)
{
  auto* tile_rect = BelowDeckRectOf(tile);
  if (!tile_rect || tile_rect->Find("ModLockedSeat"))
    return;
  il2cpp::GcHandle shade;
  auto*            shade_rect = unity::CreateUiObject("ModLockedSeat", tile_rect, shade);
  auto*            image      = shade_rect ? shade.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (!image)
    return;
  shade_rect->Place({0, 0}, {1, 1}, {0.5f, 0.5f}, {0, 0}, {0, 0});
  image->SetColor({0, 0, 0, 0.6f});
  image->SetRaycastTarget(false);
  shade.Get<unity::GameObject>()->SetActive(true);

  const auto             level = std::to_string(unlock_level);
  constexpr unity::Color kGrey{0.85f, 0.85f, 0.85f, 1};
  if (!lock) {
    AddBelowDeckLabel(tile_rect, screen, "ModLockedSeatLevel", level, kGrey);
    return;
  }
  il2cpp::GcHandle icon;
  auto*            icon_rect  = unity::CreateUiObject("ModLockedSeatIcon", tile_rect, icon);
  auto*            icon_image = icon_rect ? icon.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (icon_image) {
    icon_rect->Place({0.2f, 0.4f}, {0.8f, 0.95f}, {0.5f, 0.5f}, {0, 0}, {0, 0});
    icon_image->SetSprite(lock);
    icon_image->SetPreserveAspect(true);
    icon_image->SetColor(kGrey);
    icon_image->SetRaycastTarget(false);
    icon.Get<unity::GameObject>()->SetActive(true);
  }
  AddBelowDeckLabel(tile_rect, screen, "ModLockedSeatLevel", level, kGrey, {0, 0.02f}, {1, 0.42f}, 0.36f);
}

// Places the below decks row; the officer row has had its final layout by now. The new tiles are bound once they
// have started.
void PlaceBelowDeckRow(BelowDeckRow& row, TargetInfoWidget* side)
{
  if (const char* failure = AddBelowDeckRow(row, side)) {
    row.ClearOfficers();
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[LowerDecks] below decks officers not shown: {}", failure);
  }
  if (!row.tiles.empty() || !row.tech_slots.empty())
    row.start_frames = kBelowDeckStartFrames;
}

// Binds the row's tiles to the side's below decks officers, read again in case the side changed meanwhile.
void BindBelowDeckRow(BelowDeckRow& row, TargetInfoWidget* side)
{
  const auto officers = BelowDeckOfficers(side);
  auto*      bridge   = il2cpp::At(side->bridgeOfficersWidgets(), 0);
  auto*      provider = unity::Alive(bridge) ? bridge->DataProvider() : nullptr;
  auto*      lock     = std::ranges::any_of(officers, &BelowDeckSeat::locked)
                            ? BelowDeckLockSprite([&] { return BelowDeckSlotWidgets(side); })
                            : nullptr;
  size_t     bound    = 0;
  for (size_t i = 0; i < row.tiles.size() && i < officers.size(); ++i) {
    auto* tile = row.tiles[i].Get<OfficerWidget>();
    if (!unity::Alive(tile))
      continue;
    tile->BindDataContext(provider, officers[i].officer);
    tile->RefreshAppearance();
    if (officers[i].locked)
      MarkBelowDeckSeatLocked(tile, side, lock, officers[i].unlock_level);
    bound += officers[i].officer != nullptr;
  }
  static bool reported = false;
  if (!row.tiles.empty() && !std::exchange(reported, true))
    spdlog::info("[LowerDecks] showing {} below decks seats, {} with officers", row.tiles.size(), bound);

  if (row.tech_slots.empty())
    return;
  const auto widgets = BelowDeckSlotWidgets(side);
  size_t     slots   = 0;
  for (size_t i = 0; i < row.tech_slots.size(); ++i) {
    auto* copy     = row.tech_slots[i].Get<ForbiddenTechSlotWidget>();
    auto* original = widgets[row.tech_index[i]];
    if (!unity::Alive(copy))
      continue;
    auto* slot_from    = unity::Alive(original) ? original->DataProvider() : nullptr;
    auto* slot_context = row.tech_contexts[i].Get<ForbiddenTechSlotContext>();
    copy->BindDataContext(slot_from, slot_context);
    copy->RefreshAppearance();
    // The synthetic object is for the icon; its default level and tier must not reach the tooltip.
    if (auto* info = copy->infoTooltipButton())
      (void)info->TryCall<"set_enabled", void(bool)>(false);
    if (!row.tech_known[i])
      MarkBelowDeckTechUnknown(copy, side);
    ++slots;
  }
  static bool reported_tech = false;
  if (slots && !std::exchange(reported_tech, true))
    spdlog::info("[LowerDecks] showing {} tech slots on a battle report", slots);
}

// --- Below decks on the ship screen ---

// The space between the bridge tiles and the tech slots, in bridge tiles, so the two read as separate groups.
constexpr float kFleetTechGap = 0.6f;
// The space between the bridge tiles and the below decks row, in bridge tiles; the captain's marker hangs into it.
constexpr float kFleetRowGap = 0.2f;

// The ship screen's bridge officer tiles are centred over its action buttons and moved up, with a row of every below
// decks seat in the space they leave; the tech slots move up too and sit apart to the right. The row is a child of
// the officers widget, so it moves, shows and hides with it. The widget is held weakly; the row strongly.
struct FleetBelowDeckRow {
  // What the mod moved, and where it was.
  struct Moved {
    il2cpp::GcHandle rect;
    unity::Vector2   native;
    unity::Vector2   shifted;
  };

  il2cpp::GcHandle              widget;
  il2cpp::GcHandle              holder;
  il2cpp::GcHandle              cover_button;
  std::vector<il2cpp::GcHandle> tiles;
  std::vector<Moved>            moved;
  // A dock can keep the same fleet object and crew when the ship changes.
  il2cpp::GcHandle           fleet;
  std::vector<BelowDeckSeat> seats;
  // Laid out for them, with or without a row: a hull with no below decks seats has none.
  bool                   placed       = false;
  int32_t                start_frames = 0;
  ShipOfficerLayout      layout;
  std::optional<int64_t> ship_id;

  FleetOfficersWidget* Widget() const
  { return widget.Get<FleetOfficersWidget>(); }
  // Shows `seats` of `fleet_data`, or is about to.
  bool Shows(FleetPlayerData* fleet_data, std::optional<int64_t> ship, const std::vector<BelowDeckSeat>& now) const
  {
    return (placed || layout.Pending()) && fleet_data && fleet.Get<FleetPlayerData>() == fleet_data
           && (!ship_id || !ship || ship_id == ship) && seats == now;
  }
  // The row only; what was moved stays, so a new crew does not make the screen jump.
  void ClearOfficers()
  {
    cover_button.Reset();
    DestroyBelowDeckObject(holder.Get<unity::GameObject>());
    holder.Reset();
    tiles.clear();
    fleet.Reset();
    seats.clear();
    ship_id.reset();
    layout       = {};
    placed       = false;
    start_frames = 0;
  }
  // Measure at native positions. Reapply the last layout between samples without rereading the restore points.
  void SetPositions(bool shifted) const
  {
    for (const auto& each : moved)
      if (auto* rect = each.rect.Get<unity::RectTransform>(); unity::Alive(rect))
        rect->SetAnchoredPosition(shifted ? each.shifted : each.native);
  }
  void Restore()
  {
    SetPositions(false);
    moved.clear();
  }
  void Clear()
  {
    ClearOfficers();
    Restore();
  }
};
std::vector<FleetBelowDeckRow> fleet_below_deck_rows;

// The fleet's below decks seats.
std::vector<BelowDeckSeat> FleetBelowDeckSeats(FleetPlayerData* fleet)
{
  return fleet ? BelowDeckSeats(fleet->FleetOfficersWithLockedCrew(), fleet->Hull(), fleet->Level())
               : std::vector<BelowDeckSeat>{};
}

// The ship screen that shows `widget`.
ShipManagementViewController* FleetBelowDeckScreen(FleetOfficersWidget* widget)
{
  for (auto* controller : unity::Instances<ShipManagementViewController>())
    if (controller->fleetOfficersWidget() == widget)
      return controller;
  return nullptr;
}

void OpenBelowDeckOfficers(Il2CppObject* receiver, const MethodInfo*)
{
  if (!receiver || !Config::Get().ui.lower_decks)
    return;
  auto bound = [receiver](const FleetBelowDeckRow& row) { return row.placed && row.cover_button.Get() == receiver; };
  auto row   = std::ranges::find_if(fleet_below_deck_rows, bound);
  if (row == fleet_below_deck_rows.end() || !row->ship_id)
    return;
  // Native getters can rebind the screen. Snapshot the identities before calling
  // the game and look up the cover again immediately before pressing the button.
  const auto ship   = row->ship_id;
  auto       widget = il2cpp::GcHandle::Strong(row->Widget());
  auto       fleet  = il2cpp::GcHandle::Strong(row->fleet.Get());
  auto*      view   = widget.Get<FleetOfficersWidget>();
  if (!fleet || !view || !unity::ActiveAndEnabled(view))
    return;
  auto  screen = il2cpp::GcHandle::Strong(FleetBelowDeckScreen(view));
  auto* owner  = screen.Get<ShipManagementViewController>();
  if (!owner || !lower_decks::Ready(owner))
    return;
  auto* context = owner->Context();
  lower_decks::PressOfficerButton(context, [&] {
    return unity::ActiveAndEnabled(static_cast<unity::Button*>(receiver)) && lower_decks::Ready(owner)
           && owner->Context() == context && owner->fleetOfficersWidget() == view
           && context->CurrentFleet() == fleet.Get() && view->Context() == fleet.Get()
           && fleet.Get<FleetPlayerData>()->ShipInstanceId() == ship
           && Config::Get().ui.lower_decks && std::ranges::any_of(fleet_below_deck_rows, bound);
  });
}

void BindBelowDeckButton(FleetBelowDeckRow& row, unity::GameObject* cover, unity::Image* image)
{
  static mod_settings::NativeCallback<void> callback;
  if (!callback.method()
      && !callback.Initialize(unity::Button::Class::Method<void()>("Press").Info(), OpenBelowDeckOfficers))
    return;
  auto  root   = il2cpp::GcHandle::Strong(cover->AddComponent<unity::Button>());
  auto* button = root.Get<unity::Button>();
  if (!button || !button->TryCall<"set_targetGraphic">(image)
      || !button->TryCall<"set_transition", void(int32_t)>(int32_t{0}))
    return;
  auto listener = il2cpp::GcHandle::Strong(unity::UnityAction::New(button, il2cpp::Method(callback.method())));
  auto event    = il2cpp::GcHandle::Strong(button->onClick());
  if (listener && event && event.Get<unity::ButtonClickedEvent>()->AddListener(listener.Get<unity::UnityAction>()))
    row.cover_button = il2cpp::GcHandle::Weak(button);
}

// A rect's corners in `space`: lower left and upper right.
std::pair<unity::Vector3, unity::Vector3> FleetBelowDeckCorners(unity::RectTransform* rect, unity::Transform* space)
{
  const auto area = rect->rect();
  return {space->InverseTransformPoint(rect->TransformPoint({area.x, area.y, 0})),
          space->InverseTransformPoint(rect->TransformPoint({area.x + area.width, area.y + area.height, 0}))};
}

bool FleetBelowDeckInside(unity::Transform* transform, unity::Transform* ancestor)
{
  for (; transform; transform = transform->parent())
    if (transform == ancestor)
      return true;
  return false;
}

// Moves a rect by `delta`, measured in `space`, and remembers where it was.
void FleetBelowDeckMove(FleetBelowDeckRow& row, unity::RectTransform* rect, unity::Transform* space,
                        unity::Vector2 delta)
{
  auto* parent = rect->parent();
  if (!parent)
    return;
  const auto           from  = parent->InverseTransformPoint(space->TransformPoint({0, 0, 0}));
  const auto           to    = parent->InverseTransformPoint(space->TransformPoint({delta.x, delta.y, 0}));
  const auto           start = rect->anchoredPosition();
  const unity::Vector2 shifted{start.x + to.x - from.x, start.y + to.y - from.y};
  row.moved.push_back({il2cpp::GcHandle::Weak(rect), start, shifted});
  rect->SetAnchoredPosition(shifted);
}

// An area in the officers widget's space.
struct FleetBelowDeckArea {
  using Corners = std::pair<unity::Vector3, unity::Vector3>;

  float left = 1e9f, bottom = 1e9f, right = -1e9f, top = -1e9f;

  void Add(const Corners& corners)
  {
    left   = std::min(left, corners.first.x);
    bottom = std::min(bottom, corners.first.y);
    right  = std::max(right, corners.second.x);
    top    = std::max(top, corners.second.y);
  }
  bool Empty() const
  { return right <= left; }
  bool Holds(const Corners& corners, float margin_x, float margin_y) const
  {
    return corners.first.x >= left - margin_x && corners.second.x <= right + margin_x
           && corners.first.y >= bottom - margin_y && corners.second.y <= top + margin_y;
  }
};

// Lays the screen out again and adds the row with a copy of a bridge officer's tile for each below decks seat.
// Everything is measured in the officers widget's own space, since the tiles may be scaled on the way to it. The
// copies are bound once they have started. Null on success or while waiting for another measurement.
const char* AddFleetBelowDeckRow(FleetBelowDeckRow& row, FleetOfficersWidget* widget)
{
  // Other screens show the same widget, laid out their own way; only the ship screen's is changed.
  auto* screen = FleetBelowDeckScreen(widget);
  if (!screen) {
    row.Restore();
    return nullptr;
  }
  // Hidden screens can return without another SetWidgetData. Only probe readiness until then.
  const auto active = unity::TryActiveAndEnabled(screen);
  if (!active)
    return row.layout.RetryMissing() ? nullptr : "the ship screen state could not be read";
  if (!active.value) {
    row.layout.WaitForScreen();
    return nullptr;
  }
  auto* canvas = CanvasController::Of(screen);
  if (!unity::Alive(canvas))
    return row.layout.RetryMissing() ? nullptr : "the ship screen has no canvas";
  const auto visible = canvas->TryCall<"get_Visible", bool>();
  const auto moving  = canvas->TryCall<"get_InTransition", bool>();
  if (!visible || !moving)
    return row.layout.RetryMissing() ? nullptr : "the ship screen visibility could not be read";
  if (!visible.value || moving.value) {
    row.layout.WaitForScreen();
    return nullptr;
  }

  // Measured from where the game put things.
  row.SetPositions(false);
  auto wait = [&]() -> const char* {
    row.SetPositions(true);
    return nullptr;
  };
  auto* space = BelowDeckRectOf(widget);
  // A bridge officer's tile, not the captain's, whose frame marks the captain.
  auto* source = widget->leftOfficerTile();
  auto* root   = BelowDeckRectOf(screen);
  if (!space || !root || !unity::Alive(source))
    return "the ship screen has no bridge officer tiles";

  // The bridge tiles shown, and a tile's size.
  FleetBelowDeckArea bridge;
  float              width = 0, height = 0;
  unity::Vector2     source_size{};
  for (auto* tile : {widget->captainTile(), widget->leftOfficerTile(), widget->rightOfficerTile()}) {
    auto* rect = unity::Alive(tile) ? BelowDeckRectOf(tile) : nullptr;
    if (!rect || !rect->gameObject()->activeSelf())
      continue;
    const auto corners = FleetBelowDeckCorners(rect, space);
    bridge.Add(corners);
    if (tile == source) {
      width       = corners.second.x - corners.first.x;
      height      = corners.second.y - corners.first.y;
      source_size = {rect->rect().width, rect->rect().height};
    }
  }
  if (width <= 1 || height <= 1 || source_size.x <= 1)
    return row.layout.RetryMissing() ? wait() : "the bridge tiles have no size";

  // The action buttons, whatever they say: the row of buttons wider than a tile nearest under the bridge tiles. The
  // action bar's widget sits high in the screen, so most of the screen's buttons are under it.
  auto*                                    actions = screen->fleetActionHandler();
  auto*                                    bar     = unity::Alive(actions) ? BelowDeckRectOf(actions) : nullptr;
  std::vector<unity::RectTransform*>       buttons;
  std::vector<FleetBelowDeckArea::Corners> button_corners;
  float                                    row_top = -1e9f;
  auto button_components = BelowDeckComponents(bar ? bar->gameObject() : nullptr, unity::Button::Class::TypeObject());
  if (bar && !button_components)
    return "the ship screen's action buttons could not be read";
  for (auto* component : il2cpp::Items(button_components.Get<il2cpp::Array<il2cpp::Object*>>())) {
    auto* button = component ? component->As<unity::Button>() : nullptr;
    auto* rect   = unity::Alive(button) ? BelowDeckRectOf(button) : nullptr;
    if (!rect)
      continue;
    const auto corners = FleetBelowDeckCorners(rect, space);
    if (corners.second.x - corners.first.x > width && corners.second.y <= bridge.bottom) {
      buttons.push_back(rect);
      button_corners.push_back(corners);
      row_top = std::max(row_top, corners.second.y);
    }
  }
  FleetBelowDeckArea button_row;
  for (const auto& corners : button_corners)
    if (corners.second.y >= row_top - 1)
      button_row.Add(corners);
  // A single bad measurement would be kept for the lifetime of this crew. Confirm the proposed
  // shift on the next frame and never move an on-screen bridge past the edge of its canvas.
  std::optional<float> shift;
  if (!button_row.Empty()) {
    if (auto* bounds = BelowDeckRectOf(canvas)) {
      const float x       = (button_row.left + button_row.right - bridge.left - bridge.right) / 2;
      const auto [lo, hi] = FleetBelowDeckCorners(bounds, space);
      if (ShipOfficerLayout::FitsCanvas(bridge.left + x, bridge.right + x, lo.x, hi.x))
        shift = x;
    }
  }
  const auto decision = row.layout.Measure(shift);
  if (decision == ShipOfficerLayout::Decision::Wait)
    return wait();
  if (decision == ShipOfficerLayout::Decision::KeepNative) {
    static bool reported_buttons = false;
    if (!std::exchange(reported_buttons, true))
      spdlog::warn("[LowerDecks] no stable action button row on the ship screen; keeping the bridge in place");
  }

  // The tech slots, whether or not they are shown, so every ship lines up alike.
  FleetBelowDeckArea tech;
  for (auto* slot : {screen->forbiddenTechSlot(), screen->chaosTechSlot()}) {
    auto* rect = unity::Alive(slot) ? BelowDeckRectOf(slot) : nullptr;
    if (!rect)
      continue;
    const auto corners = FleetBelowDeckCorners(rect, space);
    if (corners.second.x - corners.first.x > 1)
      tech.Add(corners);
  }

  // The bridge tiles centred over the buttons; the tech slots a gap to their right; both up by the row's height.
  const auto  seats      = FleetBelowDeckSeats(widget->Context());
  const float bridge_x   = decision == ShipOfficerLayout::Decision::Center ? *shift : 0;
  const float row_gap    = height * kFleetRowGap;
  const float row_height = height * kBelowDeckTileScale + row_gap;
  const float up         = seats.empty() ? 0 : row_height;
  const float tech_x     = tech.Empty() ? 0 : bridge.right + bridge_x + width * kFleetTechGap - tech.left;

  // What moves: the officers widget, the tech slots, and whatever else the screen draws within the bridge's or the
  // tech's area and not under a button, such as the captain's marker under the captain's tile and the officers'
  // huge button. A background reaching past an area stays. Each moves once: not inside another that moves.
  std::vector<std::pair<unity::RectTransform*, unity::Vector2>> group{{space, {bridge_x, up}}};
  for (auto* slot : {screen->forbiddenTechSlot(), screen->chaosTechSlot()})
    if (auto* rect = unity::Alive(slot) ? BelowDeckRectOf(slot) : nullptr)
      group.push_back({rect, {tech_x, up}});
  const size_t named    = group.size();
  const float  margin_x = width * 0.1f, margin_y = height * 0.25f;
  auto         rect_components = BelowDeckComponents(root->gameObject(), unity::RectTransform::Class::TypeObject());
  if (!rect_components)
    return "the ship screen's layout could not be read";
  for (auto* component : il2cpp::Items(rect_components.Get<il2cpp::Array<il2cpp::Object*>>())) {
    auto* rect = component ? component->As<unity::RectTransform>() : nullptr;
    if (!unity::Alive(rect) || rect == root)
      continue;
    const auto corners = FleetBelowDeckCorners(rect, space);
    if (corners.second.x - corners.first.x <= 1
        || std::ranges::any_of(buttons, [&](auto* button) { return FleetBelowDeckInside(rect, button); }))
      continue;
    if (bridge.Holds(corners, margin_x, margin_y))
      group.push_back({rect, {bridge_x, up}});
    else if (!tech.Empty() && tech.Holds(corners, margin_x, margin_y))
      group.push_back({rect, {tech_x, up}});
  }
  row.moved.clear();
  size_t extra = 0;
  for (size_t i = 0; i < group.size(); ++i) {
    auto* rect   = group[i].first;
    auto  within = [&](const auto& other) { return other.first != rect && FleetBelowDeckInside(rect, other.first); };
    auto  same   = [&](const auto& other) { return other.first == rect; };
    if (std::ranges::none_of(group, within) && std::none_of(group.begin(), group.begin() + i, same)) {
      FleetBelowDeckMove(row, rect, space, group[i].second);
      extra += i >= named;
    }
  }
  static bool reported_moved = false;
  if (!std::exchange(reported_moved, true))
    spdlog::info("[LowerDecks] the ship screen's officers and tech moved with {} other objects", extra);
  if (seats.empty())
    return nullptr;

  // The row, centred under the bridge tiles in the widget's own space, which moved with them. Anchored at the
  // widget's pivot, which InverseTransformPoint measures from.
  const float scale     = kBelowDeckTileScale * width / source_size.x;
  const float step      = width * kBelowDeckTileScale + kBelowDeckTileGap;
  const float row_width = step * static_cast<float>(seats.size()) - kBelowDeckTileGap;
  auto*       holder    = unity::CreateUiObject("ModBelowDecks", space, row.holder);
  if (!holder)
    return "the below decks row could not be created";
  const auto pivot = space->pivot();
  holder->Place(pivot, pivot, {0, 1}, {row_width, height * kBelowDeckTileScale},
                {(bridge.left + bridge.right - row_width) / 2, bridge.bottom - row_gap});
  holder->gameObject()->SetActive(true);
  for (size_t i = 0; i < seats.size(); ++i) {
    auto* copy = unity::Instantiate(source, holder);
    auto* spot = unity::Alive(copy) ? BelowDeckRectOf(copy) : nullptr;
    if (!spot)
      return "a below decks officer tile could not be created";
    spot->Place({0, 0}, {0, 0}, {0, 0}, source_size, {static_cast<float>(i) * step, 0});
    spot->SetLocalScale({scale, scale, 1.0f});
    spot->gameObject()->SetActive(true);
    row.tiles.push_back(il2cpp::GcHandle::Weak(copy));
  }
  // A clear cover takes the copies' clicks, which would act on the bridge seat they were copied from.
  il2cpp::GcHandle cover;
  auto*            cover_rect = unity::CreateUiObject("ModBelowDecksCover", holder, cover);
  auto*            image      = cover_rect ? cover.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (!image)
    return "the copied officer tiles could not be made non-interactive";
  cover_rect->Place({0, 0}, {1, 1}, {0.5f, 0.5f}, {0, 0}, {0, 0});
  image->SetColor({0, 0, 0, 0});
  image->SetRaycastTarget(true);
  BindBelowDeckButton(row, cover.Get<unity::GameObject>(), image);
  cover.Get<unity::GameObject>()->SetActive(true);
  return nullptr;
}

// Binds the row's tiles to the fleet's below decks seats, read again in case the fleet changed meanwhile. An empty
// seat's tile is bound to no officer, as the game's own empty seats are.
void BindFleetBelowDeckRow(FleetBelowDeckRow& row, FleetOfficersWidget* widget)
{
  const auto seats    = FleetBelowDeckSeats(widget->Context());
  auto*      source   = widget->leftOfficerTile();
  auto*      provider = unity::Alive(source) ? source->DataProvider() : nullptr;
  auto*      screen   = FleetBelowDeckScreen(widget);
  const bool locked   = screen && std::ranges::any_of(seats, &BelowDeckSeat::locked);
  auto       slots    = [screen] { return std::array{screen->forbiddenTechSlot(), screen->chaosTechSlot()}; };
  auto*      lock     = locked ? BelowDeckLockSprite(slots) : nullptr;
  size_t     bound    = 0;
  for (size_t i = 0; i < row.tiles.size() && i < seats.size(); ++i) {
    auto* tile = row.tiles[i].Get<OfficerWidget>();
    if (!unity::Alive(tile))
      continue;
    tile->BindDataContext(provider, seats[i].officer);
    tile->RefreshAppearance();
    if (seats[i].locked && screen)
      MarkBelowDeckSeatLocked(tile, screen, lock, seats[i].unlock_level);
    bound += seats[i].officer != nullptr;
  }
  static bool reported = false;
  if (!row.tiles.empty() && !std::exchange(reported, true))
    spdlog::info("[LowerDecks] showing {} below decks seats, {} with officers, on the ship screen", row.tiles.size(),
                 bound);
}

void FleetBelowDecksFrame(bool enabled)
{
  for (auto& row : fleet_below_deck_rows)
    if (!enabled || !unity::Alive(row.Widget()))
      row.Clear();
  std::erase_if(fleet_below_deck_rows, [](const FleetBelowDeckRow& row) { return !unity::Alive(row.Widget()); });
  for (auto& row : fleet_below_deck_rows) {
    auto* widget = row.Widget();
    if (row.layout.Due()) {
      if (const char* failure = AddFleetBelowDeckRow(row, widget)) {
        row.Clear();
        static bool warned = false;
        if (!std::exchange(warned, true))
          spdlog::warn("[LowerDecks] below decks officers not shown on the ship screen: {}", failure);
      } else if (!row.layout.Pending()) {
        row.placed = true;
        if (!row.tiles.empty())
          row.start_frames = kBelowDeckStartFrames;
      }
    }
    if (row.start_frames > 0 && --row.start_frames == 0)
      BindFleetBelowDeckRow(row, widget);
  }
}

void FleetOfficersWidget_SetWidgetData_Hook(auto original, FleetOfficersWidget* _this)
{
  original(_this);
  auto row = std::ranges::find(fleet_below_deck_rows, _this, &FleetBelowDeckRow::Widget);
  if (row == fleet_below_deck_rows.end()) {
    fleet_below_deck_rows.push_back({.widget = il2cpp::GcHandle::Weak(_this)});
    row = std::prev(fleet_below_deck_rows.end());
  }
  // The screen binds the widget again for any change to the ship: each second of a repair's countdown, and every
  // frame for some repairs. The row stays unless the ship or its seats changed, since it takes frames to make again.
  if (!Config::Get().ui.lower_decks) {
    row->ClearOfficers();
    return;
  }
  auto*      fleet = _this->Context();
  const auto ship  = fleet ? fleet->ShipInstanceId() : std::nullopt;
  const auto seats = FleetBelowDeckSeats(fleet);
  if (!row->Shows(fleet, ship, seats)) {
    row->ClearOfficers();
    row->fleet = il2cpp::GcHandle::Weak(fleet);
    row->seats = seats;
    row->layout.Begin();
  }
  if (ship)
    row->ship_id = ship;
}

void LowerDecksFrame()
{
  if (!fleet_below_deck_rows.empty())
    FleetBelowDecksFrame(Config::Get().ui.lower_decks);
  if (below_deck_rows.empty())
    return;
  for (auto& row : below_deck_rows)
    if (!unity::Alive(row.Side()))
      row.Clear();
  std::erase_if(below_deck_rows, [](const BelowDeckRow& row) { return !unity::Alive(row.Side()); });
  const bool enabled = Config::Get().ui.lower_decks;
  for (auto& row : below_deck_rows) {
    auto* side = row.Side();
    if (!enabled) {
      row.Clear();
      continue;
    }
    // Tech slots first: they can widen the officer row that the below decks row is placed under.
    if (row.settle_frames > 0 && --row.settle_frames == 0) {
      auto* context = side->Context();
      auto* target  = context ? context->targetData() : nullptr;
      auto* parent  = target ? target->parentData() : nullptr;
      auto* report  = parent ? parent->battleResultData() : nullptr;
      if (!target || !BelowDeckPlayerShip(target, parent, report))
        continue;
      if (AddBelowDeckTech(row, side, target, report))
        row.place_frames = kBelowDeckStartFrames;
      else
        PlaceBelowDeckRow(row, side);
    }
    if (row.place_frames > 0 && --row.place_frames == 0)
      PlaceBelowDeckRow(row, side);
    if (row.start_frames > 0 && --row.start_frames == 0)
      BindBelowDeckRow(row, side);
    // The info view puts its stats where the officers are.
    if (auto* holder = row.Holder(); holder && holder->activeSelf() == side->showInfo())
      holder->SetActive(!side->showInfo());
  }
}

void TargetInfoWidget_OnDidBindContext_Hook(auto original, TargetInfoWidget* _this)
{
  original(_this);
  auto row = std::ranges::find(below_deck_rows, _this, &BelowDeckRow::Side);
  if (row == below_deck_rows.end()) {
    below_deck_rows.push_back({.side = il2cpp::GcHandle::Weak(_this)});
    row = std::prev(below_deck_rows.end());
  }
  // A new crew: the row is made again once the side has been laid out.
  row->Clear();
  if (Config::Get().ui.lower_decks)
    row->settle_frames = kBelowDeckSettleFrames;
}

bool InstallLowerDecks()
{
  const auto bind = TargetInfoWidget::Class::Method<void()>("OnDidBindContext");
  const auto set  = FleetOfficersWidget::Class::Method<void()>("SetWidgetData");
  // A missing override can resolve to Widget<T> and cover a wider set of widgets.
  if ((bind && bind.Info()->klass != TargetInfoWidget::Class::Raw())
      || (set && set.Info()->klass != FleetOfficersWidget::Class::Raw())) {
    spdlog::warn("[LowerDecks] the scan or fleet officers widget no longer overrides its binding callback");
    return false;
  }
  il2cpp::HookSet hooks("LowerDecks");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(bind), TargetInfoWidget_OnDidBindContext_Hook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(set), FleetOfficersWidget_SetWidgetData_Hook);
  return hooks.Commit();
}
} // namespace

const Feature kOfficerSort{"OfficerSort", &Config::Patches::officersorthooks, InstallOfficerSort};
const Feature kLowerDecks{"LowerDecks", &Config::Patches::lowerdeckshooks, InstallLowerDecks, LowerDecksFrame};

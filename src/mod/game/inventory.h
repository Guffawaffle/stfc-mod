#pragma once

// The inventory, its use and purchase popups, and the shop and gift screens.

#include "server.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>
#include <unity/core.h>

#include <array>
#include <cstdint>

struct InterstitialViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Interstitial", "InterstitialViewController">;

  void CloseWhenReady()
  { Call<"CloseWhenReady", void()>(); }
};

// The context of a use, purchase or donation popup.
struct InventoryForPopup : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "InventoryForPopup">;

  int64_t MaxItemsToUse()
  { return Get<"MaxItemsToUse", int64_t>(); }
  void SetMaxItemsToUse(int64_t value)
  { Set<"MaxItemsToUse">(value); }
  bool IsDonationUse()
  { return Get<"IsDonationUse", bool>(); }
  int64_t AmountOwned()
  { return Get<"AmountOwned", int64_t>(); }
  bool IsChestPurchase()
  { return Get<"IsChestPurchase", bool>(); }
};

struct InventoryUseRowWidget : Widget<InventoryForPopup> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "InventoryUseRowWidget">;
};

struct InventoryUsePopupContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "InventoryUsePopupContext">;

  enum class JobType : int32_t { RepairFleet = 5 };
  il2cpp::CallResult<JobType> TryJobType()
  { return TryCall<"get_JobType", JobType()>(); }
  il2cpp::Object* Target()
  { return Get<"Target", il2cpp::Object*>(); }
  il2cpp::Object* ActionableJob()
  { return Get<"ActionableJob", il2cpp::Object*>(); }
};

// The use popup, which also exchanges artifact shards.
struct InventoryUsePopupViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "InventoryUsePopupViewController">;

  InventoryUsePopupContext* Context()
  { return Get<"CanvasContext", InventoryUsePopupContext*>(); }
  GenericButtonWidget* oneClickSpeedupButton()
  { return Field<"_oneClickSpeedupButton", GenericButtonWidget*>(); }
  // Only artifact bulk conversion uses this button, not the inventory entry button or single exchanges.
  unity::Component* convertAllButton()
  { return Field<"_convertAllButton", unity::Component*>(); }
};

// Optional Smart Speed-Up Details. The original inventory view may already be hidden.
struct OneClickSpeedupUseContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "OneClickSpeedupUseContext">;

  InventoryUsePopupContext* inventoryUsePopupContext()
  { return Field<"_inventoryUsePopupContext", InventoryUsePopupContext*>(); }
  il2cpp::Object* targetAsIJob()
  { return Field<"_targetAsIJob", il2cpp::Object*>(); }
};

struct OneClickSpeedupUseViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "OneClickSpeedupUseViewController">;

  OneClickSpeedupUseContext* Context()
  { return Get<"CanvasContext", OneClickSpeedupUseContext*>(); }
  GenericButtonWidget* confirmUseButton()
  { return Field<"_confirmUseButton", GenericButtonWidget*>(); }
};

// Sort copies the inventory through the active filter, groups the result and tells the view to regenerate.
struct InventorySectionContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "InventorySectionContext">;

  il2cpp::List<InventoryItem*>* UnsortedInventoryItemList()
  { return Get<"UnsortedInventoryItemList", il2cpp::List<InventoryItem*>*>(); }
  il2cpp::List<InventoryItem*>* SortedInventoryItemList()
  { return Get<"SortedInventoryItemList", il2cpp::List<InventoryItem*>*>(); }
  il2cpp::Object* SortOptions()
  { return Get<"SortOptions", il2cpp::Object*>(); }
  void Sort()
  { Call<"Sort">(); }
};

struct InventorySortList : il2cpp::Object {
  using Class = il2cpp::Class<"mscorlib", "System.Collections", "IList">;
};

struct InventorySortFilter : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.Client.Utils", "IFilter">;
};

using InventoryListSorter = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.Client.Utils", "IListSorterHelper">;

// Also the base of the officer roster and the other inventory-style lists.
struct InventoryListViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "InventoryListViewController">;

  InputFieldWidget* inputField()
  { return Field<"_inputField", InputFieldWidget*>(); }
  // Controls that can sit left of the search box: the Officers screen's total officer level, and the store button.
  unity::Behaviour* totalOfficerLevelWidget()
  { return Field<"_totalOfficerLevelWidget", unity::Behaviour*>(); }
  unity::Behaviour* storeButton()
  { return Field<"_storeButon", unity::Behaviour*>(); }
  InventorySectionContext* CanvasContext()
  { return Get<"CanvasContext", InventorySectionContext*>(); }
};

// The Officers screen's items. Its Sort applies the funnel filter, then sorts as the base does.
struct OfficerInventorySectionContext : InventorySectionContext {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Officers", "OfficerInventorySectionContext">;
};

// The Officers screen's list of officers.
struct OfficerRosterViewController : InventoryListViewController {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "OfficerRosterViewController">;
};

// The ship construction screen's list of hulls.
struct ShipConstructionInventoryListViewController : InventoryListViewController {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "ShipConstructionInventoryListViewController">;
};

struct Bundle : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Content", "Bundle">;

  int64_t BundleId()
  { return Get<"BundleId", int64_t>(); }
  // Digit.Prime.Shop.BundleType, a struct wrapping the type's number, which picks the name's locale text. Only passed
  // back to the game.
  struct Type {
    int32_t value;
  };
  std::string LocalizedName();
  Type        BundleType()
  { return Get<"BundleType", Type>(); }
};

struct ShopBucket : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Content", "Bucket">;

  Il2CppString* TransId()
  { return Get<"TransId", Il2CppString*>(); }
};

struct BundleBucket : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.PrimePlatform.Content", "BundleBucket">;

  ShopBucket* Bucket()
  { return Field<"Bucket", ShopBucket*>(); }
  il2cpp::List<Bundle*>* Bundles()
  { return Get<"Bundles", il2cpp::List<Bundle*>*>(); }
};

// A store card's data: the offer, and the bucket it came from.
struct BundleContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "BundleContext">;

  // A property in current clients; older ones had a readonly field.
  ::Bundle* Bundle()
  { return Get<"Bundle", ::Bundle*>(); }
  ::BundleBucket* BundleBucket()
  { return Field<"BundleBucket", ::BundleBucket*>(); }
};

// Item texts. GetNameContext gives the context of any item's name.
struct InventoryItemLocaleSettings : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "", "InventoryItemLocaleSettings">;

  static InventoryItemLocaleSettings* SharedSettings()
  { return Class::Get<"SharedSettings", InventoryItemLocaleSettings*>(); }
  // `context`, when given, is filled instead of a new one.
  LocaleTextContext* GetNameContext(InventoryItem* item, bool short_version, LocaleTextContext* context = nullptr)
  { return Call<"GetNameContext", LocaleTextContext*>(item, short_version, context); }
};

// Digit.Client.Sorting.SelectableListData<InventoryItem>, a struct held inline: the techs as given, and the copy that
// the dropdown filters and sorts and the grid shows.
struct ForbiddenTechListData {
  il2cpp::List<InventoryItem*>* rawList;
  il2cpp::List<InventoryItem*>* sortedList;
  Il2CppObject*                 readonlyList;
  int32_t                       currentIndex;
  int32_t                       lastMovementDirection;
  Il2CppObject*                 comparer;
  uint64_t                      expiryTime;
};
static_assert(sizeof(ForbiddenTechListData) == 48);

// The Forbidden Tech screen's data. Sort fills the grid's list from the techs the dropdown keeps.
struct ForbiddenTechManagementContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ForbiddenTechs", "ForbiddenTechManagementContext">;

  ForbiddenTechListData forbiddenTechList()
  { return Field<"_forbiddenTechList", ForbiddenTechListData>(); }
  void Sort()
  { Call<"Sort", void()>(); }
  void SetCurrentIndex(int32_t index)
  { Call<"SetCurrentIndex", void(int32_t)>(index); }
};

// The Forbidden Tech screen's texts. A tech's name takes its loca id as the parameter.
struct ForbiddenTechLocaleSettings : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "", "ForbiddenTechLocaleSettings">;

  LocaleTextContext* forbiddenTechNameContext()
  { return Field<"_forbiddenTechNameContext", LocaleTextContext*>(); }
};

// The Forbidden Tech and Chaos Tech screen: the owned techs, sorted by the dropdown at the top right.
struct ForbiddenTechManagementViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ForbiddenTechs", "ForbiddenTechManagementViewController">;

  ForbiddenTechManagementContext* CanvasContext()
  { return Get<"CanvasContext", ForbiddenTechManagementContext*>(); }
  ForbiddenTechLocaleSettings* localeSettings()
  { return Field<"_localeSettings", ForbiddenTechLocaleSettings*>(); }
  // The tech grid; its data are InventoryItems.
  BaseListContainer* forbiddenTechList()
  { return Field<"_forbiddenTechList", BaseListContainer*>(); }
  SortWidgetReborn* sortWidget()
  { return Field<"_sortWidget", SortWidgetReborn*>(); }
  // Sorts the techs and regenerates the grid.
  bool TrySortAndRegenerateList()
  { return TryCall<"SortAndRegenerateList", void()>().succeeded; }
};

// The store's texts. A card's name is the name context for its bundle's type, with the bundle id as its parameter.
struct BundleDataLocaleSettings : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "", "BundleDataLocaleSettings">;

  static BundleDataLocaleSettings* SharedSettings()
  { return Class::Get<"SharedSettings", BundleDataLocaleSettings*>(); }
  LocaleTextContext* GetNameContext(Bundle::Type bundle_type)
  { return Call<"GetNameContext", LocaleTextContext*>(bundle_type); }
};

inline std::string Bundle::LocalizedName()
{
  const auto  id = BundleId();
  std::string name;
  auto*       settings = BundleDataLocaleSettings::SharedSettings();
  if (auto* context = settings ? settings->GetNameContext(BundleType()) : nullptr) {
    const auto id_text    = std::to_string(id);
    const auto identifier = context->Identifier();
    name                  = LocaleUtilities::Localize(identifier, context->Category(),
                                                      reinterpret_cast<Il2CppObject*>(il2cpp::NewString(id_text)));
    auto key              = identifier;
    if (const auto parameter = key.find("{0}"); parameter != std::string::npos)
      key.replace(parameter, 3, id_text);
    if (name == key || name == identifier)
      name.clear();
  }
  return name;
}

// A shop offer.
struct BundleDataWidget : Widget<Bundle> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "BundleDataWidget">;

  // ItemState flags; only the one the mod reads is named.
  static constexpr int32_t kCooldownTimerOn = 16384;

  int32_t currentState()
  { return Field<"_currentState", int32_t>(); }
  void AuxViewButtonPressedHandler()
  { Call<"AuxViewButtonPressedHandler">(); }
};

struct DrawerContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Prime.SharedFeatures.Scripts.UI.Widgets", "DrawerContext">;

  bool Enabled()
  { return Field<"Enabled", bool>(); }
};

struct DrawerWidget : Widget<DrawerContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Prime.SharedFeatures.Scripts.UI.Widgets", "DrawerWidget">;

  void OnOpenButtonClicked()
  { Call<"OnOpenButtonClicked">(); }
};

// Bulk selection ribbon above the Refinery cards.
struct RefineSelectionHeader : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop.RefineSelection", "SelectionHeaderWidget">;

  TextLocalizer* StatusText()
  { return Field<"_selectedBundlesTextLocalizer", TextLocalizer*>(); }

  std::array<unity::Behaviour*, 6> ActionControls()
  {
    return {Field<"_selectionModeButton", unity::Behaviour*>(),
            Field<"_confirmSelectionButton", unity::Behaviour*>(),
            Field<"_closeButton", unity::Behaviour*>(),
            Field<"_claimBundlesButton", unity::Behaviour*>(),
            Field<"_resetSelectionButton", unity::Behaviour*>(),
            Field<"_claimBundlesCooldownTimerWidget", unity::Behaviour*>()};
  }
};

enum class TournamentViewTabs : int32_t { Unavailable = -1, BattlePass = 0, Events = 1, MetaEvents = 4 };

// The Events hub keeps its store context while switching among its tabs.
struct TournamentShopContext : il2cpp::Object {
  using Class =
      il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Tournaments", "TournamentSelectionSectionViewControllerContext">;

  TournamentViewTabs FollowTab()
  {
    // The getter dereferences ShopContext. A failed read must not select Season Passes (zero).
    if (!ShopContext())
      return TournamentViewTabs::Unavailable;
    const auto tab = TryCall<"get_SelectedTab", TournamentViewTabs()>();
    if (tab
        && (tab.value == TournamentViewTabs::Events || tab.value == TournamentViewTabs::BattlePass
            || tab.value == TournamentViewTabs::MetaEvents))
      return tab.value;
    return TournamentViewTabs::Unavailable;
  }
  il2cpp::Object* ShopContext()
  { return Get<"ShopContext", il2cpp::Object*>(); }
  bool IsStoreSection()
  { return Get<"IsStoreSection", bool>(); }
  auto SelectedBundleBucket()
  { return TryCall<"get_SelectedBundleBucket", BundleBucket*()>(); }

  il2cpp::List<Bundle*>* RootOffers()
  {
    if (!ShopContext())
      return nullptr;
    // PlayerChests switches to the selected bucket's list when one is open.
    const auto bucket = SelectedBundleBucket();
    return bucket && !bucket.value ? Get<"PlayerChests", il2cpp::List<Bundle*>*>() : nullptr;
  }
};

struct TournamentGroup : il2cpp::Object {
  using Class  = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Tournaments", "TournamentGroup">;
  using Events = il2cpp::List<ServerManagedReference*>;

  // SetNumberOfEvents counts these direct entries, not child buckets or the preview event.
  Events* DirectEvents()
  { return reinterpret_cast<Events*>(Get<"Tournaments", ServerManagedReference*>()); }
};

struct TournamentSelectionCarouselWidgetContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Tournaments", "TournamentSelectionCarouselWidgetContext">;

  EventModel* IndividualEvent()
  {
    enum class TournamentViewType : int32_t { Tournament = 1 };
    const auto view = TryCall<"get_ViewType", TournamentViewType()>();
    if (!view || view.value != TournamentViewType::Tournament || !Call<"IsValid", bool()>())
      return nullptr;
    // A group can have a preview event. Never follow it on behalf of the player.
    auto* item = Get<"Tournament", ServerManagedReference*>();
    return item ? item->As<EventModel>() : nullptr;
  }
  TournamentGroup* Bucket()
  {
    enum class TournamentViewType : int32_t { TournamentGroup = 0 };
    const auto view = TryCall<"get_ViewType", TournamentViewType()>();
    if (!view || view.value != TournamentViewType::TournamentGroup || !Call<"IsValid", bool()>())
      return nullptr;
    return Get<"TournamentGroup", TournamentGroup*>();
  }
};

struct TournamentSelectionCarouselWidget : Widget<TournamentSelectionCarouselWidgetContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Tournaments", "TournamentSelectionCarouselWidget">;

  TournamentShopContext* EventsHub()
  {
    // Season Hub shares the base widget. Other specialized cards also inherit its rendering path.
    // The native group setup leaves the previous count in place when its locale is missing.
    if (klass != Class::Raw() || !unity::Alive(Field<"_tournamentLocale", ServerManagedReference*>()))
      return nullptr;
    auto* canvas = CanvasController::Of(this);
    auto* data   = unity::Alive(canvas) ? canvas->Get<"Context", ServerManagedReference*>() : nullptr;
    return data ? data->As<TournamentShopContext>() : nullptr;
  }
  TournamentGroup* EventsBucket()
  {
    auto* hub  = EventsHub();
    auto* card = hub && hub->FollowTab() == TournamentViewTabs::Events ? Context() : nullptr;
    return card ? card->Bucket() : nullptr;
  }
  EventModel* ListedEvent(TournamentViewTabs expected)
  {
    auto* hub   = EventsHub();
    auto* card  = hub ? Context() : nullptr;
    auto* event = card ? card->IndividualEvent() : nullptr;
    if (!event)
      return nullptr;
    // Inside a group, RefreshCarouselData binds (SelectedGroup, tournament) with no top-level tab bar.
    // Verify the group and the exact live member before accepting either a render or a click.
    enum class View : int32_t { Groups = 0, Events = 1 };
    const auto view = hub->TryCall<"get_ViewType", View()>();
    if (!view)
      return nullptr;
    if (view.value == View::Groups)
      return expected != TournamentViewTabs::Unavailable && hub->FollowTab() == expected ? event : nullptr;
    if (expected != TournamentViewTabs::Unavailable)
      return nullptr;
    auto* group = hub->Get<"SelectedGroup", TournamentGroup*>();
    if (view.value != View::Events || !group || group->klass != TournamentGroup::Class::Raw()
        || group != card->Get<"TournamentGroup", TournamentGroup*>())
      return nullptr;
    auto* entries = group->DirectEvents();
    if (entries)
      for (int32_t i = 0; i < entries->Count(); ++i) {
        auto* member = (*entries)[i];
        if (member && member->As<EventModel>() == event)
          return event;
      }
    return nullptr;
  }
  std::string EventTitle()
  {
    auto* title = Field<"_titleText", TextLocalizer*>();
    return unity::Alive(title) ? il2cpp::ToUtf8(title->CurrentText()) : std::string{};
  }
  template <il2cpp::Name Name> il2cpp::Object* CardText()
  {
    TextLocalizer* source = Field<Name, TextLocalizer*>();
    auto*          target = unity::Alive(source) ? source->Get<"Target", unity::Component*>() : nullptr;
    return unity::Alive(target) ? target : nullptr;
  }
  il2cpp::Object* PointsText()
  { return CardText<"_progressBarText">(); }
  // SetPlayerScore and SetPlayerRank use the footer instead of the milestone progress bar.
  il2cpp::Object* PlayerScoreText()
  { return CardText<"_subText">(); }
  il2cpp::Object* PlayerRankText()
  { return CardText<"_mainText">(); }
  il2cpp::Object* EventCountText()
  { return CardText<"_upperText">(); }

  // This is the predicate used for the Claim button. A full bar or a notification pip is insufficient.
  static il2cpp::CallResult<bool> TryClaimable(EventModel* event)
  {
    using Predicates = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Tournaments", "TournamentListPredicates">;
    return Predicates::TryCall<"IsClaimableEvent", bool(EventModel*, bool)>(event, false);
  }
};

// The shop list shared by the Refinery, gifts and other stores.
struct ShopListScrollerViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "ShopListScrollerViewController">;

  TournamentShopContext* TournamentShop()
  {
    auto* context = Get<"CanvasContext", il2cpp::Object*>();
    return context ? context->As<TournamentShopContext>() : nullptr;
  }
  DrawerWidget* selectionDrawerWidget()
  { return Field<"_selectionDrawerWidget", DrawerWidget*>(); }
  RefineSelectionHeader* refineSelectionHeader()
  { return Field<"_bundleSelectionHeader", RefineSelectionHeader*>(); }
  // The card grid; its data are BundleContexts.
  BaseListContainer* bundleScroller()
  { return Field<"_bundleScroller", BaseListContainer*>(); }
  // Sorts the store's offers again and regenerates the cards; `instant` skips their entry animation.
  void RegenerateSortedBundles(bool instant)
  { Call<"RegenerateSortedBundles", void(bool)>(instant); }

  // These native routines write to the contexts, so supply only the newly created offer cards.
  bool PrepareSearchOfferCards(il2cpp::Object* contexts)
  {
    return TryCall<"SetBundlesInstantAnimation", void(bool, il2cpp::Object*)>(true, contexts)
           && TryCall<"SetBundleClaimSemaphoreIdentifiers", void(il2cpp::Object*)>(contexts);
  }
};

// The shop's offer catalog, reveal sequences, and popups.
using ShopSceneManager = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "ShopSceneManager">;

inline auto BuildShopOfferCards(il2cpp::List<Bundle*>* offers)
{
  return ShopSceneManager::Call<"GetBundleContexts", il2cpp::List<il2cpp::Object*>*(il2cpp::Object*, il2cpp::Object*)>(
      offers, nullptr);
}

// The forbidden tech inventory tiles and the large selected-item panel.
struct ForbiddenTechInventoryItemWidget : Widget<InventoryItem> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ForbiddenTechs", "ForbiddenTechInventoryItemWidget">;

  // ForbiddenTechInventoryItemWidget.WidgetType.
  enum class Type : int32_t {
    ScrollerEntry = 0,
    LargeShowcase = 1,
  };

  Type widgetType()
  { return Field<"_widgetType", Type>(); }
  // SmartScroller
  unity::Component* buffListScroller()
  { return Field<"_buffListScroller", unity::Component*>(); }
  TextLocalizer* name()
  { return Field<"_name", TextLocalizer*>(); }
};

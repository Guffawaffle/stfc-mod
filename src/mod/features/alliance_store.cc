// ui.show_alliance_games_research controls native material research tooltips.
// Currency and post-purchase refresh remain active independently of that setting.
#include "config.h"
#include "features/features.h"
#include "game/alliance_store_research.h"
#include "game/app.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>

#include <chrono>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace
{
namespace store_game                       = alliance_store_game;
using Clock                                = std::chrono::steady_clock;
constexpr int kResearchRefreshAttempts     = 4;
bool          alliance_store_catalog_ready = false;

struct AllianceStoreWork {
  il2cpp::GcHandle  source, native_template;
  uint64_t          epoch   = 0;
  bool              pending = false, currency = false, refreshing_currency = false, layout = false;
  Clock::time_point due{};
  bool              research_enabled = true, research_pending = false, template_only = false;
  int               research_attempts = 0;
  Clock::time_point research_due{}, notice_due{};
};
// Retained managed handles must not be freed by process static destructors after IL2CPP shuts down.
auto& alliance_store_work     = *new AllianceStoreWork;
auto& alliance_research_index = *new store_game::ResearchMaterialIndex;

enum class ResearchUpdate { Unchanged, Upgraded, Annotated, Restored, Unavailable, Failed };

bool SameStoreItem(StoreInventoryTooltip* tooltip, InventoryItem* item)
{
  const auto alive = unity::TryAlive(tooltip);
  if (!alive || !alive.value)
    return false;
  const auto current = tooltip->TryCall<"get_Context", InventoryItem*>();
  return current && current.value == item;
}

// Weak component identity survives pooled reuse without retaining a scene. Only
// the original serialized assets stay rooted while our replacement is bound.
struct StoreResearchNotice {
  il2cpp::GcHandle            item, previous_text, published_text;
  store_game::OverridableBool show_description{};
  bool                        override_locale = false;
};
struct OwnedStoreTooltip {
  il2cpp::GcHandle                     widget, plain, action, store;
  il2cpp::GcHandle                     search, locale, settings;
  bool                                 bound = false, plain_enabled = true, retiring = false;
  bool                                 restore_pending = false;
  uint64_t                             generation = 0;
  std::shared_ptr<StoreResearchNotice> notice;
};
auto& alliance_store_tooltips = *new std::vector<std::shared_ptr<OwnedStoreTooltip>>;

std::shared_ptr<OwnedStoreTooltip> OwnedTooltip(StoreInventoryTooltip* tooltip)
{
  if (!tooltip)
    return nullptr;
  for (auto& entry : alliance_store_tooltips)
    if (entry->widget.Get() == tooltip)
      return entry;
  return nullptr;
}

bool RestoreStoreNotice(OwnedStoreTooltip& entry)
{
  const auto notice = entry.notice;
  if (!notice)
    return true;
  store_game::Roots roots;
  auto*             widget = roots.Keep(entry.widget.Get<StoreInventoryTooltip>());
  auto*             plain  = roots.Keep(entry.plain.Get<StoreTooltipTrigger>());
  if (!roots.healthy)
    return false;
  if (!widget || !plain) {
    entry.notice.reset();
    return true;
  }
  const auto alive = unity::TryAlive(widget);
  if (!alive)
    return false;
  auto& f = store_game::Members();
  if (!alive.value || f.trigger.Read(widget) != plain || f.action.Read(widget)) {
    // A replacement component owner is outside our plain-tooltip arrangement.
    entry.notice.reset();
    return true;
  }
  const auto item = widget->TryCall<"get_Context", InventoryItem*>();
  if (!item)
    return false;
  const bool same_item = item.value && item.value == notice->item.Get();
  const auto shown     = f.show_description.Read(plain);
  bool       ok        = true;
  if (shown.serialized == notice->show_description.serialized && shown.current && shown.modified)
    ok &= f.show_description.Write(plain, notice->show_description);
  if (f.override_locale.Read(plain))
    ok &= f.override_locale.Write(plain, notice->override_locale);
  if (!ok)
    return false;
  const bool owns_text =
      f.description_override.Read(plain) == reinterpret_cast<Il2CppString*>(notice->published_text.Get());
  // Native resource refresh replaces only the text, not the flags above. Leave
  // that fresh body intact while retiring each of our still-owned overrides.
  if (owns_text
      && !f.description_override.Write(plain, same_item ? reinterpret_cast<Il2CppString*>(notice->previous_text.Get())
                                                        : nullptr))
    return false;
  entry.notice.reset();
  // Never put the previous material's body onto a reused card.
  return !owns_text || same_item || widget->TryCall<"UpdateTooltipDescription", void()>().succeeded;
}

bool RestoreStoreTooltip(OwnedStoreTooltip& entry)
{
  entry.restore_pending = false;
  if (!entry.bound && !entry.notice)
    return true;
  if (entry.retiring)
    return false;
  ++entry.generation; // Any in-flight setup loses publication authority.
  entry.retiring = true;
  struct ClearRetiring {
    bool& value;
    ~ClearRetiring()
    { value = false; }
  } clear{entry.retiring};
  if (!RestoreStoreNotice(entry))
    return false;
  if (!entry.bound)
    return true;
  store_game::Roots roots;
  auto*             widget = roots.Keep(entry.widget.Get<StoreInventoryTooltip>());
  auto*             plain  = roots.Keep(entry.plain.Get<StoreTooltipTrigger>());
  auto*             action = roots.Keep(entry.action.Get<StoreTooltipAction>());
  const auto        alive  = unity::TryAlive(widget);
  if (!roots.healthy || !widget || !plain || !action || !alive)
    return false;
  if (!alive.value) {
    entry.bound = false;
    entry.search.Reset();
    entry.locale.Reset();
    entry.settings.Reset();
    return true;
  }
  auto& f = store_game::Members();
  if ((f.trigger.Read(widget) != plain && f.trigger.Read(widget) != action)
      || (f.action.Read(widget) && f.action.Read(widget) != action)) {
    // A new native owner replaced our arrangement. Disable only our component;
    // never overwrite the replacement owner's fields or enabled state.
    (void)store_game::Enabled(action, false);
    entry.bound = false;
    entry.search.Reset();
    entry.locale.Reset();
    entry.settings.Reset();
    return true;
  }
  bool ok = store_game::Enabled(action, false);
  ok &= f.trigger.Write(widget, plain);
  ok &= f.action.Write(widget, nullptr);
  ok &= f.search.Write(widget, entry.search.Get<StoreActionLocale>());
  ok &= f.locale.Write(widget, entry.locale.Get<StoreActionLocale>());
  ok &= f.settings.Write(widget, entry.settings.Get<StoreActionLocales>());
  ok &= widget->TryCall<"UpdateTooltipDescription", void()>().succeeded;
  ok &= store_game::Enabled(plain, entry.plain_enabled);
  if (ok) {
    entry.bound = false;
    entry.search.Reset();
    entry.locale.Reset();
    entry.settings.Reset();
  }
  return ok;
}

std::shared_ptr<OwnedStoreTooltip> OwnStoreTooltip(StoreInventoryTooltip* widget, StoreTooltipTrigger* plain,
                                                   il2cpp::Object* store)
{
  auto entry = OwnedTooltip(widget);
  if (entry && (entry->bound || entry->notice || entry->retiring))
    return entry;
  auto widget_handle = il2cpp::GcHandle::Weak(widget);
  auto plain_handle  = il2cpp::GcHandle::Weak(plain);
  auto store_handle  = il2cpp::GcHandle::Weak(store);
  if (!widget_handle || !plain_handle || !store_handle)
    return nullptr;
  if (!entry) {
    entry = std::make_shared<OwnedStoreTooltip>();
    alliance_store_tooltips.push_back(entry);
  }
  entry->widget = std::move(widget_handle);
  entry->plain  = std::move(plain_handle);
  entry->store  = std::move(store_handle);
  return entry;
}

ResearchUpdate AnnotateStoreTooltip(StoreInventoryTooltip* widget, StoreTooltipTrigger* plain, InventoryItem* item,
                                    il2cpp::Object* store, const auto& same_item)
{
  auto owned = OwnStoreTooltip(widget, plain, store);
  if (!owned || owned->retiring)
    return ResearchUpdate::Unavailable;
  auto&      f          = store_game::Members();
  const auto generation = ++owned->generation;
  auto       current    = [&] {
    return same_item() && !owned->retiring && owned->generation == generation && f.trigger.Read(widget) == plain
           && !f.action.Read(widget);
  };
  // Native refresh preserves the material's ordinary localized description,
  // including maximum/timer details, before we add the passive status.
  if (!widget->TryCall<"UpdateTooltipDescription", void()>() || !current())
    return ResearchUpdate::Unavailable;
  store_game::Roots roots;
  const auto        body = store_game::Description(plain, roots);
  if (!body || !current())
    return ResearchUpdate::Unavailable;
  auto  notice   = std::make_shared<StoreResearchNotice>();
  auto* previous = roots.Keep(f.description_override.Read(plain));
  auto  text     = il2cpp::ToUtf8(body.value);
  if (!text.empty())
    text += "\n\n";
  text += "No Available Research";
  auto* published = roots.Keep(il2cpp::NewString(text));
  if (!roots.healthy || !published || !current())
    return ResearchUpdate::Unavailable;
  notice->item           = il2cpp::GcHandle::Weak(item);
  notice->previous_text  = il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(previous));
  notice->published_text = il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(published));
  if (!notice->item || (previous && !notice->previous_text) || !notice->published_text)
    return ResearchUpdate::Unavailable;
  notice->show_description = f.show_description.Read(plain);
  notice->override_locale  = f.override_locale.Read(plain);
  owned->notice            = notice;
  const store_game::OverridableBool shown{notice->show_description.serialized, true, true};
  if (!f.description_override.Write(plain, published) || !f.show_description.Write(plain, shown)
      || !f.override_locale.Write(plain, true) || !current() || owned->notice != notice) {
    (void)RestoreStoreTooltip(*owned);
    return ResearchUpdate::Failed;
  }
  return ResearchUpdate::Annotated;
}

ResearchUpdate ReconcileRewardTooltip(StoreInventoryTooltip* tooltip, il2cpp::Object* store, const auto& current_owner,
                                      const auto& find_donor, store_game::ResearchChecks& checks)
{
  auto owned = OwnedTooltip(tooltip);
  // Remove only our text before any eligibility decision or appearance copy.
  // Unknown data must leave the ordinary tooltip, never a stale negative.
  const bool had_notice = owned && owned->notice;
  if (had_notice && !RestoreStoreTooltip(*owned))
    return ResearchUpdate::Failed;
  if (!Config::Get().ui.show_alliance_games_research)
    return owned && owned->bound ? (RestoreStoreTooltip(*owned) ? ResearchUpdate::Restored : ResearchUpdate::Failed)
           : had_notice          ? ResearchUpdate::Restored
                                 : ResearchUpdate::Unchanged;
  store_game::Roots roots;
  if (!roots.Keep(tooltip))
    return ResearchUpdate::Unavailable;
  const auto alive = unity::TryAlive(tooltip);
  const auto observed =
      alive && alive.value ? tooltip->TryCall<"get_Context", InventoryItem*>() : il2cpp::CallResult<InventoryItem*>{};
  auto* item      = observed ? roots.Keep(observed.value) : nullptr;
  auto  same_item = [&] {
    if (!store || !current_owner() || !Config::Get().ui.show_alliance_games_research)
      return false;
    const auto live_store = unity::TryAlive(store);
    return live_store && live_store.value && SameStoreItem(tooltip, item) && current_owner()
           && Config::Get().ui.show_alliance_games_research;
  };
  if (!item) {
    if (owned && owned->bound && !RestoreStoreTooltip(*owned))
      return ResearchUpdate::Failed;
    return ResearchUpdate::Unavailable;
  }
  auto* plain = store_game::PlainComponent(tooltip, roots);
  if (!plain)
    return ResearchUpdate::Unchanged;
  auto& f           = store_game::Members();
  auto* old_action  = roots.Keep(f.action.Read(tooltip));
  auto* old_trigger = roots.Keep(f.trigger.Read(tooltip));
  // Existing native action components and unrelated arrangements remain native.
  if (!roots.healthy || (old_action && (!owned || owned->action.Get() != old_action))
      || (old_action ? old_trigger != old_action : old_trigger != plain))
    return ResearchUpdate::Unchanged;
  const auto research = store_game::ResearchForReward(item, checks);
  if (!research) {
    if (owned && owned->bound && !RestoreStoreTooltip(*owned))
      return ResearchUpdate::Failed;
    return ResearchUpdate::Unavailable;
  }
  if (!same_item())
    return ResearchUpdate::Unavailable;
  if (research.value != store_game::ResearchAvailability::kAvailable) {
    if (owned && owned->bound && !RestoreStoreTooltip(*owned))
      return ResearchUpdate::Failed;
    if (!same_item())
      return ResearchUpdate::Unavailable;
    if (research.value == store_game::ResearchAvailability::kNoneAvailable)
      return AnnotateStoreTooltip(tooltip, plain, item, store, same_item);
    return ResearchUpdate::Unchanged;
  }
  auto* donor = find_donor();
  if (!donor)
    return ResearchUpdate::Unavailable;
  auto*      search        = roots.Keep(f.search.Read(donor));
  auto*      locale        = roots.Keep(f.locale.Read(donor));
  auto*      settings      = roots.Keep(f.settings.Read(donor));
  auto*      loader        = roots.Keep(f.loader.Read(plain));
  const auto plain_enabled = plain->TryCall<"get_enabled", bool>();
  if (!roots.healthy || !search || !loader || !plain_enabled || !same_item())
    return ResearchUpdate::Unavailable;
  auto* action = store_game::ActionComponent(tooltip, false, roots);
  // Reuse only the disabled component this feature previously added.
  if (action && (!owned || owned->action.Get() != action))
    return ResearchUpdate::Unchanged;
  owned = OwnStoreTooltip(tooltip, plain, store);
  if (!owned || owned->retiring)
    return ResearchUpdate::Unavailable;
  if (!action)
    action = store_game::ActionComponent(tooltip, true, roots);
  if (!action)
    return ResearchUpdate::Unavailable;
  if (owned->action.Get() != action) {
    owned->action = il2cpp::GcHandle::Weak(action);
    if (!owned->action) {
      store_game::Enabled(action, false);
      return ResearchUpdate::Unavailable;
    }
  }
  const bool previously_bound = owned->bound;
  if (!owned->bound) {
    auto retain = []<typename T>(T* value, il2cpp::GcHandle& handle) {
      handle = il2cpp::GcHandle::Strong(value);
      return !value || (handle && handle.Get() == value);
    };
    if (!retain(f.search.Read(tooltip), owned->search) || !retain(f.locale.Read(tooltip), owned->locale)
        || !retain(f.settings.Read(tooltip), owned->settings)) {
      owned->search.Reset();
      owned->locale.Reset();
      owned->settings.Reset();
      store_game::Enabled(action, false);
      return ResearchUpdate::Unavailable;
    }
    owned->store = il2cpp::GcHandle::Weak(store);
    if (!owned->store || owned->store.Get() != store) {
      owned->search.Reset();
      owned->locale.Reset();
      owned->settings.Reset();
      store_game::Enabled(action, false);
      return ResearchUpdate::Unavailable;
    }
    owned->plain_enabled = plain_enabled.value;
    owned->bound         = true;
  }
  const auto generation = ++owned->generation;
  auto current = [&] { return same_item() && owned->bound && !owned->retiring && owned->generation == generation; };
  struct Rollback {
    std::shared_ptr<OwnedStoreTooltip> entry;
    bool                               committed = false;
    ~Rollback()
    {
      if (!committed)
        (void)RestoreStoreTooltip(*entry);
    }
  } rollback{owned};

  if (!store_game::Enabled(action, false) || !store_game::CopyAppearance(plain, action, roots) || !current()
      || !f.search.Write(tooltip, search) || !f.locale.Write(tooltip, locale) || !f.settings.Write(tooltip, settings)
      || !f.trigger.Write(tooltip, action) || !f.action.Write(tooltip, action)
      || !tooltip->TryCall<"UpdateTooltipDescription", void()>() || !current()
      || !tooltip->TryCall<"SetupActionTooltipTrigger", void()>() || !current() || !store_game::Enabled(plain, false)
      || !store_game::Enabled(action, true) || !current())
    return ResearchUpdate::Failed;
  const auto enabled = action->TryCall<"get_enabled", bool>();
  if (!current() || !enabled || !enabled.value || f.trigger.Read(tooltip) != action || f.action.Read(tooltip) != action)
    return ResearchUpdate::Failed;
  rollback.committed = true;
  return previously_bound ? ResearchUpdate::Unchanged : ResearchUpdate::Upgraded;
}

// Our own upgraded rewards have the same fields, but lose them on reuse.
bool NativeStoreTemplate(StoreInventoryTooltip* widget)
{
  auto& f = store_game::Members();
  return f.action.Read(widget) && f.search.Read(widget) && !OwnedTooltip(widget) && unity::Alive(widget);
}

// Cache misses only for this pass. A later bind or retry can supply the native
// template. Keep successful matches weak and scoped to the current store.
using StoreDonor = std::optional<StoreInventoryTooltip*>;

StoreInventoryTooltip* StoreTemplate(store_game::Roots& roots)
{
  auto&      work   = alliance_store_work;
  const auto epoch  = work.epoch;
  auto*      cached = roots.Keep(work.native_template.Get<StoreInventoryTooltip>());
  if (cached && NativeStoreTemplate(cached))
    return cached;
  if (!roots.healthy || epoch != work.epoch)
    return nullptr;
  work.native_template.Reset();
  auto* donor = store_game::Template(roots, NativeStoreTemplate);
  if (donor && epoch == work.epoch)
    work.native_template = il2cpp::GcHandle::Weak(donor);
  return donor;
}

ResearchUpdate ReconcileStoreTooltip(StoreInventoryTooltip* tooltip, StoreDonor& donor,
                                     store_game::Roots& pass_roots, store_game::ResearchChecks& checks)
{
  store_game::Roots roots;
  const auto        epoch = alliance_store_work.epoch;
  auto*             store = roots.Keep(alliance_store_work.source.Get<AllianceStoreScroller>());
  auto current    = [&] { return alliance_store_work.epoch == epoch && alliance_store_work.source.Get() == store; };
  auto find_donor = [&] {
    if (!donor)
      donor = StoreTemplate(pass_roots);
    return *donor;
  };
  return ReconcileRewardTooltip(tooltip, store, current, find_donor, checks);
}

// --- Standard shop lists ---

// A list can outlive its screen, and several lists can coexist. Track the
// reward slot of each bound card, never a child tooltip (which can be a price).
struct ShopResearchCard {
  il2cpp::GcHandle                 card, owner, reward;
  std::weak_ptr<OwnedStoreTooltip> publication;
  int                              attempts = kResearchRefreshAttempts;
};
auto&     shop_research_cards   = *new std::vector<std::shared_ptr<ShopResearchCard>>;
SectionID shop_research_section = SectionID::AppInit;

bool ResearchShopSection(SectionID section)
{
  return section == SectionID::Shop_MainFactions || section == SectionID::Shop_Holodeck
         || section == SectionID::Shop_AllianceChests || section == SectionID::Shop_List
         || section == SectionID::Shop_Bundle_List || section == SectionID::Shop_Search;
}

void ForgetShopResearchCard(BundleDataWidget* card)
{
  std::erase_if(shop_research_cards, [card](const auto& entry) {
    auto* observed = entry->card.Get();
    if (observed && observed != card)
      return false;
    entry->card.Reset(); // Revoke in-flight work even on same-item pooled reuse.
    return true;
  });
}

bool StoreNoticeChanged(const OwnedStoreTooltip& entry)
{
  if (!entry.notice)
    return false;
  auto* plain = entry.plain.Get<StoreTooltipTrigger>();
  return !plain
         || store_game::Members().description_override.Read(plain)
                != reinterpret_cast<Il2CppString*>(entry.notice->published_text.Get());
}

void RefreshShopResearch(SectionID section, const auto& visible)
{
  const bool changed   = std::exchange(shop_research_section, section) != section;
  const bool supported = ResearchShopSection(section);
  if (!changed && !supported
      && std::ranges::none_of(alliance_store_tooltips, [](const auto& owned) { return owned->restore_pending; }))
    return;
  auto&                                 fields = store_game::Members();
  store_game::Roots                     pass_roots;
  store_game::ResearchChecks            checks{alliance_research_index};
  std::optional<StoreInventoryTooltip*> donor;
  auto                                  find_donor = [&] {
    if (!donor)
      donor = store_game::Template(pass_roots, NativeStoreTemplate);
    return *donor;
  };
  // Native setup can release or rebind a card while a pass is running.
  const auto cards = shop_research_cards;
  for (const auto& entry : cards) {
    auto owned = entry->publication.lock();
    if (changed)
      entry->attempts = kResearchRefreshAttempts;
    if (owned && (changed || owned->restore_pending) && entry->card.Get() && owned->store.Get() == entry->owner.Get()) {
      // RefreshBundle can replace the card observation while the same tooltip still needs restoring.
      owned->restore_pending = !RestoreStoreTooltip(*owned);
      if (owned->restore_pending)
        continue;
    }
    if (!supported || !Config::Get().ui.show_alliance_games_research)
      continue;
    if (!entry->attempts && (!owned || !StoreNoticeChanged(*owned)))
      continue;
    store_game::Roots roots;
    auto*             card   = roots.Keep(entry->card.Get<BundleDataWidget>());
    auto*             owner  = roots.Keep(entry->owner.Get<ShopListScrollerViewController>());
    auto*             widget = roots.Keep(entry->reward.Get<StoreInventoryTooltip>());
    if (!card || !owner || !widget || !unity::Alive(card) || !unity::Alive(owner) || !visible(owner))
      continue;
    auto current = [&] {
      return entry->card.Get() == card && fields.bundle_owner.Read(card) == owner
             && fields.bundle_tooltip.Read(card) == widget;
    };
    if (!current())
      continue;
    if (entry->attempts)
      --entry->attempts;
    auto result        = ReconcileRewardTooltip(widget, owner, current, find_donor, checks);
    entry->publication = OwnedTooltip(widget);
    if (result != ResearchUpdate::Unavailable && result != ResearchUpdate::Failed)
      entry->attempts = 0;
  }
}

void QueueStore(AllianceStoreScroller* source, bool currency)
{
  if (!store_game::IsStore(source))
    return;
  auto& work = alliance_store_work;
  if (work.source.Get() != source) {
    work.native_template.Reset();
    work.source = il2cpp::GcHandle::Weak(source);
    ++work.epoch;
  }
  if (!work.source)
    return;
  // Debounce through separate-frame native card spawning.
  if (work.template_only)
    work.research_pending = work.template_only = false;
  work.due     = Clock::now() + std::chrono::milliseconds(250);
  work.pending = true;
  work.currency |= currency && !work.refreshing_currency;
  work.layout |= currency && !work.refreshing_currency;
}

void AllianceStoreScroller_OnDidBindCanvasContext_Hook(auto original, AllianceStoreScroller* self)
{
  original(self);
  std::erase_if(alliance_store_tooltips, [](auto& entry) { return !entry->widget.Get(); });
  QueueStore(self, true);
}

void AllianceStoreScroller_OnAboutToReleaseCanvasContext_Hook(auto original, AllianceStoreScroller* self)
{
  auto& work = alliance_store_work;
  if (work.source.Get() == self) {
    work.native_template.Reset();
    work.source.Reset();
    work.pending = work.currency = work.layout = false;
    ++work.epoch;
  }
  // Native restoration can reenter bind/pruning. Keep stable entry custody and
  // invalidate the source before the first such callback.
  const auto entries = alliance_store_tooltips;
  for (auto& entry : entries)
    if (entry->store.Get() == self)
      (void)RestoreStoreTooltip(*entry);
  original(self);
}

void ShopListScrollerViewController_RegenerateSortedBundles_Hook(auto original, ShopListScrollerViewController* self,
                                                                 bool instant)
{
  auto owner = il2cpp::GcHandle::Strong(self);
  original(self, instant);
  auto* controller = owner.Get<ShopListScrollerViewController>();
  if (!controller || !unity::Alive(controller))
    return;
  StoreSearchRegenerated(controller);
  UiScaleCatalogRegenerated(controller);
  for (const auto& entry : shop_research_cards)
    if (entry->owner.Get() == controller)
      entry->attempts = kResearchRefreshAttempts;
  if (alliance_store_catalog_ready && Config::Get().patches.alliancegamesstorehooks && store_game::IsStore(controller)
      && !alliance_store_work.refreshing_currency)
    QueueStore(reinterpret_cast<AllianceStoreScroller*>(controller), true);
}

void BundleDataWidget_OnAboutToReleaseContext_Hook(auto original, BundleDataWidget* self)
{
  BulkOfferBinding(self, false);
  ForgetShopResearchCard(self);
  auto* tooltip = store_game::Members().bundle_tooltip.Read(self);
  if (auto entry = OwnedTooltip(tooltip))
    (void)RestoreStoreTooltip(*entry);
  original(self);
}

void QueueStoreCard(BundleDataWidget* self)
{
  BulkOfferBinding(self, true);
  // Native OnDidBindContext sets this AFTER SetupTooltip. Never use the
  // RefreshBundle argument or a pre-bind owner as current-card identity.
  auto* owner = store_game::Members().bundle_owner.Read(self);
  ForgetShopResearchCard(self);
  if (owner && alliance_store_work.source.Get() == owner) {
    QueueStore(reinterpret_cast<AllianceStoreScroller*>(owner), false);
    return;
  }
  if (!owner || owner->klass != ShopListScrollerViewController::Class::Raw())
    return;
  auto* reward = store_game::Members().bundle_tooltip.Read(self);
  if (!reward)
    return;
  auto entry         = std::make_shared<ShopResearchCard>();
  entry->card        = il2cpp::GcHandle::Weak(self);
  entry->owner       = il2cpp::GcHandle::Weak(owner);
  entry->reward      = il2cpp::GcHandle::Weak(reward);
  entry->publication = OwnedTooltip(reward);
  if (entry->card && entry->owner && entry->reward)
    shop_research_cards.push_back(std::move(entry));
}
void BundleDataWidget_RefreshBundle_Hook(auto original, BundleDataWidget* self, Bundle* bundle)
{
  original(self, bundle);
  QueueStoreCard(self);
}
void BundleDataWidget_OnDidBindContext_Hook(auto original, BundleDataWidget* self)
{
  original(self);
  QueueStoreCard(self);
}

void AllianceStoreFrame()
{
  auto&      work             = alliance_store_work;
  const auto now              = Clock::now();
  const bool research_enabled = Config::Get().ui.show_alliance_games_research;
  if (research_enabled != work.research_enabled) {
    work.native_template.Reset();
    shop_research_section  = SectionID::AppInit;
    work.notice_due        = {};
    work.research_enabled  = research_enabled;
    work.template_only     = false;
    work.research_pending  = true;
    work.research_attempts = 0;
    work.research_due      = {};
  }
  const bool research_pending = work.research_pending && now >= work.research_due;
  if (research_pending) {
    work.research_due = now + std::chrono::milliseconds(250);
    if (!research_enabled) {
      work.research_pending = false;
      // Restoration may reenter native bind/pruning, and must work even while
      // Settings obscures the store or its eligibility data is unavailable.
      const auto entries = alliance_store_tooltips;
      for (const auto& entry : entries)
        if ((entry->bound || entry->notice) && !RestoreStoreTooltip(*entry))
          work.research_pending = true;
    }
  }
  const bool store_pending = work.pending && now >= work.due;
  // InventoryTooltip refreshes independently on resource updates. At most four
  // times a second, check only publications we own; unchanged notices require
  // no pool scan, eligibility query, localization or string allocation.
  bool notice_pass = false;
  if (research_enabled && now >= work.notice_due) {
    work.notice_due = now + std::chrono::milliseconds(250);
    if (!shop_research_cards.empty()) {
      ForgetShopResearchCard(nullptr);
      std::erase_if(alliance_store_tooltips, [](const auto& entry) { return !entry->widget.Get(); });
      RefreshShopResearch(Hub::CurrentSection(), [](ShopListScrollerViewController* owner) {
        auto* view = owner->As<unity::Behaviour>();
        return view && CanvasController::OnScreen(view);
      });
    }
    if (!work.pending && !work.research_pending && work.source.Get())
      notice_pass = std::ranges::any_of(alliance_store_tooltips, [](const auto& entry) {
        return entry->store.Get() == alliance_store_work.source.Get() && StoreNoticeChanged(*entry);
      });
  }
  if (!store_pending && !(research_pending && research_enabled) && !notice_pass)
    return;
  const bool currency = store_pending && std::exchange(work.currency, false);
  const bool layout   = store_pending && std::exchange(work.layout, false);
  if (store_pending)
    work.pending = false;
  const auto epoch           = work.epoch;
  auto*      observed_source = work.source.Get<AllianceStoreScroller>();
  if (!observed_source) {
    // The next native store bind already schedules its own pass. Do not keep
    // polling while the user is elsewhere with no retained live store.
    if (research_enabled)
      work.research_pending = false;
    return;
  }
  store_game::Roots roots;
  auto*             source = roots.Keep(observed_source);
  const auto        alive  = unity::TryAlive(source);
  if (alive && !alive.value && research_enabled)
    work.research_pending = false;
  const auto observed = source && alive && alive.value
                            ? source->TryCall<"get_AllianceGamesContext", AllianceStoreContext*>()
                            : il2cpp::CallResult<AllianceStoreContext*>{};
  auto*      context  = observed ? roots.Keep(observed.value) : nullptr;
  const auto active   = context ? context->TryCall<"get_IsShopViewActive", bool>() : il2cpp::CallResult<bool>{};
  if (!context || !active || !active.value)
    return;
  if (work.epoch != epoch || work.source.Get() != source)
    return;
  auto& fields = store_game::Members();
  auto* smart  = roots.Keep(fields.scroller.Read(source));
  if (smart && (fields.regenerating.Read(smart) || fields.spawning.Read(smart) || fields.initializing.Read(smart))) {
    work.pending |= store_pending;
    work.currency |= currency;
    work.layout |= layout;
    work.due = Clock::now() + std::chrono::milliseconds(250);
    return;
  }
  store_game::ResearchChecks checks{alliance_research_index};
  StoreDonor                 donor;
  // While waiting solely for the template, avoid walking the pool and
  // recalculating eligibility until the template actually arrives.
  if (research_pending && work.template_only) {
    donor = StoreTemplate(roots);
    if (work.epoch != epoch || work.source.Get() != source || !work.template_only)
      return;
    if (!*donor) {
      work.research_pending = work.template_only = ++work.research_attempts < kResearchRefreshAttempts;
      return;
    }
    work.template_only = false;
  }
  // A native bind or changed notice can precede the template. Give discovery
  // the same bounded retry window as a settings change, without replaying
  // currency or layout updates. Never restart an existing retry budget.
  auto retry_missing_template = [&] {
    if (donor && !*donor && !work.pending && !work.research_pending && work.epoch == epoch && work.source.Get() == source
        && Config::Get().ui.show_alliance_games_research) {
      work.research_pending = work.template_only = true;
      work.research_attempts = 1;
      work.research_due      = Clock::now() + std::chrono::milliseconds(250);
    }
  };
  if (notice_pass) {
    // Native calls can reenter store release/bind. Retain stable owner entries
    // and recheck source authority before touching the next changed card.
    const auto entries = alliance_store_tooltips;
    for (const auto& entry : entries) {
      if (work.epoch != epoch || work.source.Get() != source || !Config::Get().ui.show_alliance_games_research)
        return;
      const auto notice = entry->notice;
      if (!notice || entry->retiring || entry->store.Get() != source)
        continue;
      auto* plain = entry->plain.Get<StoreTooltipTrigger>();
      if (plain
          && fields.description_override.Read(plain) == reinterpret_cast<Il2CppString*>(notice->published_text.Get()))
        continue;
      store_game::Roots card_roots;
      if (auto* widget = card_roots.Keep(entry->widget.Get<StoreInventoryTooltip>()))
        (void)ReconcileStoreTooltip(widget, donor, roots, checks);
      else if (card_roots.healthy)
        (void)RestoreStoreTooltip(*entry);
    }
    retry_missing_template();
    return;
  }
  bool position_notified = false;
  if (layout && smart) {
    const auto position   = store_game::NormalizedPosition(smart);
    const auto live_smart = unity::TryAlive(smart);
    if (position && live_smart && live_smart.value && work.epoch == epoch && work.source.Get() == source
        && fields.scroller.Read(source) == smart) {
      position_notified = store_game::NotifyPosition(smart, position.value);
    }
  }
  if (work.epoch != epoch || work.source.Get() != source || fields.scroller.Read(source) != smart)
    return;
  auto*      pool  = smart ? roots.Keep(fields.spawned.Read(smart)) : nullptr;
  const auto count = pool ? pool->TryCall<"get_Count", int32_t>() : il2cpp::CallResult<int32_t>{};
  if (!count || count.value < 0)
    return;
  int                    upgraded = 0, restored = 0, unavailable = 0, failed = 0;
  auto*                  tooltip_type = StoreInventoryTooltip::Class::TypeObject();
  if (!tooltip_type)
    return;
  for (int32_t index = 0; index < count.value; ++index) {
    if (work.epoch != epoch || work.source.Get() != source)
      return;
    store_game::Roots card_roots;
    const auto        entry = pool->TryCall<"get_Item", unity::Transform*(int32_t)>(index);
    auto*             rect  = entry ? card_roots.Keep(entry.value) : nullptr;
    const auto        live  = unity::TryAlive(rect);
    if (!rect || !live || !live.value)
      continue;
    const auto tooltip = rect->TryCall<"GetComponentInChildren", StoreInventoryTooltip*>(tooltip_type, true);
    switch (tooltip && tooltip.value ? ReconcileStoreTooltip(tooltip.value, donor, roots, checks)
                                     : ResearchUpdate::Unchanged) {
      case ResearchUpdate::Upgraded:
        ++upgraded;
        break;
      case ResearchUpdate::Restored:
        ++restored;
        break;
      case ResearchUpdate::Unavailable:
        ++unavailable;
        break;
      case ResearchUpdate::Failed:
        ++failed;
        break;
      default:
        break;
    }
  }
  if (work.research_pending && research_enabled && Config::Get().ui.show_alliance_games_research && work.epoch == epoch
      && work.source.Get() == source) {
    // A preference change may beat donor/eligibility readiness without another
    // native bind event. Retry settled failures briefly, never poll permanently
    // for a missing/drifted capability. Native store events can still retry later.
    work.research_pending = (unavailable || failed) && ++work.research_attempts < kResearchRefreshAttempts;
  } else {
    retry_missing_template();
  }
  bool                        refreshed = false;
  il2cpp::CallResult<int32_t> currency_before, currency_after;
  // Native bundle-derived discovery, not a fixed list of currency IDs. An
  // empty/loading store waits for its real data/regeneration event.
  const auto fetching = context->TryCall<"get_IsFetchingBundlesInProgress", bool>();
  const auto bundles  = context->TryCall<"get_BundlesCount", int32_t>();
  if (currency && work.epoch == epoch && work.source.Get() == source && fetching && !fetching.value && bundles
      && bundles.value > 0) {
    work.refreshing_currency = true;
    struct Reset {
      bool& value;
      ~Reset()
      { value = false; }
    } reset{work.refreshing_currency};
    currency_before        = store_game::CurrencyCount(context, roots);
    const auto current     = source->TryCall<"get_AllianceGamesContext", AllianceStoreContext*>();
    const auto live_source = unity::TryAlive(source);
    if (current && current.value == context && live_source && live_source.value && work.epoch == epoch
        && work.source.Get() == source) {
      refreshed      = context->TryCall<"UpdateStoreCurrency", void()>().succeeded;
      currency_after = store_game::CurrencyCount(context, roots);
    }
  }
  if (layout)
    spdlog::info("[AllianceGamesStore] settled layout notification={} (position unchanged)", position_notified);
  const auto visible  = smart->TryCall<"get_VisibleItemsCount", int32_t>();
  const auto position = smart->TryCall<"get_ScrollPosition", float>();
  spdlog::info("[AllianceGamesStore] pool={} upgraded={} restored={} unavailable={} failed={} currency_refresh={} "
               "currencies={}->{} visible={} position={}",
               count.value, upgraded, restored, unavailable, failed, refreshed,
               currency_before ? std::to_string(currency_before.value) : "unavailable",
               currency_after ? std::to_string(currency_after.value) : "unavailable",
               visible ? std::to_string(visible.value) : "unavailable",
               position ? std::to_string(position.value) : "unavailable");
}

bool InstallAllianceGamesStore()
{
  if (!store_game::Members().Resolve() || !EnsureShopCatalogRegeneration())
    return false;
  il2cpp::HookSet hooks("AllianceGamesStore");
  IL2CPP_STAGE(hooks, AllianceStoreScroller::Class::Method<void()>("OnDidBindCanvasContext"),
               AllianceStoreScroller_OnDidBindCanvasContext_Hook);
  IL2CPP_STAGE(hooks, AllianceStoreScroller::Class::Method<void()>("OnAboutToReleaseCanvasContext"),
               AllianceStoreScroller_OnAboutToReleaseCanvasContext_Hook);
  IL2CPP_STAGE(hooks, BundleDataWidget::Class::Method<void(Bundle*)>("RefreshBundle"),
               BundleDataWidget_RefreshBundle_Hook);
  IL2CPP_STAGE(hooks, BundleDataWidget::Class::Method<void()>("OnAboutToReleaseContext"),
               BundleDataWidget_OnAboutToReleaseContext_Hook);
  IL2CPP_STAGE(hooks, BundleDataWidget::Class::Method<void()>("OnDidBindContext"),
               BundleDataWidget_OnDidBindContext_Hook);
  alliance_store_catalog_ready = hooks.Commit();
  return alliance_store_catalog_ready;
}
} // namespace

bool EnsureShopCatalogRegeneration()
{
  // Store search, AT and UI scale share this hook. A feature can install independently of the other consumers.
  static const bool installed = [] {
    il2cpp::HookSet hooks("ShopCatalogRegeneration");
    IL2CPP_STAGE_AT(
        hooks,
        il2cpp::CheckedEntry(ShopListScrollerViewController::Class::Method<void(bool)>("RegenerateSortedBundles")),
        ShopListScrollerViewController_RegenerateSortedBundles_Hook);
    return hooks.Commit();
  }();
  return installed;
}

const Feature kAllianceGamesStore{"AllianceGamesStore", &Config::Patches::alliancegamesstorehooks,
                                  InstallAllianceGamesStore, AllianceStoreFrame};

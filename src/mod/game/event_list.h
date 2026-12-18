#pragma once

#include "inventory.h"

namespace event_list
{
struct TournamentSelectionSectionViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Tournaments", "TournamentSelectionSectionViewController">;
};

struct ManagedList : il2cpp::Object {
  using Class = il2cpp::Class<"mscorlib", "System.Collections", "IList">;
};
using Cards = il2cpp::List<TournamentSelectionCarouselWidgetContext*>;

// Claim All provides a list of ITournament. Resolve accessors on the actual list and check each member at use.
inline il2cpp::List<ServerManagedReference*>* ClaimList(ServerManagedReference* data)
{ return data && data->Is<ManagedList>() ? reinterpret_cast<il2cpp::List<ServerManagedReference*>*>(data) : nullptr; }

inline TournamentViewTabs RootTab(TournamentShopContext* context)
{
  // The nested group screen shares the controller. A failed read must never select the zero-valued root view.
  enum class TournamentViewType : int32_t { TournamentGroup = 0 };
  if (!context)
    return TournamentViewTabs::Unavailable;
  const auto view = context->TryCall<"get_ViewType", TournamentViewType()>();
  return view && view.value == TournamentViewType::TournamentGroup ? context->FollowTab()
                                                                   : TournamentViewTabs::Unavailable;
}

// RefreshCarouselData filters TournamentGroups before handing its full list of contexts to the selectable list.
// Borrow that list for this call only. Instances would miss the cards outside the scroller's viewport.
inline Cards* RootCards(TournamentSelectionCarouselWidget* card, TournamentViewTabs expected)
{
  if (!unity::Alive(card) || card->klass != TournamentSelectionCarouselWidget::Class::Raw())
    return nullptr;
  auto* canvas  = CanvasController::Of(card);
  auto* context = unity::Alive(canvas) ? canvas->Get<"Context", ServerManagedReference*>() : nullptr;
  auto* hub     = context ? context->As<TournamentShopContext>() : nullptr;
  if (expected == TournamentViewTabs::Unavailable || RootTab(hub) != expected)
    return nullptr;
  auto* object = canvas->gameObject();
  auto* view =
      unity::Alive(object) ? object->GetComponentInChildren<TournamentSelectionSectionViewController>() : nullptr;
  if (!unity::Alive(view) || view->Field<"m_context", TournamentShopContext*>() != hub)
    return nullptr;
  auto* list  = view->Field<"_selectableList", SelectableList*>();
  auto* data  = unity::Alive(list) ? list->Get<"Data", ManagedList*>() : nullptr;
  auto* bound = card->Context();
  if (!data || !data->Is<ManagedList>() || !bound)
    return nullptr;

  // Data is declared as IList. Verify every entry and require the initiating card to still belong to this list.
  auto*      cards = reinterpret_cast<Cards*>(data);
  const auto count = cards->TryCall<"get_Count", int32_t()>();
  if (!count || count.value <= 0)
    return nullptr;
  bool found = false;
  for (int32_t i = 0; i < count.value; ++i) {
    auto* item = (*cards)[i];
    if (!item || item->klass != TournamentSelectionCarouselWidgetContext::Class::Raw())
      return nullptr;
    found |= item == bound;
  }
  return found ? cards : nullptr;
}

inline il2cpp::CallResult<bool> TrySolo(EventModel* event)
{ return event ? event->TryCall<"get_IsSoloParticipation", bool()>() : il2cpp::CallResult<bool>{}; }

inline il2cpp::CallResult<bool> TryAlliance(EventModel* event)
{ return event ? event->TryCall<"get_IsAllianceParticipation", bool()>() : il2cpp::CallResult<bool>{}; }

inline int32_t Category(EventModel* event)
{
  const auto result = event->TryCall<"get_Category", EventCategories()>();
  return result ? result.value.value : -1;
}

inline int32_t Term(EventSchedule* schedule)
{
  enum class TournamentTerm : int32_t { Daily, Weekly, Monthly, All };
  const auto result = schedule->TryCall<"get_ScheduleTerm", TournamentTerm()>();
  return result ? static_cast<int32_t>(result.value) : -1;
}
} // namespace event_list

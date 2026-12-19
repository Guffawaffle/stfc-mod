#pragma once

#include "event_list.h"
#include "missions.h"

#include <string_view>

namespace daily_goal_scroll
{
struct Scroller : SmartScrollerBase {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "SmartScroller">;
};

struct Completion : il2cpp::Object {
  using Class = il2cpp::Class<"mscorlib", "System", "Action">;
};

// Called after the Daily list binds, outside SetWidgetData. Use the row's own
// scroller, not the separate milestone strip or a possibly stale mission index.
inline std::string_view Try(MissionDailyWidget* witness, EventModel* goal)
{
  if (!goal || !goal->DailyGoal())
    return "goal";
  if (!unity::Alive(witness) || !witness->isActiveAndEnabled())
    return "pending";
  auto* bound = witness->Goal();
  auto* type  = Scroller::Class::TypeObject();
  auto* list  = type ? witness->Call<"GetComponentInParent", Scroller*>(type) : nullptr;
  if (!unity::Alive(list) || list->klass != Scroller::Class::Raw())
    return "scroller";
  if (!bound || !CanvasController::OnScreen(list))
    return "pending";
  const auto ready = ui_scroller_game::ReadReady(list);
  if (!ready || !ready.value.Idle())
    return "pending";

  // The full backing IList includes offscreen goals. Only use this frame's
  // index if the bound row and the exact goal are both still in this list.
  auto* data  = list->Field<"_data", ServerManagedReference*>();
  auto* items = event_list::ClaimList(data);
  if (!items)
    return "list";
  const auto count = items->TryCall<"get_Count", int32_t()>();
  if (!count)
    return "count";
  int32_t index = -1;
  bool    found = false;
  for (int32_t i = 0; i < count.value; ++i) {
    auto* item  = (*items)[i];
    auto* event = item ? item->As<EventModel>() : nullptr;
    if (!event)
      return "item";
    found |= event == bound;
    if (event == goal) {
      if (index >= 0)
        return "ambiguous";
      index = i;
    }
  }
  if (!found || index < 0 || witness->Goal() != bound || list->Field<"_data", ServerManagedReference*>() != data
      || items->Count() != count.value || (*items)[index] != static_cast<il2cpp::Object*>(goal))
    return "pending";

  // Only omit the callback when this concrete override declares an optional
  // System.Action with a default. No selection, Go or reward action is sent.
  using Scroll                = bool(int32_t, float, float, float, Completion*);
  static const auto* method   = Scroller::Class::Method<Scroll>("TryScrollToIndex").Info();
  constexpr auto     optional = PARAM_ATTRIBUTE_OPTIONAL | PARAM_ATTRIBUTE_HAS_DEFAULT;
  if (!method || method->klass != list->klass || method->parameters_count != 5 || !method->parameters
      || !method->parameters[4] || (method->parameters[4]->attrs & optional) != optional)
    return "callback";
  const auto scroll = list->TryCall<"TryScrollToIndex", Scroll>(index, 0.5f, 0.5f, 0.0f, nullptr);
  return scroll && scroll.value ? "requested" : "scroll";
}
} // namespace daily_goal_scroll

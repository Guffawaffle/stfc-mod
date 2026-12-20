#pragma once

#include "game/app.h"
#include "game/fleet.h"
#include "game/ui.h"

#include <unity/tracker.h>

#include <utility>

namespace lower_decks
{
inline bool Ready(unity::Behaviour* view)
{
  auto* canvas = unity::ActiveAndEnabled(view) ? CanvasController::Of(view) : nullptr;
  if (!canvas || !canvas->Visible())
    return false;
  const auto moving = canvas->TryCall<"get_InTransition", bool()>();
  return moving && !moving.value;
}

// Manage Ships can retain pooled screens. Only press the visible native button that
// shares this row's context. A click never queues navigation for a later screen.
inline bool PressOfficerButton(ShipManagementViewContext* context, const auto& current)
{
  auto binding = il2cpp::GcHandle::Strong(context);
  if (!binding || Hub::CurrentSection() != SectionID::ShipManagement_Details)
    return false;
  il2cpp::GcHandle owner;
  for (auto* candidate : unity::Instances<ShipManagementScreenStateViewController>()) {
    auto root = il2cpp::GcHandle::Strong(candidate);
    if (!root || !Ready(candidate) || candidate->Context() != context)
      continue;
    if (owner)
      return false;
    owner = std::move(root);
  }
  auto* state = owner.Get<ShipManagementScreenStateViewController>();
  if (!state)
    return false;
  auto  button = il2cpp::GcHandle::Strong(state->officerIconButton());
  auto* target = button.Get<unity::Button>();
  if (!target || !unity::ActiveAndEnabled(target))
    return false;
  const auto enabled = target->TryCall<"IsInteractable", bool()>();
  if (!enabled || !enabled.value || !Ready(state) || state->Context() != context
      || state->officerIconButton() != target || Hub::CurrentSection() != SectionID::ShipManagement_Details || !current())
    return false;
  return target->TryCall<"Press", void()>().succeeded;
}
} // namespace lower_decks

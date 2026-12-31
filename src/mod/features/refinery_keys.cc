#include "features/features.h"
#include "features/store_input.h"
#include "game/search_focus.h"
#include "game/shop_choices.h"
#include <unity/input.h>

namespace refinery_keys
{
struct Sidebar : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "ShopCategoryViewController">;
};
struct Element : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "SelectableDisplayElement">;
};
bool Ready(unity::Button* button)
{ return unity::ActiveAndEnabled(button) && button->IsInteractable() && button->gameObject()->activeInHierarchy(); }

bool Move(int direction)
{
  auto* panel = ScreenManager::RegisteredController<Sidebar, shop_choices::Context>();
  if (!panel || !Sidebar::Class::HasField<"_categoryList", SelectableList*>()
      || !Sidebar::Class::Method<void()>("SnapToSelectedElement"))
    return false;
  auto context = panel->TryCall<"get_CanvasContext", shop_choices::Context*>();
  if (!context || !context.value || !context.value->Ready())
    return false;
  auto* list = panel->Field<"_categoryList", SelectableList*>();
  if (!unity::Alive(list))
    return false;
  auto rows  = list->TryCall<"get_Instances", il2cpp::List<il2cpp::Object*>*>();
  auto index = list->TryCall<"get_SelectedIndex", int32_t>();
  if (!rows || !rows.value || !index)
    return false;
  auto n = rows.value->TryCall<"get_Count", int32_t>();
  if (!n || n.value <= 0 || n.value > 512)
    return false;
  const auto target = store_input::Adjacent(index.value, n.value, direction, [&](int i) {
    auto  row     = rows.value->TryCall<"get_Item", il2cpp::Object*(int32_t)>(i);
    auto* element = row && row.value ? row.value->As<Element>() : nullptr;
    if (!element && row && row.value) {
      auto* component = row.value->As<unity::Component>();
      auto* object    = unity::Alive(component) ? component->gameObject() : nullptr;
      element         = object ? object->GetComponent<Element>() : nullptr;
    }
    if (!unity::ActiveAndEnabled(element) || !Element::Class::HasField<"_button", unity::Button*>())
      return false;
    return Ready(element->Field<"_button", unity::Button*>());
  });
  if (target < 0)
    return true;
  if (ShortcutOverlayOpen() || !list->TryCall<"RequestSelect", void(int32_t, bool)>(target, false))
    return false;
  if (unity::ActiveAndEnabled(panel) && !ShortcutOverlayOpen())
    panel->TryCall<"SnapToSelectedElement", void()>();
  return true;
}

bool Claim()
{
  auto* header = CurrentBulkSelectionHeader();
  auto* owner  = shop_choices::CurrentContext(header);
  if (!owner || !owner->Ready()
      || !RefineSelectionHeader::Class::HasField<"_claimBundlesButton", GenericButtonWidget*>())
    return false;
  auto* shop = shop_choices::Manager::Existing();
  if (!unity::Alive(shop) || !shop_choices::Manager::Class::HasField<"_mainContext", shop_choices::Context*>()
      || shop->Field<"_mainContext", shop_choices::Context*>() != owner)
    return false;
  auto* widget = header->Field<"_claimBundlesButton", GenericButtonWidget*>();
  if (!unity::ActiveAndEnabled(widget) || !widget->Interactable())
    return false;
  auto* button = widget->UnityButton();
  if (!Ready(button) || ShortcutOverlayOpen(true) || shop_choices::CurrentContext(header) != owner)
    return false;
  auto* sections = Hub::Sections();
  auto  changing = sections ? sections->TryIsSectionChangeInProgress() : il2cpp::CallResult<bool>{};
  auto  canvas   = CanvasController::TryOf(header);
  auto  top      = ScreenManager::TryGetTopCanvas(0, true);
  if (!changing || changing.value || !shop_choices::Refinery(sections->CurrentSection()) || !canvas || !top
      || canvas.value != top.value || !search_focus::Ready(canvas.value) || !TryReserveBulkClaim())
    return false;
  // One press of the real button. Its cooldown, costs, semaphore and any confirmation remain native.
  button->Press();
  return true;
}
} // namespace refinery_keys

bool RefineryShortcuts()
{
  using K = unity::KeyCode;
  using unity::Key::Down;
  if (BulkClaimMenuOpen() || PullsAheadDetailsOpen()) {
    if (Down(K::Escape) && !ShortcutOverlayOpen()) {
      if (PullsAheadDetailsOpen())
        ClosePullsAheadDetails();
      else
        CloseBulkClaimMenu();
      return true;
    }
    return Down(K::Space) || Down(K::Return) || Down(K::KeypadEnter);
  }
  if (!(Down(K::UpArrow) || Down(K::DownArrow) || Down(K::Space) || Down(K::Return) || Down(K::KeypadEnter))
      || !unity::Application::isFocused())
    return false;
  auto key = store_input::Press(Down(K::UpArrow), Down(K::DownArrow),
                                Down(K::Space) || Down(K::Return) || Down(K::KeypadEnter), unity::Key::IsModified());
  if (key == store_input::Key::None || !shop_choices::Refinery(Hub::CurrentSection())
      || ShortcutOverlayOpen(key == store_input::Key::Claim))
    return false;
  return store_input::Dispatch(key, true, refinery_keys::Move, refinery_keys::Claim);
}

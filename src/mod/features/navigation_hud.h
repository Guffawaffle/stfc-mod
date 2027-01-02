#pragma once

#include "features/event_tracker_style.h"
#include "game/hud.h"
#include "game/navigation.h"
#include "game/ui.h"
#include <cmath>

#include <il2cpp/il2cpp.h>
#include <unity/ui.h>

namespace navigation_hud
{
inline bool TargetVisible(int32_t section)
{
  if (section != int32_t(SectionID::Navigation_System) && section != int32_t(SectionID::Navigation_Galaxy))
    return false;
  auto* navigation = NavigationSectionManager::Instance();
  auto* manager    = unity::Alive(navigation) ? navigation->NavigationManager() : nullptr;
  if (!unity::Alive(manager))
    return false;
  const auto visible = manager->TryObjectViewerVisible();
  return visible && visible.value;
}

// Stay on a scaled HUD canvas with its own input routing, outside the animated Claim contents.
inline unity::RectTransform* TrackerHost(HudAllianceAndNewsViewController* drawer)
{
  auto* strip  = ScreenManager::RegisteredController<HudResources, HudResourcesContext>();
  auto* canvas = CanvasController::Of(strip);
  if (!unity::Alive(canvas))
    canvas = CanvasController::Of(drawer);
  auto* host = unity::Alive(canvas) ? canvas->transform() : nullptr;
  return unity::Alive(host) ? host->As<unity::RectTransform>() : nullptr;
}

inline bool MeasureAnchor(unity::RectTransform* host, unity::RectTransform* drawer, unity::Rect box,
                          event_tracker::HudViewport viewport, event_tracker::TrackerPin& pin)
{
  // Pin the expanded drawer's bottom right once per viewport. Following it every frame
  // would slide the tracker off screen as the player closes Claim.
  if (!pin.Matches(viewport)) {
    const auto rect    = drawer->rect();
    auto       convert = [&](float x) -> std::optional<unity::Vector3> {
      const auto world =
          drawer->TryCall<"TransformPoint", unity::Vector3(unity::Vector3)>(unity::Vector3{x, rect.y, 0});
      if (!world)
        return {};
      const auto local = host->TryCall<"InverseTransformPoint", unity::Vector3(unity::Vector3)>(world.value);
      if (!local)
        return {};
      return local.value;
    };
    const auto left = convert(rect.x);
    const auto edge = convert(rect.x + rect.width);
    if (!left || !edge || !(rect.width > 0 && box.width > 0 && box.height > 0))
      return {};
    const float scale  = (edge->x - left->x) / rect.width;
    const float right  = edge->x - (box.x + box.width);
    const float bottom = edge->y - (box.y + box.height);
    if (!(scale > 0) || !std::isfinite(scale) || !std::isfinite(right) || !std::isfinite(bottom))
      return {};
    pin = {viewport, event_tracker::TrackerPin::DrawerRight(right, scale), bottom, scale, {}};
  }
  return true;
}

// The rounded key-hint background next to the native anomaly button, reused for the panel.
inline unity::Sprite* NativeBackgroundSprite(HudNavigationViewController* nav)
{
  auto* button     = unity::Alive(nav) ? nav->galacticAnomaliesButtonWidget() : nullptr;
  auto* transform  = button ? button->transform() : nullptr;
  auto* parent     = transform ? transform->parent() : nullptr;
  auto* background = parent ? parent->Find("ShortcutKeybindHint/Background") : nullptr;
  auto* object     = background ? background->gameObject() : nullptr;
  auto* image      = object ? object->GetComponent<unity::Image>() : nullptr;
  if (!image)
    return nullptr;
  // ImageSelector applies localized artwork through overrideSprite.
  auto* sprite = image->overrideSprite();
  return sprite ? sprite : image->sprite();
}

inline unity::Image* AddPanelImage(unity::GameObject* object, unity::Color tint, unity::Sprite* sprite)
{
  auto* image = object->AddComponent<unity::Image>();
  if (!image || !image->TryCall<"set_raycastTarget", void(bool)>(false))
    return nullptr;
  image->SetColor(tint);
  if (sprite && sprite->pixelsPerUnit() > 0) {
    image->SetSprite(sprite);
    image->SetType(unity::Image::Type::Sliced);
    // Sliced borders are drawn at the sprite's pixel density; normalizing it to 100 keeps the corners the same size
    // whatever the localized artwork's density is.
    image->SetPixelsPerUnitMultiplier(100 / sprite->pixelsPerUnit());
  }
  return image;
}

// Borrows the special-symbol style from an already tracked fleet label.
il2cpp::GcHandle FindHostileSymbolLabel();

inline bool Active(HudNavigationViewController* navigation)
{ return unity::Alive(navigation) && navigation->isActiveAndEnabled(); }

inline il2cpp::GcHandle FindNavigation()
{
  // The registered controller is on a visible canvas and active. Root it while
  // the consumer inspects its context or children.
  return il2cpp::GcHandle::Strong(
      ScreenManager::RegisteredController<HudNavigationViewController, NavigationViewData>());
}

inline il2cpp::GcHandle FindAllianceDrawer()
{
  return il2cpp::GcHandle::Strong(
      ScreenManager::RegisteredController<HudAllianceAndNewsViewController, HudAllianceAndNewsViewControllerContext>());
}

// Borrow a sibling only for the current layout pass. Its owner keeps both handles
// rooted. A hidden or reparented panel must not reserve space in this drawer.
inline unity::RectTransform* ActivePanel(const il2cpp::GcHandle& root, const il2cpp::GcHandle& rect,
                                         unity::Transform* parent)
{
  auto* object = root.Get<unity::GameObject>();
  if (!unity::Alive(object) || !object->activeSelf())
    return nullptr;
  auto* panel = rect.Get<unity::RectTransform>();
  return unity::Alive(panel) && panel->parent() == parent ? panel : nullptr;
}

unity::RectTransform* AnomalyPanel(unity::Transform* parent);

// Both columns use the same drawer-local top, including clearance for anomalies.
inline std::optional<float> TrackerTopOffset(unity::Transform* parent)
{
  auto* panel = AnomalyPanel(parent);
  if (!panel)
    return event_tracker::TrackerPin::TopOffset();
  const auto top    = panel->TryCall<"get_anchoredPosition", unity::Vector2>();
  const auto height = panel->rect().height;
  if (!top || !std::isfinite(top.value.y) || !std::isfinite(height) || height <= 0)
    return {};
  return event_tracker::TrackerPin::TopOffset(top.value.y - height);
}

struct DrawerAnchor {
  il2cpp::GcHandle promotion;
  il2cpp::GcHandle chest;
  il2cpp::GcHandle parent;
};

inline DrawerAnchor FindDrawerAnchor(HudAllianceAndNewsViewController* drawer)
{
  if (!unity::Alive(drawer))
    return {};
  DrawerAnchor anchor;
  anchor.promotion = il2cpp::GcHandle::Strong(drawer->chestPromotion());
  auto* promotion  = anchor.promotion.Get<unity::Component>();
  if (!unity::Alive(promotion))
    return {};
  anchor.chest = il2cpp::GcHandle::Strong(promotion->transform());
  auto* chest  = anchor.chest.Get<unity::Transform>();
  if (!unity::Alive(chest))
    return {};
  anchor.parent = il2cpp::GcHandle::Strong(chest->parent());
  return anchor;
}

inline il2cpp::GcHandle FindSystemNames(HudNavigationViewController* navigation)
{
  auto  helper = il2cpp::GcHandle::Strong(navigation->factionInformationHelper());
  auto* data   = helper.Get<FactionInformation>();
  return il2cpp::GcHandle::Strong(data ? data->systemName() : nullptr);
}

inline il2cpp::GcHandle SystemNameObject(unity::Component* name)
{
  auto  root      = il2cpp::GcHandle::Strong(name);
  auto* component = root.Get<unity::Component>();
  return il2cpp::GcHandle::Strong(unity::Alive(component) ? component->gameObject() : nullptr);
}
} // namespace navigation_hud

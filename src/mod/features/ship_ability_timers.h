#pragma once

#include "features/settings_dialog.h"
#include "features/system_buffs.h"
#include "game/hyperthermic_decay.h"

#include <optional>

namespace hyperthermic_decay_hud
{
struct Ability {
  StatusEffectType type;
  bool             debuff;
  int64_t          seconds;
  il2cpp::GcHandle effect;
};

// Keep the native timer and tooltip on their own clone. A status is never
// passed to a ShipAutoBuffWidget, even if the two lists change in one frame.
class AbilityIcon
{
  using View = hyperthermic_decay_binding::ActiveEffectWidget;
  il2cpp::GcHandle root_, rect_, prefab_, view_, effect_, timer_, countdown_, tooltip_;
  StatusEffectType type_{StatusEffectType::Invalid};
  unity::Vector2   size_{};
  int64_t          seconds_{};
  struct Placement {
    float x, y, scale;
    bool  operator==(const Placement&) const = default;
  };
  std::optional<Placement> placed_;

  bool Create(unity::Transform* host, unity::GameObject* prefab, StatusEffect* effect, il2cpp::Object* timer)
  {
    auto* mount = unity::CreateUiObject("CommunityMod_ShipEffect", host, root_);
    rect_       = il2cpp::GcHandle::Strong(mount);
    if (!rect_ || !unity::Alive(prefab))
      return false;
    // The mount starts inactive. Bind before a cloned native Update can run.
    auto* copy = unity::Instantiate(prefab, mount);
    if (!unity::Alive(copy))
      return false;
    auto* view      = View::Find(copy);
    auto* transform = copy->transform();
    auto* rect      = transform ? transform->As<unity::RectTransform>() : nullptr;
    if (!unity::Alive(view) || !unity::Alive(rect))
      return false;
    const auto native = rect->sizeDelta();
    size_ = {system_buffs::TimerExtent(native.x, system_buffs::kAbilityWidth), system_buffs::TimerExtent(native.y, 80)};
    rect->Place({0, 1}, {0, 1}, {0, 1}, size_, {});
    prefab_ = il2cpp::GcHandle::Strong(prefab);
    view_   = il2cpp::GcHandle::Strong(view);
    effect_ = il2cpp::GcHandle::Strong(effect);
    timer_  = il2cpp::GcHandle::Strong(timer);
    if (!prefab_ || !view_ || !effect_ || (timer && !timer_) || !view->Bind(effect))
      return false;
    tooltip_ = il2cpp::GcHandle::Weak(view->Tooltip());
    copy->SetActive(true);
    return true;
  }

public:
  bool OwnsTooltip(il2cpp::Object* trigger) const
  { return trigger && tooltip_.Get() == trigger; }

  bool RefreshTooltip(il2cpp::Object* trigger, FleetPlayerData* fleet) const
  {
    auto* view = view_.Get<View>();
    if (!fleet || !unity::Alive(view) || !view->isActiveAndEnabled())
      return false;
    il2cpp::GcHandle current;
    if (!fleet->TryActiveStatusTicks(type_, &current) || !current || current.Get() != effect_.Get())
      return false;
    auto* effect = current.Get<StatusEffect>();
    return View::Timer(effect) == timer_.Get() && view->RefreshTooltip(trigger, effect);
  }

  void Clear()
  {
    if (unity::Alive(root_.Get()))
      root_.Get<unity::GameObject>()->SetActive(false);
    auto* view = view_.Get<View>();
    if (unity::Alive(view))
      if (auto* widget = view->As<UntypedWidget>())
        widget->TryReleaseContext();
    if (unity::Alive(root_.Get()))
      unity::Destroy(root_.Get());
    *this = {};
  }

  bool Show(unity::Transform* host, unity::GameObject* prefab, const Ability& item, il2cpp::Object* font,
            system_buffs::AbilityLayout& layout, float right, float top, float scale, size_t& created)
  {
    auto* effect = item.effect.Get<StatusEffect>();
    if (!effect) {
      Clear();
      return false;
    }
    auto* timer = View::Timer(effect);
    auto* view  = view_.Get<View>();
    if (!unity::Alive(root_.Get()) || !unity::Alive(rect_.Get()) || !unity::Alive(view) || prefab_.Get() != prefab
        || type_ != item.type || effect_.Get() != effect || timer_.Get() != timer || view->Context() != effect) {
      Clear();
      if (!Create(host, prefab, effect, timer)) {
        Clear();
        return false;
      }
      ++created;
      type_ = item.type;
      view = view_.Get<View>();
    }
    auto* mount  = rect_.Get<unity::RectTransform>();
    auto* object = root_.Get<unity::GameObject>();
    if (!object->activeSelf())
      object->SetActive(true);
    // Some templates carry their own numeric countdown. Only icon-only
    // variants need the same small caption used under the automatic rings.
    const bool      caption = !view->HasCountdown();
    const auto      spot    = layout.Add(size_.x, size_.y + (caption ? 22.f : 0.f));
    const Placement position{right - spot.x * scale, top - spot.y * scale, scale};
    if (placed_ != position) {
      mount->Place({1, 1}, {1, 1}, {1, 1}, size_, {position.x, position.y});
      mount->SetLocalScale({scale, scale, 1});
      placed_ = position;
    }
    if (caption && !unity::Alive(countdown_.Get()) && font) {
      auto* label = AddDialogText(mount, "BuffDetail", font, 16, {size_.x + 4, 20}, {0, -size_.y / 2 - 12},
                                  unity::TMP_Text::Alignment::Center);
      countdown_  = il2cpp::GcHandle::Strong(label);
      seconds_    = 0;
    }
    const auto seconds = caption ? item.seconds : 0;
    if (seconds != seconds_ && unity::Alive(countdown_.Get())) {
      countdown_.Get<unity::TMP_Text>()->SetText(seconds ? system_buffs::Countdown(seconds) : "");
      seconds_ = seconds;
    }
    return view->isActiveAndEnabled() && (!caption || (unity::Alive(countdown_.Get()) && seconds_ == seconds));
  }
};
} // namespace hyperthermic_decay_hud

#pragma once

#include "features/settings_dialog.h"
#include "features/system_buffs.h"
#include "game/hyperthermic_decay.h"

namespace hyperthermic_decay_hud
{
// Two small, shared sprites. Keep these independent of the button's atlas
// and lifetime, including when its artwork hasn't arrived.
class CooldownArt
{
  il2cpp::GcHandle texture_, sprite_;

  unity::Sprite* Load(bool clock)
  {
    constexpr int side = 96;
    if (!unity::Alive(texture_.Get())) {
      sprite_.Reset();
      std::vector<uint8_t> pixels(side * side * 4);
      for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
          const float dx = x - 47.5f, dy = y - 47.5f;
          const float r = std::sqrt(dx * dx + dy * dy);
          if (r > 47)
            continue;
          const bool hands =
              (std::abs(dx) <= 4 && dy >= -3 && dy <= 29) || (dx >= 0 && dx <= 21 && std::abs(dy + dx * .6f) <= 5);
          const bool light = clock ? r >= 39 || hands : r >= 44;
          auto*      rgba  = &pixels[(y * side + x) * 4];
          rgba[0]          = light ? 128 : 6;
          rgba[1]          = light ? 222 : static_cast<uint8_t>(53 - r * .5f);
          rgba[2]          = light ? 255 : static_cast<uint8_t>(92 - r);
          rgba[3]          = 255;
        }
      }
      texture_ = il2cpp::GcHandle::Strong(unity::Texture2D::FromRgba32(side, side, pixels));
    }
    if (unity::Alive(texture_.Get()) && !unity::Alive(sprite_.Get()))
      sprite_ = il2cpp::GcHandle::Strong(
          unity::Sprite::Create(texture_.Get<unity::Texture2D>(), {0, 0, side, side}, {.5f, .5f}));
    return sprite_.Get<unity::Sprite>();
  }

public:
  static unity::Sprite* Get(bool clock)
  {
    // No managed handle teardown after IL2CPP shutdown.
    static auto* art = new CooldownArt[2];
    return art[clock].Load(clock);
  }
};

class CooldownIcon
{
  il2cpp::GcHandle root_, rect_, image_, badge_, label_;
  int64_t          seconds_{};
  std::string      caption_;
  bool             native_{};
  struct Placement {
    float x, y, scale;
    bool  operator==(const Placement&) const = default;
  };
  std::optional<Placement> placed_;

  static il2cpp::GcHandle Image(unity::Transform* parent, const char* name, float size, unity::Sprite* sprite,
                                unity::Vector2 offset = {})
  {
    if (!unity::Alive(sprite))
      return {};
    auto* image = AddDialogImage(AddDialogPart(parent, name, {size, size}, offset), {1, 1, 1, 1});
    if (!image || !image->TryCall<"set_raycastTarget", void(bool)>(false)
        || !image->TryCall<"set_sprite", void(unity::Sprite*)>(sprite))
      return {};
    image->SetPreserveAspect(true);
    return il2cpp::GcHandle::Strong(image);
  }

  bool ShowBadge(bool visible)
  {
    auto* badge = badge_.Get<unity::Image>();
    auto* owner = unity::Alive(badge) ? badge->gameObject() : nullptr;
    return unity::Alive(owner) && owner->TryCall<"SetActive", void(bool)>(visible);
  }

  bool Create(unity::Transform* host, il2cpp::Object* font)
  {
    auto* mount = unity::CreateUiObject("CommunityMod_ShipCooldown", host, root_);
    if (!root_) {
      if (auto* orphan = mount ? mount->gameObject() : nullptr; unity::Alive(orphan))
        unity::Destroy(orphan);
      return false;
    }
    rect_ = il2cpp::GcHandle::Strong(mount);
    if (!rect_ || !Image(mount, "CooldownFace", 48, CooldownArt::Get(false)))
      return false;
    auto* clock = CooldownArt::Get(true);
    image_      = Image(mount, "Ability", 36, clock);
    badge_      = Image(mount, "Clock", 22, clock, {13, -13});
    if (!image_ || !badge_ || !ShowBadge(false))
      return false;
    auto* text = AddDialogText(mount, "Cooldown", font, 16, {52, 20}, {0, -36}, unity::TMP_Text::Alignment::Center);
    if (!text)
      return false;
    const auto raycast = text->TryCall<"get_raycastTarget", bool()>();
    if (!raycast || raycast.value)
      return false;
    text->SetEnableWordWrapping(false);
    text->SetColor({.54f, .89f, 1, 1});
    label_ = il2cpp::GcHandle::Strong(text);
    return bool(label_);
  }

  // ImageSelector may finish loading after the timer starts. Follow changes
  // on ordinary samples and retain the last live sprite while targeting.
  bool RefreshArt(ShipActionPanelLocalViewController* panel, size_t slot)
  {
    auto* image   = image_.Get<unity::Image>();
    auto* current = image->sprite();
    if (!panel && unity::Alive(current))
      return true;
    auto*      sprite = panel ? hyperthermic_decay_binding::CooldownSprite(panel, slot, ability) : nullptr;
    const bool native = unity::Alive(sprite);
    if (!native)
      sprite = CooldownArt::Get(true);
    if (!sprite || (current != sprite && !image->TryCall<"set_sprite", void(unity::Sprite*)>(sprite))
        || (native != native_ && !ShowBadge(native)))
      return false;
    native_ = native;
    return true;
  }

public:
  int64_t ability{};

  bool HasArt() const
  { return native_; }

  void Clear()
  {
    if (unity::Alive(root_.Get())) {
      root_.Get<unity::GameObject>()->SetActive(false);
      unity::Destroy(root_.Get());
    }
    *this = {};
  }

  bool Show(unity::Transform* host, il2cpp::Object* font, ShipActionPanelLocalViewController* panel,
            const system_buffs::Cooldowns::Entry& item, system_buffs::AbilityLayout& layout, float right, float top,
            float scale)
  {
    if (!unity::Alive(root_.Get()) || !unity::Alive(rect_.Get()) || !unity::Alive(image_.Get())
        || !unity::Alive(badge_.Get()) || !unity::Alive(label_.Get())
        || rect_.Get<unity::RectTransform>()->parent() != host) {
      Clear();
      if (!font || !Create(host, font)) {
        Clear();
        return false;
      }
      ability = item.ability;
    }
    if (!RefreshArt(panel, item.slot)) {
      Clear();
      return false;
    }
    const auto seconds = system_buffs::AbilitySeconds(item.remaining);
    if (seconds != seconds_) {
      const auto caption = system_buffs::CooldownText(seconds);
      if (caption != caption_) {
        label_.Get<unity::TMP_Text>()->SetText(caption);
        caption_ = caption;
      }
      seconds_ = seconds;
    }
    const auto      spot = layout.Add(48, 70);
    const Placement position{right - spot.x * scale, top - spot.y * scale, scale};
    if (placed_ != position) {
      auto* mount = rect_.Get<unity::RectTransform>();
      mount->Place({1, 1}, {1, 1}, {1, 1}, {48, 48}, {position.x, position.y});
      mount->SetLocalScale({scale, scale, 1});
      placed_ = position;
    }
    auto* object = root_.Get<unity::GameObject>();
    if (!unity::Alive(object) || (!object->activeSelf() && !object->TryCall<"SetActive", void(bool)>(true))) {
      Clear();
      return false;
    }
    return true;
  }
};
} // namespace hyperthermic_decay_hud

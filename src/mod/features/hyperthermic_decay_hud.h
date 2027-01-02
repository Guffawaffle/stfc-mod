#pragma once

#include "features/navigation_hud.h"
#include "features/ship_ability_timers.h"
#include "features/ship_cooldowns.h"
#include "features/ship_timer_caption.h"
#include "features/system_buffs.h"

#include "game/hyperthermic_decay.h"

#include <il2cpp/il2cpp.h>
#include <unity/input.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace hyperthermic_decay_hud
{
using BuffRoots = std::vector<il2cpp::GcHandle>;

// Own the mount, cloned native widgets and change-only labels. The game owns
// the countdown rings and click tooltip. All work stays on the main thread.
class Hud
{
public:
  bool Prepare(bool targeting, float crest, EventTrackerStyle style)
  {
    const auto now   = Clock::now();
    const bool valid = OwnersValid(targeting);
    if (targeting && !valid) {
      Clear();
      return false;
    }
    if ((!valid || now >= next_registry_check_) && !RefreshOwners(now, valid, targeting))
      return false;
    if (root_
        && (!unity::Alive(root_.Get()) || !unity::Alive(rect_.Get())
            || rect_.Get<unity::RectTransform>()->parent() != host_.Get()))
      ClearDots();
    // Capture the drawer position even before the first buff. The target card
    // can hide the drawer just as an effect is awarded.
    if (!Measure(targeting)) {
      Clear();
      return false;
    }
    if (!targeting) {
      if (auto offset = navigation_hud::TrackerTopOffset(parent_.Get<unity::Transform>()))
        top_offset_ = *offset;
    }
    const float right = pin_.BuffRight(crest);
    const float top   = pin_.BuffTop(top_offset_, style);
    if (right != buff_right_ || top != buff_top_) {
      buff_top_     = top;
      buff_right_   = right;
      layout_valid_ = false;
    }
    return true;
  }

  hyperthermic_decay_binding::AbilityTimers* ManageShipTimers()
  {
    // A direct launch to System need not have a loaded Manage Ship section.
    // Prefer its authored timer template as soon as the game makes it available.
    using Timers = hyperthermic_decay_binding::AbilityTimers;
    if (!unity::Alive(management_.Get()))
      management_ = hyperthermic_decay_binding::LoadedShipManagement();
    return Timers::FromManageShip(management_.Get<ShipManagementViewController>());
  }

  struct AbilityResult {
    size_t shown{}, from_panel{}, missing{}, created{};
  };

  const AbilityIcon* TooltipOwner(il2cpp::Object* trigger) const
  {
    for (const auto& icon : abilities_)
      if (icon.OwnsTooltip(trigger))
        return &icon;
    return nullptr;
  }

  AbilityResult ShowAbilities(const std::vector<Ability>& items, hyperthermic_decay_binding::AbilityTimers* panel)
  {
    if (items.empty()) {
      ClearAbilities();
      return {};
    }
    auto* managed = ManageShipTimers();
    for (size_t i = items.size(); i < abilities_.size(); ++i)
      abilities_[i].Clear();
    abilities_.resize(items.size());
    system_buffs::AbilityLayout layout;
    AbilityResult               result;
    auto*                       font = AcquireFont();
    for (size_t i = 0; i < items.size(); ++i) {
      auto&       icon   = abilities_[i];
      const auto& item   = items[i];
      auto*       source = unity::Alive(managed) ? managed->Template(item.debuff) : nullptr;
      if (!source && unity::Alive(panel)) {
        source = panel->Template(item.debuff);
        if (source)
          ++result.from_panel;
      }
      if (!source) {
        ++result.missing;
        icon.Clear();
        continue;
      }
      if (icon.Show(host_.Get<unity::Transform>(), source, item, font, layout, buff_right_, buff_top_, pin_.scale,
                    result.created))
        ++result.shown;
    }
    if (ability_height_ != layout.Height()) {
      layout_valid_   = false;
      ability_height_ = layout.Height();
    }
    return result;
  }

  struct WidgetWork {
    size_t created{}, rebound{};
  };

  bool Show(const system_buffs::Display& rows, const BuffRoots& sources, WidgetWork& work)
  {
    std::vector<bool>                      wanted(rows.entries.size());
    size_t                                 count = 0;
    for (size_t index = 0; index < rows.entries.size(); ++index) {
      wanted[index] = rows.entries[index].has_value();
      count += wanted[index];
    }
    if (!count) {
      Hide();
      return true;
    }
    if (!CreateRoot() || !AcquireTemplate()) {
      Hide();
      return false;
    }
    if (dots_.size() < wanted.size())
      dots_.resize(wanted.size());
    auto* font           = AcquireFont();
    bool  layout_changed = !layout_valid_ || wanted != shown_;
    bool  ready          = font != nullptr;
    for (size_t index = 0; index < dots_.size(); ++index) {
      auto& dot = dots_[index];
      if (index >= wanted.size() || !wanted[index]) {
        dot.Release();
        continue;
      }
      const auto omit = [&] {
        dot.Release();
        wanted[index] = false;
        --count;
        layout_changed = true;
        ready          = false;
      };
      auto* context = sources[index].Get<hyperthermic_decay_binding::BuffData>();
      if (!context) {
        omit();
        continue;
      }
      if (!dot.Valid()) {
        // Create the clone inactive without disabling any of its siblings.
        dot.Destroy();
        auto* parent = CreationParent();
        auto* copy   = parent ? unity::Instantiate(prefab_.Get<unity::GameObject>(), parent) : nullptr;
        dot.object = il2cpp::GcHandle::Strong(copy);
        if (unity::Alive(copy)) {
          copy->SetActive(false);
          dot.widget   = il2cpp::GcHandle::Strong(copy->GetComponent<hyperthermic_decay_binding::AutoBuffWidget>());
          auto* widget = dot.widget.Get<hyperthermic_decay_binding::AutoBuffWidget>();
          dot.rect     = il2cpp::GcHandle::Strong(widget ? widget->Rect() : nullptr);
        }
        if (dot.Valid() && parent != rect_.Get())
          dot.rect.Get<unity::RectTransform>()->SetParent(rect_.Get<unity::RectTransform>(), false);
        if (!dot.Valid() || dot.rect.Get<unity::RectTransform>()->parent() != rect_.Get()) {
          dot.Destroy();
          omit();
          continue;
        }
        ++work.created;
        layout_changed = true;
      }
      const auto& observation = *rows.entries[index];
      bool        rebound     = false;
      if (dot.context.Get() != context || !dot.observation
          || !hyperthermic_decay::SameNativeObservation(*dot.observation, observation)) {
        dot.Hide();
        // Native OnDidBindContext caches expiry/duration. Rebind on a refresh,
        // even if the service updated the same BuffData object in place.
        if (!dot.Bind(context, observation)) {
          omit();
          continue;
        }
        ++work.rebound;
        rebound = true;
      }
      if (font && !dot.Decorate(font, index, observation, dot_width_, rebound))
        omit();
    }
    if (!count) {
      Deactivate();
      layout_valid_ = false;
      return false;
    }
    if (layout_changed) {
      constexpr size_t columns = 8;
      constexpr float  gap     = 4;
      const float      height  = dot_width_ + 22;
      const auto       cols    = std::min(count, columns);
      const auto       lines   = (count + columns - 1) / columns;
      rect_.Get<unity::RectTransform>()->Place(
          {1, 1}, {1, 1}, {1, 1},
          {static_cast<float>(cols) * dot_width_ + static_cast<float>(cols - 1) * gap,
           static_cast<float>(lines) * height + static_cast<float>(lines - 1) * gap},
          {buff_right_, buff_top_ - ability_height_ * pin_.scale});
      automatic_height_ = static_cast<float>(lines) * (height + gap);
      rect_.Get<unity::RectTransform>()->SetLocalScale({pin_.scale, pin_.scale, 1});
      size_t position = 0;
      for (size_t index = 0; index < dots_.size(); ++index) {
        if (index >= wanted.size() || !wanted[index])
          continue;
        dots_[index].rect.Get<unity::RectTransform>()->Place(
            {0, 1}, {0, 1}, {0, 1}, {dot_width_, dot_width_},
            {static_cast<float>(position % columns) * (dot_width_ + gap),
             -static_cast<float>(position / columns) * (height + gap)});
        ++position;
      }
      shown_         = wanted;
      layout_valid_  = true;
    }
    for (size_t index = 0; index < dots_.size(); ++index)
      if (index < wanted.size() && wanted[index] && !dots_[index].visible) {
        dots_[index].object.Get<unity::GameObject>()->SetActive(true);
        dots_[index].visible = true;
      }
    if (!visible_) {
      root_.Get<unity::GameObject>()->SetActive(true);
      visible_ = true;
    }
    // Native rings can render before the map font arrives. Retry labels on
    // the next sample and only report readiness once the captions are present.
    return ready;
  }

  struct CooldownResult {
    size_t shown{}, native_icons{};
  };

  CooldownResult ShowCooldowns(const system_buffs::Cooldowns& timers, ShipActionPanelLocalViewController* panel)
  {
    using Entry = system_buffs::Cooldowns::Entry;
    for (auto& icon : cooldowns_)
      if (std::ranges::find(timers.entries, icon.ability, &Entry::ability) == timers.entries.end())
        icon.Clear();
    std::erase_if(cooldowns_, [](const auto& icon) { return !icon.ability; });
    if (timers.entries.empty())
      return {};
    auto*                       font = AcquireFont();
    const float                 top  = buff_top_ - (ability_height_ + (visible_ ? automatic_height_ : 0)) * pin_.scale;
    system_buffs::AbilityLayout layout;
    CooldownResult              result;
    for (const auto& item : timers.entries) {
      auto  found = std::ranges::find(cooldowns_, item.ability, &CooldownIcon::ability);
      auto& icon  = found == cooldowns_.end() ? cooldowns_.emplace_back() : *found;
      if (icon.Show(host_.Get<unity::Transform>(), font, panel, item, layout, buff_right_, top, pin_.scale)) {
        ++result.shown;
        result.native_icons += icon.HasArt();
      }
    }
    return result;
  }

  void ClearCooldowns()
  {
    for (auto& icon : cooldowns_)
      icon.Clear();
    cooldowns_.clear();
  }

  void Hide()
  {
    Deactivate();
    for (auto& dot : dots_)
      dot.Release();
  }

  void Clear()
  {
    ClearCooldowns();
    ClearAbilities();
    ClearDots();
    font_.Reset();
    prefab_.Reset();
    parent_object_.Reset();
    host_.Reset();
    pin_        = {};
    top_offset_ = event_tracker::TrackerPin::TopOffset();
    parent_.Reset();
    chest_.Reset();
    promotion_.Reset();
    drawer_.Reset();
    navigation_.Reset();
    next_registry_check_ = {};
  }

private:
  using Clock = std::chrono::steady_clock;
  struct Dot {
    il2cpp::GcHandle                               object, widget, rect, context;
    il2cpp::GcHandle                               caption_object, caption_label, detail_object, detail_label, font;
    std::optional<hyperthermic_decay::Observation> observation;
    std::optional<double>                          shown_value;
    TimerCaption                                   timer;
    bool                                           decorated    = false;
    bool                                           hostile_font = false;
    bool                                           visible      = false;

    bool Valid() const
    { return unity::Alive(object.Get()) && unity::Alive(widget.Get()) && unity::Alive(rect.Get()); }

    bool Bind(hyperthermic_decay_binding::BuffData* data, const hyperthermic_decay::Observation& observed)
    {
      // Keep both old and replacement contexts rooted across the native bind.
      auto  next = il2cpp::GcHandle::Strong(data);
      auto* view = widget.Get<hyperthermic_decay_binding::AutoBuffWidget>();
      if (!next)
        return false;
      auto old = std::move(context);
      context  = std::move(next);
      if (!view->TryBind(data)) {
        Release();
        return false;
      }
      observation = observed;
      return true;
    }

    bool LabelsValid(bool caption) const
    {
      return (!caption || (unity::Alive(caption_object.Get()) && unity::Alive(caption_label.Get())))
             && unity::Alive(detail_object.Get()) && unity::Alive(detail_label.Get());
    }

    bool CreateLabels(il2cpp::Object* native_font, float width, size_t slot)
    {
      DestroyLabels();
      font              = il2cpp::GcHandle::Strong(native_font);
      const auto create = [&](const char* name, il2cpp::GcHandle& child, il2cpp::GcHandle& label, bool center) {
        auto* transform = unity::CreateUiObject(name, rect.Get<unity::RectTransform>(), child);
        auto* owner     = child.Get<unity::GameObject>();
        label = il2cpp::GcHandle::Strong(transform && owner ? owner->AddComponent<unity::TextMeshProUGUI>() : nullptr);
        auto* text   = label.Get<unity::TextMeshProUGUI>();
        auto* layout = text ? owner->AddComponent<unity::LayoutElement>() : nullptr;
        if (!text || !layout || !layout->ExcludeFromLayout() || !text->TryCall<"set_raycastTarget", void(bool)>(false))
          return false;
        if (center)
          transform->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}, {width - 4, width - 4}, {0, 0});
        else
          transform->Place({0.5f, 0}, {0.5f, 0}, {0.5f, 1}, {width + 4, 20}, {0, -2});
        text->SetFont(native_font);
        text->SetFontSize(center ? std::clamp(width * 0.5f, 18.0f, 28.0f) : 16.0f);
        text->SetAlignment(unity::TMP_Text::Alignment::Center);
        text->SetColor({0.92f, 0.98f, 0.94f, 1});
        text->SetRichText(false);
        if (!center && slot >= system_buffs::kAmplifiers)
          TimerCaption::Configure(*text);
        else {
          text->SetEnableWordWrapping(false);
          text->SetEnableAutoSizing(false);
          text->SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
        }
        return true;
      };
      if (!font || (slot < system_buffs::kSlots && !create("BuffCaption", caption_object, caption_label, true))
          || !create("BuffDetail", detail_object, detail_label, false)) {
        DestroyLabels();
        return false;
      }
      return true;
    }

    // The buff widget can bind a valid timer with a blank icon. The map renders
    // the ACT suffix through a separate TMP label. Only copy its font and atlas.
    static bool UseHostileFont(unity::TextMeshProUGUI* caption)
    {
      auto  root   = navigation_hud::FindHostileSymbolLabel();
      auto* source = root.Get<unity::TextMeshProUGUI>();
      auto  asset  = il2cpp::GcHandle::Strong(unity::Alive(source) ? source->font() : nullptr);
      if (!unity::Alive(asset.Get()))
        return false;
      caption->SetFont(asset.Get<il2cpp::Object>());
      if (caption->font() != asset.Get())
        return false;
      if (auto* sprites = source->Get<"spriteAsset", il2cpp::Object*>(); unity::Alive(sprites))
        caption->Set<"spriteAsset">(sprites);
      return true;
    }

    bool Decorate(il2cpp::Object* native_font, size_t slot, const hyperthermic_decay::Observation& buff, float width,
                  bool rebound)
    {
      const bool generic = slot >= system_buffs::kSlots;
      if (generic && !buff.remainingSeconds) {
        if (timer.seconds && unity::Alive(detail_object.Get()))
          detail_object.Get<unity::GameObject>()->SetActive(false);
        timer.seconds.reset();
        return true;
      }
      if ((!LabelsValid(!generic) || font.Get() != native_font) && !CreateLabels(native_font, width, slot))
        return false;
      auto* caption = caption_label.Get<unity::TextMeshProUGUI>();
      auto* detail  = detail_label.Get<unity::TextMeshProUGUI>();
      // A fleet label can arrive after the first buff sample. Keep a readable
      // fallback until it does, then leave the caption alone for the timer's life.
      // Other Manage Ship effects retain their native icon, ring and tooltip.
      if (generic) {
        const bool hidden = !timer.seconds;
        timer.Write(*detail, *buff.remainingSeconds);
        if (hidden && timer.seconds)
          detail_object.Get<unity::GameObject>()->SetActive(true);
        decorated = true;
        return true;
      }
      const bool acquired = slot >= system_buffs::kAmplifiers && !hostile_font && UseHostileFont(caption);
      if (acquired)
        hostile_font = true;
      if (!decorated || acquired)
        caption->SetText(system_buffs::Caption(slot, hostile_font));
      if (slot >= system_buffs::kAmplifiers) {
        timer.Write(*detail, *buff.remainingSeconds);
      } else if (shown_value != buff.value) {
        detail->SetText(std::format("{:.3g}%", buff.value * 100));
        detail->SetColor(buff.value > 0 ? unity::Color{0.35f, 0.95f, 0.55f, 1} : unity::Color{0.72f, 0.78f, 0.82f, 1});
        shown_value = buff.value;
      }
      // Native binding can refresh the icon; apply our copy's decoration only
      // afterwards, without altering its timer image or click target.
      if ((!decorated || rebound) && !widget.Get<hyperthermic_decay_binding::AutoBuffWidget>()->TryMuteCenterIcon())
        return false;
      if (!decorated) {
        caption_object.Get<unity::GameObject>()->SetActive(true);
        detail_object.Get<unity::GameObject>()->SetActive(true);
        decorated = true;
      }
      return true;
    }

    void DestroyLabels()
    {
      if (unity::Alive(caption_object.Get()))
        unity::Destroy(caption_object.Get());
      if (unity::Alive(detail_object.Get()))
        unity::Destroy(detail_object.Get());
      caption_label.Reset();
      detail_label.Reset();
      caption_object.Reset();
      detail_object.Reset();
      font.Reset();
      shown_value.reset();
      timer        = {};
      decorated    = false;
      hostile_font = false;
    }

    void Hide()
    {
      if (visible && unity::Alive(object.Get()))
        object.Get<unity::GameObject>()->SetActive(false);
      visible = false;
    }

    void Release()
    {
      Hide();
      if (context && unity::Alive(widget.Get())
          && !widget.Get<hyperthermic_decay_binding::AutoBuffWidget>()->TryRelease()) {
        // A failed native unbind is not a reusable pool entry.
        DestroyLabels();
        if (unity::Alive(object.Get()))
          unity::Destroy(object.Get());
        rect.Reset();
        widget.Reset();
        object.Reset();
      }
      context.Reset();
      observation.reset();
    }

    void Destroy()
    {
      Release();
      DestroyLabels();
      if (unity::Alive(object.Get()))
        unity::Destroy(object.Get());
      rect.Reset();
      widget.Reset();
      object.Reset();
    }
  };

  void Deactivate()
  {
    if (visible_ && unity::Alive(root_.Get()))
      root_.Get<unity::GameObject>()->SetActive(false);
    visible_ = false;
  }

  void ClearAbilities()
  {
    for (auto& icon : abilities_)
      icon.Clear();
    abilities_.clear();
    management_.Reset();
    if (ability_height_ != 0) {
      layout_valid_   = false;
      ability_height_ = 0;
    }
  }

  bool Measure(bool targeting)
  {
    auto*                            host = host_.Get<unity::RectTransform>();
    const auto                       box  = host->rect();
    const event_tracker::HudViewport viewport{0, unity::Screen::width(), unity::Screen::height(), box.width,
                                              box.height};
    if (pin_.Matches(viewport))
      return true;
    if (targeting)
      return false;
    auto* drawer  = parent_.Get<unity::Transform>()->As<unity::RectTransform>();
    layout_valid_ = false;
    return drawer && navigation_hud::MeasureAnchor(host, drawer, box, viewport, pin_);
  }

  unity::RectTransform* CreationParent()
  {
    auto* row = rect_.Get<unity::RectTransform>();
    if (!visible_)
      return row;
    // One permanently inactive child per live row, allocated only on a later addition.
    if (!unity::Alive(staging_rect_.Get())) {
      auto* parent  = unity::CreateUiObject("BuffStaging", row, staging_);
      staging_rect_ = il2cpp::GcHandle::Strong(parent);
    }
    return staging_rect_.Get<unity::RectTransform>();
  }

  void ClearDots()
  {
    Deactivate();
    for (auto& dot : dots_)
      dot.Destroy();
    if (unity::Alive(root_.Get()))
      unity::Destroy(root_.Get());
    staging_rect_.Reset();
    staging_.Reset();
    rect_.Reset();
    root_.Reset();
    shown_        = {};
    layout_valid_ = false;
  }

  bool OwnersValid(bool targeting) const
  {
    auto* nav       = navigation_.Get<HudNavigationViewController>();
    auto* drawer    = drawer_.Get<HudAllianceAndNewsViewController>();
    auto* promotion = promotion_.Get<unity::Component>();
    auto* chest     = chest_.Get<unity::Transform>();
    auto* parent    = parent_.Get<unity::Transform>();
    auto* object    = parent_object_.Get<unity::GameObject>();
    auto* host      = host_.Get<unity::RectTransform>();
    auto* canvas    = unity::Alive(host) ? host->gameObject() : nullptr;
    return unity::Alive(canvas) && canvas->activeInHierarchy() && unity::Alive(nav) && unity::Alive(drawer)
           && unity::Alive(promotion) && unity::Alive(chest) && unity::Alive(parent) && unity::Alive(object)
           && (targeting || (navigation_hud::Active(nav) && object->activeInHierarchy()))
           && drawer->chestPromotion() == promotion && promotion->transform() == chest && chest->parent() == parent;
  }

  bool RefreshOwners(Clock::time_point now, bool valid, bool targeting)
  {
    auto  navigation = navigation_hud::FindNavigation();
    auto  drawer     = navigation_hud::FindAllianceDrawer();
    auto* nav        = navigation.Get<HudNavigationViewController>();
    auto* hud        = drawer.Get<HudAllianceAndNewsViewController>();
    next_registry_check_ = now + std::chrono::seconds(5);
    if (targeting) {
      // Inactive controls can disappear from the registry during targeting.
      // A replacement controller or canvas still invalidates the old pin.
      auto* host = navigation_hud::TrackerHost(drawer_.Get<HudAllianceAndNewsViewController>());
      if ((!nav || nav == navigation_.Get()) && (!hud || hud == drawer_.Get()) && (!host || host == host_.Get()))
        return true;
      Clear();
      return false;
    }
    if (!nav || !hud) {
      Clear();
      return false;
    }
    auto* host           = navigation_hud::TrackerHost(hud);
    if (!unity::Alive(host)) {
      Clear();
      return false;
    }
    if (valid && navigation_.Get() == nav && drawer_.Get() == hud && host_.Get() == host)
      return true;
    auto  anchor        = navigation_hud::FindDrawerAnchor(hud);
    auto* transform     = anchor.parent.Get<unity::Transform>();
    auto  parent_object = il2cpp::GcHandle::Strong(unity::Alive(transform) ? transform->gameObject() : nullptr);
    if (!unity::Alive(parent_object.Get()) || !parent_object.Get<unity::GameObject>()->activeInHierarchy()) {
      Clear();
      return false;
    }
    Clear();
    host_                = il2cpp::GcHandle::Strong(host);
    navigation_          = std::move(navigation);
    drawer_              = std::move(drawer);
    promotion_           = std::move(anchor.promotion);
    chest_               = std::move(anchor.chest);
    parent_              = std::move(anchor.parent);
    parent_object_       = std::move(parent_object);
    next_registry_check_ = now + std::chrono::seconds(5);
    return static_cast<bool>(host_);
  }

  bool CreateRoot()
  {
    if (root_)
      return true;
    auto* rect = unity::CreateUiObject("CommunityMod_HyperthermicDecay", host_.Get<unity::Transform>(), root_);
    rect_      = il2cpp::GcHandle::Strong(rect);
    if (!rect_) {
      ClearDots();
      return false;
    }
    return true;
  }

  bool AcquireTemplate()
  {
    if (unity::Alive(prefab_.Get()))
      return true;
    const auto source = hyperthermic_decay_binding::TryAutoBuffTemplate();
    if (!source || !unity::Alive(source.value.object))
      return false;
    prefab_       = il2cpp::GcHandle::Strong(source.value.object);
    dot_width_    = std::isfinite(source.value.width) && source.value.width > 0 ? source.value.width : 48;
    layout_valid_ = false;
    return static_cast<bool>(prefab_);
  }

  il2cpp::Object* AcquireFont()
  {
    if (unity::Alive(font_.Get()))
      return font_.Get<il2cpp::Object>();
    auto       names  = navigation_hud::FindSystemNames(navigation_.Get<HudNavigationViewController>());
    auto*      labels = names.Get<il2cpp::List<unity::Component*>>();
    const auto count  = labels ? labels->TryCall<"get_Count", int32_t>() : il2cpp::CallResult<int32_t>{};
    if (!count || count.value < 0)
      return nullptr;
    // Reuse a HUD font through its known owner. No scene-wide text discovery.
    for (int32_t index = 0; index < count.value; ++index) {
      const auto item   = labels->TryCall<"get_Item", unity::Component*>(index);
      auto       object = navigation_hud::SystemNameObject(item ? item.value : nullptr);
      auto*      owner  = object.Get<unity::GameObject>();
      auto       label  = il2cpp::GcHandle::Strong(owner ? owner->GetComponent<unity::TextMeshProUGUI>() : nullptr);
      auto*      text   = label.Get<unity::TextMeshProUGUI>();
      auto       font   = il2cpp::GcHandle::Strong(unity::Alive(text) ? text->font() : nullptr);
      if (unity::Alive(font.Get())) {
        font_ = std::move(font);
        return font_.Get<il2cpp::Object>();
      }
    }
    return nullptr;
  }

  il2cpp::GcHandle navigation_, drawer_, promotion_, chest_, parent_, parent_object_, prefab_, root_, rect_, font_;
  il2cpp::GcHandle          host_, staging_, staging_rect_;
  il2cpp::GcHandle          management_;
  std::vector<AbilityIcon>  abilities_;
  std::vector<CooldownIcon> cooldowns_;
  float                     ability_height_{}, automatic_height_{}, buff_right_{}, buff_top_{};
  float                     top_offset_ = event_tracker::TrackerPin::TopOffset();
  event_tracker::TrackerPin pin_;
  std::vector<Dot>  dots_;
  std::vector<bool> shown_;
  Clock::time_point                      next_registry_check_{};
  float                                  dot_width_    = 48;
  bool                                   layout_valid_ = false, visible_ = false;
};
} // namespace hyperthermic_decay_hud

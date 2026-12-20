// [ui].diplomacy_icons selects the game's alliance symbols, round badges or Abaldron's Icons.
#include "diplomacy_text.h"
#include "features.h"
#include "game/galaxy.h"
#include "game/ui.h"
#include "game/viewers.h"

#include "embedded_diplomacy_markers.h"
#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>
#include <unity/inline_sprites.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
struct BadgeLayout {
  std::string_view atlas_name;
  float            scale;
  float            center_height;
};

enum DiplomacyBadgeStyle : size_t {
  kSystemBadgeStyle,
  kGalaxyBadgeStyle,
  kSystemCardBadgeStyle,
  kLegendBadgeStyle,
  kBadgeStyleCount
};

// System badges align with level digits. Galaxy labels and the selected system card have different bars.
constexpr std::array<BadgeLayout, kBadgeStyleCount> kDiplomacyBadgeLayouts{{
    {"STFC_DIPLOMACY_BADGES", 1.45f, 0.4875f},
    {"STFC_DIPLOMACY_GALAXY", 1.68f, 0.13f},
    {"STFC_DIPLOMACY_SYSTEM_CARD", 1.45f, 0.05f},
    {"STFC_DIPLOMACY_LEGEND", 1.18f, 0.36f},
}};
constexpr std::string_view                          kBadgeTagEnd = " tint=0>";

// Each set occupies two rows of the same texture. TMP counts pixels from the bottom left.
constexpr int32_t kDiplomacyTileSize   = 96;
constexpr int32_t kDiplomacyColumns    = 3;
constexpr int32_t kDiplomacyRows       = 4;
constexpr auto    kDiplomacyAtlasRects = [] {
  std::array<unity::inline_sprites::GlyphRect, kDiplomacyColumns * kDiplomacyRows> rects{};
  for (int32_t i = 0; i < kDiplomacyColumns * kDiplomacyRows; ++i)
    rects[i] = {(i % kDiplomacyColumns) * kDiplomacyTileSize,
                (kDiplomacyRows - 1 - i / kDiplomacyColumns) * kDiplomacyTileSize, kDiplomacyTileSize,
                kDiplomacyTileSize};
  return rects;
}();

std::string DiplomacyBadgeTag(std::string_view atlas_name, size_t index)
{
  std::string tag = "<sprite=\"";
  tag += atlas_name;
  tag += "\" index=";
  tag += std::to_string(index);
  tag += kBadgeTagEnd;
  return tag;
}

using DiplomacyTags   = diplomacy::Tags;
using DiplomacyTagSet = std::array<DiplomacyTags, kBadgeStyleCount>;

// Keep pooled widgets available for live icon changes without keeping them alive.
template <typename T> class DiplomacyWidgets
{
public:
  void Observe(T* widget)
  {
    std::scoped_lock lock(mutex_);
    auto&            handle = widgets_[widget];
    if (handle.Get() == widget)
      return;
    handle = il2cpp::GcHandle::Weak(widget);
    // A player may never change styles. Amortize cleanup over new bindings.
    if (widgets_.size() >= prune_at_) {
      std::erase_if(widgets_, [](const auto& entry) { return !entry.second.Get(); });
      prune_at_ = widgets_.size() * 2 + 32;
    }
  }

  void Refresh(auto refresh)
  {
    // Setting a label can synchronously bind more widgets. Release the lock before calling Unity.
    std::vector<il2cpp::GcHandle> roots;
    {
      std::scoped_lock lock(mutex_);
      roots.reserve(widgets_.size());
      for (const auto& [_, weak] : widgets_)
        if (auto* widget = weak.Get())
          roots.push_back(il2cpp::GcHandle::Strong(widget));
    }
    for (const auto& root : roots)
      if (auto* widget = root.Get<T>(); unity::Alive(widget))
        refresh(widget);
  }

private:
  std::mutex                               mutex_;
  std::unordered_map<T*, il2cpp::GcHandle> widgets_;
  size_t                                   prune_at_ = 32;
};

struct DiplomacyState {
  DiplomacyState()
  {
    for (size_t set = 0; set < sets.size(); ++set) {
      for (size_t style = 0; style < kDiplomacyBadgeLayouts.size(); ++style)
        for (size_t index = 0; index < diplomacy::kMarkers.size(); ++index)
          sets[set][style][index] =
              DiplomacyBadgeTag(kDiplomacyBadgeLayouts[style].atlas_name, set * diplomacy::kMarkers.size() + index);
      sets[set][kLegendBadgeStyle] = diplomacy::LegendTokens(&sets[set][kLegendBadgeStyle]);
    }
  }

  const DiplomacyTags                                       native_legend = diplomacy::LegendTokens();
  il2cpp::GcHandle                                          texture;
  std::array<il2cpp::GcHandle, kDiplomacyAtlasRects.size()> sprites;
  std::array<DiplomacyTagSet, 2>                            sets;
  std::array<il2cpp::GcHandle, kBadgeStyleCount>            atlases;
  std::atomic<const DiplomacyTagSet*>                       active{nullptr};
  bool                                                      atlas_attempted = false;
  DiplomacyWidgets<unity::TMP_Text>                         labels;
  DiplomacyWidgets<AllianceDiplomacyListItemWidget>         rows;
  DiplomacyWidgets<AllianceDiplomacyStatusViewController>   pickers;
};

DiplomacyState& Diplomacy()
{
  // The TMP registry uses the assets for the process lifetime. Avoid freeing managed handles after IL2CPP teardown.
  static auto* state = new DiplomacyState;
  return *state;
}

void PrepareDiplomacyAtlas()
{
  auto& state = Diplomacy();
  if (state.atlas_attempted)
    return;
  state.atlas_attempted = true;

  auto texture =
      il2cpp::GcHandle::Strong(unity::Texture2D::Decode(g_embeddedDiplomacyMarkers, g_embeddedDiplomacyMarkers_SIZE));
  auto* atlas_texture = texture.Get<unity::Texture2D>();
  if (!unity::Alive(atlas_texture) || atlas_texture->width() != kDiplomacyColumns * kDiplomacyTileSize
      || atlas_texture->height() != kDiplomacyRows * kDiplomacyTileSize) {
    spdlog::warn("[DiplomacyMarkers] Could not load the badge texture");
    return;
  }

  state.texture = std::move(texture);
  for (size_t style = 0; style < kDiplomacyBadgeLayouts.size(); ++style) {
    const auto                               badge = kDiplomacyBadgeLayouts[style];
    const unity::inline_sprites::GlyphLayout layout{.scale                = badge.scale,
                                                    .bearing_height_ratio = 0.5f + badge.center_height / badge.scale};
    state.atlases[style] = unity::inline_sprites::RegisterAtlas(il2cpp::NewString(badge.atlas_name), atlas_texture,
                                                                kDiplomacyAtlasRects, layout);
    if (!state.atlases[style])
      spdlog::warn("[DiplomacyMarkers] Could not register {}", badge.atlas_name);
    if (style == kSystemBadgeStyle && !state.atlases[style])
      return;
  }
}

bool RewriteDiplomacyLegend(std::string& text, const DiplomacyTagSet* active)
{
  if (!text.contains("<color="))
    return false;
  const auto& state  = Diplomacy();
  const auto& target = active && state.atlases[kLegendBadgeStyle] ? (*active)[kLegendBadgeStyle] : state.native_legend;
  if (&target != &state.native_legend && diplomacy::RewriteLegend(text, state.native_legend, target))
    return true;
  for (const auto& set : state.sets)
    if (&set[kLegendBadgeStyle] != &target && diplomacy::RewriteLegend(text, set[kLegendBadgeStyle], target))
      return true;
  return false;
}

bool LanguageManager_Localize_Hook(auto original, LanguageManager* manager, Il2CppString*& translation, int32_t key,
                                   Il2CppString* category)
{
  const bool  localized = original(manager, translation, key, category);
  const auto* active    = Diplomacy().active.load(std::memory_order_acquire);
  if (!localized || !translation || !active)
    return localized;

  constexpr uint32_t kDiplomacySubtitle = 0xE886C386;
  const bool         legend             = static_cast<uint32_t>(key) == kDiplomacySubtitle;
  const auto&        markers            = diplomacy::kMarkers;
  const auto         marker             = std::ranges::find_if(markers, [key](const auto& item) {
    return std::ranges::find(item.keys, static_cast<uint32_t>(key)) != item.keys.end();
  });
  if ((!legend && marker == markers.end()) || !il2cpp::Equals(category, "alliances"))
    return localized;

  auto text = il2cpp::ToUtf8(translation);
  if (legend) {
    if (!RewriteDiplomacyLegend(text, active))
      return localized;
  } else {
    const auto offset = text.find(marker->native_token);
    if (offset == std::string::npos)
      return localized;
    text.replace(offset, marker->native_token.size(), (*active)[kSystemBadgeStyle][marker - markers.begin()]);
  }
  if (auto* updated = il2cpp::NewString(text))
    il2cpp_gc_wbarrier_set_field(nullptr, reinterpret_cast<void**>(&translation), updated);
  return localized;
}

diplomacy::BadgeText DiplomacyLabelText(const Il2CppString* value)
{
  return value && value->length > 0 ? diplomacy::ClassifyBadgeText(value->chars, value->length)
                                    : diplomacy::BadgeText::None;
}

template <typename T> bool DiplomacyLabelUnder(unity::TMP_Text* label)
{
  auto* type = T::Class::TypeObject();
  if (!type)
    return false;
  unity::Component* owner =
      label->Call<"GetComponentInParent", unity::Component*(Il2CppReflectionType*, bool)>(type, true);
  return owner && owner->Is<T>();
}

DiplomacyBadgeStyle DiplomacyStyleFor(unity::TMP_Text* label)
{
  const auto& atlases = Diplomacy().atlases;
  if (atlases[kSystemCardBadgeStyle] && DiplomacyLabelUnder<StarNodeObjectViewerWidget>(label))
    return kSystemCardBadgeStyle;
  if (atlases[kGalaxyBadgeStyle] && DiplomacyLabelUnder<galaxy_binding::Star>(label))
    return kGalaxyBadgeStyle;
  return kSystemBadgeStyle;
}

bool ReplaceDiplomacyToken(std::string& text, std::string_view from, std::string_view to)
{
  bool changed = false;
  for (auto offset = text.find(from); offset != std::string::npos; offset = text.find(from, offset + to.size())) {
    text.replace(offset, from.size(), to);
    changed = true;
  }
  return changed;
}

bool RewriteDiplomacyBadges(std::string& text, const DiplomacyTags* target)
{
  const bool has_sprites = text.contains(diplomacy::kBadgeTagStart);
  bool       changed     = false;
  for (size_t index = 0; index < diplomacy::kMarkers.size(); ++index) {
    const auto native      = diplomacy::kMarkers[index].native_token;
    const auto replacement = target ? std::string_view{(*target)[index]} : native;
    if (target)
      changed |= ReplaceDiplomacyToken(text, native, replacement);
    if (has_sprites)
      for (const auto& set : Diplomacy().sets)
        for (const auto& tags : set)
          if (&tags != target && &tags != &set[kLegendBadgeStyle])
            changed |= ReplaceDiplomacyToken(text, tags[index], replacement);
  }
  return changed;
}

void TMP_Text_SetText_Hook(auto original, unity::TMP_Text* label, Il2CppString* value)
{
  const auto content = DiplomacyLabelText(value);
  if (content == diplomacy::BadgeText::None)
    return original(label, value);

  auto& state = Diplomacy();
  state.labels.Observe(label);
  const auto* active = state.active.load(std::memory_order_acquire);
  if (!active && content == diplomacy::BadgeText::Native)
    return original(label, value);
  auto text = il2cpp::ToUtf8(value);
  if (RewriteDiplomacyLegend(text, active)
      || RewriteDiplomacyBadges(text, active ? &(*active)[DiplomacyStyleFor(label)] : nullptr))
    if (auto* replacement = il2cpp::NewString(text))
      value = replacement;
  original(label, value);
}

unity::Sprite* DiplomacySprite(AllianceDiplomacyStatus status)
{
  auto&       state  = Diplomacy();
  const auto* active = state.active.load(std::memory_order_acquire);
  const auto  marker = diplomacy::MarkerFor(status);
  if (!active || marker == diplomacy::kMarkers.end())
    return nullptr;

  const size_t index =
      (active - state.sets.data()) * diplomacy::kMarkers.size() + (marker - diplomacy::kMarkers.begin());
  auto& sprite = state.sprites[index];
  if (!unity::Alive(sprite.Get())) {
    const auto        cell = kDiplomacyAtlasRects[index];
    const unity::Rect rect{float(cell.x), float(cell.y), float(cell.width), float(cell.height)};
    auto*             texture = state.texture.Get<unity::Texture2D>();
    if (!unity::Alive(texture))
      return nullptr;
    sprite = il2cpp::GcHandle::Strong(unity::Sprite::Create(texture, rect, {0.5f, 0.5f}));
  }
  return sprite.Get<unity::Sprite>();
}

void ApplyDiplomacyIcon(ImageSelector* selector, AllianceDiplomacyStatus status)
{
  auto* image = unity::Alive(selector) ? selector->Target() : nullptr;
  if (!unity::Alive(image))
    return;

  // ImageSelector loads the base sprite asynchronously. Only replace or clear our own override.
  auto*      current = image->overrideSprite();
  const bool ours =
      current && std::ranges::any_of(Diplomacy().sprites, [current](const auto& s) { return s.Get() == current; });
  if (!ours && current != image->sprite())
    return;
  auto* replacement = DiplomacySprite(status);
  if (replacement != current && (replacement || ours))
    image->SetOverrideSprite(replacement);
}

void RefreshDiplomacyRow(AllianceDiplomacyListItemWidget* row)
{
  auto* profile = row->Context();
  ApplyDiplomacyIcon(row->DiplomacyIcon(), profile ? profile->DiplomacyStatus() : AllianceDiplomacyStatus::Neutral);
}

void RefreshDiplomacyPicker(AllianceDiplomacyStatusViewController* picker)
{
  auto* group   = picker->StatusItemGroup();
  auto* toggles = unity::Alive(group) ? group->ToggleWidgets() : nullptr;
  if (!toggles || toggles->size() != diplomacy::kMarkers.size() + 1)
    return;
  // The serialized array uses status values, independent of the buttons' visual order. Neutral stays native.
  for (const auto& marker : diplomacy::kMarkers) {
    auto* toggle = (*toggles)[static_cast<size_t>(marker.status)];
    if (unity::Alive(toggle))
      ApplyDiplomacyIcon(toggle->ActionIcon(), marker.status);
  }
}

void AllianceDiplomacyListItemWidget_SetWidgetData_Hook(auto original, AllianceDiplomacyListItemWidget* _this)
{
  original(_this);
  Diplomacy().rows.Observe(_this);
  if (Diplomacy().active.load(std::memory_order_acquire))
    RefreshDiplomacyRow(_this);
}

void AllianceDiplomacyStatusViewController_OnDidBindCanvasContext_Hook(auto                                   original,
                                                                       AllianceDiplomacyStatusViewController* _this)
{
  original(_this);
  Diplomacy().pickers.Observe(_this);
  if (Diplomacy().active.load(std::memory_order_acquire))
    RefreshDiplomacyPicker(_this);
}

void UpdateDiplomacyBadges()
{
  auto&                  state  = Diplomacy();
  const auto             icons  = Config::Get().ui.diplomacy_icons;
  const DiplomacyTagSet* active = nullptr;
  if (icons != DiplomacyIcons::kNative) {
    PrepareDiplomacyAtlas();
    if (state.atlases[kSystemBadgeStyle])
      active = &state.sets[icons == DiplomacyIcons::kAbaldron ? 1 : 0];
  }
  if (active == state.active.load(std::memory_order_relaxed))
    return;
  state.active.store(active, std::memory_order_release);

  // Refresh visible and pooled widgets only when the player switches icon sets.
  state.rows.Refresh(RefreshDiplomacyRow);
  state.pickers.Refresh(RefreshDiplomacyPicker);
  state.labels.Refresh([](unity::TMP_Text* label) {
    auto* value = label->Get<"text", Il2CppString*>();
    if (DiplomacyLabelText(value) != diplomacy::BadgeText::None)
      label->Set<"text">(value);
  });
}

bool InstallDiplomacyMarkers()
{
  il2cpp::HookSet hooks("DiplomacyMarkers");
  IL2CPP_STAGE_AT(
      hooks,
      il2cpp::CheckedEntry(LanguageManager::Class::Method<bool(Il2CppString*&, int32_t, Il2CppString*)>("Localize")),
      LanguageManager_Localize_Hook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(unity::TMP_Text::Class::Method<void(Il2CppString*)>("set_text")),
                  TMP_Text_SetText_Hook);
  return hooks.Commit();
}

// A missing override must never redirect all widgets through a diplomacy-specific hook.
template <typename Owner> void* DiplomacyOverride(const char* name)
{
  auto method = Owner::Class::template Method<void()>(name);
  return method && method.Info()->klass == Owner::Class::Raw() ? il2cpp::CheckedEntry(method) : nullptr;
}

bool InstallAllianceDiplomacyIcons()
{
  // The existing map and text hooks stay available if the game changes its diplomacy widgets.
  il2cpp::HookSet hooks("AllianceDiplomacyIcons");
  IL2CPP_STAGE_AT(hooks, DiplomacyOverride<AllianceDiplomacyListItemWidget>("SetWidgetData"),
                  AllianceDiplomacyListItemWidget_SetWidgetData_Hook);
  IL2CPP_STAGE_AT(hooks, DiplomacyOverride<AllianceDiplomacyStatusViewController>("OnDidBindCanvasContext"),
                  AllianceDiplomacyStatusViewController_OnDidBindCanvasContext_Hook);
  return hooks.Commit();
}
} // namespace

const Feature kDiplomacyMarkers{"DiplomacyMarkers", &Config::Patches::diplomacymarkerhooks, InstallDiplomacyMarkers,
                                UpdateDiplomacyBadges};
const Feature kAllianceDiplomacyIcons{"AllianceDiplomacyIcons", &Config::Patches::diplomacymarkerhooks,
                                      InstallAllianceDiplomacyIcons};

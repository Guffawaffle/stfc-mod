// [ui].diplomacy_icons selects the game's alliance symbols, round badges or Abaldron's Icons.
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
#include <string>
#include <string_view>

namespace
{
struct BadgeLayout {
  std::string_view atlas_name;
  float            scale;
  float            center_height;
};

enum DiplomacyBadgeStyle : size_t { kSystemBadgeStyle, kGalaxyBadgeStyle, kSystemCardBadgeStyle, kBadgeStyleCount };

// System badges align with level digits. Galaxy labels and the selected system card have different bars.
constexpr std::array<BadgeLayout, kBadgeStyleCount> kDiplomacyBadgeLayouts{{
    {"STFC_DIPLOMACY_BADGES", 1.45f, 0.4875f},
    {"STFC_DIPLOMACY_GALAXY", 1.68f, 0.13f},
    {"STFC_DIPLOMACY_SYSTEM_CARD", 1.45f, 0.05f},
}};
constexpr std::string_view                          kBadgeTagStart = "<sprite=\"STFC_DIPLOMACY_";
constexpr std::string_view                          kBadgeTagEnd   = " tint=0>";

struct DiplomacyMarker {
  // Client 281: standalone status and alliance tag entries in the alliances category.
  std::array<uint32_t, 2> keys;
  std::string_view        native_token;
};

constexpr std::array<DiplomacyMarker, 6> kDiplomacyMarkers{{
    {{0x0AB12102, 0x5482F565}, "<color=#b580ff>\xE2\x87\xA0</color>"}, // Ally
    {{0x7D1A837A, 0x194BF657}, "<color=#b580ff>\xE2\x87\x9E</color>"}, // Friendly
    {{0xF8587308, 0xA6FECE03}, "<color=#6ce8d0>\xE2\x86\xB7</color>"}, // Civil
    {{0x16549ACA, 0xFE17968F}, "<color=#fbdb50>\xE2\x86\xB6</color>"}, // Caution
    {{0x3F6CF4AD, 0x8F013641}, "<color=#ff8080>\xE2\x86\xB8</color>"}, // Unfriendly
    {{0x3D409DE1, 0x1D8A76B1}, "<color=#ff8080>\xE2\x87\x9F</color>"}, // Enemy
}};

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

using DiplomacyTags   = std::array<std::string, kDiplomacyMarkers.size()>;
using DiplomacyTagSet = std::array<DiplomacyTags, kBadgeStyleCount>;

struct DiplomacyState {
  DiplomacyState()
  {
    for (size_t set = 0; set < sets.size(); ++set)
      for (size_t style = 0; style < kDiplomacyBadgeLayouts.size(); ++style)
        for (size_t index = 0; index < kDiplomacyMarkers.size(); ++index)
          sets[set][style][index] =
              DiplomacyBadgeTag(kDiplomacyBadgeLayouts[style].atlas_name, set * kDiplomacyMarkers.size() + index);
  }

  std::array<DiplomacyTagSet, 2>                 sets;
  std::array<il2cpp::GcHandle, kBadgeStyleCount> atlases;
  std::atomic<const DiplomacyTagSet*>            active{nullptr};
  bool                                           atlas_attempted = false;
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

bool LanguageManager_Localize_Hook(auto original, LanguageManager* manager, Il2CppString*& translation, int32_t key,
                                   Il2CppString* category)
{
  const bool  localized = original(manager, translation, key, category);
  const auto* active    = Diplomacy().active.load(std::memory_order_acquire);
  if (!localized || !translation || !active)
    return localized;

  for (size_t i = 0; i < kDiplomacyMarkers.size(); ++i) {
    const auto& marker = kDiplomacyMarkers[i];
    if (std::ranges::find(marker.keys, static_cast<uint32_t>(key)) == marker.keys.end())
      continue;
    if (!il2cpp::Equals(category, "alliances"))
      return localized;
    auto       text   = il2cpp::ToUtf8(translation);
    const auto offset = text.find(marker.native_token);
    if (offset == std::string::npos)
      return localized;
    text.replace(offset, marker.native_token.size(), (*active)[kSystemBadgeStyle][i]);
    if (auto* updated = il2cpp::NewString(text))
      il2cpp_gc_wbarrier_set_field(nullptr, reinterpret_cast<void**>(&translation), updated);
    return localized;
  }
  return localized;
}

bool MayContainDiplomacyBadge(const Il2CppString* value, bool enabled)
{
  if (!value || value->length <= 0)
    return false;
  const auto* end = value->chars + value->length;
  if (std::search(value->chars, end, kBadgeTagStart.begin(), kBadgeTagStart.end()) != end)
    return true;
  // Skip UTF-8 conversion for unrelated labels. The full native rich-text tokens are checked before replacing.
  constexpr std::u16string_view native_glyphs = u"\u21e0\u21de\u21b7\u21b6\u21b8\u21df";
  return enabled && std::find_first_of(value->chars, end, native_glyphs.begin(), native_glyphs.end()) != end;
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
  const bool has_sprites = text.contains(kBadgeTagStart);
  bool       changed     = false;
  for (size_t index = 0; index < kDiplomacyMarkers.size(); ++index) {
    const auto native      = kDiplomacyMarkers[index].native_token;
    const auto replacement = target ? std::string_view{(*target)[index]} : native;
    if (target)
      changed |= ReplaceDiplomacyToken(text, native, replacement);
    if (has_sprites)
      for (const auto& set : Diplomacy().sets)
        for (const auto& tags : set)
          if (&tags != target)
            changed |= ReplaceDiplomacyToken(text, tags[index], replacement);
  }
  return changed;
}

void TMP_Text_SetText_Hook(auto original, unity::TMP_Text* label, Il2CppString* value)
{
  const auto* active = Diplomacy().active.load(std::memory_order_acquire);
  if (!MayContainDiplomacyBadge(value, active != nullptr))
    return original(label, value);

  auto text = il2cpp::ToUtf8(value);
  if (RewriteDiplomacyBadges(text, active ? &(*active)[DiplomacyStyleFor(label)] : nullptr))
    if (auto* replacement = il2cpp::NewString(text))
      value = replacement;
  original(label, value);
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

  // Update labels already on screen and pooled labels that can be shown again without a new text assignment.
  const auto labels = il2cpp::GcHandle::Strong(unity::FindObjectsOfType<unity::TMP_Text>(/*include_inactive=*/true));
  if (auto* items = labels.Get<il2cpp::Array<unity::TMP_Text*>>())
    for (auto* label : *items) {
      if (!unity::Alive(label))
        continue;
      auto* value = label->Get<"text", Il2CppString*>();
      if (MayContainDiplomacyBadge(value, active != nullptr))
        label->Set<"text">(value);
    }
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
} // namespace

const Feature kDiplomacyMarkers{"DiplomacyMarkers", &Config::Patches::diplomacymarkerhooks, InstallDiplomacyMarkers,
                                UpdateDiplomacyBadges};

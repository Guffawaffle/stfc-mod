// [patches].diplomacymarkerhooks replaces the six native inline alliance diplomacy glyphs with round badges.
#include "features.h"
#include "game/galaxy.h"
#include "game/ui.h"

#include "embedded_diplomacy_markers.h"
#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>
#include <unity/inline_sprites.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <string>

namespace
{
struct BadgeLayout {
  std::string_view atlas_name;
  float            scale;
  float            center_height;
};

// System badges align with the level digits. Galaxy badges fill the system-name label bar.
constexpr BadgeLayout                                     kSystemLayout{"STFC_DIPLOMACY_BADGES", 1.45f, 0.4875f};
constexpr BadgeLayout                                     kGalaxyLayout{"STFC_DIPLOMACY_GALAXY", 1.68f, 0.13f};
constexpr std::string_view                                kBadgeTagEnd       = " tint=0>";
constexpr int32_t                                         kDiplomacyTileSize = 96;
constexpr std::array<unity::inline_sprites::GlyphRect, 6> kDiplomacyAtlasRects{{
    {0, 96, 96, 96},
    {96, 96, 96, 96},
    {192, 96, 96, 96},
    {0, 0, 96, 96},
    {96, 0, 96, 96},
    {192, 0, 96, 96},
}};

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

std::string BadgeTagPrefix(std::string_view atlas_name)
{
  std::string prefix = "<sprite=\"";
  prefix += atlas_name;
  prefix += "\" index=";
  return prefix;
}

struct DiplomacyState {
  const std::string system_tag = BadgeTagPrefix(kSystemLayout.atlas_name);
  const std::string galaxy_tag = BadgeTagPrefix(kGalaxyLayout.atlas_name);
  il2cpp::GcHandle  system_atlas, galaxy_atlas;
  std::atomic<bool> system_ready{false}, galaxy_ready{false};
  bool              atlas_attempted = false, galaxy_alignment_installed = false;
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
  if (!unity::Alive(atlas_texture) || atlas_texture->width() != 3 * kDiplomacyTileSize
      || atlas_texture->height() != 2 * kDiplomacyTileSize) {
    spdlog::warn("[DiplomacyMarkers] Could not load the badge texture");
    return;
  }

  const auto register_atlas = [atlas_texture](BadgeLayout badge) {
    const unity::inline_sprites::GlyphLayout layout{.scale                = badge.scale,
                                                    .bearing_height_ratio = 0.5f + badge.center_height / badge.scale};
    return unity::inline_sprites::RegisterAtlas(il2cpp::NewString(badge.atlas_name), atlas_texture,
                                                kDiplomacyAtlasRects, layout);
  };
  state.system_atlas = register_atlas(kSystemLayout);
  if (!state.system_atlas) {
    spdlog::warn("[DiplomacyMarkers] Could not register the badge atlas");
    return;
  }
  state.system_ready.store(true, std::memory_order_release);
  spdlog::info("[DiplomacyMarkers] Six alliance badges available");

  if (state.galaxy_alignment_installed) {
    state.galaxy_atlas = register_atlas(kGalaxyLayout);
    if (state.galaxy_atlas) {
      state.galaxy_ready.store(true, std::memory_order_release);
      spdlog::info("[DiplomacyMarkers] Galaxy badge alignment available");
    } else {
      spdlog::warn("[DiplomacyMarkers] Could not register the Galaxy badge alignment");
    }
  }
}

bool LanguageManager_Localize_Hook(auto original, LanguageManager* manager, Il2CppString*& translation, int32_t key,
                                   Il2CppString* category)
{
  const bool  localized = original(manager, translation, key, category);
  const auto& state     = Diplomacy();
  if (!localized || !translation || !state.system_ready.load(std::memory_order_acquire))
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
    std::string replacement = state.system_tag;
    replacement += std::to_string(i);
    replacement += kBadgeTagEnd;
    text.replace(offset, marker.native_token.size(), replacement);
    if (auto* updated = il2cpp::NewString(text))
      il2cpp_gc_wbarrier_set_field(nullptr, reinterpret_cast<void**>(&translation), updated);
    return localized;
  }
  return localized;
}

bool AlignGalaxyBadges(std::string& text)
{
  const auto& state   = Diplomacy();
  bool        aligned = false;
  for (auto offset = text.find(state.system_tag); offset != std::string::npos;
       offset      = text.find(state.system_tag, offset + 1)) {
    const auto index = offset + state.system_tag.size();
    if (index < text.size() && text[index] >= '0' && static_cast<size_t>(text[index] - '0') < kDiplomacyMarkers.size()
        && std::string_view{text}.substr(index + 1).starts_with(kBadgeTagEnd)) {
      text.replace(offset, state.system_tag.size(), state.galaxy_tag);
      aligned = true;
    }
  }
  return aligned;
}

void TMP_Text_SetText_Hook(auto original, unity::TMP_Text* label, Il2CppString* value)
{
  const auto& state = Diplomacy();
  if (!state.galaxy_ready.load(std::memory_order_acquire) || !value
      || value->length < static_cast<int32_t>(state.system_tag.size())
      || std::search(value->chars, value->chars + value->length, state.system_tag.begin(), state.system_tag.end())
             == value->chars + value->length)
    return original(label, value);

  // TextLocalizer delivers both cached and freshly formatted Galaxy names through this setter.
  auto* type = galaxy_binding::Star::Class::TypeObject();
  if (!label || !type)
    return original(label, value);
  const auto owner = label->TryCall<"GetComponentInParent", unity::Component*(Il2CppReflectionType*, bool)>(type, true);
  if (!owner || !owner.value || !owner.value->Is<galaxy_binding::Star>())
    return original(label, value);

  auto text = il2cpp::ToUtf8(value);
  if (AlignGalaxyBadges(text))
    if (auto* replacement = il2cpp::NewString(text))
      value = replacement;
  original(label, value);
}

bool InstallDiplomacyMarkers()
{
  il2cpp::HookSet hooks("DiplomacyMarkers");
  IL2CPP_STAGE_AT(
      hooks,
      il2cpp::CheckedEntry(LanguageManager::Class::Method<bool(Il2CppString*&, int32_t, Il2CppString*)>("Localize")),
      LanguageManager_Localize_Hook);
  if (!hooks.Commit())
    return false;
  il2cpp::HookSet alignment("DiplomacyMarkersGalaxy");
  IL2CPP_STAGE_AT(alignment, il2cpp::CheckedEntry(unity::TMP_Text::Class::Method<void(Il2CppString*)>("set_text")),
                  TMP_Text_SetText_Hook);
  Diplomacy().galaxy_alignment_installed = alignment.Commit();
  return true;
}
} // namespace

const Feature kDiplomacyMarkers{"DiplomacyMarkers", &Config::Patches::diplomacymarkerhooks, InstallDiplomacyMarkers,
                                PrepareDiplomacyAtlas};

#pragma once

#include "scene.h"

#include <span>

namespace unity::inline_sprites
{
struct GlyphRect {
  int32_t x, y, width, height;
};

struct GlyphMetrics {
  float width, height, horizontal_bearing_x, horizontal_bearing_y, horizontal_advance;
};

struct GlyphLayout {
  float scale;
  float bearing_height_ratio;
};

struct SpriteGlyph : il2cpp::Object {
  using Class = il2cpp::Class<"Unity.TextMeshPro", "TMPro", "TMP_SpriteGlyph">;
};

struct SpriteAsset : il2cpp::Object {
  using Class = il2cpp::Class<"Unity.TextMeshPro", "TMPro", "TMP_SpriteAsset">;
};

struct SpriteCharacter : il2cpp::Object {
  using Class = il2cpp::Class<"Unity.TextMeshPro", "TMPro", "TMP_SpriteCharacter">;
};

struct ScriptableObject : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "ScriptableObject">;
};

using TextUtilities      = il2cpp::Class<"Unity.TextMeshPro", "TMPro", "TMP_TextUtilities">;
using MaterialReferences = il2cpp::Class<"Unity.TextMeshPro", "TMPro", "MaterialReferenceManager">;

// Creates a named sprite atlas for <sprite="name" index=N>. The texture and owned
// material stay available to TMP across scene reloads.
inline il2cpp::GcHandle RegisterAtlas(Il2CppString* name, Texture2D* texture, std::span<const GlyphRect> regions,
                                      GlyphLayout layout)
{
  if (!name || !Alive(texture) || regions.empty())
    return {};
  const auto hash = TextUtilities::TryCall<"GetHashCodeCaseInSensitive", uint32_t>(name);
  if (!hash)
    return {};
  const auto   hash_code = static_cast<int32_t>(hash.value);
  SpriteAsset* existing  = nullptr;
  const auto   found =
      MaterialReferences::TryCall<"TryGetSpriteAsset", bool(int32_t, SpriteAsset*&)>(hash_code, existing);
  if (!found || found.value)
    return {};

  auto* type = SpriteAsset::Class::TypeObject();
  if (!type)
    return {};
  const auto created = ScriptableObject::Class::TryCall<"CreateInstance", ScriptableObject*>(type);
  auto       root =
      created && created.value ? il2cpp::GcHandle::Strong(created.value->As<SpriteAsset>()) : il2cpp::GcHandle{};
  auto* atlas = root.Get<SpriteAsset>();
  auto* sheet = texture->As<Texture>();
  if (!Alive(atlas) || !sheet)
    return {};

  atlas->SetField<"spriteSheet">(sheet);
  if (atlas->Field<"spriteSheet", Texture*>() != sheet)
    return {};
  const auto material        = atlas->TryCall<"GetDefaultSpriteMaterial", Material*>();
  auto       material_root   = material ? il2cpp::GcHandle::Strong(material.value) : il2cpp::GcHandle{};
  auto*      sprite_material = material_root.Get<Material>();
  auto*      version         = il2cpp::NewString("1.1.0");
  if (!Alive(sprite_material) || !version || !atlas->TryCall<"set_name", void>(name)
      || !atlas->TryCall<"set_version", void>(version) || !atlas->TryCall<"set_hashCode", void>(hash_code)
      || !atlas->TryCall<"set_material", void>(sprite_material))
    return {};

  auto* glyphs     = atlas->Get<"spriteGlyphTable", il2cpp::List<SpriteGlyph*>*>();
  auto* characters = atlas->Get<"spriteCharacterTable", il2cpp::List<SpriteCharacter*>*>();
  if (!glyphs || !characters || glyphs->Count() != 0 || characters->Count() != 0)
    return {};
  for (uint32_t i = 0; i < regions.size(); ++i) {
    const auto&        cell  = regions[i];
    const float        width = static_cast<float>(cell.width), height = static_cast<float>(cell.height);
    const GlyphMetrics metrics{width, height, 0, height * layout.bearing_height_ratio, width * 1.04f};
    // TMP normalizes sprite height to the active font. Glyph scale enlarges the normalized sprite.
    auto  glyph_root = il2cpp::GcHandle::Strong(il2cpp::Allocate<SpriteGlyph>());
    auto* glyph      = glyph_root.Get<SpriteGlyph>();
    if (!glyph || !glyph->TryCall<".ctor", void>(i, metrics, cell, layout.scale, int32_t{0}))
      return {};
    auto  character_root = il2cpp::GcHandle::Strong(il2cpp::Allocate<SpriteCharacter>());
    auto* character      = character_root.Get<SpriteCharacter>();
    if (!character || !character->TryCall<".ctor", void>(uint32_t{0xE000} + i, atlas, glyph)
        || !glyphs->TryCall<"Add", void>(glyph) || !characters->TryCall<"Add", void>(character))
      return {};
  }

  const auto count = static_cast<int32_t>(regions.size());
  if (glyphs->Count() != count || characters->Count() != count || !atlas->TryCall<"UpdateLookupTables", void>())
    return {};

  constexpr int32_t dont_unload_unused_asset = 32; // UnityEngine.HideFlags.DontUnloadUnusedAsset.
  if (!texture->TryCall<"set_hideFlags", void>(dont_unload_unused_asset)
      || !sprite_material->TryCall<"set_hideFlags", void>(dont_unload_unused_asset)
      || !atlas->TryCall<"set_hideFlags", void>(dont_unload_unused_asset)
      || !MaterialReferences::TryCall<"AddSpriteAsset", void>(hash_code, atlas))
    return {};
  SpriteAsset* registered = nullptr;
  const auto   observed =
      MaterialReferences::TryCall<"TryGetSpriteAsset", bool(int32_t, SpriteAsset*&)>(hash_code, registered);
  return observed && observed.value && registered == atlas ? std::move(root) : il2cpp::GcHandle{};
}
} // namespace unity::inline_sprites

// Ship models: [exports] save_models, which saves each ship and hostile model the game loads as
// <exports>/models/<art id>.glb, and each ship skin as models/skins/<art id>.glb, with the textures the game draws
// it with, for 3D battle replays. Beside them, hulls.json maps hull ids to art ids and models.json lists the quality
// level of each saved model against the best its ship offers. The buildings of the station view, such as defense
// platforms, are saved as models/buildings/<id>_<variant>.glb. The stations of the system view are saved as
// models/stations/<case>.glb, with stations.json saying which dock count and so on draws which.
//
// The model bundles point every part at a shared placeholder material and the game streams the real ones onto the
// ship it spawns, so the frame function saves spawned ships once their AssetLODStreaming reaches its target quality,
// from the most detailed level loaded. Meshes keep no CPU copy, so their vertex and index buffers are read back from
// the GPU. A model's looping animation, such as spinning rings, is saved with it. A model is saved once, and again
// only when a more detailed level loads.

#include "config.h"
#include "features/features.h"
#include "file.h"
#include "sync/sync.h"

#include "game/assets.h"

#include <il2cpp/il2cpp.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <unity/core.h>
#include <unity/graphics.h>
#include <unity/tracker.h>

#include <algorithm>
#include <bit>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
// --- Bundle names ---

// What a model is saved as: models/<art>.glb, models/skins/<art>.glb for a ship skin, or
// models/buildings/<id>_<variant>.glb for a building of the station view, such as a defense platform.
struct ModelKey {
  int64_t     art  = 0;
  bool        skin = false;
  std::string building; // "<id>_<variant>", empty for a ship

  std::string Name() const
  { return building.empty() ? (skin ? "skins/" : "") + std::to_string(art) : "buildings/" + building; }
  // For the log: "model 12", "skin 637" or "station building 13_1".
  std::string Label() const
  { return building.empty() ? (skin ? "skin " : "model ") + std::to_string(art) : "station building " + building; }
};

struct ShipBundleName {
  ModelKey key;
  // A model bundle, rather than textures or materials.
  bool model = false;
  // The model's quality level, higher being more detailed; -1 for a bundle without one.
  int32_t quality = -1;
};

int32_t ParseNumber(std::string_view& text, size_t most)
{
  int32_t value  = 0;
  size_t  digits = 0;
  for (; digits < text.size() && digits < most && text[digits] >= '0' && text[digits] <= '9'; ++digits)
    value = value * 10 + (text[digits] - '0');
  text.remove_prefix(digits);
  return digits ? value : -1;
}

// "ship_012_models_qlt2" is art 12's model at quality 2, "ship_skin_637_textures" skin 637's textures and
// "ship_prefab_starbase_13_1_models_qlt4" variant 1 of station building 13.
std::optional<ShipBundleName> ParseShipBundleAt(std::string_view name)
{
  constexpr std::string_view kPrefix = "ship_", kSkin = "skin_", kBuilding = "prefab_starbase_";
  if (!name.starts_with(kPrefix))
    return std::nullopt;
  name.remove_prefix(kPrefix.size());
  ShipBundleName found;
  if (name.starts_with(kBuilding)) {
    name.remove_prefix(kBuilding.size());
    const auto start = name;
    if (ParseNumber(name, 9) < 0 || !name.starts_with('_'))
      return std::nullopt;
    name.remove_prefix(1);
    if (ParseNumber(name, 9) < 0)
      return std::nullopt;
    found.key.building = std::string(start.substr(0, start.size() - name.size()));
  } else {
    found.key.skin = name.starts_with(kSkin);
    if (found.key.skin)
      name.remove_prefix(kSkin.size());
    const auto art = ParseNumber(name, 9);
    if (art < 0 || !name.starts_with('_'))
      return std::nullopt;
    found.key.art = art;
  }
  for (const std::string_view kind : {"_models", "_model"})
    if (name.starts_with(kind)) {
      name.remove_prefix(kind.size());
      found.model = true;
      if (name.starts_with("_qlt")) {
        name.remove_prefix(4);
        found.quality = ParseNumber(name, 4);
      }
      break;
    }
  return found;
}

std::string Lowercase(std::string text)
{
  std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return text;
}

// Every ship bundle name in `text`, such as a resource path, ignoring case.
std::vector<ShipBundleName> FindShipBundles(const std::string& text)
{
  std::vector<ShipBundleName> found;
  const auto                  lower = Lowercase(text);
  for (size_t at = lower.find("ship_"); at != std::string::npos; at = lower.find("ship_", at + 1))
    if (const auto bundle = ParseShipBundleAt(std::string_view(lower).substr(at)))
      found.push_back(*bundle);
  return found;
}

// The quality level in an object's name, such as "model_ship_145_QLT4(Clone)"; -1 when it has none.
int32_t NamedQuality(const std::string& name)
{
  const auto lower = Lowercase(name);
  for (size_t at = lower.find("qlt"); at != std::string::npos; at = lower.find("qlt", at + 1)) {
    auto rest = std::string_view(lower).substr(at + 3);
    if (const auto quality = ParseNumber(rest, 4); quality >= 0)
      return quality;
  }
  return -1;
}

// --- Vertex data ---

float HalfToFloat(uint16_t half)
{
  const uint32_t sign     = (half & 0x8000u) << 16;
  const uint32_t exponent = (half >> 10) & 0x1Fu;
  const uint32_t mantissa = half & 0x3FFu;
  if (exponent == 0)
    return (sign ? -1.0f : 1.0f) * std::ldexp(static_cast<float>(mantissa), -24);
  if (exponent == 31)
    return std::bit_cast<float>(sign | 0x7F800000u | (mantissa << 13));
  return std::bit_cast<float>(sign | ((exponent + 112) << 23) | (mantissa << 13));
}

template <typename T> T ReadRaw(const uint8_t* at)
{
  T value;
  std::memcpy(&value, at, sizeof(T));
  return value;
}

// One component of an attribute, as a float. Normalized formats map to [0, 1] or [-1, 1].
float ReadComponent(const uint8_t* at, unity::Mesh::Format format)
{
  using F = unity::Mesh::Format;
  switch (format) {
  case F::Float32:
    return ReadRaw<float>(at);
  case F::Float16:
    return HalfToFloat(ReadRaw<uint16_t>(at));
  case F::UNorm8:
    return *at / 255.0f;
  case F::SNorm8:
    return std::max(static_cast<int8_t>(*at) / 127.0f, -1.0f);
  case F::UNorm16:
    return ReadRaw<uint16_t>(at) / 65535.0f;
  case F::SNorm16:
    return std::max(ReadRaw<int16_t>(at) / 32767.0f, -1.0f);
  case F::UInt8:
    return *at;
  case F::SInt8:
    return static_cast<int8_t>(*at);
  case F::UInt16:
    return ReadRaw<uint16_t>(at);
  case F::SInt16:
    return ReadRaw<int16_t>(at);
  case F::UInt32:
    return static_cast<float>(ReadRaw<uint32_t>(at));
  case F::SInt32:
    return static_cast<float>(ReadRaw<int32_t>(at));
  }
  return 0;
}

size_t ComponentSize(unity::Mesh::Format format)
{
  using F = unity::Mesh::Format;
  switch (format) {
  case F::Float32:
  case F::UInt32:
  case F::SInt32:
    return 4;
  case F::Float16:
  case F::UNorm16:
  case F::SNorm16:
  case F::UInt16:
  case F::SInt16:
    return 2;
  default:
    return 1;
  }
}

// A mesh as plain arrays, in the model's space, mirrored into glTF's right-handed axes.
struct ModelPart {
  std::string                        name;
  std::vector<float>                 positions; // xyz
  std::vector<float>                 normals;   // xyz, empty when the mesh has none
  std::vector<float>                 uvs;       // uv, empty when the mesh has none
  std::vector<std::vector<uint32_t>> submeshes; // triangle indices into the vertices
};

// Reads one attribute of every vertex into `out`, `wanted` components each. False when the attribute is missing or
// its buffer is short.
bool ReadAttribute(unity::Mesh* mesh, unity::Mesh::Attribute attribute, int32_t wanted, int32_t vertices,
                   std::map<int32_t, std::vector<uint8_t>>& streams, std::vector<float>& out)
{
  if (!mesh->HasVertexAttribute(attribute))
    return false;
  const auto layout = mesh->AttributeLayout(attribute);
  if (layout.dimension < wanted || layout.stream < 0)
    return false;
  auto found = streams.find(layout.stream);
  if (found == streams.end())
    found = streams.emplace(layout.stream, mesh->VertexBufferData(layout.stream)).first;
  const auto&  data   = found->second;
  const size_t stride = static_cast<size_t>(mesh->VertexBufferStride(layout.stream));
  const size_t size   = ComponentSize(layout.format);
  if (!stride || data.size() < stride * static_cast<size_t>(vertices))
    return false;
  out.resize(static_cast<size_t>(vertices) * wanted);
  for (size_t v = 0; v < static_cast<size_t>(vertices); ++v)
    for (size_t c = 0; c < static_cast<size_t>(wanted); ++c)
      out[v * wanted + c] = ReadComponent(data.data() + v * stride + layout.offset + c * size, layout.format);
  return true;
}

// The mesh placed by `placement`. Empty positions when it could not be read.
ModelPart ReadPart(unity::Mesh* mesh, const unity::Matrix4x4& placement)
{
  ModelPart part{.name = mesh->Name()};
  const int32_t vertices = mesh->vertexCount();
  if (vertices <= 0)
    return part;
  std::map<int32_t, std::vector<uint8_t>> streams;
  using A = unity::Mesh::Attribute;
  if (!ReadAttribute(mesh, A::Position, 3, vertices, streams, part.positions))
    return part;
  ReadAttribute(mesh, A::Normal, 3, vertices, streams, part.normals);
  ReadAttribute(mesh, A::TexCoord0, 2, vertices, streams, part.uvs);

  // Unity is left-handed and glTF right-handed: mirror x. That also turns Unity's clockwise front faces into glTF's
  // counter-clockwise ones. glTF texture coordinates start at the top of the image, Unity's at the bottom.
  for (size_t v = 0; v < part.positions.size(); v += 3) {
    const auto p = placement.MultiplyPoint({part.positions[v], part.positions[v + 1], part.positions[v + 2]});
    part.positions[v] = -p.x, part.positions[v + 1] = p.y, part.positions[v + 2] = p.z;
  }
  for (size_t v = 0; v < part.normals.size(); v += 3) {
    auto        n      = placement.MultiplyVector({part.normals[v], part.normals[v + 1], part.normals[v + 2]});
    const float length = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    if (length > 0)
      n = n * (1.0f / length);
    part.normals[v] = -n.x, part.normals[v + 1] = n.y, part.normals[v + 2] = n.z;
  }
  for (size_t v = 1; v < part.uvs.size(); v += 2)
    part.uvs[v] = 1.0f - part.uvs[v];

  const auto    indices = mesh->IndexBufferData();
  const bool    wide    = mesh->indexFormat() == 1;
  const size_t  width   = wide ? 4 : 2;
  const size_t  count   = indices.size() / width;
  const int32_t parts   = mesh->subMeshCount();
  for (int32_t s = 0; s < parts; ++s) {
    const auto           sub = mesh->GetSubMesh(s);
    std::vector<uint32_t> triangles;
    if (sub.topology == 0 && sub.indexStart >= 0 && sub.indexCount >= 0
        && static_cast<size_t>(sub.indexStart) + sub.indexCount <= count) {
      triangles.reserve(sub.indexCount);
      for (int32_t i = 0; i < sub.indexCount; ++i) {
        const auto*   at    = indices.data() + (static_cast<size_t>(sub.indexStart) + i) * width;
        const int64_t index = (wide ? ReadRaw<uint32_t>(at) : ReadRaw<uint16_t>(at)) + int64_t{sub.baseVertex};
        triangles.push_back(index >= 0 && index < vertices ? static_cast<uint32_t>(index) : 0);
      }
    }
    part.submeshes.push_back(std::move(triangles));
  }
  return part;
}

// --- glTF binary ---

class ModelGlb
{
public:
  ModelGlb()
  {
    json_ = {{"asset", {{"version", "2.0"}, {"generator", "STFC Community Mod"}}},
             {"samplers", {{{"magFilter", 9729}, {"minFilter", 9987}, {"wrapS", 10497}, {"wrapT", 10497}}}}};
    for (const auto* key : {"bufferViews", "accessors", "images", "textures", "materials", "meshes", "nodes"})
      json_[key] = nlohmann::json::array();
  }

  // `vertex` data is bound as a vertex buffer; animation keys are not.
  int32_t Floats(const std::vector<float>& values, const char* type, int32_t width, bool bounds, bool vertex = true)
  {
    nlohmann::json accessor{{"bufferView", View(values.data(), values.size() * sizeof(float), vertex ? 34962 : 0)},
                            {"componentType", 5126},
                            {"count", values.size() / width},
                            {"type", type}};
    if (bounds && !values.empty()) {
      std::vector<float> low(values.begin(), values.begin() + width), high = low;
      for (size_t i = 0; i < values.size(); ++i) {
        low[i % width]  = std::min(low[i % width], values[i]);
        high[i % width] = std::max(high[i % width], values[i]);
      }
      accessor["min"] = low;
      accessor["max"] = high;
    }
    json_["accessors"].push_back(std::move(accessor));
    return static_cast<int32_t>(json_["accessors"].size()) - 1;
  }
  int32_t Indices(const std::vector<uint32_t>& values)
  {
    json_["accessors"].push_back({{"bufferView", View(values.data(), values.size() * sizeof(uint32_t), 34963)},
                                  {"componentType", 5125},
                                  {"count", values.size()},
                                  {"type", "SCALAR"}});
    return static_cast<int32_t>(json_["accessors"].size()) - 1;
  }
  int32_t Png(const std::vector<uint8_t>& png)
  {
    json_["images"].push_back({{"bufferView", View(png.data(), png.size(), 0)}, {"mimeType", "image/png"}});
    json_["textures"].push_back({{"sampler", 0}, {"source", json_["images"].size() - 1}});
    return static_cast<int32_t>(json_["textures"].size()) - 1;
  }
  nlohmann::json& json()
  { return json_; }

  std::string Bytes()
  {
    Pad(binary_, 0);
    json_["buffers"] = {{{"byteLength", binary_.size()}}};
    auto text        = json_.dump();
    while (text.size() % 4)
      text += ' ';
    std::string out;
    const auto  put = [&out](uint32_t value) { out.append(reinterpret_cast<const char*>(&value), 4); };
    put(0x46546C67);
    put(2);
    put(static_cast<uint32_t>(12 + 8 + text.size() + 8 + binary_.size()));
    put(static_cast<uint32_t>(text.size()));
    put(0x4E4F534A);
    out += text;
    put(static_cast<uint32_t>(binary_.size()));
    put(0x004E4942);
    out.append(reinterpret_cast<const char*>(binary_.data()), binary_.size());
    return out;
  }

private:
  static void Pad(std::vector<uint8_t>& bytes, uint8_t with)
  {
    while (bytes.size() % 4)
      bytes.push_back(with);
  }
  int32_t View(const void* data, size_t size, int32_t target)
  {
    Pad(binary_, 0);
    nlohmann::json view{{"buffer", 0}, {"byteOffset", binary_.size()}, {"byteLength", size}};
    if (target)
      view["target"] = target;
    const auto* bytes = static_cast<const uint8_t*>(data);
    binary_.insert(binary_.end(), bytes, bytes + size);
    json_["bufferViews"].push_back(std::move(view));
    return static_cast<int32_t>(json_["bufferViews"].size()) - 1;
  }

  nlohmann::json       json_;
  std::vector<uint8_t> binary_;
};

// --- Export ---

constexpr std::string_view kDiffuseProperties[]  = {"_MainTex", "_Diffuse", "_BaseMap", "_Albedo"};
constexpr std::string_view kEmissiveProperties[] = {"_Emissive", "_EmissionMap", "_Emission"};

unity::Texture* FirstTexture(unity::Material* material, std::span<const std::string_view> properties)
{
  for (const auto property : properties)
    if (auto* texture = unity::MaterialTexture(material, property))
      return texture;
  return nullptr;
}

// The textures and materials of one file, each written once.
class GlbMaterials
{
public:
  explicit GlbMaterials(ModelGlb& glb) : glb_(glb) {}

  // The material's index in the file, or -1 for one without a base texture: that draws an effect, such as an engine
  // trail or a shield, that would show as a solid shape.
  int32_t Index(unity::Material* material)
  {
    if (!material)
      return -1;
    if (const auto found = materials_.find(material); found != materials_.end())
      return found->second;
    const auto diffuse = Texture(FirstTexture(material, kDiffuseProperties));
    if (diffuse < 0) {
      materials_.emplace(material, -1);
      return -1;
    }
    nlohmann::json entry{{"name", material->Name()},
                         {"pbrMetallicRoughness",
                          {{"baseColorTexture", {{"index", diffuse}}}, {"metallicFactor", 0.35}, {"roughnessFactor", 0.55}}}};
    if (const auto emissive = Texture(FirstTexture(material, kEmissiveProperties)); emissive >= 0) {
      entry["emissiveTexture"] = {{"index", emissive}};
      entry["emissiveFactor"]  = {1.0, 1.0, 1.0};
    }
    glb_.json()["materials"].push_back(std::move(entry));
    const auto index = static_cast<int32_t>(glb_.json()["materials"].size()) - 1;
    materials_.emplace(material, index);
    return index;
  }

  // The material each submesh of `mesh` is drawn with, given the materials of its renderer.
  std::vector<int32_t> Used(unity::Mesh* mesh, il2cpp::Array<unity::Material*>* drawn)
  {
    const auto           count = drawn ? drawn->size() : 0;
    std::vector<int32_t> used(static_cast<size_t>(std::max(mesh->subMeshCount(), 0)), -1);
    for (size_t s = 0; s < used.size() && count; ++s)
      used[s] = Index((*drawn)[std::min(s, count - 1)]);
    return used;
  }

private:
  int32_t Texture(unity::Texture* texture)
  {
    if (!texture)
      return -1;
    if (const auto found = textures_.find(texture); found != textures_.end())
      return found->second;
    const auto png   = unity::EncodeTexturePng(texture);
    const auto index = png.empty() ? -1 : glb_.Png(png);
    textures_.emplace(texture, index);
    return index;
  }

  ModelGlb&                                     glb_;
  std::unordered_map<unity::Texture*, int32_t>  textures_;
  std::unordered_map<unity::Material*, int32_t> materials_;
};

// Adds `part` as a mesh, each submesh drawn with its material in `used`. Returns the mesh's index, or -1 when
// nothing of it is drawn.
int32_t AddGlbMesh(ModelGlb& glb, const ModelPart& part, const std::vector<int32_t>& used)
{
  if (part.positions.empty())
    return -1;
  nlohmann::json primitives = nlohmann::json::array();
  int32_t        position = -1, normal = -1, uv = -1;
  for (size_t s = 0; s < part.submeshes.size() && s < used.size(); ++s) {
    if (part.submeshes[s].empty() || used[s] < 0)
      continue;
    if (position < 0) {
      position = glb.Floats(part.positions, "VEC3", 3, true);
      normal   = part.normals.empty() ? -1 : glb.Floats(part.normals, "VEC3", 3, false);
      uv       = part.uvs.empty() ? -1 : glb.Floats(part.uvs, "VEC2", 2, false);
    }
    nlohmann::json primitive{{"attributes", {{"POSITION", position}}},
                             {"indices", glb.Indices(part.submeshes[s])},
                             {"material", used[s]}};
    if (normal >= 0)
      primitive["attributes"]["NORMAL"] = normal;
    if (uv >= 0)
      primitive["attributes"]["TEXCOORD_0"] = uv;
    primitives.push_back(std::move(primitive));
  }
  if (primitives.empty())
    return -1;
  glb.json()["meshes"].push_back({{"name", part.name}, {"primitives", std::move(primitives)}});
  return static_cast<int32_t>(glb.json()["meshes"].size()) - 1;
}

// Closes the file over `children` under a root node and writes <exports>/models/<name>.glb. False when it could not.
bool WriteGlb(const std::string& name, ModelGlb& glb, const std::string& root, nlohmann::json children)
{
  glb.json()["nodes"].push_back({{"name", root}, {"children", std::move(children)}});
  glb.json()["scenes"] = {{{"nodes", {glb.json()["nodes"].size() - 1}}}};
  glb.json()["scene"]  = 0;

  const auto      path = File::Export("models") / File::FromUtf8(name + ".glb");
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);
  if (!error)
    error = File::Save(path, glb.Bytes());
  if (error) {
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::warn("[ModelExport] cannot save {}: {}", File::ToUtf8(path), error.message());
    return false;
  }
  return true;
}

// --- Animation ---

constexpr unity::Matrix4x4 kIdentity{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};

bool SamePlacement(const unity::Matrix4x4& a, const unity::Matrix4x4& b)
{
  for (size_t i = 0; i < 16; ++i)
    if (std::abs(a.m[i] - b.m[i]) > 1e-4f)
      return false;
  return true;
}

// A placement as glTF's translation, rotation and scale, mirrored in x as the vertices are.
struct PlacementParts {
  float translation[3];
  float rotation[4]; // x, y, z, w
  float scale[3];
};

PlacementParts SplitPlacement(const unity::Matrix4x4& placement)
{
  const float* m = placement.m;
  float        axes[3][3], scale[3];
  for (int32_t column = 0; column < 3; ++column) {
    const float* axis = m + column * 4;
    scale[column]     = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    for (int32_t row = 0; row < 3; ++row)
      axes[column][row] = scale[column] > 0 ? axis[row] / scale[column] : (row == column ? 1.0f : 0.0f);
  }
  // A mirrored part: put the flip in the x scale, so the rest is a rotation.
  const float handed = axes[0][0] * (axes[1][1] * axes[2][2] - axes[1][2] * axes[2][1])
                       - axes[0][1] * (axes[1][0] * axes[2][2] - axes[1][2] * axes[2][0])
                       + axes[0][2] * (axes[1][0] * axes[2][1] - axes[1][1] * axes[2][0]);
  if (handed < 0) {
    scale[0] = -scale[0];
    for (float& value : axes[0])
      value = -value;
  }
  // axes[column][row] is the rotation matrix; r(row, column) reads it.
  const auto r = [&axes](int32_t row, int32_t column) { return axes[column][row]; };
  float      x, y, z, w;
  if (const float trace = r(0, 0) + r(1, 1) + r(2, 2); trace > 0) {
    const float root = std::sqrt(trace + 1.0f) * 2;
    w = root / 4, x = (r(2, 1) - r(1, 2)) / root, y = (r(0, 2) - r(2, 0)) / root, z = (r(1, 0) - r(0, 1)) / root;
  } else if (r(0, 0) > r(1, 1) && r(0, 0) > r(2, 2)) {
    const float root = std::sqrt(1.0f + r(0, 0) - r(1, 1) - r(2, 2)) * 2;
    w = (r(2, 1) - r(1, 2)) / root, x = root / 4, y = (r(0, 1) + r(1, 0)) / root, z = (r(0, 2) + r(2, 0)) / root;
  } else if (r(1, 1) > r(2, 2)) {
    const float root = std::sqrt(1.0f + r(1, 1) - r(0, 0) - r(2, 2)) * 2;
    w = (r(0, 2) - r(2, 0)) / root, x = (r(0, 1) + r(1, 0)) / root, y = root / 4, z = (r(1, 2) + r(2, 1)) / root;
  } else {
    const float root = std::sqrt(1.0f + r(2, 2) - r(0, 0) - r(1, 1)) * 2;
    w = (r(1, 0) - r(0, 1)) / root, x = (r(0, 2) + r(2, 0)) / root, y = (r(1, 2) + r(2, 1)) / root, z = root / 4;
  }
  // Mirroring x turns a rotation about (x, y, z) into the opposite one about (-x, y, z).
  return {{-m[12], m[13], m[14]}, {x, -y, -z, w}, {scale[0], scale[1], scale[2]}};
}

// Whether `transform` and its parents up to `root` are all active, whether or not `root` itself is.
bool ActiveBelow(unity::Transform* transform, unity::Transform* root)
{
  for (; transform && transform != root; transform = transform->parent()) {
    auto* object = transform->gameObject();
    if (!object || !object->activeSelf())
      return false;
  }
  return true;
}

// What a model that could not be saved is drawn with, for the log: each renderer's class and its materials' shaders.
std::string DescribeUnread(unity::GameObject* holder)
{
  std::string out;
  auto*       renderers = holder->GetComponentsInChildren<unity::Renderer>(true);
  for (auto* renderer : il2cpp::Items(renderers)) {
    if (!renderer || out.size() > 600)
      continue;
    out += (out.empty() ? "" : "; ") + il2cpp::ClassName(renderer->klass) + ":";
    for (auto* material : il2cpp::Items(renderer->sharedMaterials()))
      if (material) {
        auto* shader = material->shader();
        out += " " + material->Name() + " (" + (shader ? shader->Name() : "no shader")
               + (FirstTexture(material, kDiffuseProperties) ? ")" : ", no base texture)");
      }
  }
  return out.empty() ? "no renderers" : out;
}

// Writes <exports>/models/<key>.glb from one quality level of a spawned ship: the meshes it shows, placed in its own
// space, which is the model's, with the materials they are drawn with. Effects the game attaches to the ship sit
// outside it and are left out. Returns the number of parts saved, 0 when none could be read.
size_t SaveModel(const ModelKey& key, unity::GameObject* holder)
{
  auto* holder_transform = holder->transform();
  // The level is hidden when the ship shows another, so its inactive parts are skipped below instead.
  auto* filters = holder->GetComponentsInChildren<unity::MeshFilter>(true);
  if (!holder_transform)
    return 0;
  const auto to_model = unity::WorldToLocal(holder_transform);

  ModelGlb     glb;
  GlbMaterials materials(glb);

  // The parts to save, with the material each submesh is drawn with. A part drawn with none is left out.
  struct Source {
    unity::Mesh*                  mesh;
    unity::Transform*             transform;
    std::vector<int32_t>          used;
    std::vector<unity::Matrix4x4> keys; // its placement at each key of the animation
  };
  std::vector<Source> sources;
  for (auto* filter : il2cpp::Items(filters)) {
    auto* mesh = filter ? filter->sharedMesh() : nullptr;
    if (!mesh)
      continue;
    auto* transform = filter->transform();
    if (!transform || !ActiveBelow(transform, holder_transform))
      continue;
    auto* object   = filter->gameObject();
    auto* renderer = object ? object->GetComponent<unity::Renderer>() : nullptr;
    auto  used     = materials.Used(mesh, renderer ? renderer->sharedMaterials() : nullptr);
    if (!std::ranges::all_of(used, [](int32_t material) { return material < 0; }))
      sources.push_back({mesh, transform, std::move(used), {}});
  }
  // Some models, such as defense platforms, are skinned instead. They are saved as they rest, unposed.
  for (auto* skinned : il2cpp::Items(holder->GetComponentsInChildren<unity::SkinnedMeshRenderer>(true))) {
    auto* mesh = skinned ? skinned->sharedMesh() : nullptr;
    if (!mesh)
      continue;
    auto* transform = skinned->transform();
    if (!transform || !ActiveBelow(transform, holder_transform))
      continue;
    auto used = materials.Used(mesh, skinned->sharedMaterials());
    if (!std::ranges::all_of(used, [](int32_t material) { return material < 0; }))
      sources.push_back({mesh, transform, std::move(used), {}});
  }

  // A model that moves parts of itself, such as spinning rings, does so with a looping clip on a legacy Animation.
  // The clip's curves cannot be read, so it is stepped through and each part's placement noted at every step, then
  // put back where it was.
  constexpr float kKeysPerSecond = 24;
  float           length         = 0;
  if (auto* animation = holder->GetComponent<unity::Animation>(); animation && animation->GetStateCount() > 0)
    if (auto* state = animation->GetStateAtIndex(0); state && state->length() > 0) {
      length            = state->length();
      const auto before = state->normalizedTime();
      const auto steps  = std::clamp<int32_t>(std::lround(length * kKeysPerSecond), 2, 240);
      for (int32_t step = 0; step < steps; ++step) {
        state->SetNormalizedTime(static_cast<float>(step) / steps);
        if (!animation->Sample())
          break;
        for (auto& source : sources)
          source.keys.push_back(to_model * unity::LocalToWorld(source.transform));
      }
      state->SetNormalizedTime(before);
      animation->Sample();
    }

  nlohmann::json     children = nlohmann::json::array();
  nlohmann::json     channels = nlohmann::json::array(), samplers = nlohmann::json::array();
  int32_t            times = -1;
  for (const auto& source : sources) {
    const bool moves = std::ranges::any_of(source.keys, [&source](const unity::Matrix4x4& key) {
      return !SamePlacement(key, source.keys.front());
    });
    // A moving part keeps its own space and is placed by its node; a still one is placed here, in its vertices.
    const auto part = ReadPart(source.mesh, moves ? kIdentity : to_model * unity::LocalToWorld(source.transform));
    const auto mesh = AddGlbMesh(glb, part, source.used);
    if (mesh < 0)
      continue;
    nlohmann::json node{{"name", part.name}, {"mesh", mesh}};
    const auto     index = glb.json()["nodes"].size();
    if (moves) {
      // One more key than steps: the loop ends where it began.
      const auto         keys = source.keys.size() + 1;
      std::vector<float> translations, rotations;
      for (size_t k = 0; k < keys; ++k) {
        auto split = SplitPlacement(source.keys[k % source.keys.size()]);
        if (k == 0) {
          node["translation"] = split.translation;
          node["rotation"]    = split.rotation;
          node["scale"]       = split.scale;
        } else {
          // The same rotation has two signs; keep to the previous key's side so the turn between them is the short one.
          const float* last = rotations.data() + rotations.size() - 4;
          if (last[0] * split.rotation[0] + last[1] * split.rotation[1] + last[2] * split.rotation[2]
                  + last[3] * split.rotation[3]
              < 0)
            for (float& value : split.rotation)
              value = -value;
        }
        translations.insert(translations.end(), std::begin(split.translation), std::end(split.translation));
        rotations.insert(rotations.end(), std::begin(split.rotation), std::end(split.rotation));
      }
      if (times < 0) {
        std::vector<float> seconds(keys);
        for (size_t k = 0; k < keys; ++k)
          seconds[k] = length * static_cast<float>(k) / static_cast<float>(keys - 1);
        times = glb.Floats(seconds, "SCALAR", 1, true, false);
      }
      const std::pair<const char*, int32_t> outputs[] = {
          {"translation", glb.Floats(translations, "VEC3", 3, false, false)},
          {"rotation", glb.Floats(rotations, "VEC4", 4, false, false)},
      };
      for (const auto& [path, output] : outputs) {
        samplers.push_back({{"input", times}, {"output", output}, {"interpolation", "LINEAR"}});
        channels.push_back({{"sampler", samplers.size() - 1}, {"target", {{"node", index}, {"path", path}}}});
      }
    }
    glb.json()["nodes"].push_back(std::move(node));
    children.push_back(index);
  }
  if (!channels.empty())
    glb.json()["animations"] = {{{"name", "loop"}, {"channels", std::move(channels)}, {"samplers", std::move(samplers)}}};
  if (children.empty())
    return 0;
  const auto parts = children.size();
  return WriteGlb(key.Name(), glb, holder->Name(), std::move(children)) ? parts : 0;
}

// --- Hull table ---

// The hulls [exports] fetch_models is asked for and each hull's art id, shared between the game thread and the
// threads that queue hulls and read the hull table.
std::mutex                            model_wanted_mutex;
std::vector<uint32_t>                 model_wanted_hulls;
std::unordered_map<uint32_t, int64_t> model_hull_arts;
bool                                  model_hull_arts_read = false;

// Writes models/hulls.json, each hull's art id, from the static data the game caches on disk: a whole server
// response, tens of megabytes, in a file named by a hash. The newest large file holding hull specs is the one. Runs
// on its own thread, once a session.
void SaveHullTable(std::filesystem::path cache)
{
  constexpr uintmax_t kSmallest = 1 << 20;
  std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> files;
  std::error_code                                                                error;
  for (std::filesystem::directory_iterator entry(cache, error), end; !error && entry != end; entry.increment(error)) {
    std::error_code failed;
    const auto      written = entry->last_write_time(failed);
    if (!failed && entry->file_size(failed) >= kSmallest && !failed)
      files.emplace_back(written, entry->path());
  }
  std::ranges::sort(files, std::greater{}, [](const auto& file) { return file.first; });
  for (const auto& [written, path] : files) {
    std::ifstream     file(path, std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    const auto        hulls = data_sync::HullArtTable(bytes);
    if (hulls.is_null())
      continue;
    const auto target = File::Export("models") / "hulls.json";
    std::filesystem::create_directories(target.parent_path(), error);
    if (const auto failed = File::Save(target, hulls.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace)))
      spdlog::warn("[ModelExport] cannot save {}: {}", File::ToUtf8(target), failed.message());
    else
      spdlog::info("[ModelExport] saved the models of {} hulls", hulls.size());
    std::scoped_lock lock(model_wanted_mutex);
    for (const auto& [hull, entry] : hulls.items())
      if (const auto art = entry.value("art_id", nlohmann::json()); art.is_number_integer())
        model_hull_arts[static_cast<uint32_t>(std::stoull(hull))] = art.get<int64_t>();
    model_hull_arts_read = true;
    return;
  }
  spdlog::warn("[ModelExport] found no hull table in the game's cached static data");
  std::scoped_lock lock(model_wanted_mutex);
  model_hull_arts_read = true;
}

// --- Saved models ---

// models/models.json: each saved model's quality level and the best one its ship offers, {"<key>": {"quality",
// "best", "format"}}. A model saved below its best is saved again once the game loads a better level, in this session or a
// later one, so a replay can tell a coarse model from a full one.
// Raised when what a saved model holds changes; models saved by an older format are saved again.
constexpr int32_t kModelFormat = 3;

nlohmann::json model_manifest     = nlohmann::json::object();
bool           model_manifest_read = false;

std::filesystem::path ModelManifestPath()
{ return File::Export("models") / "models.json"; }

// Reads the manifest, dropping models of an older format or whose file is gone so they are saved again.
void ReadModelManifest()
{
  std::ifstream file(ModelManifestPath(), std::ios::binary);
  auto          read = nlohmann::json::parse(file, nullptr, false);
  if (!read.is_object())
    return;
  const auto folder = File::Export("models");
  for (auto& [name, entry] : read.items()) {
    std::error_code error;
    if (entry.is_object() && entry.value("quality", -2) >= -1 && entry.value("format", 1) == kModelFormat
        && std::filesystem::exists(folder / File::FromUtf8(name + ".glb"), error))
      model_manifest[name] = entry;
  }
}

std::optional<int32_t> SavedModelQuality(const std::string& name)
{
  const auto found = model_manifest.find(name);
  if (found == model_manifest.end())
    return std::nullopt;
  return found->value("quality", -1);
}

void RecordSavedModel(const std::string& name, int32_t quality, int32_t best)
{
  model_manifest[name] = {{"quality", quality}, {"best", best}, {"format", kModelFormat}};
  const auto path      = ModelManifestPath();
  if (const auto error = File::Save(path, model_manifest.dump(1))) {
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::warn("[ModelExport] cannot save {}: {}", File::ToUtf8(path), error.message());
  }
}

// --- Stations ---

// The system view draws stations from a fixed set of meshes, one per dock count and so on, with no object in the
// scene to find them by. They load with the view, so the set is looked up now and then until it has been saved:
// each distinct mesh as models/stations/<case>.glb, and models/stations.json saying which case draws which.
bool station_models_saved = false;

std::string StationFileName(std::string name)
{
  for (char& c : name)
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-')
      c = '_';
  return Lowercase(std::move(name));
}

// Unity's rotation then scale as a placement.
unity::Matrix4x4 StationPlacement(unity::Quaternion q, unity::Vector3 scale)
{
  if (const float length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w); length > 0)
    q = {q.x / length, q.y / length, q.z / length, q.w / length};
  else
    q = {0, 0, 0, 1};
  unity::Matrix4x4 out = kIdentity;
  const float      columns[3][3] = {
      {1 - 2 * (q.y * q.y + q.z * q.z), 2 * (q.x * q.y + q.z * q.w), 2 * (q.x * q.z - q.y * q.w)},
      {2 * (q.x * q.y - q.z * q.w), 1 - 2 * (q.x * q.x + q.z * q.z), 2 * (q.y * q.z + q.x * q.w)},
      {2 * (q.x * q.z + q.y * q.w), 2 * (q.y * q.z - q.x * q.w), 1 - 2 * (q.x * q.x + q.y * q.y)},
  };
  const float scales[3] = {scale.x, scale.y, scale.z};
  for (int32_t column = 0; column < 3; ++column)
    for (int32_t row = 0; row < 3; ++row)
      out.m[column * 4 + row] = columns[column][row] * scales[column];
  return out;
}

// Saves the station meshes loaded so far and lists them. Sets station_models_saved once every case's mesh has been
// dealt with; until then the list holds the cases whose mesh has loaded.
void SaveStationModels()
{
  auto* found = unity::FindObjectsOfTypeAll<SystemStarbaseRenderSettings>();
  if (!found || !found->size())
    return;
  static std::map<std::string, std::string> files; // mesh and materials -> file name, "" when it has nothing to draw
  static size_t                             listed = 0;
  nlohmann::json                            cases  = nlohmann::json::array();
  bool                                      waiting = false;
  size_t                                    saved   = 0;
  for (auto* settings : il2cpp::Items(found)) {
    if (!unity::Alive(settings))
      continue;
    nlohmann::json entry{{"name", settings->Name()}};
    if (settings->UseZoom())
      entry["zoom"] = settings->ZoomLevel();
    if (settings->UseDryDock())
      entry["docks"] = settings->DryDockCount();
    if (settings->UseOwner())
      entry["owner"] = settings->MyStation() ? "mine" : settings->Alliance() ? "alliance" : "other";
    if (settings->UseShield())
      entry["shield"] = settings->Shield();
    if (settings->UseCeaseFireShield())
      entry["cease_fire_shield"] = true;

    auto* mesh = settings->Mesh();
    if (!settings->Loaded() || !unity::Alive(mesh)) {
      waiting = true;
      continue;
    }
    auto*       drawn = settings->Materials();
    // Cases that draw the same mesh with the same materials share a file, named after the first of them. Meshes
    // are told apart by object: those of the dock counts all carry one name.
    const std::string name = StationFileName(settings->Name());
    std::string       id   = std::to_string(reinterpret_cast<uintptr_t>(mesh));
    for (auto* material : il2cpp::Items(drawn))
      id += "|" + std::to_string(reinterpret_cast<uintptr_t>(material));
    auto known = files.find(id);
    if (known == files.end()) {
      ModelGlb     glb;
      GlbMaterials materials(glb);
      const auto   used = materials.Used(mesh, drawn);
      const auto   part = ReadPart(mesh, StationPlacement(settings->Rotation(), settings->LocalScale()));
      const auto   index = AddGlbMesh(glb, part, used);
      std::string  file;
      if (index >= 0) {
        glb.json()["nodes"].push_back({{"name", part.name}, {"mesh", index}});
        if (WriteGlb("stations/" + name, glb, name, {0}))
          file = name, ++saved;
      }
      known = files.emplace(id, file).first;
    }
    if (!known->second.empty())
      entry["model"] = known->second;
    cases.push_back(std::move(entry));
  }
  station_models_saved = !waiting;
  if (static bool noted = false; cases.empty() && !std::exchange(noted, true))
    spdlog::info("[ModelExport] {} station cases, none loaded yet: open a system to save them", found->size());
  if (cases.size() == listed && !saved)
    return;
  listed = cases.size();
  File::Save(File::Export("models") / "stations.json", cases.dump(1));
  spdlog::info("[ModelExport] saved {} station models; {} of {} cases listed", saved, cases.size(), found->size());
}

// --- Spawned ships ---

// What a streamer shows, read from its bundle names once it has them.
struct TrackedStreamer {
  MeshQualityReferences* references = nullptr;
  std::optional<ModelKey> key;
  // The quality level of each of the streamer's levels, by index, and the best of them.
  std::vector<int32_t> qualities;
  int32_t              best = -1;
  // Saved at its best, or not a ship model.
  bool done = false;
};

// By streamer. Streamers are pooled, so one is read again when its model changes, and all go with a reset.
std::map<AssetLODStreaming*, TrackedStreamer> model_streamers;
std::set<std::string>                         model_partial_noted;
bool                                          hull_table_started = false;

std::vector<std::string> ResourceNames(AssetBundleResource* resource)
{
  if (!resource)
    return {};
  return {resource->LoadedBundleName(), resource->ResourcePath()};
}

// The model a streamer shows and its quality levels. A ship wearing a skin shows the skin's model, or its own model
// with the skin's materials: either way it is saved as the skin, so the ship's own model keeps its own look.
TrackedStreamer DescribeStreamer(MeshQualityReferences* references)
{
  TrackedStreamer tracked{.references = references};
  for (auto* resource : il2cpp::Items(references->MeshQualities())) {
    int32_t quality = -1;
    for (const auto& text : ResourceNames(resource))
      for (const auto& bundle : FindShipBundles(text))
        if (bundle.model) {
          if (!tracked.key)
            tracked.key = bundle.key;
          quality = std::max(quality, bundle.quality);
        }
    tracked.qualities.push_back(quality);
    tracked.best = std::max(tracked.best, quality);
  }
  if (!tracked.key || tracked.key->skin || !tracked.key->building.empty())
    return tracked;
  for (auto* link : il2cpp::Items(references->MeshMaterials())) {
    if (!link)
      continue;
    std::vector<AssetBundleResource*> resources{link->MaterialQualities()};
    for (auto* resource : il2cpp::Items(link->MaterialReferences()))
      resources.push_back(resource);
    for (auto* resource : resources)
      for (const auto& text : ResourceNames(resource))
        for (const auto& bundle : FindShipBundles(text))
          if (bundle.key.skin) {
            tracked.key = bundle.key;
            return tracked;
          }
  }
  return tracked;
}

// The most detailed level the streamer has loaded, and its quality: from the holder's name, or the level's bundle.
std::pair<unity::GameObject*, int32_t> BestLoadedLevel(AssetLODStreaming* streamer, const TrackedStreamer& tracked)
{
  unity::GameObject* best    = nullptr;
  int32_t            quality = -2;
  size_t             index   = 0;
  for (auto* holder : il2cpp::Items(streamer->LoadedMeshHolders())) {
    const auto level = index++;
    if (!holder)
      continue;
    auto named = NamedQuality(holder->Name());
    if (named < 0 && level < tracked.qualities.size())
      named = tracked.qualities[level];
    if (named > quality)
      best = holder, quality = named;
  }
  return {best, quality};
}

// --- Fetched models ---

// [exports] fetch_models: the mod asks the game to load the models it has not saved, one at a time, as the game
// would for a ship coming on screen, and keeps each far out of view until the pass below has saved it. Asked for
// are the hulls of each battle journal the mod saves, and the art ids listed in models/wanted.json, a JSON array.
// models/fetch.json says how far it got, for a program waiting on it.

using FetchClock = std::chrono::steady_clock;
constexpr auto    kFetchAnswerWait = std::chrono::seconds(30);
constexpr auto    kFetchSaveWait   = std::chrono::seconds(60);
constexpr int32_t kFetchAttempts   = 3;

std::deque<int64_t>   model_fetch_queue;
std::set<int64_t>     model_fetch_known; // queued, saved or failed this session
std::vector<int64_t>  model_fetch_saved_arts, model_fetch_failed_arts;
int64_t               model_fetch_art      = 0; // the one being fetched, or 0
int32_t               model_fetch_attempts = 0;
bool                  model_fetch_arrived = false, model_fetch_spawned = false, model_fetch_saved = false;
bool                  model_fetch_complete = false; // saved at its best level
FetchClock::time_point model_fetch_since;
il2cpp::GcHandle      model_fetch_callback, model_fetch_resource, model_fetch_parent, model_fetch_instance;
std::filesystem::file_time_type model_wanted_written{};
bool                            model_fetch_status_due = true;

// The game's completion callback, with a static method's native signature.
void ModelFetched(AssetBundleResource* resource, const MethodInfo* /*method*/)
{
  model_fetch_resource = il2cpp::GcHandle::Strong(resource);
  model_fetch_arrived  = true;
}

void QueueModelFetch(int64_t art)
{
  if (art < 0 || !model_fetch_known.insert(art).second)
    return;
  // Saved at its best already, in this session or an earlier one.
  if (const auto found = model_manifest.find(std::to_string(art));
      found != model_manifest.end() && found->value("quality", -1) >= found->value("best", 0))
    return;
  model_fetch_queue.push_back(art);
  model_fetch_status_due = true;
}

void DropFetchedModel()
{
  unity::Destroy(model_fetch_parent.Get());
  model_fetch_parent.Reset(), model_fetch_instance.Reset(), model_fetch_resource.Reset(), model_fetch_callback.Reset();
  model_fetch_art        = 0;
  model_fetch_status_due = true;
}

void RequestFetchedModel()
{
  unity::Destroy(model_fetch_parent.Get());
  model_fetch_arrived = model_fetch_spawned = model_fetch_saved = model_fetch_complete = false;
  model_fetch_since                                                                    = FetchClock::now();
  ++model_fetch_attempts;
  // Any static method of one reference parameter lends the delegate its shape; calls go to ModelFetched.
  auto* callback = il2cpp::NewDelegate(ShipAssetSpawner::CallbackClass(),
                                       AssetBundleResource::Class::Method("InitializeManager", 1),
                                       reinterpret_cast<Il2CppMethodPointer>(&ModelFetched));
  auto* parent   = unity::GameObject::Create("ModelFetch");
  auto* place    = parent ? parent->transform() : nullptr;
  if (!callback || !place)
    return;
  // The load is dropped with its holder, which a change of scene would otherwise take.
  unity::DontDestroyOnLoad(parent);
  place->Set<"position">(unity::Vector3{0, -100000, 0});
  model_fetch_callback = il2cpp::GcHandle::Strong(callback);
  model_fetch_parent   = il2cpp::GcHandle::Strong(parent);
  ShipAssetSpawner::RequestShipMeshSpawn(model_fetch_art, callback, parent);
}

void SaveFetchStatus()
{
  if (!std::exchange(model_fetch_status_due, false))
    return;
  const nlohmann::json status{{"pending", model_fetch_queue.size() + (model_fetch_art ? 1 : 0)},
                              {"fetching", model_fetch_art},
                              {"saved", model_fetch_saved_arts},
                              {"failed", model_fetch_failed_arts}};
  File::Save(File::Export("models") / "fetch.json", status.dump(1));
}

// The streamers of the model being fetched, so the pass saves it under the art id asked for.
std::set<AssetLODStreaming*> FetchedStreamers()
{
  std::set<AssetLODStreaming*> found;
  if (auto* instance = model_fetch_instance.Get<unity::GameObject>(); unity::Alive(instance))
    for (auto* streamer : il2cpp::Items(instance->GetComponentsInChildren<AssetLODStreaming>(false)))
      if (streamer)
        found.insert(streamer);
  return found;
}

void ModelFetchPass()
{
  // What is wanted: the hulls of new battles, once the hull table is read, and the list in wanted.json.
  bool table_read = false;
  {
    std::scoped_lock lock(model_wanted_mutex);
    table_read = model_hull_arts_read;
    if (table_read) {
      for (const auto hull : model_wanted_hulls)
        if (const auto art = model_hull_arts.find(hull); art != model_hull_arts.end())
          QueueModelFetch(art->second);
      model_wanted_hulls.clear();
    }
  }
  {
    const auto      path = File::Export("models") / "wanted.json";
    std::error_code error;
    if (const auto written = std::filesystem::last_write_time(path, error); !error && written != model_wanted_written) {
      model_wanted_written = written;
      std::ifstream file(path, std::ios::binary);
      const auto    wanted = nlohmann::json::parse(file, nullptr, false);
      if (wanted.is_array())
        for (const auto& art : wanted)
          if (art.is_number_integer())
            QueueModelFetch(art.get<int64_t>());
      model_fetch_status_due = true;
    }
  }

  const auto waited = FetchClock::now() - model_fetch_since;
  if (!model_fetch_art) {
    if (model_fetch_queue.empty()) {
      // Nothing to report until the first lists are in, so a waiting program does not take an old file for this run.
      if (table_read)
        SaveFetchStatus();
      return;
    }
    model_fetch_art = model_fetch_queue.front();
    model_fetch_queue.pop_front();
    model_fetch_attempts = 0;
    RequestFetchedModel();
  } else if (!model_fetch_arrived) {
    // No answer: the game was not ready, or dropped the load.
    if (waited < kFetchAnswerWait)
      return;
    if (model_fetch_attempts < kFetchAttempts) {
      RequestFetchedModel();
      return;
    }
    spdlog::warn("[ModelExport] the game did not load model {}", model_fetch_art);
    model_fetch_failed_arts.push_back(model_fetch_art);
    DropFetchedModel();
  } else if (!std::exchange(model_fetch_spawned, true)) {
    auto* resource = model_fetch_resource.Get<AssetBundleResource>();
    auto* prefab   = resource && !resource->HasFailed() ? resource->LoadedResource() : nullptr;
    auto* parent   = model_fetch_parent.Get<unity::GameObject>();
    if (!unity::Alive(prefab) || !unity::Alive(parent)) {
      spdlog::warn("[ModelExport] the game has no model {}", model_fetch_art);
      model_fetch_failed_arts.push_back(model_fetch_art);
      DropFetchedModel();
    } else {
      model_fetch_instance = il2cpp::GcHandle::Strong(
          unity::Instantiate(static_cast<unity::GameObject*>(prefab), parent->transform()));
      model_fetch_since = FetchClock::now();
    }
  } else if (model_fetch_complete || waited >= kFetchSaveWait) {
    // Saved at its best, or as far as it got in the time; a model that never showed is given up on.
    if (model_fetch_saved) {
      model_fetch_saved_arts.push_back(model_fetch_art);
    } else {
      spdlog::warn("[ModelExport] model {} loaded but never became ready to save", model_fetch_art);
      model_fetch_failed_arts.push_back(model_fetch_art);
    }
    DropFetchedModel();
  }
  SaveFetchStatus();
}

void ModelExportFrame()
{
  static Throttle check{std::chrono::seconds(2)};
  if (!Config::Get().exports.save_models || !check.Due())
    return;
  if (!std::exchange(model_manifest_read, true))
    ReadModelManifest();
  if (!std::exchange(hull_table_started, true))
    std::thread(SaveHullTable,
                File::FromUtf8(il2cpp::ToUtf8(unity::Application::persistentDataPath())) / "ServerRequestCache")
        .detach();

  // Looking the stations up scans every loaded object, so it is done rarely.
  static Throttle stations{std::chrono::seconds(15)};
  if (!station_models_saved && stations.Due())
    SaveStationModels();

  if (Config::Get().exports.fetch_models)
    ModelFetchPass();
  const auto fetched = FetchedStreamers();

  // One model a pass: each stalls the frame while the GPU copies it back.
  for (auto* streamer : unity::Instances<AssetLODStreaming>()) {
    auto* references = streamer->meshQ();
    if (!references)
      continue;
    auto& tracked = model_streamers[streamer];
    if (tracked.references != references) {
      tracked = DescribeStreamer(references);
      // A fetched model is saved as the ship art id asked for, whichever model its ship turns out to use: some
      // ships keep theirs in a skin bundle.
      if (tracked.key && fetched.contains(streamer))
        tracked.key = ModelKey{.art = model_fetch_art};
    }
    if (!tracked.key)
      tracked.done = true;
    if (tracked.done || !streamer->isActiveAndEnabled() || !streamer->TargetQualityReached()
        || !streamer->AllMeshVisible())
      continue;

    const auto name  = tracked.key->Name();
    const auto saved = SavedModelQuality(name);
    if (saved && *saved >= tracked.best) {
      tracked.done = true;
      continue;
    }
    const auto [holder, quality] = BestLoadedLevel(streamer, tracked);
    if (!holder || (saved && *saved >= quality))
      continue;

    const auto started = std::chrono::steady_clock::now();
    const auto parts   = SaveModel(*tracked.key, holder);
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
    const auto label = tracked.key->Label();
    if (!parts) {
      tracked.done = true;
      spdlog::warn("[ModelExport] could not read {}: {}", label, DescribeUnread(holder));
      return;
    }
    RecordSavedModel(name, quality, tracked.best);
    tracked.done = quality >= tracked.best;
    if (fetched.contains(streamer))
      model_fetch_saved = true, model_fetch_complete = tracked.done;
    spdlog::info("[ModelExport] saved {} at quality {} of {} ({} parts) in {} ms", label, quality, tracked.best, parts,
                 took.count());
    if (!tracked.done && model_partial_noted.insert(name).second)
      spdlog::info("[ModelExport] {} has more detail: view it up close to save it", label);
    return;
  }
}

void ModelExportReset()
{
  model_streamers.clear();
  // The model being fetched is asked for again in the new session.
  if (model_fetch_art)
    model_fetch_queue.push_front(model_fetch_art);
  model_fetch_art = 0;
  model_fetch_callback.Reset(), model_fetch_resource.Reset(), model_fetch_parent.Reset(), model_fetch_instance.Reset();
}

bool InstallModelExport()
{
  unity::Track<AssetLODStreaming>();
  return true;
}
} // namespace

void QueueModelHulls(const std::vector<int64_t>& hulls)
{
  std::scoped_lock lock(model_wanted_mutex);
  // Hull ids are unsigned 32-bit numbers that some messages carry sign-extended.
  for (const auto hull : hulls)
    model_wanted_hulls.push_back(static_cast<uint32_t>(hull));
}

const Feature kModelExport{"ModelExport", &Config::Patches::modelexporthooks, InstallModelExport, ModelExportFrame,
                           ModelExportReset};

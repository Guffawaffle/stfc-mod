#pragma once

// UnityEngine meshes and textures read back from the GPU: vertex and index buffers of meshes that keep no CPU copy,
// and any texture as PNG bytes. Nothing here knows about any particular game.
//
// Games strip the managed wrappers they never call, such as GraphicsBuffer and Mesh.GetVertexBuffer, but Unity 6
// still registers their internal calls. Those take the native object, which UnityEngine.Object keeps in m_CachedPtr.

#include <il2cpp/il2cpp.h>
#include <unity/core.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace unity
{
// Column-major, as Unity stores it: m[column * 4 + row].
struct Matrix4x4 {
  float m[16];

  Vector3 MultiplyPoint(Vector3 p) const
  {
    return {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
            m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
  }
  Vector3 MultiplyVector(Vector3 v) const
  {
    return {m[0] * v.x + m[4] * v.y + m[8] * v.z, m[1] * v.x + m[5] * v.y + m[9] * v.z,
            m[2] * v.x + m[6] * v.y + m[10] * v.z};
  }
  Matrix4x4 operator*(const Matrix4x4& other) const
  {
    Matrix4x4 out{};
    for (int32_t column = 0; column < 4; ++column)
      for (int32_t row = 0; row < 4; ++row)
        for (int32_t k = 0; k < 4; ++k)
          out.m[column * 4 + row] += m[k * 4 + row] * other.m[column * 4 + k];
    return out;
  }
};

// The native object behind a UnityEngine.Object, or null once it was destroyed.
inline void* NativeObject(il2cpp::Object* object)
{ return object ? object->Field<"m_CachedPtr", void*>() : nullptr; }

// The whole contents of a native GraphicsBuffer, read back from the GPU, then the buffer released: Mesh hands out a
// new reference with each call, which the caller must release.
inline std::vector<uint8_t> ReadGraphicsBuffer(void* buffer)
{
  static const il2cpp::ICall<int32_t(void*)> count{"UnityEngine.GraphicsBuffer::get_count_Injected"};
  static const il2cpp::ICall<int32_t(void*)> stride{"UnityEngine.GraphicsBuffer::get_stride_Injected"};
  static const il2cpp::ICall<void(void*, Il2CppObject*, int32_t, int32_t, int32_t, int32_t)> get_data{
      "UnityEngine.GraphicsBuffer::InternalGetData_Injected"};
  static const il2cpp::ICall<void(void*)> destroy{"UnityEngine.GraphicsBuffer::DestroyBuffer_Injected"};
  std::vector<uint8_t> bytes;
  if (!buffer)
    return bytes;
  const int64_t size = int64_t{count(buffer)} * stride(buffer);
  if (size > 0 && get_data) {
    if (auto* array = il2cpp::Array<uint8_t>::New(il2cpp::PrimitiveClass<uint8_t>(), static_cast<size_t>(size))) {
      // GetData(byte[]): every byte, one byte per element.
      get_data(buffer, array, 0, 0, static_cast<int32_t>(size), 1);
      bytes.assign(array->data(), array->data() + array->size());
    }
  }
  destroy(buffer);
  return bytes;
}

struct Mesh : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Mesh">;

  // UnityEngine.Rendering.VertexAttribute.
  enum class Attribute : int32_t {
    Position  = 0,
    Normal    = 1,
    Tangent   = 2,
    Color     = 3,
    TexCoord0 = 4,
  };
  // UnityEngine.Rendering.VertexAttributeFormat.
  enum class Format : int32_t {
    Float32 = 0,
    Float16 = 1,
    UNorm8  = 2,
    SNorm8  = 3,
    UNorm16 = 4,
    SNorm16 = 5,
    UInt8   = 6,
    SInt8   = 7,
    UInt16  = 8,
    SInt16  = 9,
    UInt32  = 10,
    SInt32  = 11,
  };
  // Where one attribute sits in the vertex buffers.
  struct Layout {
    Format  format;
    int32_t dimension;
    int32_t stream;
    int32_t offset;
  };
  // UnityEngine.Rendering.SubMeshDescriptor. Topology 0 is triangles.
  struct SubMesh {
    Bounds  bounds;
    int32_t topology;
    int32_t indexStart;
    int32_t indexCount;
    int32_t baseVertex;
    int32_t firstVertex;
    int32_t vertexCount;
  };

  std::string Name()
  { return il2cpp::ToUtf8(Get<"name", Il2CppString*>()); }
  int32_t vertexCount()
  { return Get<"vertexCount", int32_t>(); }
  int32_t subMeshCount()
  { return Get<"subMeshCount", int32_t>(); }
  bool HasVertexAttribute(Attribute attribute)
  { return Call<"HasVertexAttribute", bool>(attribute); }

  Layout AttributeLayout(Attribute attribute)
  {
    static const il2cpp::ICall<Format(void*, Attribute)> format{
        "UnityEngine.Mesh::GetVertexAttributeFormat_Injected"};
    static const il2cpp::ICall<int32_t(void*, Attribute)> dimension{
        "UnityEngine.Mesh::GetVertexAttributeDimension_Injected"};
    static const il2cpp::ICall<int32_t(void*, Attribute)> stream{"UnityEngine.Mesh::GetVertexAttributeStream_Injected"};
    static const il2cpp::ICall<int32_t(void*, Attribute)> offset{"UnityEngine.Mesh::GetVertexAttributeOffset_Injected"};
    auto* self = NativeObject(this);
    return {format(self, attribute), dimension(self, attribute), stream(self, attribute), offset(self, attribute)};
  }
  int32_t VertexBufferStride(int32_t stream)
  {
    static const il2cpp::ICall<int32_t(void*, int32_t)> call{"UnityEngine.Mesh::GetVertexBufferStride_Injected"};
    return call(NativeObject(this), stream);
  }
  // 0 for 16-bit indices, 1 for 32-bit.
  int32_t indexFormat()
  {
    static const il2cpp::ICall<int32_t(void*)> call{"UnityEngine.Mesh::get_indexFormat_Injected"};
    return call(NativeObject(this));
  }
  SubMesh GetSubMesh(int32_t index)
  {
    static const il2cpp::ICall<void(void*, int32_t, SubMesh*)> call{"UnityEngine.Mesh::GetSubMesh_Injected"};
    SubMesh descriptor{};
    call(NativeObject(this), index, &descriptor);
    return descriptor;
  }

  // One vertex stream as the GPU holds it, VertexBufferStride bytes a vertex. Works whether or not the mesh is
  // readable; stalls until the GPU has copied it.
  std::vector<uint8_t> VertexBufferData(int32_t stream)
  {
    static const il2cpp::ICall<void*(void*, int32_t)> call{"UnityEngine.Mesh::GetVertexBufferImpl_Injected"};
    return ReadGraphicsBuffer(call(NativeObject(this), stream));
  }
  // Every submesh's indices, in indexFormat.
  std::vector<uint8_t> IndexBufferData()
  {
    static const il2cpp::ICall<void*(void*)> call{"UnityEngine.Mesh::GetIndexBufferImpl_Injected"};
    return ReadGraphicsBuffer(call(NativeObject(this)));
  }
};

struct MeshFilter : Component {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "MeshFilter">;

  Mesh* sharedMesh()
  { return Get<"sharedMesh", Mesh*>(); }
};

// Draws a mesh bent by bones. `sharedMesh` is the mesh as it rests.
struct SkinnedMeshRenderer : Renderer {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "SkinnedMeshRenderer">;

  Mesh* sharedMesh()
  { return Get<"sharedMesh", Mesh*>(); }
};

struct Texture : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Texture">;

  std::string Name()
  { return il2cpp::ToUtf8(Get<"name", Il2CppString*>()); }
  int32_t width()
  { return Get<"width", int32_t>(); }
  int32_t height()
  { return Get<"height", int32_t>(); }
};

// The transform from `transform`'s local space to world space.
inline Matrix4x4 LocalToWorld(Transform* transform)
{ return transform->Get<"localToWorldMatrix", Matrix4x4>(); }
inline Matrix4x4 WorldToLocal(Transform* transform)
{ return transform->Get<"worldToLocalMatrix", Matrix4x4>(); }

// The texture a material binds to shader property `property`, or null when it has none there.
inline Texture* MaterialTexture(Material* material, std::string_view property)
{ return material->Call<"GetTexture", Texture*(Il2CppString*)>(il2cpp::NewString(property)); }

// `texture` as PNG bytes, drawn into a render target and read back, so compressed and unreadable textures work.
// Empty when it cannot be read. Stalls until the GPU has drawn it.
inline std::vector<uint8_t> EncodeTexturePng(Texture* texture)
{
  struct RenderTexture : il2cpp::Object {
    using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "RenderTexture">;
  };
  using Graphics        = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Graphics">;
  using ImageConversion = il2cpp::Class<"UnityEngine.ImageConversionModule", "UnityEngine", "ImageConversion">;

  std::vector<uint8_t> png;
  const int32_t        width  = texture ? texture->width() : 0;
  const int32_t        height = texture ? texture->height() : 0;
  if (width <= 0 || height <= 0)
    return png;
  auto* target = RenderTexture::Class::Call<"GetTemporary", RenderTexture*(int32_t, int32_t, int32_t)>(width, height, 0);
  if (!target)
    return png;
  Graphics::Call<"Blit", void(Texture*, RenderTexture*)>(texture, target);
  auto* previous = RenderTexture::Class::Get<"active", RenderTexture*>();
  RenderTexture::Class::Set<"active">(target);
  // Texture2D(width, height, TextureFormat.RGBA32, mipChain: false).
  auto* copy = il2cpp::New<Texture2D>(width, height, int32_t{4}, false);
  if (copy) {
    copy->Call<"ReadPixels", void(Rect, int32_t, int32_t)>(
        Rect{0, 0, static_cast<float>(width), static_cast<float>(height)}, 0, 0);
    copy->Call<"Apply", void()>();
  }
  RenderTexture::Class::Set<"active">(previous);
  RenderTexture::Class::Call<"ReleaseTemporary", void(RenderTexture*)>(target);
  if (!copy)
    return png;
  if (auto* bytes = ImageConversion::Call<"EncodeToPNG", il2cpp::Array<uint8_t>*(Texture2D*)>(copy))
    png.assign(bytes->data(), bytes->data() + bytes->size());
  Destroy(copy);
  return png;
}
// --- Legacy animation ---

// One clip an Animation plays, with its playback position.
struct AnimationState : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.AnimationModule", "UnityEngine", "AnimationState">;

  // Seconds.
  float length()
  { return Get<"length", float>(); }
  // The position in the clip, 0 to 1; past 1 it has looped.
  float normalizedTime()
  {
    static const il2cpp::ICall<float(void*)> call{"UnityEngine.AnimationState::get_normalizedTime_Injected"};
    return call(Field<"m_Ptr", void*>());
  }
  void SetNormalizedTime(float value)
  { Set<"normalizedTime">(value); }
};

// The legacy Animation component, which moves the transforms below it along its clips.
struct Animation : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.AnimationModule", "UnityEngine", "Animation">;

  int32_t GetStateCount()
  { return Call<"GetStateCount", int32_t>(); }
  AnimationState* GetStateAtIndex(int32_t index)
  { return Call<"GetStateAtIndex", AnimationState*>(index); }
  // Moves the transforms to where the enabled states put them now, instead of at the next frame. False when this
  // Unity has no such call.
  bool Sample()
  {
    static const il2cpp::ICall<void(void*)> call{"UnityEngine.Animation::Sample_Injected"};
    call(NativeObject(this));
    return static_cast<bool>(call);
  }
};
} // namespace unity

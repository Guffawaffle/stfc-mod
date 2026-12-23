#pragma once

// UnityEngine's core types for IL2CPP bindings: math structs, objects and their lifetime, scene hierarchy, camera,
// screen and time, textures and sprites. Nothing here knows about any particular game.

#include <il2cpp/il2cpp.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <format>
#include <ranges>
#include <source_location>
#include <span>
#include <string>
#include <string_view>

namespace unity
{
struct Vector2 {
  float x, y;
};

struct Vector3 {
  float x, y, z;
};

inline Il2CppClass* Vector3Class()
{ return il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Vector3">::Raw(); }

// The retained coordinate getters and WorldToDepth are nonvirtual instance methods. The runtime invoker owns
// aggregate ABI marshaling; a missing/null/wrong box is unavailable, never an observed zero vector.
inline il2cpp::CallResult<Vector3> TryReadVector3(const MethodInfo* method, Il2CppObject* object, void** args = nullptr)
{
  auto* expected = Vector3Class();
  if (!method || !object || !method->methodPointer || !method->invoker_method
      || (method->flags & (METHOD_ATTRIBUTE_STATIC | METHOD_ATTRIBUTE_VIRTUAL))
      || !il2cpp::detail::ValueClassMatches(method->return_type, expected, sizeof(Vector3)))
    return {};
  const auto observed = il2cpp::detail::TryInvokeBoxed(method, object, args);
  if (!observed || !observed.value)
    return {};
  auto box = il2cpp::GcHandle::Strong(observed.value);
  if (!box || !box.Get() || !box.Get()->klass
      || !il2cpp::detail::ValueClassMatches(&box.Get()->klass->byval_arg, expected, sizeof(Vector3)))
    return {};
  return {true, il2cpp::detail::FromBoxed<Vector3>(box.Get())};
}

// Each component times `scale`: the same float multiplies as writing them out.
constexpr Vector2 operator*(Vector2 vector, float scale)
{ return {vector.x * scale, vector.y * scale}; }
constexpr Vector3 operator*(Vector3 vector, float scale)
{ return {vector.x * scale, vector.y * scale, vector.z * scale}; }

struct Quaternion {
  float x, y, z, w;
};

struct Color {
  float r, g, b, a;
};

struct Rect {
  float x, y, width, height;
};

// System.TimeSpan: 100 ns ticks.
struct TimeSpan {
  int64_t ticks;
};

// UnityEngine.Object's static members. il2cpp::ObjectClass() is System.Object, a different class.
struct UnityObject {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Object">;
};

// Unity's bool(Object): false for null, and for objects whose native side was destroyed even while a GC handle
// still holds the managed wrapper.
inline bool Alive(Il2CppObject* object)
{ return object && UnityObject::Class::Call<"op_Implicit", bool>(object); }

// Unlike Alive, a missing/failed native observation is not reported as confirmed destruction.
inline il2cpp::CallResult<bool> TryAlive(Il2CppObject* object)
{
  if (!object)
    return {true, false};
  return UnityObject::Class::TryCall<"op_Implicit", bool(UnityObject*)>(reinterpret_cast<UnityObject*>(object));
}
inline il2cpp::CallResult<int32_t> TryInstanceId(il2cpp::Object* object)
{ return object ? object->TryCall<"GetInstanceID", int32_t>() : il2cpp::CallResult<int32_t>{}; }
inline il2cpp::CallResult<Il2CppString*> TryName(il2cpp::Object* object)
{ return object ? object->TryCall<"get_name", Il2CppString*>() : il2cpp::CallResult<Il2CppString*>{}; }

inline void Destroy(Il2CppObject* object)
{ UnityObject::Class::Call<"Destroy">(object); }

// The first loaded object of T. Scans every loaded object; keep it off per-frame paths.
template <typename T> T* FindObject()
{
  auto* type = T::Class::TypeObject();
  return type ? static_cast<T*>(UnityObject::Class::Call<"FindObjectOfType", Il2CppObject*>(type)) : nullptr;
}

// Loaded scene objects of T. Use this for discrete actions, never as a frame poll.
template <typename T> il2cpp::Array<T*>* FindObjectsOfType(bool include_inactive = false)
{
  auto* type = T::Class::TypeObject();
  if (type && include_inactive)
    return UnityObject::Class::Call<"FindObjectsOfType", il2cpp::Array<T*>*(Il2CppReflectionType*, bool)>(type, true);
  return type ? UnityObject::Class::Call<"FindObjectsOfType", il2cpp::Array<T*>*>(type) : nullptr;
}

// Includes loaded assets and inactive objects. The managed overload returns Object[].
template <typename T> il2cpp::Array<il2cpp::Object*>* FindObjectsOfTypeAll()
{
  using Resources  = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Resources">;
  auto*      type  = T::Class::TypeObject();
  const auto found = type ? Resources::TryCall<"FindObjectsOfTypeAll", il2cpp::ArrayObject*>(type)
                          : il2cpp::CallResult<il2cpp::ArrayObject*>{};
  return found ? il2cpp::TryReferenceArray<il2cpp::Object*>(found.value).value : nullptr;
}

// Behaviour.isActiveAndEnabled for any MonoBehaviour. The getter resolves once on Behaviour itself, so bindings
// resolved on their runtime class, such as Widget`1, can share it. It goes through the managed getter rather than an
// internal call: Unity 6 registers only get_isActiveAndEnabled_Injected, which takes the native object pointer.
// Preserve unavailable observations for callers whose decisions distinguish them from confirmed inactivity.
inline il2cpp::CallResult<bool> TryActiveAndEnabled(il2cpp::Object* behaviour)
{
  using BehaviourClass      = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Behaviour">;
  static const auto* getter = il2cpp::detail::ResolveProperty(BehaviourClass::Raw(), "isActiveAndEnabled",
                                                              il2cpp::detail::SlotOf<bool>(), false, false);
  return il2cpp::detail::TryInvoke<bool>(getter, behaviour);
}
// False when the getter is unavailable, preserving the ordinary binding's bool contract.
inline bool ActiveAndEnabled(il2cpp::Object* behaviour)
{ return TryActiveAndEnabled(behaviour).value; }

struct Transform;

struct GameObject : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "GameObject">;

  std::string Name()
  { return il2cpp::ToUtf8(Get<"name", Il2CppString*>()); }
  bool NameIs(std::string_view ascii)
  { return il2cpp::Equals(Get<"name", Il2CppString*>(), ascii); }
  Transform* transform()
  { return Get<"transform", Transform*>(); }
  void SetActive(bool active)
  { Call<"SetActive">(active); }
  bool activeSelf()
  { return Get<"activeSelf", bool>(); }
  // Whether it and every parent are active.
  bool activeInHierarchy()
  { return Get<"activeInHierarchy", bool>(); }
  il2cpp::CallResult<bool> TryActiveInHierarchy()
  { return TryCall<"get_activeInHierarchy", bool>(); }

  // Passing System.Type selects the (Type) overloads over the string and generic ones. A null Type would throw in
  // managed code, so a missing class yields null instead.
  template <typename T> T* GetComponent(std::source_location caller = std::source_location::current())
  {
    auto* type = T::Class::TypeObject();
    if (!type)
      return nullptr;
    const auto result = TryCall<"GetComponent", T*>(type);
    if (!result) {
      // The IL2CPP report names only the shared managed method. Preserve the native caller/type for the first
      // failure of each requested component, without logging successful "component absent" results each frame.
      static std::atomic_flag reported;
      if (!reported.test_and_set(std::memory_order_relaxed))
        il2cpp::Report(std::format("[Unity] GetComponent<{}> failed at {}:{} ({})", il2cpp::ClassName(T::Class::Raw()),
                                   caller.file_name(), caller.line(), caller.function_name()));
    }
    return result.value;
  }
  // The first active T on this GameObject or below it, depth first. Searches one hierarchy, where FindObject
  // searches every loaded object. This Unity only has the (Type, bool includeInactive) overload.
  template <typename T> T* GetComponentInChildren()
  {
    auto* type = T::Class::TypeObject();
    return type ? Call<"GetComponentInChildren", T*>(type, false) : nullptr;
  }
  template <typename T> T* AddComponent()
  {
    auto* type = T::Class::TypeObject();
    return type ? Call<"AddComponent", T*>(type) : nullptr;
  }
  template <typename T> il2cpp::Array<T*>* GetComponentsInChildren(bool include_inactive)
  {
    auto* type = T::Class::TypeObject();
    return type ? Call<"GetComponentsInChildren", il2cpp::Array<T*>*>(type, include_inactive) : nullptr;
  }
  // This non-generic Unity overload declares Component[], even when the supplied Type is Renderer.
  il2cpp::CallResult<il2cpp::ArrayObject*> TryComponentsInChildren(Il2CppReflectionType* type, bool include_inactive)
  {
    return type ? TryCall<"GetComponentsInChildren", il2cpp::ArrayObject*>(type, include_inactive)
                : il2cpp::CallResult<il2cpp::ArrayObject*>{};
  }

  // A new, active GameObject with only a Transform, at the scene root.
  static GameObject* Create(std::string_view name)
  { return il2cpp::New<GameObject>(il2cpp::NewString(name)); }
  static GameObject* Find(std::string_view path)
  { return Class::Call<"Find", GameObject*>(il2cpp::NewString(path)); }
  static il2cpp::CallResult<GameObject*> TryFind(Il2CppString* path)
  { return path ? Class::TryCall<"Find", GameObject*>(path) : il2cpp::CallResult<GameObject*>{}; }
};

struct Transform : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Transform">;

  int32_t childCount()
  { return Get<"childCount", int32_t>(); }
  Transform* parent()
  { return Get<"parent", Transform*>(); }
  // The topmost transform of this hierarchy; itself when it has no parent.
  Transform* root()
  { return Get<"root", Transform*>(); }
  GameObject* gameObject()
  { return Get<"gameObject", GameObject*>(); }
  Vector3 localScale()
  { return Get<"localScale", Vector3>(); }
  il2cpp::CallResult<Vector3> TryLocalScale()
  {
    static const auto method = Class::Method<Vector3()>("get_localScale");
    return TryReadVector3(method.Info(), this);
  }
  void SetLocalScale(Vector3 value)
  { Set<"localScale">(value); }
  il2cpp::CallResult<void> TrySetLocalScale(Vector3 value)
  {
    static const auto method = Class::Method<void(Vector3)>("set_localScale");
    if (!method || !method.Info()->parameters
        || !il2cpp::detail::ValueClassMatches(method.Info()->parameters[0], Vector3Class(), sizeof(Vector3)))
      return {};
    return TryCall<"set_localScale", void(Vector3)>(value);
  }
  il2cpp::CallResult<Vector3> TryLocalEulerAngles()
  {
    static const auto method = Class::Method<Vector3()>("get_localEulerAngles");
    return TryReadVector3(method.Info(), this);
  }
  il2cpp::CallResult<void> TrySetLocalEulerAngles(Vector3 value)
  {
    static const auto method = Class::Method<void(Vector3)>("set_localEulerAngles");
    if (!method || !method.Info()->parameters
        || !il2cpp::detail::ValueClassMatches(method.Info()->parameters[0], Vector3Class(), sizeof(Vector3)))
      return {};
    return TryCall<"set_localEulerAngles", void(Vector3)>(value);
  }
  void SetLocalEulerAngles(Vector3 value)
  { Set<"localEulerAngles">(value); }

  Transform* GetChild(int32_t index)
  { return Call<"GetChild", Transform*>(index); }
  // The direct children in order, any of which can be null. childCount is read once, so a loop over them must not
  // add or remove children. The count is floored at zero because iota needs bound >= 0.
  auto Children()
  {
    return std::views::iota(0, std::max(childCount(), 0))
           | std::views::transform([this](int32_t i) { return GetChild(i); });
  }
  // A point from this transform's local space to world space, and back.
  Vector3 TransformPoint(Vector3 position)
  { return Call<"TransformPoint", Vector3(Vector3)>(position); }
  Vector3 InverseTransformPoint(Vector3 position)
  { return Call<"InverseTransformPoint", Vector3(Vector3)>(position); }
  void SetParent(Transform* parent, bool worldPositionStays)
  { Call<"SetParent">(parent, worldPositionStays); }
  void SetAsFirstSibling()
  { Call<"SetAsFirstSibling">(); }
  int32_t GetSiblingIndex()
  { return Call<"GetSiblingIndex", int32_t>(); }
  void SetSiblingIndex(int32_t index)
  { Call<"SetSiblingIndex">(index); }
  // A descendant by slash-separated path below this one, e.g. "Hint/Background".
  Transform* Find(std::string_view path)
  { return Call<"Find", Transform*>(il2cpp::NewString(path)); }

  // This transform or the first descendant, depth first, whose GameObject is called `name`.
  Transform* FindNamed(std::string_view name)
  {
    if (auto* object = gameObject(); object && object->NameIs(name))
      return this;
    for (auto* child : Children())
      if (auto* found = child ? child->FindNamed(name) : nullptr)
        return found;
    return nullptr;
  }

  // The first T on this transform's GameObject or its ancestors, active or not. The walk is bounded so a cycle in
  // a half-destroyed hierarchy cannot hang the game; real UI hierarchies are far shallower.
  template <typename T> T* FindInParents(int32_t limit = 32)
  {
    auto* transform = this;
    for (int32_t depth = 0; transform && depth < limit; ++depth) {
      if (auto* object = transform->gameObject())
        if (auto* found = object->GetComponent<T>())
          return found;
      transform = transform->parent();
    }
    return nullptr;
  }
};

struct RectTransform : Transform {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "RectTransform">;

  Vector2 anchorMin()
  { return Get<"anchorMin", Vector2>(); }
  Vector2 anchorMax()
  { return Get<"anchorMax", Vector2>(); }
  Vector2 offsetMin()
  { return Get<"offsetMin", Vector2>(); }
  Vector2 offsetMax()
  { return Get<"offsetMax", Vector2>(); }
  // The rectangle in local space, from the pivot: its width and height are the size on screen before scaling.
  Rect rect()
  { return Get<"rect", Rect>(); }
  void SetAnchorMin(Vector2 value)
  { Set<"anchorMin">(value); }
  void SetAnchorMax(Vector2 value)
  { Set<"anchorMax">(value); }
  void SetPivot(Vector2 value)
  { Set<"pivot">(value); }
  void SetOffsetMin(Vector2 value)
  { Set<"offsetMin">(value); }
  void SetOffsetMax(Vector2 value)
  { Set<"offsetMax">(value); }
  Vector2 anchoredPosition()
  { return Get<"anchoredPosition", Vector2>(); }
  void SetAnchoredPosition(Vector2 value)
  { Set<"anchoredPosition">(value); }
  Vector2 pivot()
  { return Get<"pivot", Vector2>(); }
  Vector2 sizeDelta()
  { return Get<"sizeDelta", Vector2>(); }
  void SetSizeDelta(Vector2 value)
  { Set<"sizeDelta">(value); }

  void Place(Vector2 anchor_min, Vector2 anchor_max, Vector2 pivot, Vector2 size, Vector2 position)
  {
    Set<"anchorMin">(anchor_min);
    Set<"anchorMax">(anchor_max);
    Set<"pivot">(pivot);
    Set<"sizeDelta">(size);
    Set<"anchoredPosition">(position);
  }
};

// UnityEngine.Component, the base of every MonoBehaviour. Use As<Component>() on other bindings.
struct Component : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Component">;

  Transform* transform()
  { return Get<"transform", Transform*>(); }
  GameObject* gameObject()
  { return Get<"gameObject", GameObject*>(); }

  // The GameObject of this component's parent transform, or null at the root.
  GameObject* ParentObject()
  {
    auto* own    = transform();
    auto* parent = own ? own->parent() : nullptr;
    return parent ? parent->gameObject() : nullptr;
  }
};

// A copy of `original` (a component copies its whole GameObject) under `parent`. Uses the non-generic
// Instantiate(Object, Transform, bool): some clients expose the two-argument overload only as Instantiate<T>, which
// would need generic inflation.
template <typename T> T* Instantiate(T* original, Transform* parent, bool world_position_stays = false)
{
  return static_cast<T*>(UnityObject::Class::Call<"Instantiate", il2cpp::Object*(il2cpp::Object*, Transform*, bool)>(
      original, parent, world_position_stays));
}

// The base of every MonoBehaviour. Bindings for MonoBehaviours derive from it and name their own Class; one without
// a Class would bind to Behaviour's.
struct Behaviour : Component {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Behaviour">;

  void SetEnabled(bool value)
  { Set<"enabled">(value); }
  bool isActiveAndEnabled()
  { return ActiveAndEnabled(this); }
};

struct Camera : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Camera">;

  enum class ClearFlags : int32_t {
    Skybox     = 1,
    SolidColor = 2,
    Depth      = 3,
    Nothing    = 4,
  };

  void SetFarClipPlane(float value)
  { Set<"farClipPlane">(value); }
  void SetClearFlags(ClearFlags value)
  { Set<"clearFlags">(value); }
  void SetBackgroundColor(Color value)
  { Set<"backgroundColor">(value); }
  il2cpp::CallResult<Vector3> TryScreenToViewport(Vector3 position)
  {
    static const auto method = Class::Method<Vector3(Vector3)>("ScreenToViewportPoint");
    if (!method || !method.Info()->parameters
        || !il2cpp::detail::ValueClassMatches(method.Info()->parameters[0], Vector3Class(), sizeof(Vector3)))
      return {};
    void* args[]{&position};
    return TryReadVector3(method.Info(), this, args);
  }
  il2cpp::CallResult<int32_t> TryPixelWidth()
  { return TryCall<"get_pixelWidth", int32_t()>(); }
};

struct AnimationCurve : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "AnimationCurve">;

  float Evaluate(float value)
  { return Call<"Evaluate", float>(value); }
};

struct Shader : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Shader">;

  std::string Name()
  { return il2cpp::ToUtf8(Get<"name", Il2CppString*>()); }
};

struct Material : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Material">;

  std::string Name()
  { return il2cpp::ToUtf8(Get<"name", Il2CppString*>()); }
  Shader* shader()
  { return Get<"shader", Shader*>(); }
  bool HasProperty(Il2CppString* name)
  { return Call<"HasProperty", bool>(name); }
  float GetFloat(Il2CppString* name)
  { return Call<"GetFloat", float>(name); }
  void SetFloat(Il2CppString* name, float value)
  { Call<"SetFloat">(name, value); }
  il2cpp::CallResult<Shader*> TryShader()
  { return TryCall<"get_shader", Shader*>(); }
  il2cpp::CallResult<bool> TryHasProperty(Il2CppString* name)
  { return TryCall<"HasProperty", bool>(name); }
  il2cpp::CallResult<float> TryGetFloat(Il2CppString* name)
  { return TryCall<"GetFloat", float>(name); }
  il2cpp::CallResult<void> TrySetFloat(Il2CppString* name, float value)
  { return TryCall<"SetFloat">(name, value); }
};

struct Renderer : Component {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Renderer">;

  il2cpp::Array<Material*>* sharedMaterials()
  { return Get<"sharedMaterials", il2cpp::Array<Material*>*>(); }
  il2cpp::CallResult<il2cpp::ArrayObject*> TrySharedMaterials()
  { return TryCall<"get_sharedMaterials", il2cpp::ArrayObject*>(); }
  il2cpp::CallResult<bool> TryEnabled()
  { return TryCall<"get_enabled", bool>(); }
  il2cpp::CallResult<void> TrySetEnabled(bool value)
  { return TryCall<"set_enabled">(value); }
};

struct Canvas : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UIModule", "UnityEngine", "Canvas">;

  enum class RenderMode : int32_t {
    ScreenSpaceOverlay = 0,
    ScreenSpaceCamera  = 1,
    WorldSpace         = 2,
  };

  RenderMode renderMode()
  { return Get<"renderMode", RenderMode>(); }
  Camera* worldCamera()
  { return Get<"worldCamera", Camera*>(); }
  // The top canvas of a nested hierarchy; itself when it is not nested.
  Canvas* rootCanvas()
  { return Get<"rootCanvas", Canvas*>(); }
  float scaleFactor()
  { return Get<"scaleFactor", float>(); }
};

struct Screen {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Screen">;

  static int32_t width()
  { return Class::Get<"width", int32_t>(); }
  static int32_t height()
  { return Class::Get<"height", int32_t>(); }
};

// Only hooked.
using Cursor = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Cursor">;

// UnityEngine.Time through its internal calls, which skip the managed wrappers.
struct Time {
  // Resolve only. Installing hooks runs before Unity's frame state is ready;
  // finding this internal call does not authorize invoking it during startup.
  static bool FrameCountAvailable()
  { return static_cast<bool>(FrameCountCall()); }
  // -1 when Unity lacks the call.
  static int32_t frameCount()
  {
    const auto& call = FrameCountCall();
    return call ? call() : -1;
  }
  static float deltaTime()
  {
    static const il2cpp::ICall<float()> call{"UnityEngine.Time::get_deltaTime()"};
    return call();
  }

private:
  static const il2cpp::ICall<int32_t()>& FrameCountCall()
  {
    static const il2cpp::ICall<int32_t()> call{"UnityEngine.Time::get_frameCount()"};
    return call;
  }
};

struct Texture2D : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Texture2D">;

  int32_t width()
  { return Get<"width", int32_t>(); }
  int32_t height()
  { return Get<"height", int32_t>(); }

  // Four tightly packed bytes per pixel, starting at the lower left.
  static Texture2D* FromRgba32(int32_t width, int32_t height, std::span<const uint8_t> pixels)
  {
    if (width <= 0 || height <= 0 || pixels.size() != uint64_t(width) * height * 4)
      return nullptr;
    auto* bytes = il2cpp::Array<uint8_t>::New(il2cpp::PrimitiveClass<uint8_t>(), pixels.size());
    if (!bytes)
      return nullptr;
    std::memcpy(bytes->data(), pixels.data(), pixels.size());
    auto* texture = il2cpp::New<Texture2D>(width, height, int32_t{4}, false);
    if (!texture)
      return nullptr;
    // Keep the data readable for Sprite.Create when it builds the mesh.
    if (texture->TryCall<"LoadRawTextureData">(bytes) && texture->TryCall<"Apply">(false, false))
      return texture;
    Destroy(texture);
    return nullptr;
  }

  // A texture decoded from PNG or JPG bytes, or null.
  static Texture2D* Decode(const uint8_t* data, size_t size)
  {
    using ImageConversion = il2cpp::Class<"UnityEngine.ImageConversionModule", "UnityEngine", "ImageConversion">;
    auto* bytes = data && size ? il2cpp::Array<uint8_t>::New(il2cpp::PrimitiveClass<uint8_t>(), size) : nullptr;
    if (!bytes)
      return nullptr;
    std::memcpy(bytes->data(), data, size);
    // Texture2D(width, height, TextureFormat.RGBA32, mipChain); LoadImage resizes it.
    auto* texture = il2cpp::New<Texture2D>(int32_t{2}, int32_t{2}, int32_t{4}, false);
    return texture && ImageConversion::Call<"LoadImage", bool>(texture, bytes, false) ? texture : nullptr;
  }
};

struct Sprite : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Sprite">;

  float pixelsPerUnit()
  { return Get<"pixelsPerUnit", float>(); }

  static Sprite* Create(Texture2D* texture, Rect rect, Vector2 pivot)
  { return Class::Call<"Create", Sprite*>(texture, rect, pivot); }
};
} // namespace unity

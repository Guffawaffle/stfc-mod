#pragma once

// The game's asset bundle loader, and the components that stream a ship's model and materials in by quality.

#include <il2cpp/il2cpp.h>
#include <unity/core.h>
#include <unity/graphics.h>

#include <string>

struct AssetBundleResource : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Engine.AssetBundle.Runtime", "Digit.Client.AssetBundles", "AssetBundleResource">;

  // The bundle the asset came from, such as "ship_012_models_qlt2". Empty until loaded.
  std::string LoadedBundleName()
  { return il2cpp::ToUtf8(Get<"LoadedBundleName", Il2CppString*>()); }
  // The asset's path in the game's project, set before it loads.
  std::string ResourcePath()
  { return il2cpp::ToUtf8(Get<"ResourcePath", Il2CppString*>()); }
  bool HasFailed()
  { return Get<"HasFailed", bool>(); }
  // The asset itself once loaded, such as a prefab.
  il2cpp::Object* LoadedResource()
  { return Get<"LoadedResource", il2cpp::Object*>(); }
};

// Loads a ship's model prefab by art id, downloading its bundles when the client has none.
struct ShipAssetSpawner {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Utils", "ShipAssetSpawner">;

  // Action<AssetBundleResource>, the type of the completion callback.
  static Il2CppClass* CallbackClass()
  { return Class::Method("RequestShipMeshSpawn", 3).ParameterClass(1); }
  // `on_complete` runs on the game thread with the loaded resource. `loader` keeps the load alive.
  static void RequestShipMeshSpawn(int64_t art, Il2CppObject* on_complete, unity::GameObject* loader)
  {
    Class::Call<"RequestShipMeshSpawn", void(int64_t, Il2CppObject*, unity::GameObject*)>(art, on_complete, loader);
  }
};

// MeshQualityReferences.MaterialLink: the materials of one mesh, by quality. Read on its runtime class.
struct MeshMaterialLink : il2cpp::Object {
  AssetBundleResource* MaterialQualities()
  { return Field<"MaterialQualities", AssetBundleResource*>(); }
  il2cpp::List<AssetBundleResource*>* MaterialReferences()
  { return Field<"_materialReferences", il2cpp::List<AssetBundleResource*>*>(); }
};

// On a ship's model prefab: the model at each quality level and each mesh's materials, as bundle resources.
struct MeshQualityReferences : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "", "MeshQualityReferences">;

  il2cpp::List<AssetBundleResource*>* MeshQualities()
  { return Field<"MeshQualities", il2cpp::List<AssetBundleResource*>*>(); }
  il2cpp::List<MeshMaterialLink*>* MeshMaterials()
  { return Field<"MeshMaterials", il2cpp::List<MeshMaterialLink*>*>(); }
};

// Streams a model's meshes and materials in, raising the quality as they load.
struct AssetLODStreaming : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "", "AssetLODStreaming">;

  bool TargetQualityReached()
  { return Get<"TargetQualityReached", bool>(); }
  bool AllMeshVisible()
  { return Get<"AllMeshVisible", bool>(); }
  int32_t TargetLOD()
  { return Get<"TargetLOD", int32_t>(); }
  MeshQualityReferences* meshQ()
  { return Field<"_meshQ", MeshQualityReferences*>(); }
  // How many quality levels the model has.
  int32_t MeshLODCount()
  { return Field<"_meshLODCount", int32_t>(); }
  // The model instantiated at each quality level loaded so far. Only the target level's is shown.
  il2cpp::List<unity::GameObject*>* LoadedMeshHolders()
  { return Field<"_loadedMeshHolders", il2cpp::List<unity::GameObject*>*>(); }
};

// How the system view draws a station: one mesh and its materials for each case the fields describe, such as a
// dock count. The mesh and materials are empty until the view loads them.
struct SystemStarbaseRenderSettings : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Core", "SystemStarbaseRenderSettings">;

  std::string Name()
  { return il2cpp::ToUtf8(Get<"name", Il2CppString*>()); }
  // Each Use* flag says whether the value beside it narrows the case.
  bool UseZoom()
  { return Field<"UseZoom", bool>(); }
  int32_t ZoomLevel() // 1 near, 2 middle, 3 far
  { return Field<"ZoomLevel", int32_t>(); }
  bool UseDryDock()
  { return Field<"UseDryDock", bool>(); }
  int32_t DryDockCount()
  { return Field<"DryDockCount", int32_t>(); }
  bool UseOwner()
  { return Field<"UseOwner", bool>(); }
  bool MyStation()
  { return Field<"MyStation", bool>(); }
  bool Alliance()
  { return Field<"Alliance", bool>(); }
  bool Other()
  { return Field<"Other", bool>(); }
  bool UseShield()
  { return Field<"UseShield", bool>(); }
  bool Shield()
  { return Field<"Shield", bool>(); }
  bool UseCeaseFireShield()
  { return Field<"UseCeaseFireShield", bool>(); }
  bool Loaded()
  { return Field<"Loaded", bool>(); }
  unity::Mesh* Mesh()
  { return Field<"Mesh", unity::Mesh*>(); }
  il2cpp::Array<unity::Material*>* Materials()
  { return Field<"Materials", il2cpp::Array<unity::Material*>*>(); }
  unity::Quaternion Rotation()
  { return Field<"Rotation", unity::Quaternion>(); }
  unity::Vector3 LocalScale()
  { return Field<"LocalScale", unity::Vector3>(); }
};

#pragma once

// The game's camera controller (Digit.Client.CameraController): frame providers, the orbits and blends between them,
// and the constraints that bound them. Used by the system, station interior and Haven cameras alike.

#include <il2cpp/il2cpp.h>
#include <unity/core.h>

// Constraint/FloatData: an optional [min, max] range.
struct FloatConstraint : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.CameraController", "Constraint/FloatData">;

  bool enabled()
  { return Field<"_enabled", bool>(); }
  il2cpp::CallResult<bool> TryEnabled()
  {
    static const bool available = Class::HasField<"_enabled", bool>();
    return available ? il2cpp::CallResult<bool>{true, enabled()} : il2cpp::CallResult<bool>{};
  }
  bool TrySetEnabled(bool value)
  {
    if (!TryEnabled())
      return false;
    SetField<"_enabled">(value);
    const auto observed = TryEnabled();
    return observed && observed.value == value;
  }
  float min()
  { return Field<"_min", float>(); }
  void SetMin(float value)
  { SetField<"_min">(value); }
  float max()
  { return Field<"_max", float>(); }
  void SetMax(float value)
  { SetField<"_max">(value); }
};

struct OrbitConstraint : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.CameraController", "OrbitConstraint">;

  FloatConstraint* elevation()
  { return Field<"_elevation", FloatConstraint*>(); }
  FloatConstraint* rotation()
  { return Field<"_rotation", FloatConstraint*>(); }
  FloatConstraint* roll()
  { return Field<"_roll", FloatConstraint*>(); }
  FloatConstraint* targetRadius()
  { return Field<"_targetRadius", FloatConstraint*>(); }

  FloatConstraint* radius()
  { return Field<"_radius", FloatConstraint*>(); }
};

struct TargetController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.CameraController", "AbstractTargetController">;
};

struct CameraFrame : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.CameraController", "CameraFrame">;

  unity::Vector3 position()
  { return Field<"_position", unity::Vector3>(); }
  void SetPosition(unity::Vector3 value)
  { SetField<"_position">(value); }
  unity::Quaternion rotation()
  { return Field<"_rotation", unity::Quaternion>(); }
  void SetRotation(unity::Quaternion value)
  { SetField<"_rotation">(value); }
  float fov()
  { return Field<"_FOV", float>(); }
  float farPlane()
  { return Field<"_farPlane", float>(); }
  void SetFarPlane(float value)
  { SetField<"_farPlane">(value); }
  bool orthographic()
  { return Field<"_orthographic", bool>(); }
};

struct EditableCameraFrame : CameraFrame {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.CameraController", "EditableCameraFrame">;
};

struct FrameProvider : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.CameraController", "FrameProvider">;
};

// The exact active provider keeps station zoom away from transitions and other rendered views.
struct CameraController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.CameraController", "CameraController">;
};

struct PanDriver : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.CameraController", "PanDriver">;
  enum class Plane : int32_t { XY, XZ, YZ };

  Plane plane()
  { return Field<"_plane", Plane>(); }
};

// The authored view and temporary reset snapshots are Unity ScriptableObjects.
struct OrbitSnapshot : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.CameraController", "OrbitSnapshot">;

  il2cpp::CallResult<float> TryRotationAngle()
  {
    static const bool available = Class::HasField<"_rotationAngle", float>();
    return available ? il2cpp::CallResult<float>{true, Field<"_rotationAngle", float>()} : il2cpp::CallResult<float>{};
  }
  il2cpp::CallResult<float> TryRadius()
  {
    static const bool available = Class::HasField<"_radius", float>();
    return available ? il2cpp::CallResult<float>{true, Field<"_radius", float>()} : il2cpp::CallResult<float>{};
  }
};

// An orbit around a pivot, at a radius its constraint bounds.
struct AbstractOrbitFrameProvider : FrameProvider {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.CameraController", "AbstractOrbitFrameProvider">;

  OrbitConstraint* constraint()
  { return Field<"_constraint", OrbitConstraint*>(); }
  il2cpp::CallResult<OrbitSnapshot*> TryInitialData()
  {
    static const bool available = Class::HasField<"_initialData", OrbitSnapshot*>();
    return available ? il2cpp::CallResult<OrbitSnapshot*>{true, Field<"_initialData", OrbitSnapshot*>()}
                     : il2cpp::CallResult<OrbitSnapshot*>{};
  }
  il2cpp::CallResult<OrbitSnapshot*> TryResetSnapshotTarget()
  {
    static const bool available = Class::HasField<"_resetSnapshotTarget", OrbitSnapshot*>();
    return available ? il2cpp::CallResult<OrbitSnapshot*>{true, Field<"_resetSnapshotTarget", OrbitSnapshot*>()}
                     : il2cpp::CallResult<OrbitSnapshot*>{};
  }
  il2cpp::CallResult<float> TryRotationAngle()
  {
    static const bool available = Class::HasField<"_rotationAngle", float>();
    return available ? il2cpp::CallResult<float>{true, Field<"_rotationAngle", float>()} : il2cpp::CallResult<float>{};
  }
  bool TrySetRotationAngle(float value)
  {
    if (!TryRotationAngle())
      return false;
    SetField<"_rotationAngle">(value);
    const auto observed = TryRotationAngle();
    return observed && observed.value == value;
  }
  float radius()
  { return Field<"_radius", float>(); }
  il2cpp::CallResult<float> TryRadius()
  {
    static const bool available = Class::HasField<"_radius", float>();
    return available ? il2cpp::CallResult<float>{true, radius()} : il2cpp::CallResult<float>{};
  }
  bool TrySetRadius(float value)
  {
    if (!TryRadius())
      return false;
    SetField<"_radius">(value);
    const auto observed = TryRadius();
    return observed && observed.value == value;
  }
  il2cpp::CallResult<float> TryRadiusDelta()
  {
    static const bool available = Class::HasField<"_radiusDelta", float>();
    return available ? il2cpp::CallResult<float>{true, Field<"_radiusDelta", float>()} : il2cpp::CallResult<float>{};
  }
  bool TrySetRadiusDelta(float value)
  {
    if (!TryRadiusDelta())
      return false;
    SetField<"_radiusDelta">(value);
    const auto observed = TryRadiusDelta();
    return observed && observed.value == value;
  }
  TargetController* orbitPivot()
  { return Field<"_orbitPivot", TargetController*>(); }
  TargetController* lookTarget()
  { return Field<"_lookTarget", TargetController*>(); }
  float rotationAngleDelta()
  { return Field<"_rotationAngleDelta", float>(); }
  void SetRotationAngleDelta(float value)
  { SetField<"_rotationAngleDelta">(value); }
  void SetTargetOffsetDelta(unity::Vector3 value)
  { SetField<"_targetOffsetDelta">(value); }
};

// The system view's camera, and the far end of the station interior's blend.
struct OrbitFrameProvider : AbstractOrbitFrameProvider {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.CameraController", "OrbitFrameProvider">;
};

struct PlanetaryOrbitFrameProvider : OrbitFrameProvider {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.CameraController", "PlanetaryOrbitFrameProvider">;
};

// Blends two providers' frames by a ratio the zoom drives, within soft limits.
struct BlendFrameProvider : FrameProvider {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.CameraController", "BlendFrameProvider">;

  FrameProvider* sourceFrameProvider()
  { return Field<"_sourceFrameProvider", FrameProvider*>(); }
  FrameProvider* targetFrameProvider()
  { return Field<"_targetFrameProvider", FrameProvider*>(); }
  unity::AnimationCurve* blendCurve()
  { return Field<"_blendCurve", unity::AnimationCurve*>(); }
  float softLimitMin()
  { return Field<"_softLimitMin", float>(); }
  float softLimitMax()
  { return Field<"_softLimitMax", float>(); }
  float blendRatio()
  { return Field<"_blendRatio", float>(); }
  CameraFrame* sourceFrame()
  { return Field<"_sourceFrame", CameraFrame*>(); }
  CameraFrame* targetFrame()
  { return Field<"_targetFrame", CameraFrame*>(); }
  EditableCameraFrame* blendedCameraFrame()
  { return Field<"_blendedCameraFrame", EditableCameraFrame*>(); }
};

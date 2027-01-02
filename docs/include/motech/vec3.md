<!-- motech:generated, do not edit by hand -->
[Prev](sweep.md) | [Up](../../Home.md) | [Next](viewport_cover.md)

# vec3

The 3D vector type and its float math, shared by physics and the scene renderer. The rotation of a pose MUST have unit length.

- Module: `contracts`
- Header: `include/motech/vec3.h`

## Types

- `MoTechVec3`: Holds three float components x, y and z.
- `MoTechQuat`: Holds a unit quaternion with the vector part x, y, z and the real part w.
- `MoTechPose`: Holds a position and a rotation.

## Functions

- `motech_vec3`: Returns the vector with the given components.
- `motech_vec3_add`: Returns a plus b, component by component.
- `motech_vec3_sub`: Returns a minus b, component by component.
- `motech_vec3_scale`: Returns a with every component multiplied by s.
- `motech_vec3_min`: Returns the least x, y and z. A component that is not a number loses to the other one.
- `motech_vec3_max`: Returns the greatest x, y and z. A component that is not a number loses to the other one.
- `motech_vec3_dot`: Returns the sum of the component products of a and b.
- `motech_vec3_cross`: Returns a cross b, a vector perpendicular to both in a right handed frame.
- `motech_vec3_largest`: Returns the largest magnitude of the three components.
- `motech_vec3_length`: Returns the Euclidean length of a, also for a vector too small for its squares. A vector whose squared length passes the float range reads as infinity.
- `motech_vec3_normalize`: Returns a divided by its length, however small a is. A vector that is zero, not finite or has a squared length past the float range gives {0, 0, 0}.
- `motech_quat`: Returns the quaternion with the given parts.
- `motech_quat_identity`: Returns {0, 0, 0, 1}.
- `motech_quat_mul`: Returns the Hamilton product of a and b.
- `motech_quat_inverse`: Returns the rotation that undoes a.
- `motech_quat_dot`: Returns the sum of the part products of a and b.
- `motech_quat_rotate`: Returns v turned by the unit rotation q.
- `motech_quat_normalize`: Returns a divided by its length, however small a is. A quaternion that is zero, not finite or has a squared length past the float range gives {0, 0, 0, 0}.

---

## Related

- Module: `contracts`
- Uses: none
- Used By:
  - [sweep](sweep.md)
  - [animation](../../src/animation/animation.md)
  - [audio_spatial](../../src/audio/audio_spatial.md)
  - [character_clips](../../src/character/character_clips.md)
  - [character_rig](../../src/character/character_rig.md)
  - [select_exit](../../src/character/select_exit.md)
  - [character_blend](../../src/character_blend/character_blend.md)
  - [tick](../../src/core/tick.md)
  - [tri_tree](../../src/core/tri_tree.md)
  - [decal](../../src/decal/decal.md)
  - [gyro](../../src/gyro/gyro.md)
  - [input](../../src/input/input.md)
  - [interp](../../src/interp/interp.md)
  - [look](../../src/look/look.md)
  - [nav](../../src/nav/nav.md)
  - [mesh_reader](../../src/pack/mesh_reader.md)
  - [debris](../../src/physics/debris.md)
  - [physics](../../src/physics/physics.md)
  - [physics_parts](../../src/physics/physics_parts.md)
  - [light_style](../../src/render/light_style.md)
  - [mat4](../../src/render/mat4.md)
  - [material](../../src/render/material.md)
  - [scene](../../src/render/scene.md)
  - [shadow](../../src/render/shadow.md)

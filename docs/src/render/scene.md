<!-- motech:generated, do not edit by hand -->
[Prev](render.md) | [Up](../../Home.md) | [Next](shadow.md)

# scene

R_Scene: a generic 3D scene submission ABI with dynamic lighting. A game converts its map once into MoTechSceneGeometry and submits it with set_geometry and set_baked_light. Every frame it submits a camera, the lights and the dynamic instances (doors, props, characters). set_lighting switches baked light, dynamic lights, effect lights, shadows and bump mapping one by one. No game specific lighting code is needed: materials are PBR (metallic roughness) and carry flags that a hardware ray tracing backend can use. The software reference evaluates the same description deterministically on the CPU. Conventions: right handed world, +Y up, the camera looks along its forward vector. Counter clockwise triangles face the viewer. Matrices are column major. Angles are radians. Colors are linear RGB, intensity is a multiplier. The transform of an instance MUST be rigid or uniformly scaled.

- Module: `render`
- Header: `include/motech/scene.h`
- Source: `src/render/scene.c`

## Types

- `MoTechMat4`: Holds 16 floats of a 4x4 matrix.
- `MoTechLightType`: Names the kind of light source.
- `MoTechLightFlags`: Selects an unshadowed light, ray traced shadows, the disabled state and effect lights. A light without MOTECH_LIGHT_NO_SHADOW is shadowed: surfaces with CAST_SHADOW occlude it, a body on itself too.
- `MoTechLightingToggle`: BAKED adds the light of set_baked_light. DYNAMIC lights the lights without MOTECH_LIGHT_EFFECT and the level light, and EFFECT the lights with it. SHADOWS lets shadowed lights be occluded, self shadows included. BUMP applies the normal maps.
- `MoTechAttenuation`: Describes how a light fades with distance.
- `MoTechLight`: Describes a light by type, flags, position, direction, color, intensity and shape.
- `MoTechLightSample`: Holds the unit direction to the light, the distance and the radiance.
- `MoTechSceneCamera`: Describes the eye by position, forward, up, field of view and clip planes.
- `MoTechSceneEnvironment`: Holds the ambient light and the background color.
- `MoTechSceneVertex`: Holds a position, a normal, a texture coordinate and a color.
- `MoTechSceneMesh`: Describes a mesh of triangles with one material.
- `MoTechSceneGeometry`: Holds the static meshes of a scene.
- `MoTechSceneBake`: mesh_light[i] belongs to mesh i of the geometry and holds vertex_count values, or is nullptr for a mesh without baked light. The values are interpolated with perspective.
- `MoTechSceneInstance`: Places a mesh in the world with a transform and an optional material.
- `MoTechSceneApi`: Renders one scene of geometry, lights and instances.
- `MoTechSoftScene`: Renders scenes on the CPU in float math.

## Functions

- `motech_mat4_identity`: Returns the matrix that changes nothing.
- `motech_mat4_translation`: Returns the matrix that moves a point by the offset.
- `motech_mat4_scaling`: Returns the matrix that scales each axis by its factor.
- `motech_mat4_rotation_y`: Returns the rotation matrix around Y.
- `motech_mat4_mul`: Returns the product of a and b.
- `motech_mat4_point`: Returns the point moved by the matrix.
- `motech_mat4_direction`: Returns the direction turned by the matrix.
- `motech_attenuation_inverse_square`: Returns an attenuation with the inverse square law.
- `motech_light_valid`: Returns true when the descriptor is finite, in range and its vectors fit its type.
- `motech_preview_light_scene`: Fills a shadowed sun and a level light without rim. A white, rough surface that faces the sun then shows about ambient plus diffuse.
- `motech_light_sample`: Fills the sample for the point or returns false when the light does not reach it.
- `motech_pbr_shade`: Returns the outgoing radiance of the surface for one light sample.
- `motech_scene_api_complete`: Returns true when every callback of the table is set.
- `motech_soft_scene_create`: Returns a software scene renderer, or nullptr on failure.
- `motech_soft_scene_destroy`: Frees the scene renderer.
- `motech_soft_scene_api`: Returns the table that drives the scene renderer.
- `motech_soft_scene_present`: Presents the last finished scene through the 2D renderer.

---

## Related

- Module: `render`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
  - [light_style](light_style.md)
  - [material](material.md)
  - [render](render.md)
- Used By:
  - [conformance](../core/conformance.md)
  - [conformance_timing](../core/conformance_timing.md)
  - [decal](../decal/decal.md)
  - [light_scene](../light_scene/light_scene.md)
  - [light](light.md)
  - [light_style](light_style.md)
  - [shadow](shadow.md)

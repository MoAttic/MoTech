<!-- motech:generated, do not edit by hand -->
[Prev](render.md) | [Up](../../Home.md) | [Next](../rollback/lag.md)

# scene

R_Scene: a generic 3D scene submission ABI with dynamic lighting. A game converts its map once into MoTechSceneGeometry and submits it with set_geometry. Every frame it submits a camera, the dynamic lights and the dynamic instances (doors, props, characters). No game specific lighting code is needed: materials are PBR (metallic roughness) and carry flags that a hardware ray tracing backend can use. The software reference evaluates the same description deterministically on the CPU. Conventions: right handed world, +Y up, the camera looks along its forward vector. Counter clockwise triangles face the viewer. Matrices are column major. Angles are radians. Colors are linear RGB, intensity is a multiplier.

- Module: `render`
- Header: `include/motech/scene.h`
- Source: `src/render/scene.c`

## Types

- `MoTechMat4`: Holds 16 floats of a 4x4 matrix.
- `MoTechSurfaceFlags`: Selects shadow, side and ray tracing behavior of a surface.
- `MoTechMaterial`: Describes the color, metal, roughness, emission, opacity and flags of a surface.
- `MoTechLightType`: Names the kind of light source.
- `MoTechLightFlags`: Selects shadow casting, ray traced shadows and the disabled state.
- `MoTechAttenuation`: Describes how a light fades with distance.
- `MoTechLight`: Describes a light by type, flags, position, direction, color, intensity and shape.
- `MoTechLightSample`: Holds the unit direction to the light, the distance and the radiance.
- `MoTechSceneCamera`: Describes the eye by position, forward, up, field of view and clip planes.
- `MoTechSceneEnvironment`: Holds the ambient light and the background color.
- `MoTechSceneVertex`: Holds a position and a normal.
- `MoTechSceneMesh`: Describes a mesh of triangles with one material.
- `MoTechSceneGeometry`: Holds the static meshes of a scene.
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
- `motech_material_default`: Returns a white dielectric, roughness 0.5, opaque, MOTECH_SURFACE_DEFAULT.
- `motech_material_valid`: Returns true when every field is finite and inside its range.
- `motech_attenuation_inverse_square`: Returns an attenuation with the inverse square law.
- `motech_light_valid`: Returns true when the descriptor is finite, in range and its vectors fit its type.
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
- Uses: [status](../../include/motech/status.md), [vec3](../../include/motech/vec3.md), [render](render.md)
- Used By: [conformance](../core/conformance.md)

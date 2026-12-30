<!-- motech:generated, do not edit by hand -->
[Prev](file.md) | [Up](../../Home.md) | [Next](../look/look.md)

# light_scene

The lightmap contract between a level, a baker and a renderer. A light scene holds the static surfaces of a level with their albedo coordinate, uv1, their lightmap coordinate, uv2, and its lights. A light bake holds irradiance images, says where in them each surface lies and names the baked lights they were made from by their signature. Surfaces are keyed by a room and a surface id that the game picks. A bake holds no position, mesh or texture, so it can be kept apart from the level it was made for. Both have a binary and a JSON form. A light scene is of version 2 and a light bake of version 2, and a reader takes no other version. JSON numbers need the "C" numeric locale. A light of group 0 is static and goes into the bake. A light of any other group stays live, so a game can move, dim or recolor it every frame. A live light goes to submit_light and to motech_shadow_plan as it is.

- Module: `light_scene`
- Header: `include/motech/light_scene.h`
- Source: `src/light_scene/light_scene.c`

## Types

- `MoTechLightVertex`: Holds a position, a normal, the coordinate of the albedo texture of the surface and the coordinate of the surface in its own lightmap.
- `MoTechLightSurface`: Holds the indexed triangles of the surface that the room and surface ids name.
- `MoTechLightSceneLight`: Holds a scene light and the group that switches it.
- `MoTechLightScene`: Borrows the surfaces and lights of a level.
- `MoTechLightEncoding`: RGBM8 is 4 bytes a texel, and irradiance is rgb / 255 times a / 255 times range. RGBA16F is 4 little endian half floats of linear irradiance. BC6H is the unsigned float block format of 16 bytes for each 4 by 4 texels.
- `MoTechLightImage`: Describes the texels by encoding, size and bytes.
- `MoTechLightBinding`: Names a surface, an image, a rectangle of texels in it and the uv2 layout that the rectangle was baked for. uv2 0 to 1 spans the rectangle.
- `MoTechLightBake`: Borrows the images and the bindings. light_signature is motech_light_scene_light_signature of the scene that was baked.
- `MoTechLightFileFormat`: BINARY is little endian and starts with a magic of 4 bytes and the version. JSON holds the same fields in one fixed order and names the version in its "format" member.
- `MoTechLightList`: lights takes up to capacity lights and count says how many were written.

## Functions

- `motech_light_image_bytes`: Returns the byte count of an image of this encoding and size, or 0 for an unknown encoding, a side of 0 or past the limit, or a BC6H side that is no multiple of 4.
- `motech_light_scene_valid`: Returns true when every rule of the scene, its surfaces and its lights holds.
- `motech_light_bake_valid`: Returns true when every rule of the bake, its images and its bindings holds.
- `motech_light_surface_layout`: Returns the 64 bit FNV-1a of the counts, the indices and the uv2 bits, so a bake made for another unwrap is told apart. Positions and normals are left out.
- `motech_light_scene_light_signature`: Returns the 64 bit FNV-1a of the count and of every member of the lights that motech_light_scene_baked_lights lists, in the order of the scene. Live lights are left out, since no bake holds them.
- `motech_light_bake_binds`: Returns MOTECH_OK when the bake has the light signature of the scene, every binding names a surface of the scene with the same layout and every surface without MOTECH_SURFACE_UNLIT has a binding. Returns MOTECH_ERR_NOT_FOUND for a binding without a surface or a lit surface without a binding, MOTECH_ERR_FORMAT for another light signature or layout and MOTECH_ERR_INVALID for a scene or bake that is not valid.
- `motech_light_bake_find`: Returns the binding of the room and surface ids, or nullptr.
- `motech_light_binding_uv`: Writes 0 to 1 coordinates of the image for uv2 inside the rectangle of the binding.
- `motech_light_scene_baked_lights`: Lists the lights of group 0 that are neither disabled nor effect lights. Returns MOTECH_ERR_FULL when the list is too small and MOTECH_ERR_INVALID for a broken argument.
- `motech_light_scene_live_lights`: Lists nothing for AUTHENTIC, every light for TRACED, and for BAKED the lights of every group but 0 and the effect lights, since no bake holds them. Fails as motech_light_scene_baked_lights does, and for an unknown backend with MOTECH_ERR_INVALID.
- `motech_light_scene_group_lights`: Lists the lights of the group, so a game can animate them together.
- `motech_light_scene_write`: Sets size to the bytes of the file. With out nullptr and capacity 0 nothing else happens. Returns MOTECH_ERR_INVALID for a scene that is not valid or an unknown format and MOTECH_ERR_FULL when the file does not fit capacity or the file limit.
- `motech_light_scene_read`: Allocates one scene that motech_light_scene_free releases. Returns MOTECH_ERR_VERSION for another version, MOTECH_ERR_FORMAT for bytes that are no valid scene, MOTECH_ERR_NOMEM without memory and MOTECH_ERR_INVALID for a broken argument.
- `motech_light_scene_free`: Frees the scene with its surfaces and lights.
- `motech_light_bake_write`: Works as motech_light_scene_write does.
- `motech_light_bake_read`: Works as motech_light_scene_read does.
- `motech_light_bake_free`: Frees the bake with its images and bindings.

---

## Related

- Module: `light_scene`
- Uses:
  - [scene](../render/scene.md)
- Used By:
  - [file](file.md)

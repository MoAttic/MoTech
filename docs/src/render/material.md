<!-- motech:generated, do not edit by hand -->
[Prev](lighting.md) | [Up](../../Home.md) | [Next](render.md)

# material

The surface of a scene mesh: a metallic roughness material with an optional texture and normal map, what its opacity does and its ray tracing flags. motech/scene.h includes this header. The image of a texture MUST outlive end_scene.

- Module: `render`
- Header: `include/motech/material.h`
- Source: `src/render/material.c`

## Types

- `MoTechSurfaceFlags`: Selects shadow, side, light and ray tracing behavior of a surface.
- `MoTechSceneWrap`: `REPEAT` tiles the image and `CLAMP` continues its edge.
- `MoTechSceneColorSpace`: `SRGB` is decoded to linear before filtering and lighting. Alpha is always linear.
- `MoTechSceneAlpha`: Selects whether the opacity is ignored, cuts pixels out or blends them.
- `MoTechSceneTexture`: Borrows an image and says how to sample it.
- `MoTechMaterial`: The surface color is base_color times the texel times the vertex color, and the opacity is opacity times the texel alpha times the vertex alpha.

## Functions

- `motech_material_default`: Returns a white opaque dielectric without a texture or normal map, roughness 0.5, with MOTECH_SURFACE_DEFAULT.
- `motech_material_valid`: Returns true when every field is finite and inside its range, and the texture and the normal map, if any, have an image, an id and known modes. A normal map stored as sRGB is refused.

---

## Related

- Module: `render`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [vec3](../../include/motech/vec3.md)
  - [render](render.md)
- Used By:
  - [scene](scene.md)

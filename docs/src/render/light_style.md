<!-- motech:generated, do not edit by hand -->
[Prev](light_reach.md) | [Up](../../Home.md) | [Next](lighting.md)

# light_style

The look of one level: its sky and ground light, the tint of its shadows, its rim light and the style that weighs all of them. The suns and lamps of a level are plain scene lights. A style holds nothing about a level, so any style shows any level. The one light of a 3D preview is here too. motech/scene.h includes this header. Colors are linear RGB unless a field says bytes.

- Module: `render`
- Header: `include/motech/light_style.h`
- Source: `src/render/light_style.c`

## Types

- `MoTechLightStyle`: Weighs the four parts of the light of a level and sets how colorful it is.
- `MoTechLightStyleId`: Names the four styles that every level can show.
- `MoTechLightPart`: Selects one weight of a style.
- `MoTechLightBackend`: AUTHENTIC shows the baked light alone. BAKED adds live lights and shadows to a bake and is the default of every device. TRACED lights everything live and reads no bake.
- `MoTechLevelLight`: A surface takes sky from above and ground from below, mixed by its normal. A shadowed sun leaves shadow_tint where it is held off. rim lights the outline of a surface with MOTECH_SURFACE_RIM from the side that rim_direction travels from. The sum of all light is multiplied by exposure and then bent under the ceiling, and a glow is added after both. A surface with baked light takes the bake in place of sky and ground, because a bake holds them already.
- `MoTechPreviewBasis`: right, up and front point to the right of the screen, to its top and out of it toward the viewer. A title that mirrors an axis after projection gives the direction that ends up there. So one that shows +x on the left gives {-1, 0, 0} as right.
- `MoTechPreviewLight`: One warm light from above, left and in front of the model, and an even cool light from all sides. It keeps its place on the screen while the model turns, and it is shadowed, so a model shades itself.

## Functions

- `motech_light_style_get`: Returns true and fills the style, or false for an unknown id.
- `motech_light_style_find`: Returns true and fills the style, or false for an unknown or null name.
- `motech_light_style_name`: Returns the name that motech_light_style_find reads, or nullptr for an unknown id.
- `motech_light_style_valid`: Returns true when every field is finite and in its range.
- `motech_level_light_valid`: Returns true when every field is finite and in its range and the style is valid.
- `motech_light_style_weigh`: Returns the color times the weight of its part, moved away from or toward its gray by the saturation.
- `motech_level_light_ambient`: Returns the weighed sky and ground light, mixed by how far the unit normal faces up.
- `motech_level_light_rim`: Returns the weighed rim radiance for a unit normal and a unit vector to the eye. It is strongest at the outline and black where the surface faces the eye or away from the light.
- `motech_light_bend`: Returns the color unchanged up to six tenths of the ceiling. Past it the brightest channel nears the ceiling and the others keep their ratio to it, so the hue stays.
- `motech_light_backend_toggles`: Returns the MoTechLightingToggle bits for set_lighting, or 0 for an unknown backend.
- `motech_preview_light`: Returns true and fills the light for a preview that is seen this way.

---

## Related

- Module: `render`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [vec3](../../include/motech/vec3.md)
  - [scene](scene.md)
- Used By:
  - [scene](scene.md)

<!-- motech:generated, do not edit by hand -->
[Prev](shader_set.md) | [Up](../../Home.md) | [Next](world.md)

# shadow

Shadow maps of real geometry. The planner turns lights and moving bodies into tiles of one depth atlas. A tile holds one light and one caster. The game draws the triangles of that caster with world_to_clip into the tile and src/render/light_surface.glsl reads the result. The planner calls no device, allocates nothing and has no unit of length. Conventions: matrices are column major and clip = matrix * position. Clip depth is 0 at the near side and 1 at the far side, and the nearest depth is kept. Row 0 of the atlas is its top, so uv = clip.xy / clip.w * (0.5, -0.5) + 0.5 inside a tile. An atlas is cleared to 1.

- Module: `render`
- Header: `include/motech/shadow.h`
- Source: `src/render/shadow.c`

## Types

- `MoTechShadowCaster`: Bounds the triangles that the game draws into the tiles of this body.
- `MoTechShadowBudget`: Bounds the atlas, its tiles and the length of a shadow. With tile_side_min equal to tile_side_max a tile never changes size, so no camera move changes how sharp a shadow is.
- `MoTechShadowRequest`: Borrows the lights, the casters and the eye of every view.
- `MoTechShadowTile`: Holds how the depth pass writes and how a receiver reads one light and one caster. The shadow takes strength times the light of its own light and nothing of any other, so the shadows of several lights on one body are each as dark as their light is bright.
- `MoTechShadowPlan`: Holds the tiles sorted by light, then by worth, and counts what did not fit.
- `MoTechLightRowFlags`: CONSTANT_FALLOFF marks a lamp whose light does not fade with distance but by the window of its range. Its radiance is already divided by the constant of its falloff.
- `MoTechLightRow`: Holds a light with the weights of the level applied and the tiles that shade it.

## Functions

- `motech_shadow_plan`: Gives a tile to each pair of a shadowed light and a caster it reaches, the pairs that show most first. A pair counts by the light that arrives, with its falloff, its range and its cone. A light that gives a caster hardly more than the best one past tiles_per_caster has less strength, down to 0 where both give the same, so no shadow appears or goes at once when two lights trade places. Every other tile has strength 1. A directional light gets a parallel tile that moves in whole texels, a point or spot light one that looks from the lamp at the caster. A lamp inside a caster or against it gets no tile for that caster, as with the flash of a held weapon. An area light gets none. Returns MOTECH_ERR_INVALID for a broken request, which leaves out unchanged.
- `motech_shadow_tile_end`: Moves the far plane to `end` from the front of the caster, fades the shadow out over the last `fade` of that way and fits the depth, the bias and the ball to it. Returns MOTECH_ERR_INVALID for a null tile, the tile of a lamp, or an end or a fade that is not finite and greater than 0.
- `motech_shadow_tile_drawn`: Fits low, high, front, drawn_from and drawn_to of the tile to the box, so motech_shadow_tile_reaches leaves out the draws that only the clear part of the tile meets. It moves no texel. Returns MOTECH_ERR_INVALID for a null tile, or a box that is not finite or is turned. A box that reaches to the lamp or behind it leaves the tile as it is.
- `motech_shadow_project`: Fills the atlas uv in x and y and the depth to compare in z, and returns true. It returns false for a point outside the tile, which that caster does not shade. The shader does the same.
- `motech_shadow_atlas_rows`: Halves atlas_side as long as every tile still ends within the rows, so tiles that come and go ask for few different heights. Gives 0 for no tile. An atlas of atlas_side columns and these rows reads like the square one, since the shader finds a texel by the columns alone.
- `motech_light_pack`: Applies the style of the level, if any, and finds the tiles of the light. Returns MOTECH_ERR_INVALID for a broken argument or a disabled light, and MOTECH_ERR_UNSUPPORTED for an area light or a lamp without a range or whose falloff is neither the inverse square nor a constant alone.

---

## Related

- Module: `render`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [vec3](../../include/motech/vec3.md)
  - [scene](scene.md)
- Used By:
  - [light_reach](light_reach.md)

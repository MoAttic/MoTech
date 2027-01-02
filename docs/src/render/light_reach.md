<!-- motech:generated, do not edit by hand -->
[Prev](light_lists.md) | [Up](../../Home.md) | [Next](light_style.md)

# light_reach

Which lights and shadow tiles can change a pixel of one draw. A renderer hands its shader those alone, so no pixel steps through the lights of the whole level. Every answer errs toward true: what is left out gives each point of the box exactly nothing, and the picture stays the same.

- Module: `render`
- Header: `include/motech/light_reach.h`
- Source: `src/render/light_reach.c`

## Types

- `MoTechLightBox`: Bounds what the draw covers.
- `MoTechTileRun`: Names its tiles by their numbers, from first up to end and without end.

## Functions

- `motech_light_row_reaches`: Returns false for a lamp whose range or whose cone ends before the box. A directional light reaches every box.
- `motech_light_row_faces`: Returns false for a lamp behind the plane of every face. box is around the draw and faces around the unit normals of its faces. A directional light passes, and so does a lamp close to a plane, since a shader that measures its face on the screen rounds it.
- `motech_shadow_tile_reaches`: Returns false when the ball or one side of the tile keeps the whole box out, or when the tile has no strength. The same for a box that only the clear part of the tile meets, when the game said what it draws (motech_shadow_tile_drawn). It counts the step that a receiver takes along its normal and the spread of the taps.
- `motech_light_row_shades`: Asks motech_shadow_tile_reaches for each tile of the light. tiles are those that the row was packed with, tile_count in all.
- `motech_light_row_tiles`: Gives the shortest run that holds every tile of the light that reaches the box. tiles are those that the row was packed with, tile_count in all.

---

## Related

- Module: `render`
- Uses:
  - [shadow](shadow.md)
- Used By:
  - [world](world.md)

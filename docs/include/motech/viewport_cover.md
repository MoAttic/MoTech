<!-- motech:generated, do not edit by hand -->
[Prev](vec3.md) | [Up](../../Home.md) | [Next](workers.md)

# viewport_cover

The whole pixels of a view that is placed in fractions of a pixel, such as a split screen laid out in units of its own and scaled to a target. The scissor, the 3D camera and the HUD of a view take them all from here. Nothing here allocates or draws.

- Module: `viewport`
- Header: `include/motech/viewport_cover.h`

## Functions

- `motech_viewport_cover`: Writes the pixels whose center lies in the view, which are those a fill of it draws. An edge is read to 1/256 of a pixel, so float rounding never moves one that two views share.

---

## Related

- Module: `viewport`
- Uses:
  - [viewport](../../src/viewport/viewport.md)
- Used By:
  - [cover](../../src/viewport/cover.md)

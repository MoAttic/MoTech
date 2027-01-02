<!-- motech:generated, do not edit by hand -->
[Prev](combiner.md) | [Up](../../Home.md) | [Next](fragment_body.md)

# fill

Whether a rectangle paints a whole target in one color. A renderer that finds one at the start of a picture clears to its color and draws nothing, so no pixel is painted that the next surface covers again. It works on corners that the renderer has placed already and knows no list, no state and no device.

- Module: `render`
- Header: `include/motech/fill.h`
- Source: `src/render/fill.c`

## Types

- `MoTechFillCorner`: Holds clip x, y, z and w, with z from 0 at the near plane to w at the far one, and the color with its alpha.
- `MoTechFill`: Holds the corners, which of them each triangle takes and the sides of the target in pixels, which its viewport and its scissor leave whole.

## Functions

- `motech_fill_covers`: Asks for a corner of the rectangle at or past each corner of the target, short of it by less than half a pixel at most, in one color with an alpha of 1, with no perspective and at a depth that a cleared target shows. The triangles may run either way and share either diagonal.

---

## Related

- Module: `render`
- Uses:
  - [mat4](mat4.md)
- Used By: none

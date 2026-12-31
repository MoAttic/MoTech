<!-- motech:generated, do not edit by hand -->
[Prev](gpu_draw.md) | [Up](../../Home.md) | [Next](oled_care.md)

# gpu_overlay

What a show draws over its picture: runs of quads and triangles in the design space, each with one texture. A title includes motech/gpu.h, which includes this header. Every number MUST be finite.

- Module: `gpu`
- Header: `include/motech/gpu_overlay.h`

## Types

- `MoTechGpuOverlayQuad`: Places a rectangle in the design space, with texture coordinates from 0 to 1.
- `MoTechGpuOverlayVertex`: Places the corner in the design space, rounded to 1/256 of an output pixel. Place, texture place and color are interpolated in a straight line over the triangle.
- `MoTechGpuOverlayBlend`: SOURCE_OVER mixes from the pixel to the run by its alpha. ADDITIVE adds the color of the run times its alpha to the pixel and stops at 1.
- `MoTechGpuOverlayRun`: Draws the quads and then the triangles, with straight alpha. Key 0 has no texture. With field_spread above 0 the alpha of a texel is a distance, and 128 of 255 is the edge of the glyph. The run then draws the quad color with an edge that is one output pixel wide at any size.

---

## Related

- Module: `gpu`
- Uses:
  - [gpu_draw](gpu_draw.md)
  - [safety](safety.md)
- Used By:
  - [gpu](../../src/gpu/gpu.md)

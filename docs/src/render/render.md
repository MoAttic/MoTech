<!-- motech:generated, do not edit by hand -->
[Prev](material.md) | [Up](../../Home.md) | [Next](scene.md)

# render

The 2D Renderer plugin contract and the headless software reference renderer. Draw calls MUST stay between begin_frame and end_frame.

- Module: `render`
- Header: `include/motech/render.h`
- Source: `src/render/render.c`

## Types

- `MoTechColor`: Holds four 8 bit channels r, g, b and a.
- `MoTechImage`: Describes an image by size and a pointer to its pixels.
- `MoTechViewport`: Holds the clip rectangle of the target in pixels.
- `MoTechCamera`: Maps world units to viewport pixels by an offset and a zoom.
- `MoTechQuad`: Describes one rectangle to draw, textured or filled.
- `MoTech9Slice`: Describes a panel drawn as nine parts around its borders.
- `MoTechVertex`: Holds a position in world units and a color.
- `MoTechMesh`: Describes triangles by vertices and optional indices.
- `MoTechRendererApi`: Draws one frame of quads, 9 slices and meshes and reads the pixels back.
- `MoTechSoftRenderer`: Renders frames on the CPU with integer math. A quad of empty size draws nothing.

## Functions

- `motech_renderer_api_complete`: Returns true when every mandatory callback of the table is set, false for a null table.
- `motech_renderer_reload`: Runs the optional reload hook so the renderer drops content derived state without a restart. The soft renderer drops its last finished frame.
- `motech_soft_renderer_create`: Returns a software renderer, or nullptr on failure.
- `motech_soft_renderer_destroy`: Frees the renderer.
- `motech_soft_renderer_api`: Returns the table that drives the renderer.
- `motech_render_hash`: Returns the FNV-1a hash of the bytes.

---

## Related

- Module: `render`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [ui](../ui/ui.md)
- Used By:
  - [conformance](../core/conformance.md)
  - [conformance_timing](../core/conformance_timing.md)
  - [cursor](../cursor/cursor.md)
  - [material](material.md)
  - [scene](scene.md)

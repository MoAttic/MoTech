<!-- motech:generated, do not edit by hand -->
[Prev](gl_shader.md) | [Up](../../Home.md) | [Next](gpu_gl.md)

# gpu

The GPU device contract: recorded lists of textured, blended and depth tested triangles, render targets and shows. A show places one target on the output with an overlay. A software and an OpenGL backend implement it. Every call MUST come from one thread, and the module starts no thread and holds no lock. A title that records on another thread owns the queue between the two. The software device draws on the threads of a MoTechWorkers when its owner lends one.

- Module: `gpu`
- Header: `include/motech/gpu.h`
- Source: `src/gpu/gpu.c`

## Types

- `MoTechGpuCommandKind`: Names the member of a MoTechGpuCommand that is set.
- `MoTechGpuTargetCommand`: A new target is all zero in color and depth. A resize keeps the overlap from the top left and zeroes the rest.
- `MoTechGpuTextureCommand`: A new texture is all zero. Each level halves the one before, down to 1.
- `MoTechGpuUploadCommand`: A texture takes rect texels of one level. A target takes a grid that is stretched over rect: the pixel at x reads grid column x * grid_width / rect.width in integer math.
- `MoTechGpuCopyCommand`: Writes rect of the target to the top left of level 0 of the texture.
- `MoTechGpuPassCommand`: Draws into the color of one target, with the depth of the same or of another target.
- `MoTechGpuReadback`: Fills `pixels`, then calls `done` with the status on the device thread.
- `MoTechGpuCommand`: `kind` names the member of `as` that is set.
- `MoTechGpuList`: Holds one unit of work of a device.
- `MoTechGpuOverlayQuad`: Places a rectangle in the design space, with texture coordinates from 0 to 1.
- `MoTechGpuOverlayVertex`: Places the corner in the design space, rounded to 1/256 of an output pixel. Place, texture place and color are interpolated in a straight line over the triangle.
- `MoTechGpuOverlayBlend`: SOURCE_OVER mixes from the pixel to the run by its alpha. ADDITIVE adds the color of the run times its alpha to the pixel and stops at 1.
- `MoTechGpuOverlayRun`: Draws the quads and then the triangles, with straight alpha. Key 0 has no texture. With field_spread above 0 the alpha of a texel is a distance, and 128 of 255 is the edge of the glyph. The run then draws the quad color with an edge that is one output pixel wide at any size.
- `MoTechGpuShow`: Clears the output to black, stretches `source` of the target over `dest`, multiplies rgb by brightness, draws the overlay over dest and swaps. With other_field, a source row whose parity differs from `parity` comes from the other target. With `capture`, the finished output pixels are read before the swap and `done` runs as for a list. The target of a capture is unused.
- `MoTechGpuLimits`: Holds the limit of targets and textures and the limit of the output.
- `MoTechGpuApi`: replay runs a list. show puts a target on the output. limits gives the largest sides. gpu_time gives the GPU time of the last finished show with the lists before it. It returns MOTECH_ERR_NOT_FOUND while none has finished and MOTECH_ERR_UNSUPPORTED without a timer. forget drops every object without a GPU call, because the context is gone. error describes the last failure and names the command.
- `MoTechGpuSoft`: Replays lists on the CPU and is the reference of the conformance checks. A show computes only the pixels of its capture, so an output of any size costs no memory for itself.
- `MoTechGlProfile`: Picks the version line of the shaders.
- `MoTechGlHost`: load finds a GL function by its full name or returns nullptr. output_size writes the drawable size in pixels. swap shows the back buffer.
- `MoTechGpuGl`: Replays lists and shows targets through the functions of its host.

## Functions

- `motech_gpu_api_check`: Returns MOTECH_OK when the prefix and every callback are right.
- `motech_gpu_soft_create`: Returns a device without targets and without an output, or nullptr when memory is out.
- `motech_gpu_soft_destroy`: Frees the device, its surfaces and its table. A null device is ignored.
- `motech_gpu_soft_api`: Returns the table that drives the device, valid until the device is destroyed.
- `motech_gpu_soft_set_output`: Stores the size, or returns MOTECH_ERR_INVALID for a side below 1.
- `motech_gpu_soft_set_workers`: Copies the table, or takes the threads back for nullptr. A new device has none.
- `motech_gpu_gl_create`: Loads the functions, builds the shaders and writes the device.
- `motech_gpu_gl_destroy`: Deletes every GL object, unless forget ran, and frees the device.
- `motech_gpu_gl_api`: Returns the table that drives the device, valid until the device is destroyed.

---

## Related

- Module: `gpu`
- Uses:
  - [gpu_draw](../../include/motech/gpu_draw.md)
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [workers](../../include/motech/workers.md)
  - [plugin](../core/plugin.md)
  - [profiler](../core/profiler.md)
- Used By:
  - [conformance](../core/conformance.md)

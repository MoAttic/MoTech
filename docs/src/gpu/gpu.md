<!-- motech:generated, do not edit by hand -->
[Prev](gl_time.md) | [Up](../../Home.md) | [Next](gpu_backend.md)

# gpu

The GPU device contract: recorded lists of textured, blended and depth tested triangles, render targets, static meshes and shows. A show places one target on the output with an overlay. A static mesh is uploaded once and drawn with a matrix in any number of passes. A software and an OpenGL backend implement it. A title that draws its own scene lends the texture of it as a borrowed target and shows that. Every call MUST come from one thread, and the module starts no thread and holds no lock. A title that records on another thread owns the queue between the two. The software device draws on the threads of a MoTechWorkers when its owner lends one.

- Module: `gpu`
- Header: `include/motech/gpu.h`
- Source: `src/gpu/gpu.c`

## Types

- `MoTechGpuCommandKind`: Names the member of a MoTechGpuCommand that is set.
- `MoTechGpuTargetCommand`: A new target is all zero in color and depth. A resize keeps the overlap from the top left and zeroes the rest.
- `MoTechGpuBorrowCommand`: A show reads the texture as it is at that time, without a copy. The loan ends with DESTROY_TARGET, which leaves the texture as it is.
- `MoTechGpuTextureCommand`: A new texture is all zero. Each level halves the one before, down to 1.
- `MoTechGpuMeshCommand`: CREATE_MESH copies the vertices and the indices. A draw reaches them by a MoTechGpuPlacement in its pipeline and uploads none of them. COLOR_MESH replaces the colors of `vertex_count` vertices from `first_vertex` with four floats a vertex, such as for the light of a room. DESTROY_MESH frees the mesh. A draw may pose and light a mesh that has skin vertices.
- `MoTechGpuUploadCommand`: A texture takes rect texels of one level. A target takes a grid that is stretched over rect: the pixel at x reads grid column x * grid_width / rect.width in integer math.
- `MoTechGpuCopyCommand`: Writes rect of the target to the top left of level 0 of the texture.
- `MoTechGpuDepthCommand`: Each pixel takes motech_gpu_depth_color of the depth under its center, with rect of the depth stretched over the whole color target.
- `MoTechGpuPassCommand`: Draws into the color of one target, with the depth of the same or of another target.
- `MoTechGpuReadback`: Fills `pixels`, then calls `done` with the status on the device thread.
- `MoTechGpuCommand`: `kind` names the member of `as` that is set.
- `MoTechGpuList`: Holds one unit of work of a device.
- `MoTechGpuShow`: Clears the output to black, stretches `source` of the target over `dest`, multiplies rgb by brightness, draws the overlay over dest and swaps. With other_field, a source row whose parity differs from `parity` comes from the other target. With `capture`, the finished output pixels are read before the swap and `done` runs as for a list. The target of a capture is unused. With turns, the picture is laid out upright and drawn turned by that many quarter turns clockwise: dest and the overlay are then in the upright output, whose sides are those of the output swapped for an odd turn, while a capture reads the turned output itself.
- `MoTechGpuLimits`: Holds the limit of targets and textures and the limit of the output.
- `MoTechGpuApi`: replay runs a list. show puts a target on the output. limits gives the largest sides. gpu_time gives the GPU time of the last finished show with the lists before it. It returns MOTECH_ERR_NOT_FOUND while none has finished and MOTECH_ERR_UNSUPPORTED without a timer. forget drops every object without a GPU call, because the context is gone. error describes the last failure and names the command.
- `MoTechGpuSoft`: Replays lists on the CPU and is the reference of the conformance checks. A show computes only the pixels of its capture, so an output of any size costs no memory for itself.
- `MoTechGlProfile`: Picks the version line of the shaders.
- `MoTechGlHost`: load finds a GL function by its full name or returns nullptr. output_size writes the drawable size in pixels. swap shows the back buffer.
- `MoTechGpuGl`: Replays lists and shows targets through the functions of its host.

## Functions

- `motech_gpu_api_check`: Returns MOTECH_OK when the prefix and every callback are right.
- `motech_gpu_depth_color`: Takes depth * 65535 as a whole number of 16 bits, with the low byte in red and the high byte in green. Blue is 0 and alpha is 1. A depth of n / 65535 gives exactly n, which the 1 / 16 that is added before the rest is cut off keeps safe from the rounding of a driver.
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
  - [gpu_overlay](../../include/motech/gpu_overlay.md)
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [workers](../../include/motech/workers.md)
  - [orientation](../core/orientation.md)
  - [plugin](../core/plugin.md)
  - [profiler](../core/profiler.md)
- Used By:
  - [gpu_scene](../../include/motech/gpu_scene.md)
  - [conformance](../core/conformance.md)
  - [gpu_backend](gpu_backend.md)

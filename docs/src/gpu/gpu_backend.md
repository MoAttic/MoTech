<!-- motech:generated, do not edit by hand -->
[Prev](gpu.md) | [Up](../../Home.md) | [Next](gpu_gl.md)

# gpu_backend

The seam under a GPU device, for the code that writes one. The core owns the names, checks every command and show, and calls each readback back. A backend only does the work, so every device refuses the same input with the same status. A title never includes this header. Its records have no table prefix, so a backend MUST be built from the engine source it is linked to.

- Module: `gpu`
- Header: `include/motech/gpu_backend.h`
- Source: `src/gpu/gpu_backend.c`

## Types

- `MoTechGpuSurface`: Holds what the core knows of it and the storage that the backend gave it.
- `MoTechGpuSurfaces`: Remembers in `recent` the row where a name was last found, by the low bits of the name. A row that moved since holds another name, so a lookup compares it and needs no reset.
- `MoTechGpuPass`: Holds the command, its list and the surfaces that it names.
- `MoTechGpuFrame`: Holds the show, the surfaces that it names, the size of the upright output that the picture is laid out on and the size of the output itself. With turns in the show the two differ, and a backend draws the upright picture aside and then motech_gpu_turn_corners over the output.
- `MoTechGpuSharedSkin`: Holds the skin and whether every value that a draw reads of it is in range.
- `MoTechGpuShared`: `skins` holds each skin of the list once, by its address. `places` holds the placement of each placed draw in the order of the list, once for neighbors that share it.
- `MoTechGpuBackend`: begin takes the vertices of a list and what its draws share before its first command. end runs once after the last command of a list that began, also after a refused one. make gives a surface zeroed storage, or leaves it without any. borrow takes the texture of the title that a command names. make_mesh gives a static mesh its storage from a command and color_mesh replaces colors of it. drop frees what make and make_mesh gave. keep copies the top left overlap of a target into a fresh one. show_depth fills a color target with the depth of another one, as SHOW_DEPTH says. output_size writes the size of the output in pixels. forget runs when the context is gone, and later calls of drop make no GPU call.
- `MoTechGpuCore`: Holds the table of the device, its backend, the surfaces and meshes by name and the last failure. Overlay textures are named by their key.
- `MoTechGpuCorner`: Holds the place from the top left, the texture place, the color and the range. A range above 0 turns the alpha of a texel, which is then a distance, into the cover of a pixel.

## Functions

- `motech_gpu_core_init`: Leaves both limits at 0.
- `motech_gpu_core_clear`: Drops the storage that the device made and frees the name tables.
- `motech_gpu_fail`: Copies the text, cut to its room, and returns the given status.
- `motech_gpu_find`: Returns its row, valid until the next command, or nullptr.
- `motech_gpu_turn_corners`: Writes two triangles in output pixels from the top left whose texture places run from 0 to 1 over the upright picture, white and without a range. With bottom_up the first row of the texture is the lowest of the picture, as in an OpenGL framebuffer.
- `motech_gpu_corner_count`: Counts six for each quad and one for each index. Returns SIZE_MAX for more than INT32_MAX, which no driver draws in one call.
- `motech_gpu_place_run`: Writes the two triangles of every quad and then those of the indices. A quad gets the whole pixels whose centers it covers, so every device covers the same ones.

---

## Related

- Module: `gpu`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [orientation](../core/orientation.md)
  - [gpu](gpu.md)
- Used By: none

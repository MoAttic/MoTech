<!-- motech:generated, do not edit by hand -->
[Prev](gpu_overlay.md) | [Up](../../Home.md) | [Next](oled_care.md)

# gpu_scene

The end of a scene that a title drew with its own OpenGL calls in the context of the device, before it shows the picture as a borrowed target. The GPU of a phone draws tile by tile in memory of its own and writes each tile out at the end. Nothing reads the depth and the samples of a finished scene again, so they are dropped there and cost no bandwidth.

- Module: `gpu`
- Header: `include/motech/gpu_scene.h`

## Types

- `MoTechGlScene`: Names the one that the scene was drawn into and the one that holds its picture.

## Functions

- `motech_gpu_gl_end_scene`: Drops the depth of `drawn`. With a picture apart it first resolves the samples into the picture and then drops them too. Leaves the scissor test off and both framebuffers bound, the picture for draws.

---

## Related

- Module: `gpu`
- Uses:
  - [safety](safety.md)
  - [gpu](../../src/gpu/gpu.md)
- Used By: none

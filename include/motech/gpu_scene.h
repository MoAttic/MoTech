#ifndef MOTECH_GPU_SCENE_H
#define MOTECH_GPU_SCENE_H

#include <stdint.h>

#include "motech/gpu.h"
#include "motech/safety.h"

/**
 * @module The end of a scene that a title drew with its own OpenGL calls in the context of the
 * device, before it shows the picture as a borrowed target. The GPU of a phone draws tile by tile
 * in memory of its own and writes each tile out at the end. Nothing reads the depth and the samples
 * of a finished scene again, so they are dropped there and cost no bandwidth.
 */

/**
 * The framebuffers of a scene.
 * @behavior Names the one that the scene was drawn into and the one that holds its picture.
 * @invariant Neither is the output, whose name is 0. Both have color attachment 0 and these sides.
 * `picture` is `drawn` for a scene of one sample a pixel, and has one sample a pixel otherwise.
 */
typedef struct MoTechGlScene {
    uint32_t drawn;
    uint32_t picture;
    int32_t width, height;
} MoTechGlScene;

/**
 * Ends a scene.
 * @behavior Drops the depth of `drawn`. With a picture apart it first resolves the samples into the
 * picture and then drops them too. Leaves the scissor test off and both framebuffers bound, the
 * picture for draws.
 * @invariant The depth of `drawn`, and its color with a picture apart, hold nothing that can be
 * read until the title clears them. OpenGL 3.3 core has no call to drop them, so there they only
 * count as gone. Returns MOTECH_ERR_INVALID for a null argument, the name 0 or a side below 1, and
 * MOTECH_ERR_IO for a failure of the driver or after forget.
 */
[[nodiscard]] int motech_gpu_gl_end_scene(MoTechGpuGl *gl, const MoTechGlScene *scene);

#endif

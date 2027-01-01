#ifndef MOTECH_GL_BLOCK_H
#define MOTECH_GL_BLOCK_H

#include <stdint.h>

#include "internal.h"

/*
 * The uniform block of the draw program. No title includes this file.
 */

/** Sizes of the block. */
enum {
    MOTECH_GL_VECTOR = 4,        /* the numbers of one member */
    MOTECH_GL_BLOCK_VECTORS = 16 /* the members, with four of the matrix */
};

/** The uniform block of the draw program in std140 layout, in the order of the shader. */
typedef struct MoTechGlDrawBlock {
    float frame[MOTECH_GL_VECTOR];
    float scale[MOTECH_GL_VECTOR];
    float fog[MOTECH_GL_VECTOR];
    int32_t tests[MOTECH_GL_VECTOR];
    int32_t mode[MOTECH_GL_VECTOR];
    int32_t wrap[MOTECH_GL_VECTOR];
    int32_t region[MOTECH_GL_VECTOR];
    float lit[MOTECH_GL_VECTOR];
    int32_t lit_mode[MOTECH_GL_VECTOR];
    int32_t lit_wrap[MOTECH_GL_VECTOR];
    int32_t lit_region[MOTECH_GL_VECTOR];
    float to_clip[MOTECH_GPU_MATRIX_FLOATS]; /* of a placement, or the identity */
    float tint[MOTECH_GL_VECTOR];            /* the color of a placement, or white */
} MoTechGlDrawBlock;

static_assert(sizeof(MoTechGlDrawBlock) ==
                  (size_t)MOTECH_GL_BLOCK_VECTORS * MOTECH_GL_VECTOR * sizeof(float),
              "no padding, so equal blocks have equal bytes");

/** The block of a draw. A texture or a lightmap of nullptr is one the draw does not read, and a
 * placement of nullptr leaves the vertices as they are. */
MoTechGlDrawBlock motech_gl_draw_block(const MoTechGpuSurface *target,
                                       const MoTechGpuPipeline *pipeline,
                                       const MoTechGpuSurface *texture,
                                       const MoTechGpuSurface *lightmap,
                                       const MoTechGpuPlacement *placement);

#endif

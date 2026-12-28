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
    MOTECH_GL_BLOCK_VECTORS = 11 /* the members */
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
} MoTechGlDrawBlock;

static_assert(sizeof(MoTechGlDrawBlock) ==
                  (size_t)MOTECH_GL_BLOCK_VECTORS * MOTECH_GL_VECTOR * sizeof(float),
              "no padding, so equal blocks have equal bytes");

/** The block of a draw. A texture or a lightmap of nullptr is one the draw does not read. */
MoTechGlDrawBlock motech_gl_draw_block(const MoTechGpuSurface *target,
                                       const MoTechGpuPipeline *pipeline,
                                       const MoTechGpuSurface *texture,
                                       const MoTechGpuSurface *lightmap);

#endif

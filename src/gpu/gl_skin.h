#ifndef MOTECH_GL_SKIN_H
#define MOTECH_GL_SKIN_H

#include "gl_api.h"
#include "internal.h"

/*
 * The skins of the GL device: the skin vertices of a mesh and the uniform block that poses and
 * lights a draw. No title includes this file.
 */

/** Sizes of the block. */
enum {
    MOTECH_GL_SKIN_VECTOR = 4,  /* the numbers of one member */
    MOTECH_GL_SKIN_VECTORS = 25 /* the members, with four of each matrix */
};

/** The uniform block of a skin in std140 layout, in the order of the shader. */
typedef struct MoTechGlSkinBlock {
    float to_model[MOTECH_GPU_BONES][MOTECH_GPU_MATRIX_FLOATS];
    float directions[MOTECH_GPU_BONES][MOTECH_GPU_SKIN_LIGHTS][MOTECH_GL_SKIN_VECTOR];
    float light_colors[MOTECH_GPU_SKIN_LIGHTS][MOTECH_GL_SKIN_VECTOR];
    float ambient[MOTECH_GL_SKIN_VECTOR]; /* the last one is the cap */
} MoTechGlSkinBlock;

static_assert(sizeof(MoTechGlSkinBlock) ==
                  (size_t)MOTECH_GL_SKIN_VECTORS * MOTECH_GL_SKIN_VECTOR * sizeof(float),
              "no padding, so equal skins have equal bytes");

/** Uploads the skin vertices of a mesh whose vertex array is bound. */
void motech_gl_skin_vertices(const MoTechGlFns *fns, MoTechGpuSurface *mesh,
                             const MoTechGpuMeshCommand *command);
/** Writes the block of a skin. Bones that it does not have are 0. */
void motech_gl_skin_block(const MoTechGpuSkin *skin, MoTechGlSkinBlock *out);

#endif

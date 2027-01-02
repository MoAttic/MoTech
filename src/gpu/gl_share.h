#ifndef MOTECH_GL_SHARE_H
#define MOTECH_GL_SHARE_H

#include "gl_api.h"
#include "internal.h"

/*
 * The uniform buffer that holds the placements and the skins of one list. No title includes this
 * file.
 */

/** The uniform block of a placement in std140 layout, in the order of the shader. */
typedef struct MoTechGlPlaceBlock {
    float to_clip[MOTECH_GPU_MATRIX_FLOATS];
    float tint[MOTECH_GPU_COLOR_CHANNELS];
} MoTechGlPlaceBlock;

static_assert(sizeof(MoTechGlPlaceBlock) ==
                  (MOTECH_GPU_MATRIX_FLOATS + MOTECH_GPU_COLOR_CHANNELS) * sizeof(float),
              "no padding");

/** The buffer of a list and what the draws so far have bound of it. */
typedef struct MoTechGlShare {
    uint32_t buffer; /* every placement of the list, then every skin of it */
    uint32_t still;  /* one placement that changes nothing, for the draws of a list */
    size_t alignment;
    size_t place_stride, skin_stride;
    size_t skins_start;
    unsigned char *staged; /* what goes up next */
    size_t staged_room;
    size_t row;         /* of the last placed draw in the placements of the list */
    size_t bound_place; /* a row, or one of the values of gl_share.c */
    size_t bound_skin;
} MoTechGlShare;

/** Creates the buffers and reads how the driver aligns a range. */
void motech_gl_share_open(const MoTechGlFns *fns, MoTechGlShare *share);
/** Deletes the buffers, unless the context is gone with them, and frees the staged bytes. */
void motech_gl_share_close(const MoTechGlFns *fns, MoTechGlShare *share, bool lost);
/** Uploads what a list shares in one call, or nothing for a list without placements. False without
 * memory. */
bool motech_gl_share_upload(const MoTechGlFns *fns, MoTechGlShare *share,
                            const MoTechGpuShared *shared);
/** Forgets which ranges are bound. */
void motech_gl_share_forget(MoTechGlShare *share);
/** Steps to the placement of the next draw, in the order of the list. nullptr steps nowhere. */
void motech_gl_share_step(MoTechGlShare *share, const MoTechGpuShared *shared,
                          const MoTechGpuPlacement *place);
/** Binds the placement that the last step found and its skin, where they differ from the bound
 * ones. nullptr binds the placement that changes nothing. */
void motech_gl_share_bind(const MoTechGlFns *fns, MoTechGlShare *share,
                          const MoTechGpuShared *shared, const MoTechGpuPlacement *place);

#endif

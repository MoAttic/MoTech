#include "gl_share.h"

#include <stdlib.h>
#include <string.h>

#include "gl_skin.h"
#include "motech/profiler.h"

/**
 * @module The placements and the skins of a list on the GL device. They MUST go up in one call
 * before the first draw, so a further view costs no upload, and a draw only binds its range.
 */

/** Rows that no list has. */
constexpr size_t NO_ROW = SIZE_MAX;
constexpr size_t STILL_ROW = SIZE_MAX - 1;

/** The size of a block up to where the driver lets the next one start. */
static size_t stride_of(size_t block, size_t alignment) {
    return (block + alignment - 1) / alignment * alignment;
}

void motech_gl_share_open(const MoTechGlFns *fns, MoTechGlShare *share) {
    static const MoTechGlPlaceBlock still = {.to_clip = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
                                                         0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f,
                                                         0.0f, 1.0f},
                                             .tint = {1.0f, 1.0f, 1.0f, 1.0f}};
    int32_t alignment = 0;
    fns->get_integer_v(GLV_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &alignment);
    /* a range starts on a float at least, where the blocks are written */
    share->alignment = stride_of(alignment > 1 ? (size_t)alignment : 1, sizeof(float));
    share->place_stride = stride_of(sizeof(MoTechGlPlaceBlock), share->alignment);
    share->skin_stride = stride_of(sizeof(MoTechGlSkinBlock), share->alignment);
    fns->gen_buffers(1, &share->buffer);
    fns->gen_buffers(1, &share->still);
    fns->bind_buffer(GLV_UNIFORM_BUFFER, share->still);
    fns->buffer_data(GLV_UNIFORM_BUFFER, (ptrdiff_t)sizeof still, &still, GLV_STATIC_DRAW);
    motech_gl_share_forget(share);
}

void motech_gl_share_close(const MoTechGlFns *fns, MoTechGlShare *share, bool lost) {
    if (!lost) {
        fns->delete_buffers(1, &share->buffer);
        fns->delete_buffers(1, &share->still);
    }
    free(share->staged);
    share->staged = nullptr;
    share->staged_room = 0;
}

/** Makes room for the staged bytes. It keeps none of the old ones. */
static bool reserve(MoTechGlShare *share, size_t bytes) {
    if (bytes <= share->staged_room) {
        return true;
    }
    unsigned char *staged = (unsigned char *)calloc(1, bytes);
    if (!staged) {
        return false;
    }
    free(share->staged);
    share->staged = staged;
    share->staged_room = bytes;
    return true;
}

bool motech_gl_share_upload(const MoTechGlFns *fns, MoTechGlShare *share,
                            const MoTechGpuShared *shared) {
    constexpr size_t most = PTRDIFF_MAX / 2;
    share->row = NO_ROW;
    if (shared->place_count == 0) {
        return true;
    }
    if (shared->place_count > most / share->place_stride ||
        shared->skin_count > most / share->skin_stride) {
        return false;
    }
    share->skins_start = stride_of(shared->place_count * share->place_stride, share->alignment);
    const size_t bytes = share->skins_start + shared->skin_count * share->skin_stride;
    if (!reserve(share, bytes)) {
        return false;
    }
    for (size_t i = 0; i < shared->place_count; i++) {
        const MoTechGpuPlacement *place = shared->places[i];
        MoTechGlPlaceBlock *block =
            (MoTechGlPlaceBlock *)(void *)(share->staged + i * share->place_stride);
        memcpy(block->to_clip, place->to_clip, sizeof block->to_clip);
        memcpy(block->tint, place->color, sizeof block->tint);
    }
    for (size_t i = 0; i < shared->skin_count; i++) {
        /* the pass of a broken skin is refused before it draws */
        if (shared->skins[i].valid) {
            unsigned char *at = share->staged + share->skins_start + i * share->skin_stride;
            motech_gl_skin_block(shared->skins[i].skin, (MoTechGlSkinBlock *)(void *)at);
        }
    }
    fns->bind_buffer(GLV_UNIFORM_BUFFER, share->buffer);
    fns->buffer_data(GLV_UNIFORM_BUFFER, (ptrdiff_t)bytes, share->staged, GLV_STREAM_DRAW);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_UNIFORM_BYTES, bytes);
    return true;
}

void motech_gl_share_forget(MoTechGlShare *share) {
    share->bound_place = NO_ROW;
    share->bound_skin = NO_ROW;
}

void motech_gl_share_step(MoTechGlShare *share, const MoTechGpuShared *shared,
                          const MoTechGpuPlacement *place) {
    /* NO_ROW wraps to the first row */
    bool found = !place;
    while (!found) {
        found = share->row != NO_ROW && shared->places[share->row] == place;
        share->row += found ? 0 : 1;
    }
}

void motech_gl_share_bind(const MoTechGlFns *fns, MoTechGlShare *share,
                          const MoTechGpuShared *shared, const MoTechGpuPlacement *place) {
    const size_t row = place ? share->row : STILL_ROW;
    if (row != share->bound_place) {
        const uint32_t buffer = place ? share->buffer : share->still;
        const size_t start = place ? row * share->place_stride : 0;
        fns->bind_buffer_range(GLV_UNIFORM_BUFFER, MOTECH_GL_POINT_PLACE, buffer, (ptrdiff_t)start,
                               (ptrdiff_t)sizeof(MoTechGlPlaceBlock));
        share->bound_place = row;
    }
    if (!place || !place->skin) {
        return;
    }
    const size_t skin = motech_gpu_skin_row(shared, place->skin);
    if (skin != share->bound_skin) {
        const size_t start = share->skins_start + skin * share->skin_stride;
        fns->bind_buffer_range(GLV_UNIFORM_BUFFER, MOTECH_GL_POINT_SKIN, share->buffer,
                               (ptrdiff_t)start, (ptrdiff_t)sizeof(MoTechGlSkinBlock));
        share->bound_skin = skin;
    }
}

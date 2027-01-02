#include "gl_look.h"

#include <string.h>

#include "motech/profiler.h"

/**
 * @module The looks of the draws on the GL device: what the uniforms say of a draw beside its
 * placement and its skin. Views repeat the looks of their materials, so a look MUST stay on the
 * device for the next view and the next list.
 */

/** True when a row holds a block. */
static bool holds(const MoTechGlLook *row, const MoTechGlDrawBlock *block) {
    return row->buffer != 0 && memcmp((const unsigned char *)&row->block,
                                      (const unsigned char *)block, sizeof *block) == 0;
}

/** The FNV-1a hash of the words of a block. */
static size_t hash_of(const MoTechGlDrawBlock *block) {
    constexpr uint64_t START = 0xcbf29ce484222325ull;
    constexpr uint64_t PRIME = 0x100000001b3ull;
    constexpr uint32_t HIGH_HALF = 32;
    uint32_t words[sizeof *block / sizeof(uint32_t)];
    memcpy(words, block, sizeof words);
    uint64_t hash = START;
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        hash = (hash ^ words[i]) * PRIME;
    }
    return (size_t)(hash >> HIGH_HALF);
}

/** The row that holds a block, or the free or oldest one of those where it may stand. */
static MoTechGlLook *row_of(MoTechGlLooks *looks, const MoTechGlDrawBlock *block) {
    const size_t first = hash_of(block);
    MoTechGlLook *oldest = &looks->rows[first % MOTECH_GL_LOOKS];
    for (size_t i = 0; i < MOTECH_GL_LOOK_TRIES; i++) {
        MoTechGlLook *row = &looks->rows[(first + i) % MOTECH_GL_LOOKS];
        if (holds(row, block)) {
            return row;
        }
        oldest = row->used < oldest->used ? row : oldest;
    }
    return oldest;
}

/** Puts a block into the buffer of a row. */
static void fill_row(const MoTechGlFns *fns, MoTechGlLook *row, const MoTechGlDrawBlock *block) {
    if (row->buffer == 0) {
        fns->gen_buffers(1, &row->buffer);
    }
    fns->bind_buffer(GLV_UNIFORM_BUFFER, row->buffer);
    fns->buffer_data(GLV_UNIFORM_BUFFER, (ptrdiff_t)sizeof *block, block, GLV_STATIC_DRAW);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_UNIFORM_BYTES, sizeof *block);
    row->block = *block;
}

void motech_gl_look_bind(const MoTechGlFns *fns, MoTechGlLooks *looks,
                         const MoTechGlDrawBlock *block) {
    if (looks->bound && holds(looks->bound, block)) {
        return;
    }
    MoTechGlLook *row = row_of(looks, block);
    if (!holds(row, block)) {
        fill_row(fns, row, block);
    }
    fns->bind_buffer_base(GLV_UNIFORM_BUFFER, MOTECH_GL_POINT_DRAW, row->buffer);
    row->used = ++looks->clock;
    looks->bound = row;
}

void motech_gl_look_close(const MoTechGlFns *fns, MoTechGlLooks *looks) {
    for (size_t i = 0; i < MOTECH_GL_LOOKS; i++) {
        if (looks->rows[i].buffer != 0) {
            fns->delete_buffers(1, &looks->rows[i].buffer);
        }
    }
}

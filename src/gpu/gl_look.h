#ifndef MOTECH_GL_LOOK_H
#define MOTECH_GL_LOOK_H

#include "gl_api.h"
#include "gl_block.h"

/*
 * The uniform buffers that keep the looks of the draws on the GL device. No title includes this
 * file.
 */

/** The looks that stay on the device, and how many rows a look may stand in. */
enum { MOTECH_GL_LOOKS = 256, MOTECH_GL_LOOK_TRIES = 8 };

/** One look in a buffer of its own. */
typedef struct MoTechGlLook {
    uint32_t buffer; /* 0 for a free row */
    uint64_t used;   /* when a draw last bound it */
    MoTechGlDrawBlock block;
} MoTechGlLook;

/** The looks by the hash of their bytes, and the one that is bound. */
typedef struct MoTechGlLooks {
    MoTechGlLook rows[MOTECH_GL_LOOKS];
    MOTECH_NULLABLE(const MoTechGlLook *) bound; /* nullptr when nothing is known */
    uint64_t clock;
} MoTechGlLooks;

/** Binds the buffer with the bytes of a block. It uploads a block that no row holds, in place of
 * the one of its rows that was not bound for the longest time. */
void motech_gl_look_bind(const MoTechGlFns *fns, MoTechGlLooks *looks,
                         const MoTechGlDrawBlock *block);
/** Deletes the buffers. */
void motech_gl_look_close(const MoTechGlFns *fns, MoTechGlLooks *looks);

#endif

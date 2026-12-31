#include <stdlib.h>
#include <string.h>

#include "motech/nav.h"
#include "internal.h"

/** The saved form: the polygon count as a little endian u32, then one bit for each polygon. */
enum { COUNT_BYTES = 4, BITS = 8 };

/** The mesh of a set and its saved form, which is also how the set is held. */
struct MoTechNavBlockers {
    const MoTechNavMesh *mesh;
    size_t size;
    uint8_t bytes[];
};

/** Tells whether an index names a polygon of the set. */
static bool named(const MoTechNavBlockers *blockers, int poly) {
    return blockers && poly >= 0 && poly < blockers->mesh->poly_count;
}

int motech_nav_blockers_create(const MoTechNavMesh *mesh, MoTechNavBlockers **out) {
    if (!out) {
        return MOTECH_ERR_INVALID;
    }
    *out = nullptr;
    if (!mesh) {
        return MOTECH_ERR_INVALID;
    }
    size_t size = COUNT_BYTES + ((size_t)mesh->poly_count + BITS - 1) / BITS;
    MoTechNavBlockers *blockers = calloc(1, sizeof(*blockers) + size);
    if (!blockers) {
        return MOTECH_ERR_NOMEM;
    }
    blockers->mesh = mesh;
    blockers->size = size;
    for (size_t i = 0; i < COUNT_BYTES; i++) {
        blockers->bytes[i] = (uint8_t)((uint32_t)mesh->poly_count >> (i * BITS));
    }
    *out = blockers;
    return MOTECH_OK;
}

void motech_nav_blockers_destroy(MoTechNavBlockers *blockers) {
    free(blockers);
}

const MoTechNavMesh *motech_nav_blockers_of(const MoTechNavBlockers *blockers) {
    return blockers->mesh;
}

int motech_nav_blockers_set(MoTechNavBlockers *blockers, int poly, bool closed) {
    if (!named(blockers, poly)) {
        return MOTECH_ERR_INVALID;
    }
    uint8_t *byte = &blockers->bytes[COUNT_BYTES + (size_t)poly / BITS];
    uint32_t bit = 1U << ((unsigned)poly % BITS);
    *byte = (uint8_t)(closed ? *byte | bit : *byte & ~bit);
    return MOTECH_OK;
}

bool motech_nav_blockers_closed(const MoTechNavBlockers *blockers, int poly) {
    if (!named(blockers, poly)) {
        return false;
    }
    uint32_t byte = blockers->bytes[COUNT_BYTES + (size_t)poly / BITS];
    return (byte & (1U << ((unsigned)poly % BITS))) != 0;
}

/** Writes the saved form of a set. */
static int save_set(void *self, void *bytes, size_t capacity, size_t *size) {
    const MoTechNavBlockers *blockers = self;
    if (capacity < blockers->size) {
        return MOTECH_ERR_FULL;
    }
    memcpy(bytes, blockers->bytes, blockers->size);
    *size = blockers->size;
    return MOTECH_OK;
}

/** Takes saved bytes of the same polygon count whose unused bits are all clear. */
static int restore_set(void *self, const void *bytes, size_t size) {
    MoTechNavBlockers *blockers = self;
    const uint8_t *from = bytes;
    if (size != blockers->size || memcmp(from, blockers->bytes, COUNT_BYTES) != 0) {
        return MOTECH_ERR_FORMAT;
    }
    unsigned used = (unsigned)blockers->mesh->poly_count % BITS;
    if (used != 0 && ((unsigned)from[size - 1] >> used) != 0) {
        return MOTECH_ERR_FORMAT;
    }
    memcpy(blockers->bytes, from, size);
    return MOTECH_OK;
}

/** Digests the saved form of a set. */
static int hash_set(void *self, uint64_t *out) {
    const MoTechNavBlockers *blockers = self;
    *out = motech_state_mix(MOTECH_STATE_HASH_START, blockers->bytes, blockers->size);
    return MOTECH_OK;
}

int motech_nav_blockers_state_part(MoTechNavBlockers *blockers, MoTechStatePart *out) {
    if (!blockers || !out) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechStatePart){.name = "nav_blockers",
                             .self = blockers,
                             .max_bytes = blockers->size,
                             .save = save_set,
                             .restore = restore_set,
                             .hash = hash_set};
    return MOTECH_OK;
}

#ifndef MOTECH_BENCH_NULL_GL_H
#define MOTECH_BENCH_NULL_GL_H

#include "motech/gpu.h"

/*
 * A GL driver that draws nothing and counts its calls. What a device takes on it is the cost of
 * MoTech alone, without the cost of a real driver or of a GPU.
 */

constexpr int32_t NULL_GL_WIDTH = 1280;
constexpr int32_t NULL_GL_HEIGHT = 720;

/** The calls since the last reset. */
typedef struct NullGlCounts {
    uint64_t calls; /* of any function */
    uint64_t draws;
    uint64_t vertices;
    uint64_t state_changes; /* tests, masks, blends and scissors */
    uint64_t texture_binds;
    uint64_t uploads;      /* calls that fill a buffer or a part of one */
    uint64_t buffer_bytes; /* of vertices and uniforms */
} NullGlCounts;

/** The host of a device with this profile, a MoTechGlProfile. */
MoTechGlHost null_gl_host(uint32_t profile);
void null_gl_reset(void);
NullGlCounts null_gl_counts(void);

#endif

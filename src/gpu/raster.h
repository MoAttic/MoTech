#ifndef MOTECH_GPU_RASTER_H
#define MOTECH_GPU_RASTER_H

#include "internal.h"

/*
 * What the two halves of the software rasterizer share: gpu_raster.c finds the pixels of a triangle
 * and gpu_shade.c gives them their colors. Pixels go from one to the other in lanes, neighbors of a
 * row in a fixed count. Every loop over them has a constant length, so a compiler turns it into
 * vector code. A mask has one bit for each lane that is a pixel of the triangle. The others are
 * computed too and their values are not used.
 */

constexpr size_t LANES = 8;
constexpr uint32_t ALL_LANES = (1u << LANES) - 1u;
constexpr size_t PLACES = LANES + 1; /* with the right neighbor of the last lane */
constexpr size_t MOST_LEVELS = 31;   /* from the largest int32_t side down to 1 */
constexpr size_t COLORS = 3;         /* red, green and blue */
constexpr size_t CHANNELS = 4;       /* and alpha, the last one */
constexpr size_t OPACITY = 3;

/** The attributes of a vertex beyond its position, in the order they are interpolated. */
enum Attribute : size_t {
    AT_S,
    AT_T,
    AT_Q,
    AT_R,
    AT_G,
    AT_B,
    AT_A,
    AT_FOG,
    AT_U2,
    AT_V2,
    ATTRIBUTES
};

/** The limits of one axis of a region wrap. */
typedef struct Region {
    int32_t low, high;
} Region;

/** One level of a texture: its first pixel, its size and the region wraps at its scale. */
typedef struct Level {
    const uint32_t *pixels;
    int32_t width, height;
    Region across, down;
} Level;

/** One texture that a draw reads and where its coordinates lie in the attributes. */
typedef struct Texture {
    const MoTechGpuSampler *sampler; /* nullptr for no texture */
    size_t u, v;
    bool divided;         /* by q, as s and t are */
    uint32_t level_count; /* 1 when the sampler reads level 0 alone */
    Level levels[MOST_LEVELS];
} Texture;

/** What all triangles of a draw share. */
typedef struct Draw {
    const MoTechGpuRaster *job;
    MoTechGpuRect box;   /* the first pixel and one past the last */
    double above, below; /* the y / w that no pixel of the box is past, up and down the target */
    uint32_t write;      /* the bits of a pixel the mask lets through */
    uint32_t used;       /* one bit for each attribute that the shading reads */
    uint32_t stepped;    /* those that pick a level, read beside the pixel too */
    Texture albedo;
    Texture lightmap;
} Draw;

/** Neighbors in a row with the weights of the corners and their attributes. */
typedef struct Places {
    double weight[MOTECH_GPU_TRIANGLE_VERTICES][PLACES];
    float value[ATTRIBUTES][PLACES];
} Places;

/** The room that the pixels of a draw are computed in. */
typedef struct Lanes {
    Places here;
    Places below; /* one row down, with the stepped attributes alone */
    float depth[LANES];
} Lanes;

/** The colors of the lanes, one channel after the other. */
typedef struct Colors {
    float channel[CHANNELS][LANES];
} Colors;

/** Limits a value to 0 to 1. */
static inline float motech_gpu_unit(float v) {
    float above = v > 0.0f ? v : 0.0f;
    return above < 1.0f ? above : 1.0f;
}

/** Compares a value with a reference or a stored depth. */
static inline bool motech_gpu_passes(uint32_t compare, float value, float reference) {
    switch (compare) {
    case MOTECH_GPU_COMPARE_ALWAYS:
        return true;
    case MOTECH_GPU_COMPARE_LESS:
        return value < reference;
    case MOTECH_GPU_COMPARE_LESS_EQUAL:
        return value <= reference;
    case MOTECH_GPU_COMPARE_EQUAL:
        return value == reference;
    case MOTECH_GPU_COMPARE_GREATER_EQUAL:
        return value >= reference;
    case MOTECH_GPU_COMPARE_GREATER:
        return value > reference;
    case MOTECH_GPU_COMPARE_NOT_EQUAL:
        return value != reference;
    default:
        return false;
    }
}

/** Finds the textures of a draw and lists the attributes that its shading reads. */
void motech_gpu_shade_begin(Draw *draw);
/** Runs texture, lightmap, fog, alpha test, forced alpha and the source scale for the lanes of a
 *  mask. Returns the lanes that are left. `flat` tells that all places hold the same values. */
uint32_t motech_gpu_shade(const Draw *draw, const Lanes *lanes, bool flat, uint32_t mask,
                          Colors *out);
/** Stores the depth of the lanes of a mask, blends their colors over the pixels from `at` on and
 *  stores the channels that the draw writes. */
void motech_gpu_store(const Draw *draw, const float depth[LANES], const Colors *colors, size_t at,
                      uint32_t mask);

#endif

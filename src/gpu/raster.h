#ifndef MOTECH_GPU_RASTER_H
#define MOTECH_GPU_RASTER_H

#include "internal.h"

/*
 * What the parts of the software rasterizer share: gpu_raster.c finds the pixels of a triangle,
 * gpu_texture.c samples its textures and gpu_shade.c gives the pixels their colors. Pixels go from
 * one to the other in blocks of lanes, neighbors of a row. Every hot loop runs over the lanes of a
 * block, reads and writes plain arrays through restrict pointers and has no early way out. The
 * count of lanes is a multiple of STEP that only the run knows. Both together let a compiler turn
 * the loop into vector code, while it would take a short loop of a fixed length apart into single
 * steps. The lanes beside the triangle are computed too and their values are not used.
 */

constexpr size_t STEP = 8;
constexpr size_t MOST_LANES = 32;
constexpr size_t PLACES = MOST_LANES + 1;      /* with the right neighbor of the last lane */
constexpr size_t MOST_LEVELS = 31;             /* from the largest int32_t side down to 1 */
constexpr uint32_t MIXED_LEVELS = 0xffffffffu; /* the pixels of a triangle pick their own */
constexpr size_t COLORS = 3;                   /* red, green and blue */
constexpr size_t CHANNELS = 4;                 /* and alpha, the last one */
constexpr size_t OPACITY = 3;
constexpr uint32_t ALL_BITS = 0xffffffffu;
constexpr uint32_t CHANNEL_MAX = 0xffu;
constexpr uint32_t CHANNEL_BITS = 8;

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

/** One axis of a texture level and what maps the index of a texel into it: the bits that an index
 * keeps, those it gains and the limits after that. */
typedef struct Axis {
    uint32_t keeps, gains;
    int32_t low, high;
    int32_t side;
    bool divides; /* repeats a side that is no power of two, which only a division does */
} Axis;

/** One level of a texture. */
typedef struct Level {
    const uint32_t *pixels;
    Axis across, down;
} Level;

/** One texture that a draw reads and where its coordinates lie in the attributes. */
typedef struct Texture {
    const MoTechGpuSampler *sampler; /* nullptr for no texture */
    size_t u, v;
    bool divided;              /* by q, as s and t are */
    uint32_t level_count;      /* 1 when the sampler reads level 0 alone */
    float starts[MOST_LEVELS]; /* the least spread that reads a level */
    Level levels[MOST_LEVELS];
} Texture;

/** Which results of a comparison pass, as all bits or none. */
typedef struct Order {
    uint32_t less, equal, more, unordered;
} Order;

/** What all triangles of a draw share. */
typedef struct Draw {
    const MoTechGpuRaster *job;
    MoTechGpuRect box;   /* the first pixel and one past the last */
    double above, below; /* the y / w that no pixel of the box is past, up and down the target */
    uint32_t write;      /* the bits of a pixel the mask lets through */
    uint32_t used;       /* one bit for each attribute that the shading reads */
    uint32_t stepped;    /* those that pick a level, read beside the pixel too */
    Order depth_order;
    Order alpha_order;
    Texture albedo;
    Texture lightmap;
} Draw;

/** A value that is spread evenly over a triangle: at its corners and what a pixel to the right and
 * a pixel down add to it. */
typedef struct Plane {
    double at[MOTECH_GPU_TRIANGLE_VERTICES];
    double right, down;
} Plane;

/** Neighbors in a row with the weights of the corners and what undoes the division by w. */
typedef struct Places {
    double weight[MOTECH_GPU_TRIANGLE_VERTICES][MOST_LANES];
    double scale[MOST_LANES];
} Places;

/** The colors of the lanes, one channel after the other. */
typedef struct Colors {
    float channel[CHANNELS][MOST_LANES];
} Colors;

/** The two texels of each lane along an axis and the share of the second one. */
typedef struct Pairs {
    int32_t first[MOST_LANES], second[MOST_LANES];
    float share[MOST_LANES];
} Pairs;

/** The room that a texture is sampled in. */
typedef struct Sampling {
    float here[2][PLACES], below[2][PLACES]; /* coordinates divided by q */
    float spread[MOST_LANES];                /* squared texels of level 0 to the next pixel */
    uint32_t level[MOST_LANES];
    Pairs across, down;
    uint32_t top_left[MOST_LANES], top_right[MOST_LANES];
    uint32_t low_left[MOST_LANES], low_right[MOST_LANES];
    float right[MOST_LANES], lower[MOST_LANES]; /* the shares of those texels */
} Sampling;

/** The room that the pixels of a draw are computed in. It is one for the whole draw, since a
 * compiler clears every variable of a function that it cannot prove to be written first. */
typedef struct Lanes {
    size_t count;             /* the lanes of this block, a multiple of STEP */
    uint32_t hit[MOST_LANES]; /* all bits for a lane that is still drawn, or none */
    float depth[MOST_LANES];
    bool plain_q;                       /* q is 1 at every pixel, so no coordinate is divided */
    uint32_t albedo_level, light_level; /* of the whole triangle, or MIXED_LEVELS */
    Places place;                       /* of the block, then of the row below */
    float value[ATTRIBUTES][PLACES];    /* the right neighbor holds the stepped attributes alone */
    float below[ATTRIBUTES][PLACES];    /* one row down, the stepped attributes alone */
    Sampling sampling;
    Colors colors;
    Colors light; /* of the lightmap */
    Colors mixed; /* over the pixels of the target */
    float amount[2][MOST_LANES];
    uint32_t end_color[MOST_LANES]; /* stands in for the target at the end of a row */
    float end_depth[MOST_LANES];
} Lanes;

/** The pixels and the depths below the lanes of a block. */
typedef struct Spot {
    uint32_t *color;
    float *depth; /* nullptr for none */
} Spot;

/** Limits a value to 0 to 1. */
static inline float motech_gpu_unit(float v) {
    float above = v > 0.0f ? v : 0.0f;
    return above < 1.0f ? above : 1.0f;
}

/** One channel of a pixel from 0 to 1. A byte times the first factor is exact, since that one has 9
 * bits, so the sum of both products is rounded once and equals the byte divided by 255. */
static inline float motech_gpu_channel(uint32_t pixel, uint32_t shift) {
    constexpr float SHARE = 0x1.01p-8f;
    constexpr float REST = 0x1.010102p-24f; /* 1 / 255 - SHARE */
    float byte = (float)(int32_t)((pixel >> shift) & CHANNEL_MAX);
    return byte * SHARE + byte * REST;
}

/** Mixes one channel from a at 0 to b at 1. */
static inline float motech_gpu_blend(float a, float b, float amount) {
    return a + (b - a) * amount;
}

/** Drops the lanes whose value does not pass against its reference. True when one is left. */
static inline bool motech_gpu_compare(const Order *order, const float *restrict value,
                                      const float *restrict reference, size_t count,
                                      uint32_t *restrict hit) {
    const Order o = *order;
    uint32_t left = 0;
    for (size_t i = 0; i < count; i++) {
        uint32_t less = value[i] < reference[i] ? ALL_BITS : 0;
        uint32_t equal = value[i] == reference[i] ? ALL_BITS : 0;
        uint32_t more = value[i] > reference[i] ? ALL_BITS : 0;
        uint32_t ordered = (less & o.less) | (equal & o.equal) | (more & o.more);
        hit[i] &= ordered | (~(less | equal | more) & o.unordered);
        left |= hit[i];
    }
    return left != 0;
}

/** Finds the textures of a draw and lists the attributes that its shading reads. */
void motech_gpu_shade_begin(Draw *draw);
/** Lists the levels of a texture that a sampler reads. */
Texture motech_gpu_texture(const MoTechGpuSurface *surface, const MoTechGpuSampler *sampler);
/** The level of a texture for pixels that all hold the same values. */
uint32_t motech_gpu_flat_level(const Texture *texture);
/** Finds the level that every pixel of a triangle picks from its own step, or MIXED_LEVELS when
 * they may differ. The coordinates are `u` and `v` divided by `by`. */
uint32_t motech_gpu_one_level(const Texture *texture, const Plane *u, const Plane *v,
                              const Plane *by);
/** True when a plane stays above 0 beside the pixels of a triangle too and does not vary much. */
bool motech_gpu_steady(const Plane *plane);
/** Samples a texture for the lanes that are still drawn, from one level or from MIXED_LEVELS. */
void motech_gpu_sample(const Texture *texture, Lanes *lanes, uint32_t level, Colors *out);
/** Runs texture, lightmap, fog, alpha test and forced alpha. True when a lane is left. */
bool motech_gpu_shade(const Draw *draw, Lanes *lanes);
/** Shows the depths as the colors where the draw asks for it. Then it stores the depth of the lanes
 * that are still drawn, blends their colors over the pixels and stores the channels that the draw
 * writes. The other lanes keep their pixels. */
void motech_gpu_store(const Draw *draw, Lanes *lanes, Spot spot);

#endif

#include <math.h>
#include <stdlib.h>

#include "internal.h"

/**
 * @module The triangle rasterizer of the software GPU device. Two triangles that share an edge MUST
 * NOT cover the same pixel along it.
 */

/*
 * The triangle rasterizer of the software device. Positions and edges are doubles, so pixels far
 * from the origin keep their place. Colors and texture math are floats, as in the shaders.
 *
 * A row of a triangle is one span, since each edge changes its sign once along the row. The pixels
 * of a span are placed and interpolated in lanes of a fixed count, which a compiler turns into
 * vector code. The depth test runs before the shading, because a pixel that fails it leaves no
 * trace whatever its color is. Every pixel is computed from its own center alone, so a draw may be
 * split into rows that different threads draw.
 */

constexpr uint32_t CHANNEL_MAX = 0xffu;
constexpr float CHANNEL_MAX_F = 255.0f;
constexpr uint32_t GREEN_SHIFT = 8;
constexpr uint32_t BLUE_SHIFT = 16;
constexpr uint32_t ALPHA_SHIFT = 24;
constexpr uint32_t CHANNELS = 4;
constexpr float COORD_LIMIT = 16777216.0f; /* texels, which keeps float to int safe */
constexpr float MIN_Q = 1.0e-12f;
constexpr float MIN_SPREAD = 1.0e-8f; /* squared texels per pixel */
constexpr size_t CORNERS = MOTECH_GPU_TRIANGLE_VERTICES;
constexpr size_t LANES = 8;                 /* pixels that are placed at once */
constexpr size_t PLACES = LANES + 1;        /* with the right neighbor of the last one */
constexpr size_t MOST_LEVELS = 31;          /* from the largest int32_t side down to 1 */
constexpr double ROW_MARGIN = 1.0 / 1024.0; /* pixels, far above the rounding of a placed vertex */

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

/** A corner in target pixels with its attributes divided by w. */
typedef struct Corner {
    double x, y, depth, inv_w;
    double attr[ATTRIBUTES];
} Corner;

/** An edge walked from its lower end, so two triangles that share it read opposite values. */
typedef struct Edge {
    double x, y, dx, dy, sign;
    bool owns; /* a top or a left edge covers the centers on it */
} Edge;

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

/** One triangle with what its pixels share. */
typedef struct Triangle {
    const Draw *draw;
    Corner corner[CORNERS];
    Edge edge[CORNERS]; /* edge i lies opposite corner i */
    double inv_area;
    uint32_t varied; /* the used attributes that differ between the corners */
    bool constant;   /* the corners carry one value, shaded once into `fragment` */
    MoTechGpuColor fragment;
} Triangle;

/** Neighbors in a row with their weights and attributes. */
typedef struct Places {
    double weight[CORNERS][PLACES];
    float value[ATTRIBUTES][PLACES];
} Places;

/** The room that the pixels of a draw are computed in. */
typedef struct Lanes {
    Places here;
    Places below; /* one row down, with the stepped attributes alone */
    float depth[LANES];
} Lanes;

/* Colors. */

/** Limits a value to 0 to 1. */
static float unit(float v) {
    if (!(v > 0.0f)) {
        return 0.0f;
    }
    return v < 1.0f ? v : 1.0f;
}

/** Rounds a channel of 0 to 1 to a byte. */
static uint32_t to_byte(float v) {
    return (uint32_t)(unit(v) * CHANNEL_MAX_F + 0.5f);
}

MoTechGpuColor motech_gpu_unpack(uint32_t pixel) {
    return (MoTechGpuColor){(float)(pixel & CHANNEL_MAX) / CHANNEL_MAX_F,
                            (float)((pixel >> GREEN_SHIFT) & CHANNEL_MAX) / CHANNEL_MAX_F,
                            (float)((pixel >> BLUE_SHIFT) & CHANNEL_MAX) / CHANNEL_MAX_F,
                            (float)(pixel >> ALPHA_SHIFT) / CHANNEL_MAX_F};
}

uint32_t motech_gpu_pack(MoTechGpuColor c) {
    return to_byte(c.r) | (to_byte(c.g) << GREEN_SHIFT) | (to_byte(c.b) << BLUE_SHIFT) |
           (to_byte(c.a) << ALPHA_SHIFT);
}

MoTechGpuColor motech_gpu_mix(MoTechGpuColor a, MoTechGpuColor b, float amount) {
    return (MoTechGpuColor){a.r + (b.r - a.r) * amount, a.g + (b.g - a.g) * amount,
                            a.b + (b.b - a.b) * amount, a.a + (b.a - a.a) * amount};
}

/** Compares a value with a reference or a stored depth. */
static bool passes(uint32_t compare, float value, float reference) {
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

/* Texture. */

/** Rounds a limited value down to an index. */
static int32_t floor_index(float at) {
    int32_t whole = (int32_t)at;
    return (float)whole > at ? whole - 1 : whole;
}

/** Limits an index to the range from low to high. */
static int32_t clamp_index(int32_t i, int32_t low, int32_t high) {
    if (i < low) {
        return low;
    }
    return i > high ? high : i;
}

/** Moves the limits of an axis to a level, and those of a clamp to the scale of a copy. */
static Region region_of(const MoTechGpuSampler *s, bool vertical, uint32_t level) {
    uint32_t wrap = vertical ? s->wrap_v : s->wrap_u;
    uint32_t least = (uint32_t)(vertical ? s->min_v : s->min_u);
    uint32_t most = (uint32_t)(vertical ? s->max_v : s->max_u);
    Region region = {(int32_t)(least >> level), (int32_t)(most >> level)};
    if (wrap == MOTECH_GPU_WRAP_REGION_CLAMP) {
        float low = (float)region.low * s->uv_scale;
        float high = ((float)region.high + 1.0f) * s->uv_scale;
        region.low = (int32_t)(low < COORD_LIMIT ? low : COORD_LIMIT);
        region.high = (int32_t)(high < COORD_LIMIT ? high : COORD_LIMIT) - 1;
    }
    return region;
}

/** Maps a texel index into an axis of n texels. */
static int32_t wrap_index(int32_t i, int32_t n, uint32_t wrap, Region region) {
    switch (wrap) {
    case MOTECH_GPU_WRAP_REPEAT: {
        uint32_t side = (uint32_t)n;
        if ((side & (side - 1)) == 0) {
            return (int32_t)((uint32_t)i & (side - 1));
        }
        int32_t rest = i % n;
        return rest < 0 ? rest + n : rest;
    }
    case MOTECH_GPU_WRAP_REGION_CLAMP:
        return clamp_index(i, clamp_index(region.low, 0, n - 1),
                           clamp_index(region.high, 0, n - 1));
    case MOTECH_GPU_WRAP_REGION_REPEAT:
        return clamp_index((int32_t)(((uint32_t)i & (uint32_t)region.low) | (uint32_t)region.high),
                           0, n - 1);
    default:
        return clamp_index(i, 0, n - 1);
    }
}

/** Lists the levels of a texture that a sampler reads. */
static Texture texture_of(const MoTechGpuSurface *s, const MoTechGpuSampler *sampler) {
    Texture texture = {.sampler = sampler, .level_count = sampler->mip_linear ? s->levels : 1};
    const uint32_t *pixels = s->color;
    int32_t width = s->width;
    int32_t height = s->height;
    for (uint32_t i = 0; i < texture.level_count && i < MOST_LEVELS; i++) {
        texture.levels[i] = (Level){pixels, width, height, region_of(sampler, false, i),
                                    region_of(sampler, true, i)};
        pixels += (size_t)width * (size_t)height;
        width = motech_gpu_level_side(width, 1);
        height = motech_gpu_level_side(height, 1);
    }
    return texture;
}

/** Finds the row of texels that an index reads. */
static const uint32_t *texel_row(const MoTechGpuSampler *s, const Level *level, int32_t y) {
    int32_t row = wrap_index(y, level->height, s->wrap_v, level->down);
    return level->pixels + (size_t)row * (size_t)level->width;
}

/** Turns a coordinate of 0 to 1 into texels, limited so it fits an integer. */
static float to_texels(float coordinate, int32_t side) {
    float at = coordinate * (float)side;
    if (!(at > -COORD_LIMIT)) {
        return -COORD_LIMIT;
    }
    return at < COORD_LIMIT ? at : COORD_LIMIT;
}

/** Samples one level at u and v, nearest or bilinear. */
static MoTechGpuColor sample(const MoTechGpuSampler *s, const Level *level, float u, float v) {
    float x = to_texels(u, level->width);
    float y = to_texels(v, level->height);
    if (!s->linear) {
        int32_t column = wrap_index(floor_index(x), level->width, s->wrap_u, level->across);
        return motech_gpu_unpack(texel_row(s, level, floor_index(y))[column]);
    }
    x -= 0.5f;
    y -= 0.5f;
    int32_t x0 = floor_index(x);
    int32_t y0 = floor_index(y);
    int32_t left = wrap_index(x0, level->width, s->wrap_u, level->across);
    int32_t right = wrap_index(x0 + 1, level->width, s->wrap_u, level->across);
    const uint32_t *top = texel_row(s, level, y0);
    const uint32_t *low = texel_row(s, level, y0 + 1);
    float across = x - (float)x0;
    return motech_gpu_mix(
        motech_gpu_mix(motech_gpu_unpack(top[left]), motech_gpu_unpack(top[right]), across),
        motech_gpu_mix(motech_gpu_unpack(low[left]), motech_gpu_unpack(low[right]), across),
        y - (float)y0);
}

/** The q that divides, which is 1 for a q of nearly 0. */
static float divisor(float q) {
    return fabsf(q) > MIN_Q ? q : 1.0f;
}

/** Applies the texture function to a texel and the vertex color. */
static MoTechGpuColor combine(const MoTechGpuPipeline *p, MoTechGpuColor t, MoTechGpuColor in) {
    float texel_alpha = t.a / p->one;
    float lift = in.a * p->one;
    MoTechGpuColor c = {t.r * in.r, t.g * in.g, t.b * in.b, texel_alpha};
    switch (p->sampler.function) {
    case MOTECH_GPU_TEX_DECAL:
        c = (MoTechGpuColor){t.r, t.g, t.b, texel_alpha};
        break;
    case MOTECH_GPU_TEX_HIGHLIGHT:
        c = (MoTechGpuColor){c.r + lift, c.g + lift, c.b + lift, texel_alpha + in.a};
        break;
    case MOTECH_GPU_TEX_HIGHLIGHT2:
        c = (MoTechGpuColor){c.r + lift, c.g + lift, c.b + lift, texel_alpha};
        break;
    default:
        c.a = texel_alpha * in.a;
        break;
    }
    if (!p->sampler.alpha_from_texture) {
        c.a = in.a;
    }
    return c;
}

/* Triangle setup. */

/** Places a vertex in target pixels and divides its attributes by w. */
static Corner place(const MoTechGpuRaster *job, const MoTechGpuVertex *v) {
    Corner c = {.x = (double)v->x, .y = (double)v->y, .depth = (double)v->z, .inv_w = 1.0};
    if (job->pipeline->space == MOTECH_GPU_SPACE_CLIP) {
        c.inv_w = 1.0 / (double)v->w;
        c.x = (c.x * c.inv_w * 0.5 + 0.5) * job->color->width;
        c.y = (0.5 - c.y * c.inv_w * 0.5) * job->color->height;
        c.depth = 1.0 - c.depth * c.inv_w;
    }
    const float raw[ATTRIBUTES] = {v->s, v->t, v->q, v->r, v->g, v->b, v->a, v->fog, v->u2, v->v2};
    for (size_t i = 0; i < ATTRIBUTES; i++) {
        c.attr[i] = (double)raw[i] * c.inv_w;
    }
    return c;
}

/** True when all corners lie above or all lie below the rows of the box. It places no vertex, so
 * the many triangles outside the rows of one thread cost little. Those near a border may pass. */
static bool misses_rows(const Draw *d, const MoTechGpuVertex *v) {
    bool above = true;
    bool below = true;
    for (size_t k = 0; k < CORNERS; k++) {
        double y = (double)v[k].y;
        double w = (double)v[k].w;
        if (d->job->pipeline->space == MOTECH_GPU_SPACE_CLIP) {
            above = above && y > d->above * w;
            below = below && y < d->below * w;
        } else {
            above = above && y < d->above;
            below = below && y > d->below;
        }
    }
    return above || below;
}

/** Builds the edge from a to b of a triangle of positive area. */
static Edge edge_between(const Corner *a, const Corner *b) {
    bool upright = a->x == b->x && a->y <= b->y;
    bool forward = a->x < b->x || upright;
    const Corner *from = forward ? a : b;
    const Corner *to = forward ? b : a;
    double dx = b->x - a->x;
    double dy = b->y - a->y;
    bool top = dy == 0.0 && dx > 0.0;
    return (Edge){.x = from->x,
                  .y = from->y,
                  .dx = to->x - from->x,
                  .dy = to->y - from->y,
                  .sign = forward ? 1.0 : -1.0,
                  .owns = dy < 0.0 || top};
}

/** The value of an edge at a point, positive on the inner side. */
static double edge_at(const Edge *e, double x, double y) {
    return e->sign * (e->dx * (y - e->y) - e->dy * (x - e->x));
}

/** True when two corners carry the same attributes at the same w. */
static bool same_attributes(const Corner *a, const Corner *b) {
    bool same = a->inv_w == b->inv_w;
    for (size_t i = 0; i < ATTRIBUTES; i++) {
        same = same && a->attr[i] == b->attr[i];
    }
    return same;
}

/** The bit of an attribute in a mask. */
static uint32_t bit_of(size_t attribute) {
    return (uint32_t)1 << attribute;
}

/** Computes the weights of the corners at neighbors from a column on. */
static void weigh(const Triangle *t, int32_t column, int32_t row, Places *out) {
    double y = row + 0.5;
    for (size_t k = 0; k < CORNERS; k++) {
        const Edge e = t->edge[k];
        double *weight = out->weight[k];
        for (size_t i = 0; i < PLACES; i++) {
            double x = (double)column + (double)(int32_t)i + 0.5;
            weight[i] = e.sign * (e.dx * (y - e.y) - e.dy * (x - e.x)) * t->inv_area;
        }
    }
}

/** Interpolates the attributes of a mask at weighed places, inside the triangle or beside it. */
static void interpolate(const Triangle *t, uint32_t mask, Places *at) {
    const Corner *c = t->corner;
    double scale[PLACES];
    for (size_t i = 0; i < PLACES; i++) {
        double sum = 0.0;
        for (size_t k = 0; k < CORNERS; k++) {
            sum += at->weight[k][i] * c[k].inv_w;
        }
        scale[i] = sum != 0.0 ? 1.0 / sum : 0.0;
    }
    for (size_t a = 0; a < ATTRIBUTES; a++) {
        if ((mask & bit_of(a)) == 0) {
            continue;
        }
        double from[CORNERS] = {c[0].attr[a], c[1].attr[a], c[2].attr[a]};
        float *value = at->value[a];
        for (size_t i = 0; i < PLACES; i++) {
            double sum = at->weight[0][i] * from[0] + at->weight[1][i] * from[1] +
                         at->weight[2][i] * from[2];
            value[i] = (float)(sum * scale[i]);
        }
    }
}

/** A place on a texture. */
typedef struct Coordinates {
    float u, v;
} Coordinates;

/** The coordinates of a texture at one place. */
static Coordinates coordinates(const Texture *r, const Places *at, size_t i) {
    float q = r->divided ? divisor(at->value[AT_Q][i]) : 1.0f;
    return (Coordinates){at->value[r->u][i] / q, at->value[r->v][i] / q};
}

/** The squared distance in texels of level 0 between two places. */
static float texel_step(const Texture *r, Coordinates from, Coordinates to) {
    float du = (to.u - from.u) * (float)r->levels[0].width;
    float dv = (to.v - from.v) * (float)r->levels[0].height;
    return du * du + dv * dv;
}

/** Picks the level of a pixel from the step to its right and lower neighbors. */
static uint32_t pick_level(const Triangle *t, const Texture *r, const Lanes *lanes, size_t i,
                           Coordinates here) {
    if (r->level_count < 2) {
        return 0;
    }
    float spread = MIN_SPREAD;
    if (!t->constant) {
        float right = texel_step(r, here, coordinates(r, &lanes->here, i + 1));
        float below = texel_step(r, here, coordinates(r, &lanes->below, i));
        spread = fmaxf(spread, fmaxf(right, below));
    }
    float level = floorf(0.5f * log2f(spread) + r->sampler->lod_bias + 0.5f);
    float last = (float)(r->level_count - 1);
    if (!(level > 0.0f)) {
        return 0;
    }
    return (uint32_t)(level < last ? level : last);
}

/** The texel of a texture at a pixel, from the level its own step picks. */
static MoTechGpuColor texel_at(const Triangle *t, const Texture *r, const Lanes *lanes, size_t i) {
    Coordinates at = coordinates(r, &lanes->here, i);
    const Level *level = &r->levels[pick_level(t, r, lanes, i, at)];
    return sample(r->sampler, level, at.u, at.v);
}

/** Runs texture, lightmap, fog, alpha test, forced alpha and the source scale at a pixel. False
 * drops the fragment. */
static bool shade(const Triangle *t, const Lanes *lanes, size_t i, MoTechGpuColor *out) {
    const Draw *d = t->draw;
    const MoTechGpuPipeline *p = d->job->pipeline;
    const Places *here = &lanes->here;
    MoTechGpuColor in = {here->value[AT_R][i], here->value[AT_G][i], here->value[AT_B][i],
                         here->value[AT_A][i]};
    MoTechGpuColor c = {in.r * p->one, in.g * p->one, in.b * p->one, in.a};
    if (d->albedo.sampler) {
        c = combine(p, texel_at(t, &d->albedo, lanes, i), in);
    }
    if (d->lightmap.sampler) {
        MoTechGpuColor light = texel_at(t, &d->lightmap, lanes, i);
        c = (MoTechGpuColor){c.r * light.r, c.g * light.g, c.b * light.b, c.a};
    }
    if (p->fog) {
        MoTechGpuColor fog = {p->fog_color[0], p->fog_color[1], p->fog_color[2], c.a};
        c = motech_gpu_mix(fog, c, unit(here->value[AT_FOG][i]));
    }
    if (p->alpha_test && !passes(p->alpha_compare, c.a, p->alpha_reference)) {
        return false;
    }
    if (p->blend.enabled) {
        c.r *= p->blend.source_scale;
        c.g *= p->blend.source_scale;
        c.b *= p->blend.source_scale;
    }
    *out = (MoTechGpuColor){unit(c.r), unit(c.g), unit(c.b), p->force_alpha ? 1.0f : unit(c.a)};
    return true;
}

/* Pixels. */

/** The weight of a blend term that is the same for red, green and blue. */
static float scalar_weight(uint32_t factor, float source_alpha, float pixel_alpha, float constant) {
    switch (factor) {
    case MOTECH_GPU_FACTOR_ONE:
        return 1.0f;
    case MOTECH_GPU_FACTOR_SOURCE_ALPHA:
        return source_alpha;
    case MOTECH_GPU_FACTOR_ONE_MINUS_SOURCE_ALPHA:
        return 1.0f - source_alpha;
    case MOTECH_GPU_FACTOR_DESTINATION_ALPHA:
        return pixel_alpha;
    case MOTECH_GPU_FACTOR_ONE_MINUS_DESTINATION_ALPHA:
        return 1.0f - pixel_alpha;
    case MOTECH_GPU_FACTOR_CONSTANT:
        return constant;
    case MOTECH_GPU_FACTOR_ONE_MINUS_CONSTANT:
        return 1.0f - constant;
    default:
        return 0.0f;
    }
}

/** The weight of a blend term for red, green and blue. */
static MoTechGpuColor blend_weight(uint32_t factor, MoTechGpuColor src, MoTechGpuColor dst,
                                   float constant) {
    if (factor == MOTECH_GPU_FACTOR_DESTINATION_COLOR) {
        return dst;
    }
    float weight = scalar_weight(factor, src.a, dst.a, constant);
    return (MoTechGpuColor){weight, weight, weight, weight};
}

/** Blends the color of a fragment with a stored pixel and keeps the alpha of the fragment. */
static MoTechGpuColor blend(const MoTechGpuBlend *b, MoTechGpuColor src, MoTechGpuColor dst) {
    float constant = unit(b->constant);
    MoTechGpuColor from = blend_weight(b->source, src, dst, constant);
    MoTechGpuColor onto = blend_weight(b->destination, src, dst, constant);
    float taken = b->equation == MOTECH_GPU_BLEND_REVERSE_SUBTRACT ? -1.0f : 1.0f;
    float kept = b->equation == MOTECH_GPU_BLEND_SUBTRACT ? -1.0f : 1.0f;
    return (MoTechGpuColor){src.r * from.r * taken + dst.r * onto.r * kept,
                            src.g * from.g * taken + dst.g * onto.g * kept,
                            src.b * from.b * taken + dst.b * onto.b * kept, src.a};
}

/** Tests the depth of a fragment against the range and the stored depth. */
static bool depth_test(const MoTechGpuRaster *job, size_t at, float depth) {
    const MoTechGpuPipeline *p = job->pipeline;
    if (!(depth >= 0.0f && depth <= 1.0f)) {
        return false;
    }
    return !p->depth_test || passes(p->depth_compare, depth, job->depth->depth[at]);
}

/** Interpolates the depths of the lanes and gives one bit for each that passes the test. */
static uint32_t test_depths(const Triangle *t, Lanes *lanes, size_t at, size_t count) {
    const Corner *c = t->corner;
    for (size_t i = 0; i < LANES; i++) {
        double depth = 0.0;
        for (size_t k = 0; k < CORNERS; k++) {
            depth += lanes->here.weight[k][i] * c[k].depth;
        }
        lanes->depth[i] = (float)depth;
    }
    uint32_t passed = 0;
    for (size_t i = 0; i < count; i++) {
        bool good = depth_test(t->draw->job, at + i, lanes->depth[i]);
        passed |= (uint32_t)good << i;
    }
    return passed;
}

/** Stores the depth of a fragment, blends it over its pixel and stores the channels of the mask. */
static void store(const Triangle *t, size_t at, float depth, MoTechGpuColor fragment) {
    const MoTechGpuRaster *job = t->draw->job;
    const uint32_t write = t->draw->write;
    uint32_t *pixel = &job->color->color[at];
    const MoTechGpuBlend *b = &job->pipeline->blend;
    if (job->pipeline->depth_write) {
        job->depth->depth[at] = depth;
    }
    if (b->enabled) {
        fragment = blend(b, fragment, motech_gpu_unpack(*pixel));
    }
    *pixel = (*pixel & ~write) | (motech_gpu_pack(fragment) & write);
}

/** Shades and stores the lanes of a mask. */
static void draw_lanes(const Triangle *t, const Lanes *lanes, size_t at, uint32_t mask) {
    for (size_t i = 0; i < LANES; i++) {
        if (((mask >> i) & 1u) == 0) {
            continue;
        }
        MoTechGpuColor fragment = t->fragment;
        if (t->constant || shade(t, lanes, i, &fragment)) {
            store(t, at + i, lanes->depth[i], fragment);
        }
    }
}

/** Draws the pixels of a span. */
static void draw_span(const Triangle *t, Lanes *lanes, int32_t row, int32_t first, int32_t last) {
    const Draw *d = t->draw;
    size_t line = (size_t)row * (size_t)d->job->color->width;
    int32_t count = 0;
    for (int32_t column = first; column < last; column += count) {
        count = last - column < (int32_t)LANES ? last - column : (int32_t)LANES;
        size_t at = line + (size_t)column;
        weigh(t, column, row, &lanes->here);
        uint32_t passed = test_depths(t, lanes, at, (size_t)count);
        if (passed == 0) {
            continue;
        }
        if (!t->constant) {
            interpolate(t, t->varied, &lanes->here);
        }
        if (!t->constant && d->stepped != 0) {
            weigh(t, column, row + 1, &lanes->below);
            interpolate(t, d->stepped, &lanes->below);
        }
        draw_lanes(t, lanes, at, passed);
    }
}

/** Limits a position in pixels to the range from low to high and rounds it down. */
static int32_t to_pixel(double at, int32_t low, int32_t high) {
    double whole = floor(at);
    if (!(whole > low)) {
        return low;
    }
    return whole < high ? (int32_t)whole : high;
}

/** The pixels of a target that a scissor leaves, as the first one and one past the last. */
static MoTechGpuRect scissored(const MoTechGpuSurface *target, MoTechGpuRect s) {
    MoTechGpuRect box = {0, 0, target->width, target->height};
    if (s.width == 0 || s.height == 0) {
        return box;
    }
    int64_t right = (int64_t)s.x + s.width;
    int64_t bottom = (int64_t)s.y + s.height;
    box.x = s.x > 0 ? s.x : 0;
    box.y = s.y > 0 ? s.y : 0;
    box.width = right < box.width ? (int32_t)right : box.width;
    box.height = bottom < box.height ? (int32_t)bottom : box.height;
    return box;
}

/** True when an edge has the center of a pixel on its inner side or owns it. */
static bool covers(const Edge *e, int32_t column, double y) {
    double at = edge_at(e, column + 0.5, y);
    bool on_edge = at == 0.0 && e->owns;
    return at > 0.0 || on_edge;
}

/** The columns from first to one before last. */
typedef struct Span {
    int32_t first, last;
} Span;

/** Cuts a span to the columns that an edge covers. The value of an edge never turns back along a
 * row, rounded or not, so the crossing only needs a guess that is then moved to the exact pixel. */
static Span cut_span(Span s, const Edge *e, double y) {
    double slope = e->sign * e->dy;
    if (slope == 0.0) {
        return covers(e, s.first, y) ? s : (Span){s.first, s.first};
    }
    int32_t guess = to_pixel(e->x + e->dx * (y - e->y) / e->dy + 0.5, s.first, s.last);
    if (slope < 0.0) {
        while (guess > s.first && covers(e, guess - 1, y)) {
            guess--;
        }
        while (guess < s.last && !covers(e, guess, y)) {
            guess++;
        }
        return (Span){guess, s.last};
    }
    while (guess < s.last && covers(e, guess, y)) {
        guess++;
    }
    while (guess > s.first && !covers(e, guess - 1, y)) {
        guess--;
    }
    return (Span){s.first, guess};
}

/** Draws the rows of a triangle inside a box of pixels. */
static void draw_rows(const Triangle *t, Lanes *lanes, MoTechGpuRect box) {
    for (int32_t row = box.y; row < box.height; row++) {
        Span span = {box.x, box.width};
        for (size_t k = 0; k < CORNERS && span.first < span.last; k++) {
            span = cut_span(span, &t->edge[k], row + 0.5);
        }
        draw_span(t, lanes, row, span.first, span.last);
    }
}

/** Fills in the attributes that are equal at all corners, and shades a triangle of one value once.
 * False when that leaves nothing to draw. */
static bool share_values(Triangle *t, const MoTechGpuVertex *v, Lanes *lanes) {
    const Corner *c = t->corner;
    const uint32_t used = t->draw->used;
    const float raw[ATTRIBUTES] = {v->s, v->t, v->q, v->r, v->g, v->b, v->a, v->fog, v->u2, v->v2};
    t->constant = same_attributes(&c[0], &c[1]) && same_attributes(&c[0], &c[2]);
    t->varied = t->constant ? 0 : used;
    for (size_t a = 0; a < ATTRIBUTES; a++) {
        double one = (double)raw[a];
        bool flat = c[0].attr[a] == one * c[0].inv_w && c[1].attr[a] == one * c[1].inv_w &&
                    c[2].attr[a] == one * c[2].inv_w;
        bool stepped = (t->draw->stepped & bit_of(a)) != 0;
        bool settled = flat && !stepped;
        if (t->constant || settled) {
            t->varied &= ~bit_of(a);
            float value = t->constant ? (float)(c[0].attr[a] / c[0].inv_w) : raw[a];
            for (size_t i = 0; i < PLACES; i++) {
                lanes->here.value[a][i] = value;
            }
        }
    }
    return !t->constant || shade(t, lanes, 0, &t->fragment);
}

/** Draws one triangle. */
static void draw_triangle(const Draw *d, const MoTechGpuVertex *v, Lanes *lanes) {
    Triangle t = {.draw = d};
    Corner *c = t.corner;
    for (size_t k = 0; k < CORNERS; k++) {
        c[k] = place(d->job, &v[k]);
    }
    Edge base = edge_between(&c[0], &c[1]);
    double area = edge_at(&base, c[2].x, c[2].y);
    if (!(fabs(area) > 0.0)) {
        return;
    }
    if (area < 0.0) {
        Corner other = c[1];
        c[1] = c[2];
        c[2] = other;
    }
    t.inv_area = 1.0 / fabs(area);
    for (size_t k = 0; k < CORNERS; k++) {
        t.edge[k] = edge_between(&c[(k + 1) % CORNERS], &c[(k + 2) % CORNERS]);
    }
    MoTechGpuRect box = d->box;
    box.x = to_pixel(fmin(c[0].x, fmin(c[1].x, c[2].x)), d->box.x, d->box.width);
    box.width = to_pixel(fmax(c[0].x, fmax(c[1].x, c[2].x)) + 1.0, d->box.x, d->box.width);
    box.y = to_pixel(fmin(c[0].y, fmin(c[1].y, c[2].y)), d->box.y, d->box.height);
    box.height = to_pixel(fmax(c[0].y, fmax(c[1].y, c[2].y)) + 1.0, d->box.y, d->box.height);
    if (box.x < box.width && box.y < box.height && share_values(&t, v, lanes)) {
        draw_rows(&t, lanes, box);
    }
}

/** Lists what the shading of a draw reads. */
static void read_textures(Draw *d) {
    const MoTechGpuPipeline *p = d->job->pipeline;
    d->used = bit_of(AT_R) | bit_of(AT_G) | bit_of(AT_B) | bit_of(AT_A);
    if (p->fog) {
        d->used |= bit_of(AT_FOG);
    }
    if (d->job->texture) {
        d->albedo = texture_of(d->job->texture, &p->sampler);
        d->albedo.u = AT_S;
        d->albedo.v = AT_T;
        d->albedo.divided = true;
        uint32_t read = bit_of(AT_S) | bit_of(AT_T) | bit_of(AT_Q);
        d->used |= read;
        d->stepped |= d->albedo.level_count > 1 ? read : 0;
    }
    if (d->job->lightmap) {
        d->lightmap = texture_of(d->job->lightmap, &p->lightmap);
        d->lightmap.u = AT_U2;
        d->lightmap.v = AT_V2;
        uint32_t read = bit_of(AT_U2) | bit_of(AT_V2);
        d->used |= read;
        d->stepped |= d->lightmap.level_count > 1 ? read : 0;
    }
}

void motech_gpu_raster(const MoTechGpuRaster *job) {
    Draw d = {.job = job, .box = scissored(job->color, job->pipeline->scissor)};
    d.box.y = d.box.y > job->first_row ? d.box.y : job->first_row;
    d.box.height = d.box.height < job->last_row ? d.box.height : job->last_row;
    if (d.box.y >= d.box.height) {
        return;
    }
    d.above = d.box.y - ROW_MARGIN;
    d.below = d.box.height + ROW_MARGIN;
    if (job->pipeline->space == MOTECH_GPU_SPACE_CLIP) {
        d.above = 1.0 - 2.0 * d.above / job->color->height;
        d.below = 1.0 - 2.0 * d.below / job->color->height;
    }
    for (uint32_t channel = 0; channel < CHANNELS; channel++) {
        if (((job->pipeline->color_mask >> channel) & 1u) != 0) {
            d.write |= CHANNEL_MAX << (channel * GREEN_SHIFT);
        }
    }
    uint32_t first = 0;
    while (first < job->vertex_count && misses_rows(&d, &job->vertices[first])) {
        first += MOTECH_GPU_TRIANGLE_VERTICES;
    }
    if (first >= job->vertex_count) {
        return;
    }
    read_textures(&d);
    Lanes lanes = {.depth = {0.0f}};
    for (uint32_t i = first; i < job->vertex_count; i += MOTECH_GPU_TRIANGLE_VERTICES) {
        if (!misses_rows(&d, &job->vertices[i])) {
            draw_triangle(&d, &job->vertices[i], &lanes);
        }
    }
}

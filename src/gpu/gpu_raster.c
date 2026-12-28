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

/** One triangle with what its pixels share. */
typedef struct Triangle {
    const MoTechGpuRaster *job;
    Corner corner[CORNERS];
    Edge edge[CORNERS]; /* edge i lies opposite corner i */
    double inv_area;
    uint32_t write; /* the bits of a pixel the mask lets through */
    bool constant;  /* the corners carry one value, shaded once into `fragment` */
    bool visible;
    MoTechGpuColor fragment;
} Triangle;

/** The size and the first pixel of one level of a texture. */
typedef struct Level {
    const uint32_t *pixels;
    int32_t width, height;
    uint32_t number;
} Level;

/** The limits of one axis of a region wrap. */
typedef struct Region {
    int32_t low, high;
} Region;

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
    float whole = floorf(at);
    return (int32_t)whole;
}

/** Finds a level in the storage of a texture. */
static Level level_of(const MoTechGpuSurface *texture, uint32_t number) {
    Level level = {texture->color, texture->width, texture->height, number};
    for (uint32_t i = 0; i < number; i++) {
        level.pixels += (size_t)level.width * (size_t)level.height;
        level.width = motech_gpu_level_side(level.width, 1);
        level.height = motech_gpu_level_side(level.height, 1);
    }
    return level;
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

/** Reads one texel through the wraps of the sampler. */
static MoTechGpuColor fetch(const MoTechGpuSampler *s, const Level *level, int32_t x, int32_t y) {
    int32_t column = wrap_index(x, level->width, s->wrap_u, region_of(s, false, level->number));
    int32_t row = wrap_index(y, level->height, s->wrap_v, region_of(s, true, level->number));
    return motech_gpu_unpack(level->pixels[(size_t)row * (size_t)level->width + (size_t)column]);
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
        return fetch(s, level, floor_index(x), floor_index(y));
    }
    x -= 0.5f;
    y -= 0.5f;
    int32_t x0 = floor_index(x);
    int32_t y0 = floor_index(y);
    float across = x - (float)x0;
    MoTechGpuColor top =
        motech_gpu_mix(fetch(s, level, x0, y0), fetch(s, level, x0 + 1, y0), across);
    MoTechGpuColor low =
        motech_gpu_mix(fetch(s, level, x0, y0 + 1), fetch(s, level, x0 + 1, y0 + 1), across);
    return motech_gpu_mix(top, low, y - (float)y0);
}

/** The q that divides, which is 1 for a q of nearly 0. */
static float divisor(float q) {
    return fabsf(q) > MIN_Q ? q : 1.0f;
}

/** Applies the texture function to a texel and the vertex color. */
static MoTechGpuColor combine(const MoTechGpuPipeline *p, MoTechGpuColor t, const float *in) {
    float texel_alpha = t.a / p->one;
    float lift = in[AT_A] * p->one;
    MoTechGpuColor c = {t.r * in[AT_R], t.g * in[AT_G], t.b * in[AT_B], texel_alpha};
    switch (p->sampler.function) {
    case MOTECH_GPU_TEX_DECAL:
        c = (MoTechGpuColor){t.r, t.g, t.b, texel_alpha};
        break;
    case MOTECH_GPU_TEX_HIGHLIGHT:
        c = (MoTechGpuColor){c.r + lift, c.g + lift, c.b + lift, texel_alpha + in[AT_A]};
        break;
    case MOTECH_GPU_TEX_HIGHLIGHT2:
        c = (MoTechGpuColor){c.r + lift, c.g + lift, c.b + lift, texel_alpha};
        break;
    default:
        c.a = texel_alpha * in[AT_A];
        break;
    }
    if (!p->sampler.alpha_from_texture) {
        c.a = in[AT_A];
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

/** Interpolates the attributes at a point, inside the triangle or beside it. */
static void attributes_at(const Triangle *t, double x, double y, float out[ATTRIBUTES]) {
    double weight[CORNERS];
    double sum = 0.0;
    for (size_t k = 0; k < CORNERS; k++) {
        weight[k] = edge_at(&t->edge[k], x, y) * t->inv_area;
        sum += weight[k] * t->corner[k].inv_w;
    }
    double scale = sum != 0.0 ? 1.0 / sum : 0.0;
    for (size_t i = 0; i < ATTRIBUTES; i++) {
        double value = weight[0] * t->corner[0].attr[i] + weight[1] * t->corner[1].attr[i] +
                       weight[2] * t->corner[2].attr[i];
        out[i] = (float)(value * scale);
    }
}

/** One texture that a pixel reads and where its coordinates lie in the attributes. */
typedef struct Read {
    const MoTechGpuSurface *texture; /* nullptr for none */
    const MoTechGpuSampler *sampler;
    size_t u, v;
    bool divided; /* by q, as s and t are */
} Read;

/** The coordinates of a read at one point. */
static void coordinates(const Read *r, const float *in, float out[2]) {
    float q = r->divided ? divisor(in[AT_Q]) : 1.0f;
    out[0] = in[r->u] / q;
    out[1] = in[r->v] / q;
}

/** The squared distance in texels of level 0 between the samples of two points. */
static float texel_step(const Read *r, const float *a, const float *b) {
    float from[2];
    float to[2];
    coordinates(r, a, from);
    coordinates(r, b, to);
    float du = (to[0] - from[0]) * (float)r->texture->width;
    float dv = (to[1] - from[1]) * (float)r->texture->height;
    return du * du + dv * dv;
}

/** Picks the level of a pixel from the step to its right and lower neighbors. */
static uint32_t pick_level(const Triangle *t, const Read *r, double x, double y,
                           const float *here) {
    const MoTechGpuSurface *texture = r->texture;
    const MoTechGpuSampler *s = r->sampler;
    if (!s->mip_linear || texture->levels < 2) {
        return 0;
    }
    float spread = MIN_SPREAD;
    if (!t->constant) {
        float right[ATTRIBUTES];
        float below[ATTRIBUTES];
        attributes_at(t, x + 1.0, y, right);
        attributes_at(t, x, y + 1.0, below);
        spread = fmaxf(spread, fmaxf(texel_step(r, here, right), texel_step(r, here, below)));
    }
    float level = floorf(0.5f * log2f(spread) + s->lod_bias + 0.5f);
    float last = (float)(texture->levels - 1);
    if (!(level > 0.0f)) {
        return 0;
    }
    return (uint32_t)(level < last ? level : last);
}

/** The texel of a read at a pixel, from the level its own step picks. */
static MoTechGpuColor texel_at(const Triangle *t, const Read *r, double x, double y,
                               const float *in) {
    Level level = level_of(r->texture, pick_level(t, r, x, y, in));
    float at[2];
    coordinates(r, in, at);
    return sample(r->sampler, &level, at[0], at[1]);
}

/** Runs texture, lightmap, fog, alpha test, forced alpha and the source scale at a pixel. False
 * drops the fragment. */
static bool shade(const Triangle *t, const float *in, double x, double y, MoTechGpuColor *out) {
    const MoTechGpuPipeline *p = t->job->pipeline;
    MoTechGpuColor c = {in[AT_R] * p->one, in[AT_G] * p->one, in[AT_B] * p->one, in[AT_A]};
    if (t->job->texture) {
        const Read albedo = {t->job->texture, &p->sampler, AT_S, AT_T, true};
        c = combine(p, texel_at(t, &albedo, x, y, in), in);
    }
    if (t->job->lightmap) {
        const Read lightmap = {t->job->lightmap, &p->lightmap, AT_U2, AT_V2, false};
        MoTechGpuColor light = texel_at(t, &lightmap, x, y, in);
        c = (MoTechGpuColor){c.r * light.r, c.g * light.g, c.b * light.b, c.a};
    }
    if (p->fog) {
        MoTechGpuColor fog = {p->fog_color[0], p->fog_color[1], p->fog_color[2], c.a};
        c = motech_gpu_mix(fog, c, unit(in[AT_FOG]));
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

/** Tests the depth of a fragment and stores it when the pipeline writes depth. */
static bool depth_test(const MoTechGpuRaster *job, size_t at, float depth) {
    const MoTechGpuPipeline *p = job->pipeline;
    if (!(depth >= 0.0f && depth <= 1.0f)) {
        return false;
    }
    if (p->depth_test && !passes(p->depth_compare, depth, job->depth->depth[at])) {
        return false;
    }
    if (p->depth_write) {
        job->depth->depth[at] = depth;
    }
    return true;
}

/** Blends a fragment over its pixel and stores the channels of the mask. */
static void store(const Triangle *t, size_t at, MoTechGpuColor fragment) {
    uint32_t *pixel = &t->job->color->color[at];
    const MoTechGpuBlend *b = &t->job->pipeline->blend;
    if (b->enabled) {
        fragment = blend(b, fragment, motech_gpu_unpack(*pixel));
    }
    *pixel = (*pixel & ~t->write) | (motech_gpu_pack(fragment) & t->write);
}

/** Shades, tests and stores one covered pixel. */
static void draw_pixel(const Triangle *t, int32_t column, int32_t row, float depth) {
    MoTechGpuColor fragment = t->fragment;
    if (!t->constant) {
        double x = column + 0.5;
        double y = row + 0.5;
        float in[ATTRIBUTES];
        attributes_at(t, x, y, in);
        if (!shade(t, in, x, y, &fragment)) {
            return;
        }
    }
    size_t at = (size_t)row * (size_t)t->job->color->width + (size_t)column;
    if (depth_test(t->job, at, depth)) {
        store(t, at, fragment);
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

/** Draws the pixels of a row whose centers the triangle covers. */
static void draw_row(const Triangle *t, int32_t row, int32_t first, int32_t last) {
    double y = row + 0.5;
    for (int32_t column = first; column < last; column++) {
        double depth = 0.0;
        bool covered = true;
        for (size_t k = 0; k < CORNERS && covered; k++) {
            double at = edge_at(&t->edge[k], column + 0.5, y);
            bool on_edge = at == 0.0 && t->edge[k].owns;
            covered = at > 0.0 || on_edge;
            depth += at * t->inv_area * t->corner[k].depth;
        }
        if (covered) {
            draw_pixel(t, column, row, (float)depth);
        }
    }
}

/** Shades a triangle of one value once. */
static void shade_constant(Triangle *t) {
    const Corner *c = t->corner;
    t->constant = same_attributes(&c[0], &c[1]) && same_attributes(&c[0], &c[2]);
    t->visible = true;
    if (t->constant) {
        float in[ATTRIBUTES];
        for (size_t i = 0; i < ATTRIBUTES; i++) {
            in[i] = (float)(c[0].attr[i] / c[0].inv_w);
        }
        t->visible = shade(t, in, 0.0, 0.0, &t->fragment);
    }
}

/** Draws one placed triangle. */
static void draw_triangle(Triangle *t) {
    Corner *c = t->corner;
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
    t->inv_area = 1.0 / fabs(area);
    for (size_t k = 0; k < CORNERS; k++) {
        t->edge[k] = edge_between(&c[(k + 1) % CORNERS], &c[(k + 2) % CORNERS]);
    }
    shade_constant(t);
    if (!t->visible) {
        return;
    }
    MoTechGpuRect box = scissored(t->job->color, t->job->pipeline->scissor);
    int32_t left = to_pixel(fmin(c[0].x, fmin(c[1].x, c[2].x)), box.x, box.width);
    int32_t right = to_pixel(fmax(c[0].x, fmax(c[1].x, c[2].x)) + 1.0, box.x, box.width);
    int32_t top = to_pixel(fmin(c[0].y, fmin(c[1].y, c[2].y)), box.y, box.height);
    int32_t bottom = to_pixel(fmax(c[0].y, fmax(c[1].y, c[2].y)) + 1.0, box.y, box.height);
    for (int32_t row = top; row < bottom; row++) {
        draw_row(t, row, left, right);
    }
}

void motech_gpu_raster(const MoTechGpuRaster *job) {
    uint32_t write = 0;
    for (uint32_t channel = 0; channel < CHANNELS; channel++) {
        if (((job->pipeline->color_mask >> channel) & 1u) != 0) {
            write |= CHANNEL_MAX << (channel * GREEN_SHIFT);
        }
    }
    for (uint32_t i = 0; i < job->vertex_count; i += MOTECH_GPU_TRIANGLE_VERTICES) {
        Triangle t = {.job = job, .write = write};
        for (size_t k = 0; k < CORNERS; k++) {
            t.corner[k] = place(job, &job->vertices[i + k]);
        }
        draw_triangle(&t);
    }
}

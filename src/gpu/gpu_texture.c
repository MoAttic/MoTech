#include <math.h>
#include <string.h>

#include "raster.h"

/**
 * @module The textures of the software GPU device: level, wrap and filter of neighbor pixels at
 * once. A lane MUST NOT depend on the other lanes that are sampled with it.
 */

constexpr float COORD_LIMIT = 16777216.0f; /* texels, which keeps float to int safe */
constexpr float MIN_Q = 1.0e-12f;
constexpr float MIN_SPREAD = 1.0e-8f; /* squared texels per pixel */
constexpr uint32_t NEAR_FLOATS = 8;   /* beside a guess, more than its rounding */
constexpr double STEADY = 16.0;       /* the most by which a steady plane varies */
constexpr double ROUNDING = 0x1p-20;  /* of a step, for each unit of a coordinate */
constexpr double SLACK = 0x1p-8;      /* of a squared step */

/* The levels of a texture. */

/** Limits an index to the range from low to high. */
static int32_t clamp_index(int32_t i, int32_t low, int32_t high) {
    if (i < low) {
        return low;
    }
    return i > high ? high : i;
}

/** The axis of a level under a wrap that keeps to a region. The limits move to the level, and those
 * of a clamp to the scale of a copy. */
static Axis region_axis(const MoTechGpuSampler *s, bool vertical, uint32_t level, int32_t side) {
    uint32_t wrap = vertical ? s->wrap_v : s->wrap_u;
    uint32_t least = (uint32_t)(vertical ? s->min_v : s->min_u) >> level;
    uint32_t most = (uint32_t)(vertical ? s->max_v : s->max_u) >> level;
    if (wrap == MOTECH_GPU_WRAP_REGION_REPEAT) {
        return (Axis){.keeps = least, .gains = most, .high = side - 1, .side = side};
    }
    float low = (float)(int32_t)least * s->uv_scale;
    float high = ((float)(int32_t)most + 1.0f) * s->uv_scale;
    int32_t first = (int32_t)(low < COORD_LIMIT ? low : COORD_LIMIT);
    int32_t last = (int32_t)(high < COORD_LIMIT ? high : COORD_LIMIT) - 1;
    return (Axis){.keeps = ALL_BITS,
                  .low = clamp_index(first, 0, side - 1),
                  .high = clamp_index(last, 0, side - 1),
                  .side = side};
}

/** What maps an index into an axis of a level. */
static Axis axis_of(const MoTechGpuSampler *s, bool vertical, uint32_t level, int32_t side) {
    uint32_t wrap = vertical ? s->wrap_v : s->wrap_u;
    if (wrap == MOTECH_GPU_WRAP_REGION_CLAMP || wrap == MOTECH_GPU_WRAP_REGION_REPEAT) {
        return region_axis(s, vertical, level, side);
    }
    Axis axis = {.keeps = ALL_BITS, .high = side - 1, .side = side};
    uint32_t most = (uint32_t)side - 1;
    if (wrap == MOTECH_GPU_WRAP_REPEAT && ((uint32_t)side & most) != 0) {
        axis.divides = true;
        axis.low = INT32_MIN;
        axis.high = INT32_MAX;
    } else if (wrap == MOTECH_GPU_WRAP_REPEAT) {
        axis.keeps = most;
    }
    return axis;
}

/** The bits of a positive float, which grow with it. */
static uint32_t float_bits(float v) {
    uint32_t bits = 0;
    memcpy(&bits, &v, sizeof bits);
    return bits;
}

/** The positive float of some bits. */
static float float_of(uint32_t bits) {
    float v = 0.0f;
    memcpy(&v, &bits, sizeof v);
    return v;
}

/** True when a spread reads a level or one past it. */
static bool reaches(const MoTechGpuSampler *s, float spread, uint32_t level) {
    return floorf(0.5f * log2f(spread) + s->lod_bias + 0.5f) >= (float)level;
}

/** Finds the least spread that reads a level. The level never falls while the spread grows, so the
 * search halves the floats that are left, after a look right beside a guess. */
static float level_start(const MoTechGpuSampler *s, uint32_t level) {
    uint32_t low = float_bits(MIN_SPREAD);
    uint32_t high = float_bits(INFINITY);
    float guess = exp2f(2.0f * ((float)level - 0.5f - s->lod_bias));
    uint32_t about = float_bits(guess > MIN_SPREAD ? guess : MIN_SPREAD);
    const uint32_t beside[2] = {about - NEAR_FLOATS, about + NEAR_FLOATS};
    for (size_t i = 0; low < high; i++) {
        uint32_t middle = low + (high - low) / 2;
        uint32_t at = i < 2 ? beside[i] : middle;
        at = at >= low && at < high ? at : middle;
        if (reaches(s, float_of(at), level)) {
            high = at;
        } else {
            low = at + 1;
        }
    }
    return float_of(high);
}

Texture motech_gpu_texture(const MoTechGpuSurface *s, const MoTechGpuSampler *sampler) {
    Texture texture = {.sampler = sampler, .level_count = sampler->mip_linear ? s->levels : 1};
    const uint32_t *pixels = s->color;
    int32_t width = s->width;
    int32_t height = s->height;
    for (uint32_t i = 0; i < texture.level_count && i < MOST_LEVELS; i++) {
        texture.levels[i] =
            (Level){pixels, axis_of(sampler, false, i, width), axis_of(sampler, true, i, height)};
        texture.starts[i] = i > 0 ? level_start(sampler, i) : 0.0f;
        pixels += (size_t)width * (size_t)height;
        width = motech_gpu_level_side(width, 1);
        height = motech_gpu_level_side(height, 1);
    }
    return texture;
}

uint32_t motech_gpu_flat_level(const Texture *r) {
    uint32_t level = 0;
    while (level + 1 < r->level_count && MIN_SPREAD >= r->starts[level + 1]) {
        level++;
    }
    return level;
}

/* The level of a whole triangle. */

/*
 * A coordinate is u / w, where u and w are planes. Its step to a neighbor is the cross product of
 * both planes with their gains, over w here times w at the neighbor. The cross product is a plane
 * too, so its least and its largest value lie at corners. That bounds the steps of all pixels. The
 * pixels compute theirs from floats, so the bounds are moved apart by more than that can round.
 * When no level starts between the bounds, all pixels pick the same one.
 */

/** The least and the largest value of something. */
typedef struct Bounds {
    double least, most;
} Bounds;

/** The bounds of a plane over the pixels of a triangle and their neighbors. */
static Bounds bounds_of(const Plane *p) {
    double beside = fabs(p->right) + fabs(p->down);
    return (Bounds){fmin(p->at[0], fmin(p->at[1], p->at[2])) - beside,
                    fmax(p->at[0], fmax(p->at[1], p->at[2])) + beside};
}

bool motech_gpu_steady(const Plane *plane) {
    Bounds b = bounds_of(plane);
    return b.least > 0.0 && b.most <= b.least * STEADY;
}

/** The bounds of the squared cross product of two planes with their gains, in texels. */
static Bounds cross_bounds(const Plane *u, const Plane *by, bool down, double side) {
    double gain = down ? u->down : u->right;
    double by_gain = down ? by->down : by->right;
    double a = gain * by->at[0] - by_gain * u->at[0];
    double b = gain * by->at[1] - by_gain * u->at[1];
    double c = gain * by->at[2] - by_gain * u->at[2];
    double low = fmin(a, fmin(b, c)) * side;
    double high = fmax(a, fmax(b, c)) * side;
    bool turns = low < 0.0 && high > 0.0;
    double least = turns ? 0.0 : fmin(low * low, high * high);
    return (Bounds){least, fmax(low * low, high * high)};
}

/** The largest size of a coordinate at the pixels of a triangle and their neighbors, in texels. */
static double size_of(const Plane *u, double least_by, double side) {
    Bounds b = bounds_of(u);
    return fmax(fabs(b.least), fabs(b.most)) / least_by * side;
}

uint32_t motech_gpu_one_level(const Texture *r, const Plane *u, const Plane *v, const Plane *by) {
    double width = r->levels[0].across.side;
    double height = r->levels[0].down.side;
    Bounds w = bounds_of(by);
    Bounds u_right = cross_bounds(u, by, false, width);
    Bounds v_right = cross_bounds(v, by, false, height);
    Bounds u_down = cross_bounds(u, by, true, width);
    Bounds v_down = cross_bounds(v, by, true, height);
    double least = fmax(u_right.least + v_right.least, u_down.least + v_down.least);
    double most = fmax(u_right.most + v_right.most, u_down.most + v_down.most);
    double wide = w.most * w.most;
    double narrow = w.least * w.least;
    double error = ROUNDING * (size_of(u, w.least, width) + size_of(v, w.least, height));
    least = least / (wide * wide) * (1.0 - SLACK) - error * error / SLACK;
    most = most / (narrow * narrow) * (1.0 + SLACK) + error * error * (1.0 + 1.0 / SLACK);
    uint32_t level = 0;
    while (level + 1 < r->level_count && least >= (double)r->starts[level + 1]) {
        level++;
    }
    bool last = level + 1 == r->level_count;
    return last || most < (double)r->starts[level + 1] ? level : MIXED_LEVELS;
}

/* Coordinates. */

/** The two coordinates of the lanes on a texture. */
typedef struct Coordinates {
    const float *u, *v;
} Coordinates;

/** Divides a coordinate by q. A q of nearly 0 counts as 1. */
static void divide(const float *restrict value, const float *restrict q, size_t count,
                   float *restrict out) {
    for (size_t i = 0; i < count; i++) {
        out[i] = value[i] / (fabsf(q[i]) > MIN_Q ? q[i] : 1.0f);
    }
}

/** Finds the coordinates of a texture in the attributes, divided into `room` when they need it. The
 * right neighbor of the last lane is one of them. */
static Coordinates coordinates(const Texture *r, const Lanes *lanes,
                               const float value[ATTRIBUTES][PLACES], float room[2][PLACES]) {
    if (!r->divided || lanes->plain_q) {
        return (Coordinates){value[r->u], value[r->v]};
    }
    size_t last = lanes->count;
    divide(value[r->u], value[AT_Q], last, room[0]);
    divide(value[r->v], value[AT_Q], last, room[1]);
    divide(value[r->u] + last, value[AT_Q] + last, 1, room[0] + last);
    divide(value[r->v] + last, value[AT_Q] + last, 1, room[1] + last);
    return (Coordinates){room[0], room[1]};
}

/** Computes the squared distance of each lane in texels of level 0 to its right and to its lower
 * neighbor and keeps the larger one, or the one that is a number. */
static void measure_spread(const Texture *r, Coordinates here, Coordinates below, size_t count,
                           float *restrict out) {
    const float width = (float)r->levels[0].across.side;
    const float height = (float)r->levels[0].down.side;
    const float *restrict u = here.u;
    const float *restrict v = here.v;
    const float *restrict low_u = below.u;
    const float *restrict low_v = below.v;
    for (size_t i = 0; i < count; i++) {
        float right_u = (u[i + 1] - u[i]) * width;
        float right_v = (v[i + 1] - v[i]) * height;
        float below_u = (low_u[i] - u[i]) * width;
        float below_v = (low_v[i] - v[i]) * height;
        float right = right_u * right_u + right_v * right_v;
        float down = below_u * below_u + below_v * below_v;
        right = right >= MIN_SPREAD ? right : MIN_SPREAD;
        down = down >= MIN_SPREAD ? down : MIN_SPREAD;
        out[i] = right > down ? right : down;
    }
}

/* Texels. */

/** Turns a coordinate of 0 to 1 into texels, limited so it fits an integer. */
static float to_texels(float coordinate, float side) {
    float at = coordinate * side;
    float above = at > -COORD_LIMIT ? at : -COORD_LIMIT;
    return above < COORD_LIMIT ? above : COORD_LIMIT;
}

/** Rounds a limited value down to an index. */
static int32_t floor_index(float at) {
    int32_t whole = (int32_t)at;
    return (float)whole > at ? whole - 1 : whole;
}

/** Maps an index into an axis that needs no division. */
static int32_t wrap_index(int32_t i, const Axis *axis) {
    int32_t at = (int32_t)(((uint32_t)i & axis->keeps) | axis->gains);
    int32_t left = at < axis->high ? at : axis->high;
    return at < axis->low ? axis->low : left;
}

/** Repeats the indexes of the lanes on a side that is no power of two. */
static void repeat_indexes(int32_t side, size_t count, int32_t *restrict index) {
    for (size_t i = 0; i < count; i++) {
        int32_t rest = index[i] % side;
        index[i] = rest < 0 ? rest + side : rest;
    }
}

/** Finds the texels of the lanes along an axis. */
static void place_texels(const Axis *axis, const float *restrict at, bool linear, size_t count,
                         Pairs *restrict out) {
    const Axis a = *axis;
    const float half = linear ? 0.5f : 0.0f;
    const float side = (float)a.side;
    int32_t *restrict first = out->first;
    int32_t *restrict second = out->second;
    float *restrict share = out->share;
    for (size_t i = 0; i < count; i++) {
        float texel = to_texels(at[i], side) - half;
        int32_t whole = floor_index(texel);
        share[i] = texel - (float)whole;
        first[i] = wrap_index(whole, &a);
        second[i] = wrap_index(whole + 1, &a);
    }
    if (a.divides) {
        repeat_indexes(a.side, count, first);
        repeat_indexes(a.side, count, second);
    }
}

/** Reads the texels of the lanes that take them from one level, or of all lanes when they are not
 * mixed. A nearest sample reads the top left one alone. */
static void fetch(const Texture *r, uint32_t from, bool mixed, Coordinates at, Lanes *lanes) {
    const size_t count = lanes->count;
    Sampling *s = &lanes->sampling;
    const Level *level = &r->levels[from];
    const uint32_t *pixels = level->pixels;
    const size_t width = (size_t)level->across.side;
    const bool linear = r->sampler->linear != 0;
    place_texels(&level->across, at.u, linear, count, &s->across);
    place_texels(&level->down, at.v, linear, count, &s->down);
    for (size_t i = 0; i < count; i++) {
        if (mixed && s->level[i] != from) {
            continue;
        }
        const uint32_t *top = pixels + (size_t)s->down.first[i] * width;
        s->top_left[i] = top[s->across.first[i]];
        if (linear) {
            const uint32_t *low = pixels + (size_t)s->down.second[i] * width;
            s->top_right[i] = top[s->across.second[i]];
            s->low_left[i] = low[s->across.first[i]];
            s->low_right[i] = low[s->across.second[i]];
            s->right[i] = s->across.share[i];
            s->lower[i] = s->down.share[i];
        }
    }
}

/** Levels from the least to the most. */
typedef struct Range {
    uint32_t least, most;
} Range;

/** Picks the level of each lane and finds the range of those that are drawn. */
static Range pick_levels(const Texture *r, const Lanes *lanes, uint32_t *restrict level) {
    const size_t count = lanes->count;
    const float *restrict spread = lanes->sampling.spread;
    const uint32_t *restrict hit = lanes->hit;
    uint32_t past = ALL_BITS;
    for (size_t i = 0; i < count; i++) {
        level[i] = 0;
    }
    for (uint32_t next = 1; next < r->level_count && past != 0; next++) {
        const float start = r->starts[next];
        past = 0;
        for (size_t i = 0; i < count; i++) {
            uint32_t one = spread[i] >= start ? 1 : 0;
            level[i] += one;
            past |= one;
        }
    }
    int32_t least = INT32_MAX;
    int32_t most = 0;
    for (size_t i = 0; i < count; i++) {
        int32_t low = (int32_t)((level[i] | ~hit[i]) & (uint32_t)INT32_MAX);
        int32_t high = (int32_t)(level[i] & hit[i]);
        least = low < least ? low : least;
        most = high > most ? high : most;
    }
    return (Range){(uint32_t)least, (uint32_t)most};
}

/** Turns one channel of the nearest texels into a color. */
static void nearest_channel(const Sampling *restrict s, uint32_t shift, size_t count,
                            float *restrict out) {
    const uint32_t *restrict texel = s->top_left;
    for (size_t i = 0; i < count; i++) {
        out[i] = motech_gpu_channel(texel[i], shift);
    }
}

/** Mixes one channel of the four texels around each lane. */
static void linear_channel(const Sampling *restrict s, uint32_t shift, size_t count,
                           float *restrict out) {
    const uint32_t *restrict top_left = s->top_left;
    const uint32_t *restrict top_right = s->top_right;
    const uint32_t *restrict low_left = s->low_left;
    const uint32_t *restrict low_right = s->low_right;
    const float *restrict across = s->right;
    const float *restrict down = s->lower;
    for (size_t i = 0; i < count; i++) {
        float top = motech_gpu_blend(motech_gpu_channel(top_left[i], shift),
                                     motech_gpu_channel(top_right[i], shift), across[i]);
        float low = motech_gpu_blend(motech_gpu_channel(low_left[i], shift),
                                     motech_gpu_channel(low_right[i], shift), across[i]);
        out[i] = motech_gpu_blend(top, low, down[i]);
    }
}

void motech_gpu_sample(const Texture *r, Lanes *lanes, uint32_t level, Colors *out) {
    Sampling *s = &lanes->sampling;
    const size_t count = lanes->count;
    const bool mixed = level == MIXED_LEVELS;
    Range range = {level, level};
    Coordinates here = coordinates(r, lanes, lanes->value, s->here);
    if (mixed) {
        Coordinates below = coordinates(r, lanes, lanes->below, s->below);
        measure_spread(r, here, below, count, s->spread);
        range = pick_levels(r, lanes, s->level);
    }
    for (uint32_t next = range.least; next <= range.most; next++) {
        fetch(r, next, mixed, here, lanes);
    }
    for (size_t k = 0; k < CHANNELS; k++) {
        uint32_t shift = (uint32_t)k * CHANNEL_BITS;
        if (r->sampler->linear) {
            linear_channel(s, shift, count, out->channel[k]);
        } else {
            nearest_channel(s, shift, count, out->channel[k]);
        }
    }
}

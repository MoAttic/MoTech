#include <math.h>

#include "raster.h"

/**
 * @module The colors of the software GPU device: texture, fog, alpha test and blend of neighbor
 * pixels at once. A lane MUST NOT depend on the other lanes that are computed with it.
 */

constexpr uint32_t CHANNEL_MAX = 0xffu;
constexpr float CHANNEL_MAX_F = 255.0f;
constexpr uint32_t CHANNEL_BITS = 8;
constexpr float COORD_LIMIT = 16777216.0f; /* texels, which keeps float to int safe */
constexpr float MIN_Q = 1.0e-12f;
constexpr float MIN_SPREAD = 1.0e-8f; /* squared texels per pixel */

/* Colors. */

/** One channel of a pixel from 0 to 1. */
static float channel_of(uint32_t pixel, uint32_t shift) {
    return (float)(int32_t)((pixel >> shift) & CHANNEL_MAX) / CHANNEL_MAX_F;
}

/** Rounds a channel to a byte. */
static uint32_t to_byte(float v) {
    return (uint32_t)(int32_t)(motech_gpu_unit(v) * CHANNEL_MAX_F + 0.5f);
}

/** Mixes from a at 0 to b at 1. */
static float mix(float a, float b, float amount) {
    return a + (b - a) * amount;
}

/** Where a channel starts in a pixel. */
static uint32_t shift_of(size_t channel) {
    return (uint32_t)channel * CHANNEL_BITS;
}

MoTechGpuColor motech_gpu_unpack(uint32_t pixel) {
    return (MoTechGpuColor){channel_of(pixel, shift_of(0)), channel_of(pixel, shift_of(1)),
                            channel_of(pixel, shift_of(2)), channel_of(pixel, shift_of(OPACITY))};
}

uint32_t motech_gpu_pack(MoTechGpuColor c) {
    return to_byte(c.r) << shift_of(0) | to_byte(c.g) << shift_of(1) | to_byte(c.b) << shift_of(2) |
           to_byte(c.a) << shift_of(OPACITY);
}

MoTechGpuColor motech_gpu_mix(MoTechGpuColor a, MoTechGpuColor b, float amount) {
    return (MoTechGpuColor){mix(a.r, b.r, amount), mix(a.g, b.g, amount), mix(a.b, b.b, amount),
                            mix(a.a, b.a, amount)};
}

/** True when a lane is in a mask. */
static bool in_mask(uint32_t mask, size_t lane) {
    return ((mask >> lane) & 1u) != 0;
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

/** The bit of an attribute in a mask. */
static uint32_t bit_of(size_t attribute) {
    return (uint32_t)1 << attribute;
}

void motech_gpu_shade_begin(Draw *d) {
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

/** Neighbors on a texture. */
typedef struct Coordinates {
    float u[PLACES], v[PLACES];
} Coordinates;

/** Reads the coordinates of a texture. A q of nearly 0 counts as 1. */
static void coordinates(const Texture *r, const Places *at, Coordinates *out) {
    float q[PLACES];
    for (size_t i = 0; i < PLACES; i++) {
        float own = at->value[AT_Q][i];
        q[i] = r->divided && fabsf(own) > MIN_Q ? own : 1.0f;
    }
    for (size_t i = 0; i < PLACES; i++) {
        out->u[i] = at->value[r->u][i] / q[i];
        out->v[i] = at->value[r->v][i] / q[i];
    }
}

/** The larger of two values, or the one that is a number. */
static float larger(float a, float b) {
    return a > b || isnan(b) ? a : b;
}

/** The squared distance of each lane in texels of level 0 to its right and lower neighbors, the
 * larger of the two. */
static void spread_of(const Texture *r, const Coordinates *here, const Coordinates *below,
                      float out[LANES]) {
    float width = (float)r->levels[0].width;
    float height = (float)r->levels[0].height;
    for (size_t i = 0; i < LANES; i++) {
        float right_u = (here->u[i + 1] - here->u[i]) * width;
        float right_v = (here->v[i + 1] - here->v[i]) * height;
        float below_u = (below->u[i] - here->u[i]) * width;
        float below_v = (below->v[i] - here->v[i]) * height;
        float step =
            larger(right_u * right_u + right_v * right_v, below_u * below_u + below_v * below_v);
        out[i] = larger(MIN_SPREAD, step);
    }
}

/** The level for a squared distance in texels. */
static uint32_t level_for(const Texture *r, float spread) {
    float level = floorf(0.5f * log2f(spread) + r->sampler->lod_bias + 0.5f);
    float last = (float)(r->level_count - 1);
    if (!(level > 0.0f)) {
        return 0;
    }
    return (uint32_t)(level < last ? level : last);
}

/** The four texels around each lane and the shares of the right and the lower ones. */
typedef struct Texels {
    uint32_t top_left[LANES], top_right[LANES], low_left[LANES], low_right[LANES];
    float across[LANES], down[LANES];
} Texels;

/** Turns a coordinate of 0 to 1 into texels, limited so it fits an integer. */
static float to_texels(float coordinate, int32_t side) {
    float at = coordinate * (float)side;
    if (!(at > -COORD_LIMIT)) {
        return -COORD_LIMIT;
    }
    return at < COORD_LIMIT ? at : COORD_LIMIT;
}

/** Finds the row of texels that an index reads. */
static const uint32_t *texel_row(const MoTechGpuSampler *s, const Level *level, int32_t y) {
    int32_t row = wrap_index(y, level->height, s->wrap_v, level->down);
    return level->pixels + (size_t)row * (size_t)level->width;
}

/** Reads the texels of one lane. A nearest sample reads the top left one alone. */
static void fetch(const MoTechGpuSampler *s, const Level *level, const Coordinates *at, size_t lane,
                  Texels *out) {
    float half = s->linear ? 0.5f : 0.0f;
    float x = to_texels(at->u[lane], level->width) - half;
    float y = to_texels(at->v[lane], level->height) - half;
    int32_t x0 = floor_index(x);
    int32_t y0 = floor_index(y);
    int32_t left = wrap_index(x0, level->width, s->wrap_u, level->across);
    const uint32_t *top = texel_row(s, level, y0);
    out->top_left[lane] = top[left];
    if (s->linear) {
        int32_t right = wrap_index(x0 + 1, level->width, s->wrap_u, level->across);
        const uint32_t *low = texel_row(s, level, y0 + 1);
        out->top_right[lane] = top[right];
        out->low_left[lane] = low[left];
        out->low_right[lane] = low[right];
        out->across[lane] = x - (float)x0;
        out->down[lane] = y - (float)y0;
    }
}

/** Turns the texels of the lanes into colors. */
static void filter(const Texels *t, bool linear, Colors *out) {
    for (size_t c = 0; c < CHANNELS; c++) {
        uint32_t shift = shift_of(c);
        float *channel = out->channel[c];
        for (size_t i = 0; !linear && i < LANES; i++) {
            channel[i] = channel_of(t->top_left[i], shift);
        }
        for (size_t i = 0; linear && i < LANES; i++) {
            float top = mix(channel_of(t->top_left[i], shift), channel_of(t->top_right[i], shift),
                            t->across[i]);
            float low = mix(channel_of(t->low_left[i], shift), channel_of(t->low_right[i], shift),
                            t->across[i]);
            channel[i] = mix(top, low, t->down[i]);
        }
    }
}

/** Samples a texture for the lanes of a mask, each from the level its own step picks. */
static void sample(const Texture *r, const Lanes *lanes, bool flat, uint32_t mask, Colors *out) {
    Coordinates here;
    float spread[LANES];
    Texels texels = {.top_left = {0}};
    coordinates(r, &lanes->here, &here);
    for (size_t i = 0; i < LANES; i++) {
        spread[i] = MIN_SPREAD;
    }
    if (r->level_count > 1 && !flat) {
        Coordinates below;
        coordinates(r, &lanes->below, &below);
        spread_of(r, &here, &below, spread);
    }
    for (size_t i = 0; i < LANES; i++) {
        if (in_mask(mask, i)) {
            uint32_t level = r->level_count > 1 ? level_for(r, spread[i]) : 0;
            fetch(r->sampler, &r->levels[level], &here, i, &texels);
        }
    }
    filter(&texels, r->sampler->linear != 0, out);
}

/* Shading. */

/** Applies the texture function to the red, green and blue of the texels and the vertex colors. */
static void combine_colors(const MoTechGpuPipeline *p, const Places *in, Colors *c) {
    uint32_t function = p->sampler.function;
    bool lifts = function == MOTECH_GPU_TEX_HIGHLIGHT || function == MOTECH_GPU_TEX_HIGHLIGHT2;
    for (size_t k = 0; k < COLORS; k++) {
        float *channel = c->channel[k];
        const float *tint = in->value[AT_R + k];
        for (size_t i = 0; function != MOTECH_GPU_TEX_DECAL && i < LANES; i++) {
            channel[i] = channel[i] * tint[i];
        }
        for (size_t i = 0; lifts && i < LANES; i++) {
            channel[i] = channel[i] + in->value[AT_A][i] * p->one;
        }
    }
}

/** Applies the texture function to the alpha of the texels and of the vertices. */
static void combine_alpha(const MoTechGpuPipeline *p, const float in[PLACES], float alpha[LANES]) {
    uint32_t function = p->sampler.function;
    bool scales = function != MOTECH_GPU_TEX_DECAL && function != MOTECH_GPU_TEX_HIGHLIGHT2;
    for (size_t i = 0; i < LANES; i++) {
        alpha[i] = alpha[i] / p->one;
    }
    if (!p->sampler.alpha_from_texture) {
        for (size_t i = 0; i < LANES; i++) {
            alpha[i] = in[i];
        }
    } else if (function == MOTECH_GPU_TEX_HIGHLIGHT) {
        for (size_t i = 0; i < LANES; i++) {
            alpha[i] = alpha[i] + in[i];
        }
    } else if (scales) {
        for (size_t i = 0; i < LANES; i++) {
            alpha[i] = alpha[i] * in[i];
        }
    }
}

/** The colors of the vertices alone. */
static void plain_colors(const MoTechGpuPipeline *p, const Places *in, Colors *out) {
    for (size_t k = 0; k < COLORS; k++) {
        for (size_t i = 0; i < LANES; i++) {
            out->channel[k][i] = in->value[AT_R + k][i] * p->one;
        }
    }
    for (size_t i = 0; i < LANES; i++) {
        out->channel[OPACITY][i] = in->value[AT_A][i];
    }
}

/** Takes the lanes out of a mask whose alpha fails the test. */
static uint32_t test_alpha(const MoTechGpuPipeline *p, const float alpha[LANES], uint32_t mask) {
    uint32_t left = 0;
    for (size_t i = 0; i < LANES; i++) {
        bool good = motech_gpu_passes(p->alpha_compare, alpha[i], p->alpha_reference);
        left |= (uint32_t)good << i;
    }
    return mask & left;
}

/** Scales the colors for the blend and limits every channel to 0 to 1. */
static void finish(const MoTechGpuPipeline *p, Colors *c) {
    float scale = p->blend.enabled ? p->blend.source_scale : 1.0f;
    for (size_t k = 0; k < COLORS; k++) {
        for (size_t i = 0; i < LANES; i++) {
            c->channel[k][i] = motech_gpu_unit(c->channel[k][i] * scale);
        }
    }
    for (size_t i = 0; i < LANES; i++) {
        float alpha = motech_gpu_unit(c->channel[OPACITY][i]);
        c->channel[OPACITY][i] = p->force_alpha ? 1.0f : alpha;
    }
}

uint32_t motech_gpu_shade(const Draw *d, const Lanes *lanes, bool flat, uint32_t mask,
                          Colors *out) {
    const MoTechGpuPipeline *p = d->job->pipeline;
    const Places *in = &lanes->here;
    Colors c; /* apart from `in`, so a compiler knows that a store changes no input */
    if (d->albedo.sampler) {
        sample(&d->albedo, lanes, flat, mask, &c);
        combine_colors(p, in, &c);
        combine_alpha(p, in->value[AT_A], c.channel[OPACITY]);
    } else {
        plain_colors(p, in, &c);
    }
    if (d->lightmap.sampler) {
        Colors light;
        sample(&d->lightmap, lanes, flat, mask, &light);
        for (size_t k = 0; k < COLORS; k++) {
            for (size_t i = 0; i < LANES; i++) {
                c.channel[k][i] *= light.channel[k][i];
            }
        }
    }
    for (size_t k = 0; p->fog && k < COLORS; k++) {
        for (size_t i = 0; i < LANES; i++) {
            float amount = motech_gpu_unit(in->value[AT_FOG][i]);
            c.channel[k][i] = mix(p->fog_color[k], c.channel[k][i], amount);
        }
    }
    if (p->alpha_test) {
        mask = test_alpha(p, c.channel[OPACITY], mask);
    }
    finish(p, &c);
    *out = c;
    return mask;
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

/** Multiplies colors by the weight of their blend term. */
static void weight_colors(const MoTechGpuBlend *b, uint32_t factor, const Colors *source,
                          const Colors *pixel, Colors *term) {
    float constant = motech_gpu_unit(b->constant);
    float weight[LANES];
    for (size_t i = 0; i < LANES; i++) {
        weight[i] = scalar_weight(factor, source->channel[OPACITY][i], pixel->channel[OPACITY][i],
                                  constant);
    }
    for (size_t k = 0; k < COLORS; k++) {
        const float *by =
            factor == MOTECH_GPU_FACTOR_DESTINATION_COLOR ? pixel->channel[k] : weight;
        for (size_t i = 0; i < LANES; i++) {
            term->channel[k][i] *= by[i];
        }
    }
}

/** Blends colors over stored pixels and keeps the alpha of the colors. */
static void blend(const MoTechGpuBlend *b, const uint32_t pixels[LANES], Colors *colors) {
    Colors pixel;
    for (size_t k = 0; k < CHANNELS; k++) {
        for (size_t i = 0; i < LANES; i++) {
            pixel.channel[k][i] = channel_of(pixels[i], shift_of(k));
        }
    }
    Colors from = *colors;
    Colors onto = pixel;
    weight_colors(b, b->source, colors, &pixel, &from);
    weight_colors(b, b->destination, colors, &pixel, &onto);
    float taken = b->equation == MOTECH_GPU_BLEND_REVERSE_SUBTRACT ? -1.0f : 1.0f;
    float kept = b->equation == MOTECH_GPU_BLEND_SUBTRACT ? -1.0f : 1.0f;
    for (size_t k = 0; k < COLORS; k++) {
        for (size_t i = 0; i < LANES; i++) {
            colors->channel[k][i] = from.channel[k][i] * taken + onto.channel[k][i] * kept;
        }
    }
}

void motech_gpu_store(const Draw *d, const float depth[LANES], const Colors *colors, size_t at,
                      uint32_t mask) {
    const MoTechGpuRaster *job = d->job;
    uint32_t pixels[LANES] = {0};
    uint32_t packed[LANES] = {0};
    Colors stored = *colors;
    for (size_t i = 0; i < LANES; i++) {
        if (in_mask(mask, i)) {
            pixels[i] = job->color->color[at + i];
        }
    }
    if (job->pipeline->blend.enabled) {
        blend(&job->pipeline->blend, pixels, &stored);
    }
    for (size_t k = 0; k < CHANNELS; k++) {
        for (size_t i = 0; i < LANES; i++) {
            packed[i] |= to_byte(stored.channel[k][i]) << shift_of(k);
        }
    }
    for (size_t i = 0; i < LANES; i++) {
        if (!in_mask(mask, i)) {
            continue;
        }
        job->color->color[at + i] = (pixels[i] & ~d->write) | (packed[i] & d->write);
        if (job->pipeline->depth_write) {
            job->depth->depth[at + i] = depth[i];
        }
    }
}

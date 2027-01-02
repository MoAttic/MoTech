#include <math.h>

#include "raster.h"

/**
 * @module The colors of the software GPU device: texture function, fog, alpha test and blend of
 * neighbor pixels at once. A lane MUST NOT depend on the other lanes that are computed with it.
 */

constexpr float CHANNEL_MAX_F = 255.0f;
constexpr float DEPTH_MAX_F = 65535.0f;      /* of a depth that is shown as a color */
constexpr float DEPTH_MARGIN = 1.0f / 16.0f; /* keeps a whole number whole, as in the shader */

/* Colors. */

/** Rounds a channel to a byte. */
static uint32_t to_byte(float v) {
    return (uint32_t)(int32_t)(motech_gpu_unit(v) * CHANNEL_MAX_F + 0.5f);
}

/** Where a channel starts in a pixel. */
static uint32_t shift_of(size_t channel) {
    return (uint32_t)channel * CHANNEL_BITS;
}

MoTechGpuColor motech_gpu_unpack(uint32_t pixel) {
    return (MoTechGpuColor){
        motech_gpu_channel(pixel, shift_of(0)), motech_gpu_channel(pixel, shift_of(1)),
        motech_gpu_channel(pixel, shift_of(2)), motech_gpu_channel(pixel, shift_of(OPACITY))};
}

uint32_t motech_gpu_pack(MoTechGpuColor c) {
    return to_byte(c.r) << shift_of(0) | to_byte(c.g) << shift_of(1) | to_byte(c.b) << shift_of(2) |
           to_byte(c.a) << shift_of(OPACITY);
}

/** The color that stands for a depth, for a lane too. */
static inline uint32_t depth_pixel(float depth) {
    float value = motech_gpu_unit(depth) * DEPTH_MAX_F + DEPTH_MARGIN;
    return CHANNEL_MAX << (OPACITY * CHANNEL_BITS) | (uint32_t)(int32_t)value;
}

uint32_t motech_gpu_depth_color(float depth) {
    return depth_pixel(depth);
}

MoTechGpuColor motech_gpu_mix(MoTechGpuColor a, MoTechGpuColor b, float amount) {
    return (MoTechGpuColor){motech_gpu_blend(a.r, b.r, amount), motech_gpu_blend(a.g, b.g, amount),
                            motech_gpu_blend(a.b, b.b, amount), motech_gpu_blend(a.a, b.a, amount)};
}

/* Draws. */

/** The bit of an attribute in a mask. */
static uint32_t bit_of(size_t attribute) {
    return (uint32_t)1 << attribute;
}

/** Compares a value with a reference. */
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

/** All bits when a pair of values passes a comparison, or none. */
static uint32_t pass_bits(uint32_t compare, float value, float reference) {
    return passes(compare, value, reference) ? ALL_BITS : 0;
}

/** The results of a comparison that pass, found by comparing one pair of each kind. */
static Order order_of(uint32_t compare) {
    return (Order){.less = pass_bits(compare, 0.0f, 1.0f),
                   .equal = pass_bits(compare, 0.0f, 0.0f),
                   .more = pass_bits(compare, 1.0f, 0.0f),
                   .unordered = pass_bits(compare, NAN, 0.0f)};
}

void motech_gpu_shade_begin(Draw *d) {
    const MoTechGpuPipeline *p = d->job->pipeline;
    d->depth_order = order_of(p->depth_test ? p->depth_compare : MOTECH_GPU_COMPARE_ALWAYS);
    d->alpha_order = order_of(p->alpha_test ? p->alpha_compare : MOTECH_GPU_COMPARE_ALWAYS);
    d->used = bit_of(AT_R) | bit_of(AT_G) | bit_of(AT_B) | bit_of(AT_A);
    if (p->fog) {
        d->used |= bit_of(AT_FOG);
    }
    if (d->job->texture) {
        d->albedo = motech_gpu_texture(d->job->texture, &p->sampler);
        d->albedo.u = AT_S;
        d->albedo.v = AT_T;
        d->albedo.divided = true;
        uint32_t read = bit_of(AT_S) | bit_of(AT_T) | bit_of(AT_Q);
        d->used |= read;
        d->stepped |= d->albedo.level_count > 1 ? read : 0;
    }
    if (d->job->lightmap) {
        d->lightmap = motech_gpu_texture(d->job->lightmap, &p->lightmap);
        d->lightmap.u = AT_U2;
        d->lightmap.v = AT_V2;
        uint32_t read = bit_of(AT_U2) | bit_of(AT_V2);
        d->used |= read;
        d->stepped |= d->lightmap.level_count > 1 ? read : 0;
    }
}

/* Shading. */

/** Writes the lanes times one value. */
static void scale(const float *restrict a, float by, size_t count, float *restrict out) {
    for (size_t i = 0; i < count; i++) {
        out[i] = a[i] * by;
    }
}

/** Writes one value into the lanes. */
static void fill(float value, size_t count, float *restrict out) {
    for (size_t i = 0; i < count; i++) {
        out[i] = value;
    }
}

/** Multiplies the lanes of a color with those of another one. */
static void tint(const float *restrict by, size_t count, float *restrict color) {
    for (size_t i = 0; i < count; i++) {
        color[i] = color[i] * by[i];
    }
}

/** Tints a color and lifts it by the alpha of the vertices. */
static void highlight(const float *restrict by, const float *restrict alpha, float one,
                      size_t count, float *restrict color) {
    for (size_t i = 0; i < count; i++) {
        color[i] = color[i] * by[i] + alpha[i] * one;
    }
}

/** Applies the texture function to the red, green and blue of the texels and the vertex colors. */
static void combine_colors(const MoTechGpuPipeline *p, Lanes *lanes) {
    uint32_t function = p->sampler.function;
    bool lifts = function == MOTECH_GPU_TEX_HIGHLIGHT || function == MOTECH_GPU_TEX_HIGHLIGHT2;
    for (size_t k = 0; function != MOTECH_GPU_TEX_DECAL && k < COLORS; k++) {
        const float *by = lanes->value[AT_R + k];
        float *color = lanes->colors.channel[k];
        if (lifts) {
            highlight(by, lanes->value[AT_A], p->one, lanes->count, color);
        } else {
            tint(by, lanes->count, color);
        }
    }
}

/** Applies the texture function to the alpha of the texels and of the vertices. */
static void combine_alpha(const MoTechGpuPipeline *p, Lanes *lanes) {
    const size_t count = lanes->count;
    const float one = p->one;
    const float *restrict in = lanes->value[AT_A];
    float *restrict alpha = lanes->colors.channel[OPACITY];
    if (!p->sampler.alpha_from_texture) {
        scale(in, 1.0f, count, alpha);
        return;
    }
    switch (p->sampler.function) {
    case MOTECH_GPU_TEX_HIGHLIGHT:
        for (size_t i = 0; i < count; i++) {
            alpha[i] = alpha[i] / one + in[i];
        }
        break;
    case MOTECH_GPU_TEX_DECAL:
    case MOTECH_GPU_TEX_HIGHLIGHT2:
        for (size_t i = 0; i < count; i++) {
            alpha[i] = alpha[i] / one;
        }
        break;
    default:
        for (size_t i = 0; i < count; i++) {
            alpha[i] = alpha[i] / one * in[i];
        }
        break;
    }
}

/** Mixes the color of the fog into one channel. */
static void fog_channel(float fog, const float *restrict amount, size_t count,
                        float *restrict color) {
    for (size_t i = 0; i < count; i++) {
        color[i] = motech_gpu_blend(fog, color[i], motech_gpu_unit(amount[i]));
    }
}

/** Drops the lanes whose alpha fails the test. True when one is left. */
static bool test_alpha(const Draw *d, Lanes *lanes) {
    fill(d->job->pipeline->alpha_reference, lanes->count, lanes->amount[0]);
    return motech_gpu_compare(&d->alpha_order, lanes->colors.channel[OPACITY], lanes->amount[0],
                              lanes->count, lanes->hit);
}

bool motech_gpu_shade(const Draw *d, Lanes *lanes) {
    const MoTechGpuPipeline *p = d->job->pipeline;
    const size_t count = lanes->count;
    Colors *c = &lanes->colors;
    if (d->albedo.sampler) {
        motech_gpu_sample(&d->albedo, lanes, lanes->albedo_level, c);
        combine_colors(p, lanes);
        combine_alpha(p, lanes);
    } else {
        for (size_t k = 0; k < COLORS; k++) {
            scale(lanes->value[AT_R + k], p->one, count, c->channel[k]);
        }
        scale(lanes->value[AT_A], 1.0f, count, c->channel[OPACITY]);
    }
    if (d->lightmap.sampler) {
        motech_gpu_sample(&d->lightmap, lanes, lanes->light_level, &lanes->light);
        for (size_t k = 0; k < COLORS; k++) {
            tint(lanes->light.channel[k], count, c->channel[k]);
        }
    }
    for (size_t k = 0; p->fog && k < COLORS; k++) {
        fog_channel(p->fog_color[k], lanes->value[AT_FOG], count, c->channel[k]);
    }
    bool left = !p->alpha_test || test_alpha(d, lanes);
    if (p->force_alpha) {
        fill(1.0f, count, c->channel[OPACITY]);
    }
    return left;
}

/* Pixels. */

/** The weight of a blend term as a sum: a constant and what it takes of the alpha of the source, of
 * the alpha of the pixel and of the color of the pixel. Each share is 0, 1 or -1, so the sum has
 * the same bits as the one part that counts. */
typedef struct Weight {
    float constant, source, pixel, color;
} Weight;

/** The weight that a blend factor stands for. */
static Weight weight_of(uint32_t factor, float constant) {
    switch (factor) {
    case MOTECH_GPU_FACTOR_ONE:
        return (Weight){.constant = 1.0f};
    case MOTECH_GPU_FACTOR_SOURCE_ALPHA:
        return (Weight){.source = 1.0f};
    case MOTECH_GPU_FACTOR_ONE_MINUS_SOURCE_ALPHA:
        return (Weight){.constant = 1.0f, .source = -1.0f};
    case MOTECH_GPU_FACTOR_DESTINATION_ALPHA:
        return (Weight){.pixel = 1.0f};
    case MOTECH_GPU_FACTOR_ONE_MINUS_DESTINATION_ALPHA:
        return (Weight){.constant = 1.0f, .pixel = -1.0f};
    case MOTECH_GPU_FACTOR_DESTINATION_COLOR:
        return (Weight){.color = 1.0f};
    case MOTECH_GPU_FACTOR_CONSTANT:
        return (Weight){.constant = constant};
    case MOTECH_GPU_FACTOR_ONE_MINUS_CONSTANT:
        return (Weight){.constant = 1.0f - constant};
    default:
        return (Weight){.constant = 0.0f};
    }
}

/** Computes the part of a weight that is the same for red, green and blue. */
static void weigh_lanes(Weight w, const float *restrict alpha, const uint32_t *restrict pixels,
                        size_t count, float *restrict out) {
    for (size_t i = 0; i < count; i++) {
        float below = motech_gpu_channel(pixels[i], OPACITY * CHANNEL_BITS);
        out[i] = w.constant + w.source * motech_gpu_unit(alpha[i]) + w.pixel * below;
    }
}

/** One blend of a draw. */
typedef struct Blending {
    float scale;       /* of the source */
    float taken, kept; /* the signs of the source and of the pixel */
    float source_color, pixel_color;
} Blending;

/** Blends one channel over the stored pixels. */
static void blend_channel(const Blending *blending, const uint32_t *restrict pixels, size_t k,
                          Lanes *lanes) {
    const Blending b = *blending;
    const size_t count = lanes->count;
    const uint32_t shift = shift_of(k);
    const float *restrict color = lanes->colors.channel[k];
    const float *restrict source = lanes->amount[0];
    const float *restrict onto = lanes->amount[1];
    float *restrict out = lanes->mixed.channel[k];
    for (size_t i = 0; i < count; i++) {
        float pixel = motech_gpu_channel(pixels[i], shift);
        float fresh = motech_gpu_unit(color[i] * b.scale);
        fresh = fresh * (source[i] + b.source_color * pixel);
        pixel = pixel * (onto[i] + b.pixel_color * pixel);
        out[i] = fresh * b.taken + pixel * b.kept;
    }
}

/** Blends the colors over stored pixels and keeps the alpha of the colors. */
static void blend(const MoTechGpuBlend *b, const uint32_t *pixels, Lanes *lanes) {
    const float constant = motech_gpu_unit(b->constant);
    const float *alpha = lanes->colors.channel[OPACITY];
    Weight source = weight_of(b->source, constant);
    Weight pixel = weight_of(b->destination, constant);
    float taken = b->equation == MOTECH_GPU_BLEND_REVERSE_SUBTRACT ? -1.0f : 1.0f;
    float kept = b->equation == MOTECH_GPU_BLEND_SUBTRACT ? -1.0f : 1.0f;
    Blending blending = {.scale = b->source_scale,
                         .taken = taken,
                         .kept = kept,
                         .source_color = source.color,
                         .pixel_color = pixel.color};
    weigh_lanes(source, alpha, pixels, lanes->count, lanes->amount[0]);
    weigh_lanes(pixel, alpha, pixels, lanes->count, lanes->amount[1]);
    for (size_t k = 0; k < COLORS; k++) {
        blend_channel(&blending, pixels, k, lanes);
    }
    scale(alpha, 1.0f, lanes->count, lanes->mixed.channel[OPACITY]);
}

/** Packs the colors of the lanes that are still drawn into the pixels. */
static void write_pixels(const Colors *restrict colors, const uint32_t *restrict hit,
                         uint32_t write, size_t count, uint32_t *restrict pixels) {
    const float *restrict r = colors->channel[0];
    const float *restrict g = colors->channel[1];
    const float *restrict b = colors->channel[2];
    const float *restrict a = colors->channel[OPACITY];
    for (size_t i = 0; i < count; i++) {
        uint32_t packed = to_byte(r[i]) | to_byte(g[i]) << CHANNEL_BITS |
                          to_byte(b[i]) << (2 * CHANNEL_BITS) |
                          to_byte(a[i]) << (OPACITY * CHANNEL_BITS);
        uint32_t written = hit[i] & write;
        pixels[i] = (pixels[i] & ~written) | (packed & written);
    }
}

/** Writes the depths of the lanes that are still drawn. */
static void write_depths(const float *restrict fresh, const uint32_t *restrict hit, size_t count,
                         float *restrict depth) {
    for (size_t i = 0; i < count; i++) {
        float kept = depth[i];
        float drawn = fresh[i];
        depth[i] = hit[i] != 0 ? drawn : kept;
    }
}

/** Shows the depths of the lanes as their colors. */
static void show_depths(const float *restrict depth, size_t count, Colors *restrict colors) {
    for (size_t k = 0; k < CHANNELS; k++) {
        const uint32_t shift = shift_of(k);
        float *restrict out = colors->channel[k];
        for (size_t i = 0; i < count; i++) {
            out[i] = motech_gpu_channel(depth_pixel(depth[i]), shift);
        }
    }
}

void motech_gpu_store(const Draw *d, Lanes *lanes, Spot spot) {
    const MoTechGpuPipeline *p = d->job->pipeline;
    const Colors *colors = &lanes->colors;
    if (p->depth_color) {
        show_depths(lanes->depth, lanes->count, &lanes->colors);
    }
    if (p->blend.enabled) {
        blend(&p->blend, spot.color, lanes);
        colors = &lanes->mixed;
    }
    write_pixels(colors, lanes->hit, d->write, lanes->count, spot.color);
    if (p->depth_write) {
        write_depths(lanes->depth, lanes->hit, lanes->count, spot.depth);
    }
}

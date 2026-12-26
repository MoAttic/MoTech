#include "motech/material.h"

#include <math.h>

#include "surface.h"

constexpr float BYTE_MAX = 255.0f;
constexpr uint32_t CHANNELS = 4;
constexpr uint32_t ALPHA = 3;
/* The curve of the sRGB standard. */
constexpr float SRGB_KNEE = 0.04045f;
constexpr float SRGB_SLOPE = 12.92f;
constexpr float SRGB_OFFSET = 0.055f;
constexpr float SRGB_GAMMA = 2.4f;
/* The share of a cutoff that mixing across a triangle may round off an opacity, far under one step
 * of a byte. A share, so that even the smallest cutoff still drops a clear pixel. */
constexpr float MASK_SLACK = 1.0f / 65536.0f;
constexpr uint32_t KNOWN_FLAGS = MOTECH_SURFACE_CAST_SHADOW | MOTECH_SURFACE_RECEIVE_SHADOW |
                                 MOTECH_SURFACE_DOUBLE_SIDED | MOTECH_SURFACE_RT_REFLECT |
                                 MOTECH_SURFACE_RT_REFRACT | MOTECH_SURFACE_RT_EXCLUDE |
                                 MOTECH_SURFACE_UNLIT | MOTECH_SURFACE_RIM;

/** A texel in linear color. */
typedef struct Texel {
    float channel[CHANNELS];
} Texel;

MoTechMaterial motech_material_default(void) {
    return (MoTechMaterial){.base_color = {1.0f, 1.0f, 1.0f},
                            .roughness = 0.5f,
                            .opacity = 1.0f,
                            .flags = MOTECH_SURFACE_DEFAULT,
                            .alpha_mode = MOTECH_SCENE_ALPHA_OPAQUE};
}

/** True for a finite number from 0 to 1. */
static bool in_unit(float v) {
    return v >= 0.0f && v <= 1.0f;
}

/** True for finite components of 0 or more. */
static bool radiance_valid(MoTechVec3 v) {
    bool finite = isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
    bool signs = v.x >= 0.0f && v.y >= 0.0f && v.z >= 0.0f;
    return finite && signs;
}

/** True for a texture with pixels, an id and known modes. */
static bool texture_valid(const MoTechSceneTexture *t) {
    const MoTechImage *i = t->image;
    if (!i || !i->rgba) {
        return false;
    }
    bool empty = i->width == 0 || i->height == 0;
    bool huge = i->width > MOTECH_RENDER_MAX_DIMENSION || i->height > MOTECH_RENDER_MAX_DIMENSION;
    if (empty || huge) {
        return false;
    }
    bool named = t->id != 0 && t->reserved == 0 && t->color_space <= MOTECH_SCENE_SRGB;
    return named && t->wrap_u <= MOTECH_SCENE_WRAP_CLAMP && t->wrap_v <= MOTECH_SCENE_WRAP_CLAMP;
}

/** True for no normal map, or a valid texture that holds linear values. */
static bool normal_map_valid(const MoTechSceneTexture *t) {
    if (!t) {
        return true;
    }
    return texture_valid(t) && t->color_space == MOTECH_SCENE_LINEAR;
}

/** True for a known alpha mode with a cutoff that fits it. */
static bool alpha_valid(const MoTechMaterial *m) {
    bool cut = m->alpha_mode == MOTECH_SCENE_ALPHA_MASK || m->alpha_cutoff == 0.0f;
    bool known = in_unit(m->opacity) && m->alpha_mode <= MOTECH_SCENE_ALPHA_BLEND;
    return known && in_unit(m->alpha_cutoff) && cut;
}

bool motech_material_valid(const MoTechMaterial *m) {
    if (!m) {
        return false;
    }
    bool base = in_unit(m->base_color.x) && in_unit(m->base_color.y) && in_unit(m->base_color.z);
    bool surface = in_unit(m->metallic) && in_unit(m->roughness) && radiance_valid(m->emissive);
    bool flagged = alpha_valid(m) && (m->flags & ~KNOWN_FLAGS) == 0;
    if (!base || !surface || !flagged) {
        return false;
    }
    bool textured = !m->texture || texture_valid(m->texture);
    return textured && normal_map_valid(m->normal_map);
}

float motech_surface_linear(uint8_t level) {
    float v = (float)level / BYTE_MAX;
    return v <= SRGB_KNEE ? v / SRGB_SLOPE
                          : powf((v + SRGB_OFFSET) / (1.0f + SRGB_OFFSET), SRGB_GAMMA);
}

void motech_surface_srgb(MoTechSrgbTable *table) {
    for (uint32_t i = 0; i < MOTECH_SURFACE_BYTES; i++) {
        table->linear[i] = motech_surface_linear((uint8_t)i);
    }
}

/** Reduces a coordinate to the image. The result is finite and from 0 to the side. */
static float to_side(float coordinate, uint32_t side, uint32_t wrap) {
    if (wrap == MOTECH_SCENE_WRAP_REPEAT) {
        coordinate -= floorf(coordinate);
    }
    return fminf(fmaxf(coordinate, 0.0f), 1.0f) * (float)side;
}

/** Maps an index from -1 to the side into the image. */
static uint32_t wrap_index(float index, uint32_t side, uint32_t wrap) {
    bool repeats = wrap == MOTECH_SCENE_WRAP_REPEAT;
    if (index < 0.0f) {
        return repeats ? side - 1 : 0;
    }
    uint32_t i = (uint32_t)index;
    if (i < side) {
        return i;
    }
    return repeats ? i - side : side - 1;
}

/** Reads one texel in linear color. */
static Texel fetch(const MoTechSceneTexture *t, const MoTechSrgbTable *table, float x, float y) {
    const MoTechImage *image = t->image;
    size_t column = wrap_index(x, image->width, t->wrap_u);
    size_t row = wrap_index(y, image->height, t->wrap_v);
    const uint8_t *bytes = image->rgba + (row * image->width + column) * CHANNELS;
    Texel texel;
    for (size_t i = 0; i < CHANNELS; i++) {
        bool decode = t->color_space == MOTECH_SCENE_SRGB && i != ALPHA;
        texel.channel[i] = decode ? table->linear[bytes[i]] : (float)bytes[i] / BYTE_MAX;
    }
    return texel;
}

/** Mixes from a at 0 to b at 1. */
static Texel mix(const Texel *a, const Texel *b, float amount) {
    Texel r;
    for (size_t i = 0; i < CHANNELS; i++) {
        r.channel[i] = a->channel[i] + (b->channel[i] - a->channel[i]) * amount;
    }
    return r;
}

/** Samples a texture, nearest or bilinear. */
static Texel sample(const MoTechSceneTexture *t, const MoTechSrgbTable *table, float u, float v) {
    float x = to_side(u, t->image->width, t->wrap_u);
    float y = to_side(v, t->image->height, t->wrap_v);
    if (!t->linear) {
        return fetch(t, table, floorf(x), floorf(y));
    }
    float x0 = floorf(x - 0.5f);
    float y0 = floorf(y - 0.5f);
    float across = x - 0.5f - x0;
    Texel corner[2][2] = {{fetch(t, table, x0, y0), fetch(t, table, x0 + 1.0f, y0)},
                          {fetch(t, table, x0, y0 + 1.0f), fetch(t, table, x0 + 1.0f, y0 + 1.0f)}};
    Texel top = mix(&corner[0][0], &corner[0][1], across);
    Texel low = mix(&corner[1][0], &corner[1][1], across);
    return mix(&top, &low, y - 0.5f - y0);
}

MoTechVec3 motech_surface_normal(const MoTechMaterial *m, const MoTechSrgbTable *table,
                                 const MoTechSurfacePoint *point) {
    Texel t = sample(m->normal_map, table, point->u, point->v);
    return (MoTechVec3){t.channel[0] * 2.0f - 1.0f, t.channel[1] * 2.0f - 1.0f,
                        t.channel[2] * 2.0f - 1.0f};
}

MoTechSurfaceColor motech_surface_color(const MoTechMaterial *m, const MoTechSrgbTable *table,
                                        const MoTechSurfacePoint *point) {
    Texel t = {{point->color[0], point->color[1], point->color[2], point->color[ALPHA]}};
    if (m->texture) {
        Texel texel = sample(m->texture, table, point->u, point->v);
        for (size_t i = 0; i < CHANNELS; i++) {
            t.channel[i] *= texel.channel[i];
        }
    }
    float opacity = m->opacity * t.channel[ALPHA];
    if (m->alpha_mode == MOTECH_SCENE_ALPHA_OPAQUE) {
        opacity = 1.0f;
    } else if (m->alpha_mode == MOTECH_SCENE_ALPHA_MASK) {
        opacity = opacity < m->alpha_cutoff * (1.0f - MASK_SLACK) ? 0.0f : 1.0f;
    }
    return (MoTechSurfaceColor){{m->base_color.x * t.channel[0], m->base_color.y * t.channel[1],
                                 m->base_color.z * t.channel[2]},
                                opacity};
}

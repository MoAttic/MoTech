#include "motech/light_style.h"

#include <float.h>
#include <math.h>
#include <string.h>

#include "motech/scene.h"
#include "scene_const.h"
#include "scene_math.h"
#include "surface.h"

/* The look of a level: the built in styles, and the light that is neither a sun nor a lamp. Then
 * the one light of a 3D preview. */

constexpr float FLOOR_MIN = 0.1f;
constexpr float FLOOR_MAX = 4.0f;
constexpr float SATURATION_MAX = 2.0f;
constexpr float CEILING_MIN = 0.2f;
/* The share of the ceiling up to which light keeps its exact value. */
constexpr float BEND_KNEE_RATIO = 0.6f;
/* How much each channel adds to the brightness that the eye sees. */
constexpr float RED_LUMA = 0.2126f;
constexpr float GREEN_LUMA = 0.7152f;
constexpr float BLUE_LUMA = 0.0722f;

/** A built in style and its name in a level profile. */
typedef struct NamedStyle {
    const char *name;
    MoTechLightStyle style;
} NamedStyle;

static const NamedStyle STYLES[MOTECH_LIGHT_STYLE_COUNT] = {
    [MOTECH_LIGHT_STYLE_CLEAN_DIRECTIONAL] = {"clean-directional",
                                              {.suns = {1.0f, 1.0f, 1.0f},
                                               .lamps = {1.0f, 1.0f, 1.0f},
                                               .sky = {1.0f, 1.0f, 1.0f},
                                               .bounce = {1.0f, 1.0f, 1.0f},
                                               .floor = 1.0f,
                                               .saturation = 1.0f}},
    [MOTECH_LIGHT_STYLE_AUTHENTIC_DARK] = {"authentic-dark",
                                           {.suns = {0.8f, 0.8f, 0.8f},
                                            .lamps = {0.6f, 0.6f, 0.6f},
                                            .sky = {1.0f, 1.0f, 1.0f},
                                            .bounce = {0.6f, 0.6f, 0.6f},
                                            .floor = 0.9f,
                                            .saturation = 1.0f}},
    [MOTECH_LIGHT_STYLE_HIGH_CONTRAST] = {"high-contrast",
                                          {.suns = {1.3f, 1.3f, 1.3f},
                                           .lamps = {1.2f, 1.2f, 1.2f},
                                           .sky = {0.5f, 0.52f, 0.58f},
                                           .bounce = {0.5f, 0.5f, 0.5f},
                                           .floor = 0.7f,
                                           .saturation = 0.9f}},
    [MOTECH_LIGHT_STYLE_WARM_TORCHLIGHT] = {"warm-torchlight",
                                            {.suns = {0.7f, 0.58f, 0.44f},
                                             .lamps = {1.5f, 1.12f, 0.7f},
                                             .sky = {0.75f, 0.75f, 0.85f},
                                             .bounce = {1.1f, 0.95f, 0.75f},
                                             .floor = 0.95f,
                                             .saturation = 1.1f}},
};

bool motech_light_style_get(MoTechLightStyleId id, MoTechLightStyle *out) {
    if (!out || (uint32_t)id >= MOTECH_LIGHT_STYLE_COUNT) {
        return false;
    }
    *out = STYLES[id].style;
    return true;
}

bool motech_light_style_find(MOTECH_NULLABLE(const char *) name, MoTechLightStyle *out) {
    if (!name || !out) {
        return false;
    }
    for (size_t i = 0; i < MOTECH_LIGHT_STYLE_COUNT; i++) {
        if (strcmp(STYLES[i].name, name) == 0) {
            *out = STYLES[i].style;
            return true;
        }
    }
    return false;
}

MOTECH_NULLABLE(const char *) motech_light_style_name(MoTechLightStyleId id) {
    return (uint32_t)id < MOTECH_LIGHT_STYLE_COUNT ? STYLES[id].name : nullptr;
}

/** True for a value from low to high, false for one that is not a number. */
static bool within(float v, float low, float high) {
    return v >= low && v <= high;
}

bool motech_light_style_valid(const MoTechLightStyle *style) {
    if (!style) {
        return false;
    }
    bool direct = nonneg3(style->suns) && nonneg3(style->lamps);
    bool indirect = nonneg3(style->sky) && nonneg3(style->bounce);
    bool floored = direct && indirect && within(style->floor, FLOOR_MIN, FLOOR_MAX);
    return floored && within(style->saturation, 0.0f, SATURATION_MAX);
}

/** True for a rim that is black or has a direction. */
static bool rim_valid(const MoTechLevelLight *level) {
    bool black = !(motech_vec3_largest(level->rim) > 0.0f);
    bool aimed = black || motech_vec3_length(motech_vec3_normalize(level->rim_direction)) > 0.5f;
    return nonneg3(level->rim) && finite3(level->rim_direction) && aimed;
}

bool motech_level_light_valid(const MoTechLevelLight *level) {
    if (!level) {
        return false;
    }
    bool colored = nonneg3(level->sky) && nonneg3(level->ground) && nonneg3(level->shadow_tint);
    bool exposed = isfinite(level->exposure) && level->exposure > 0.0f;
    bool lit = colored && rim_valid(level) && exposed;
    bool capped = lit && within(level->ceiling, CEILING_MIN, 1.0f);
    return capped && motech_light_style_valid(&level->style);
}

/** The weight that a style gives to a part of the light. */
static MoTechVec3 weight_of(const MoTechLightStyle *style, MoTechLightPart part) {
    switch (part) {
    case MOTECH_LIGHT_PART_SUNS:
        return style->suns;
    case MOTECH_LIGHT_PART_LAMPS:
        return style->lamps;
    case MOTECH_LIGHT_PART_SKY:
        return style->sky;
    case MOTECH_LIGHT_PART_BOUNCE:
        return style->bounce;
    }
    return motech_vec3(0.0f, 0.0f, 0.0f);
}

/** Moves a channel away from its gray and keeps it in the float range. */
static float saturate(float channel, float gray, float saturation) {
    float v = gray + (channel - gray) * saturation;
    return v > 0.0f ? fminf(v, FLT_MAX) : 0.0f;
}

MoTechVec3 motech_light_style_weigh(const MoTechLightStyle *style, MoTechLightPart part,
                                    MoTechVec3 color) {
    MoTechVec3 w = weight_of(style, part);
    MoTechVec3 c = {fminf(color.x * w.x, FLT_MAX), fminf(color.y * w.y, FLT_MAX),
                    fminf(color.z * w.z, FLT_MAX)};
    float gray = c.x * RED_LUMA + c.y * GREEN_LUMA + c.z * BLUE_LUMA;
    float s = style->saturation;
    return (MoTechVec3){saturate(c.x, gray, s), saturate(c.y, gray, s), saturate(c.z, gray, s)};
}

MoTechVec3 motech_level_light_ambient(const MoTechLevelLight *level, MoTechVec3 normal) {
    float up = clampf(normal.y * 0.5f + 0.5f, 0.0f, 1.0f);
    MoTechVec3 sky = motech_light_style_weigh(&level->style, MOTECH_LIGHT_PART_SKY, level->sky);
    MoTechVec3 ground =
        motech_light_style_weigh(&level->style, MOTECH_LIGHT_PART_BOUNCE, level->ground);
    return motech_vec3_add(motech_vec3_scale(sky, up), motech_vec3_scale(ground, 1.0f - up));
}

MoTechVec3 motech_level_light_rim(const MoTechLevelLight *level, MoTechVec3 normal,
                                  MoTechVec3 to_eye) {
    float edge = 1.0f - clampf(motech_vec3_dot(normal, to_eye), 0.0f, 1.0f);
    MoTechVec3 travel = motech_vec3_normalize(level->rim_direction);
    float faces = maxf(-motech_vec3_dot(normal, travel), 0.0f);
    MoTechVec3 rim = motech_light_style_weigh(&level->style, MOTECH_LIGHT_PART_SUNS, level->rim);
    return motech_vec3_scale(rim, edge * edge * edge * faces);
}

MoTechVec3 motech_light_bend(MoTechVec3 color, float ceiling) {
    float knee = ceiling * BEND_KNEE_RATIO;
    float peak = motech_vec3_largest(color);
    if (!(peak > knee)) {
        return color;
    }
    float room = ceiling - knee;
    float bent = knee + room * (1.0f - expf((knee - peak) / room));
    return (MoTechVec3){color.x / peak * bent, color.y / peak * bent, color.z / peak * bent};
}

uint32_t motech_light_backend_toggles(MoTechLightBackend backend) {
    switch (backend) {
    case MOTECH_LIGHT_BACKEND_AUTHENTIC:
        return MOTECH_LIGHTING_BAKED;
    case MOTECH_LIGHT_BACKEND_BAKED:
        return MOTECH_LIGHTING_ALL;
    case MOTECH_LIGHT_BACKEND_TRACED:
        return (uint32_t)MOTECH_LIGHTING_ALL & ~(uint32_t)MOTECH_LIGHTING_BAKED;
    }
    return 0;
}

/* The preview light. */

/* The place of the light along right, up and front, before it is normalized. */
constexpr float PREVIEW_RIGHT = -0.28f;
constexpr float PREVIEW_UP = 0.76f;
constexpr float PREVIEW_FRONT = 0.58f;
/* How far a basis may be from unit length and from square. */
constexpr float BASIS_TOLERANCE = 1.0e-3f;

static const uint8_t PREVIEW_AMBIENT[RGB_CHANNELS] = {64, 70, 82};
static const uint8_t PREVIEW_DIFFUSE[RGB_CHANNELS] = {182, 174, 162};

/** True for three unit vectors that are square to each other. */
static bool basis_valid(const MoTechPreviewBasis *b) {
    const MoTechVec3 axes[] = {b->right, b->up, b->front};
    constexpr size_t count = sizeof axes / sizeof axes[0];
    for (size_t i = 0; i < count; i++) {
        float length = motech_vec3_length(axes[i]);
        float lean = motech_vec3_dot(axes[i], axes[(i + 1) % count]);
        /* a value that is not a number is within nothing */
        if (!within(length, 1.0f - BASIS_TOLERANCE, 1.0f + BASIS_TOLERANCE) ||
            !within(lean, -BASIS_TOLERANCE, BASIS_TOLERANCE)) {
            return false;
        }
    }
    return true;
}

bool motech_preview_light(const MoTechPreviewBasis *basis, MoTechPreviewLight *out) {
    if (!basis || !out || !basis_valid(basis)) {
        return false;
    }
    MoTechVec3 across = motech_vec3_add(motech_vec3_scale(basis->right, PREVIEW_RIGHT),
                                        motech_vec3_scale(basis->up, PREVIEW_UP));
    MoTechVec3 to_light = motech_vec3_add(across, motech_vec3_scale(basis->front, PREVIEW_FRONT));
    out->to_light = motech_vec3_normalize(to_light);
    memcpy(out->ambient, PREVIEW_AMBIENT, sizeof out->ambient);
    memcpy(out->diffuse, PREVIEW_DIFFUSE, sizeof out->diffuse);
    return true;
}

/** Turns three sRGB bytes into a linear color. */
static MoTechVec3 linear_color(const uint8_t bytes[RGB_CHANNELS]) {
    return motech_vec3(motech_surface_linear(bytes[0]), motech_surface_linear(bytes[1]),
                       motech_surface_linear(bytes[2]));
}

bool motech_preview_light_scene(const MoTechPreviewLight *light, MoTechLight *sun,
                                MoTechLevelLight *level) {
    if (!light || !sun || !level) {
        return false;
    }
    MoTechVec3 to_light = motech_vec3_normalize(light->to_light);
    if (!(motech_vec3_length(to_light) > 0.5f)) {
        return false;
    }
    MoTechVec3 around = linear_color(light->ambient);
    *sun = (MoTechLight){.type = MOTECH_LIGHT_DIRECTIONAL,
                         .direction = motech_vec3_scale(to_light, -1.0f),
                         .color = linear_color(light->diffuse),
                         .intensity = PI_F}; /* a matte surface sends back a pi-th of it */
    *level = (MoTechLevelLight){.sky = around,
                                .ground = around,
                                .exposure = 1.0f,
                                .ceiling = 1.0f,
                                .style = STYLES[MOTECH_LIGHT_STYLE_CLEAN_DIRECTIONAL].style};
    return true;
}

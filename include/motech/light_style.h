#ifndef MOTECH_LIGHT_STYLE_H
#define MOTECH_LIGHT_STYLE_H

#include <stdint.h>

#include "motech/safety.h"
#include "motech/vec3.h"

/**
 * @module The look of one level: its sky and ground light, the tint of its shadows, its rim light
 * and the style that weighs all of them. The suns and lamps of a level are plain scene lights. A
 * style holds nothing about a level, so any style shows any level. The one light of a 3D preview is
 * here too. motech/scene.h includes this header. Colors are linear RGB unless a field says bytes.
 */

/**
 * One look, field for field the form motech.light-style/1.
 * @behavior Weighs the four parts of the light of a level and sets how colorful it is.
 * @invariant Weights are finite and not negative, floor is from 0.1 to 4 and saturation from 0
 * to 2.
 */
typedef struct MoTechLightStyle {
    MoTechVec3 suns;   /* weight of the directional lights */
    MoTechVec3 lamps;  /* weight of the point, spot and area lights that are no effect lights */
    MoTechVec3 sky;    /* weight of the light from above */
    MoTechVec3 bounce; /* weight of the light from the ground */
    float floor;       /* times the dark floor of the level. Only a baker reads it */
    float saturation;  /* 0 gray, 1 as authored */
} MoTechLightStyle;

/**
 * The built in styles.
 * @behavior Names the four styles that every level can show.
 * @invariant The values are consecutive from 0 and MOTECH_LIGHT_STYLE_COUNT is their number.
 */
typedef enum MoTechLightStyleId : uint32_t {
    MOTECH_LIGHT_STYLE_CLEAN_DIRECTIONAL = 0, /* "clean-directional" */
    MOTECH_LIGHT_STYLE_AUTHENTIC_DARK,        /* "authentic-dark" */
    MOTECH_LIGHT_STYLE_HIGH_CONTRAST,         /* "high-contrast" */
    MOTECH_LIGHT_STYLE_WARM_TORCHLIGHT,       /* "warm-torchlight" */
    MOTECH_LIGHT_STYLE_COUNT
} MoTechLightStyleId;

/**
 * The part of the light of a level that a weight belongs to.
 * @behavior Selects one weight of a style.
 * @invariant An effect light, such as a muzzle flash, is no part of a level and takes no weight.
 */
typedef enum MoTechLightPart : uint32_t {
    MOTECH_LIGHT_PART_SUNS = 0,
    MOTECH_LIGHT_PART_LAMPS,
    MOTECH_LIGHT_PART_SKY,
    MOTECH_LIGHT_PART_BOUNCE
} MoTechLightPart;

/**
 * How a level is lit, the choice of the player. Every choice reads the same lights.
 * @behavior AUTHENTIC shows the baked light alone. BAKED adds live lights and shadows to a bake
 * and is the default of every device. TRACED lights everything live and reads no bake.
 * @invariant The values are consecutive from 0.
 */
typedef enum MoTechLightBackend : uint32_t {
    MOTECH_LIGHT_BACKEND_AUTHENTIC = 0,
    MOTECH_LIGHT_BACKEND_BAKED,
    MOTECH_LIGHT_BACKEND_TRACED
} MoTechLightBackend;

/**
 * What a level adds to its suns and lamps.
 * @behavior A surface takes sky from above and ground from below, mixed by its normal. A shadowed
 * sun leaves shadow_tint where it is held off. rim lights the outline of a surface with
 * MOTECH_SURFACE_RIM from the side that rim_direction travels from. The sum of all light is
 * multiplied by exposure and then bent under the ceiling, and a glow is added after both. A surface
 * with baked light takes the bake in place of sky and ground, because a bake holds them already.
 * @invariant Colors are finite and not negative. rim_direction has a direction unless rim is
 * black. exposure is greater than 0 and ceiling from 0.2 to 1. No baked light is a lower bound for
 * any of these.
 */
typedef struct MoTechLevelLight {
    MoTechVec3 sky;           /* irradiance on a surface that faces up */
    MoTechVec3 ground;        /* irradiance on a surface that faces down */
    MoTechVec3 shadow_tint;   /* radiance that is left of a shadowed sun */
    MoTechVec3 rim;           /* radiance at the outline */
    MoTechVec3 rim_direction; /* the way the rim light travels, need not be normalized */
    float exposure;           /* of all light of the level, 1 for none */
    float ceiling;            /* the brightest channel a lit surface can show */
    MoTechLightStyle style;
} MoTechLevelLight;

/**
 * Reads a built in style.
 * @behavior Returns true and fills the style, or false for an unknown id.
 * @invariant A refused call writes nothing.
 */
[[nodiscard]] bool motech_light_style_get(MoTechLightStyleId id, MoTechLightStyle *out);
/**
 * Finds a built in style by its name in a level profile.
 * @behavior Returns true and fills the style, or false for an unknown or null name.
 * @invariant A refused call writes nothing and picks no other style.
 */
[[nodiscard]] bool motech_light_style_find(MOTECH_NULLABLE(const char *) name,
                                           MoTechLightStyle *out);
/**
 * The name of a built in style.
 * @behavior Returns the name that motech_light_style_find reads, or nullptr for an unknown id.
 * @invariant The result is a read only string.
 */
[[nodiscard]] MOTECH_NULLABLE(const char *) motech_light_style_name(MoTechLightStyleId id);
/**
 * Checks a style.
 * @behavior Returns true when every field is finite and in its range.
 * @invariant The style is not changed.
 */
[[nodiscard]] bool motech_light_style_valid(const MoTechLightStyle *style);
/**
 * Checks the light of a level.
 * @behavior Returns true when every field is finite and in its range and the style is valid.
 * @invariant The light is not changed.
 */
[[nodiscard]] bool motech_level_light_valid(const MoTechLevelLight *level);
/**
 * Weighs a color of one part of the light.
 * @behavior Returns the color times the weight of its part, moved away from or toward its gray by
 * the saturation.
 * @invariant No channel of the result is negative.
 */
[[nodiscard]] MoTechVec3 motech_light_style_weigh(const MoTechLightStyle *style,
                                                  MoTechLightPart part, MoTechVec3 color);
/**
 * The light from all sides at a surface.
 * @behavior Returns the weighed sky and ground light, mixed by how far the unit normal faces up.
 * @invariant A normal straight up takes only sky, one straight down only ground.
 */
[[nodiscard]] MoTechVec3 motech_level_light_ambient(const MoTechLevelLight *level,
                                                    MoTechVec3 normal);
/**
 * The rim light at a surface.
 * @behavior Returns the weighed rim radiance for a unit normal and a unit vector to the eye. It
 * is strongest at the outline and black where the surface faces the eye or away from the light.
 * @invariant The result is never negative.
 */
[[nodiscard]] MoTechVec3 motech_level_light_rim(const MoTechLevelLight *level, MoTechVec3 normal,
                                                MoTechVec3 to_eye);
/**
 * Bends bright light under the ceiling.
 * @behavior Returns the color unchanged up to six tenths of the ceiling. Past it the brightest
 * channel nears the ceiling and the others keep their ratio to it, so the hue stays.
 * @invariant A brighter color never gives a darker one and no channel passes the ceiling.
 */
[[nodiscard]] MoTechVec3 motech_light_bend(MoTechVec3 color, float ceiling);
/**
 * The lighting toggles of a backend.
 * @behavior Returns the MoTechLightingToggle bits for set_lighting, or 0 for an unknown backend.
 * @invariant TRACED never adds the baked light, which would count the same light twice.
 */
[[nodiscard]] uint32_t motech_light_backend_toggles(MoTechLightBackend backend);

/**
 * How a preview is seen: the three directions of the screen in the space of its light.
 * @behavior right, up and front point to the right of the screen, to its top and out of it toward
 * the viewer. A title that mirrors an axis after projection gives the direction that ends up there.
 * So one that shows +x on the left gives {-1, 0, 0} as right.
 * @invariant The three have unit length and are square to each other, in either handedness.
 */
typedef struct MoTechPreviewBasis {
    MoTechVec3 right, up, front;
} MoTechPreviewBasis;

/**
 * The light of a 3D preview, such as a model in a menu or a turning item.
 * @behavior One warm light from above, left and in front of the model, and an even cool light from
 * all sides. It keeps its place on the screen while the model turns, and it is shadowed, so a model
 * shades itself.
 * @invariant to_light has unit length. Its parts along right, up and front are -0.28, 0.76 and
 * 0.58 before it is normalized, so it stands 50 degrees above the horizon and 26 degrees left of
 * the viewer. A ledge casts its shadow down on the face below it. ambient is 64, 70, 82 and
 * diffuse 182, 174, 162, so no channel of their sum passes 255.
 */
typedef struct MoTechPreviewLight {
    MoTechVec3 to_light; /* from the model to the light, against the way that the light travels */
    /* red, green, blue as sRGB bytes, for a title that lights in them */
    uint8_t ambient[MOTECH_VEC3_FLOATS];
    uint8_t diffuse[MOTECH_VEC3_FLOATS]; /* the same, on a surface that faces the light */
} MoTechPreviewLight;

/**
 * Aims the light of a preview.
 * @behavior Returns true and fills the light for a preview that is seen this way.
 * @invariant Returns false and writes nothing for a null pointer or a basis that breaks its rule.
 */
[[nodiscard]] bool motech_preview_light(const MoTechPreviewBasis *basis, MoTechPreviewLight *out);

#endif

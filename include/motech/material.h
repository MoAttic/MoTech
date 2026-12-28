#ifndef MOTECH_MATERIAL_H
#define MOTECH_MATERIAL_H

#include <stdint.h>

#include "motech/render.h"
#include "motech/safety.h"
#include "motech/vec3.h"

/**
 * @module The surface of a scene mesh: a metallic roughness material with an optional texture and
 * normal map, what its opacity does and its ray tracing flags. motech/scene.h includes this header.
 * The image of a texture MUST outlive end_scene.
 */

/**
 * The flags of a surface. A zero flag word is a lit surface that nothing sees through.
 * @behavior Selects shadow, side, light and ray tracing behavior of a surface.
 * @invariant Each flag is one distinct bit.
 */
typedef enum MoTechSurfaceFlags : uint32_t {
    MOTECH_SURFACE_CAST_SHADOW = 1u << 0,    /* occludes shadowed lights */
    MOTECH_SURFACE_RECEIVE_SHADOW = 1u << 1, /* shadowed lights may darken it */
    MOTECH_SURFACE_DOUBLE_SIDED = 1u << 2,   /* back faces are drawn and lit */
    MOTECH_SURFACE_RT_REFLECT = 1u << 3,     /* a ray tracing backend traces reflections */
    MOTECH_SURFACE_RT_REFRACT = 1u << 4,     /* a ray tracing backend traces refraction */
    MOTECH_SURFACE_RT_EXCLUDE = 1u << 5, /* left out of the ray tracing acceleration structure */
    MOTECH_SURFACE_UNLIT = 1u << 6,      /* base color times texel times vertex color, no light */
    MOTECH_SURFACE_RIM = 1u << 7, /* takes the rim light: a character, a weapon, a projectile */
    MOTECH_SURFACE_DEFAULT = MOTECH_SURFACE_CAST_SHADOW | MOTECH_SURFACE_RECEIVE_SHADOW
} MoTechSurfaceFlags;

/**
 * How a scene texture is sampled outside 0 to 1.
 * @behavior `REPEAT` tiles the image and `CLAMP` continues its edge.
 */
typedef enum MoTechSceneWrap : uint32_t {
    MOTECH_SCENE_WRAP_REPEAT = 0,
    MOTECH_SCENE_WRAP_CLAMP
} MoTechSceneWrap;

/**
 * How the texel values are stored.
 * @behavior `SRGB` is decoded to linear before filtering and lighting. Alpha is always linear.
 */
typedef enum MoTechSceneColorSpace : uint32_t {
    MOTECH_SCENE_LINEAR = 0,
    MOTECH_SCENE_SRGB
} MoTechSceneColorSpace;

/**
 * What the opacity of a pixel does.
 * @behavior Selects whether the opacity is ignored, cuts pixels out or blends them.
 * @invariant A shadow follows the same rule: a dropped pixel casts none and a blended one casts a
 * part of it.
 */
typedef enum MoTechSceneAlpha : uint32_t {
    MOTECH_SCENE_ALPHA_OPAQUE = 0, /* ignored */
    MOTECH_SCENE_ALPHA_MASK,       /* a pixel under alpha_cutoff is dropped */
    MOTECH_SCENE_ALPHA_BLEND       /* drawn after the opaque ones, in submit order */
} MoTechSceneAlpha;

/**
 * A texture of a material.
 * @behavior Borrows an image and says how to sample it.
 * @invariant A backend caches by id and revision and never by pointer. The same pair always names
 * the same pixels. id is not 0 and reserved is 0. The image outlives end_scene.
 */
typedef struct MoTechSceneTexture {
    const MoTechImage *image;
    uint64_t id;
    uint32_t revision;
    uint32_t color_space; /* MoTechSceneColorSpace */
    uint32_t linear;
    uint32_t wrap_u, wrap_v; /* MoTechSceneWrap */
    uint32_t reserved;
} MoTechSceneTexture;

/**
 * Metallic roughness PBR material.
 * @behavior The surface color is base_color times the texel times the vertex color, and the opacity
 * is opacity times the texel alpha times the vertex alpha.
 * @invariant Roughness is clamped to 0.04 on evaluation. alpha_cutoff is 0 unless the mode is MASK.
 * A normal map is a tangent space map in MOTECH_SCENE_LINEAR, sampled with the coordinates of the
 * vertices: red points along u, green toward the top of the image and blue along the normal. A
 * triangle whose coordinates span no area has no tangent frame and keeps its vertex normals.
 */
typedef struct MoTechMaterial {
    MoTechVec3 base_color; /* linear, 0 to 1 */
    float metallic;        /* 0 dielectric, 1 metal */
    float roughness;       /* 0 mirror, 1 fully rough */
    MoTechVec3 emissive;   /* radiance the surface emits, linear, may exceed 1 */
    float opacity;         /* 1 opaque, 0 invisible */
    uint32_t flags;        /* MoTechSurfaceFlags */
    MOTECH_NULLABLE(const MoTechSceneTexture *) texture;    /* nullptr for none */
    uint32_t alpha_mode;                                    /* MoTechSceneAlpha */
    float alpha_cutoff;                                     /* 0 to 1 */
    MOTECH_NULLABLE(const MoTechSceneTexture *) normal_map; /* bump mapping, nullptr for none */
} MoTechMaterial;

/**
 * The default material.
 * @behavior Returns a white opaque dielectric without a texture or normal map, roughness 0.5, with
 * MOTECH_SURFACE_DEFAULT.
 * @invariant The result passes motech_material_valid.
 */
[[nodiscard]] MoTechMaterial motech_material_default(void);
/**
 * Checks a material.
 * @behavior Returns true when every field is finite and inside its range, and the texture and the
 * normal map, if any, have an image, an id and known modes. A normal map stored as sRGB is refused.
 * @invariant The material is not changed.
 */
[[nodiscard]] bool motech_material_valid(const MoTechMaterial *material);

#endif

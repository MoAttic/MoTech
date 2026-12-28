#ifndef MOTECH_SCENE_H
#define MOTECH_SCENE_H

#include <stddef.h>
#include <stdint.h>

#include "motech/light_style.h"
#include "motech/material.h"
#include "motech/render.h"
#include "motech/safety.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module R_Scene: a generic 3D scene submission ABI with dynamic lighting. A game
 * converts its map once into MoTechSceneGeometry and submits it with
 * set_geometry and set_baked_light. Every frame it submits a camera, the lights
 * and the dynamic instances (doors, props, characters). set_lighting switches
 * baked light, dynamic lights, effect lights, shadows and bump mapping one by
 * one. No game specific lighting code is needed: materials are PBR (metallic roughness) and carry
 * flags that a hardware ray tracing backend can use. The software reference evaluates the same
 * description deterministically on the CPU.
 *
 * Conventions: right handed world, +Y up, the camera looks along its forward
 * vector. Counter clockwise triangles face the viewer. Matrices are column
 * major. Angles are radians. Colors are linear RGB, intensity is a multiplier.
 * The transform of an instance MUST be rigid or uniformly scaled.
 */

/**
 * Column major 4x4, m[column * 4 + row]. Affine use: the last row is 0 0 0 1.
 * @behavior Holds 16 floats of a 4x4 matrix.
 * @invariant Elements are column major, so m[column * 4 + row].
 */
typedef struct MoTechMat4 {
    float m[MOTECH_MATRIX_FLOATS];
} MoTechMat4;

/**
 * Identity matrix.
 * @behavior Returns the matrix that changes nothing.
 * @invariant Multiplying by it returns the other matrix.
 */
[[nodiscard]] MoTechMat4 motech_mat4_identity(void);
/**
 * Translation matrix.
 * @behavior Returns the matrix that moves a point by the offset.
 * @invariant Directions are not changed by it.
 */
[[nodiscard]] MoTechMat4 motech_mat4_translation(MoTechVec3 offset);
/**
 * Scaling matrix.
 * @behavior Returns the matrix that scales each axis by its factor.
 * @invariant The translation part is 0.
 */
[[nodiscard]] MoTechMat4 motech_mat4_scaling(MoTechVec3 factors);
/**
 * Rotation of `radians` around the Y axis (counter clockwise seen from above).
 * @behavior Returns the rotation matrix around Y.
 * @invariant The angle is in radians.
 */
[[nodiscard]] MoTechMat4 motech_mat4_rotation_y(float radians);
/**
 * Multiplies two matrices. a * b applies b first.
 * @behavior Returns the product of a and b.
 * @invariant The product applies b first, then a.
 */
[[nodiscard]] MoTechMat4 motech_mat4_mul(const MoTechMat4 *a, const MoTechMat4 *b);
/**
 * Transforms a point.
 * @behavior Returns the point moved by the matrix.
 * @invariant The translation of the matrix applies.
 */
[[nodiscard]] MoTechVec3 motech_mat4_point(const MoTechMat4 *m, MoTechVec3 p);
/**
 * Rotates a direction, the translation is ignored. Not normalized.
 * @behavior Returns the direction turned by the matrix.
 * @invariant The translation of the matrix is ignored and the result is not normalized.
 */
[[nodiscard]] MoTechVec3 motech_mat4_direction(const MoTechMat4 *m, MoTechVec3 d);

/**
 * The type of a light.
 * @behavior Names the kind of light source.
 * @invariant A directional light has parallel rays, no position and no attenuation.
 */
typedef enum MoTechLightType {
    MOTECH_LIGHT_DIRECTIONAL = 0, /* parallel rays, no position, no attenuation */
    MOTECH_LIGHT_POINT = 1,
    MOTECH_LIGHT_SPOT = 2,
    MOTECH_LIGHT_AREA = 3 /* one sided rectangle, lit with its nearest point */
} MoTechLightType;

/**
 * The flags of a light.
 * @behavior Selects an unshadowed light, ray traced shadows, the disabled state and effect lights.
 * A light without MOTECH_LIGHT_NO_SHADOW is shadowed: surfaces with CAST_SHADOW occlude it, a body
 * on itself too.
 * @invariant Each flag is one distinct bit. A zero flag word is a shadowed light.
 */
typedef enum MoTechLightFlags : uint32_t {
    MOTECH_LIGHT_NO_SHADOW = 1u << 0, /* nothing occludes this light */
    MOTECH_LIGHT_RT_SHADOW = 1u << 1, /* a ray tracing backend may trace the shadow instead */
    MOTECH_LIGHT_DISABLED = 1u << 2,
    MOTECH_LIGHT_EFFECT = 1u << 3 /* an effect light: the effect toggle switches it */
} MoTechLightFlags;

/**
 * The lighting features of a scene renderer, each switched on its own.
 * @behavior BAKED adds the light of set_baked_light. DYNAMIC lights the lights without
 * MOTECH_LIGHT_EFFECT and the level light, and EFFECT the lights with it. SHADOWS lets shadowed
 * lights be occluded, self shadows included.
 * BUMP applies the normal maps.
 * @invariant Each toggle is one distinct bit and MOTECH_LIGHTING_ALL holds every one. No toggle
 * changes the ambient light, emission or MOTECH_SURFACE_UNLIT surfaces.
 */
typedef enum MoTechLightingToggle : uint32_t {
    MOTECH_LIGHTING_BAKED = 1u << 0,
    MOTECH_LIGHTING_DYNAMIC = 1u << 1,
    MOTECH_LIGHTING_SHADOWS = 1u << 2,
    MOTECH_LIGHTING_BUMP = 1u << 3,
    MOTECH_LIGHTING_EFFECT = 1u << 4,
    MOTECH_LIGHTING_ALL = MOTECH_LIGHTING_BAKED | MOTECH_LIGHTING_DYNAMIC |
        MOTECH_LIGHTING_SHADOWS | MOTECH_LIGHTING_BUMP | MOTECH_LIGHTING_EFFECT
} MoTechLightingToggle;

/**
 * Attenuation: 1 / (constant + linear * d + quadratic * d * d), faded to 0 at `range`
 * when range > 0.
 * @behavior Describes how a light fades with distance.
 * @invariant A range of 0 means no limit.
 */
typedef struct MoTechAttenuation {
    float constant;
    float linear;
    float quadratic;
    float range; /* 0 for no limit */
} MoTechAttenuation;

/**
 * Physical falloff: 1 / d squared, limited by `range`.
 * @behavior Returns an attenuation with the inverse square law.
 * @invariant The range limits the reach of the light.
 */
[[nodiscard]] MoTechAttenuation motech_attenuation_inverse_square(float range);

/**
 * A light of a scene.
 * @behavior Describes a light by type, flags, position, direction, color, intensity and shape.
 * @invariant A spot light has inner <= outer <= pi / 2. source_radius is 0 or more, and 0 for an
 * area light. Nothing nearer to a lamp than source_radius shades it, so a lamp inside a projectile
 * or a muzzle lights the room around it.
 */
typedef struct MoTechLight {
    MoTechLightType type;
    uint32_t flags;       /* MoTechLightFlags */
    MoTechVec3 position;  /* point, spot and area */
    MoTechVec3 direction; /* direction the light travels: directional, spot, area normal */
    MoTechVec3 color;     /* linear */
    float intensity;      /* multiplier of color, 0 or more */
    MoTechAttenuation attenuation;
    float inner_cone;  /* spot: full intensity up to this angle from the axis */
    float outer_cone;  /* spot: zero intensity from this angle, inner <= outer <= pi / 2 */
    MoTechVec3 right;  /* area: the rectangle's x axis, perpendicular to direction */
    float half_width;  /* area: half extent along right */
    float half_height; /* area: half extent along direction x right */
    /* The size of the source, which softens shadow edges and bounds the light up close. For a
     * directional light it is the tangent of half the angle across the source. */
    float source_radius;
} MoTechLight;

/**
 * Checks a light.
 * @behavior Returns true when the descriptor is finite, in range and its vectors fit its type.
 * @invariant The light is not changed.
 */
[[nodiscard]] bool motech_light_valid(const MoTechLight *light);
/**
 * Turns the light of a preview into the lights of a scene.
 * @behavior Fills a shadowed sun and a level light without rim. A white, rough surface
 * that faces the sun then shows about ambient plus diffuse.
 * @invariant Returns false and writes nothing for a null pointer or a light without a direction.
 */
[[nodiscard]] bool motech_preview_light_scene(const MoTechPreviewLight *light, MoTechLight *sun,
                                              MoTechLevelLight *level);

/**
 * The light as seen from one surface point.
 * @behavior Holds the unit direction to the light, the distance and the radiance.
 * @invariant The distance is 1e30 for a directional light.
 */
typedef struct MoTechLightSample {
    MoTechVec3 to_light; /* unit vector from the point to the light */
    float distance;      /* to the light, 1e30 for a directional light */
    MoTechVec3 radiance; /* color * intensity * attenuation * cone, before the surface */
} MoTechLightSample;

/**
 * Samples one light at `point`. Returns false when the light does not reach the
 * point (disabled, out of range, outside the cone, behind an area light).
 * @behavior Fills the sample for the point or returns false when the light does not reach it.
 * @invariant The sample is written only when the light reaches the point.
 */
[[nodiscard]] bool motech_light_sample(const MoTechLight *light, MoTechVec3 point,
                                       MoTechLightSample *out);

/**
 * Cook Torrance GGX with Smith Schlick geometry and Schlick fresnel, plus a
 * Lambert diffuse for the non metal part. `normal`, `view` (to the eye) and
 * `to_light` are unit vectors. Returns the outgoing radiance for the light
 * sample, without ambient or emission. The result is never negative.
 * @behavior Returns the outgoing radiance of the surface for one light sample.
 * @invariant The result is never negative.
 */
[[nodiscard]] MoTechVec3 motech_pbr_shade(const MoTechMaterial *material, MoTechVec3 normal,
                                          MoTechVec3 view, const MoTechLightSample *sample);

/**
 * The scene camera.
 * @behavior Describes the eye by position, forward, up, field of view and clip planes.
 * @invariant The field of view is between 0 and pi and far_plane exceeds near_plane.
 */
typedef struct MoTechSceneCamera {
    MoTechVec3 position;
    MoTechVec3 forward; /* need not be normalized */
    MoTechVec3 up;      /* need not be perpendicular to forward */
    float fov_y;        /* vertical field of view, 0 < fov_y < pi */
    float near_plane;   /* greater than 0 */
    float far_plane;    /* greater than near_plane */
} MoTechSceneCamera;

/**
 * The scene environment.
 * @behavior Holds the ambient light and the background color.
 * @invariant Both colors are linear.
 */
typedef struct MoTechSceneEnvironment {
    MoTechVec3 ambient;    /* linear light that reaches every surface, times base color */
    MoTechVec3 background; /* linear color of pixels no surface covers */
} MoTechSceneEnvironment;

/**
 * A scene vertex.
 * @behavior Holds a position, a normal, a texture coordinate and a color.
 * @invariant The normal has unit length. u and v are finite, 0 and 0 is the top left of the image
 * and 1 and 1 the bottom right. Color is finite, no channel is negative and alpha is at most 1.
 * Coordinates and color are interpolated with perspective.
 */
typedef struct MoTechSceneVertex {
    MoTechVec3 position;
    MoTechVec3 normal; /* unit length, from the converted map */
    float u, v;
    float color[MOTECH_VEC4_FLOATS]; /* linear rgb and alpha, all 1 for no tint */
} MoTechSceneVertex;

/**
 * Indexed triangles, or three vertices per triangle when `indices` is nullptr.
 * @behavior Describes a mesh of triangles with one material.
 * @invariant Without indices the vertices are taken three at a time.
 */
typedef struct MoTechSceneMesh {
    const MoTechSceneVertex *vertices MOTECH_COUNTED_BY(vertex_count);
    const uint32_t *indices MOTECH_COUNTED_BY_OR_NULL(index_count); /* may be nullptr */
    uint32_t vertex_count;
    uint32_t index_count;
    MoTechMaterial material;
} MoTechSceneMesh;

/**
 * The converted map: submitted once and borrowed until replaced, cleared or destroyed.
 * @behavior Holds the static meshes of a scene.
 * @invariant The meshes are borrowed and must outlive their use.
 */
typedef struct MoTechSceneGeometry {
    const MoTechSceneMesh *meshes MOTECH_COUNTED_BY(mesh_count);
    uint32_t mesh_count;
} MoTechSceneGeometry;

/**
 * The baked light of the static map: one linear irradiance per vertex of its meshes, which the
 * surface color is multiplied with.
 * @behavior mesh_light[i] belongs to mesh i of the geometry and holds vertex_count values, or is
 * nullptr for a mesh without baked light. The values are interpolated with perspective.
 * @invariant mesh_count equals the mesh count of the geometry. Values are finite and never
 * negative. The arrays are borrowed and must outlive their use.
 */
typedef struct MoTechSceneBake {
    const MoTechVec3 *const *mesh_light MOTECH_COUNTED_BY(mesh_count);
    uint32_t mesh_count;
} MoTechSceneBake;

/**
 * A dynamic object: a borrowed mesh drawn with a transform for one frame.
 * @behavior Places a mesh in the world with a transform and an optional material.
 * @invariant The transform is rigid or uniformly scaled.
 */
typedef struct MoTechSceneInstance {
    const MoTechSceneMesh *mesh;
    MoTechMat4 transform; /* model to world, rigid or uniformly scaled */
    MOTECH_NULLABLE(const MoTechMaterial *) material_override; /* may be nullptr */
} MoTechSceneInstance;

/**
 * The limits of a scene.
 * @behavior Names the most lights and instances one scene takes.
 * @invariant Submissions past these limits return MOTECH_ERR_FULL.
 */
enum : uint32_t { MOTECH_SCENE_MAX_LIGHTS = 64, MOTECH_SCENE_MAX_INSTANCES = 1024 };

/**
 * Scene renderer plugin contract. Every callback is mandatory. A frame runs
 * begin_scene, then set_camera, set_environment, any submit_light and
 * submit_instance, then end_scene, which renders. Submissions are valid between
 * begin_scene and end_scene only and return MOTECH_ERR_INVALID outside a scene.
 * set_geometry, set_baked_light, set_level_light and set_lighting are valid outside
 * a scene only and stay for later frames. An accepted set_geometry drops the baked
 * light of the old one. A new renderer has no geometry, no baked light, no level
 * light and every lighting toggle on. set_lighting refuses a bit outside MOTECH_LIGHTING_ALL.
 * Submissions past the limits return MOTECH_ERR_FULL. No frame submission carries over from the
 * last scene and none has a default: end_scene returns MOTECH_ERR_INVALID when set_camera or
 * set_environment was not called in that scene. A refused call leaves the scene open. Only an
 * end_scene that returns MOTECH_ERR_FULL for too many triangles or MOTECH_ERR_NOMEM closes the
 * scene, without a finished frame. Borrowed data must outlive end_scene.
 * @behavior Renders one scene of geometry, lights and instances.
 * @invariant No frame submission carries over from the last scene and none has a default.
 */
typedef struct MoTechSceneApi {
    void *self;
    int (*set_geometry)(void *self, const MoTechSceneGeometry *geometry); /* nullptr clears */
    int (*set_baked_light)(void *self, const MoTechSceneBake *bake);      /* nullptr clears */
    int (*set_level_light)(void *self, const MoTechLevelLight *level);    /* nullptr clears */
    int (*set_lighting)(void *self, uint32_t toggles); /* MoTechLightingToggle bits */
    int (*begin_scene)(void *self, uint32_t width, uint32_t height);
    int (*set_camera)(void *self, const MoTechSceneCamera *camera);
    int (*set_environment)(void *self, const MoTechSceneEnvironment *environment);
    int (*submit_light)(void *self, const MoTechLight *light);
    int (*submit_instance)(void *self, const MoTechSceneInstance *instance);
    int (*end_scene)(void *self);
    /* Same rules as MoTechRendererApi.readback_rgba, for the last finished scene. */
    int (*readback_rgba)(void *self, uint8_t *out, size_t capacity, uint32_t *width,
                         uint32_t *height);
} MoTechSceneApi;

/**
 * Checks a table.
 * @behavior Returns true when every callback of the table is set.
 * @invariant The table is not changed.
 */
[[nodiscard]] bool motech_scene_api_complete(const MoTechSceneApi *api);

/**
 * Software reference scene renderer: depth buffer, perspective correct
 * interpolation, per pixel PBR lighting, baked vertex light, normal mapping and
 * ray traced shadows, all in float math without threads, so one machine gives the same pixels
 * every run. It needs no window and no files.
 * @behavior Renders scenes on the CPU in float math.
 * @invariant One machine gives the same pixels every run.
 */
typedef struct MoTechSoftScene MoTechSoftScene;

/**
 * Creates a scene renderer.
 * @behavior Returns a software scene renderer, or nullptr on failure.
 * @invariant The caller destroys it exactly once.
 */
[[nodiscard]] MOTECH_NULLABLE(MoTechSoftScene *) motech_soft_scene_create(void);
/**
 * Destroys a scene renderer.
 * @behavior Frees the scene renderer.
 * @invariant The table of the scene renderer is invalid afterwards.
 */
void motech_soft_scene_destroy(MoTechSoftScene *scene);
/**
 * The plugin table of a scene renderer.
 * @behavior Returns the table that drives the scene renderer.
 * @invariant The table stays valid until the scene renderer is destroyed.
 */
[[nodiscard]] const MoTechSceneApi *
motech_soft_scene_api(const MoTechSoftScene *scene MOTECH_BORROWED);
/**
 * Draws the last finished scene into an open frame of a 2D renderer as one
 * full target quad at the origin. MOTECH_ERR_INVALID without a finished scene.
 * @behavior Presents the last finished scene through the 2D renderer.
 * @invariant A call without a finished scene, during a scene or with an incomplete renderer
 * returns MOTECH_ERR_INVALID. A refusal of draw_quad is returned as is.
 */
int motech_soft_scene_present(const MoTechSoftScene *scene, const MoTechRendererApi *renderer);

#endif

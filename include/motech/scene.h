#ifndef MOTECH_SCENE_H
#define MOTECH_SCENE_H

#include <stddef.h>
#include <stdint.h>

#include "motech/render.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module R_Scene: a generic 3D scene submission ABI with dynamic lighting. A game
 * converts its map once into MoTechSceneGeometry and submits it with
 * set_geometry. Every frame it submits a camera, the dynamic lights and the
 * dynamic instances (doors, props, characters). No game specific lighting code
 * is needed: materials are PBR (metallic roughness) and carry flags that a
 * hardware ray tracing backend can use. The software reference evaluates the
 * same description deterministically on the CPU.
 *
 * Conventions: right handed world, +Y up, the camera looks along its forward
 * vector. Counter clockwise triangles face the viewer. Matrices are column
 * major. Angles are radians. Colors are linear RGB, intensity is a multiplier.
 */

/**
 * Column major 4x4, m[column * 4 + row]. Affine use: the last row is 0 0 0 1.
 * @behavior Holds 16 floats of a 4x4 matrix.
 * @invariant Elements are column major, so m[column * 4 + row].
 */
typedef struct MoTechMat4 {
    float m[16];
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
 * Raytracing surface flags. A zero flag word is a surface that nothing sees through.
 * @behavior Selects shadow, side and ray tracing behavior of a surface.
 * @invariant Each flag is one distinct bit.
 */
typedef enum MoTechSurfaceFlags : uint32_t {
    MOTECH_SURFACE_CAST_SHADOW = 1u << 0,    /* occludes shadowed lights */
    MOTECH_SURFACE_RECEIVE_SHADOW = 1u << 1, /* shadowed lights may darken it */
    MOTECH_SURFACE_DOUBLE_SIDED = 1u << 2,   /* back faces are drawn and lit */
    MOTECH_SURFACE_RT_REFLECT = 1u << 3,     /* a ray tracing backend traces reflections */
    MOTECH_SURFACE_RT_REFRACT = 1u << 4,     /* a ray tracing backend traces refraction */
    MOTECH_SURFACE_RT_EXCLUDE = 1u << 5, /* left out of the ray tracing acceleration structure */
    MOTECH_SURFACE_DEFAULT = MOTECH_SURFACE_CAST_SHADOW | MOTECH_SURFACE_RECEIVE_SHADOW
} MoTechSurfaceFlags;

/**
 * Metallic roughness PBR material.
 * @behavior Describes the color, metal, roughness, emission, opacity and flags of a surface.
 * @invariant Roughness is clamped to 0.04 on evaluation.
 */
typedef struct MoTechMaterial {
    MoTechVec3 base_color; /* linear, 0 to 1 */
    float metallic;        /* 0 dielectric, 1 metal */
    float roughness;       /* 0 mirror, 1 fully rough, clamped to 0.04 on evaluation */
    MoTechVec3 emissive;   /* radiance the surface emits, linear, may exceed 1 */
    float opacity;         /* 1 opaque, 0 invisible */
    uint32_t flags;        /* MoTechSurfaceFlags */
} MoTechMaterial;

/**
 * The default material.
 * @behavior Returns a white dielectric, roughness 0.5, opaque, MOTECH_SURFACE_DEFAULT.
 * @invariant The result passes motech_material_valid.
 */
[[nodiscard]] MoTechMaterial motech_material_default(void);
/**
 * Checks a material.
 * @behavior Returns true when every field is finite and inside its range.
 * @invariant The material is not changed.
 */
[[nodiscard]] bool motech_material_valid(const MoTechMaterial *material);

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
 * Light flags.
 * @behavior Selects shadow casting, ray traced shadows and the disabled state.
 * @invariant Each flag is one distinct bit.
 */
typedef enum MoTechLightFlags : uint32_t {
    MOTECH_LIGHT_CAST_SHADOW = 1u << 0, /* surfaces with CAST_SHADOW occlude this light */
    MOTECH_LIGHT_RT_SHADOW = 1u << 1,   /* a ray tracing backend may trace the shadow instead */
    MOTECH_LIGHT_DISABLED = 1u << 2
} MoTechLightFlags;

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
 * A light.
 * @behavior Describes a light by type, flags, position, direction, color, intensity and shape.
 * @invariant A spot light has inner <= outer <= pi / 2.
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
} MoTechLight;

/**
 * Checks a light.
 * @behavior Returns true when the descriptor is finite, in range and its vectors fit its type.
 * @invariant The light is not changed.
 */
[[nodiscard]] bool motech_light_valid(const MoTechLight *light);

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
 * @behavior Holds a position and a normal.
 * @invariant The normal has unit length.
 */
typedef struct MoTechSceneVertex {
    MoTechVec3 position;
    MoTechVec3 normal; /* unit length, from the converted map */
} MoTechSceneVertex;

/**
 * Indexed triangles, or three vertices per triangle when `indices` is nullptr.
 * @behavior Describes a mesh of triangles with one material.
 * @invariant Without indices the vertices are taken three at a time.
 */
typedef struct MoTechSceneMesh {
    const MoTechSceneVertex *vertices;
    const uint32_t *indices; /* may be nullptr */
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
    const MoTechSceneMesh *meshes;
    uint32_t mesh_count;
} MoTechSceneGeometry;

/**
 * A dynamic object: a borrowed mesh drawn with a transform for one frame.
 * @behavior Places a mesh in the world with a transform and an optional material.
 * @invariant The transform is rigid or uniformly scaled.
 */
typedef struct MoTechSceneInstance {
    const MoTechSceneMesh *mesh;
    MoTechMat4 transform;                    /* model to world, rigid or uniformly scaled */
    const MoTechMaterial *material_override; /* may be nullptr */
} MoTechSceneInstance;

/**
 * Scene limits.
 * @behavior Names the most lights and instances one scene takes.
 * @invariant Submissions past these limits return MOTECH_ERR_FULL.
 */
enum : uint32_t { MOTECH_SCENE_MAX_LIGHTS = 64, MOTECH_SCENE_MAX_INSTANCES = 1024 };

/**
 * Scene renderer plugin contract. Every callback is mandatory. A frame runs
 * begin_scene, then set_camera, set_environment, any submit_light and
 * submit_instance, then end_scene, which renders. Submissions are valid between
 * begin_scene and end_scene only and return MOTECH_ERR_INVALID outside a scene.
 * set_geometry is valid outside a scene and stays for later frames. Submissions
 * past the limits return MOTECH_ERR_FULL. Nothing carries over from the last
 * scene and nothing has a default: end_scene returns MOTECH_ERR_INVALID when
 * set_camera or set_environment was not called in that scene. A refused call
 * leaves the scene open. Only an end_scene that returns MOTECH_ERR_FULL for too
 * many triangles or MOTECH_ERR_NOMEM closes the scene, without a finished frame.
 * Borrowed data must outlive end_scene.
 * @behavior Renders one scene of geometry, lights and instances.
 * @invariant Nothing carries over from the last scene and nothing has a default.
 */
typedef struct MoTechSceneApi {
    void *self;
    int (*set_geometry)(void *self, const MoTechSceneGeometry *geometry); /* nullptr clears */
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
 * interpolation, per pixel PBR lighting and ray traced hard shadows, all in
 * float math without threads, so one machine gives the same pixels every run.
 * It needs no window and no files.
 * @behavior Renders scenes on the CPU in float math.
 * @invariant One machine gives the same pixels every run.
 */
typedef struct MoTechSoftScene MoTechSoftScene;

/**
 * Creates a scene renderer.
 * @behavior Returns a software scene renderer, or nullptr on failure.
 * @invariant The caller destroys it exactly once.
 */
[[nodiscard]] MoTechSoftScene *motech_soft_scene_create(void);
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
[[nodiscard]] const MoTechSceneApi *motech_soft_scene_api(const MoTechSoftScene *scene);
/**
 * Draws the last finished scene into an open frame of a 2D renderer as one
 * full target quad at the origin. MOTECH_ERR_INVALID without a finished scene.
 * @behavior Presents the last finished scene through the 2D renderer.
 * @invariant A call without a finished scene returns MOTECH_ERR_INVALID.
 */
int motech_soft_scene_present(const MoTechSoftScene *scene, const MoTechRendererApi *renderer);

#endif

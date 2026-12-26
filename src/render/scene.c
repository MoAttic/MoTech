#include "motech/scene.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "lighting.h"
#include "surface.h"
#include "scene_const.h"
#include "scene_math.h"

/* Vectors and matrices. */

MoTechMat4 motech_mat4_identity(void) {
    return (MoTechMat4){{[CELL_XX] = 1.0f, [CELL_YY] = 1.0f, [CELL_ZZ] = 1.0f, [CELL_WT] = 1.0f}};
}

MoTechMat4 motech_mat4_translation(MoTechVec3 offset) {
    MoTechMat4 r = motech_mat4_identity();
    r.m[CELL_XT] = offset.x;
    r.m[CELL_YT] = offset.y;
    r.m[CELL_ZT] = offset.z;
    return r;
}

MoTechMat4 motech_mat4_scaling(MoTechVec3 factors) {
    return (MoTechMat4){
        {[CELL_XX] = factors.x, [CELL_YY] = factors.y, [CELL_ZZ] = factors.z, [CELL_WT] = 1.0f}};
}

MoTechMat4 motech_mat4_rotation_y(float radians) {
    float c = cosf(radians);
    float s = sinf(radians);
    MoTechMat4 r = motech_mat4_scaling((MoTechVec3){c, 1.0f, c});
    r.m[CELL_ZX] = -s;
    r.m[CELL_XZ] = s;
    return r;
}

MoTechMat4 motech_mat4_mul(const MoTechMat4 *a, const MoTechMat4 *b) {
    MoTechMat4 r = {{0}};
    for (size_t col = 0; col < MAT4_SIDE_CELLS; col++) {
        for (size_t row = 0; row < MAT4_SIDE_CELLS; row++) {
            float sum = 0.0f;
            for (size_t k = 0; k < MAT4_SIDE_CELLS; k++) {
                sum += a->m[k * MAT4_SIDE_CELLS + row] * b->m[col * MAT4_SIDE_CELLS + k];
            }
            r.m[col * MAT4_SIDE_CELLS + row] = sum;
        }
    }
    return r;
}

MoTechVec3 motech_mat4_point(const MoTechMat4 *m, MoTechVec3 p) {
    const float *c = m->m;
    return (MoTechVec3){c[CELL_XX] * p.x + c[CELL_XY] * p.y + c[CELL_XZ] * p.z + c[CELL_XT],
                        c[CELL_YX] * p.x + c[CELL_YY] * p.y + c[CELL_YZ] * p.z + c[CELL_YT],
                        c[CELL_ZX] * p.x + c[CELL_ZY] * p.y + c[CELL_ZZ] * p.z + c[CELL_ZT]};
}

MoTechVec3 motech_mat4_direction(const MoTechMat4 *m, MoTechVec3 d) {
    const float *c = m->m;
    return (MoTechVec3){c[CELL_XX] * d.x + c[CELL_XY] * d.y + c[CELL_XZ] * d.z,
                        c[CELL_YX] * d.x + c[CELL_YY] * d.y + c[CELL_YZ] * d.z,
                        c[CELL_ZX] * d.x + c[CELL_ZY] * d.y + c[CELL_ZZ] * d.z};
}

/** Holds radiance in the float range, so that no blend subtracts infinity. A lost one gives 0. */
static float held_radiance(float v) {
    return v > 0.0f ? fminf(v, FLT_MAX) : 0.0f;
}

/** Holds every channel of a radiance in the float range. */
static MoTechVec3 held_radiance3(MoTechVec3 v) {
    return (MoTechVec3){held_radiance(v.x), held_radiance(v.y), held_radiance(v.z)};
}

/* Scene state. */

/** One triangle of the scene in world space with what it needs to be shaded. */
typedef struct SceneTri {
    MoTechVec3 p[CORNERS];
    MoTechVec3 n[CORNERS];
    const MoTechSceneVertex *vertex[CORNERS]; /* for the coordinates and the color */
    const MoTechMaterial *material;
    MoTechVec3 baked[CORNERS]; /* baked irradiance, zero without any */
    bool has_bake;
    MoTechTangentFrame frame; /* for the normal map */
} SceneTri;

/** The software scene renderer: its buffers, its triangles and what was submitted. */
struct MoTechSoftScene {
    MoTechSceneApi api;
    MoTechSrgbTable srgb;
    uint8_t *pixels;
    float *color;
    float *depth;
    size_t buffer_pixels; /* capacity in pixels of all three buffers */
    SceneTri *tris;
    size_t tri_capacity;
    uint32_t width;
    uint32_t height;
    bool in_scene;
    bool have_frame;
    bool have_camera;
    bool have_environment;
    MoTechSceneCamera camera;
    MoTechSceneEnvironment environment;
    MoTechSceneGeometry geometry;
    MoTechSceneBake bake; /* mesh_count is 0 without baked light */
    MoTechLevelLight level;
    bool have_level;
    uint32_t lighting; /* MoTechLightingToggle bits */
    uint32_t light_count;
    uint32_t instance_count;
    MoTechLight lights[MOTECH_SCENE_MAX_LIGHTS];
    MoTechSceneInstance instances[MOTECH_SCENE_MAX_INSTANCES];
};

/** The triangles of a mesh, indexed or not. */
static size_t mesh_triangles(const MoTechSceneMesh *mesh) {
    return (mesh->indices ? mesh->index_count : mesh->vertex_count) / CORNERS;
}

/** True when every field of a vertex is finite and its color is in range. */
static bool vertex_valid(const MoTechSceneVertex *v) {
    MoTechVec3 rgb = {v->color[0], v->color[1], v->color[2]};
    float alpha = v->color[ALPHA];
    return finite3(v->position) && finite3(v->normal) && isfinite(v->u) && isfinite(v->v) &&
           nonneg3(rgb) && alpha >= 0.0f && alpha <= 1.0f;
}

/** True when the material, the indices and every vertex of a mesh can be drawn. */
static bool mesh_valid(const MoTechSceneMesh *mesh) {
    if (!mesh || (mesh->vertex_count > 0 && !mesh->vertices) ||
        !motech_material_valid(&mesh->material)) {
        return false;
    }
    uint32_t count = mesh->indices ? mesh->index_count : mesh->vertex_count;
    if (count % CORNERS != 0) {
        return false;
    }
    if (mesh->indices) {
        for (uint32_t i = 0; i < count; i++) {
            if (mesh->indices[i] >= mesh->vertex_count) {
                return false;
            }
        }
    }
    for (uint32_t i = 0; i < mesh->vertex_count; i++) {
        if (!vertex_valid(&mesh->vertices[i])) {
            return false;
        }
    }
    return true;
}

/** Takes the static geometry of the frames that follow, or drops it. */
static int ss_set_geometry(void *self, const MoTechSceneGeometry *geo) {
    MoTechSoftScene *s = (MoTechSoftScene *)self;
    if (!s || s->in_scene) {
        return MOTECH_ERR_INVALID;
    }
    if (!geo) {
        s->geometry = (MoTechSceneGeometry){nullptr, 0};
        s->bake = (MoTechSceneBake){nullptr, 0};
        return MOTECH_OK;
    }
    if (geo->mesh_count > MAX_MESHES || (geo->mesh_count > 0 && !geo->meshes)) {
        return MOTECH_ERR_INVALID;
    }
    size_t total = 0;
    for (uint32_t i = 0; i < geo->mesh_count; i++) {
        if (!mesh_valid(&geo->meshes[i])) {
            return MOTECH_ERR_INVALID;
        }
        total += mesh_triangles(&geo->meshes[i]);
        if (total > MAX_TRIANGLES) {
            return MOTECH_ERR_FULL;
        }
    }
    s->geometry = *geo;
    s->bake = (MoTechSceneBake){nullptr, 0};
    return MOTECH_OK;
}

/** Takes the baked light of the geometry that is set, or drops it. */
static int ss_set_baked_light(void *self, const MoTechSceneBake *bake) {
    MoTechSoftScene *s = (MoTechSoftScene *)self;
    if (!s || s->in_scene || (bake && !motech_lighting_bake_valid(bake, &s->geometry))) {
        return MOTECH_ERR_INVALID;
    }
    s->bake = bake ? *bake : (MoTechSceneBake){nullptr, 0};
    return MOTECH_OK;
}

/** Takes the level light of the frames that follow, or drops it. */
static int ss_set_level_light(void *self, const MoTechLevelLight *level) {
    MoTechSoftScene *s = (MoTechSoftScene *)self;
    if (!s || s->in_scene || (level && !motech_level_light_valid(level))) {
        return MOTECH_ERR_INVALID;
    }
    s->have_level = level != nullptr;
    s->level = level ? *level : (MoTechLevelLight){0};
    return MOTECH_OK;
}

/** Sets the lighting toggles of the frames that follow. */
static int ss_set_lighting(void *self, uint32_t toggles) {
    MoTechSoftScene *s = (MoTechSoftScene *)self;
    if (!s || s->in_scene || (toggles & ~(uint32_t)MOTECH_LIGHTING_ALL) != 0) {
        return MOTECH_ERR_INVALID;
    }
    s->lighting = toggles;
    return MOTECH_OK;
}

/** Opens a frame of the size and grows the buffers to it. */
static int ss_begin_scene(void *self, uint32_t width, uint32_t height) {
    MoTechSoftScene *s = (MoTechSoftScene *)self;
    if (!s || s->in_scene || width == 0 || height == 0 || width > MAX_DIMENSION ||
        height > MAX_DIMENSION) {
        return MOTECH_ERR_INVALID;
    }
    uint64_t wanted = (uint64_t)width * height;
    if (wanted > MAX_PIXELS) {
        return MOTECH_ERR_INVALID;
    }
    size_t need = (size_t)wanted;
    if (need > s->buffer_pixels) {
        uint8_t *p = (uint8_t *)realloc(s->pixels, need * RGBA_BYTES_PER_PIXEL);
        if (!p) {
            return MOTECH_ERR_NOMEM;
        }
        s->pixels = p;
        float *c = (float *)realloc(s->color, need * RGB_CHANNELS * sizeof(float));
        if (!c) {
            return MOTECH_ERR_NOMEM;
        }
        s->color = c;
        float *d = (float *)realloc(s->depth, need * sizeof(float));
        if (!d) {
            return MOTECH_ERR_NOMEM;
        }
        s->depth = d;
        s->buffer_pixels = need;
    }
    s->width = width;
    s->height = height;
    s->light_count = 0;
    s->instance_count = 0;
    s->have_camera = false;
    s->have_environment = false;
    s->in_scene = true;
    return MOTECH_OK;
}

/** True when the camera is finite and its field of view and planes are in order. */
static bool camera_values_valid(const MoTechSceneCamera *cam) {
    return finite3(cam->position) && finite3(cam->forward) && finite3(cam->up) &&
           isfinite(cam->fov_y) && cam->fov_y > 0.0f && cam->fov_y < PI_F &&
           isfinite(cam->near_plane) && cam->near_plane > 0.0f && isfinite(cam->far_plane) &&
           cam->far_plane > cam->near_plane;
}

/** True when the forward and up directions span a view. */
static bool camera_basis_valid(const MoTechSceneCamera *cam) {
    MoTechVec3 f = motech_vec3_normalize(cam->forward);
    MoTechVec3 r = motech_vec3_normalize(motech_vec3_cross(f, cam->up));
    float up_sine = motech_vec3_length(motech_vec3_cross(f, motech_vec3_normalize(cam->up)));
    return motech_vec3_length(f) > 0.5f && motech_vec3_length(r) > 0.5f && up_sine > MIN_AXIS_SINE;
}

/** Sets the camera of the open frame. */
static int ss_set_camera(void *self, const MoTechSceneCamera *cam) {
    MoTechSoftScene *s = (MoTechSoftScene *)self;
    if (!s || !s->in_scene || !cam || !camera_values_valid(cam) || !camera_basis_valid(cam)) {
        return MOTECH_ERR_INVALID;
    }
    s->camera = *cam;
    s->have_camera = true;
    return MOTECH_OK;
}

/** Sets the ambient light and the background of the open frame. */
static int ss_set_environment(void *self, const MoTechSceneEnvironment *env) {
    MoTechSoftScene *s = (MoTechSoftScene *)self;
    if (!s || !s->in_scene || !env || !nonneg3(env->ambient) || !nonneg3(env->background)) {
        return MOTECH_ERR_INVALID;
    }
    s->environment = *env;
    s->have_environment = true;
    return MOTECH_OK;
}

/** Adds a light to the open frame. */
static int ss_submit_light(void *self, const MoTechLight *light) {
    MoTechSoftScene *s = (MoTechSoftScene *)self;
    if (!s || !s->in_scene || !motech_light_valid(light)) {
        return MOTECH_ERR_INVALID;
    }
    if (s->light_count >= MOTECH_SCENE_MAX_LIGHTS) {
        return MOTECH_ERR_FULL;
    }
    s->lights[s->light_count++] = *light;
    return MOTECH_OK;
}

/** Adds a mesh with its transform to the open frame. */
static int ss_submit_instance(void *self, const MoTechSceneInstance *inst) {
    MoTechSoftScene *s = (MoTechSoftScene *)self;
    if (!s || !s->in_scene || !inst || !mesh_valid(inst->mesh) ||
        (inst->material_override && !motech_material_valid(inst->material_override))) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < MAT4_CELLS; i++) {
        if (!isfinite(inst->transform.m[i])) {
            return MOTECH_ERR_INVALID;
        }
    }
    if (s->instance_count >= MOTECH_SCENE_MAX_INSTANCES) {
        return MOTECH_ERR_FULL;
    }
    s->instances[s->instance_count++] = *inst;
    return MOTECH_OK;
}

/** Places triangle `number` of a mesh in the world with its baked light, if it has any. */
static void place_triangle(SceneTri *out, const MoTechSceneMesh *mesh, size_t number,
                           const MoTechMat4 *xf, const MoTechVec3 *baked) {
    for (size_t k = 0; k < CORNERS; k++) {
        size_t idx = mesh->indices ? mesh->indices[number * CORNERS + k] : number * CORNERS + k;
        const MoTechSceneVertex *vtx = &mesh->vertices[idx];
        out->p[k] = motech_mat4_point(xf, vtx->position);
        out->n[k] = motech_vec3_normalize(motech_mat4_direction(xf, vtx->normal));
        out->vertex[k] = vtx;
        out->baked[k] = baked ? baked[idx] : (MoTechVec3){0.0f, 0.0f, 0.0f};
    }
    out->has_bake = baked != nullptr;
    out->frame = motech_lighting_frame(out->p, out->vertex);
}

/** The triangles of the scene. It stops past the limit, so that a 32 bit count cannot wrap. */
static size_t scene_triangles(const MoTechSoftScene *s) {
    size_t count = 0;
    for (uint32_t i = 0; i < s->geometry.mesh_count; i++) {
        count += mesh_triangles(&s->geometry.meshes[i]);
    }
    for (uint32_t i = 0; i < s->instance_count && count <= MAX_TRIANGLES; i++) {
        count += mesh_triangles(s->instances[i].mesh);
    }
    return count;
}

/** Places mesh `m` of the frame, static meshes first, and returns the triangles it wrote. */
static size_t place_mesh(const MoTechSoftScene *s, uint32_t m, SceneTri *out) {
    bool is_instance = m >= s->geometry.mesh_count;
    const MoTechSceneInstance *inst =
        is_instance ? &s->instances[m - s->geometry.mesh_count] : nullptr;
    const MoTechSceneMesh *mesh = is_instance ? inst->mesh : &s->geometry.meshes[m];
    const MoTechMaterial *mat =
        inst && inst->material_override ? inst->material_override : &mesh->material;
    MoTechMat4 identity = motech_mat4_identity();
    const MoTechMat4 *xf = inst ? &inst->transform : &identity;
    const MoTechVec3 *baked =
        !is_instance && s->bake.mesh_count > 0 ? s->bake.mesh_light[m] : nullptr;
    size_t tri_count = mesh_triangles(mesh);
    for (size_t t = 0; t < tri_count; t++) {
        place_triangle(&out[t], mesh, t, xf, baked);
        out[t].material = mat;
    }
    return tri_count;
}

/** Puts the triangles in world space, static map first and instances in submission order. */
static int build_triangles(MoTechSoftScene *s, size_t *count_out) {
    size_t count = scene_triangles(s);
    if (count > MAX_TRIANGLES) {
        return MOTECH_ERR_FULL;
    }
    if (count > s->tri_capacity) {
        SceneTri *t = (SceneTri *)realloc(s->tris, count * sizeof(SceneTri));
        if (!t) {
            return MOTECH_ERR_NOMEM;
        }
        s->tris = t;
        s->tri_capacity = count;
    }
    size_t at = 0;
    uint32_t total = s->geometry.mesh_count + s->instance_count;
    for (uint32_t m = 0; m < total; m++) {
        at += place_mesh(s, m, s->tris + at);
    }
    *count_out = at;
    return MOTECH_OK;
}

/** Mixes what three vertices carry for their surface with one weight for each. */
static MoTechSurfacePoint mix_points(const MoTechSurfacePoint point[CORNERS],
                                     const float weight[CORNERS]) {
    MoTechSurfacePoint r = {0};
    for (size_t k = 0; k < CORNERS; k++) {
        r.u += point[k].u * weight[k];
        r.v += point[k].v * weight[k];
        for (size_t i = 0; i <= ALPHA; i++) {
            r.color[i] += point[k].color[i] * weight[k];
        }
    }
    return r;
}

/** Reads what a corner of a triangle carries for its surface. */
static MoTechSurfacePoint corner_point(const SceneTri *t, size_t corner) {
    const MoTechSceneVertex *v = t->vertex[corner];
    return (MoTechSurfacePoint){
        v->u, v->v, {v->color[0], v->color[1], v->color[2], v->color[ALPHA]}};
}

/** The opacity where a ray meets a triangle, at the weights u and v of corners 1 and 2. */
static float opacity_at(const MoTechSrgbTable *srgb, const SceneTri *t, float u, float v) {
    if (t->material->alpha_mode == MOTECH_SCENE_ALPHA_OPAQUE) {
        return 1.0f;
    }
    const MoTechSurfacePoint corner[CORNERS] = {corner_point(t, 0), corner_point(t, 1),
                                                corner_point(t, 2)};
    const float weight[CORNERS] = {1.0f - u - v, u, v};
    MoTechSurfacePoint point = mix_points(corner, weight);
    return motech_surface_color(t->material, srgb, &point).opacity;
}

/** Where a ray meets a triangle: the distance and the weights of corners 1 and 2. */
typedef struct RayHit {
    float distance, u, v;
} RayHit;

/** Finds where the line of a ray crosses a triangle, false when it misses. */
static bool ray_hit(const SceneTri *t, MoTechVec3 origin, MoTechVec3 dir, RayHit *out) {
    MoTechVec3 e1 = motech_vec3_sub(t->p[1], t->p[0]);
    MoTechVec3 e2 = motech_vec3_sub(t->p[2], t->p[0]);
    MoTechVec3 pv = motech_vec3_cross(dir, e2);
    float det = motech_vec3_dot(e1, pv);
    if (fabsf(det) < MIN_DETERMINANT_UNITS3) {
        return false;
    }
    float inv = 1.0f / det;
    MoTechVec3 tv = motech_vec3_sub(origin, t->p[0]);
    float u = motech_vec3_dot(tv, pv) * inv;
    if (u < 0.0f || u > 1.0f) {
        return false;
    }
    MoTechVec3 qv = motech_vec3_cross(tv, e1);
    float v = motech_vec3_dot(dir, qv) * inv;
    if (v < 0.0f || u + v > 1.0f) {
        return false;
    }
    *out = (RayHit){motech_vec3_dot(e2, qv) * inv, u, v};
    return true;
}

/** The fraction of the light that reaches `origin` along `dir` for `dist`, from 0 to 1. */
static float shadow_transmittance(const MoTechSoftScene *s, size_t count, MoTechVec3 origin,
                                  MoTechVec3 dir, float dist) {
    float visible = 1.0f;
    for (size_t i = 0; i < count; i++) {
        const SceneTri *t = &s->tris[i];
        RayHit hit;
        if ((t->material->flags & MOTECH_SURFACE_CAST_SHADOW) == 0 ||
            !ray_hit(t, origin, dir, &hit)) {
            continue;
        }
        if (hit.distance > SHADOW_EPSILON && hit.distance < dist - SHADOW_EPSILON) {
            visible *= 1.0f - opacity_at(&s->srgb, t, hit.u, hit.v);
            if (visible <= MIN_VISIBLE_RATIO) {
                return 0.0f;
            }
        }
    }
    return visible;
}

/** One point of a surface as the lights see it. */
typedef struct ShadePoint {
    MoTechVec3 position;
    MoTechVec3 normal; /* of the vertices, for the side and the shadow rays */
    MoTechVec3 bumped; /* after the normal map, for the light itself */
    MoTechVec3 view;
    MoTechVec3 baked;
    bool has_bake;
} ShadePoint;

/** The rays from a point to a source with a size. */
typedef struct SourceDisc {
    MoTechVec3 origin;
    MoTechVec3 center; /* from the origin */
    MoTechVec3 right, up;
    float radius;
    bool sun;
} SourceDisc;

/** The mean light of `rays` rays that are spread evenly over a source. */
static float disc_visibility(const MoTechSoftScene *s, size_t count, const SourceDisc *disc,
                             uint32_t rays) {
    float sum = 0.0f;
    for (uint32_t i = 0; i < rays; i++) {
        float reach = disc->radius * sqrtf(((float)i + 0.5f) / (float)rays);
        float angle = (float)i * GOLDEN_ANGLE_RADIANS;
        MoTechVec3 aside = motech_vec3_add(motech_vec3_scale(disc->right, reach * cosf(angle)),
                                           motech_vec3_scale(disc->up, reach * sinf(angle)));
        MoTechVec3 ray = motech_vec3_add(disc->center, aside);
        /* What lies inside the source shades nothing. */
        float length = disc->sun ? FAR_DISTANCE : motech_vec3_length(ray) - disc->radius;
        sum += shadow_transmittance(s, count, disc->origin, motech_vec3_normalize(ray), length);
    }
    return sum / (float)rays;
}

/** The share of a lamp with a size, or of a wide sun, that reaches a point past the triangles. */
static float source_visibility(const MoTechSoftScene *s, size_t count, const MoTechLight *light,
                               MoTechVec3 origin, const MoTechLightSample *sample) {
    if (!(light->source_radius > 0.0f)) {
        return shadow_transmittance(s, count, origin, sample->to_light, sample->distance);
    }
    bool sun = light->type == MOTECH_LIGHT_DIRECTIONAL;
    SourceDisc disc = {.origin = origin,
                       .center = sun ? sample->to_light : motech_vec3_sub(light->position, origin),
                       .right = side_of(sample->to_light),
                       .radius = light->source_radius,
                       .sun = sun};
    disc.up = motech_vec3_cross(sample->to_light, disc.right);
    float visible = disc_visibility(s, count, &disc, SOURCE_RAYS);
    /* In a half shade few rays would show as steps, one hard edge for each ray. */
    bool half_shade = visible > 0.0f && visible < 1.0f;
    return half_shade ? disc_visibility(s, count, &disc, HALF_SHADE_RAYS) : visible;
}

/** The level light when there is one and the dynamic lights are on. */
static MOTECH_NULLABLE(const MoTechLevelLight *) level_of(const MoTechSoftScene *s) {
    return s->have_level && (s->lighting & MOTECH_LIGHTING_DYNAMIC) != 0 ? &s->level : nullptr;
}

/** Gives a sample the weight that the style of the level has for this light. */
static void weigh_sample(const MoTechLevelLight *level, const MoTechLight *light,
                         MoTechLightSample *sample) {
    if ((light->flags & MOTECH_LIGHT_EFFECT) == 0) {
        MoTechLightPart part = light->type == MOTECH_LIGHT_DIRECTIONAL ? MOTECH_LIGHT_PART_SUNS
                                                                       : MOTECH_LIGHT_PART_LAMPS;
        sample->radiance = motech_light_style_weigh(&level->style, part, sample->radiance);
    }
}

/** What one light sends from a point to the eye, black when it does not reach the point. */
static MoTechVec3 light_point(const MoTechSoftScene *s, size_t tri_count, const MoTechMaterial *mat,
                              const ShadePoint *at, const MoTechLight *light) {
    const MoTechLevelLight *level = level_of(s);
    MoTechLightSample sample;
    if (!motech_lighting_reaches(s->lighting, light) ||
        !motech_light_sample(light, at->position, &sample) ||
        !(motech_vec3_dot(at->normal, sample.to_light) > 0.0f) ||
        !(motech_vec3_dot(at->bumped, sample.to_light) > 0.0f)) {
        return motech_vec3(0.0f, 0.0f, 0.0f);
    }
    if (level) {
        weigh_sample(level, light, &sample);
    }
    if ((s->lighting & MOTECH_LIGHTING_SHADOWS) != 0 &&
        (mat->flags & MOTECH_SURFACE_RECEIVE_SHADOW) != 0 &&
        (light->flags & MOTECH_LIGHT_CAST_SHADOW) != 0) {
        MoTechVec3 origin =
            motech_vec3_add(at->position, motech_vec3_scale(at->normal, SHADOW_BIAS));
        float visible = source_visibility(s, tri_count, light, origin, &sample);
        sample.radiance = motech_vec3_scale(sample.radiance, visible);
        if (level && light->type == MOTECH_LIGHT_DIRECTIONAL) {
            sample.radiance = motech_vec3_add(
                sample.radiance, motech_vec3_scale(level->shadow_tint, 1.0f - visible));
        }
    }
    return motech_pbr_shade(mat, at->bumped, at->view, &sample);
}

/** The irradiance from all sides. A bake holds the sky already, so it takes the place of both. */
static MoTechVec3 surrounding_light(const MoTechSoftScene *s, const ShadePoint *at) {
    const MoTechLevelLight *level = level_of(s);
    MoTechVec3 reach = s->environment.ambient;
    if (at->has_bake && (s->lighting & MOTECH_LIGHTING_BAKED) != 0) {
        reach = motech_vec3_add(reach, at->baked);
    } else if (level) {
        reach = motech_vec3_add(reach, motech_level_light_ambient(level, at->bumped));
    }
    return held_radiance3(reach); /* infinity times a black base would be lost */
}

/** The radiance of a point: its own glow, the light from all sides and every light. */
static MoTechVec3 shade_point(const MoTechSoftScene *s, size_t tri_count, const MoTechMaterial *mat,
                              const ShadePoint *at) {
    const MoTechLevelLight *level = level_of(s);
    MoTechVec3 reach = surrounding_light(s, at);
    MoTechVec3 out = {reach.x * mat->base_color.x, reach.y * mat->base_color.y,
                      reach.z * mat->base_color.z};
    for (uint32_t i = 0; i < s->light_count; i++) {
        out = motech_vec3_add(out, light_point(s, tri_count, mat, at, &s->lights[i]));
    }
    if (level) {
        if ((mat->flags & MOTECH_SURFACE_RIM) != 0) {
            out = motech_vec3_add(out, motech_level_light_rim(level, at->bumped, at->view));
        }
        out = held_radiance3(motech_vec3_scale(held_radiance3(out), level->exposure));
        out = motech_light_bend(out, level->ceiling);
    }
    return motech_vec3_add(out, mat->emissive);
}

/** A vertex in camera space with the attributes the shader needs. */
typedef struct CamVertex {
    float x, y, z; /* z is the distance along the view direction */
    MoTechVec3 world;
    MoTechVec3 normal;
    MoTechVec3 baked;
    MoTechSurfacePoint surface;
} CamVertex;

/** How a frame maps camera space onto its pixels. */
typedef struct Projection {
    MoTechVec3 eye, right, up, forward;
    float scale_x, scale_y; /* pixels per unit of x / z and y / z */
    float half_w, half_h;
} Projection;

/** The vertex the share t of the way from a to b. */
static CamVertex lerp_vertex(const CamVertex *a, const CamVertex *b, float t) {
    CamVertex r;
    r.x = a->x + (b->x - a->x) * t;
    r.y = a->y + (b->y - a->y) * t;
    r.z = a->z + (b->z - a->z) * t;
    r.world = motech_vec3_add(a->world, motech_vec3_scale(motech_vec3_sub(b->world, a->world), t));
    r.normal =
        motech_vec3_add(a->normal, motech_vec3_scale(motech_vec3_sub(b->normal, a->normal), t));
    r.baked = motech_vec3_add(a->baked, motech_vec3_scale(motech_vec3_sub(b->baked, a->baked), t));
    const MoTechSurfacePoint ends[CORNERS] = {a->surface, b->surface, {}};
    const float weight[CORNERS] = {1.0f - t, t, 0.0f};
    r.surface = mix_points(ends, weight);
    return r;
}

/** A point on the screen in pixels. */
typedef struct ScreenPoint {
    float x, y;
} ScreenPoint;

/** Evaluates the edge function from a to b at the pixel center px, py in plain float math. */
static float edge_directed(ScreenPoint a, ScreenPoint b, float px, float py) {
    return (b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x);
}

/**
 * The edge function is always evaluated from the lower endpoint to the higher one, then negated
 * for the other direction. Two triangles that share an edge walk it in opposite directions, so
 * they now read exactly opposite values at every pixel: no pixel on the edge is lost to rounding
 * or drawn twice, however far from the origin the edge lies.
 */
static float edge_fn(ScreenPoint a, ScreenPoint b, float px, float py) {
    bool forward = a.x < b.x || (a.x == b.x && a.y <= b.y);
    return forward ? edge_directed(a, b, px, py) : -edge_directed(b, a, px, py);
}

/** Blends one vector attribute of the corners with perspective correct weights. */
static MoTechVec3 attr3(const MoTechVec3 a[CORNERS], const CamVertex *v, const float w[CORNERS],
                        float z) {
    MoTechVec3 sum = {0.0f, 0.0f, 0.0f};
    for (size_t i = 0; i < CORNERS; i++) {
        sum = motech_vec3_add(sum, motech_vec3_scale(a[i], w[i] / v[i].z));
    }
    return motech_vec3_scale(sum, z);
}

/** One clipped triangle on its way to the pixels. */
typedef struct Patch {
    const Projection *projection;
    const MoTechMaterial *material;
    const CamVertex *corner; /* three of them */
    const SceneTri *tri;     /* for the tangent frame */
    size_t tri_count;        /* of the scene, for the shadows */
    MoTechVec3 face;         /* the normal of the triangle, toward the eye */
    bool flip;               /* the eye sees the back */
} Patch;

/** The normal after the normal map. Without the toggle or a map it stays. */
static MoTechVec3 bump_normal(const MoTechSoftScene *s, const Patch *patch, MoTechVec3 n,
                              const MoTechSurfacePoint *point) {
    if ((s->lighting & MOTECH_LIGHTING_BUMP) == 0 || !patch->material->normal_map) {
        return n;
    }
    MoTechVec3 map = motech_surface_normal(patch->material, &s->srgb, point);
    return motech_lighting_bump(&patch->tri->frame, n, map);
}

/** One covered pixel of a patch: its corner weights, its depth and its surface point. */
typedef struct Fragment {
    const float *weight; /* three of them */
    float z;
    const MoTechSurfacePoint *point;
} Fragment;

/** The light a point of a patch sends to the eye. */
static MoTechVec3 light_patch(const MoTechSoftScene *s, const Patch *patch,
                              const Fragment *fragment, MoTechVec3 color) {
    const float *w = fragment->weight;
    float z = fragment->z;
    if ((patch->material->flags & MOTECH_SURFACE_UNLIT) != 0) {
        return color;
    }
    const CamVertex *v = patch->corner;
    const MoTechVec3 world[CORNERS] = {v[0].world, v[1].world, v[2].world};
    const MoTechVec3 normals[CORNERS] = {v[0].normal, v[1].normal, v[2].normal};
    const MoTechVec3 baked[CORNERS] = {v[0].baked, v[1].baked, v[2].baked};
    ShadePoint at = {.position = attr3(world, v, w, z),
                     .normal = motech_vec3_normalize(attr3(normals, v, w, z)),
                     .baked = attr3(baked, v, w, z),
                     .has_bake = patch->tri->has_bake};
    if (patch->flip) {
        at.normal = motech_vec3_scale(at.normal, -1.0f);
    }
    if (!(motech_vec3_length(at.normal) > 0.5f)) {
        at.normal = patch->face;
    }
    at.bumped = bump_normal(s, patch, at.normal, fragment->point);
    at.view = motech_vec3_normalize(motech_vec3_sub(patch->projection->eye, at.position));
    MoTechMaterial surface = *patch->material;
    surface.base_color = color;
    return shade_point(s, patch->tri_count, &surface, &at);
}

/** Shades the pixel `at` of a patch and stores or blends it. */
static void draw_pixel(MoTechSoftScene *s, const Patch *patch, const float w[CORNERS], float z,
                       size_t at) {
    const CamVertex *v = patch->corner;
    const MoTechSurfacePoint corner[CORNERS] = {v[0].surface, v[1].surface, v[2].surface};
    const float weight[CORNERS] = {w[0] / v[0].z * z, w[1] / v[1].z * z, w[2] / v[2].z * z};
    MoTechSurfacePoint point = mix_points(corner, weight);
    MoTechSurfaceColor surface = motech_surface_color(patch->material, &s->srgb, &point);
    if (!(surface.opacity > 0.0f)) {
        return;
    }
    const Fragment fragment = {w, z, &point};
    MoTechVec3 c = held_radiance3(light_patch(s, patch, &fragment, surface.color));
    float *dst = &s->color[at * RGB_CHANNELS];
    if (patch->material->alpha_mode == MOTECH_SCENE_ALPHA_BLEND) {
        dst[0] += (c.x - dst[0]) * surface.opacity;
        dst[1] += (c.y - dst[1]) * surface.opacity;
        dst[2] += (c.z - dst[2]) * surface.opacity;
        return;
    }
    dst[0] = c.x;
    dst[1] = c.y;
    dst[2] = c.z;
    s->depth[at] = z;
}

/** A patch as it lies on the screen, ready to be walked pixel by pixel. */
typedef struct Raster {
    ScreenPoint sp[CORNERS];
    float inv_area;
    bool owns[CORNERS]; /* a pixel center on this edge belongs to this triangle */
} Raster;

/** Projects the corners and finds which edges the triangle owns, false when it covers nothing. */
static bool raster_of(const Patch *patch, Raster *out) {
    const Projection *pr = patch->projection;
    const CamVertex *v = patch->corner;
    ScreenPoint *sp = out->sp;
    for (size_t i = 0; i < CORNERS; i++) {
        sp[i].x = pr->half_w + v[i].x / v[i].z * pr->scale_x;
        sp[i].y = pr->half_h - v[i].y / v[i].z * pr->scale_y;
        if (!isfinite(sp[i].x) || !isfinite(sp[i].y)) {
            return false;
        }
    }
    float area = edge_fn(sp[0], sp[1], sp[2].x, sp[2].y);
    if (!(fabsf(area) > MIN_TRIANGLE_AREA_PIXELS2)) {
        return false;
    }
    out->inv_area = 1.0f / area;
    for (size_t i = 0; i < CORNERS; i++) {
        ScreenPoint a = sp[(i + 1) % CORNERS];
        ScreenPoint b = sp[(i + 2) % CORNERS];
        if (area < 0.0f) {
            ScreenPoint t = a;
            a = b;
            b = t;
        }
        out->owns[i] = b.y < a.y || (b.y == a.y && b.x > a.x);
    }
    return true;
}

/** Weighs a pixel center, false outside. A center on a shared edge belongs to one triangle. */
static bool covers(const Raster *r, float px, float py, float w[CORNERS]) {
    bool inside = true;
    for (size_t i = 0; i < CORNERS; i++) {
        w[i] = edge_fn(r->sp[(i + 1) % CORNERS], r->sp[(i + 2) % CORNERS], px, py) * r->inv_area;
        inside = inside && (w[i] > 0.0f || (w[i] == 0.0f && r->owns[i]));
    }
    return inside;
}

/** Draws the pixel at x and y when the patch covers it in front of what is there. */
static void draw_covered(MoTechSoftScene *s, const Patch *patch, const Raster *r, uint32_t x,
                         uint32_t y) {
    float w[CORNERS];
    if (!covers(r, (float)x + 0.5f, (float)y + 0.5f, w)) {
        return;
    }
    const CamVertex *v = patch->corner;
    float inv_z = w[0] / v[0].z + w[1] / v[1].z + w[2] / v[2].z;
    float z = 1.0f / inv_z;
    size_t at = (size_t)y * s->width + x;
    if (z < s->depth[at] && !(z > s->camera.far_plane)) {
        draw_pixel(s, patch, w, z, at);
    }
}

/** Draws the pixels a patch covers in front of what is there. */
static void draw_clipped(MoTechSoftScene *s, const Patch *patch) {
    Raster r;
    if (!raster_of(patch, &r)) {
        return;
    }
    const ScreenPoint *sp = r.sp;
    float fw = (float)s->width, fh = (float)s->height;
    float minx = clampf(floorf(fminf(sp[0].x, fminf(sp[1].x, sp[2].x))), 0.0f, fw);
    float maxx = clampf(ceilf(fmaxf(sp[0].x, fmaxf(sp[1].x, sp[2].x))), 0.0f, fw);
    float miny = clampf(floorf(fminf(sp[0].y, fminf(sp[1].y, sp[2].y))), 0.0f, fh);
    float maxy = clampf(ceilf(fmaxf(sp[0].y, fmaxf(sp[1].y, sp[2].y))), 0.0f, fh);
    for (uint32_t y = (uint32_t)miny; y < (uint32_t)maxy; y++) {
        for (uint32_t x = (uint32_t)minx; x < (uint32_t)maxx; x++) {
            draw_covered(s, patch, &r, x, y);
        }
    }
}

/** Culls, clips and draws one triangle of the scene. */
static void draw_triangle(MoTechSoftScene *s, const Projection *pr, size_t tri_count,
                          const SceneTri *tri) {
    MoTechVec3 gn = motech_vec3_cross(motech_vec3_sub(tri->p[1], tri->p[0]),
                                      motech_vec3_sub(tri->p[2], tri->p[0]));
    bool front = motech_vec3_dot(gn, motech_vec3_sub(pr->eye, tri->p[0])) > 0.0f;
    if (!front && (tri->material->flags & MOTECH_SURFACE_DOUBLE_SIDED) == 0) {
        return;
    }
    MoTechVec3 face = motech_vec3_normalize(gn);
    if (!front) {
        face = motech_vec3_scale(face, -1.0f);
    }
    Patch patch = {.projection = pr,
                   .material = tri->material,
                   .tri = tri,
                   .tri_count = tri_count,
                   .face = face,
                   .flip = !front};
    CamVertex cv[CORNERS];
    for (size_t i = 0; i < CORNERS; i++) {
        MoTechVec3 d = motech_vec3_sub(tri->p[i], pr->eye);
        cv[i] = (CamVertex){motech_vec3_dot(d, pr->right),
                            motech_vec3_dot(d, pr->up),
                            motech_vec3_dot(d, pr->forward),
                            tri->p[i],
                            tri->n[i],
                            tri->baked[i],
                            corner_point(tri, i)};
    }
    /* clip against the near plane, a triangle becomes a polygon of at most four corners */
    CamVertex poly[CLIP_CAPACITY_VERTICES];
    size_t n = 0;
    float near_plane = s->camera.near_plane;
    for (size_t i = 0; i < CORNERS; i++) {
        const CamVertex *cur = &cv[i];
        const CamVertex *nxt = &cv[(i + 1) % CORNERS];
        bool in_cur = cur->z >= near_plane;
        bool in_nxt = nxt->z >= near_plane;
        if (in_cur) {
            poly[n++] = *cur;
        }
        if (in_cur != in_nxt) {
            poly[n] = lerp_vertex(cur, nxt, (near_plane - cur->z) / (nxt->z - cur->z));
            /* rounding along a long edge must not leave the cut at or behind the eye */
            poly[n++].z = near_plane;
        }
    }
    for (size_t i = 1; i + 1 < n; i++) {
        CamVertex corner[CORNERS] = {poly[0], poly[i], poly[i + 1]};
        patch.corner = corner;
        draw_clipped(s, &patch);
    }
}

/** Draws the blended triangles, or the others, in submit order. */
static void draw_triangles(MoTechSoftScene *s, const Projection *pr, size_t tri_count,
                           bool blended) {
    for (size_t i = 0; i < tri_count; i++) {
        const SceneTri *tri = &s->tris[i];
        if ((tri->material->alpha_mode == MOTECH_SCENE_ALPHA_BLEND) == blended) {
            draw_triangle(s, pr, tri_count, tri);
        }
    }
}

/** Encodes a linear channel as a display byte. */
static uint8_t encode(float linear) {
    float v = linear > 0.0f ? sqrtf(clampf(linear, 0.0f, 1.0f)) : 0.0f;
    return (uint8_t)(v * (float)MAX_CHANNEL_LEVEL + 0.5f);
}

/** Draws the frame, the opaque triangles first and the blended ones after them. */
static int ss_end_scene(void *self) {
    MoTechSoftScene *s = (MoTechSoftScene *)self;
    if (!s || !s->in_scene || !s->have_camera || !s->have_environment) {
        return MOTECH_ERR_INVALID;
    }
    size_t tri_count = 0;
    int rc = build_triangles(s, &tri_count);
    if (rc != MOTECH_OK) {
        /* no call takes a submission back, so an open scene could never end */
        s->in_scene = false;
        s->have_frame = false;
        return rc;
    }
    size_t pixels = (size_t)s->width * s->height;
    for (size_t i = 0; i < pixels; i++) {
        s->color[i * RGB_CHANNELS] = s->environment.background.x;
        s->color[i * RGB_CHANNELS + 1u] = s->environment.background.y;
        s->color[i * RGB_CHANNELS + 2u] = s->environment.background.z;
        s->depth[i] = FAR_DISTANCE;
    }
    Projection pr;
    pr.eye = s->camera.position;
    pr.forward = motech_vec3_normalize(s->camera.forward);
    pr.right = motech_vec3_normalize(motech_vec3_cross(pr.forward, s->camera.up));
    pr.up = motech_vec3_cross(pr.right, pr.forward);
    float th = tanf(s->camera.fov_y * 0.5f);
    float aspect = (float)s->width / (float)s->height;
    pr.half_w = (float)s->width * 0.5f;
    pr.half_h = (float)s->height * 0.5f;
    pr.scale_y = pr.half_h / th;
    pr.scale_x = pr.half_w / (th * aspect);
    draw_triangles(s, &pr, tri_count, false);
    draw_triangles(s, &pr, tri_count, true);
    for (size_t i = 0; i < pixels; i++) {
        s->pixels[i * RGBA_BYTES_PER_PIXEL] = encode(s->color[i * RGB_CHANNELS]);
        s->pixels[i * RGBA_BYTES_PER_PIXEL + 1u] = encode(s->color[i * RGB_CHANNELS + 1u]);
        s->pixels[i * RGBA_BYTES_PER_PIXEL + 2u] = encode(s->color[i * RGB_CHANNELS + 2u]);
        s->pixels[i * RGBA_BYTES_PER_PIXEL + ALPHA] = MAX_CHANNEL_LEVEL;
    }
    s->in_scene = false;
    s->have_frame = true;
    return MOTECH_OK;
}

/** Copies the pixels of the last drawn frame. */
static int ss_readback(void *self, uint8_t *out, size_t capacity, uint32_t *width,
                       uint32_t *height) {
    MoTechSoftScene *s = (MoTechSoftScene *)self;
    if (!s || !s->have_frame || s->in_scene) {
        return MOTECH_ERR_INVALID;
    }
    if (width) {
        *width = s->width;
    }
    if (height) {
        *height = s->height;
    }
    size_t need = (size_t)s->width * s->height * RGBA_BYTES_PER_PIXEL;
    if (!out || capacity < need) {
        return MOTECH_ERR_FULL;
    }
    memcpy(out, s->pixels, need);
    return MOTECH_OK;
}

bool motech_scene_api_complete(const MoTechSceneApi *a) {
    return a && a->set_geometry && a->set_baked_light && a->set_level_light && a->set_lighting &&
           a->begin_scene && a->set_camera && a->set_environment && a->submit_light &&
           a->submit_instance && a->end_scene && a->readback_rgba;
}

MoTechSoftScene *motech_soft_scene_create(void) {
    MoTechSoftScene *s = (MoTechSoftScene *)calloc(1, sizeof(MoTechSoftScene));
    if (!s) {
        return nullptr;
    }
    motech_surface_srgb(&s->srgb);
    s->lighting = MOTECH_LIGHTING_ALL;
    s->api = (MoTechSceneApi){s,
                              ss_set_geometry,
                              ss_set_baked_light,
                              ss_set_level_light,
                              ss_set_lighting,
                              ss_begin_scene,
                              ss_set_camera,
                              ss_set_environment,
                              ss_submit_light,
                              ss_submit_instance,
                              ss_end_scene,
                              ss_readback};
    return s;
}

void motech_soft_scene_destroy(MoTechSoftScene *s) {
    if (s) {
        free(s->pixels);
        free(s->color);
        free(s->depth);
        free(s->tris);
        free(s);
    }
}

const MoTechSceneApi *motech_soft_scene_api(const MoTechSoftScene *s) {
    return s ? &s->api : nullptr;
}

int motech_soft_scene_present(const MoTechSoftScene *s, const MoTechRendererApi *renderer) {
    if (!s || !s->have_frame || s->in_scene || !motech_renderer_api_complete(renderer)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechImage image = {s->width, s->height, s->pixels};
    MoTechQuad quad = {{0.0f, 0.0f, (float)s->width, (float)s->height},
                       {0.0f, 0.0f, 0.0f, 0.0f},
                       &image,
                       OPAQUE_WHITE};
    return renderer->draw_quad(renderer->self, &quad);
}

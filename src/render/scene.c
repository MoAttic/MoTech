#include "motech/scene.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "lighting.h"
#include "surface.h"

constexpr float PI_F = 3.14159265358979f, FAR_DISTANCE = 1.0e30f, MIN_ROUGHNESS = 0.04f;
constexpr float SHADOW_BIAS = 2.0e-3f, SHADOW_EPSILON = 1.0e-4f, MIN_ATTENUATION_DENOM = 1.0e-4f;
/* The least sine of the angle between forward and up. Rounding noise lies far below it. */
constexpr float MIN_UP_SINE = 1.0e-5f;
constexpr uint32_t MAX_DIMENSION = MOTECH_RENDER_MAX_DIMENSION;
constexpr size_t RGB_CHANNELS = 3, RGBA_BYTES_PER_PIXEL = 4, CLIP_CAPACITY_VERTICES = 6;
/* Bytes held per pixel by the three buffers: RGBA8, three float channels and one float depth. */
constexpr size_t BYTES_PER_PIXEL = RGBA_BYTES_PER_PIXEL + (RGB_CHANNELS + 1) * sizeof(float);
constexpr size_t MAX_MESHES = (size_t)1 << 16, MAX_TRIANGLES = (size_t)1 << 20;
constexpr size_t CORNERS = 3, ALPHA = 3; /* alpha is the last channel of a color */
constexpr uint8_t MAX_CHANNEL_LEVEL = 255;
constexpr MoTechColor OPAQUE_WHITE = {255, 255, 255, 255};
/* A matrix is column major. CELL_XY is the cell of row x and column y, T is the translation. */
constexpr size_t MAT4_SIDE_CELLS = 4, MAT4_CELLS = 16, CELL_WT = 15;
constexpr size_t CELL_XX = 0, CELL_YX = 1, CELL_ZX = 2, CELL_XY = 4, CELL_YY = 5, CELL_ZY = 6;
constexpr size_t CELL_XZ = 8, CELL_YZ = 9, CELL_ZZ = 10, CELL_XT = 12, CELL_YT = 13, CELL_ZT = 14;
/* Below these a vector gives no direction, a light no distance and a cone no soft edge. */
constexpr float MIN_DIRECTION_LENGTH_UNITS = 1.0e-6f, MIN_LIGHT_DISTANCE_UNITS = 1.0e-6f;
constexpr float MIN_CONE_SPAN_COSINE = 1.0e-6f, MIN_VIEW_COSINE = 1.0e-4f;
constexpr float SMOOTHSTEP_SLOPE_RATIO = 3.0f, SPECULAR_DENOM_RATIO = 4.0f;
/* The Schlick k of direct light over (roughness + 1) squared, and a dielectric seen head on. */
constexpr float SCHLICK_K_RATIO = 0.125f, DIELECTRIC_REFLECTANCE_RATIO = 0.04f;
constexpr float MIN_DETERMINANT_UNITS3 = 1.0e-12f, MIN_TRIANGLE_AREA_PIXELS2 = 1.0e-6f;
constexpr float MIN_VISIBLE_RATIO = 0.001f;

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

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static float maxf(float a, float b) {
    return a > b ? a : b;
}

static bool finite3(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

static bool nonneg3(MoTechVec3 v) {
    return finite3(v) && v.x >= 0.0f && v.y >= 0.0f && v.z >= 0.0f;
}

/** Holds radiance in the float range, so that no blend subtracts infinity. A lost one gives 0. */
static float held_radiance(float v) {
    return v > 0.0f ? fminf(v, FLT_MAX) : 0.0f;
}

/** Holds every channel of a radiance in the float range. */
static MoTechVec3 held_radiance3(MoTechVec3 v) {
    return (MoTechVec3){held_radiance(v.x), held_radiance(v.y), held_radiance(v.z)};
}

/* Lights. */

MoTechAttenuation motech_attenuation_inverse_square(float range) {
    return (MoTechAttenuation){0.0f, 0.0f, 1.0f, range};
}

static bool attenuation_valid(const MoTechAttenuation *a) {
    return isfinite(a->constant) && isfinite(a->linear) && isfinite(a->quadratic) &&
           isfinite(a->range) && a->constant >= 0.0f && a->linear >= 0.0f && a->quadratic >= 0.0f &&
           a->range >= 0.0f && (a->constant + a->linear + a->quadratic) > 0.0f;
}

/* The rectangle's up axis, perpendicular to both the normal and `right`. */
static MoTechVec3 area_up(const MoTechLight *l, MoTechVec3 normal, MoTechVec3 *right) {
    MoTechVec3 r =
        motech_vec3_sub(l->right, motech_vec3_scale(normal, motech_vec3_dot(l->right, normal)));
    *right = motech_vec3_normalize(r);
    return motech_vec3_cross(normal, *right);
}

bool motech_light_valid(const MoTechLight *l) {
    if (!l || (int)l->type < MOTECH_LIGHT_DIRECTIONAL || (int)l->type > MOTECH_LIGHT_AREA ||
        !nonneg3(l->color) || !isfinite(l->intensity) || l->intensity < 0.0f ||
        !finite3(l->position) || !finite3(l->direction) || !finite3(l->right) ||
        !finite3(motech_vec3_scale(l->color, l->intensity))) {
        return false;
    }
    if (l->type == MOTECH_LIGHT_DIRECTIONAL) {
        /* a direction too long to normalize would be valid but never light anything */
        return motech_vec3_length(l->direction) > MIN_DIRECTION_LENGTH_UNITS &&
               motech_vec3_length(motech_vec3_normalize(l->direction)) > 0.5f;
    }
    if (!attenuation_valid(&l->attenuation)) {
        return false;
    }
    if (l->type == MOTECH_LIGHT_POINT) {
        return true;
    }
    MoTechVec3 n = motech_vec3_normalize(l->direction);
    if (!(motech_vec3_length(n) > 0.5f)) {
        return false;
    }
    if (l->type == MOTECH_LIGHT_SPOT) {
        return isfinite(l->inner_cone) && isfinite(l->outer_cone) && l->inner_cone >= 0.0f &&
               l->inner_cone <= l->outer_cone && l->outer_cone <= PI_F * 0.5f;
    }
    MoTechVec3 r;
    (void)area_up(l, n, &r);
    return isfinite(l->half_width) && isfinite(l->half_height) && l->half_width >= 0.0f &&
           l->half_height >= 0.0f && motech_vec3_length(r) > 0.5f;
}

static float attenuate(const MoTechAttenuation *a, float d) {
    float denom = maxf(a->constant + a->linear * d + a->quadratic * d * d, MIN_ATTENUATION_DENOM);
    float att = 1.0f / denom;
    if (a->range > 0.0f) {
        if (d >= a->range) {
            return 0.0f;
        }
        float x = d / a->range;
        float x2 = x * x;
        float window = 1.0f - x2 * x2;
        att *= window * window;
    }
    return att;
}

bool motech_light_sample(const MoTechLight *l, MoTechVec3 point, MoTechLightSample *out) {
    if (!l || !out || (l->flags & MOTECH_LIGHT_DISABLED) != 0) {
        return false;
    }
    MoTechVec3 base = motech_vec3_scale(l->color, l->intensity);
    if (l->type == MOTECH_LIGHT_DIRECTIONAL) {
        MoTechVec3 to = motech_vec3_scale(motech_vec3_normalize(l->direction), -1.0f);
        if (!(motech_vec3_length(to) > 0.5f)) {
            return false;
        }
        *out = (MoTechLightSample){to, FAR_DISTANCE, base};
        return true;
    }
    MoTechVec3 source = l->position;
    MoTechVec3 axis = motech_vec3_normalize(l->direction);
    float scale = 1.0f;
    if (l->type == MOTECH_LIGHT_AREA) {
        MoTechVec3 right;
        MoTechVec3 up = area_up(l, axis, &right);
        MoTechVec3 rel = motech_vec3_sub(point, l->position);
        if (!(motech_vec3_dot(rel, axis) > 0.0f)) {
            return false; /* behind the emitting side */
        }
        float a = clampf(motech_vec3_dot(rel, right), -l->half_width, l->half_width);
        float b = clampf(motech_vec3_dot(rel, up), -l->half_height, l->half_height);
        source = motech_vec3_add(
            l->position, motech_vec3_add(motech_vec3_scale(right, a), motech_vec3_scale(up, b)));
    }
    MoTechVec3 delta = motech_vec3_sub(source, point);
    float dist = motech_vec3_length(delta);
    if (!isfinite(dist) || !(dist > MIN_LIGHT_DISTANCE_UNITS)) {
        return false;
    }
    MoTechVec3 to = motech_vec3_scale(delta, 1.0f / dist);
    float emitted = -motech_vec3_dot(axis, to); /* cosine from the light axis */
    if (l->type == MOTECH_LIGHT_SPOT) {
        float outer = cosf(l->outer_cone);
        float inner = cosf(l->inner_cone);
        if (!(emitted > outer)) {
            return false;
        }
        float t = inner - outer > MIN_CONE_SPAN_COSINE
                      ? clampf((emitted - outer) / (inner - outer), 0.0f, 1.0f)
                      : 1.0f;
        scale = t * t * (SMOOTHSTEP_SLOPE_RATIO - 2.0f * t);
    } else if (l->type == MOTECH_LIGHT_AREA) {
        scale = clampf(emitted, 0.0f, 1.0f);
    }
    float att = attenuate(&l->attenuation, dist) * scale;
    if (!(att > 0.0f)) {
        return false;
    }
    *out = (MoTechLightSample){to, dist, motech_vec3_scale(base, att)};
    return true;
}

/* PBR. */

static float geometry_schlick(float x, float k) {
    return x / (x * (1.0f - k) + k);
}

MoTechVec3 motech_pbr_shade(const MoTechMaterial *m, MoTechVec3 n, MoTechVec3 v,
                            const MoTechLightSample *s) {
    MoTechVec3 zero = {0.0f, 0.0f, 0.0f};
    if (!m || !s) {
        return zero;
    }
    float ndl = motech_vec3_dot(n, s->to_light);
    if (!(ndl > 0.0f)) {
        return zero;
    }
    MoTechVec3 h = motech_vec3_normalize(motech_vec3_add(v, s->to_light));
    if (!(motech_vec3_length(h) > 0.5f)) {
        h = n;
    }
    float ndv = maxf(motech_vec3_dot(n, v), MIN_VIEW_COSINE);
    float ndh = maxf(motech_vec3_dot(n, h), 0.0f);
    float vdh = maxf(motech_vec3_dot(v, h), 0.0f);
    float rough = maxf(m->roughness, MIN_ROUGHNESS);
    float a = rough * rough;
    float a2 = a * a;
    float denom = ndh * ndh * (a2 - 1.0f) + 1.0f;
    float dist = a2 / (PI_F * denom * denom);
    float k = (rough + 1.0f) * (rough + 1.0f) * SCHLICK_K_RATIO;
    float geo = geometry_schlick(ndl, k) * geometry_schlick(ndv, k);
    float fw = 1.0f - vdh;
    float fw2 = fw * fw;
    float fresnel_weight = fw2 * fw2 * fw;
    float lin[RGB_CHANNELS];
    const float base[RGB_CHANNELS] = {m->base_color.x, m->base_color.y, m->base_color.z};
    const float rad[RGB_CHANNELS] = {s->radiance.x, s->radiance.y, s->radiance.z};
    for (size_t i = 0; i < RGB_CHANNELS; i++) {
        float f0 = DIELECTRIC_REFLECTANCE_RATIO * (1.0f - m->metallic) + base[i] * m->metallic;
        float f = f0 + (1.0f - f0) * fresnel_weight;
        float spec = dist * geo * f / (SPECULAR_DENOM_RATIO * ndv * ndl);
        float diffuse = (1.0f - f) * (1.0f - m->metallic) * base[i] / PI_F;
        lin[i] = maxf((diffuse + spec) * rad[i] * ndl, 0.0f);
    }
    return (MoTechVec3){lin[0], lin[1], lin[2]};
}

/* Scene state. */

typedef struct SceneTri {
    MoTechVec3 p[CORNERS];
    MoTechVec3 n[CORNERS];
    const MoTechSceneVertex *vertex[CORNERS]; /* for the coordinates and the color */
    const MoTechMaterial *material;
    MoTechVec3 baked[CORNERS]; /* baked irradiance, zero without any */
    MoTechTangentFrame frame;  /* for the normal map */
} SceneTri;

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
    uint32_t lighting;    /* MoTechLightingToggle bits */
    uint32_t light_count;
    uint32_t instance_count;
    MoTechLight lights[MOTECH_SCENE_MAX_LIGHTS];
    MoTechSceneInstance instances[MOTECH_SCENE_MAX_INSTANCES];
};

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

/** Sets the lighting toggles of the frames that follow. */
static int ss_set_lighting(void *self, uint32_t toggles) {
    MoTechSoftScene *s = (MoTechSoftScene *)self;
    if (!s || s->in_scene || (toggles & ~(uint32_t)MOTECH_LIGHTING_ALL) != 0) {
        return MOTECH_ERR_INVALID;
    }
    s->lighting = toggles;
    return MOTECH_OK;
}

static int ss_begin_scene(void *self, uint32_t width, uint32_t height) {
    MoTechSoftScene *s = (MoTechSoftScene *)self;
    if (!s || s->in_scene || width == 0 || height == 0 || width > MAX_DIMENSION ||
        height > MAX_DIMENSION) {
        return MOTECH_ERR_INVALID;
    }
    uint64_t wanted = (uint64_t)width * height;
    if (wanted > SIZE_MAX / BYTES_PER_PIXEL) {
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

static int ss_set_camera(void *self, const MoTechSceneCamera *cam) {
    MoTechSoftScene *s = (MoTechSoftScene *)self;
    if (!s || !s->in_scene || !cam || !finite3(cam->position) || !finite3(cam->forward) ||
        !finite3(cam->up) || !isfinite(cam->fov_y) || !(cam->fov_y > 0.0f) ||
        !(cam->fov_y < PI_F) || !isfinite(cam->near_plane) || !(cam->near_plane > 0.0f) ||
        !isfinite(cam->far_plane) || !(cam->far_plane > cam->near_plane)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechVec3 f = motech_vec3_normalize(cam->forward);
    MoTechVec3 r = motech_vec3_normalize(motech_vec3_cross(f, cam->up));
    float up_sine = motech_vec3_length(motech_vec3_cross(f, motech_vec3_normalize(cam->up)));
    if (!(motech_vec3_length(f) > 0.5f) || !(motech_vec3_length(r) > 0.5f) ||
        !(up_sine > MIN_UP_SINE)) {
        return MOTECH_ERR_INVALID;
    }
    s->camera = *cam;
    s->have_camera = true;
    return MOTECH_OK;
}

static int ss_set_environment(void *self, const MoTechSceneEnvironment *env) {
    MoTechSoftScene *s = (MoTechSoftScene *)self;
    if (!s || !s->in_scene || !env || !nonneg3(env->ambient) || !nonneg3(env->background)) {
        return MOTECH_ERR_INVALID;
    }
    s->environment = *env;
    s->have_environment = true;
    return MOTECH_OK;
}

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
    out->frame = motech_lighting_frame(out->p, out->vertex);
}

/* Triangles in world space, static map first and instances after it in submission order. */
static int build_triangles(MoTechSoftScene *s, size_t *count_out) {
    size_t count = 0;
    for (uint32_t i = 0; i < s->geometry.mesh_count; i++) {
        count += mesh_triangles(&s->geometry.meshes[i]);
    }
    for (uint32_t i = 0; i < s->instance_count; i++) {
        count += mesh_triangles(s->instances[i].mesh);
    }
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
            SceneTri *out = &s->tris[at++];
            place_triangle(out, mesh, t, xf, baked);
            out->material = mat;
        }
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

/* Fraction of the light that reaches `origin` along `dir` for `dist`, from 0 to 1. */
static float shadow_transmittance(const MoTechSoftScene *s, size_t count, MoTechVec3 origin,
                                  MoTechVec3 dir, float dist) {
    float visible = 1.0f;
    for (size_t i = 0; i < count; i++) {
        const SceneTri *t = &s->tris[i];
        if ((t->material->flags & MOTECH_SURFACE_CAST_SHADOW) == 0) {
            continue;
        }
        MoTechVec3 e1 = motech_vec3_sub(t->p[1], t->p[0]);
        MoTechVec3 e2 = motech_vec3_sub(t->p[2], t->p[0]);
        MoTechVec3 pv = motech_vec3_cross(dir, e2);
        float det = motech_vec3_dot(e1, pv);
        if (fabsf(det) < MIN_DETERMINANT_UNITS3) {
            continue;
        }
        float inv = 1.0f / det;
        MoTechVec3 tv = motech_vec3_sub(origin, t->p[0]);
        float u = motech_vec3_dot(tv, pv) * inv;
        if (u < 0.0f || u > 1.0f) {
            continue;
        }
        MoTechVec3 qv = motech_vec3_cross(tv, e1);
        float v = motech_vec3_dot(dir, qv) * inv;
        if (v < 0.0f || u + v > 1.0f) {
            continue;
        }
        float hit = motech_vec3_dot(e2, qv) * inv;
        if (hit > SHADOW_EPSILON && hit < dist - SHADOW_EPSILON) {
            visible *= 1.0f - opacity_at(&s->srgb, t, u, v);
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
} ShadePoint;

static MoTechVec3 shade_point(const MoTechSoftScene *s, size_t tri_count, const MoTechMaterial *mat,
                              const ShadePoint *at) {
    MoTechVec3 p = at->position;
    MoTechVec3 n = at->normal;
    MoTechVec3 reach = s->environment.ambient;
    if ((s->lighting & MOTECH_LIGHTING_BAKED) != 0) {
        reach = motech_vec3_add(reach, at->baked);
    }
    reach = held_radiance3(reach); /* infinity times a black base would be lost */
    MoTechVec3 out = {mat->emissive.x + reach.x * mat->base_color.x,
                      mat->emissive.y + reach.y * mat->base_color.y,
                      mat->emissive.z + reach.z * mat->base_color.z};
    bool shadows = (s->lighting & MOTECH_LIGHTING_SHADOWS) != 0 &&
                   (mat->flags & MOTECH_SURFACE_RECEIVE_SHADOW) != 0;
    for (uint32_t i = 0; i < s->light_count; i++) {
        const MoTechLight *light = &s->lights[i];
        MoTechLightSample sample;
        if (!motech_lighting_reaches(s->lighting, light) ||
            !motech_light_sample(light, p, &sample) ||
            !(motech_vec3_dot(n, sample.to_light) > 0.0f) ||
            !(motech_vec3_dot(at->bumped, sample.to_light) > 0.0f)) {
            continue;
        }
        if (shadows && (light->flags & MOTECH_LIGHT_CAST_SHADOW) != 0) {
            MoTechVec3 origin = motech_vec3_add(p, motech_vec3_scale(n, SHADOW_BIAS));
            float vis =
                shadow_transmittance(s, tri_count, origin, sample.to_light, sample.distance);
            sample.radiance = motech_vec3_scale(sample.radiance, vis);
        }
        out = motech_vec3_add(out, motech_pbr_shade(mat, at->bumped, at->view, &sample));
    }
    return out;
}

/* A vertex in camera space with the attributes the shader needs. */
typedef struct CamVertex {
    float x, y, z; /* z is the distance along the view direction */
    MoTechVec3 world;
    MoTechVec3 normal;
    MoTechVec3 baked;
    MoTechSurfacePoint surface;
} CamVertex;

typedef struct Projection {
    MoTechVec3 eye, right, up, forward;
    float scale_x, scale_y; /* pixels per unit of x / z and y / z */
    float half_w, half_h;
} Projection;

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

typedef struct ScreenPoint {
    float x, y;
} ScreenPoint;

/** Evaluates the edge function from a to b at the pixel center px, py in plain float math. */
static float edge_directed(ScreenPoint a, ScreenPoint b, float px, float py) {
    return (b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x);
}

/*
 * The edge function is always evaluated from the lower endpoint to the higher one, then negated
 * for the other direction. Two triangles that share an edge walk it in opposite directions, so
 * they now read exactly opposite values at every pixel: no pixel on the edge is lost to rounding
 * or drawn twice, however far from the origin the edge lies.
 */
static float edge_fn(ScreenPoint a, ScreenPoint b, float px, float py) {
    bool forward = a.x < b.x || (a.x == b.x && a.y <= b.y);
    return forward ? edge_directed(a, b, px, py) : -edge_directed(b, a, px, py);
}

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

/** The light a point of a patch sends to the eye. */
static MoTechVec3 light_patch(const MoTechSoftScene *s, const Patch *patch, const float w[CORNERS],
                              float z, const MoTechSurfacePoint *point, MoTechVec3 color) {
    if ((patch->material->flags & MOTECH_SURFACE_UNLIT) != 0) {
        return color;
    }
    const CamVertex *v = patch->corner;
    const MoTechVec3 world[CORNERS] = {v[0].world, v[1].world, v[2].world};
    const MoTechVec3 normals[CORNERS] = {v[0].normal, v[1].normal, v[2].normal};
    const MoTechVec3 baked[CORNERS] = {v[0].baked, v[1].baked, v[2].baked};
    ShadePoint at = {.position = attr3(world, v, w, z),
                     .normal = motech_vec3_normalize(attr3(normals, v, w, z)),
                     .baked = attr3(baked, v, w, z)};
    if (patch->flip) {
        at.normal = motech_vec3_scale(at.normal, -1.0f);
    }
    if (!(motech_vec3_length(at.normal) > 0.5f)) {
        at.normal = patch->face;
    }
    at.bumped = bump_normal(s, patch, at.normal, point);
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
    MoTechVec3 c = held_radiance3(light_patch(s, patch, w, z, &point, surface.color));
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

/** Draws the pixels a patch covers in front of what is there. */
static void draw_clipped(MoTechSoftScene *s, const Patch *patch) {
    const Projection *pr = patch->projection;
    const CamVertex *v = patch->corner;
    ScreenPoint sp[CORNERS];
    for (size_t i = 0; i < CORNERS; i++) {
        sp[i].x = pr->half_w + v[i].x / v[i].z * pr->scale_x;
        sp[i].y = pr->half_h - v[i].y / v[i].z * pr->scale_y;
        if (!isfinite(sp[i].x) || !isfinite(sp[i].y)) {
            return;
        }
    }
    float area = edge_fn(sp[0], sp[1], sp[2].x, sp[2].y);
    if (!(fabsf(area) > MIN_TRIANGLE_AREA_PIXELS2)) {
        return;
    }
    float inv_area = 1.0f / area;
    float fw = (float)s->width, fh = (float)s->height;
    float minx = clampf(floorf(fminf(sp[0].x, fminf(sp[1].x, sp[2].x))), 0.0f, fw);
    float maxx = clampf(ceilf(fmaxf(sp[0].x, fmaxf(sp[1].x, sp[2].x))), 0.0f, fw);
    float miny = clampf(floorf(fminf(sp[0].y, fminf(sp[1].y, sp[2].y))), 0.0f, fh);
    float maxy = clampf(ceilf(fmaxf(sp[0].y, fmaxf(sp[1].y, sp[2].y))), 0.0f, fh);
    bool owns[CORNERS];
    for (size_t i = 0; i < CORNERS; i++) {
        ScreenPoint a = sp[(i + 1) % CORNERS];
        ScreenPoint b = sp[(i + 2) % CORNERS];
        if (area < 0.0f) {
            ScreenPoint t = a;
            a = b;
            b = t;
        }
        owns[i] = b.y < a.y || (b.y == a.y && b.x > a.x);
    }
    for (uint32_t y = (uint32_t)miny; y < (uint32_t)maxy; y++) {
        float py = (float)y + 0.5f;
        for (uint32_t x = (uint32_t)minx; x < (uint32_t)maxx; x++) {
            float px = (float)x + 0.5f;
            float w[CORNERS] = {edge_fn(sp[1], sp[2], px, py) * inv_area,
                                edge_fn(sp[2], sp[0], px, py) * inv_area,
                                edge_fn(sp[0], sp[1], px, py) * inv_area};
            /* a pixel center on a shared edge belongs to one of the two triangles only */
            if (!(w[0] > 0.0f || (w[0] == 0.0f && owns[0])) ||
                !(w[1] > 0.0f || (w[1] == 0.0f && owns[1])) ||
                !(w[2] > 0.0f || (w[2] == 0.0f && owns[2]))) {
                continue;
            }
            float inv_z = w[0] / v[0].z + w[1] / v[1].z + w[2] / v[2].z;
            float z = 1.0f / inv_z;
            size_t at = (size_t)y * s->width + x;
            if (!(z < s->depth[at]) || z > s->camera.far_plane) {
                continue;
            }
            draw_pixel(s, patch, w, z, at);
        }
    }
}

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
            poly[n++] = lerp_vertex(cur, nxt, (near_plane - cur->z) / (nxt->z - cur->z));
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

static uint8_t encode(float linear) {
    float v = linear > 0.0f ? sqrtf(clampf(linear, 0.0f, 1.0f)) : 0.0f;
    return (uint8_t)(v * (float)MAX_CHANNEL_LEVEL + 0.5f);
}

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
    return a && a->set_geometry && a->set_baked_light && a->set_lighting && a->begin_scene &&
           a->set_camera && a->set_environment && a->submit_light && a->submit_instance &&
           a->end_scene && a->readback_rgba;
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

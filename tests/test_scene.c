#include <float.h>

#include "check.h"
#include "motech/conformance.h"
#include "motech/render.h"
#include "motech/scene.h"
#include "weird.h"

/* Everything here renders into memory: no disk, no window, small frames. */

constexpr uint32_t SIZE = 16;

static const MoTechSceneApi *g_api;
static uint8_t g_buf[SIZE * SIZE * 4];

static MoTechSceneVertex g_verts[8][4];
static MoTechSceneMesh g_meshes[8];
static const uint32_t g_up[6] = {0, 1, 2, 0, 2, 3};
static const uint32_t g_down[6] = {0, 2, 1, 0, 3, 2};

/* A flat square at height y, `half` wide, wound to face up or down. */
static MoTechSceneMesh *make_quad(size_t slot, float y, float half, bool up, MoTechMaterial mat) {
    float ny = up ? 1.0f : -1.0f;
    MoTechSceneVertex *v = g_verts[slot];
    v[0] = (MoTechSceneVertex){{-half, y, -half}, {0, ny, 0}, 0, 0, {1, 1, 1, 1}};
    v[1] = (MoTechSceneVertex){{-half, y, half}, {0, ny, 0}, 0, 1, {1, 1, 1, 1}};
    v[2] = (MoTechSceneVertex){{half, y, half}, {0, ny, 0}, 1, 1, {1, 1, 1, 1}};
    v[3] = (MoTechSceneVertex){{half, y, -half}, {0, ny, 0}, 1, 0, {1, 1, 1, 1}};
    g_meshes[slot] = (MoTechSceneMesh){v, up ? g_up : g_down, 4, 6, mat};
    return &g_meshes[slot];
}

static MoTechMaterial glow(float r, float g, float b) {
    MoTechMaterial m = motech_material_default();
    m.base_color = (MoTechVec3){0, 0, 0};
    m.emissive = (MoTechVec3){r, g, b};
    return m;
}

static MoTechSceneCamera top_down(float height) {
    return (MoTechSceneCamera){{0, height, 0}, {0, -1, 0}, {0, 0, -1}, 1.5707964f, 0.1f, 100.0f};
}

static void begin_top_down(float height, float ambient, float background) {
    MoTechSceneCamera cam = top_down(height);
    MoTechSceneEnvironment env = {{ambient, ambient, ambient},
                                  {background, background, background}};
    CHECK_EQ(g_api->begin_scene(g_api->self, SIZE, SIZE), MOTECH_OK);
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    CHECK_EQ(g_api->set_environment(g_api->self, &env), MOTECH_OK);
}

static void finish(void) {
    uint32_t w = 0, h = 0;
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_OK);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_buf, sizeof(g_buf), &w, &h), MOTECH_OK);
    CHECK_EQ(w, SIZE);
    CHECK_EQ(h, SIZE);
}

static void put(const MoTechSceneMesh *mesh, MoTechMat4 xf, const MoTechMaterial *override_mat) {
    MoTechSceneInstance inst = {mesh, xf, override_mat};
    CHECK_EQ(g_api->submit_instance(g_api->self, &inst), MOTECH_OK);
}

static const uint8_t *px(uint32_t x, uint32_t y) {
    return g_buf + ((size_t)y * SIZE + x) * 4u;
}

static bool is_rgb(uint32_t x, uint32_t y, int r, int g, int b, int tol) {
    const uint8_t *p = px(x, y);
    return abs(p[0] - r) <= tol && abs(p[1] - g) <= tol && abs(p[2] - b) <= tol && p[3] == 255;
}

static MoTechLight sun_light(float dx, float dy, float dz, float intensity) {
    return (MoTechLight){MOTECH_LIGHT_DIRECTIONAL,
                         0,
                         {0, 0, 0},
                         {dx, dy, dz},
                         {1, 1, 1},
                         intensity,
                         {0, 0, 0, 0},
                         0,
                         0,
                         {0, 0, 0},
                         0,
                         0,
                         0};
}

static MoTechLight bulb_light(float x, float y, float z, float intensity, float range) {
    MoTechLight l = sun_light(0, -1, 0, intensity);
    l.type = MOTECH_LIGHT_POINT;
    l.position = (MoTechVec3){x, y, z};
    l.attenuation = motech_attenuation_inverse_square(range);
    return l;
}

static void test_math(void) {
    MoTechVec3 a = motech_vec3(1, 2, 3);
    MoTechVec3 b = motech_vec3(4, -5, 6);
    CHECK_NEAR(motech_vec3_dot(a, b), 12.0, 1e-6);
    MoTechVec3 c = motech_vec3_cross(motech_vec3(1, 0, 0), motech_vec3(0, 1, 0));
    CHECK_NEAR(c.z, 1.0, 1e-6);
    CHECK_NEAR(motech_vec3_length(motech_vec3(3, 4, 0)), 5.0, 1e-6);
    MoTechVec3 n = motech_vec3_normalize(motech_vec3(0, 0, 9));
    CHECK_NEAR(n.z, 1.0, 1e-6);
    MoTechVec3 z = motech_vec3_normalize(motech_vec3(0, 0, 0));
    CHECK_NEAR(motech_vec3_length(z), 0.0, 0.0);
    MoTechVec3 inf = motech_vec3_normalize(motech_vec3(INFINITY, 0, 0));
    CHECK_NEAR(motech_vec3_length(inf), 0.0, 0.0);
    MoTechVec3 sum = motech_vec3_add(a, motech_vec3_scale(motech_vec3_sub(b, a), 0.5f));
    CHECK_NEAR(sum.x, 2.5, 1e-6);

    MoTechMat4 move = motech_mat4_translation(motech_vec3(1, 2, 3));
    MoTechMat4 grow = motech_mat4_scaling(motech_vec3(2, 2, 2));
    MoTechMat4 both = motech_mat4_mul(&move, &grow); /* scale first, then move */
    MoTechVec3 p = motech_mat4_point(&both, motech_vec3(1, 1, 1));
    CHECK_NEAR(p.x, 3.0, 1e-6);
    CHECK_NEAR(p.y, 4.0, 1e-6);
    CHECK_NEAR(p.z, 5.0, 1e-6);
    MoTechVec3 d = motech_mat4_direction(&both, motech_vec3(1, 0, 0));
    CHECK_NEAR(d.x, 2.0, 1e-6);
    CHECK_NEAR(d.y, 0.0, 1e-6);
    MoTechMat4 turn = motech_mat4_rotation_y(1.5707964f);
    MoTechVec3 t = motech_mat4_point(&turn, motech_vec3(1, 0, 0));
    CHECK_NEAR(t.x, 0.0, 1e-5);
    CHECK_NEAR(t.z, -1.0, 1e-5);
    MoTechMat4 id = motech_mat4_identity();
    MoTechMat4 same = motech_mat4_mul(&id, &move);
    for (size_t i = 0; i < 16; i++) {
        CHECK_NEAR(same.m[i], move.m[i], 0.0);
    }
}

static void test_material(void) {
    MoTechMaterial m = motech_material_default();
    CHECK(motech_material_valid(&m));
    CHECK_EQ(m.flags, (uint32_t)MOTECH_SURFACE_DEFAULT);
    CHECK(!motech_material_valid(nullptr));
    m.metallic = 1.5f;
    CHECK(!motech_material_valid(&m));
    m = motech_material_default();
    m.roughness = -0.1f;
    CHECK(!motech_material_valid(&m));
    m = motech_material_default();
    m.opacity = NAN;
    CHECK(!motech_material_valid(&m));
    m = motech_material_default();
    m.base_color.x = 2.0f;
    CHECK(!motech_material_valid(&m));
    m = motech_material_default();
    m.emissive = (MoTechVec3){40.0f, 0, 0}; /* emission may exceed 1 */
    CHECK(motech_material_valid(&m));
    m.emissive.y = -1.0f;
    CHECK(!motech_material_valid(&m));
    /* the ray tracing flags are plain bits that do not change validity */
    m = motech_material_default();
    m.flags |= MOTECH_SURFACE_RT_REFLECT | MOTECH_SURFACE_RT_REFRACT | MOTECH_SURFACE_RT_EXCLUDE;
    CHECK(motech_material_valid(&m));
}

static void test_lights(void) {
    MoTechLightSample s;
    MoTechLight sun = sun_light(0, -1, 0, 2.0f);
    CHECK(motech_light_valid(&sun));
    CHECK(motech_light_sample(&sun, motech_vec3(9, 9, 9), &s));
    CHECK_NEAR(s.to_light.y, 1.0, 1e-6);
    CHECK_NEAR(s.radiance.y, 2.0, 1e-6);
    CHECK(s.distance > 1.0e20f);
    sun.flags = MOTECH_LIGHT_DISABLED;
    CHECK(!motech_light_sample(&sun, motech_vec3(0, 0, 0), &s));
    CHECK(!motech_light_sample(nullptr, motech_vec3(0, 0, 0), &s));
    CHECK(!motech_light_sample(&sun, motech_vec3(0, 0, 0), nullptr));
    sun.flags = 0;
    sun.direction = (MoTechVec3){0, 0, 0};
    CHECK(!motech_light_valid(&sun));

    /* the point light falls off with the square of the distance and ends at its range */
    MoTechLight bulb = bulb_light(0, 4, 0, 8.0f, 0.0f);
    CHECK(motech_light_valid(&bulb));
    CHECK(motech_light_sample(&bulb, motech_vec3(0, 2, 0), &s));
    CHECK_NEAR(s.distance, 2.0, 1e-5);
    CHECK_NEAR(s.radiance.x, 2.0, 1e-5);
    CHECK_NEAR(s.to_light.y, 1.0, 1e-5);
    CHECK(motech_light_sample(&bulb, motech_vec3(0, 0, 0), &s));
    CHECK_NEAR(s.radiance.x, 0.5, 1e-5);
    CHECK(!motech_light_sample(&bulb, motech_vec3(0, 4, 0), &s)); /* at the light itself */
    MoTechLight ranged = bulb_light(0, 4, 0, 8.0f, 6.0f);
    CHECK(motech_light_sample(&ranged, motech_vec3(0, 0, 0), &s));
    CHECK(s.radiance.x < 0.5f); /* the range window already fades it */
    CHECK(!motech_light_sample(&ranged, motech_vec3(0, -2, 0), &s)); /* 6 away */
    MoTechLight lin = bulb;
    lin.attenuation = (MoTechAttenuation){1.0f, 1.0f, 0.0f, 0.0f};
    CHECK(motech_light_sample(&lin, motech_vec3(0, 2, 0), &s)); /* 1 / (1 + 2) times 8 */
    CHECK_NEAR(s.radiance.x, 8.0 / 3.0, 1e-5);
    lin.attenuation = (MoTechAttenuation){0, 0, 0, 0};
    CHECK(!motech_light_valid(&lin));

    /* the spot is full inside the inner cone, smooth to zero at the outer cone */
    MoTechLight spot = bulb_light(0, 2, 0, 4.0f, 0.0f);
    spot.type = MOTECH_LIGHT_SPOT;
    spot.inner_cone = 0.2f;
    spot.outer_cone = 0.6f;
    CHECK(motech_light_valid(&spot));
    CHECK(motech_light_sample(&spot, motech_vec3(0, 0, 0), &s));
    CHECK_NEAR(s.radiance.x, 1.0, 1e-5);
    CHECK(motech_light_sample(&spot, motech_vec3(1.0f, 0, 0), &s)); /* about 0.46 rad */
    CHECK(s.radiance.x > 0.0f && s.radiance.x < 0.5f);
    CHECK(!motech_light_sample(&spot, motech_vec3(2.0f, 0, 0), &s)); /* about 0.79 rad */
    MoTechLight bad = spot;
    bad.inner_cone = 0.7f;
    CHECK(!motech_light_valid(&bad));
    bad = spot;
    bad.outer_cone = 2.0f;
    CHECK(!motech_light_valid(&bad));
    bad = spot;
    bad.direction = (MoTechVec3){0, 0, 0};
    CHECK(!motech_light_valid(&bad));

    /* the area light is one sided and lit from its nearest point */
    MoTechLight panel = bulb_light(0, 2, 0, 4.0f, 0.0f);
    panel.type = MOTECH_LIGHT_AREA;
    panel.right = (MoTechVec3){1, 0, 0};
    panel.half_width = 1.0f;
    panel.half_height = 1.0f;
    CHECK(motech_light_valid(&panel));
    CHECK(motech_light_sample(&panel, motech_vec3(0.5f, 0, 0.5f), &s));
    CHECK_NEAR(s.distance, 2.0, 1e-5); /* straight below, inside the rectangle */
    CHECK_NEAR(s.radiance.x, 1.0, 1e-5);
    CHECK(motech_light_sample(&panel, motech_vec3(5.0f, 0, 0), &s));
    CHECK(s.distance < sqrtf(29.0f)); /* nearer than the center, the edge is 4 across and 2 up */
    CHECK(!motech_light_sample(&panel, motech_vec3(0, 3, 0), &s)); /* behind the panel */
    bad = panel;
    bad.right = (MoTechVec3){0, -1, 0}; /* parallel to the normal */
    CHECK(!motech_light_valid(&bad));
    bad = panel;
    bad.half_width = -1.0f;
    CHECK(!motech_light_valid(&bad));
    bad = panel;
    int raw_type = 9;
    memcpy(&bad.type, &raw_type, sizeof(raw_type));
    CHECK(!motech_light_valid(&bad));
    bad = panel;
    bad.color.x = NAN;
    CHECK(!motech_light_valid(&bad));
    CHECK(!motech_light_valid(nullptr));
}

static void test_pbr(void) {
    MoTechVec3 up = {0, 1, 0};
    MoTechLightSample overhead = {{0, 1, 0}, 1.0f, {1, 1, 1}};
    MoTechMaterial m = motech_material_default();
    MoTechVec3 plastic = motech_pbr_shade(&m, up, up, &overhead);
    CHECK_NEAR(plastic.x, plastic.y, 1e-6);
    CHECK(plastic.x > 0.3f && plastic.x < 0.5f);

    /* a smooth surface has a brighter highlight than a rough one */
    MoTechMaterial smooth = m;
    smooth.roughness = 0.1f;
    MoTechMaterial rough = m;
    rough.roughness = 0.9f;
    MoTechVec3 hs = motech_pbr_shade(&smooth, up, up, &overhead);
    MoTechVec3 hr = motech_pbr_shade(&rough, up, up, &overhead);
    CHECK(hs.x > hr.x);

    /* a metal has no diffuse part and tints its highlight */
    MoTechMaterial gold = m;
    gold.metallic = 1.0f;
    gold.base_color = (MoTechVec3){1.0f, 0.8f, 0.2f};
    MoTechVec3 g = motech_pbr_shade(&gold, up, up, &overhead);
    CHECK(g.x > g.y && g.y > g.z);

    /* nothing from below the horizon, and a lit result is never negative */
    MoTechLightSample below = {{0, -1, 0}, 1.0f, {1, 1, 1}};
    MoTechVec3 none = motech_pbr_shade(&m, up, up, &below);
    CHECK_NEAR(motech_vec3_length(none), 0.0, 0.0);
    MoTechLightSample grazing = {motech_vec3_normalize(motech_vec3(1, 0.01f, 0)), 1.0f, {1, 1, 1}};
    MoTechVec3 low =
        motech_pbr_shade(&m, up, motech_vec3_normalize(motech_vec3(-1, 0.5f, 0)), &grazing);
    CHECK(low.x >= 0.0f && low.y >= 0.0f && low.z >= 0.0f);
    MoTechVec3 nothing = motech_pbr_shade(nullptr, up, up, &overhead);
    CHECK_NEAR(motech_vec3_length(nothing), 0.0, 0.0);

    /* radiance scales the result linearly */
    MoTechLightSample doubled = overhead;
    doubled.radiance = (MoTechVec3){2, 2, 2};
    MoTechVec3 twice = motech_pbr_shade(&m, up, up, &doubled);
    CHECK_NEAR(twice.x, plastic.x * 2.0f, 1e-5);
}

static void test_frame_rules(void) {
    MoTechLight l = bulb_light(0, 1, 0, 1.0f, 0.0f);
    uint32_t w = 0, h = 0;
    CHECK(motech_scene_api_complete(g_api));
    CHECK(!motech_scene_api_complete(nullptr));
    CHECK_EQ(g_api->submit_light(g_api->self, &l), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_buf, sizeof(g_buf), &w, &h), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->begin_scene(g_api->self, 0, 4), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->begin_scene(g_api->self, 4, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->begin_scene(g_api->self, MOTECH_RENDER_MAX_DIMENSION + 1u, 4),
             MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->begin_scene(g_api->self, 4, 4), MOTECH_OK);
    CHECK_EQ(g_api->begin_scene(g_api->self, 4, 4), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_ERR_INVALID); /* no camera yet */
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_buf, sizeof(g_buf), &w, &h), MOTECH_ERR_INVALID);
    MoTechSceneGeometry empty = {nullptr, 0};
    CHECK_EQ(g_api->set_geometry(g_api->self, &empty), MOTECH_ERR_INVALID); /* inside a scene */

    MoTechSceneCamera cam = top_down(4);
    cam.fov_y = 0.0f;
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_ERR_INVALID);
    cam = top_down(4);
    cam.fov_y = 3.2f;
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_ERR_INVALID);
    cam = top_down(4);
    cam.near_plane = 0.0f;
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_ERR_INVALID);
    cam = top_down(4);
    cam.far_plane = cam.near_plane;
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_ERR_INVALID);
    cam = top_down(4);
    cam.up = cam.forward; /* parallel to forward */
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_ERR_INVALID);
    cam = top_down(4);
    cam.position.x = NAN;
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_camera(g_api->self, nullptr), MOTECH_ERR_INVALID);
    MoTechSceneEnvironment env = {{-1, 0, 0}, {0, 0, 0}};
    CHECK_EQ(g_api->set_environment(g_api->self, &env), MOTECH_ERR_INVALID);
    l.intensity = -2.0f;
    CHECK_EQ(g_api->submit_light(g_api->self, &l), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->submit_instance(g_api->self, nullptr), MOTECH_ERR_INVALID);
    cam = top_down(4);
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_ERR_INVALID); /* no environment yet */
    env = (MoTechSceneEnvironment){{0, 0, 0}, {0, 0, 0}};
    CHECK_EQ(g_api->set_environment(g_api->self, &env), MOTECH_OK);
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_OK);

    /* the environment alone is not enough, and it does not carry over to the next scene */
    CHECK_EQ(g_api->begin_scene(g_api->self, 4, 4), MOTECH_OK);
    CHECK_EQ(g_api->set_environment(g_api->self, &env), MOTECH_OK);
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_ERR_INVALID); /* no camera */
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_OK);
    CHECK_EQ(g_api->begin_scene(g_api->self, 4, 4), MOTECH_OK);
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_environment(g_api->self, &env), MOTECH_OK);
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_OK);

    /* a size query and a buffer that is too small */
    CHECK_EQ(g_api->readback_rgba(g_api->self, nullptr, 0, &w, &h), MOTECH_ERR_FULL);
    CHECK_EQ(w, 4u);
    CHECK_EQ(h, 4u);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_buf, 63, &w, &h), MOTECH_ERR_FULL);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_buf, 64, &w, &h), MOTECH_OK);
}

static void test_background_and_ambient(void) {
    MoTechMaterial m = motech_material_default();
    m.base_color = (MoTechVec3){0.25f, 0.25f, 0.25f};
    MoTechSceneMesh *floor = make_quad(0, 0.0f, 2.0f, true, m);
    MoTechSceneGeometry geo = {floor, 1};
    CHECK_EQ(g_api->set_geometry(g_api->self, &geo), MOTECH_OK);
    begin_top_down(4.0f, 1.0f, 0.25f);
    finish();
    CHECK(is_rgb(0, 0, 128, 128, 128, 2)); /* the background, sqrt of 0.25 is 128 */
    CHECK(is_rgb(8, 8, 128, 128, 128, 2)); /* ambient 1 times base 0.25 is the same gray */
    CHECK(is_rgb(15, 15, 128, 128, 128, 2));

    /* the map stays submitted for the next scene, and clearing it removes it */
    begin_top_down(4.0f, 0.0f, 1.0f);
    finish();
    CHECK(is_rgb(8, 8, 0, 0, 0, 0));
    CHECK(is_rgb(0, 0, 255, 255, 255, 0));
    CHECK_EQ(g_api->set_geometry(g_api->self, nullptr), MOTECH_OK);
    begin_top_down(4.0f, 0.0f, 1.0f);
    finish();
    CHECK(is_rgb(8, 8, 255, 255, 255, 0));
}

static void test_geometry_validation(void) {
    MoTechMaterial m = motech_material_default();
    MoTechSceneMesh *q = make_quad(0, 0.0f, 1.0f, true, m);
    MoTechSceneMesh bad = *q;
    MoTechSceneGeometry geo = {&bad, 1};
    bad.index_count = 5;
    CHECK_EQ(g_api->set_geometry(g_api->self, &geo), MOTECH_ERR_INVALID);
    bad = *q;
    static const uint32_t out_of_range[3] = {0, 1, 9};
    bad.indices = out_of_range;
    bad.index_count = 3;
    CHECK_EQ(g_api->set_geometry(g_api->self, &geo), MOTECH_ERR_INVALID);
    bad = *q;
    bad.vertices = nullptr;
    CHECK_EQ(g_api->set_geometry(g_api->self, &geo), MOTECH_ERR_INVALID);
    bad = *q;
    bad.material.metallic = 7.0f;
    CHECK_EQ(g_api->set_geometry(g_api->self, &geo), MOTECH_ERR_INVALID);
    bad = *q;
    g_verts[0][2].position.y = NAN;
    CHECK_EQ(g_api->set_geometry(g_api->self, &geo), MOTECH_ERR_INVALID);
    g_verts[0][2].position.y = 0.0f;
    MoTechSceneGeometry nomeshes = {nullptr, 2};
    CHECK_EQ(g_api->set_geometry(g_api->self, &nomeshes), MOTECH_ERR_INVALID);
    geo = (MoTechSceneGeometry){q, 1};
    CHECK_EQ(g_api->set_geometry(g_api->self, &geo), MOTECH_OK);
    CHECK_EQ(g_api->set_geometry(g_api->self, nullptr), MOTECH_OK);

    /* vertices without indices are taken three at a time */
    MoTechSceneMesh plain = {g_verts[0], nullptr, 3, 0, glow(1, 1, 1)};
    geo = (MoTechSceneGeometry){&plain, 1};
    CHECK_EQ(g_api->set_geometry(g_api->self, &geo), MOTECH_OK);
    plain.vertex_count = 4;
    CHECK_EQ(g_api->set_geometry(g_api->self, &geo), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_geometry(g_api->self, nullptr), MOTECH_OK);

    /* instances are checked at submission */
    begin_top_down(4.0f, 0.0f, 0.0f);
    MoTechSceneInstance inst = {&bad, motech_mat4_identity(), nullptr};
    bad = *q;
    bad.index_count = 4;
    CHECK_EQ(g_api->submit_instance(g_api->self, &inst), MOTECH_ERR_INVALID);
    inst.mesh = q;
    inst.transform.m[5] = NAN;
    CHECK_EQ(g_api->submit_instance(g_api->self, &inst), MOTECH_ERR_INVALID);
    inst.transform = motech_mat4_identity();
    MoTechMaterial wrong = m;
    wrong.opacity = 2.0f;
    inst.material_override = &wrong;
    CHECK_EQ(g_api->submit_instance(g_api->self, &inst), MOTECH_ERR_INVALID);
    inst.material_override = nullptr;
    CHECK_EQ(g_api->submit_instance(g_api->self, &inst), MOTECH_OK);
    finish();
}

static void test_depth_and_facing(void) {
    /* the nearer quad wins whatever the submission order */
    MoTechSceneMesh *far = make_quad(0, 1.0f, 1.0f, true, glow(1, 0, 0));
    MoTechSceneMesh *near = make_quad(1, 2.0f, 1.0f, true, glow(0, 1, 0));
    MoTechMat4 id = motech_mat4_identity();
    begin_top_down(4.0f, 0.0f, 0.0f);
    put(near, id, nullptr);
    put(far, id, nullptr);
    finish();
    CHECK(is_rgb(8, 8, 0, 255, 0, 0));
    CHECK(is_rgb(0, 0, 0, 0, 0, 0));
    begin_top_down(4.0f, 0.0f, 0.0f);
    put(far, id, nullptr);
    put(near, id, nullptr);
    finish();
    CHECK(is_rgb(8, 8, 0, 255, 0, 0));

    /* a quad wound away from the camera is culled unless it is double sided */
    MoTechMaterial back = glow(0, 0, 1);
    MoTechSceneMesh *culled = make_quad(2, 1.0f, 1.0f, false, back);
    begin_top_down(4.0f, 0.0f, 0.0f);
    put(culled, id, nullptr);
    finish();
    CHECK(is_rgb(8, 8, 0, 0, 0, 0));
    back.flags |= MOTECH_SURFACE_DOUBLE_SIDED;
    MoTechSceneMesh *both = make_quad(3, 1.0f, 1.0f, false, back);
    begin_top_down(4.0f, 0.0f, 0.0f);
    put(both, id, nullptr);
    finish();
    CHECK(is_rgb(8, 8, 0, 0, 255, 0));

    /* an override changes the look of one instance and leaves the mesh alone */
    MoTechMaterial purple = glow(1, 0, 1);
    begin_top_down(4.0f, 0.0f, 0.0f);
    put(far, id, &purple);
    finish();
    CHECK(is_rgb(8, 8, 255, 0, 255, 0));
    begin_top_down(4.0f, 0.0f, 0.0f);
    put(far, id, nullptr);
    finish();
    CHECK(is_rgb(8, 8, 255, 0, 0, 0));
}

static void test_instances_move(void) {
    MoTechSceneMesh *chip = make_quad(0, 0.0f, 0.5f, true, glow(1, 1, 1));
    MoTechMat4 shift = motech_mat4_translation(motech_vec3(2.0f, 0, 0));
    begin_top_down(4.0f, 0.0f, 0.0f);
    put(chip, shift, nullptr);
    finish();
    CHECK(is_rgb(12, 8, 255, 255, 255, 0)); /* 2 units right of the middle, at 2 pixels a unit */
    CHECK(is_rgb(8, 8, 0, 0, 0, 0));

    MoTechMat4 grow = motech_mat4_scaling(motech_vec3(8.0f, 1.0f, 8.0f));
    begin_top_down(4.0f, 0.0f, 0.0f);
    put(chip, grow, nullptr);
    finish();
    CHECK(is_rgb(1, 1, 255, 255, 255, 0));
    CHECK(is_rgb(14, 14, 255, 255, 255, 0));

    /* the same instance twice with different transforms draws both */
    MoTechMat4 left = motech_mat4_translation(motech_vec3(-2.0f, 0, 0));
    begin_top_down(4.0f, 0.0f, 0.0f);
    put(chip, shift, nullptr);
    put(chip, left, nullptr);
    finish();
    CHECK(is_rgb(12, 8, 255, 255, 255, 0));
    CHECK(is_rgb(4, 8, 255, 255, 255, 0));
}

static void test_translucent(void) {
    MoTechMaterial glass = glow(1, 1, 1);
    glass.opacity = 0.5f;
    glass.alpha_mode = MOTECH_SCENE_ALPHA_BLEND;
    MoTechSceneMesh *pane = make_quad(0, 1.0f, 2.0f, true, glass);
    /* off center, so the quad's diagonal does not run through the pixel centers */
    MoTechMat4 id = motech_mat4_translation(motech_vec3(0.1f, 0.0f, 0.3f));
    begin_top_down(4.0f, 0.0f, 0.25f);
    put(pane, id, nullptr);
    finish();
    /* half of 1.0 plus half of 0.25 is 0.625 linear, 202 after the gamma */
    CHECK(is_rgb(8, 8, 202, 202, 202, 2));
    CHECK(is_rgb(0, 0, 128, 128, 128, 2));

    /* an opaque quad behind the pane shows through it, one in front covers it */
    MoTechSceneMesh *behind = make_quad(1, 0.0f, 2.0f, true, glow(1, 0, 0));
    begin_top_down(4.0f, 0.0f, 0.0f);
    put(behind, id, nullptr);
    put(pane, id, nullptr);
    finish();
    CHECK(px(8, 8)[0] > 200 && px(8, 8)[1] > 150 && px(8, 8)[1] < 200);
}

static int shade_green(float blocker_opacity, uint32_t blocker_flags, uint32_t light_flags,
                       uint32_t floor_flags, uint32_t x) {
    MoTechMaterial fm = motech_material_default();
    fm.flags = floor_flags;
    MoTechSceneMesh *floor = make_quad(0, 0.0f, 4.0f, true, fm);
    MoTechMaterial bm = motech_material_default();
    bm.opacity = blocker_opacity;
    bm.alpha_mode = MOTECH_SCENE_ALPHA_BLEND;
    bm.flags = blocker_flags;
    MoTechSceneMesh *blocker = make_quad(1, 2.0f, 0.8f, true, bm);
    MoTechSceneGeometry geo = {floor, 1};
    CHECK_EQ(g_api->set_geometry(g_api->self, &geo), MOTECH_OK);
    MoTechLight sun = sun_light(1, -1, 0, 3.0f);
    sun.flags = light_flags;
    begin_top_down(6.0f, 0.1f, 0.0f);
    CHECK_EQ(g_api->submit_light(g_api->self, &sun), MOTECH_OK);
    put(blocker, motech_mat4_identity(), nullptr);
    finish();
    int g = px(x, 8)[1];
    CHECK_EQ(g_api->set_geometry(g_api->self, nullptr), MOTECH_OK);
    return g;
}

static void test_shadows(void) {
    constexpr uint32_t both = MOTECH_SURFACE_CAST_SHADOW | MOTECH_SURFACE_RECEIVE_SHADOW;
    int open = shade_green(1.0f, both, MOTECH_LIGHT_NO_SHADOW, both, 10);
    int shaded = shade_green(1.0f, both, 0, both, 10);
    int ambient_only = 81; /* sqrt of 0.1, in bytes */
    CHECK(open > ambient_only + 30);
    CHECK(abs(shaded - ambient_only) <= 2);
    /* outside the shadow the light is the same with and without the flag */
    int outside = shade_green(1.0f, both, MOTECH_LIGHT_NO_SHADOW, both, 5);
    CHECK_EQ(shade_green(1.0f, both, 0, both, 5), outside);
    CHECK(outside > ambient_only + 30);
    /* the ray tracing flag asks for the same visible result from the software path */
    CHECK_EQ(shade_green(1.0f, both, MOTECH_LIGHT_RT_SHADOW, both, 10), shaded);
    /* a blocker that does not cast leaves the light alone, a floor that does not receive too */
    CHECK_EQ(shade_green(1.0f, MOTECH_SURFACE_RECEIVE_SHADOW, 0, both, 10), open);
    CHECK_EQ(shade_green(1.0f, both, 0, MOTECH_SURFACE_CAST_SHADOW, 10), open);
    /* a half transparent blocker lets half of the light through */
    int half = shade_green(0.5f, both, 0, both, 10);
    CHECK(half > shaded + 10 && half < open - 10);
}

static void test_near_clip(void) {
    /* a floor that runs behind the camera is clipped at the near plane */
    MoTechSceneMesh *floor = make_quad(0, 0.0f, 50.0f, true, glow(1, 1, 1));
    MoTechSceneCamera cam = {{0, 1, 0}, {0, 0, -1}, {0, 1, 0}, 1.5707964f, 0.1f, 1000.0f};
    MoTechSceneEnvironment dark = {{0, 0, 0}, {0, 0, 0}};
    CHECK_EQ(g_api->begin_scene(g_api->self, SIZE, SIZE), MOTECH_OK);
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    CHECK_EQ(g_api->set_environment(g_api->self, &dark), MOTECH_OK);
    put(floor, motech_mat4_identity(), nullptr);
    finish();
    CHECK(is_rgb(8, 15, 255, 255, 255, 0)); /* the floor under the camera's feet */
    CHECK(is_rgb(8, 0, 0, 0, 0, 0));        /* the sky */

    /* the far plane cuts what lies beyond it */
    cam.far_plane = 0.5f;
    CHECK_EQ(g_api->begin_scene(g_api->self, SIZE, SIZE), MOTECH_OK);
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    CHECK_EQ(g_api->set_environment(g_api->self, &dark), MOTECH_OK);
    put(floor, motech_mat4_identity(), nullptr);
    finish();
    CHECK(is_rgb(8, 15, 0, 0, 0, 0));
}

static void test_limits(void) {
    MoTechSceneMesh *chip = make_quad(0, 0.0f, 0.5f, true, glow(1, 1, 1));
    MoTechLight l = bulb_light(0, 1, 0, 1.0f, 0.0f);
    begin_top_down(4.0f, 0.0f, 0.0f);
    for (uint32_t i = 0; i < g_api->limits.lights; i++) {
        CHECK_EQ(g_api->submit_light(g_api->self, &l), MOTECH_OK);
    }
    CHECK_EQ(g_api->submit_light(g_api->self, &l), MOTECH_ERR_FULL);
    /* far outside the view, so only the count is exercised */
    MoTechSceneInstance inst = {chip, motech_mat4_translation(motech_vec3(1000.0f, 0, 0)), nullptr};
    for (uint32_t i = 0; i < g_api->limits.instances; i++) {
        CHECK_EQ(g_api->submit_instance(g_api->self, &inst), MOTECH_OK);
    }
    CHECK_EQ(g_api->submit_instance(g_api->self, &inst), MOTECH_ERR_FULL);
    finish();
    /* a new scene starts with nothing submitted */
    begin_top_down(4.0f, 0.0f, 0.0f);
    CHECK_EQ(g_api->submit_light(g_api->self, &l), MOTECH_OK);
    finish();
    CHECK(is_rgb(8, 8, 0, 0, 0, 0));
}

/* Too many triangles close the scene, so the next one still renders. */
static void test_triangle_limit(void) {
    constexpr uint32_t INDICES = 3 * 1025;
    static uint32_t indices[INDICES];
    MoTechSceneMesh *chip = make_quad(0, 0.0f, 0.5f, true, glow(1, 1, 1));
    MoTechSceneMesh heavy = *chip;
    heavy.indices = indices;
    heavy.index_count = INDICES;
    MoTechSceneInstance inst = {&heavy, motech_mat4_identity(), nullptr};
    /* all instances together pass the 2 to the 20th triangles of the renderer */
    CHECK(g_api->limits.instances > (1u << 20) / (INDICES / 3));
    begin_top_down(4.0f, 0.0f, 0.0f);
    for (uint32_t i = 0; i < g_api->limits.instances; i++) {
        CHECK_EQ(g_api->submit_instance(g_api->self, &inst), MOTECH_OK);
    }
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_ERR_FULL);
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_buf, sizeof(g_buf), nullptr, nullptr),
             MOTECH_ERR_INVALID);
    begin_top_down(4.0f, 0.0f, 0.0f);
    finish();
}

/* The largest frame any weird case uses is 43 by 1999, the wide and tall slivers fit too. */
constexpr size_t BIG_BYTES = (size_t)43 * 1999 * 4;
static_assert((size_t)20000 * 2 * 4 <= BIG_BYTES, "the wide frame must fit");
static uint8_t g_big[BIG_BYTES];

/*
 * A top down glow square of side 2 * fraction of the frame height, centered. Seen from distance
 * 10 with a 90 degree view it covers pixels whose centers lie within fraction * h / 2 of the
 * frame center, on both axes, so the covered count follows from the frame size alone.
 */
static void weird_scene_case(uint32_t w, uint32_t h, double fraction) {
    constexpr float DISTANCE = 10.0f;
    MoTechSceneMesh *square =
        make_quad(0, 0.0f, (float)(fraction * wd(DISTANCE)), true, glow(1.0f, 0.25f, 0.0f));
    MoTechSceneCamera cam = top_down(DISTANCE);
    MoTechSceneEnvironment dark = {{0, 0, 0}, {0, 0, 0}};
    uint32_t rw = 0;
    uint32_t rh = 0;
    CHECK_EQ(g_api->begin_scene(g_api->self, w, h), MOTECH_OK);
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    CHECK_EQ(g_api->set_environment(g_api->self, &dark), MOTECH_OK);
    put(square, motech_mat4_identity(), nullptr);
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_OK);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_big, sizeof(g_big), &rw, &rh), MOTECH_OK);
    CHECK_EQ(rw, w);
    CHECK_EQ(rh, h);

    double extent = fraction * (double)h * 0.5;
    uint64_t cols = 0;
    for (uint32_t x = 0; x < w; x++) {
        cols += fabs((double)x + 0.5 - (double)w * 0.5) < extent ? 1u : 0u;
    }
    uint64_t rows = 0;
    for (uint32_t y = 0; y < h; y++) {
        rows += fabs((double)y + 0.5 - (double)h * 0.5) < extent ? 1u : 0u;
    }
    uint64_t lit = 0;
    for (size_t i = 0; i < (size_t)w * h; i++) {
        lit += g_big[i * 4u] == 255 ? 1u : 0u;
    }
    if (lit != cols * rows) {
        (void)fprintf(stderr, "frame %ux%u: %llu lit, %llu expected\n", w, h,
                      (unsigned long long)lit, (unsigned long long)cols * rows);
    }
    CHECK_EQ(lit, cols * rows);
    const uint8_t *mid = g_big + ((size_t)(h / 2) * w + w / 2) * 4u;
    CHECK(mid[0] >= 254); /* a byte, so at most 255 */
    CHECK(mid[1] >= 127 && mid[1] <= 129);
    CHECK_EQ(mid[2], 0);
    CHECK_EQ(mid[3], 255);
}

static void test_weird_sizes(void) {
    weird_scene_case(20000, 2, 0.9);
    weird_scene_case(2, 10984, 0.9);
    weird_scene_case(1337, 6, 0.9);
    weird_scene_case(6, 777, 0.9);
    /* odd on both sides and tall, with the square inside all four edges */
    weird_scene_case(43, 1999, 0.0147);
    /* a frame too large for the buffers is refused whole, and so is a size that overflows */
    CHECK_EQ(g_api->begin_scene(g_api->self, MOTECH_RENDER_MAX_DIMENSION + 1u, 4),
             MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->begin_scene(g_api->self, 4, MOTECH_RENDER_MAX_DIMENSION + 1u),
             MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->begin_scene(g_api->self, UINT32_MAX, UINT32_MAX), MOTECH_ERR_INVALID);
    /* the scene is still usable afterwards */
    begin_top_down(4.0f, 0.0f, 0.0f);
    finish();
}

static void test_determinism_and_present(void) {
    MoTechSceneMesh *floor = make_quad(0, 0.0f, 3.0f, true, motech_material_default());
    MoTechSceneGeometry geo = {floor, 1};
    CHECK_EQ(g_api->set_geometry(g_api->self, &geo), MOTECH_OK);
    MoTechLight l = bulb_light(1, 2, 0, 6.0f, 0.0f);
    uint64_t hashes[2];
    for (size_t i = 0; i < 2; i++) {
        begin_top_down(4.0f, 0.05f, 0.1f);
        CHECK_EQ(g_api->submit_light(g_api->self, &l), MOTECH_OK);
        finish();
        hashes[i] = motech_render_hash(g_buf, sizeof(g_buf));
    }
    CHECK_EQ(hashes[0], hashes[1]);
    CHECK(px(8, 8)[1] > px(0, 0)[1]);

    /* a finished scene draws into a 2D renderer frame, pixel for pixel */
    MoTechSoftRenderer *rend = motech_soft_renderer_create();
    CHECK(rend != nullptr);
    const MoTechRendererApi *ra = motech_soft_renderer_api(rend);
    const MoTechSoftScene *none = nullptr;
    CHECK_EQ(motech_soft_scene_present(none, ra), MOTECH_ERR_INVALID);
    uint8_t shot[SIZE * SIZE * 4];
    uint32_t w = 0, h = 0;
    CHECK_EQ(ra->begin_frame(ra->self, SIZE, SIZE), MOTECH_OK);
    CHECK_EQ(ra->clear(ra->self, (MoTechColor){9, 9, 9, 255}), MOTECH_OK);
    CHECK_EQ(ra->end_frame(ra->self), MOTECH_OK);
    CHECK_EQ(ra->begin_frame(ra->self, SIZE, SIZE), MOTECH_OK);
    CHECK_EQ(ra->clear(ra->self, (MoTechColor){9, 9, 9, 255}), MOTECH_OK);
    CHECK_EQ(g_api->begin_scene(g_api->self, SIZE, SIZE), MOTECH_OK);
    CHECK_EQ(motech_soft_scene_present((const MoTechSoftScene *)g_api->self, ra),
             MOTECH_ERR_INVALID);
    MoTechSceneCamera cam = top_down(4.0f);
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    MoTechSceneEnvironment dark = {{0, 0, 0}, {0, 0, 0}};
    CHECK_EQ(g_api->set_environment(g_api->self, &dark), MOTECH_OK);
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_OK);
    CHECK_EQ(motech_soft_scene_present((const MoTechSoftScene *)g_api->self, ra), MOTECH_OK);
    CHECK_EQ(ra->end_frame(ra->self), MOTECH_OK);
    CHECK_EQ(ra->readback_rgba(ra->self, shot, sizeof(shot), &w, &h), MOTECH_OK);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_buf, sizeof(g_buf), &w, &h), MOTECH_OK);
    CHECK_EQ(memcmp(shot, g_buf, sizeof(shot)), 0);
    MoTechRendererApi broken = *ra;
    broken.draw_quad = nullptr;
    CHECK_EQ(motech_soft_scene_present((const MoTechSoftScene *)g_api->self, &broken),
             MOTECH_ERR_INVALID);
    motech_soft_renderer_destroy(rend);
    CHECK_EQ(g_api->set_geometry(g_api->self, nullptr), MOTECH_OK);
}

static void test_numeric_limits(void) {
    /* lights that would be accepted and then light nothing or infinitely are refused */
    MoTechLight sun = sun_light(0, -1.0e30f, 0, 1.0f);
    CHECK(!motech_light_valid(&sun));
    sun = sun_light(0, -984.0f, 37.0f, 1.0f);
    CHECK(motech_light_valid(&sun));
    sun.intensity = 1.0e30f;
    sun.color = (MoTechVec3){1.0e30f, 0, 0};
    CHECK(!motech_light_valid(&sun));

    /* an up vector along forward is refused even when rounding leaves a cross product */
    CHECK_EQ(g_api->begin_scene(g_api->self, 37, 1), MOTECH_OK);
    MoTechSceneCamera cam = top_down(4.0f);
    cam.forward = (MoTechVec3){0.1f, 0.2f, 0.3f};
    for (int i = 1; i <= 16; i++) {
        float k = (float)i * 0.7f;
        cam.up = motech_vec3_scale(cam.forward, k);
        CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_ERR_INVALID);
    }
    cam.up = (MoTechVec3){0.1f, 0.201f, 0.3f}; /* close, but a real angle */
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    cam = top_down(4.0f);
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    MoTechSceneEnvironment env = {{0, 0, 0}, {0, 0, 0}};
    CHECK_EQ(g_api->set_environment(g_api->self, &env), MOTECH_OK);
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_OK);

    /* light past the float range saturates to white, also under a blended pane */
    MoTechMaterial hot = motech_material_default();
    hot.emissive = (MoTechVec3){FLT_MAX, FLT_MAX, FLT_MAX};
    MoTechMaterial glass = glow(1, 1, 1);
    glass.opacity = 0.5f;
    glass.alpha_mode = MOTECH_SCENE_ALPHA_BLEND;
    MoTechSceneMesh *floor = make_quad(0, 0.0f, 4.0f, true, hot);
    MoTechSceneMesh *pane = make_quad(1, 1.0f, 4.0f, true, glass);
    MoTechMat4 aside = motech_mat4_translation(motech_vec3(0.1f, 0.0f, 0.3f));
    begin_top_down(4.0f, FLT_MAX, 0.0f);
    put(floor, aside, nullptr);
    put(pane, aside, nullptr);
    put(pane, aside, nullptr);
    finish();
    CHECK(is_rgb(8, 8, 255, 255, 255, 0));
}

/* A floor that reaches far behind the eye keeps the part in front of the near plane. */
static void test_long_floor_near_clip(void) {
    const float reach = 1.0e7f;
    MoTechSceneMesh *floor = make_quad(0, -1.0f, 4.0f, true, glow(1, 1, 1));
    g_verts[0][0].position.z = -reach;
    g_verts[0][1].position.z = reach;
    g_verts[0][2].position.z = reach;
    g_verts[0][3].position.z = -reach;
    MoTechSceneCamera cam = {{0, 0, 0}, {0, 0, -1}, {0, 1, 0}, 1.5707964f, 0.1f, 100.0f};
    MoTechSceneEnvironment env = {{0, 0, 0}, {0, 0, 0}};
    CHECK_EQ(g_api->begin_scene(g_api->self, SIZE, SIZE), MOTECH_OK);
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    CHECK_EQ(g_api->set_environment(g_api->self, &env), MOTECH_OK);
    put(floor, motech_mat4_identity(), nullptr);
    finish();
    CHECK(is_rgb(8, 15, 255, 255, 255, 0)); /* the floor at the feet */
    CHECK(is_rgb(8, 0, 0, 0, 0, 0));        /* the sky */
}

/* A vector too short for its squares is still a direction, and a zero one is not. */
static void test_tiny_directions(void) {
    const float tiny = 3.0e-23f; /* its square rounds to the smallest subnormal */
    MoTechLight spot = bulb_light(0, 2, 0, 4.0f, 0.0f);
    spot.type = MOTECH_LIGHT_SPOT;
    spot.outer_cone = 0.6f;
    spot.direction = (MoTechVec3){0, -tiny, 0};
    CHECK(motech_light_valid(&spot));
    spot.direction = (MoTechVec3){0, 0, 0};
    CHECK(!motech_light_valid(&spot));

    CHECK_EQ(g_api->begin_scene(g_api->self, 1, 1), MOTECH_OK);
    MoTechSceneCamera cam = top_down(4.0f);
    cam.forward = (MoTechVec3){0, -tiny, 0};
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    cam = top_down(4.0f);
    cam.up = (MoTechVec3){0, 0, -tiny};
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    cam.up = (MoTechVec3){0, 0, 0};
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_ERR_INVALID);
    cam = top_down(4.0f);
    MoTechSceneEnvironment env = {{0, 0, 0}, {0, 0, 0}};
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    CHECK_EQ(g_api->set_environment(g_api->self, &env), MOTECH_OK);
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_OK);
}

/* An area light whose right axis runs along its normal has no rectangle, however it rounds. */
static void test_area_right_along_normal(void) {
    MoTechLight panel = bulb_light(0, 2, 0, 4.0f, 0.0f);
    panel.type = MOTECH_LIGHT_AREA;
    panel.half_width = 1.0f;
    panel.half_height = 1.0f;
    panel.direction = (MoTechVec3){0.1f, 0.2f, 0.3f};
    for (int i = 1; i <= 16; i++) {
        panel.right = motech_vec3_scale(panel.direction, (float)i * 0.7f);
        CHECK(!motech_light_valid(&panel));
    }
    panel.right = (MoTechVec3){0.1f, 0.201f, 0.3f}; /* close, but a real angle */
    CHECK(motech_light_valid(&panel));
}

static void test_conformance(void) {
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_scene(&report, g_api), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    CHECK(report.passed > 30);

    /* a table with a hole is reported */
    MoTechSceneApi broken = *g_api;
    broken.submit_light = nullptr;
    CHECK(!motech_scene_api_complete(&broken));
    broken = *g_api;
    broken.limits.lights = 0;
    CHECK(!motech_scene_api_complete(&broken));
    broken = *g_api;
    broken.limits.instances = 0;
    CHECK(!motech_scene_api_complete(&broken));
    broken = *g_api;
    broken.set_mesh_shown = nullptr;
    CHECK(!motech_scene_api_complete(&broken));
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_scene(&report, &broken), MOTECH_ERR_CONTRACT);
    CHECK(report.first_failure[0] != 0);
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_scene(&report, nullptr), MOTECH_ERR_CONTRACT);
}

/* 2 by 2 texels: red and green over blue and a clear white. */
static const uint8_t g_texels[] = {255, 0, 0,   255, 0,   255, 0,   255,
                                   0,   0, 255, 255, 255, 255, 255, 0};
static const MoTechImage g_image = {2, 2, g_texels};

static MoTechSceneTexture nearest(void) {
    return (MoTechSceneTexture){.image = &g_image,
                                .id = 1,
                                .wrap_u = MOTECH_SCENE_WRAP_CLAMP,
                                .wrap_v = MOTECH_SCENE_WRAP_CLAMP};
}

static MoTechMaterial unlit(const MoTechSceneTexture *texture) {
    MoTechMaterial m = motech_material_default();
    m.flags = MOTECH_SURFACE_UNLIT;
    m.texture = texture;
    return m;
}

/* Draws one quad that fills the view from above, so u runs right and v runs down. */
static void draw_full(const MoTechMaterial *m, float background) {
    MoTechSceneMesh *quad = make_quad(0, 0.0f, 4.0f, true, *m);
    begin_top_down(4.0f, 0.0f, background);
    put(quad, motech_mat4_identity(), nullptr);
    finish();
}

static void test_texture_rules(void) {
    MoTechSceneTexture t = nearest();
    MoTechMaterial m = unlit(&t);
    CHECK(motech_material_valid(&m));
    t.id = 0;
    CHECK(!motech_material_valid(&m));
    t = nearest();
    t.image = nullptr;
    CHECK(!motech_material_valid(&m));
    MoTechImage empty = {0, 2, g_texels};
    t.image = &empty;
    CHECK(!motech_material_valid(&m));
    t = nearest();
    t.wrap_v = MOTECH_SCENE_WRAP_CLAMP + 1;
    CHECK(!motech_material_valid(&m));
    t = nearest();
    t.color_space = MOTECH_SCENE_SRGB + 1;
    CHECK(!motech_material_valid(&m));
    t = nearest();
    t.reserved = 1;
    CHECK(!motech_material_valid(&m));
    /* a cutoff belongs to the mask only */
    m = unlit(nullptr);
    m.alpha_cutoff = 0.5f;
    CHECK(!motech_material_valid(&m));
    m.alpha_mode = MOTECH_SCENE_ALPHA_MASK;
    CHECK(motech_material_valid(&m));
    m.alpha_cutoff = NAN;
    CHECK(!motech_material_valid(&m));
    m = unlit(nullptr);
    m.alpha_mode = MOTECH_SCENE_ALPHA_BLEND + 1;
    CHECK(!motech_material_valid(&m));
    /* vertices with a coordinate or a color out of range are refused */
    MoTechSceneGeometry geo = {make_quad(0, 0.0f, 1.0f, true, motech_material_default()), 1};
    g_verts[0][1].u = NAN;
    CHECK_EQ(g_api->set_geometry(g_api->self, &geo), MOTECH_ERR_INVALID);
    g_verts[0][1].u = 0.0f;
    g_verts[0][1].color[3] = 1.5f;
    CHECK_EQ(g_api->set_geometry(g_api->self, &geo), MOTECH_ERR_INVALID);
    g_verts[0][1].color[3] = 1.0f;
    g_verts[0][1].color[0] = -1.0f;
    CHECK_EQ(g_api->set_geometry(g_api->self, &geo), MOTECH_ERR_INVALID);
}

static void test_texture_sampling(void) {
    /* 0 and 0 is the top left of the image, and an unlit surface needs no light */
    MoTechSceneTexture t = nearest();
    MoTechMaterial m = unlit(&t);
    draw_full(&m, 0.0f);
    CHECK(is_rgb(1, 1, 255, 0, 0, 0));
    CHECK(is_rgb(14, 1, 0, 255, 0, 0));
    CHECK(is_rgb(1, 14, 0, 0, 255, 0));
    CHECK(is_rgb(14, 14, 255, 255, 255, 0)); /* an opaque surface ignores the texel alpha */

    /* repeat shows the image twice across, clamp continues its edge */
    MoTechSceneMesh *quad = make_quad(0, 0.0f, 4.0f, true, m);
    g_verts[0][2].u = 2.0f;
    g_verts[0][3].u = 2.0f;
    for (uint32_t wrap = 0; wrap < 2; wrap++) {
        t.wrap_u = wrap;
        begin_top_down(4.0f, 0.0f, 0.0f);
        put(quad, motech_mat4_identity(), &m);
        finish();
        CHECK(is_rgb(1, 1, 255, 0, 0, 0));
        CHECK(is_rgb(5, 1, 0, 255, 0, 0));
        CHECK(wrap == MOTECH_SCENE_WRAP_REPEAT ? is_rgb(9, 1, 255, 0, 0, 0)
                                               : is_rgb(9, 1, 0, 255, 0, 0));
    }

    /* linear mixes red and green at the middle, and the output takes the square root */
    t = nearest();
    t.linear = 1;
    draw_full(&m, 0.0f);
    CHECK(px(8, 1)[0] > 150 && px(8, 1)[0] < 200);
    CHECK(px(8, 1)[1] > 170 && px(8, 1)[1] < 210);

    /* an sRGB byte is decoded: 128 is 0.216 linear and 118 after the output curve */
    static const uint8_t gray[] = {128, 128, 128, 255};
    static const MoTechImage gray_image = {1, 1, gray};
    t = nearest();
    t.image = &gray_image;
    draw_full(&m, 0.0f);
    CHECK(is_rgb(8, 8, 181, 181, 181, 1));
    t.color_space = MOTECH_SCENE_SRGB;
    draw_full(&m, 0.0f);
    CHECK(is_rgb(8, 8, 118, 118, 118, 1));
}

static void test_vertex_color(void) {
    /* the tint runs from black at the left to the base color at the right */
    MoTechMaterial m = unlit(nullptr);
    m.base_color = (MoTechVec3){1.0f, 0.25f, 0.0f};
    MoTechSceneMesh *quad = make_quad(0, 0.0f, 4.0f, true, m);
    for (size_t i = 0; i < 2; i++) {
        g_verts[0][i].color[0] = 0.0f;
        g_verts[0][i].color[1] = 0.0f;
        g_verts[0][i].color[2] = 0.0f;
    }
    begin_top_down(4.0f, 0.0f, 0.0f);
    put(quad, motech_mat4_identity(), nullptr);
    finish();
    for (uint32_t x = 0; x < SIZE; x++) {
        double linear = ((double)x + 0.5) / (double)SIZE;
        CHECK(is_rgb(x, 5, (int)(sqrt(linear) * 255.0 + 0.5),
                     (int)(sqrt(linear * 0.25) * 255.0 + 0.5), 0, 1));
    }
    /* a lit surface multiplies its light by the tint too */
    quad = make_quad(0, 0.0f, 4.0f, true, motech_material_default());
    for (size_t i = 0; i < 4; i++) {
        g_verts[0][i].color[1] = 0.25f;
    }
    begin_top_down(4.0f, 1.0f, 0.0f);
    put(quad, motech_mat4_identity(), nullptr);
    finish();
    CHECK(is_rgb(8, 5, 255, 128, 255, 1));
}

/* Coordinates follow the perspective: half the way to the horizon is not half the picture. */
static void test_perspective_coordinates(void) {
    MoTechSceneTexture t = nearest();
    MoTechMaterial m = unlit(&t);
    MoTechSceneMesh *floor = make_quad(0, 0.0f, 8.0f, true, m);
    MoTechSceneCamera cam = {{0, 1, 8}, {0, 0, -1}, {0, 1, 0}, 1.5707964f, 0.1f, 100.0f};
    MoTechSceneEnvironment dark = {{0, 0, 0}, {0, 0, 0}};
    CHECK_EQ(g_api->begin_scene(g_api->self, SIZE, SIZE), MOTECH_OK);
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    CHECK_EQ(g_api->set_environment(g_api->self, &dark), MOTECH_OK);
    put(floor, motech_mat4_identity(), nullptr);
    finish();
    /* v is a half 8 units ahead, which is one pixel under the horizon */
    CHECK(is_rgb(7, 8, 255, 0, 0, 0));
    CHECK(is_rgb(7, 9, 0, 0, 255, 0));
    CHECK(is_rgb(7, 15, 0, 0, 255, 0));
}

static void test_alpha_modes(void) {
    MoTechSceneTexture t = nearest();
    MoTechMaterial m = unlit(&t);
    m.alpha_mode = MOTECH_SCENE_ALPHA_MASK;
    m.alpha_cutoff = 0.5f;
    draw_full(&m, 0.25f);
    CHECK(is_rgb(1, 1, 255, 0, 0, 0));
    CHECK(is_rgb(14, 14, 128, 128, 128, 1)); /* the clear texel is cut out */

    /* a blended quad that is submitted first still lies over the opaque one behind it */
    MoTechMaterial glass = unlit(nullptr);
    glass.alpha_mode = MOTECH_SCENE_ALPHA_BLEND;
    glass.opacity = 0.5f;
    MoTechMaterial red = unlit(nullptr);
    red.base_color = (MoTechVec3){1.0f, 0.0f, 0.0f};
    MoTechMat4 aside = motech_mat4_translation(motech_vec3(0.1f, 0.0f, 0.3f));
    MoTechSceneMesh *pane = make_quad(0, 1.0f, 2.0f, true, glass);
    MoTechSceneMesh *back = make_quad(1, 0.0f, 4.0f, true, red);
    begin_top_down(4.0f, 0.0f, 0.0f);
    put(pane, aside, nullptr);
    put(back, aside, nullptr);
    finish();
    CHECK(is_rgb(8, 8, 255, 180, 180, 1));
    /* the vertex alpha takes part, and an opaque material ignores it */
    for (size_t i = 0; i < 4; i++) {
        g_verts[0][i].color[3] = 0.0f;
    }
    begin_top_down(4.0f, 0.0f, 0.0f);
    put(pane, aside, nullptr);
    put(back, aside, nullptr);
    finish();
    CHECK(is_rgb(8, 8, 255, 0, 0, 0));
    begin_top_down(4.0f, 0.0f, 0.0f);
    MoTechMaterial solid = unlit(nullptr);
    put(pane, aside, &solid);
    finish();
    CHECK(is_rgb(8, 8, 255, 255, 255, 0));
}

/* The cut out part of a masked blocker casts no shadow. */
static void test_masked_shadow(void) {
    static const uint8_t halves[] = {255, 255, 255, 255, 255, 255, 255, 0};
    static const MoTechImage image = {2, 1, halves};
    MoTechSceneTexture t = nearest();
    t.image = &image;
    MoTechMaterial mask = motech_material_default();
    mask.texture = &t;
    mask.alpha_mode = MOTECH_SCENE_ALPHA_MASK;
    mask.alpha_cutoff = 0.5f;
    MoTechSceneMesh *floor = make_quad(0, 0.0f, 4.0f, true, motech_material_default());
    MoTechSceneMesh *blocker = make_quad(1, 5.0f, 2.0f, true, mask); /* above the camera */
    MoTechLight sun = sun_light(0, -1, 0, 3.0f);
    begin_top_down(4.0f, 0.0f, 0.0f);
    CHECK_EQ(g_api->submit_light(g_api->self, &sun), MOTECH_OK);
    put(floor, motech_mat4_identity(), nullptr);
    put(blocker, motech_mat4_identity(), nullptr);
    finish();
    CHECK(is_rgb(5, 9, 0, 0, 0, 0));
    CHECK(px(10, 9)[1] > 100);
}

int main(void) {
    test_begin();
    MoTechSoftScene *scene = motech_soft_scene_create();
    CHECK(scene != nullptr);
    CHECK(motech_soft_scene_api(nullptr) == nullptr);
    g_api = motech_soft_scene_api(scene);
    test_math();
    test_material();
    test_lights();
    test_pbr();
    test_frame_rules();
    test_background_and_ambient();
    test_geometry_validation();
    test_depth_and_facing();
    test_instances_move();
    test_translucent();
    test_shadows();
    test_near_clip();
    test_long_floor_near_clip();
    test_tiny_directions();
    test_area_right_along_normal();
    test_limits();
    test_triangle_limit();
    test_weird_sizes();
    test_determinism_and_present();
    test_texture_rules();
    test_texture_sampling();
    test_vertex_color();
    test_perspective_coordinates();
    test_alpha_modes();
    test_masked_shadow();
    test_numeric_limits();
    test_conformance();
    motech_soft_scene_destroy(scene);
    return test_finish();
}

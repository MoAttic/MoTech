#include "check.h"
#include "light_figure.h"
#include "motech/interp.h"
#include "motech/scene.h"

/*
 * The light of a 3D preview: its place on the screen for every way to look at a model, the lights
 * that a scene gets from it, and a ball that is lit from below left in a picture.
 */

constexpr uint32_t SIZE = 32;
constexpr double NEAR_PART = 0.005; /* the parts are stated with two digits */

static const MoTechPreviewBasis PLAIN = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
static const MoTechPreviewBasis MIRRORED = {{-1, 0, 0}, {0, 1, 0}, {0, 0, 1}};

static void check_place(const MoTechPreviewBasis *basis) {
    MoTechPreviewLight light = {0};
    CHECK(motech_preview_light(basis, &light));
    CHECK_NEAR(motech_vec3_length(light.to_light), 1.0, 1e-6);
    CHECK_NEAR(motech_vec3_dot(basis->right, light.to_light), -0.40, NEAR_PART);
    CHECK_NEAR(motech_vec3_dot(basis->up, light.to_light), -0.55, NEAR_PART);
    CHECK_NEAR(motech_vec3_dot(basis->front, light.to_light), 0.73, NEAR_PART);
}

/* The light keeps its place on the screen, whichever axes a title mirrors or how it is turned. */
static void test_place(void) {
    for (uint32_t signs = 0; signs < 8; signs++) {
        const MoTechPreviewBasis basis = {{(signs & 1u) != 0 ? -1.0f : 1.0f, 0, 0},
                                          {0, (signs & 2u) != 0 ? -1.0f : 1.0f, 0},
                                          {0, 0, (signs & 4u) != 0 ? -1.0f : 1.0f}};
        check_place(&basis);
    }
    const MoTechInterpSpin tumble = {.axis = {0.6f, 0, 0.8f}, .radians_per_second = 1.0};
    for (uint32_t i = 0; i < 20; i++) {
        MoTechInterpSpinPose pose = {0};
        CHECK_EQ(motech_interp_spin(&tumble, (double)i, &pose), MOTECH_OK);
        const MoTechPreviewBasis basis = {motech_quat_rotate(pose.rotation, PLAIN.right),
                                          motech_quat_rotate(pose.rotation, PLAIN.up),
                                          motech_quat_rotate(pose.rotation, PLAIN.front)};
        check_place(&basis);
    }
}

/* What a title with signed bytes for a direction stores, at a length of 120. */
static void check_bytes(const MoTechPreviewBasis *basis, long long x, long long y, long long z) {
    MoTechPreviewLight light = {0};
    CHECK(motech_preview_light(basis, &light));
    const MoTechVec3 d = motech_vec3_scale(light.to_light, 120.0f);
    CHECK_EQ(llroundf(d.x), x);
    CHECK_EQ(llroundf(d.y), y);
    CHECK_EQ(llroundf(d.z), z);
    static const uint8_t ambient[] = {96, 102, 112};
    static const uint8_t diffuse[] = {156, 148, 136};
    CHECK_EQ(memcmp(light.ambient, ambient, sizeof ambient), 0);
    CHECK_EQ(memcmp(light.diffuse, diffuse, sizeof diffuse), 0);
}

static void test_refusals(void) {
    MoTechPreviewLight kept = {.to_light = {7, 7, 7}};
    MoTechPreviewBasis bad[5] = {PLAIN, PLAIN, PLAIN, PLAIN, PLAIN};
    bad[0].right = (MoTechVec3){0, 0, 0};
    bad[1].up = (MoTechVec3){0, 1.01f, 0};
    bad[2].front = PLAIN.up;
    bad[3].front = (MoTechVec3){0, 0, NAN};
    bad[4].right = (MoTechVec3){INFINITY, 0, 0};
    for (size_t i = 0; i < 5; i++) {
        CHECK(!motech_preview_light(&bad[i], &kept));
    }
    CHECK(!motech_preview_light(nullptr, &kept));
    CHECK(!motech_preview_light(&PLAIN, nullptr));
    CHECK_EQ(kept.to_light.x, 7.0f);

    MoTechLight sun = {.intensity = 7.0f};
    MoTechLevelLight level = {.exposure = 7.0f};
    const MoTechPreviewLight nowhere = {0};
    CHECK(!motech_preview_light_scene(&nowhere, &sun, &level));
    CHECK(!motech_preview_light_scene(nullptr, &sun, &level));
    CHECK(!motech_preview_light_scene(&kept, nullptr, &level));
    CHECK(!motech_preview_light_scene(&kept, &sun, nullptr));
    CHECK(sun.intensity == 7.0f && level.exposure == 7.0f);
}

/* The linear light of an sRGB byte. */
static double linear_of(uint8_t level) {
    return pow(((double)level / 255.0 + 0.055) / 1.055, 2.4);
}

/* The lights are valid, the sun travels away from the light and the colors keep their brightness.
 */
static void test_scene_lights(void) {
    MoTechPreviewLight light = {0};
    MoTechLight sun = {0};
    MoTechLevelLight level = {0};
    CHECK(motech_preview_light(&PLAIN, &light));
    CHECK(motech_preview_light_scene(&light, &sun, &level));
    CHECK(motech_light_valid(&sun));
    CHECK(motech_level_light_valid(&level));
    MoTechLightSample sample = {0};
    CHECK(motech_light_sample(&sun, (MoTechVec3){3, 4, 5}, &sample));
    CHECK_NEAR(motech_vec3_dot(sample.to_light, light.to_light), 1.0, 1e-6);

    MoTechMaterial matte = motech_material_default();
    matte.roughness = 1.0f;
    const MoTechVec3 lit = motech_pbr_shade(&matte, sample.to_light, sample.to_light, &sample);
    CHECK_NEAR(lit.x, linear_of(light.diffuse[0]), 0.02);
    CHECK_NEAR(lit.y, linear_of(light.diffuse[1]), 0.02);
    CHECK_NEAR(lit.z, linear_of(light.diffuse[2]), 0.02);
    static const MoTechVec3 sides[] = {{0, 1, 0}, {0, -1, 0}, {1, 0, 0}};
    for (size_t i = 0; i < sizeof sides / sizeof sides[0]; i++) { /* even from all sides */
        const MoTechVec3 around = motech_level_light_ambient(&level, sides[i]);
        CHECK_NEAR(around.x, linear_of(light.ambient[0]), 1e-5);
        CHECK_NEAR(around.y, linear_of(light.ambient[1]), 1e-5);
        CHECK_NEAR(around.z, linear_of(light.ambient[2]), 1e-5);
    }
}

static uint8_t g_frame[SIZE * SIZE * 4];

/* The red of a pixel of the last picture. */
static uint8_t red_at(uint32_t x, uint32_t y) {
    return g_frame[((size_t)y * SIZE + x) * 4u];
}

/* Draws a ball from the front under the preview light of a basis. */
static void draw_ball(const MoTechSceneApi *api, const MoTechPreviewBasis *basis) {
    static FigureMesh ball;
    ball.count = 0;
    figure_ball(&ball, (MoTechVec3){0, 0, 0}, (MoTechVec3){1, 1, 1}, 12);
    const MoTechSceneMesh mesh = figure_mesh(&ball, motech_material_default());
    const MoTechSceneGeometry geometry = {&mesh, 1};
    const MoTechSceneCamera ahead = {{0, 0, 4}, {0, 0, -1}, {0, 1, 0}, 0.8f, 0.1f, 100.0f};
    const MoTechSceneEnvironment dark = {{0, 0, 0}, {0, 0, 0}};
    MoTechPreviewLight light = {0};
    MoTechLight sun = {0};
    MoTechLevelLight level = {0};
    uint32_t w = 0;
    uint32_t h = 0;
    CHECK(motech_preview_light(basis, &light));
    CHECK(motech_preview_light_scene(&light, &sun, &level));
    CHECK_EQ(api->set_geometry(api->self, &geometry), MOTECH_OK);
    CHECK_EQ(api->set_level_light(api->self, &level), MOTECH_OK);
    CHECK_EQ(api->begin_scene(api->self, SIZE, SIZE), MOTECH_OK);
    CHECK_EQ(api->set_camera(api->self, &ahead), MOTECH_OK);
    CHECK_EQ(api->set_environment(api->self, &dark), MOTECH_OK);
    CHECK_EQ(api->submit_light(api->self, &sun), MOTECH_OK);
    CHECK_EQ(api->end_scene(api->self), MOTECH_OK);
    CHECK_EQ(api->readback_rgba(api->self, g_frame, sizeof g_frame, &w, &h), MOTECH_OK);
    CHECK_EQ(api->set_geometry(api->self, nullptr), MOTECH_OK);
}

/* The lower left of the ball is the brightest quarter. A mirrored basis moves it to the right. */
static void test_picture(void) {
    constexpr uint32_t low = 11;
    constexpr uint32_t high = SIZE - 1 - low;
    MoTechSoftScene *scene = motech_soft_scene_create();
    CHECK(scene != nullptr);
    if (!scene) {
        return;
    }
    const MoTechSceneApi *api = motech_soft_scene_api(scene);
    draw_ball(api, &PLAIN);
    CHECK(red_at(low, high) > red_at(high, high)); /* row 0 is the top */
    CHECK(red_at(low, high) > red_at(low, low));
    CHECK(red_at(high, low) > 0); /* the light from all sides reaches the far side */
    CHECK(red_at(low, high) > red_at(high, low) + 40);
    draw_ball(api, &MIRRORED);
    CHECK(red_at(high, high) > red_at(low, high));
    CHECK(red_at(high, high) > red_at(low, low) + 40);
    motech_soft_scene_destroy(scene);
}

int main(void) {
    test_begin();
    test_place();
    check_bytes(&PLAIN, -48, -66, 88);
    check_bytes(&MIRRORED, 48, -66, 88);
    check_bytes(&(MoTechPreviewBasis){{1, 0, 0}, {0, 1, 0}, {0, 0, -1}}, -48, -66, -88);
    test_refusals();
    test_scene_lights();
    test_picture();
    return test_finish();
}

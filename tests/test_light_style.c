#include <float.h>

#include "check.h"
#include "light_figure.h"
#include "motech/scene.h"

/*
 * The light of a level: the built in styles, the sky and ground light, the rim, the bend under the
 * ceiling, and lamps with a size, first as functions and then in pictures of the scene renderer.
 */

constexpr uint32_t SIZE = 32;
constexpr float PI = 3.14159265f;

static const MoTechSceneApi *g_api;
static uint8_t g_frame[SIZE * SIZE * 4];
static FigureMesh g_mesh;

static MoTechLevelLight level_with(MoTechLightStyleId id) {
    MoTechLevelLight level = {.sky = {0.2f, 0.3f, 0.5f},
                              .ground = {0.3f, 0.2f, 0.1f},
                              .shadow_tint = {0.05f, 0.05f, 0.2f},
                              .rim = {0.5f, 0.6f, 0.8f},
                              .rim_direction = {0, 0, 1},
                              .exposure = 1.0f,
                              .ceiling = 0.9f};
    CHECK(motech_light_style_get(id, &level.style));
    return level;
}

static void test_styles(void) {
    static const char *const names[MOTECH_LIGHT_STYLE_COUNT] = {
        "clean-directional", "authentic-dark", "high-contrast", "warm-torchlight"};
    MoTechLightStyle by_id[MOTECH_LIGHT_STYLE_COUNT];
    for (uint32_t i = 0; i < MOTECH_LIGHT_STYLE_COUNT; i++) {
        MoTechLightStyle found = {0};
        CHECK_STR(motech_light_style_name((MoTechLightStyleId)i), names[i]);
        CHECK(motech_light_style_get((MoTechLightStyleId)i, &by_id[i]));
        CHECK(motech_light_style_valid(&by_id[i]));
        CHECK(motech_light_style_find(names[i], &found));
        CHECK(figure_same_bits(&found, &by_id[i], sizeof(found)));
        for (uint32_t k = 0; k < i; k++) {
            CHECK(!figure_same_bits(&by_id[k], &by_id[i], sizeof(found)));
        }
    }
    MoTechLightStyle kept = by_id[2];
    CHECK(!motech_light_style_find("clean", &kept));
    CHECK(!motech_light_style_find("", &kept));
    CHECK(!motech_light_style_find(nullptr, &kept));
    CHECK(!motech_light_style_find(names[0], nullptr));
    CHECK(!motech_light_style_get(MOTECH_LIGHT_STYLE_COUNT, &kept));
    CHECK(figure_same_bits(&kept, &by_id[2], sizeof(kept)));
    CHECK(motech_light_style_name(MOTECH_LIGHT_STYLE_COUNT) == nullptr);
}

static void test_valid(void) {
    const MoTechLevelLight good = level_with(MOTECH_LIGHT_STYLE_HIGH_CONTRAST);
    CHECK(motech_level_light_valid(&good));
    CHECK(!motech_level_light_valid(nullptr));
    CHECK(!motech_light_style_valid(nullptr));
    MoTechLevelLight bad[9];
    for (size_t i = 0; i < 9; i++) {
        bad[i] = good;
    }
    bad[0].sky.x = -0.1f;
    bad[1].ground.y = NAN;
    bad[2].shadow_tint.z = INFINITY;
    bad[3].rim_direction = (MoTechVec3){0, 0, 0};
    bad[4].exposure = 0.0f;
    bad[5].ceiling = 0.1f;
    bad[6].ceiling = 1.1f;
    bad[7].style.saturation = 2.1f;
    bad[8].style.floor = 0.0f;
    for (size_t i = 0; i < 9; i++) {
        CHECK(!motech_level_light_valid(&bad[i]));
    }
    MoTechLevelLight plain = bad[3];
    plain.rim = (MoTechVec3){0, 0, 0};
    CHECK(motech_level_light_valid(&plain)); /* a black rim needs no direction */
}

static void test_weigh(void) {
    MoTechLightStyle style = {.suns = {1, 1, 1},
                              .lamps = {2, 1, 0.5f},
                              .sky = {0, 0, 0},
                              .bounce = {1, 1, 1},
                              .floor = 1.0f,
                              .saturation = 1.0f};
    const MoTechVec3 color = {0.2f, 0.4f, 0.8f};
    MoTechVec3 c = motech_light_style_weigh(&style, MOTECH_LIGHT_PART_LAMPS, color);
    CHECK_NEAR(c.x, 0.4, 1e-6);
    CHECK_NEAR(c.y, 0.4, 1e-6);
    CHECK_NEAR(c.z, 0.4, 1e-6);
    c = motech_light_style_weigh(&style, MOTECH_LIGHT_PART_SKY, color);
    CHECK_NEAR(motech_vec3_largest(c), 0.0, 0.0);
    style.saturation = 0.0f;
    c = motech_light_style_weigh(&style, MOTECH_LIGHT_PART_SUNS, color);
    CHECK_NEAR(c.x, c.y, 1e-6);
    CHECK_NEAR(c.y, c.z, 1e-6);
    style.saturation = 2.0f;
    c = motech_light_style_weigh(&style, MOTECH_LIGHT_PART_SUNS, (MoTechVec3){0, 0, 1});
    CHECK(c.x >= 0.0f && c.y >= 0.0f && c.z > 1.0f);
    c = motech_light_style_weigh(&style, MOTECH_LIGHT_PART_LAMPS, (MoTechVec3){FLT_MAX, 0, 0});
    CHECK(isfinite(c.x) && isfinite(c.y) && isfinite(c.z));
}

static void test_ambient_and_rim(void) {
    const MoTechLevelLight level = level_with(MOTECH_LIGHT_STYLE_CLEAN_DIRECTIONAL);
    MoTechVec3 up = motech_level_light_ambient(&level, (MoTechVec3){0, 1, 0});
    MoTechVec3 down = motech_level_light_ambient(&level, (MoTechVec3){0, -1, 0});
    MoTechVec3 side = motech_level_light_ambient(&level, (MoTechVec3){1, 0, 0});
    CHECK_NEAR(up.z, 0.5, 1e-6);
    CHECK_NEAR(down.x, 0.3, 1e-6);
    CHECK_NEAR(side.y, 0.25, 1e-6);
    /* The rim light comes from behind, so an outline that faces back takes it and a front none. */
    const MoTechVec3 eye = {0, 0, 1};
    MoTechVec3 outline =
        motech_level_light_rim(&level, motech_vec3_normalize((MoTechVec3){1, 0, -0.3f}), eye);
    MoTechVec3 front = motech_level_light_rim(&level, eye, eye);
    CHECK(outline.z > outline.x && outline.x > 0.0f);
    CHECK_NEAR(motech_vec3_largest(front), 0.0, 0.0);
}

/* No plateau, no change of hue and nothing over the ceiling. */
static void test_bend(void) {
    const MoTechVec3 dim = {0.1f, 0.5f, 0.2f};
    MoTechVec3 same = motech_light_bend(dim, 0.9f);
    CHECK(figure_same_bits(&same, &dim, sizeof(dim)));
    float last = 0.0f;
    for (uint32_t i = 1; i <= 40; i++) {
        float peak = (float)i * 0.05f;
        MoTechVec3 c = motech_light_bend((MoTechVec3){peak, peak * 0.5f, 0}, 0.9f);
        CHECK(c.x > last && c.x < 0.9f);
        CHECK_NEAR(c.y, c.x * 0.5f, 1e-6);
        last = c.x;
    }
    MoTechVec3 blast = motech_light_bend((MoTechVec3){FLT_MAX, 0, 0}, 0.5f);
    CHECK_NEAR(blast.x, 0.5, 1e-6);
}

static void test_backends(void) {
    CHECK_EQ(motech_light_backend_toggles(MOTECH_LIGHT_BACKEND_AUTHENTIC),
             (uint32_t)MOTECH_LIGHTING_BAKED);
    CHECK_EQ(motech_light_backend_toggles(MOTECH_LIGHT_BACKEND_BAKED),
             (uint32_t)MOTECH_LIGHTING_ALL);
    uint32_t traced = motech_light_backend_toggles(MOTECH_LIGHT_BACKEND_TRACED);
    CHECK_EQ(traced | MOTECH_LIGHTING_BAKED, (uint32_t)MOTECH_LIGHTING_ALL);
    CHECK_EQ(traced & MOTECH_LIGHTING_BAKED, 0u);
}

/* Pictures. */

static MoTechLight lamp(MoTechVec3 position, float intensity, float source_radius) {
    MoTechLight l = {0};
    l.type = MOTECH_LIGHT_POINT;
    l.flags = MOTECH_LIGHT_CAST_SHADOW;
    l.position = position;
    l.color = (MoTechVec3){1, 1, 1};
    l.intensity = intensity;
    l.attenuation = motech_attenuation_inverse_square(20.0f);
    l.source_radius = source_radius;
    return l;
}

/* Draws the shared mesh from above, or from the front, with one light. */
static void draw(const MoTechLevelLight *level, MoTechMaterial material, const MoTechLight *light,
                 bool front) {
    const MoTechSceneMesh mesh = figure_mesh(&g_mesh, material);
    const MoTechSceneGeometry geometry = {&mesh, 1};
    const MoTechSceneCamera above = {{0, 4, 0}, {0, -1, 0}, {0, 0, -1}, 1.5707964f, 0.1f, 100.0f};
    const MoTechSceneCamera ahead = {{0, 0, 4}, {0, 0, -1}, {0, 1, 0}, 0.8f, 0.1f, 100.0f};
    const MoTechSceneEnvironment dark = {{0, 0, 0}, {0, 0, 0}};
    uint32_t w = 0, h = 0;
    CHECK(!g_mesh.full);
    CHECK_EQ(g_api->set_geometry(g_api->self, &geometry), MOTECH_OK);
    CHECK_EQ(g_api->set_level_light(g_api->self, level), MOTECH_OK);
    CHECK_EQ(g_api->begin_scene(g_api->self, SIZE, SIZE), MOTECH_OK);
    CHECK_EQ(g_api->set_camera(g_api->self, front ? &ahead : &above), MOTECH_OK);
    CHECK_EQ(g_api->set_environment(g_api->self, &dark), MOTECH_OK);
    if (light) {
        CHECK_EQ(g_api->submit_light(g_api->self, light), MOTECH_OK);
    }
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_OK);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_frame, sizeof(g_frame), &w, &h), MOTECH_OK);
    CHECK_EQ(g_api->set_geometry(g_api->self, nullptr), MOTECH_OK);
}

static const uint8_t *px(uint32_t x, uint32_t y) {
    return g_frame + ((size_t)y * SIZE + x) * 4u;
}

static void floor_mesh(void) {
    g_mesh.count = 0;
    figure_box(&g_mesh, (MoTechVec3){0, -0.5f, 0}, (MoTechVec3){5, 0.5f, 5});
}

/* A strong lamp close to a floor fades from its middle on. It has no flat core and no hard rim,
 * and a black floor shows none of it. */
static void test_pool_is_no_disc(void) {
    floor_mesh();
    const MoTechLevelLight level = level_with(MOTECH_LIGHT_STYLE_CLEAN_DIRECTIONAL);
    const MoTechLight bright = lamp((MoTechVec3){0, 1, 0}, 6.0f, 0.2f);
    draw(&level, motech_material_default(), &bright, false);
    for (uint32_t x = SIZE / 2u; x + 2u < SIZE; x++) {
        CHECK(px(x, 16)[1] > px(x + 2u, 16)[1]);
        CHECK(px(x, 16)[1] - px(x + 1u, 16)[1] < 32);
    }
    CHECK(px(16, 16)[1] < 250);
    MoTechMaterial black = motech_material_default();
    black.base_color = (MoTechVec3){0, 0, 0};
    black.roughness = 1.0f;
    draw(&level, black, &bright, false);
    CHECK(px(4, 16)[1] < 24); /* only the faint highlight of a dielectric */
}

/* A lamp inside a projectile lights the floor when its source has the size of the projectile. */
static void test_lamp_in_projectile(void) {
    floor_mesh();
    figure_box(&g_mesh, (MoTechVec3){0, 1, 0}, (MoTechVec3){0.1f, 0.1f, 0.1f});
    const MoTechLight bare = lamp((MoTechVec3){0, 1, 0}, 6.0f, 0.0f);
    draw(nullptr, motech_material_default(), &bare, false);
    CHECK_EQ(px(22, 16)[1], 0);
    const MoTechLight sized = lamp((MoTechVec3){0, 1, 0}, 6.0f, 0.2f);
    draw(nullptr, motech_material_default(), &sized, false);
    CHECK(px(22, 16)[1] > 60);
    MoTechLight bad = sized;
    bad.source_radius = -0.1f;
    CHECK(!motech_light_valid(&bad));
    bad.source_radius = NAN;
    CHECK(!motech_light_valid(&bad));
}

/* A post before a lamp with a size has a soft edge: some floor is neither lit nor dark. */
static void test_soft_edge(void) {
    uint32_t between[2] = {0, 0};
    for (uint32_t soft = 0; soft < 2; soft++) {
        floor_mesh();
        figure_box(&g_mesh, (MoTechVec3){-1, 0.7f, 0}, (MoTechVec3){0.1f, 0.6f, 0.6f});
        const MoTechLight light = lamp((MoTechVec3){-3, 2, 0}, 30.0f, soft != 0 ? 0.5f : 0.0f);
        draw(nullptr, motech_material_default(), &light, false);
        for (uint32_t x = 14; x < 30; x++) {
            int step = px(x + 1u, 16)[1] - px(x, 16)[1];
            between[soft] += step > 6 ? 1u : 0u;
        }
    }
    CHECK(between[1] > between[0]);
}

/* A round body: each side follows its own normal, the light moves with the lamp, the outline takes
 * the rim, and every style gives another picture of the same scene. */
static void test_body(void) {
    g_mesh.count = 0;
    figure_ball(&g_mesh, (MoTechVec3){0, 0, 0}, (MoTechVec3){1, 1, 1}, 12);
    MoTechMaterial skin = motech_material_default();
    MoTechLevelLight level = level_with(MOTECH_LIGHT_STYLE_CLEAN_DIRECTIONAL);
    const MoTechLight left = lamp((MoTechVec3){-3, 0, 2}, 20.0f, 0.0f);
    const MoTechLight right = lamp((MoTechVec3){3, 0, 2}, 20.0f, 0.0f);
    draw(&level, skin, &left, true);
    CHECK(px(10, 16)[0] > px(21, 16)[0] + 40);
    draw(&level, skin, &right, true);
    CHECK(px(21, 16)[0] > px(10, 16)[0] + 40);

    draw(&level, skin, nullptr, true);
    CHECK(px(16, 8)[2] > px(16, 8)[0] + 10);   /* the top takes the blue sky */
    CHECK(px(16, 23)[0] > px(16, 23)[2] + 10); /* the bottom takes the brown ground */
    level.rim_direction = (MoTechVec3){-1, 0, 0};
    draw(&level, skin, nullptr, true);
    uint8_t without = px(24, 16)[2];
    skin.flags |= MOTECH_SURFACE_RIM;
    draw(&level, skin, nullptr, true);
    CHECK(px(24, 16)[2] > without + 10);

    uint64_t hash[MOTECH_LIGHT_STYLE_COUNT];
    for (uint32_t i = 0; i < MOTECH_LIGHT_STYLE_COUNT; i++) {
        level = level_with((MoTechLightStyleId)i);
        draw(&level, skin, &left, true);
        hash[i] = motech_render_hash(g_frame, sizeof(g_frame));
        draw(&level, skin, &left, true);
        CHECK_EQ(hash[i], motech_render_hash(g_frame, sizeof(g_frame)));
        for (uint32_t k = 0; k < i; k++) {
            CHECK(hash[k] != hash[i]);
        }
    }
}

/* The light a pixel shows, linear, over all channels. */
static float linear_at(uint32_t x, uint32_t y) {
    float sum = 0.0f;
    for (size_t i = 0; i < 3; i++) {
        float v = (float)px(x, y)[i] / 255.0f;
        sum += v * v;
    }
    return sum;
}

/* The light side of a body is at least three times as bright as its shade side in every style. */
static void test_form(void) {
    g_mesh.count = 0;
    figure_ball(&g_mesh, (MoTechVec3){0, 0, 0}, (MoTechVec3){1, 1, 1}, 16);
    MoTechMaterial skin = motech_material_default();
    skin.base_color = (MoTechVec3){0.5f, 0.55f, 0.42f};
    skin.flags |= MOTECH_SURFACE_RIM;
    MoTechLight key = lamp((MoTechVec3){0, 0, 0}, 0.75f * PI, 0.0f);
    key.type = MOTECH_LIGHT_DIRECTIONAL;
    key.direction = (MoTechVec3){0.8f, -0.4f, -0.45f};
    key.color = (MoTechVec3){1.0f, 0.95f, 0.86f};
    for (uint32_t i = 0; i < MOTECH_LIGHT_STYLE_COUNT; i++) {
        const MoTechLevelLight level = figure_level((MoTechLightStyleId)i);
        CHECK(motech_level_light_valid(&level));
        draw(&level, skin, &key, true);
        CHECK(linear_at(10, 16) > 3.0f * linear_at(21, 16));
    }
}

/* A bolt one meter from a wall raises it by 30 percent and more in its own hue. On a body it
 * raises the near side only. */
static void test_bolt(void) {
    const MoTechLevelLight level = figure_level(MOTECH_LIGHT_STYLE_CLEAN_DIRECTIONAL);
    MoTechLight bolt = lamp((MoTechVec3){0, 1, 0}, 5.0f * PI, 0.12f);
    bolt.flags |= MOTECH_LIGHT_EFFECT;
    bolt.color = (MoTechVec3){0.2f, 1.0f, 0.3f};
    bolt.attenuation.range = 7.0f;
    MoTechMaterial wall = motech_material_default();
    wall.base_color = (MoTechVec3){0.3f, 0.3f, 0.3f};
    floor_mesh(); /* seen from above it is a wall one meter behind the bolt */
    draw(&level, wall, nullptr, false);
    const float dark = linear_at(16, 16);
    const int red = px(16, 16)[0];
    draw(&level, wall, &bolt, false);
    CHECK(linear_at(16, 16) > 1.3f * dark);
    CHECK(px(16, 16)[1] - px(16, 16)[0] > px(16, 16)[0] - red);
    CHECK(px(16, 16)[1] > px(16, 16)[2]);

    g_mesh.count = 0;
    figure_ball(&g_mesh, (MoTechVec3){0, 0, 0}, (MoTechVec3){1, 1, 1}, 16);
    bolt.position = (MoTechVec3){-2, 0, 0};
    draw(&level, wall, nullptr, true);
    const float left = linear_at(8, 16), right = linear_at(21, 16);
    draw(&level, wall, &bolt, true);
    CHECK(linear_at(8, 16) > 1.3f * left);
    CHECK_NEAR(linear_at(21, 16), right, 1e-6);
}

/* Light falls without bands: no step between two pixels is much larger than the one before. */
static void test_no_bands(void) {
    floor_mesh();
    const MoTechLevelLight level = figure_level(MOTECH_LIGHT_STYLE_CLEAN_DIRECTIONAL);
    const MoTechLight bright = lamp((MoTechVec3){0, 1.5f, 0}, 5.0f * PI, 0.15f);
    draw(&level, motech_material_default(), &bright, false);
    for (uint32_t x = SIZE / 2u; x + 2u < SIZE; x++) {
        int first = px(x, 16)[1] - px(x + 1u, 16)[1];
        int second = px(x + 1u, 16)[1] - px(x + 2u, 16)[1];
        CHECK(first >= 0 && second >= 0);
        CHECK(abs(second - first) <= 6);
    }
}

/* A shadowed sun leaves the tint, and only there. */
static void test_shadow_tint(void) {
    floor_mesh();
    figure_box(&g_mesh, (MoTechVec3){-1, 0.7f, 0}, (MoTechVec3){0.1f, 0.6f, 0.6f});
    MoTechLight sun = lamp((MoTechVec3){0, 0, 0}, PI, 0.0f);
    sun.type = MOTECH_LIGHT_DIRECTIONAL;
    sun.direction = (MoTechVec3){1, -1, 0};
    sun.color = (MoTechVec3){0.5f, 0.4f, 0.3f};
    MoTechLevelLight level = level_with(MOTECH_LIGHT_STYLE_CLEAN_DIRECTIONAL);
    level.sky = level.ground = (MoTechVec3){0, 0, 0};
    level.shadow_tint = (MoTechVec3){0, 0, 0.5f};
    draw(&level, motech_material_default(), &sun, false);
    const uint8_t *shaded = px(14, 16);
    const uint8_t *lit = px(24, 16);
    CHECK(shaded[2] > 40 && shaded[0] == 0);
    CHECK(lit[0] > lit[2]);
}

/* A bake holds the sky, so the sky of the level is not added to it. Without the bake it is. */
static void test_bake_replaces_sky(void) {
    floor_mesh();
    static MoTechVec3 light[FIGURE_VERTICES_MAX];
    const MoTechSceneMesh mesh = figure_mesh(&g_mesh, motech_material_default());
    const MoTechSceneGeometry geometry = {&mesh, 1};
    const MoTechVec3 *const table[1] = {light};
    const MoTechSceneBake bake = {table, 1};
    for (uint32_t i = 0; i < g_mesh.count; i++) {
        light[i] = (MoTechVec3){0.25f, 0, 0};
    }
    const MoTechLevelLight level = level_with(MOTECH_LIGHT_STYLE_CLEAN_DIRECTIONAL);
    const MoTechSceneCamera above = {{0, 4, 0}, {0, -1, 0}, {0, 0, -1}, 1.5707964f, 0.1f, 100.0f};
    const MoTechSceneEnvironment dark = {{0, 0, 0}, {0, 0, 0}};
    CHECK_EQ(g_api->set_geometry(g_api->self, &geometry), MOTECH_OK);
    CHECK_EQ(g_api->set_baked_light(g_api->self, &bake), MOTECH_OK);
    CHECK_EQ(g_api->set_level_light(g_api->self, &level), MOTECH_OK);
    for (uint32_t baked = 0; baked < 2; baked++) {
        uint32_t w = 0, h = 0;
        uint32_t toggles = motech_light_backend_toggles(baked != 0 ? MOTECH_LIGHT_BACKEND_BAKED
                                                                   : MOTECH_LIGHT_BACKEND_TRACED);
        CHECK_EQ(g_api->set_lighting(g_api->self, toggles), MOTECH_OK);
        CHECK_EQ(g_api->begin_scene(g_api->self, SIZE, SIZE), MOTECH_OK);
        CHECK_EQ(g_api->set_level_light(g_api->self, &level), MOTECH_ERR_INVALID);
        CHECK_EQ(g_api->set_camera(g_api->self, &above), MOTECH_OK);
        CHECK_EQ(g_api->set_environment(g_api->self, &dark), MOTECH_OK);
        CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_OK);
        CHECK_EQ(g_api->readback_rgba(g_api->self, g_frame, sizeof(g_frame), &w, &h), MOTECH_OK);
        CHECK(baked != 0 ? px(16, 16)[2] == 0 : px(16, 16)[2] > 100);
        CHECK(baked == 0 || px(16, 16)[0] > 100);
    }
    MoTechLevelLight bad = level;
    bad.exposure = NAN;
    CHECK_EQ(g_api->set_level_light(g_api->self, &bad), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_level_light(nullptr, &level), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_geometry(g_api->self, nullptr), MOTECH_OK);
}

static void test_rules(void) {
    test_styles();
    test_valid();
    test_weigh();
    test_ambient_and_rim();
    test_bend();
    test_backends();
}

static void test_bodies(void) {
    test_body();
    test_form();
    test_bolt();
}

static void test_lamps(void) {
    test_pool_is_no_disc();
    test_lamp_in_projectile();
}

static void test_edges(void) {
    test_soft_edge();
    test_no_bands();
    test_shadow_tint();
    test_bake_replaces_sky();
}

int main(int argc, char **argv) {
    static const TestPart parts[] = {{"rules", test_rules},
                                     {"bodies", test_bodies},
                                     {"lamps", test_lamps},
                                     {"edges", test_edges}};
    test_begin();
    MoTechSoftScene *scene = motech_soft_scene_create();
    CHECK(scene != nullptr);
    if (scene) {
        g_api = motech_soft_scene_api(scene);
        test_run_part(argc, argv, parts, sizeof parts / sizeof parts[0]);
        motech_soft_scene_destroy(scene);
    }
    return test_finish();
}

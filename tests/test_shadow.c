#include "check.h"
#include "light_figure.h"
#include "motech/shadow.h"

/*
 * The shadow planner. The tiles are filled by a small depth rasterizer, read the way the shader
 * reads them, and compared with the ray traced shadows of the software scene renderer.
 */

constexpr uint32_t SIZE = 128; /* of the reference picture */
constexpr uint32_t MAP_SIDE = 128;
constexpr uint32_t FINE_SIDE = 512;
constexpr float CAMERA_HEIGHT = 5.0f;
constexpr float PI = 3.14159265f;

static uint8_t g_frame[SIZE * SIZE * 4];
static float g_map[FINE_SIDE * FINE_SIDE];
static uint32_t g_side = MAP_SIDE; /* of the map in use */
static bool g_traced[SIZE * SIZE];
static bool g_mapped[SIZE * SIZE];
static FigureMesh g_body;
static MoTechShadowPlan g_plan;
static MoTechShadowPlan g_again;

static const MoTechVec3 EYE = {0, 2, 6};
static const MoTechShadowBudget BUDGET = {MAP_SIDE, MAP_SIDE, 32, 4, 4, 6.0f};

static MoTechLight sun(MoTechVec3 direction) {
    MoTechLight l = {0};
    l.type = MOTECH_LIGHT_DIRECTIONAL;
    l.direction = direction;
    l.color = (MoTechVec3){1, 0, 0};
    l.intensity = PI;
    return l;
}

static MoTechLight lamp(MoTechVec3 position, float range) {
    MoTechLight l = sun((MoTechVec3){0, -1, 0});
    l.type = MOTECH_LIGHT_POINT;
    l.position = position;
    l.intensity = 60.0f;
    l.attenuation = motech_attenuation_inverse_square(range);
    return l;
}

static MoTechShadowRequest request_of(const MoTechLight *light, const MoTechShadowCaster *caster) {
    return (MoTechShadowRequest){.lights = light,
                                 .light_count = 1,
                                 .casters = caster,
                                 .caster_count = 1,
                                 .eyes = &EYE,
                                 .eye_count = 1,
                                 .budget = BUDGET};
}

/* A post with one arm: no ball and no disc has this shadow. */
static const MoTechShadowCaster BODY = {{0.25f, 1.0f, 0.0f}, 1.25f, 7, {0, 0, 0}};

static void build_body(void) {
    g_body.count = 0;
    figure_box(&g_body, (MoTechVec3){0, 1.0f, 0}, (MoTechVec3){0.15f, 0.9f, 0.15f});
    figure_box(&g_body, (MoTechVec3){0.6f, 1.4f, 0}, (MoTechVec3){0.45f, 0.1f, 0.1f});
    CHECK(!g_body.full);
}

/* The floor point under the center of a pixel of the camera that looks straight down. */
static MoTechVec3 floor_at(uint32_t x, uint32_t y) {
    const float half = 0.5f * (float)SIZE;
    return (MoTechVec3){((float)x + 0.5f - half) / half * CAMERA_HEIGHT, 0.0f,
                        ((float)y + 0.5f - half) / half * CAMERA_HEIGHT};
}

/* Reads the shadow of the light of one color, 0 for red and 1 for green, from the reference. */
static void traced_from(size_t channel) {
    for (size_t i = 0; i < (size_t)SIZE * SIZE; i++) {
        g_traced[i] = g_frame[i * 4u + channel] == 0;
    }
}

/* The reference: lights of one color each on a white floor under a blue body. */
static void trace(const MoTechLight *lights, uint32_t count) {
    static MoTechSceneVertex floor[4] = {{{-6, 0, -6}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}},
                                         {{-6, 0, 6}, {0, 1, 0}, 0, 1, {1, 1, 1, 1}},
                                         {{6, 0, 6}, {0, 1, 0}, 1, 1, {1, 1, 1, 1}},
                                         {{6, 0, -6}, {0, 1, 0}, 1, 0, {1, 1, 1, 1}}};
    static const uint32_t quad[6] = {0, 1, 2, 0, 2, 3};
    MoTechMaterial blue = motech_material_default();
    blue.emissive = (MoTechVec3){0, 0, 1};
    const MoTechSceneMesh meshes[2] = {{floor, quad, 4, 6, motech_material_default()},
                                       figure_mesh(&g_body, blue)};
    const MoTechSceneGeometry geometry = {meshes, 2};
    const MoTechSceneCamera camera = {
        {0, CAMERA_HEIGHT, 0}, {0, -1, 0}, {0, 0, -1}, 1.5707964f, 0.1f, 100.0f};
    const MoTechSceneEnvironment dark = {{0, 0, 0}, {0, 0, 0}};
    MoTechSoftScene *scene = motech_soft_scene_create();
    CHECK(scene != nullptr);
    if (!scene) {
        return;
    }
    const MoTechSceneApi *api = motech_soft_scene_api(scene);
    uint32_t w = 0, h = 0;
    CHECK_EQ(api->set_geometry(api->self, &geometry), MOTECH_OK);
    CHECK_EQ(api->begin_scene(api->self, SIZE, SIZE), MOTECH_OK);
    CHECK_EQ(api->set_camera(api->self, &camera), MOTECH_OK);
    CHECK_EQ(api->set_environment(api->self, &dark), MOTECH_OK);
    for (uint32_t i = 0; i < count; i++) {
        CHECK_EQ(api->submit_light(api->self, &lights[i]), MOTECH_OK);
    }
    CHECK_EQ(api->end_scene(api->self), MOTECH_OK);
    CHECK_EQ(api->readback_rgba(api->self, g_frame, sizeof(g_frame), &w, &h), MOTECH_OK);
    motech_soft_scene_destroy(scene);
    traced_from(0);
}

/* One corner in the pixels of the tile, with its depth. */
static MoTechVec3 to_map(const MoTechShadowTile *tile, MoTechVec3 p) {
    const float *m = tile->world_to_clip;
    float c[4];
    for (size_t row = 0; row < 4; row++) {
        c[row] = m[row] * p.x + m[4u + row] * p.y + m[8u + row] * p.z + m[12u + row];
    }
    float half = 0.5f * tile->scale * (float)g_side;
    return (MoTechVec3){(c[0] / c[3] + 1.0f) * half + tile->offset[0] * (float)g_side,
                        (1.0f - c[1] / c[3]) * half + tile->offset[1] * (float)g_side, c[2] / c[3]};
}

/* The depth pass of a device: the triangles of the body, the nearest depth kept. */
static void draw_depth(const MoTechShadowTile *tile) {
    for (size_t i = 0; i < (size_t)g_side * g_side; i++) {
        g_map[i] = 1.0f;
    }
    for (uint32_t t = 0; t + 2u < g_body.count; t += 3u) {
        const MoTechVec3 a = to_map(tile, g_body.vertex[t].position);
        const MoTechVec3 b = to_map(tile, g_body.vertex[t + 1u].position);
        const MoTechVec3 c = to_map(tile, g_body.vertex[t + 2u].position);
        float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (!(fabsf(area) > 1.0e-6f)) {
            continue;
        }
        float left = fmaxf(fminf(a.x, fminf(b.x, c.x)), 0.0f);
        float top = fmaxf(fminf(a.y, fminf(b.y, c.y)), 0.0f);
        float x1 = fminf(fmaxf(a.x, fmaxf(b.x, c.x)), (float)g_side);
        float y1 = fminf(fmaxf(a.y, fmaxf(b.y, c.y)), (float)g_side);
        for (uint32_t y = (uint32_t)top; (float)y < y1; y++) {
            for (uint32_t x = (uint32_t)left; (float)x < x1; x++) {
                float px = (float)x + 0.5f, py = (float)y + 0.5f;
                float v = ((px - a.x) * (c.y - a.y) - (py - a.y) * (c.x - a.x)) / area;
                float w = ((b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x)) / area;
                float depth = a.z + (b.z - a.z) * v + (c.z - a.z) * w;
                float *kept = &g_map[(size_t)y * g_side + x];
                if (v >= 0.0f && w >= 0.0f && v + w <= 1.0f && depth < *kept && depth >= 0.0f) {
                    *kept = depth;
                }
            }
        }
    }
}

/* Reads the map at every floor point, one tap. */
static void read_map(const MoTechShadowTile *tile) {
    const MoTechVec3 up = {0, 1, 0};
    for (uint32_t y = 0; y < SIZE; y++) {
        for (uint32_t x = 0; x < SIZE; x++) {
            MoTechVec3 at = {0};
            bool shaded = motech_shadow_project(tile, floor_at(x, y), up, &at);
            if (shaded) {
                uint32_t mx = (uint32_t)(at.x * (float)g_side);
                uint32_t my = (uint32_t)(at.y * (float)g_side);
                shaded = g_map[(size_t)my * g_side + mx] < at.z;
            }
            g_mapped[(size_t)y * SIZE + x] = shaded;
        }
    }
}

/* True when a pixel has a neighbor within `reach` with the other value in the traced picture. */
static bool on_outline(uint32_t x, uint32_t y, uint32_t reach) {
    bool here = g_traced[(size_t)y * SIZE + x];
    uint32_t x0 = x > reach ? x - reach : 0, x1 = x + reach < SIZE ? x + reach : SIZE - 1u;
    uint32_t y0 = y > reach ? y - reach : 0, y1 = y + reach < SIZE ? y + reach : SIZE - 1u;
    for (uint32_t ny = y0; ny <= y1; ny++) {
        for (uint32_t nx = x0; nx <= x1; nx++) {
            if (g_traced[(size_t)ny * SIZE + nx] != here) {
                return true;
            }
        }
    }
    return false;
}

/* Fills a tile, reads it and counts the floor pixels that differ from the traced ones. The blue
 * body itself is left out. */
static void compare_tile(const MoTechShadowTile *tile, uint32_t reach) {
    draw_depth(tile);
    read_map(tile);
    uint32_t dark = 0, wrong = 0;
    for (uint32_t y = 0; y < SIZE; y++) {
        for (uint32_t x = 0; x < SIZE; x++) {
            size_t i = (size_t)y * SIZE + x;
            if (g_frame[i * 4u + 2u] == 0) {
                dark += g_traced[i] ? 1u : 0u;
                wrong += g_traced[i] != g_mapped[i] && !on_outline(x, y, reach) ? 1u : 0u;
            }
        }
    }
    CHECK(dark > 60);
    CHECK_EQ(wrong, 0u);
}

/* Plans the tile of one light and compares it with the traced picture. */
static void compare_at(const MoTechLight *light, uint32_t side, uint32_t reach) {
    MoTechShadowRequest request = request_of(light, &BODY);
    request.budget.atlas_side = request.budget.tile_side_max = g_side = side;
    CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
    CHECK_EQ(g_plan.tile_count, 1u);
    CHECK_EQ(g_plan.left_out, 0u);
    CHECK_NEAR(g_plan.tiles[0].caster, 7.0, 0.0);
    CHECK_NEAR(g_plan.tiles[0].strength, 1.0, 0.0);
    compare_tile(&g_plan.tiles[0], reach);
}

/* The outline is off by at most one pixel in a fine tile. A coarse tile has texels four times as
 * large and may be off by four. So the error is the size of a texel and nothing else. */
static void compare(const MoTechLight *light) {
    trace(light, 1);
    compare_at(light, FINE_SIDE, 1);
    compare_at(light, MAP_SIDE, FINE_SIDE / MAP_SIDE);
}

/* The widest spread of the mapped shadow over its narrowest: 1 for any disc. */
static float stretch(void) {
    float n = 0, sx = 0, sy = 0, xx = 0, yy = 0, xy = 0;
    for (uint32_t y = 0; y < SIZE; y++) {
        for (uint32_t x = 0; x < SIZE; x++) {
            if (g_mapped[(size_t)y * SIZE + x]) {
                float fx = (float)x, fy = (float)y;
                n += 1.0f;
                sx += fx;
                sy += fy;
                xx += fx * fx;
                yy += fy * fy;
                xy += fx * fy;
            }
        }
    }
    CHECK(n > 0.0f);
    n = fmaxf(n, 1.0f);
    float a = xx / n - sx / n * (sx / n);
    float b = yy / n - sy / n * (sy / n);
    float c = xy / n - sx / n * (sy / n);
    float root = sqrtf((a - b) * (a - b) * 0.25f + c * c);
    float middle = (a + b) * 0.5f;
    return sqrtf((middle + root) / fmaxf(middle - root, 1.0e-3f));
}

/* The map against ray tracing, for each kind of light. Each is a part of its own. */
static void test_low_sun(void) {
    build_body();
    const MoTechLight low = sun((MoTechVec3){0.3f, -0.8f, 1.0f});
    compare(&low);
    CHECK(stretch() > 1.5f);
}

static void test_high_sun(void) {
    build_body();
    const MoTechLight high = sun((MoTechVec3){-0.5f, -1.0f, 0.2f});
    compare(&high);
}

static void test_bulb(void) {
    build_body();
    const MoTechLight bulb = lamp((MoTechVec3){-1.5f, 3.2f, -1.5f}, 20.0f);
    compare(&bulb);
}

static void test_spot(void) {
    build_body();
    MoTechLight spot = lamp((MoTechVec3){-1.0f, 4.0f, -2.0f}, 20.0f);
    spot.type = MOTECH_LIGHT_SPOT;
    spot.direction = (MoTechVec3){1.0f, -4.0f, 2.0f};
    spot.inner_cone = 1.2f;
    spot.outer_cone = 1.5f;
    compare(&spot);
}

/* A red and a green lamp stand on two sides of one body. Each throws a shadow of its own, which
 * takes its light alone: the red one leaves the green light on the floor and the other way round.
 */
static void test_two_lamps(void) {
    build_body();
    MoTechLight lamps[2] = {lamp((MoTechVec3){-1.5f, 3.2f, -1.5f}, 20.0f),
                            lamp((MoTechVec3){2.0f, 3.6f, 1.5f}, 20.0f)};
    lamps[1].color = (MoTechVec3){0, 1, 0};
    trace(lamps, 2);
    MoTechShadowRequest request = request_of(lamps, &BODY);
    request.light_count = 2;
    request.budget.atlas_side = 2u * FINE_SIDE;
    request.budget.tile_side_max = request.budget.tile_side_min = FINE_SIDE;
    CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
    CHECK_EQ(g_plan.tile_count, 2u);
    g_side = FINE_SIDE;
    for (uint32_t i = 0; i < g_plan.tile_count; i++) {
        CHECK_NEAR(g_plan.tiles[i].light, (double)i, 0.0);
        CHECK_NEAR(g_plan.tiles[i].strength, 1.0, 0.0);
        MoTechShadowTile tile = g_plan.tiles[i];
        tile.offset[0] = tile.offset[1] = 0.0f; /* each fills a map of its own here */
        tile.scale = 1.0f;
        traced_from(i);
        compare_tile(&tile, 1);
    }
    uint32_t red_alone = 0, green_alone = 0;
    for (size_t i = 0; i < (size_t)SIZE * SIZE; i++) {
        const uint8_t *pixel = &g_frame[i * 4u];
        red_alone += pixel[2] == 0 && pixel[0] != 0 && pixel[1] == 0 ? 1u : 0u;
        green_alone += pixel[2] == 0 && pixel[0] == 0 && pixel[1] != 0 ? 1u : 0u;
    }
    CHECK(red_alone > 60 && green_alone > 60);
}

/* A shadow ends behind its caster, so it does not show on a floor far below a ledge. */
static void test_throw(void) {
    const MoTechVec3 up = {0, 1, 0};
    const MoTechLight down = sun((MoTechVec3){0, -1, 0});
    const MoTechShadowCaster ball = {{0, 20, 0}, 1.0f, 1, {0, 0, 0}};
    MoTechShadowRequest request = request_of(&down, &ball);
    request.budget.throw_length = 2.0f;
    CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
    MoTechVec3 at = {0};
    CHECK(motech_shadow_project(&g_plan.tiles[0], (MoTechVec3){0, 18, 0}, up, &at));
    CHECK(at.z > 0.0f && at.z < 1.0f);
    CHECK(!motech_shadow_project(&g_plan.tiles[0], (MoTechVec3){0, 10, 0}, up, &at));
    CHECK(!motech_shadow_project(&g_plan.tiles[0], (MoTechVec3){5, 18, 0}, up, &at));
    CHECK(!motech_shadow_project(nullptr, up, up, &at));
}

/* Looks a tile up at the points of a grid around a place. Each point inside the tile lies in its
 * ball, and the ball is no wider than it has to be: points outside the tile lie outside of it too.
 */
static void check_ball(const MoTechShadowTile *tile, MoTechVec3 around) {
    constexpr int STEPS = 24;
    constexpr float REACH = 9.0f;
    const MoTechVec3 middle = {tile->ball[0], tile->ball[1], tile->ball[2]};
    const MoTechVec3 normals[3] = {{0, 1, 0}, {0, -1, 0}, {0.6f, 0, -0.8f}};
    uint32_t inside = 0, lost = 0, outside = 0;
    for (int i = 0; i < STEPS * STEPS * STEPS; i++) {
        const MoTechVec3 share = {(float)(i % STEPS), (float)(i / STEPS % STEPS),
                                  (float)(i / STEPS / STEPS)};
        const MoTechVec3 off =
            motech_vec3_sub(motech_vec3_scale(share, 2.0f * REACH / (float)(STEPS - 1)),
                            (MoTechVec3){REACH, REACH, REACH});
        const MoTechVec3 at = motech_vec3_add(around, off);
        const MoTechVec3 away = motech_vec3_sub(at, middle);
        const bool held = motech_vec3_dot(away, away) < tile->ball_square;
        outside += held ? 0u : 1u;
        for (size_t n = 0; n < 3; n++) {
            MoTechVec3 read = {0};
            const bool shaded = motech_shadow_project(tile, at, normals[n], &read);
            inside += shaded ? 1u : 0u;
            lost += shaded && !held ? 1u : 0u;
        }
    }
    CHECK(inside > 20);
    CHECK(outside > inside);
    CHECK_EQ(lost, 0u);
}

/* The ball of a tile holds all that the tile shades, for a sun, a lamp close by, a far one and a
 * box. */
static void test_ball(void) {
    const MoTechLight lights[4] = {
        sun((MoTechVec3){0.4f, -1.0f, 0.3f}), lamp((MoTechVec3){-1.5f, 3.2f, -1.5f}, 20.0f),
        lamp((MoTechVec3){5.0f, 7.0f, 1.0f}, 30.0f), lamp((MoTechVec3){0.5f, 2.9f, 0.2f}, 5.0f)};
    const MoTechShadowCaster bodies[2] = {{{0, 1, 0}, 1.1f, 1, {0, 0, 0}},
                                          {{0, 1, 0}, 1.3f, 2, {0.9f, 0.2f, 0.9f}}};
    for (size_t i = 0; i < 8; i++) {
        MoTechShadowRequest request = request_of(&lights[i % 4u], &bodies[i / 4u]);
        request.budget.throw_length = 3.0f;
        CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
        CHECK_EQ(g_plan.tile_count, 1u);
        check_ball(&g_plan.tiles[0], bodies[i / 4u].center);
    }
}

/* The tile of a sun ends where a game says, its shadow fades out there and its ball follows. */
static void test_tile_end(void) {
    const MoTechVec3 up = {0, 1, 0};
    const MoTechLight down = sun((MoTechVec3){0, -1, 0});
    const MoTechLight bulb = lamp((MoTechVec3){0, 9, 0}, 20.0f);
    const MoTechShadowCaster ball = {{0, 4, 0}, 1.0f, 1, {0, 0, 0}};
    MoTechShadowRequest request = request_of(&down, &ball);
    request.budget.throw_length = 1.0f;
    CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
    MoTechShadowTile tile = g_plan.tiles[0];
    MoTechVec3 near = {0}, far = {0};
    CHECK(motech_shadow_project(&tile, (MoTechVec3){0, 3, 0}, up, &near));
    CHECK(!motech_shadow_project(&tile, (MoTechVec3){0, 0, 0}, up, &far));
    CHECK_EQ(motech_shadow_tile_end(&tile, 6.0f, 0.5f), MOTECH_OK);
    CHECK_NEAR(tile.far_plane, 6.0, 0.0);
    CHECK_NEAR(tile.throw_length, 2.0, 1e-6);
    CHECK(motech_shadow_project(&tile, (MoTechVec3){0, 0, 0}, up, &far));
    CHECK_NEAR(far.z, 5.0 / 6.0, 0.02);
    CHECK(!motech_shadow_project(&tile, (MoTechVec3){0, -1.5f, 0}, up, &far));
    check_ball(&tile, (MoTechVec3){0, 2, 0});
    const MoTechShadowTile kept = tile;
    CHECK_EQ(motech_shadow_tile_end(nullptr, 6.0f, 0.5f), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_shadow_tile_end(&tile, 0.0f, 0.5f), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_shadow_tile_end(&tile, INFINITY, 0.5f), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_shadow_tile_end(&tile, 6.0f, NAN), MOTECH_ERR_INVALID);
    CHECK(figure_same_bits(&tile, &kept, sizeof tile));
    request.lights = &bulb;
    CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
    CHECK_EQ(motech_shadow_tile_end(&g_plan.tiles[0], 6.0f, 0.5f), MOTECH_ERR_INVALID);
}

/* A caster that moves by less than a texel leaves the grid of its tile where it was. */
static void test_snap(void) {
    const MoTechLight slanted = sun((MoTechVec3){0.4f, -1.0f, 0.3f});
    for (uint32_t i = 0; i < 16; i++) {
        MoTechShadowCaster ball = {{0, 1, 0}, 1.0f, 1, {0, 0, 0}};
        ball.center.x = (float)i * 0.013f;
        ball.center.z = (float)i * -0.007f;
        const MoTechShadowRequest request = request_of(&slanted, &ball);
        CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
        const float half = 0.5f * g_plan.tiles[0].scale * (float)MAP_SIDE;
        float x = g_plan.tiles[0].world_to_clip[12] * half;
        float y = g_plan.tiles[0].world_to_clip[13] * half;
        CHECK_NEAR(x, roundf(x), 2.0e-3);
        CHECK_NEAR(y, roundf(y), 2.0e-3);
    }
}

/* A flash in the hand of a body gets no tile on that body and one on its neighbor. */
static void test_lamp_inside(void) {
    const MoTechLight flash = lamp((MoTechVec3){0.5f, 1, 0}, 10.0f);
    const MoTechShadowCaster both[2] = {{{0, 1, 0}, 1.0f, 1, {0, 0, 0}},
                                        {{4, 1, 0}, 1.0f, 2, {0, 0, 0}}};
    MoTechShadowRequest request = request_of(&flash, both);
    request.caster_count = 2;
    CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
    CHECK_EQ(g_plan.tile_count, 1u);
    CHECK_EQ(g_plan.left_out, 0u);
    CHECK_NEAR(g_plan.tiles[0].caster, 2.0, 0.0);
    CHECK_NEAR(g_plan.tiles[0].far_plane, 10.0, 0.0); /* the range ends before the throw */
}

/* No light with the no shadow flag, out of range, off, outside its cone or of the area type. */
static void test_no_tile(void) {
    const MoTechShadowCaster ball = {{0, 1, 0}, 0.5f, 1, {0, 0, 0}};
    MoTechLight none[5];
    none[0] = sun((MoTechVec3){0, -1, 0});
    none[0].flags = MOTECH_LIGHT_NO_SHADOW;
    none[1] = lamp((MoTechVec3){0, 1, 9}, 4.0f);
    none[2] = none[0];
    none[2].flags = MOTECH_LIGHT_DISABLED;
    none[3] = lamp((MoTechVec3){0, 5, 0}, 20.0f);
    none[3].type = MOTECH_LIGHT_SPOT;
    none[3].direction = (MoTechVec3){0, 1, 0};
    none[3].outer_cone = 0.5f;
    none[4] = lamp((MoTechVec3){0, 5, 0}, 20.0f);
    none[4].type = MOTECH_LIGHT_AREA;
    none[4].right = (MoTechVec3){1, 0, 0};
    MoTechShadowRequest request = request_of(none, &ball);
    request.light_count = 5;
    CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
    CHECK_EQ(g_plan.tile_count, 0u);
    CHECK_EQ(g_plan.left_out, 0u);
}

/* The range of a lamp counts to the near side of a box, not to its center. */
static void test_box_at_range(void) {
    const MoTechShadowCaster box = {{0, 1, 0}, 0.9f, 1, {0.5f, 0.5f, 0.5f}};
    static const struct {
        float range;
        uint32_t tiles;
    } rows[] = {{8.0f, 0}, {8.5f, 0}, {8.625f, 1}, {9.0f, 1}, {20.0f, 1}};
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        const MoTechLight light = lamp((MoTechVec3){0, 1, 9}, rows[i].range);
        const MoTechShadowRequest request = request_of(&light, &box);
        CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
        CHECK_EQ(g_plan.tile_count, rows[i].tiles);
        CHECK_EQ(g_plan.left_out, 0u);
    }
}

static bool overlap(const MoTechShadowTile *a, const MoTechShadowTile *b) {
    return a->offset[0] < b->offset[0] + b->scale && b->offset[0] < a->offset[0] + a->scale &&
           a->offset[1] < b->offset[1] + b->scale && b->offset[1] < a->offset[1] + a->scale;
}

static void check_layout(uint32_t atlas_side) {
    for (uint32_t i = 0; i < g_plan.tile_count; i++) {
        const MoTechShadowTile *t = &g_plan.tiles[i];
        float side = t->scale * (float)atlas_side;
        float x = t->offset[0] * (float)atlas_side;
        float y = t->offset[1] * (float)atlas_side;
        CHECK_NEAR(fmodf(x, side) + fmodf(y, side), 0.0, 0.0);
        CHECK(t->offset[0] + t->scale <= 1.0f && t->offset[1] + t->scale <= 1.0f);
        CHECK(i == 0 || g_plan.tiles[i - 1u].light <= t->light);
        CHECK(t->strength >= 0.0f && t->strength <= 1.0f);
        for (uint32_t k = 0; k < i; k++) {
            CHECK(!overlap(t, &g_plan.tiles[k]));
        }
    }
}

static void test_budget(void) {
    MoTechShadowCaster crowd[20];
    for (uint32_t i = 0; i < 20; i++) {
        crowd[i] =
            (MoTechShadowCaster){{(float)i * 3.0f, 1, (float)(i % 3u) * -8.0f}, 1.0f, i, {0, 0, 0}};
    }
    const MoTechLight lights[3] = {sun((MoTechVec3){0.2f, -1, 0}), sun((MoTechVec3){-0.4f, -1, 0}),
                                   lamp((MoTechVec3){5, 6, 3}, 100.0f)};
    /* The three tiers of a game: atlas, largest tile, smallest tile, tiles. */
    static const MoTechShadowBudget tiers[3] = {
        {512, 128, 128, 4, 1, 5.0f}, {1024, 256, 256, 12, 2, 5.0f}, {2048, 512, 256, 24, 3, 5.0f}};
    MoTechShadowRequest request = {.lights = lights,
                                   .light_count = 3,
                                   .casters = crowd,
                                   .caster_count = 20,
                                   .eyes = &EYE,
                                   .eye_count = 1};
    for (size_t t = 0; t < 3; t++) {
        request.budget = tiers[t];
        CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
        CHECK_EQ(g_plan.tile_count, tiers[t].tile_count);
        CHECK_EQ(g_plan.left_out, 60u - tiers[t].tile_count);
        check_layout(tiers[t].atlas_side);
        CHECK_EQ(motech_shadow_plan(&request, &g_again), MOTECH_OK);
        CHECK(figure_same_bits(&g_plan, &g_again, sizeof(g_plan)));
    }
    /* Tiles shrink before any is left out, and what still does not fit is counted. */
    request.budget = (MoTechShadowBudget){256, 256, 64, 20, 3, 5.0f};
    CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
    CHECK_EQ(g_plan.tile_count, 16u);
    CHECK_EQ(g_plan.left_out, 44u);
    check_layout(256);
}

/* Four bodies and three lights with four tiles: each body gets the one light that is strongest. */
static void test_each_body_has_one(void) {
    MoTechShadowCaster team[4];
    for (uint32_t i = 0; i < 4; i++) {
        team[i] = (MoTechShadowCaster){{(float)i * 4.0f, 1, 0}, 1.0f, i, {0, 0, 0}};
    }
    const MoTechLight lights[3] = {sun((MoTechVec3){0.2f, -1, 0}), sun((MoTechVec3){-0.4f, -1, 0}),
                                   lamp((MoTechVec3){12, 4, 0}, 100.0f)};
    MoTechShadowRequest request = request_of(lights, team);
    request.light_count = 3;
    request.caster_count = 4;
    request.budget = (MoTechShadowBudget){512, 128, 128, 4, 1, 5.0f};
    CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
    CHECK_EQ(g_plan.tile_count, 4u);
    CHECK_EQ(g_plan.left_out, 8u);
    uint32_t seen = 0;
    for (uint32_t i = 0; i < g_plan.tile_count; i++) {
        uint32_t id = (uint32_t)g_plan.tiles[i].caster;
        seen |= 1u << id;
        CHECK_NEAR(g_plan.tiles[i].light, id == 3 ? 2.0 : 0.0, 0.0); /* the lamp hangs over id 3 */
    }
    CHECK_EQ(seen, 15u);
}

/* The strength of the tile of a light, 0 for one without a tile. */
static float strength_for(uint32_t light) {
    for (uint32_t i = 0; i < g_plan.tile_count; i++) {
        if ((uint32_t)g_plan.tiles[i].light == light) {
            return g_plan.tiles[i].strength;
        }
    }
    return 0.0f;
}

/* A shadow is whole while its light gives a quarter more than the best one left out, and gone where
 * both give the same. With a tile for each light all are whole, however little one gives. */
static void test_strength(void) {
    static const struct {
        float second;
        uint32_t tiles;
        double strength[2];
    } rows[] = {{0.0f, 1, {1.0, 0.0}},   {0.8f, 1, {1.0, 0.0}},   {1.0f / 1.125f, 1, {0.5, 0.0}},
                {1.0f, 1, {0.0, 0.0}},   {1.125f, 1, {0.0, 0.5}}, {2.0f, 1, {0.0, 1.0}},
                {0.001f, 2, {1.0, 1.0}}, {1.0f, 2, {1.0, 1.0}}};
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        MoTechLight lights[2] = {sun((MoTechVec3){0.2f, -1, 0}), sun((MoTechVec3){-0.4f, -1, 0})};
        lights[1].intensity *= rows[i].second;
        MoTechShadowRequest request = request_of(lights, &BODY);
        request.light_count = 2;
        request.budget.tiles_per_caster = rows[i].tiles;
        CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
        CHECK_NEAR(strength_for(0), rows[i].strength[0], 1e-5);
        CHECK_NEAR(strength_for(1), rows[i].strength[1], 1e-5);
    }
}

/* A body walks past four lamps with tiles for two. No strength jumps between two steps, though the
 * lamps that have a tile change on the way. */
static void test_walk(void) {
    MoTechLight row[4];
    for (uint32_t i = 0; i < 4; i++) {
        row[i] = lamp((MoTechVec3){(float)i * 6.0f, 4.0f, 2.0f}, 20.0f);
    }
    float before[4] = {0};
    float most[4] = {0};
    for (uint32_t step = 0; step <= 1800; step++) {
        const MoTechShadowCaster ball = {{(float)step * 0.01f, 1, 0}, 0.5f, 1, {0, 0, 0}};
        MoTechShadowRequest request = request_of(row, &ball);
        request.light_count = 4;
        request.budget.tiles_per_caster = 2;
        CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
        for (uint32_t i = 0; i < 4; i++) {
            float now = strength_for(i);
            CHECK(step == 0 || fabsf(now - before[i]) < 0.05f);
            before[i] = now;
            most[i] = fmaxf(most[i], now);
        }
    }
    for (uint32_t i = 0; i < 4; i++) {
        CHECK_NEAR(most[i], 1.0, 0.0);
    }
}

/* A pair counts by the light that arrives: a lamp whose range ends at the body or whose cone just
 * reaches it gives less than a plain lamp of the same strength, and a constant one keeps its light.
 */
static void test_arrival(void) {
    const MoTechShadowCaster ball = {{0, 1, 0}, 0.5f, 1, {0, 0, 0}};
    const MoTechLight plain = lamp((MoTechVec3){0, 1, 9}, 100.0f);
    MoTechLight other[3] = {plain, plain, plain};
    other[0].attenuation.range = 9.0f;
    other[1].type = MOTECH_LIGHT_SPOT;
    other[1].direction = (MoTechVec3){1, 0, -1};
    other[1].inner_cone = 0.1f;
    other[1].outer_cone = 0.8f;
    other[2].attenuation = (MoTechAttenuation){1.0f, 0.0f, 0.0f, 100.0f};
    for (size_t i = 0; i < 3; i++) {
        const MoTechLight pair[2] = {plain, other[i]};
        MoTechShadowRequest request = request_of(pair, &ball);
        request.light_count = 2;
        request.budget.tiles_per_caster = 1;
        CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
        CHECK_EQ(g_plan.tile_count, 1u);
        CHECK_EQ(g_plan.left_out, 1u);
        CHECK_NEAR(g_plan.tiles[0].light, i == 2 ? 1.0 : 0.0, 0.0);
        CHECK_NEAR(g_plan.tiles[0].strength, 1.0, 0.0);
    }
}

/* The request of the steady parts: a slanted sun and tiles of one size. */
static MoTechShadowRequest steady_request(const MoTechLight *slanted) {
    MoTechShadowRequest request = request_of(slanted, &BODY);
    request.budget.tile_side_min = request.budget.tile_side_max;
    return request;
}

/* A shadow is steady. With tiles of one size a camera that moves changes no bit of them. */
static void check_steady_camera(void) {
    const MoTechLight slanted = sun((MoTechVec3){0.4f, -1.0f, 0.3f});
    MoTechShadowRequest request = steady_request(&slanted);
    CHECK_EQ(motech_shadow_plan(&request, &g_again), MOTECH_OK);
    for (uint32_t i = 0; i < 60; i++) {
        const MoTechVec3 eye = {sinf((float)i * 0.1f) * 3.0f, 2, cosf((float)i * 0.1f) * 3.0f};
        request.eyes = &eye;
        CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
        CHECK(figure_same_bits(&g_plan, &g_again, sizeof(g_plan)));
    }
}

/* A body that moves by small steps moves its shadow with it: the shaded floor never jumps in size
 * and never vanishes. Checks the steps from `first` to before `end`, and each change between two.
 */
static void check_steady_steps(uint32_t first, uint32_t end) {
    const MoTechLight slanted = sun((MoTechVec3){0.4f, -1.0f, 0.3f});
    MoTechShadowRequest request = steady_request(&slanted);
    g_side = MAP_SIDE;
    uint32_t before = 0;
    for (uint32_t step = first; step < end; step++) {
        MoTechShadowCaster caster = BODY;
        caster.center.x += (float)step * 0.011f;
        g_body.count = 0;
        figure_box(&g_body, (MoTechVec3){(float)step * 0.011f, 1.0f, 0},
                   (MoTechVec3){0.15f, 0.9f, 0.15f});
        request.casters = &caster;
        CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
        draw_depth(&g_plan.tiles[0]);
        read_map(&g_plan.tiles[0]);
        uint32_t dark = 0;
        for (size_t i = 0; i < (size_t)SIZE * SIZE; i++) {
            dark += g_mapped[i] ? 1u : 0u;
        }
        uint32_t change = dark > before ? dark - before : before - dark;
        CHECK(dark > 40);
        CHECK(step == first || change * 6u < dark);
        before = dark;
    }
}

/* The 24 steps are too long for one budget. The two halves share step 12, so no change between two
 * steps is left out. */
static void test_steady_early(void) {
    check_steady_camera();
    check_steady_steps(0, 13);
}

static void test_steady_late(void) {
    check_steady_steps(12, 24);
}

static void test_refusals(void) {
    const MoTechLight light = sun((MoTechVec3){0, -1, 0});
    const MoTechShadowRequest good = request_of(&light, &BODY);
    CHECK_EQ(motech_shadow_plan(&good, &g_plan), MOTECH_OK);
    memset(&g_again, 0x5a, sizeof(g_again));
    g_plan = g_again;
    MoTechShadowRequest bad[14];
    for (size_t i = 0; i < 14; i++) {
        bad[i] = good;
    }
    MoTechLight broken = light;
    broken.intensity = -1.0f;
    MoTechShadowCaster flat = BODY;
    flat.radius = 0.0f;
    MoTechShadowCaster huge = BODY;
    huge.id = MOTECH_SHADOW_MAX_ID + 1u;
    const MoTechVec3 nowhere = {NAN, 0, 0};
    bad[0].budget.atlas_side = 100;
    bad[1].budget.tile_side_min = 16;
    bad[2].budget.tile_side_max = 256; /* larger than the atlas */
    bad[3].budget.tile_count = 0;
    bad[4].budget.tile_count = MOTECH_SHADOW_MAX_TILES + 1u;
    bad[5].budget.throw_length = 0.0f;
    bad[6].eye_count = 0;
    bad[7].lights = &broken;
    bad[8].casters = &flat;
    bad[9].casters = &huge;
    bad[10].eyes = &nowhere;
    bad[11].budget.throw_length = INFINITY;
    bad[12].budget.tiles_per_caster = 0;
    bad[13].budget.tiles_per_caster = 5;
    for (size_t i = 0; i < 14; i++) {
        CHECK_EQ(motech_shadow_plan(&bad[i], &g_plan), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_shadow_plan(nullptr, &g_plan), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_shadow_plan(&good, nullptr), MOTECH_ERR_INVALID);
    CHECK(figure_same_bits(&g_plan, &g_again, sizeof(g_plan)));
}

static MoTechLevelLight warm_level(void) {
    MoTechLevelLight level = {.exposure = 1.0f, .ceiling = 1.0f};
    CHECK(motech_light_style_get(MOTECH_LIGHT_STYLE_WARM_TORCHLIGHT, &level.style));
    return level;
}

static void test_pack(void) {
    const MoTechShadowCaster pair[2] = {{{0, 1, 0}, 0.5f, 1, {0, 0, 0}},
                                        {{3, 1, 0}, 0.5f, 2, {0, 0, 0}}};
    MoTechLight lights[3] = {sun((MoTechVec3){0, -2, 0}), sun((MoTechVec3){0, -1, 0}),
                             lamp((MoTechVec3){0, 4, 0}, 8.0f)};
    lights[1].flags = MOTECH_LIGHT_NO_SHADOW;
    lights[2].type = MOTECH_LIGHT_SPOT;
    lights[2].inner_cone = 0.5f;
    lights[2].outer_cone = 1.0f;
    lights[2].source_radius = 0.25f;
    lights[2].color = (MoTechVec3){1, 1, 1};
    lights[2].intensity = 2.0f;
    MoTechShadowRequest request = request_of(lights, pair);
    request.light_count = 3;
    request.caster_count = 2;
    CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
    CHECK_EQ(g_plan.tile_count, 4u);

    const MoTechLevelLight level = warm_level();
    MoTechLightRow row[3];
    for (uint32_t i = 0; i < 3; i++) {
        CHECK_EQ(motech_light_pack(&lights[i], i, &level, &g_plan, &row[i]), MOTECH_OK);
    }
    CHECK_NEAR(row[0].inverse_range, 0.0, 0.0);
    CHECK_NEAR(row[0].direction[1], -1.0, 1e-6);
    CHECK_NEAR(row[0].outer_cosine, -2.0, 0.0);
    CHECK_NEAR(row[0].first_tile, 0.0, 0.0);
    CHECK_NEAR(row[0].tile_count, 2.0, 0.0);
    CHECK_NEAR(row[1].tile_count, 0.0, 0.0);
    CHECK_NEAR(row[2].first_tile, 2.0, 0.0);
    CHECK_NEAR(row[2].tile_count, 2.0, 0.0);
    CHECK_NEAR(row[2].inverse_range, 0.125, 0.0);
    CHECK_NEAR(row[2].source_radius, 0.25, 0.0);
    CHECK_NEAR(row[2].inner_cosine, cos(0.5), 1e-6);
    CHECK_NEAR(row[2].outer_cosine, cos(1.0), 1e-6);
    CHECK(row[2].radiance[0] > row[2].radiance[1] && row[2].radiance[1] > row[2].radiance[2]);

    /* An effect light keeps its own color in every style. */
    lights[2].flags = MOTECH_LIGHT_EFFECT;
    CHECK_EQ(motech_light_pack(&lights[2], 2, &level, &g_plan, &row[2]), MOTECH_OK);
    CHECK_NEAR(row[2].radiance[0], 2.0, 0.0);
    CHECK_NEAR(row[2].radiance[2], 2.0, 0.0);
    CHECK_NEAR(row[2].flags, 8.0, 0.0);

    MoTechLightRow kept = row[2];
    MoTechLight bad = lights[2];
    bad.attenuation.range = 0.0f;
    CHECK_EQ(motech_light_pack(&bad, 2, &level, &g_plan, &kept), MOTECH_ERR_UNSUPPORTED);
    bad = lights[2];
    bad.attenuation.constant = 1.0f;
    CHECK_EQ(motech_light_pack(&bad, 2, nullptr, &g_plan, &kept), MOTECH_ERR_UNSUPPORTED);
    bad = lights[2];
    bad.flags = MOTECH_LIGHT_DISABLED;
    CHECK_EQ(motech_light_pack(&bad, 2, nullptr, &g_plan, &kept), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_light_pack(&lights[2], 2, nullptr, nullptr, &kept), MOTECH_ERR_INVALID);
    MoTechLevelLight dim = level;
    dim.exposure = 0.0f;
    CHECK_EQ(motech_light_pack(&lights[2], 2, &dim, &g_plan, &kept), MOTECH_ERR_INVALID);
    CHECK(figure_same_bits(&kept, &row[2], sizeof(kept)));
}

/* The red a row gives at `distance` from its lamp, by the formula of light_surface.glsl. */
static float row_red(const MoTechLightRow *row, float distance) {
    float square = distance * distance;
    float far = square * row->inverse_range * row->inverse_range;
    if (far >= 1.0f) {
        return 0.0f;
    }
    float window = 1.0f - far * far;
    bool constant = ((uint32_t)row->flags & MOTECH_LIGHT_ROW_CONSTANT_FALLOFF) != 0;
    float radius = row->source_radius;
    float denom = constant ? 1.0f : fmaxf(square + radius * radius, 1e-4f);
    return row->radiance[0] * window * window / denom;
}

/* A packed lamp lights each distance as motech_light_sample does. */
static void check_row_matches_sample(const MoTechLight *light) {
    MoTechLightRow row;
    CHECK_EQ(motech_light_pack(light, 0, nullptr, &g_plan, &row), MOTECH_OK);
    const float distances[] = {0.5f, 2.0f, 5.0f, 7.5f};
    for (size_t i = 0; i < 4; i++) {
        MoTechVec3 point = {light->position.x, light->position.y - distances[i], light->position.z};
        MoTechLightSample sample;
        CHECK(motech_light_sample(light, point, &sample));
        CHECK_NEAR(row_red(&row, distances[i]), sample.radiance.x, 1e-4);
    }
}

static void test_pack_falloff(void) {
    MoTechLight flat = lamp((MoTechVec3){0, 4, 0}, 8.0f);
    flat.intensity = 0.5f;
    flat.source_radius = 0.25f;
    flat.flags = MOTECH_LIGHT_NO_SHADOW;
    flat.attenuation = (MoTechAttenuation){2.0f, 0.0f, 0.0f, 8.0f};
    MoTechLightRow row;
    CHECK_EQ(motech_light_pack(&flat, 0, nullptr, &g_plan, &row), MOTECH_OK);
    CHECK_NEAR(row.radiance[0], 0.25, 1e-6);
    CHECK_NEAR(row.inverse_range, 0.125, 0.0);
    CHECK_NEAR(row.flags, 257.0, 0.0);
    check_row_matches_sample(&flat);

    MoTechLight squared = lamp((MoTechVec3){0, 4, 0}, 8.0f);
    squared.flags = MOTECH_LIGHT_ROW_CONSTANT_FALLOFF;
    CHECK_EQ(motech_light_pack(&squared, 0, nullptr, &g_plan, &row), MOTECH_OK);
    CHECK_NEAR(row.flags, 0.0, 0.0);
    check_row_matches_sample(&squared);

    const MoTechAttenuation refused[] = {
        {0, 1, 0, 8}, {1, 1, 0, 8}, {1, 0, 1, 8}, {0, 0, 2, 8}, {1, 0, 0, 0}};
    const MoTechLightRow kept = row;
    for (size_t i = 0; i < 5; i++) {
        MoTechLight bad = flat;
        bad.attenuation = refused[i];
        CHECK_EQ(motech_light_pack(&bad, 0, nullptr, &g_plan, &row), MOTECH_ERR_UNSUPPORTED);
    }
    CHECK(figure_same_bits(&row, &kept, sizeof(kept)));
}

/* A wide thin deck and a lamp close over it. The ball around the deck holds the lamp, its box does
 * not, so the box gives the floor under it a shadow. */
static void test_wide_deck(void) {
    const MoTechLight over = lamp((MoTechVec3){0, 5.5f, 0}, 20.0f);
    MoTechShadowCaster deck = {.center = {0, 3, 0}, .radius = 2.85f, .id = 1};
    const MoTechShadowRequest request = request_of(&over, &deck);
    CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
    CHECK_EQ(g_plan.tile_count, 0u);
    deck.half = (MoTechVec3){2.0f, 0.25f, 2.0f};
    CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
    CHECK_EQ(g_plan.tile_count, 1u);
    const MoTechVec3 up = {0, 1, 0};
    MoTechVec3 uv;
    CHECK(motech_shadow_project(&g_plan.tiles[0], (MoTechVec3){0, 0, 0}, up, &uv));
    CHECK(motech_shadow_project(&g_plan.tiles[0], (MoTechVec3){3.0f, 0, 3.0f}, up, &uv));
    /* a lamp in the box has no view of it */
    const MoTechLight within = lamp((MoTechVec3){1, 3, 0}, 20.0f);
    const MoTechShadowRequest held = request_of(&within, &deck);
    CHECK_EQ(motech_shadow_plan(&held, &g_plan), MOTECH_OK);
    CHECK_EQ(g_plan.tile_count, 0u);
    deck.half.x = -1.0f;
    CHECK_EQ(motech_shadow_plan(&held, &g_plan), MOTECH_ERR_INVALID);
}

/* Tiles of an eighth of the side, as they stand in the rows of an atlas. */
static void test_atlas_rows(void) {
    enum { SIDE = 2048, ACROSS = 8, TILES = ACROSS * ACROSS };
    MoTechShadowTile tiles[TILES] = {0};
    for (uint32_t i = 0; i < TILES; i++) {
        tiles[i].scale = 1.0f / (float)ACROSS;
        tiles[i].offset[0] = (float)(i % ACROSS) * tiles[i].scale;
        tiles[i].offset[1] = (float)(i / ACROSS) * tiles[i].scale;
    }
    CHECK_EQ(motech_shadow_atlas_rows(tiles, 0, SIDE), 0u);
    CHECK_EQ(motech_shadow_atlas_rows(tiles, 1, SIDE), SIDE / 8u);
    CHECK_EQ(motech_shadow_atlas_rows(tiles, ACROSS, SIDE), SIDE / 8u);
    CHECK_EQ(motech_shadow_atlas_rows(tiles, ACROSS + 1, SIDE), SIDE / 4u);
    CHECK_EQ(motech_shadow_atlas_rows(tiles, 2 * ACROSS + 1, SIDE), SIDE / 2u);
    CHECK_EQ(motech_shadow_atlas_rows(tiles, 4 * ACROSS, SIDE), SIDE / 2u);
    CHECK_EQ(motech_shadow_atlas_rows(tiles, 4 * ACROSS + 1, SIDE), SIDE);
    CHECK_EQ(motech_shadow_atlas_rows(tiles, TILES, SIDE), SIDE);
    /* The lowest tile counts, wherever it stands in the list, and a tile may fill the atlas. */
    tiles[0].offset[1] = 0.5f;
    CHECK_EQ(motech_shadow_atlas_rows(tiles, 2, SIDE), SIDE);
    tiles[0] = (MoTechShadowTile){.scale = 1.0f};
    CHECK_EQ(motech_shadow_atlas_rows(tiles, 1, SIDE), SIDE);
}

static void test_planner(void) {
    test_wide_deck();
    test_throw();
    test_ball();
    test_tile_end();
    test_atlas_rows();
    test_snap();
    test_lamp_inside();
    test_no_tile();
    test_box_at_range();
    test_budget();
    test_each_body_has_one();
    test_strength();
    test_walk();
    test_arrival();
    test_refusals();
    test_pack();
    test_pack_falloff();
}

int main(int argc, char **argv) {
    static const TestPart parts[] = {{"low_sun", test_low_sun},
                                     {"high_sun", test_high_sun},
                                     {"bulb", test_bulb},
                                     {"spot", test_spot},
                                     {"two_lamps", test_two_lamps},
                                     {"steady_early", test_steady_early},
                                     {"steady_late", test_steady_late},
                                     {"planner", test_planner}};
    test_begin();
    test_run_part(argc, argv, parts, sizeof parts / sizeof parts[0]);
    return test_finish();
}

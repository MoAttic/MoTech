#include "check.h"
#include "motech/light_reach.h"

/*
 * The lights and the tiles that a box is said to be free of give nothing at any point of it. Boxes
 * lie all around a lamp, a spot, a sun and the tiles of a body, and each answer is held to the
 * points.
 */

enum : uint32_t { BOXES = 7 * 5 * 7, POINTS = 4 * 4 * 4 };

static MoTechShadowPlan g_plan;

/* Box number `i`: cells of 2 units in a grid of 7 by 5 by 7 around the body, each a little turned
 * in size. */
static MoTechLightBox box_at(uint32_t i) {
    const MoTechVec3 low = {(float)(i % 7u) * 2.0f - 7.0f, (float)(i / 7u % 5u) * 2.0f - 4.0f,
                            (float)(i / 35u) * 2.0f - 7.0f};
    const MoTechVec3 size = {0.5f + (float)(i % 3u), 0.25f + (float)(i % 2u),
                             0.5f + (float)(i % 4u) * 0.5f};
    return (MoTechLightBox){low, motech_vec3_add(low, size)};
}

/* Point number `i` of a box, its corners among them. */
static MoTechVec3 point_at(const MoTechLightBox *box, uint32_t i) {
    const MoTechVec3 size = motech_vec3_sub(box->high, box->low);
    return (MoTechVec3){box->low.x + size.x * (float)(i % 4u) / 3.0f,
                        box->low.y + size.y * (float)(i / 4u % 4u) / 3.0f,
                        box->low.z + size.z * (float)(i / 16u) / 3.0f};
}

static MoTechLight light_of(MoTechLightType type) {
    return (MoTechLight){.type = type,
                         .position = {1.5f, 3.5f, -1.0f},
                         .direction = {-0.3f, -1.0f, 0.2f},
                         .color = {1, 1, 1},
                         .intensity = 10.0f,
                         .attenuation = motech_attenuation_inverse_square(5.0f),
                         .inner_cone = 0.3f,
                         .outer_cone = 0.6f};
}

static void plan_for(const MoTechLight *light) {
    const MoTechShadowCaster body = {{0, 1, 0}, 1.1f, 1, {0, 0, 0}};
    const MoTechVec3 eye = {0, 2, 6};
    const MoTechShadowRequest request = {.lights = light,
                                         .casters = &body,
                                         .eyes = &eye,
                                         .light_count = 1,
                                         .caster_count = 1,
                                         .eye_count = 1,
                                         .budget = {256, 256, 256, 1, 1, 3.0f}};
    CHECK_EQ(motech_shadow_plan(&request, &g_plan), MOTECH_OK);
    CHECK_EQ(g_plan.tile_count, 1u);
}

/* Counts the points of a box that the light shines on. */
static uint32_t lit_points(const MoTechLight *light, const MoTechLightBox *box) {
    uint32_t lit = 0;
    for (uint32_t i = 0; i < POINTS; i++) {
        MoTechLightSample sample = {0};
        lit += motech_light_sample(light, point_at(box, i), &sample) ? 1u : 0u;
    }
    return lit;
}

/* Counts the points of a box that the tile takes, looked up along six normals. */
static uint32_t shaded_points(const MoTechShadowTile *tile, const MoTechLightBox *box) {
    static const MoTechVec3 normals[6] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                          {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
    uint32_t shaded = 0;
    for (uint32_t i = 0; i < POINTS * 6u; i++) {
        MoTechVec3 read = {0};
        shaded +=
            motech_shadow_project(tile, point_at(box, i / 6u), normals[i % 6u], &read) ? 1u : 0u;
    }
    return shaded;
}

/* No lit box is called dark and no shaded one free, and far boxes are called both. */
static void check_light(MoTechLightType type) {
    const MoTechLight light = light_of(type);
    const bool lamp = type != MOTECH_LIGHT_DIRECTIONAL;
    plan_for(&light);
    MoTechLightRow row = {0};
    CHECK_EQ(motech_light_pack(&light, 0, nullptr, &g_plan, &row), MOTECH_OK);
    uint32_t dark = 0, unshaded = 0, wrong = 0;
    for (uint32_t i = 0; i < BOXES; i++) {
        const MoTechLightBox box = box_at(i);
        const bool reaches = motech_light_row_reaches(&row, &box);
        const bool shades = motech_light_row_shades(&row, g_plan.tiles, g_plan.tile_count, &box);
        CHECK_EQ(shades, motech_shadow_tile_reaches(&g_plan.tiles[0], &box));
        wrong += !reaches && lit_points(&light, &box) > 0 ? 1u : 0u;
        wrong += !shades && shaded_points(&g_plan.tiles[0], &box) > 0 ? 1u : 0u;
        dark += reaches ? 0u : 1u;
        unshaded += shades ? 0u : 1u;
    }
    CHECK_EQ(wrong, 0u);
    CHECK(lamp ? dark > BOXES / 4u : dark == 0);
    CHECK(unshaded > BOXES / 2u && unshaded < BOXES);
}

/* A tile without strength and a light without a tile shade nothing. */
static void test_nothing_to_shade(void) {
    const MoTechLight light = light_of(MOTECH_LIGHT_POINT);
    plan_for(&light);
    MoTechLightRow row = {0};
    CHECK_EQ(motech_light_pack(&light, 0, nullptr, &g_plan, &row), MOTECH_OK);
    const MoTechLightBox around = {{-1, 0, -1}, {1, 2, 1}};
    CHECK(motech_light_row_shades(&row, g_plan.tiles, 1, &around));
    CHECK(!motech_light_row_shades(&row, nullptr, 0, &around));
    g_plan.tiles[0].strength = 0.0f;
    CHECK(!motech_light_row_shades(&row, g_plan.tiles, 1, &around));
    row.tile_count = 0.0f;
    g_plan.tiles[0].strength = 1.0f;
    CHECK(!motech_light_row_shades(&row, g_plan.tiles, 1, &around));
}

/* The run of a light holds each tile that reaches the box, ends at one on both sides and leaves the
 * tiles of other lights out. */
static void test_tile_runs(void) {
    enum { TILES = 6, FIRST = 1, COUNT = 4 };
    const MoTechLight light = light_of(MOTECH_LIGHT_POINT);
    plan_for(&light);
    const MoTechShadowTile near = g_plan.tiles[0];
    const MoTechLightBox around = {{-1, 0, -1}, {1, 2, 1}};
    CHECK(motech_shadow_tile_reaches(&near, &around));
    MoTechLightRow row = {0};
    CHECK_EQ(motech_light_pack(&light, 0, nullptr, &g_plan, &row), MOTECH_OK);
    row.first_tile = (float)FIRST;
    row.tile_count = (float)COUNT;
    for (uint32_t set = 0; set < 1u << TILES; set++) {
        MoTechShadowTile tiles[TILES];
        uint32_t first = 0, end = 0;
        for (uint32_t t = 0; t < TILES; t++) {
            const bool reaches = (set >> t & 1u) != 0;
            const bool ours = t >= FIRST && t < FIRST + COUNT;
            tiles[t] = near;
            tiles[t].strength = reaches ? 1.0f : 0.0f;
            if (reaches && ours) {
                first = end > 0 ? first : t;
                end = t + 1;
            }
        }
        const MoTechTileRun run = motech_light_row_tiles(&row, tiles, TILES, &around);
        CHECK_EQ(run.first, first);
        CHECK_EQ(run.end, end);
        CHECK_EQ(run.end > run.first, motech_light_row_shades(&row, tiles, TILES, &around));
    }
    const MoTechTileRun none = motech_light_row_tiles(&row, nullptr, 0, &around);
    CHECK_EQ(none.first, none.end);
}

int main(void) {
    test_begin();
    test_tile_runs();
    check_light(MOTECH_LIGHT_POINT);
    check_light(MOTECH_LIGHT_SPOT);
    check_light(MOTECH_LIGHT_DIRECTIONAL);
    test_nothing_to_shade();
    return test_finish();
}

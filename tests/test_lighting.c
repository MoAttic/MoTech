#include <float.h>

#include "../src/render/lighting.h"
#include "check.h"
#include "motech/scene.h"

/*
 * The lighting toggles of the scene renderer. A top down camera sees a floor. Each light source
 * has a color channel of its own: baked light is red, the dynamic light green, the effect light
 * blue. A blocker shades the probe pixel from the dynamic light and a normal map tilts the floor
 * toward that light.
 */

constexpr uint32_t SIZE = 32;
constexpr uint32_t PROBE_X = 20; /* in the shadow of the blocker, beside it on the screen */
constexpr uint32_t PROBE_Y = 16;
constexpr uint32_t MASKS = (uint32_t)MOTECH_LIGHTING_ALL + 1u;
constexpr uint32_t ALL = MOTECH_LIGHTING_ALL;
constexpr size_t FRAME_BYTES = (size_t)SIZE * SIZE * 4;

static const MoTechSceneApi *g_api;
static uint8_t g_frame[FRAME_BYTES];

static MoTechSceneVertex g_floor[4];
static MoTechSceneVertex g_blocker[4];
static MoTechSceneMesh g_meshes[2];
static const uint32_t g_quad[6] = {0, 1, 2, 0, 2, 3};

static uint8_t g_texel[4];
static const MoTechImage g_image = {1, 1, g_texel};
static MoTechSceneTexture g_map = {.image = &g_image, .id = 7};

static MoTechVec3 g_floor_light[4];
static const MoTechVec3 *g_mesh_light[2] = {g_floor_light, nullptr};
static const MoTechSceneBake g_bake = {g_mesh_light, 2};

static void quad(MoTechSceneVertex v[4], float y, float half) {
    static const float corner[4][2] = {{0, 0}, {0, 1}, {1, 1}, {1, 0}};
    for (size_t i = 0; i < 4; i++) {
        float x = corner[i][0] * 2.0f - 1.0f;
        float z = corner[i][1] * 2.0f - 1.0f;
        v[i] = (MoTechSceneVertex){
            {x * half, y, z * half}, {0, 1, 0}, corner[i][0], corner[i][1], {1, 1, 1, 1}};
    }
}

/* Points the normal map along (x, y, z) in tangent space, 0 to 255 for -1 to 1. */
static void tilt(uint8_t x, uint8_t y, uint8_t z) {
    g_texel[0] = x;
    g_texel[1] = y;
    g_texel[2] = z;
    g_texel[3] = 255;
    g_map.revision++;
}

static void build_scene(uint32_t mesh_count) {
    quad(g_floor, 0.0f, 4.0f);
    quad(g_blocker, 1.0f, 0.5f);
    MoTechMaterial mapped = motech_material_default();
    mapped.normal_map = &g_map;
    g_meshes[0] = (MoTechSceneMesh){g_floor, g_quad, 4, 6, mapped};
    g_meshes[1] = (MoTechSceneMesh){g_blocker, g_quad, 4, 6, motech_material_default()};
    for (size_t i = 0; i < 4; i++) {
        g_floor_light[i] = (MoTechVec3){0.4f, 0.0f, 0.0f};
    }
    const MoTechSceneGeometry geometry = {g_meshes, mesh_count};
    const MoTechSceneBake bake = {g_mesh_light, mesh_count};
    CHECK_EQ(g_api->set_geometry(g_api->self, &geometry), MOTECH_OK);
    CHECK_EQ(g_api->set_baked_light(g_api->self, &bake), MOTECH_OK);
}

static MoTechLight sun(float dx, float dz, MoTechVec3 color, uint32_t flags) {
    MoTechLight light = {0};
    light.type = MOTECH_LIGHT_DIRECTIONAL;
    light.flags = flags;
    light.direction = (MoTechVec3){dx, -1.0f, dz};
    light.color = color;
    light.intensity = 1.0f;
    return light;
}

/* The dynamic light travels toward +x and down, so the blocker shades x from 0.5 to 1.5. */
static MoTechLight dynamic_light(void) {
    return sun(1.0f, 0.0f, (MoTechVec3){0, 1, 0}, 0);
}

static MoTechLight effect_light(void) {
    return sun(0.0f, 0.0f, (MoTechVec3){0, 0, 1}, MOTECH_LIGHT_EFFECT);
}

static void open_scene(uint32_t w, uint32_t h) {
    const MoTechSceneCamera camera = {{0, 4, 0}, {0, -1, 0}, {0, 0, -1}, 1.5707964f, 0.1f, 100.0f};
    const MoTechSceneEnvironment env = {{0.1f, 0.1f, 0.1f}, {0, 0, 0}};
    CHECK_EQ(g_api->begin_scene(g_api->self, w, h), MOTECH_OK);
    CHECK_EQ(g_api->set_camera(g_api->self, &camera), MOTECH_OK);
    CHECK_EQ(g_api->set_environment(g_api->self, &env), MOTECH_OK);
}

static void close_scene(uint32_t w, uint32_t h) {
    uint32_t got_w = 0, got_h = 0;
    CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_OK);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_frame, sizeof(g_frame), &got_w, &got_h),
             MOTECH_OK);
    CHECK_EQ(got_w, w);
    CHECK_EQ(got_h, h);
}

/* Renders both lights with what is set and returns the pixel at (x, y) in the frame. */
static const uint8_t *render(uint32_t w, uint32_t h, uint32_t x, uint32_t y) {
    const MoTechLight dynamic = dynamic_light();
    const MoTechLight effect = effect_light();
    open_scene(w, h);
    CHECK_EQ(g_api->submit_light(g_api->self, &dynamic), MOTECH_OK);
    CHECK_EQ(g_api->submit_light(g_api->self, &effect), MOTECH_OK);
    close_scene(w, h);
    return g_frame + ((size_t)y * w + x) * 4u;
}

static const uint8_t *probe(void) {
    return render(SIZE, SIZE, PROBE_X, PROBE_Y);
}

static uint64_t frame_hash(uint32_t toggles) {
    CHECK_EQ(g_api->set_lighting(g_api->self, toggles), MOTECH_OK);
    (void)probe();
    return motech_render_hash(g_frame, (size_t)SIZE * SIZE * 4u);
}

/* All 32 combinations: each channel follows its own toggles and no other one. */
static void test_every_combination(void) {
    static uint8_t seen[MASKS][3];
    tilt(38, 128, 218); /* toward -u, which faces the dynamic light */
    build_scene(2);
    for (uint32_t mask = 0; mask < MASKS; mask++) {
        CHECK_EQ(g_api->set_lighting(g_api->self, mask), MOTECH_OK);
        memcpy(seen[mask], probe(), 3);
    }
    const uint32_t green = MOTECH_LIGHTING_DYNAMIC | MOTECH_LIGHTING_SHADOWS | MOTECH_LIGHTING_BUMP;
    const uint32_t blue = MOTECH_LIGHTING_EFFECT | MOTECH_LIGHTING_BUMP;
    for (uint32_t mask = 0; mask < MASKS; mask++) {
        CHECK_EQ(seen[mask][0], seen[mask & MOTECH_LIGHTING_BAKED][0]);
        CHECK_EQ(seen[mask][1], seen[mask & green][1]);
        CHECK_EQ(seen[mask][2], seen[mask & blue][2]);
    }
    CHECK(seen[MOTECH_LIGHTING_BAKED][0] > seen[0][0]);
    CHECK(seen[MOTECH_LIGHTING_DYNAMIC][1] > seen[0][1]);
    CHECK(seen[MOTECH_LIGHTING_EFFECT][2] > seen[0][2]);
    /* The blocker takes the whole dynamic light, with and without the normal map. */
    CHECK_EQ(seen[MOTECH_LIGHTING_DYNAMIC | MOTECH_LIGHTING_SHADOWS][1], seen[0][1]);
    CHECK_EQ(seen[ALL][1], seen[0][1]);
    CHECK_EQ(seen[MOTECH_LIGHTING_SHADOWS][1], seen[0][1]);
    /* The map turns the floor toward the dynamic light and away from the one overhead. */
    CHECK(seen[MOTECH_LIGHTING_DYNAMIC | MOTECH_LIGHTING_BUMP][1] >
          seen[MOTECH_LIGHTING_DYNAMIC][1]);
    CHECK(seen[MOTECH_LIGHTING_EFFECT | MOTECH_LIGHTING_BUMP][2] < seen[MOTECH_LIGHTING_EFFECT][2]);
}

static void test_deterministic(void) {
    tilt(38, 128, 218);
    build_scene(2);
    uint64_t all = frame_hash(ALL);
    uint64_t none = frame_hash(0);
    CHECK(all != none);
    CHECK_EQ(frame_hash(ALL), all);
    CHECK_EQ(frame_hash(0), none);

    /* A new renderer starts with every toggle on and draws the same pixels. */
    const MoTechSceneApi *first = g_api;
    MoTechSoftScene *scene = motech_soft_scene_create();
    CHECK(scene != nullptr);
    g_api = motech_soft_scene_api(scene);
    build_scene(2);
    (void)probe();
    CHECK_EQ(motech_render_hash(g_frame, (size_t)SIZE * SIZE * 4u), all);
    motech_soft_scene_destroy(scene);
    g_api = first;
}

/* The green of the floor under one light, in the middle left, clear of the blocker. */
static int lit_floor(float dx, float dz, const MoTechMat4 *turn) {
    const MoTechLight light = sun(dx, dz, (MoTechVec3){0, 1, 0}, 0);
    open_scene(SIZE, SIZE);
    if (turn) {
        const MoTechSceneInstance floor = {&g_meshes[0], *turn, nullptr};
        CHECK_EQ(g_api->submit_instance(g_api->self, &floor), MOTECH_OK);
    }
    CHECK_EQ(g_api->submit_light(g_api->self, &light), MOTECH_OK);
    close_scene(SIZE, SIZE);
    return g_frame[((size_t)PROBE_Y * SIZE + 6u) * 4u + 1u];
}

/* Red points along u (+x here), green toward the top of the image (-z here). */
static void test_tangent_directions(void) {
    CHECK_EQ(g_api->set_lighting(g_api->self, ALL), MOTECH_OK);
    tilt(218, 128, 218);
    build_scene(1);
    CHECK(lit_floor(-1, 0, nullptr) > lit_floor(1, 0, nullptr));
    tilt(128, 218, 218);
    build_scene(1);
    CHECK(lit_floor(0, 1, nullptr) > lit_floor(0, -1, nullptr));

    /* A flat map changes next to nothing. */
    tilt(128, 128, 255);
    build_scene(1);
    int flat = lit_floor(1, 0, nullptr);
    CHECK_EQ(g_api->set_lighting(g_api->self, ALL & ~(uint32_t)MOTECH_LIGHTING_BUMP), MOTECH_OK);
    CHECK(abs(flat - lit_floor(1, 0, nullptr)) <= 1);

    /* The frame turns with an instance. */
    tilt(218, 128, 218);
    build_scene(1);
    CHECK_EQ(g_api->set_lighting(g_api->self, ALL), MOTECH_OK);
    CHECK_EQ(g_api->set_geometry(g_api->self, nullptr), MOTECH_OK);
    const MoTechMat4 half_turn = motech_mat4_rotation_y(3.14159265f);
    CHECK(lit_floor(1, 0, &half_turn) > lit_floor(-1, 0, &half_turn));

    /* Coordinates without area give no tangent frame, so the normal stays. */
    build_scene(1);
    for (size_t i = 0; i < 4; i++) {
        g_floor[i].u = 0.0f;
        g_floor[i].v = 0.0f;
    }
    int kept = lit_floor(1, 0, nullptr);
    CHECK_EQ(g_api->set_lighting(g_api->self, ALL & ~(uint32_t)MOTECH_LIGHTING_BUMP), MOTECH_OK);
    CHECK_EQ(lit_floor(1, 0, nullptr), kept);
}

/* Baked light is mixed across a triangle, also one that the near plane cuts. */
static void test_baked_mix(void) {
    CHECK_EQ(g_api->set_lighting(g_api->self, MOTECH_LIGHTING_BAKED), MOTECH_OK);
    build_scene(1);
    for (size_t i = 0; i < 4; i++) {
        g_floor_light[i] = (MoTechVec3){g_floor[i].u, 0, 0};
    }
    const uint8_t *right = render(SIZE, SIZE, 28, PROBE_Y);
    int bright = right[0];
    CHECK(bright > render(SIZE, SIZE, 3, PROBE_Y)[0]);

    for (size_t i = 0; i < 4; i++) {
        g_floor_light[i] = (MoTechVec3){0.4f, 0, 0};
    }
    int even = render(SIZE, SIZE, PROBE_X, PROBE_Y)[0];
    const MoTechSceneCamera low = {{0, 1, 0}, {0, 0, -1}, {0, 1, 0}, 1.5707964f, 2.0f, 100.0f};
    const MoTechSceneEnvironment env = {{0.1f, 0.1f, 0.1f}, {0, 0, 0}};
    CHECK_EQ(g_api->begin_scene(g_api->self, SIZE, SIZE), MOTECH_OK);
    CHECK_EQ(g_api->set_camera(g_api->self, &low), MOTECH_OK);
    CHECK_EQ(g_api->set_environment(g_api->self, &env), MOTECH_OK);
    close_scene(SIZE, SIZE);
    CHECK_EQ(g_frame[((size_t)23 * SIZE + 16u) * 4u], even);
}

static void refused_bake(const MoTechSceneBake *bake) {
    CHECK_EQ(g_api->set_baked_light(g_api->self, bake), MOTECH_ERR_INVALID);
}

static void test_refusals(void) {
    tilt(38, 128, 218);
    build_scene(2);
    uint64_t before = frame_hash(ALL);
    CHECK_EQ(g_api->set_lighting(g_api->self, ALL + 1u), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_lighting(g_api->self, UINT32_MAX), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_lighting(nullptr, ALL), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_baked_light(nullptr, &g_bake), MOTECH_ERR_INVALID);

    const MoTechSceneBake short_count = {g_mesh_light, 1};
    const MoTechSceneBake no_table = {nullptr, 2};
    refused_bake(&short_count);
    refused_bake(&no_table);
    static const float bad[3] = {-1.0f, NAN, INFINITY};
    static MoTechVec3 poisoned[4];
    const MoTechVec3 *table[2] = {poisoned, nullptr};
    const MoTechSceneBake poison = {table, 2};
    for (size_t i = 0; i < 3; i++) {
        poisoned[3] = (MoTechVec3){0, 0, bad[i]};
        refused_bake(&poison);
    }

    open_scene(SIZE, SIZE);
    CHECK_EQ(g_api->set_lighting(g_api->self, 0), MOTECH_ERR_INVALID);
    refused_bake(&g_bake);
    refused_bake(nullptr);
    close_scene(SIZE, SIZE);
    (void)probe();
    CHECK_EQ(motech_render_hash(g_frame, (size_t)SIZE * SIZE * 4u), before);

    /* A refused geometry keeps the baked light, an accepted one drops it. */
    const MoTechSceneGeometry broken = {nullptr, 2};
    const MoTechSceneGeometry geometry = {g_meshes, 2};
    CHECK_EQ(g_api->set_geometry(g_api->self, &broken), MOTECH_ERR_INVALID);
    CHECK_EQ(frame_hash(ALL), before);
    CHECK_EQ(g_api->set_geometry(g_api->self, &geometry), MOTECH_OK);
    CHECK(frame_hash(ALL) != before);
    CHECK_EQ(g_api->set_baked_light(g_api->self, &g_bake), MOTECH_OK);
    CHECK_EQ(frame_hash(ALL), before);
    CHECK_EQ(g_api->set_baked_light(g_api->self, nullptr), MOTECH_OK);
    CHECK(frame_hash(ALL) != before);
    CHECK_EQ(g_api->set_geometry(g_api->self, nullptr), MOTECH_OK);
    refused_bake(&g_bake);

    MoTechMaterial mapped = motech_material_default();
    mapped.normal_map = &g_map;
    CHECK(motech_material_valid(&mapped));
    MoTechSceneTexture wrong = g_map;
    wrong.color_space = MOTECH_SCENE_SRGB;
    mapped.normal_map = &wrong;
    CHECK(!motech_material_valid(&mapped));
    wrong = g_map;
    wrong.image = nullptr;
    CHECK(!motech_material_valid(&mapped));

    MoTechSceneApi partial = *g_api;
    partial.set_lighting = nullptr;
    CHECK(!motech_scene_api_complete(&partial));
    partial = *g_api;
    partial.set_baked_light = nullptr;
    CHECK(!motech_scene_api_complete(&partial));
    partial = *g_api;
    partial.set_level_light = nullptr;
    CHECK(!motech_scene_api_complete(&partial));
}

/*
 * A surface with every alpha at 1 keeps every pixel under a mask cutoff of 1. The alpha mixed
 * across a triangle rounds to a little under 1 at many pixels, which must not open holes.
 */
static void test_full_cutoff_has_no_holes(void) {
    static const uint32_t sizes[2][2] = {{1337, 3}, {3, 1999}};
    static uint8_t frame[(size_t)1999 * 3 * 4];
    MoTechMaterial mask = motech_material_default();
    mask.alpha_mode = MOTECH_SCENE_ALPHA_MASK;
    mask.alpha_cutoff = 1.0f;
    mask.flags = MOTECH_SURFACE_UNLIT;
    quad(g_floor, 0.0f, 40.0f);
    const MoTechSceneMesh mesh = {g_floor, g_quad, 4, 6, mask};
    const MoTechSceneGeometry geometry = {&mesh, 1};
    CHECK_EQ(g_api->set_geometry(g_api->self, &geometry), MOTECH_OK);
    static const float fov_y[2] = {0.004f, 1.2f}; /* narrow enough to see floor only */
    const MoTechSceneEnvironment env = {{0, 0, 0}, {0, 0, 0}};
    for (size_t i = 0; i < 2; i++) {
        uint32_t w = sizes[i][0], h = sizes[i][1];
        uint32_t got_w = 0, got_h = 0;
        const MoTechSceneCamera camera = {{0, 4, 3}, {0, -1, -0.7f}, {0, 0, -1},
                                          fov_y[i],  0.1f,           200.0f};
        CHECK_EQ(g_api->begin_scene(g_api->self, w, h), MOTECH_OK);
        CHECK_EQ(g_api->set_camera(g_api->self, &camera), MOTECH_OK);
        CHECK_EQ(g_api->set_environment(g_api->self, &env), MOTECH_OK);
        CHECK_EQ(g_api->end_scene(g_api->self), MOTECH_OK);
        CHECK_EQ(g_api->readback_rgba(g_api->self, frame, sizeof(frame), &got_w, &got_h),
                 MOTECH_OK);
        size_t holes = 0;
        for (size_t at = 0; at < (size_t)w * h; at++) {
            holes += frame[at * 4u] == 0 ? 1u : 0u;
        }
        CHECK_EQ(holes, 0);
    }
    CHECK_EQ(g_api->set_geometry(g_api->self, nullptr), MOTECH_OK);
}

/* A flag bit that names nothing is refused, on the material itself and by the renderer. */
static void test_unknown_surface_flags(void) {
    MoTechMaterial m = motech_material_default();
    m.flags = (uint32_t)MOTECH_SURFACE_RIM << 1u;
    CHECK(!motech_material_valid(&m));
    m.flags = UINT32_MAX;
    CHECK(!motech_material_valid(&m));
    quad(g_floor, 0.0f, 4.0f);
    const MoTechSceneMesh mesh = {g_floor, g_quad, 4, 6, m};
    const MoTechSceneGeometry geometry = {&mesh, 1};
    CHECK_EQ(g_api->set_geometry(g_api->self, &geometry), MOTECH_ERR_INVALID);
}

/* Multiplies every texture coordinate of the floor by 2 to the power. */
static void scale_coordinates(int power) {
    for (size_t i = 0; i < 4; i++) {
        g_floor[i].u = ldexpf(g_floor[i].u, power);
        g_floor[i].v = ldexpf(g_floor[i].v, power);
    }
}

/* A normal map reads the same frame whatever power of two scales the texture coordinates. */
static void test_scaled_coordinates(void) {
    static const int powers[] = {-100, -80, 80, 100};
    const MoTechSceneGeometry geometry = {g_meshes, 2};
    tilt(38, 128, 218);
    build_scene(2);
    uint64_t plain = frame_hash(ALL);
    for (size_t p = 0; p < sizeof powers / sizeof powers[0]; p++) {
        scale_coordinates(powers[p]);
        CHECK_EQ(g_api->set_geometry(g_api->self, &geometry), MOTECH_OK);
        CHECK_EQ(g_api->set_baked_light(g_api->self, &g_bake), MOTECH_OK);
        CHECK_EQ(frame_hash(ALL), plain);
        scale_coordinates(-powers[p]);
    }
}

/* A cutoff below the rounding slack of the mask still drops a pixel that is fully clear. */
static void test_tiny_cutoff_drops_clear_pixels(void) {
    static const float cutoffs[] = {FLT_TRUE_MIN, FLT_MIN, 1.0e-6f};
    quad(g_floor, 0.0f, 4.0f);
    for (size_t c = 0; c < sizeof cutoffs / sizeof cutoffs[0]; c++) {
        for (int alpha = 0; alpha <= 1; alpha++) {
            MoTechMaterial mask = motech_material_default();
            mask.alpha_mode = MOTECH_SCENE_ALPHA_MASK;
            mask.alpha_cutoff = cutoffs[c];
            mask.flags = MOTECH_SURFACE_UNLIT;
            const MoTechSceneMesh mesh = {g_floor, g_quad, 4, 6, mask};
            const MoTechSceneGeometry geometry = {&mesh, 1};
            for (size_t i = 0; i < 4; i++) {
                g_floor[i].color[3] = (float)alpha;
            }
            CHECK_EQ(g_api->set_geometry(g_api->self, &geometry), MOTECH_OK);
            open_scene(SIZE, SIZE);
            close_scene(SIZE, SIZE);
            CHECK_EQ(g_frame[((size_t)PROBE_Y * SIZE + PROBE_X) * 4u], alpha * 255);
        }
    }
    CHECK_EQ(g_api->set_geometry(g_api->self, nullptr), MOTECH_OK);
}

static void check_kept(MoTechVec3 tangent, MoTechVec3 bitangent, MoTechVec3 normal) {
    const MoTechTangentFrame frame = {tangent, bitangent};
    const MoTechVec3 map = {0.48f, 0.64f, 0.6f};
    MoTechVec3 out = motech_lighting_bump(&frame, normal, map);
    CHECK(out.x == normal.x && out.y == normal.y && out.z == normal.z);
}

/* A frame axis along the normal, or two equal axes, leaves only rounding noise: no frame. */
static void test_frame_without_two_axes(void) {
    for (uint32_t i = 0; i < 64; i++) {
        const uint32_t digits[3] = {i % 4u, i / 4u % 4u, i / 16u};
        const MoTechVec3 n = motech_vec3_normalize(
            motech_vec3((float)digits[0] + 1.0f, (float)digits[1] + 1.0f, (float)digits[2] + 1.0f));
        const MoTechVec3 side =
            motech_vec3_normalize(motech_vec3_cross(n, motech_vec3(0.0f, 0.0f, 1.0f)));
        check_kept(n, side, n);
        check_kept(side, n, n);
        check_kept(side, side, n);
    }
}

static void show(uint32_t mesh, bool shown) {
    CHECK_EQ(g_api->set_mesh_shown(g_api->self, mesh, shown), MOTECH_OK);
}

/* A hidden mesh leaves the frame that the level has without it, bit for bit. */
static void test_hidden_meshes(void) {
    tilt(38, 128, 218);
    build_scene(1);
    const uint64_t alone = frame_hash(ALL);
    build_scene(2);
    const uint64_t both = frame_hash(ALL);
    CHECK(alone != both);
    show(1, false);
    CHECK_EQ(frame_hash(ALL), alone);
    show(1, false); /* hidden twice is hidden once */
    CHECK_EQ(frame_hash(ALL), alone);

    /* neither a new bake nor a refused geometry shows it */
    const MoTechSceneGeometry broken = {nullptr, 2};
    CHECK_EQ(g_api->set_baked_light(g_api->self, &g_bake), MOTECH_OK);
    CHECK_EQ(g_api->set_geometry(g_api->self, &broken), MOTECH_ERR_INVALID);
    CHECK_EQ(frame_hash(ALL), alone);
    show(1, true);
    CHECK_EQ(frame_hash(ALL), both);

    /* the baked mesh comes back with its light */
    show(0, false);
    CHECK(frame_hash(ALL) != both);
    show(0, true);
    CHECK_EQ(frame_hash(ALL), both);

    /* new geometry shows every mesh */
    show(0, false);
    show(1, false);
    build_scene(2);
    CHECK_EQ(frame_hash(ALL), both);
}

static void test_refused_meshes(void) {
    build_scene(2);
    const uint64_t both = frame_hash(ALL);
    CHECK_EQ(g_api->set_mesh_shown(nullptr, 0, false), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_mesh_shown(g_api->self, 2, false), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_mesh_shown(g_api->self, UINT32_MAX, true), MOTECH_ERR_INVALID);
    open_scene(SIZE, SIZE);
    CHECK_EQ(g_api->set_mesh_shown(g_api->self, 1, false), MOTECH_ERR_INVALID);
    close_scene(SIZE, SIZE);
    CHECK_EQ(frame_hash(ALL), both);
    CHECK_EQ(g_api->set_geometry(g_api->self, nullptr), MOTECH_OK);
    CHECK_EQ(g_api->set_mesh_shown(g_api->self, 0, false), MOTECH_ERR_INVALID);
}

static void test_rules(void) {
    test_deterministic();
    test_tangent_directions();
    test_baked_mix();
    test_refusals();
    test_hidden_meshes();
    test_refused_meshes();
}

static void test_edges(void) {
    test_full_cutoff_has_no_holes();
    test_unknown_surface_flags();
    test_scaled_coordinates();
    test_tiny_cutoff_drops_clear_pixels();
    test_frame_without_two_axes();
}

int main(int argc, char **argv) {
    static const TestPart parts[] = {
        {"combinations", test_every_combination}, {"rules", test_rules}, {"edges", test_edges}};
    test_begin();
    MoTechSoftScene *scene = motech_soft_scene_create();
    CHECK(scene != nullptr);
    g_api = motech_soft_scene_api(scene);
    CHECK(motech_scene_api_complete(g_api));
    test_run_part(argc, argv, parts, sizeof parts / sizeof parts[0]);
    motech_soft_scene_destroy(scene);
    return test_finish();
}

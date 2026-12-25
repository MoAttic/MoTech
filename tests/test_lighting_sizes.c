#include "check.h"
#include "motech/scene.h"
#include "weird.h"

/*
 * The lighting toggles at weird frame sizes. Each side of a size is drawn as a strip, so that the
 * frame stays inside the CPU budget. The middle pixel sees the floor, and baked light (red), the
 * dynamic light (green) and the effect light (blue) each add their own channel.
 */

constexpr size_t FRAME_BYTES = (size_t)20000 * 2 * 4; /* the largest frame used here */

static uint8_t g_frame[FRAME_BYTES];

static MoTechLight sun(MoTechVec3 color, uint32_t flags) {
    MoTechLight light = {0};
    light.type = MOTECH_LIGHT_DIRECTIONAL;
    light.flags = flags;
    light.direction = (MoTechVec3){0.0f, -1.0f, 0.0f};
    light.color = color;
    light.intensity = 1.0f;
    return light;
}

/* Renders the floor with the toggles and copies the middle pixel. */
static void middle(const MoTechSceneApi *api, uint32_t w, uint32_t h, uint32_t toggles,
                   uint8_t out[3]) {
    const MoTechSceneCamera camera = {{0, 4, 0}, {0, -1, 0}, {0, 0, -1}, 1.5707964f, 0.1f, 100.0f};
    const MoTechSceneEnvironment env = {{0.1f, 0.1f, 0.1f}, {0, 0, 0}};
    const MoTechLight dynamic = sun((MoTechVec3){0, 1, 0}, 0);
    const MoTechLight effect = sun((MoTechVec3){0, 0, 1}, MOTECH_LIGHT_EFFECT);
    uint32_t got_w = 0, got_h = 0;
    CHECK_EQ(api->set_lighting(api->self, toggles), MOTECH_OK);
    CHECK_EQ(api->begin_scene(api->self, w, h), MOTECH_OK);
    CHECK_EQ(api->set_camera(api->self, &camera), MOTECH_OK);
    CHECK_EQ(api->set_environment(api->self, &env), MOTECH_OK);
    CHECK_EQ(api->submit_light(api->self, &dynamic), MOTECH_OK);
    CHECK_EQ(api->submit_light(api->self, &effect), MOTECH_OK);
    CHECK_EQ(api->end_scene(api->self), MOTECH_OK);
    CHECK_EQ(api->readback_rgba(api->self, g_frame, sizeof(g_frame), &got_w, &got_h), MOTECH_OK);
    CHECK_EQ(got_w, w);
    CHECK_EQ(got_h, h);
    memcpy(out, g_frame + ((size_t)(h / 2) * w + w / 2) * 4u, 3);
}

/* Draws a 37 by 3 frame with one light or none and gives the status of submitting the light. */
static int frame_with(const MoTechSceneApi *api, const MoTechLight *light, uint8_t *out,
                      size_t capacity) {
    const MoTechSceneCamera camera = {{0, 4, 0}, {0, -1, 0}, {0, 0, -1}, 1.5707964f, 0.1f, 100.0f};
    const MoTechSceneEnvironment env = {{0.1f, 0.1f, 0.1f}, {0, 0, 0}};
    uint32_t w = 0, h = 0;
    CHECK_EQ(api->set_lighting(api->self, MOTECH_LIGHTING_ALL), MOTECH_OK);
    CHECK_EQ(api->begin_scene(api->self, 37, 3), MOTECH_OK);
    CHECK_EQ(api->set_camera(api->self, &camera), MOTECH_OK);
    CHECK_EQ(api->set_environment(api->self, &env), MOTECH_OK);
    int submitted = light ? api->submit_light(api->self, light) : MOTECH_OK;
    CHECK_EQ(api->end_scene(api->self), MOTECH_OK);
    CHECK_EQ(api->readback_rgba(api->self, out, capacity, &w, &h), MOTECH_OK);
    return submitted;
}

/* A light that is not finite or is negative is refused and leaves no trace. A subnormal one is
 * taken and is too weak to move any byte. */
static void test_hostile_lights(const MoTechSceneApi *api) {
    static uint8_t plain[37 * 3 * 4];
    static uint8_t got[sizeof(plain)];
    CHECK_EQ(frame_with(api, nullptr, plain, sizeof(plain)), MOTECH_OK);
    static const float bad[] = {NAN, INFINITY, -INFINITY, -1.0f};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        MoTechLight light = sun((MoTechVec3){0, 1, 0}, 0);
        light.intensity = bad[i];
        CHECK_EQ(frame_with(api, &light, got, sizeof(got)), MOTECH_ERR_INVALID);
        CHECK(memcmp(plain, got, sizeof(plain)) == 0);
        light = sun((MoTechVec3){0, bad[i], 0}, 0);
        CHECK_EQ(frame_with(api, &light, got, sizeof(got)), MOTECH_ERR_INVALID);
        CHECK(memcmp(plain, got, sizeof(plain)) == 0);
    }
    MoTechLight faint = sun((MoTechVec3){1, 1, 1}, 0);
    faint.intensity = 0x1p-149f;
    CHECK_EQ(frame_with(api, &faint, got, sizeof(got)), MOTECH_OK);
    CHECK(memcmp(plain, got, sizeof(plain)) == 0);
}

/* Frame sides of 0 or past the limit open no scene, and a short readback writes nothing. */
static void test_refused_sizes(const MoTechSceneApi *api) {
    static const uint32_t sizes[][2] = {{0, 1},
                                        {1, 0},
                                        {MOTECH_RENDER_MAX_DIMENSION + 1u, 1},
                                        {1, MOTECH_RENDER_MAX_DIMENSION + 1u},
                                        {UINT32_MAX, UINT32_MAX}};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CHECK_EQ(api->begin_scene(api->self, sizes[i][0], sizes[i][1]), MOTECH_ERR_INVALID);
        CHECK_EQ(api->end_scene(api->self), MOTECH_ERR_INVALID);
    }
    uint8_t frame[37 * 3 * 4];
    CHECK_EQ(frame_with(api, nullptr, frame, sizeof(frame)), MOTECH_OK);
    uint8_t kept = 0x5a;
    uint32_t w = 0, h = 0;
    CHECK_EQ(api->readback_rgba(api->self, &kept, sizeof(frame) - 1, &w, &h), MOTECH_ERR_FULL);
    CHECK_EQ(kept, 0x5a);
    CHECK_EQ(w, 37u);
    CHECK_EQ(h, 3u);
}

static void test_weird_sizes(const MoTechSceneApi *api) {
    static const MoTechSceneVertex floor[4] = {
        {{-4, 0, -4}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}},
        {{-4, 0, 4}, {0, 1, 0}, 0, 1, {1, 1, 1, 1}},
        {{4, 0, 4}, {0, 1, 0}, 1, 1, {1, 1, 1, 1}},
        {{4, 0, -4}, {0, 1, 0}, 1, 0, {1, 1, 1, 1}},
    };
    static const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    static const MoTechVec3 red[4] = {{0.4f, 0, 0}, {0.4f, 0, 0}, {0.4f, 0, 0}, {0.4f, 0, 0}};
    static const MoTechVec3 *const mesh_light[1] = {red};
    static MoTechSceneMesh mesh; /* the renderer borrows it past the end of this function */
    mesh = (MoTechSceneMesh){floor, indices, 4, 6, motech_material_default()};
    const MoTechSceneGeometry geometry = {&mesh, 1};
    const MoTechSceneBake bake = {mesh_light, 1};
    CHECK_EQ(api->set_geometry(api->self, &geometry), MOTECH_OK);
    CHECK_EQ(api->set_baked_light(api->self, &bake), MOTECH_OK);

    const uint32_t sizes[][2] = {{(uint32_t)WEIRD_MAX_W, 2},
                                 {2, (uint32_t)WEIRD_MAX_H},
                                 {(uint32_t)WEIRD_MID_W, 6},
                                 {6, (uint32_t)WEIRD_MID_H},
                                 {(uint32_t)WEIRD_TALL_W, 5},
                                 {6, (uint32_t)WEIRD_TALL_H},
                                 {1, 1},
                                 {1, 37},
                                 {37, 1},
                                 {3, 3}};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        uint8_t dark[3];
        uint8_t lit[3];
        middle(api, sizes[i][0], sizes[i][1], 0, dark);
        middle(api, sizes[i][0], sizes[i][1], MOTECH_LIGHTING_ALL, lit);
        /* a small frame is drawn again and gives the same bytes */
        const size_t bytes = (size_t)sizes[i][0] * sizes[i][1] * 4u;
        if (bytes < 1024) {
            uint8_t again[3];
            const uint64_t first = motech_render_hash(g_frame, bytes);
            middle(api, sizes[i][0], sizes[i][1], MOTECH_LIGHTING_ALL, again);
            CHECK(motech_render_hash(g_frame, bytes) == first);
        }
        for (size_t channel = 0; channel < 3; channel++) {
            CHECK(dark[channel] > 0);
            CHECK(lit[channel] > dark[channel]);
        }
    }
}

int main(void) {
    test_begin();
    MoTechSoftScene *scene = motech_soft_scene_create();
    CHECK(scene != nullptr);
    test_weird_sizes(motech_soft_scene_api(scene));
    test_hostile_lights(motech_soft_scene_api(scene));
    test_refused_sizes(motech_soft_scene_api(scene));
    motech_soft_scene_destroy(scene);
    return test_finish();
}

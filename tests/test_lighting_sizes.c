#include "check.h"
#include "motech/scene.h"
#include "weird.h"

/*
 * The lighting toggles at weird frame sizes. Each side of a size is drawn as a strip, so that the
 * frame stays inside the CPU budget. The middle pixel sees the floor, and baked light (red), the
 * dynamic light (green) and the weapon light (blue) each add their own channel.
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
    const MoTechLight weapon = sun((MoTechVec3){0, 0, 1}, MOTECH_LIGHT_WEAPON);
    uint32_t got_w = 0, got_h = 0;
    CHECK_EQ(api->set_lighting(api->self, toggles), MOTECH_OK);
    CHECK_EQ(api->begin_scene(api->self, w, h), MOTECH_OK);
    CHECK_EQ(api->set_camera(api->self, &camera), MOTECH_OK);
    CHECK_EQ(api->set_environment(api->self, &env), MOTECH_OK);
    CHECK_EQ(api->submit_light(api->self, &dynamic), MOTECH_OK);
    CHECK_EQ(api->submit_light(api->self, &weapon), MOTECH_OK);
    CHECK_EQ(api->end_scene(api->self), MOTECH_OK);
    CHECK_EQ(api->readback_rgba(api->self, g_frame, sizeof(g_frame), &got_w, &got_h), MOTECH_OK);
    CHECK_EQ(got_w, w);
    CHECK_EQ(got_h, h);
    memcpy(out, g_frame + ((size_t)(h / 2) * w + w / 2) * 4u, 3);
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
    const MoTechSceneMesh mesh = {floor, indices, 4, 6, motech_material_default()};
    const MoTechSceneGeometry geometry = {&mesh, 1};
    const MoTechSceneBake bake = {mesh_light, 1};
    CHECK_EQ(api->set_geometry(api->self, &geometry), MOTECH_OK);
    CHECK_EQ(api->set_baked_light(api->self, &bake), MOTECH_OK);

    const uint32_t sizes[6][2] = {{(uint32_t)WEIRD_MAX_W, 2},  {2, (uint32_t)WEIRD_MAX_H},
                                  {(uint32_t)WEIRD_MID_W, 6},  {6, (uint32_t)WEIRD_MID_H},
                                  {(uint32_t)WEIRD_TALL_W, 5}, {6, (uint32_t)WEIRD_TALL_H}};
    for (size_t i = 0; i < 6; i++) {
        uint8_t dark[3];
        uint8_t lit[3];
        middle(api, sizes[i][0], sizes[i][1], 0, dark);
        middle(api, sizes[i][0], sizes[i][1], MOTECH_LIGHTING_ALL, lit);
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
    motech_soft_scene_destroy(scene);
    return test_finish();
}

#include <stdint.h>

#include "check.h"
#include "rom_catalog.h"
#include "motech/font.h"
#include "motech/gpu.h"
#include "motech/scene.h"
#include "motech/touch.h"
#include "motech/ui_region.h"
#include "motech/viewport.h"

/*
 * Fake displays from 4 to 3 up to 48 to 9 and tall phones. HUD, menus and touch controls stay on
 * the screen, the world fills every pixel and nothing is stretched. Layouts use the real size.
 * Pictures are drawn at a small size of the same shape.
 */

typedef struct Screen {
    uint32_t width, height;
} Screen;

static const Screen SCREENS[] = {{1024, 768},  {1920, 1080}, {2520, 1080}, {3840, 1080},
                                 {5760, 1080}, {1080, 1920}, {900, 2100},  {419, 1999}};

constexpr uint32_t PICTURE_SIDE = 200;
constexpr size_t PICTURE_PIXELS = (size_t)PICTURE_SIDE * PICTURE_SIDE;
constexpr float SLACK = 0.01f;

static uint8_t g_rgba[PICTURE_PIXELS * 4];
static uint32_t g_captured[PICTURE_PIXELS];

static bool on_screen(MoTechRect r, float w, float h) {
    return r.x >= -SLACK && r.y >= -SLACK && r.x + r.w <= w * (1.0f + SLACK) &&
           r.y + r.h <= h * (1.0f + SLACK) && r.w >= 0.0f && r.h >= 0.0f;
}

static MoTechRect as_rect(MoTechViewportRect r) {
    return (MoTechRect){r.x, r.y, r.w, r.h};
}

/* The HUD corners and the center hang inside the safe zone and a fitted view keeps its shape. */
static void check_hud(float w, float h) {
    float unit = 0.0f;
    CHECK_EQ(motech_viewport_unit(w, h, &unit), MOTECH_OK);
    MoTechUiLayout layout;
    motech_ui_layout_compute(&layout, w, h, MOTECH_UI_MAX_SAFE_PERCENT, 16.0f / 9.0f);
    CHECK(on_screen(layout.center, w, h));
    for (int anchor = MOTECH_ANCHOR_TOP_LEFT; anchor <= MOTECH_ANCHOR_CENTER; anchor++) {
        float side = unit * 0.2f;
        MoTechRect r =
            motech_ui_anchor_rect(&layout, (MoTechAnchor)anchor, (MoTechUiBox){side, side, 0, 0});
        CHECK(on_screen(r, w, h));
    }
    MoTechViewportRect fit = {0};
    CHECK_EQ(motech_viewport_fit(w, h, 4.0f / 3.0f, &fit), MOTECH_OK);
    CHECK(on_screen(as_rect(fit), w, h));
    CHECK_NEAR(fit.w / fit.h, 4.0 / 3.0, 1e-4);
}

/* A menu grid in the middle region and the loader screen show every slot and every line. */
static void check_menus(float w, float h) {
    MoTechRect regions[MOTECH_UI_REGION_COUNT];
    float edge = fminf(w, h) * 0.1f;
    CHECK_EQ(motech_ui_region_layout(w, h, (MoTechInsets){edge, edge, edge, edge}, regions),
             MOTECH_OK);
    const MoTechUiRegionGrid grid = {200.0f, 80.0f, 10.0f, 3, 3};
    MoTechUiRegionSlots slots;
    CHECK_EQ(motech_ui_region_grid(regions[MOTECH_UI_REGION_CENTER], grid, &slots), MOTECH_OK);
    CHECK(slots.columns >= 3 && slots.rows >= 3);
    CHECK_NEAR(slots.first.w / slots.first.h, 200.0 / 80.0, 1e-4);
    for (int i = 0; i < slots.columns * slots.rows; i++) {
        MoTechRect slot;
        CHECK_EQ(motech_ui_region_slot(&slots, i % slots.columns, i / slots.columns, &slot),
                 MOTECH_OK);
        CHECK(on_screen(slot, w, h));
    }
    MoTechRomScreen rom;
    CHECK_EQ(motech_rom_screen_layout(&TEST_CATALOG, w, h, &rom), MOTECH_OK);
    CHECK(on_screen(rom.cursor, w, h));
    for (size_t i = 0; i < MOTECH_ROM_SCREEN_LINES; i++) {
        float width = 0.0f;
        CHECK_EQ(motech_font_measure(rom.lines[i].text, rom.lines[i].size, &width), MOTECH_OK);
        CHECK(rom.lines[i].x + width <= w * (1.0f + SLACK));
        CHECK(rom.lines[i].baseline_y > 0.0f && rom.lines[i].baseline_y < h);
    }
}

static void check_touch(float w, float h) {
    MoTechViewportOrientation orientation = MOTECH_VIEWPORT_LANDSCAPE;
    CHECK_EQ(motech_viewport_orientation(w, h, &orientation), MOTECH_OK);
    MoTechTouchLayout touch;
    CHECK_EQ(motech_touch_layout(w, h, orientation, &touch), MOTECH_OK);
    CHECK(on_screen(as_rect(touch.stick), w, h));
    CHECK(on_screen(as_rect(touch.look), w, h));
    for (size_t i = 0; i < MOTECH_TOUCH_BUTTONS; i++) {
        CHECK(on_screen(as_rect(touch.buttons[i]), w, h));
    }
}

/* A square facing the camera, its half side given, at a depth and of one plain color. */
static void square(MoTechSceneVertex *out, float half, float z, MoTechVec3 color) {
    static const float corner[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
    for (size_t i = 0; i < 6; i++) {
        out[i] = (MoTechSceneVertex){.position = {corner[i][0] * half, corner[i][1] * half, z},
                                     .normal = {0, 0, 1},
                                     .color = {color.x, color.y, color.z, 1.0f}};
    }
}

static MoTechSceneMesh mesh_of(const MoTechSceneVertex *vertices) {
    MoTechSceneMesh mesh = {.vertices = vertices, .vertex_count = 6};
    mesh.material = motech_material_default();
    mesh.material.flags = MOTECH_SURFACE_UNLIT | MOTECH_SURFACE_DOUBLE_SIDED;
    return mesh;
}

/* The box of the pixels of one color. */
typedef struct Box {
    uint32_t x0, y0, x1, y1, count;
} Box;

static void grow(Box *b, uint32_t x, uint32_t y) {
    if (b->count == 0) {
        *b = (Box){x, y, x, y, 0};
    }
    b->x0 = x < b->x0 ? x : b->x0;
    b->y0 = y < b->y0 ? y : b->y0;
    b->x1 = x > b->x1 ? x : b->x1;
    b->y1 = y > b->y1 ? y : b->y1;
    b->count++;
}

/* The world has no gap at any shape and a square of the world stays square on the screen. */
static void check_world(const MoTechSceneApi *api, uint32_t w, uint32_t h) {
    static MoTechSceneVertex wall[6];
    static MoTechSceneVertex mark[6];
    square(wall, 100.0f, -2.0f, motech_vec3(1, 1, 1));
    square(mark, 0.1f, -1.0f, motech_vec3(0, 1, 0));
    const MoTechSceneMesh meshes[2] = {mesh_of(wall), mesh_of(mark)};
    const MoTechSceneGeometry geometry = {meshes, 2};
    const MoTechSceneCamera camera = {{0, 0, 0}, {0, 0, -1}, {0, 1, 0}, 1.0f, 0.1f, 10.0f};
    const MoTechSceneEnvironment red = {{0, 0, 0}, {1, 0, 0}};
    CHECK_EQ(api->set_geometry(api->self, &geometry), MOTECH_OK);
    CHECK_EQ(api->begin_scene(api->self, w, h), MOTECH_OK);
    CHECK_EQ(api->set_camera(api->self, &camera), MOTECH_OK);
    CHECK_EQ(api->set_environment(api->self, &red), MOTECH_OK);
    CHECK_EQ(api->end_scene(api->self), MOTECH_OK);
    uint32_t rw = 0;
    uint32_t rh = 0;
    CHECK_EQ(api->readback_rgba(api->self, g_rgba, sizeof(g_rgba), &rw, &rh), MOTECH_OK);
    Box green = {0};
    uint32_t gaps = 0;
    for (uint32_t i = 0; i < w * h; i++) {
        const uint8_t *p = g_rgba + (size_t)i * 4;
        gaps += p[1] != 255 ? 1u : 0u;
        if (p[0] == 0 && p[1] == 255) {
            grow(&green, i % w, i / w);
        }
    }
    CHECK_EQ(gaps, 0u);
    CHECK(green.count > 0);
    CHECK_NEAR(green.x1 - green.x0, green.y1 - green.y0, 1.0);
}

static void captured_done(void *user, int status) {
    *(int *)user = status;
}

/* A square of the overlay stays square when the design width follows the shape of the screen. */
static void check_overlay(MoTechGpuSoft *soft, uint32_t w, uint32_t h) {
    const MoTechGpuApi *api = motech_gpu_soft_api(soft);
    float design = 0.0f;
    CHECK_EQ(motech_viewport_width_for(1000.0f, (float)w / (float)h, &design), MOTECH_OK);
    const MoTechGpuOverlayQuad quad = {40, 40, 150, 150, 0, 0, 1, 1, {1, 1, 1, 1}};
    const MoTechGpuOverlayRun run = {.quads = &quad, .quad_count = 1};
    int status = -1;
    const MoTechGpuReadback capture = {
        0, {0, 0, (int32_t)w, (int32_t)h}, g_captured, (size_t)w * h, captured_done, &status};
    const MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                                .dest = {0, 0, (int32_t)w, (int32_t)h},
                                .brightness = 1.0f,
                                .design_width = (int32_t)lroundf(design),
                                .design_height = 1000,
                                .overlay = &run,
                                .overlay_count = 1,
                                .capture = &capture};
    CHECK_EQ(motech_gpu_soft_set_output(soft, (int32_t)w, (int32_t)h), MOTECH_OK);
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(status, MOTECH_OK);
    Box white = {0};
    for (uint32_t i = 0; i < w * h; i++) {
        if (g_captured[i] == 0xffffffffu) {
            grow(&white, i % w, i / w);
        }
    }
    CHECK(white.count > 0);
    CHECK_NEAR(white.x1 - white.x0, white.y1 - white.y0, 1.0);
}

int main(void) {
    test_begin();
    MoTechSoftScene *scene = motech_soft_scene_create();
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    CHECK(scene != nullptr && soft != nullptr);
    for (size_t i = 0; i < sizeof(SCREENS) / sizeof(SCREENS[0]); i++) {
        float w = (float)SCREENS[i].width;
        float h = (float)SCREENS[i].height;
        check_hud(w, h);
        check_menus(w, h);
        check_touch(w, h);
        const MoTechViewportSize full = {SCREENS[i].width, SCREENS[i].height};
        const MoTechViewportLimit limit = {PICTURE_SIDE, PICTURE_PIXELS};
        MoTechViewportSize picture = {0, 0};
        CHECK_EQ(motech_viewport_clamp(full, limit, &picture), MOTECH_OK);
        check_world(motech_soft_scene_api(scene), picture.width, picture.height);
        check_overlay(soft, picture.width, picture.height);
    }
    motech_soft_scene_destroy(scene);
    motech_gpu_soft_destroy(soft);
    return test_finish();
}

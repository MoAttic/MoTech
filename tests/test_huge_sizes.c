#include <stdint.h>

#include "check.h"
#include "motech/gpu.h"
#include "motech/render.h"
#include "motech/scene.h"
#include "motech/viewport.h"
#include "weird.h"

/*
 * Surfaces 100000 pixels wide on fake displays. The argument names the part. Every part draws the
 * far end of its rows, so a stride or a size that wrapped would show, and the clamp scales what a
 * device cannot take.
 */

constexpr uint32_t WIDE = 100000;
constexpr uint32_t GPU_SIDE = 16384;
constexpr uint64_t BUDGET = MOTECH_RENDER_MAX_PIXELS;

static uint8_t g_rgba[(size_t)WIDE * 2 * 4];

static MoTechViewportSize clamped(uint32_t w, uint32_t h, uint32_t side, uint64_t pixels) {
    MoTechViewportSize out = {0, 0};
    CHECK_EQ(motech_viewport_clamp((MoTechViewportSize){w, h}, (MoTechViewportLimit){side, pixels},
                                   &out),
             MOTECH_OK);
    return out;
}

static void check_clamped(uint32_t w, uint32_t h, uint32_t side, uint64_t pixels) {
    MoTechViewportSize out = clamped(w, h, side, pixels);
    uint32_t cw = out.width;
    uint32_t ch = out.height;
    CHECK(cw >= 1 && ch >= 1 && cw <= w && ch <= h && cw <= side && ch <= side);
    CHECK((uint64_t)cw * ch <= pixels);
    bool fits = w <= side && h <= side && (uint64_t)w * h <= pixels;
    CHECK(!fits || (cw == w && ch == h));
    /* the shape holds: the cross products differ by no more than the rounding of one side */
    if (cw > 1 && ch > 1) {
        double cross = (double)cw * (double)h - (double)ch * (double)w;
        CHECK(fabs(cross) <= (double)(w > h ? w : h));
    }
}

static void test_clamp(void) {
    MoTechViewportSize s = clamped(WIDE, 56250, GPU_SIDE, BUDGET);
    CHECK(s.width == GPU_SIDE && s.height == 9216);
    s = clamped(WIDE, 1, GPU_SIDE, BUDGET);
    CHECK(s.width == GPU_SIDE && s.height == 1);
    s = clamped(WIDE, WIDE, WIDE, BUDGET);
    CHECK(s.width == 16384 && s.height == 16384);
    check_clamped(WIDE, 56250, MOTECH_RENDER_MAX_DIMENSION, BUDGET);
    check_clamped(UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT64_MAX);
    check_clamped(UINT32_MAX, UINT32_MAX, UINT32_MAX, BUDGET);
    check_clamped(1, UINT32_MAX, GPU_SIDE, BUDGET);
    check_clamped(UINT32_MAX, 1, UINT32_MAX, 7);
    check_clamped(UINT32_MAX, 2, UINT32_MAX, UINT64_MAX - 1);
    check_clamped(WIDE, 3, WIDE, 1);
    for (unsigned i = 0; i < 2000; i++) {
        uint64_t m = weird_mix(i);
        uint64_t n = weird_mix(i + 5000);
        check_clamped(1 + (uint32_t)(m % WIDE), 1 + (uint32_t)((m >> 32) % WIDE),
                      1 + (uint32_t)(n % WIDE), 1 + (n >> 20));
    }
    const MoTechViewportSize one = {1, 1};
    const MoTechViewportLimit any = {1, 1};
    CHECK_EQ(motech_viewport_clamp((MoTechViewportSize){0, 1}, any, &s), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_clamp(one, (MoTechViewportLimit){0, 1}, &s), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_clamp(one, (MoTechViewportLimit){1, 0}, &s), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_clamp(one, any, nullptr), MOTECH_ERR_INVALID);
}

static bool is_rgb(uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b) {
    const uint8_t *p = g_rgba + ((size_t)y * WIDE + x) * 4;
    return p[0] == r && p[1] == g && p[2] == b;
}

static void test_frame(void) {
    MoTechSoftRenderer *soft = motech_soft_renderer_create();
    CHECK(soft != nullptr);
    const MoTechRendererApi *api = motech_soft_renderer_api(soft);
    /* both sides are in range and the pixels are past the budget: refused, nothing allocated */
    CHECK_EQ(api->begin_frame(api->self, WIDE, 56250), MOTECH_ERR_INVALID);
    CHECK_EQ(api->begin_frame(api->self, WIDE, 2), MOTECH_OK);
    CHECK_EQ(api->clear(api->self, (MoTechColor){0, 0, 255, 255}), MOTECH_OK);
    const MoTechQuad quad = {.dst = {(float)WIDE - 10.0f, 0, 10, 1}, .color = {255, 0, 0, 255}};
    CHECK_EQ(api->draw_quad(api->self, &quad), MOTECH_OK);
    static const MoTechColor green = {0, 255, 0, 255};
    const MoTechVertex tri[3] = {
        {(float)WIDE - 8.0f, 1, green}, {(float)WIDE, 1, green}, {(float)WIDE, 2, green}};
    const MoTechMesh mesh = {tri, 3, nullptr, 0};
    CHECK_EQ(api->draw_mesh(api->self, &mesh), MOTECH_OK);
    CHECK_EQ(api->end_frame(api->self), MOTECH_OK);
    uint32_t w = 0;
    uint32_t h = 0;
    CHECK_EQ(api->readback_rgba(api->self, g_rgba, sizeof(g_rgba), &w, &h), MOTECH_OK);
    CHECK(w == WIDE && h == 2);
    CHECK(is_rgb(WIDE - 11, 0, 0, 0, 255));
    CHECK(is_rgb(WIDE - 10, 0, 255, 0, 0));
    CHECK(is_rgb(WIDE - 1, 0, 255, 0, 0));
    CHECK(is_rgb(WIDE - 1, 1, 0, 255, 0));
    CHECK(is_rgb(0, 1, 0, 0, 255));
    motech_soft_renderer_destroy(soft);
}

static void test_scene(void) {
    static const float corner[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
    MoTechSceneVertex wall[6];
    for (size_t i = 0; i < 6; i++) {
        wall[i] =
            (MoTechSceneVertex){.position = {corner[i][0] * 1.0e6f, corner[i][1] * 100.0f, -2.0f},
                                .normal = {0, 0, 1},
                                .color = {1, 1, 1, 1}};
    }
    MoTechSceneMesh mesh = {.vertices = wall, .vertex_count = 6};
    mesh.material = motech_material_default();
    mesh.material.flags = MOTECH_SURFACE_UNLIT | MOTECH_SURFACE_DOUBLE_SIDED;
    const MoTechSceneGeometry geometry = {&mesh, 1};
    const MoTechSceneCamera camera = {{0, 0, 0}, {0, 0, -1}, {0, 1, 0}, 1.0f, 0.1f, 10.0f};
    const MoTechSceneEnvironment red = {{0, 0, 0}, {1, 0, 0}};
    MoTechSoftScene *soft = motech_soft_scene_create();
    CHECK(soft != nullptr);
    const MoTechSceneApi *api = motech_soft_scene_api(soft);
    CHECK_EQ(api->set_geometry(api->self, &geometry), MOTECH_OK);
    CHECK_EQ(api->begin_scene(api->self, WIDE, WIDE), MOTECH_ERR_INVALID);
    CHECK_EQ(api->begin_scene(api->self, WIDE, 1), MOTECH_OK);
    CHECK_EQ(api->set_camera(api->self, &camera), MOTECH_OK);
    CHECK_EQ(api->set_environment(api->self, &red), MOTECH_OK);
    CHECK_EQ(api->end_scene(api->self), MOTECH_OK);
    uint32_t w = 0;
    uint32_t h = 0;
    CHECK_EQ(api->readback_rgba(api->self, g_rgba, sizeof(g_rgba), &w, &h), MOTECH_OK);
    uint32_t gaps = 0;
    for (uint32_t x = 0; x < WIDE; x++) {
        gaps += is_rgb(x, 0, 255, 255, 255) ? 0u : 1u;
    }
    CHECK_EQ(gaps, 0u);
    motech_soft_scene_destroy(soft);
}

static void shown_done(void *user, int status) {
    *(int *)user = status;
}

/* A grid stretched over a 100000 wide target is shown, and the far end of each row is read. */
static void test_gpu(void) {
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    CHECK(soft != nullptr);
    const MoTechGpuApi *api = motech_gpu_soft_api(soft);
    static const uint32_t grid[4] = {0xff0000ffu, 0xff00ff00u, 0xffff0000u, 0xffffffffu};
    const MoTechGpuCommand commands[2] = {
        {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {1, (int32_t)WIDE, 2, 0}},
        {.kind = MOTECH_GPU_UPLOAD_TARGET,
         .as.upload = {.name = 1,
                       .rect = {0, 0, (int32_t)WIDE, 2},
                       .grid_width = 4,
                       .grid_height = 1,
                       .pixels = grid,
                       .pixel_count = 4}}};
    const MoTechGpuList list = {
        .table = MOTECH_TABLE_HEADER(MoTechGpuList), .commands = commands, .command_count = 2};
    CHECK_EQ(api->replay(api->self, &list), MOTECH_OK);
    uint32_t pixels[8] = {0};
    int status = -1;
    const MoTechGpuReadback capture = {0,      {(int32_t)WIDE - 4, 0, 4, 2}, pixels, 8, shown_done,
                                       &status};
    const MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                                .target = 1,
                                .source = {0, 0, (int32_t)WIDE, 2},
                                .dest = {0, 0, (int32_t)WIDE, 2},
                                .brightness = 1.0f,
                                .capture = &capture};
    CHECK_EQ(motech_gpu_soft_set_output(soft, (int32_t)WIDE, 2), MOTECH_OK);
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(status, MOTECH_OK);
    for (size_t i = 0; i < 8; i++) {
        CHECK_EQ(pixels[i], grid[3]);
    }
    motech_gpu_soft_destroy(soft);
}

int main(int argc, char **argv) {
    test_begin();
    static const struct {
        const char *name;
        void (*run)(void);
    } parts[] = {
        {"clamp", test_clamp}, {"frame", test_frame}, {"scene", test_scene}, {"gpu", test_gpu}};
    size_t ran = 0;
    for (size_t i = 0; argc == 2 && i < sizeof(parts) / sizeof(parts[0]); i++) {
        if (strcmp(argv[1], parts[i].name) == 0) {
            parts[i].run();
            ran++;
        }
    }
    CHECK_EQ(ran, 1u);
    return test_finish();
}

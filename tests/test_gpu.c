#include <float.h>
#include <math.h>

#include "check.h"
#include "motech/gpu.h"
#include "motech/plugin.h"
#include "weird.h"

/* The parts of the GPU module that the conformance checks do not reach. */

static MoTechGpuSoft *g_soft;
static const MoTechGpuApi *g_api;
static int g_calls;
static int g_status;

static void done(void *user, int status) {
    (void)user;
    g_calls++;
    g_status = status;
}

static int replay(const MoTechGpuCommand *commands, size_t count) {
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), commands, count, nullptr, 0};
    return g_api->replay(g_api->self, &list);
}

static MoTechGpuCommand create(uint32_t name, int32_t width, int32_t height) {
    MoTechGpuCommand c = {.kind = MOTECH_GPU_CREATE_TARGET};
    c.as.target = (MoTechGpuTargetCommand){name, width, height, 1};
    return c;
}

static void test_table(void) {
    CHECK_EQ(motech_gpu_api_check(g_api), MOTECH_OK);
    CHECK_EQ(motech_gpu_api_check(nullptr), MOTECH_ERR_INVALID);
    MoTechGpuApi broken = *g_api;
    broken.forget = nullptr;
    CHECK_EQ(motech_gpu_api_check(&broken), MOTECH_ERR_CONTRACT);
    broken = *g_api;
    broken.table.struct_size--;
    CHECK_EQ(motech_gpu_api_check(&broken), MOTECH_ERR_CONTRACT);
    broken.table.abi_version = 0;
    CHECK_EQ(motech_gpu_api_check(&broken), MOTECH_ERR_VERSION);

    /* a device registers under its own kind */
    CHECK_STR(motech_plugin_kind_name(MOTECH_PLUGIN_GPU), "gpu");
    MoTechPluginRegistry *registry = motech_plugin_registry_create();
    MoTechPluginInfo info = {MOTECH_TABLE_HEADER(MoTechPluginInfo), MOTECH_PLUGIN_GPU,
                             (uint32_t)sizeof(MoTechGpuApi), "soft", g_api};
    CHECK_EQ(motech_plugin_register(registry, &info), MOTECH_OK);
    const MoTechPluginInfo *found = motech_plugin_find(registry, MOTECH_PLUGIN_GPU);
    CHECK(found && found->api == g_api);
    motech_plugin_registry_destroy(registry);
}

static void test_soft_lifecycle(void) {
    uint64_t ns = 0;
    CHECK(motech_gpu_soft_api(nullptr) == nullptr);
    motech_gpu_soft_destroy(nullptr);
    CHECK_EQ(motech_gpu_soft_set_output(nullptr, 1, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gpu_soft_set_output(g_soft, 0, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->gpu_time(g_api->self, &ns), MOTECH_ERR_UNSUPPORTED);
    CHECK_EQ(g_api->gpu_time(g_api->self, nullptr), MOTECH_ERR_INVALID);
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow)};
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_ERR_INVALID); /* no output size yet */
    CHECK(strstr(g_api->error(g_api->self), "output") != nullptr);
    CHECK_EQ(motech_gpu_soft_set_output(g_soft, 8, 8), MOTECH_OK);
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_OK);
}

/* A surface past the memory of any machine is refused and leaves no name behind. */
static void test_no_memory(void) {
    MoTechGpuCommand big = create(1, INT32_MAX, INT32_MAX);
    CHECK_EQ(replay(&big, 1), MOTECH_ERR_NOMEM);
    CHECK_STR(g_api->error(g_api->self), "create target at index 0: no memory for the pixels");
    MoTechGpuCommand small = create(1, 2, 2);
    CHECK_EQ(replay(&small, 1), MOTECH_OK);
    big.kind = MOTECH_GPU_RESIZE_TARGET;
    CHECK_EQ(replay(&big, 1), MOTECH_ERR_NOMEM);
    /* the refused resize left the old target alone */
    uint32_t pixels[4] = {1, 1, 1, 1};
    MoTechGpuCommand read = {.kind = MOTECH_GPU_READBACK};
    read.as.readback = (MoTechGpuReadback){1, {0, 0, 2, 2}, pixels, 4, done, nullptr};
    CHECK_EQ(replay(&read, 1), MOTECH_OK);
    CHECK_EQ(g_calls, 1);
    CHECK_EQ(g_status, MOTECH_OK);
    CHECK_EQ(pixels[3], 0u);
}

/* Many names in any order are found again, and forget frees them all. */
static void test_names(void) {
    constexpr uint32_t count = 97;
    constexpr uint32_t stride = 31;
    g_api->forget(g_api->self);
    for (uint32_t i = 0; i < count; i++) {
        MoTechGpuCommand c = create(i * stride % count + 1, (int32_t)i + 1, 1);
        CHECK_EQ(replay(&c, 1), MOTECH_OK);
    }
    for (uint32_t i = 0; i < count; i += 2) {
        MoTechGpuCommand c = {.kind = MOTECH_GPU_DESTROY_TARGET};
        c.as.target.target = i + 1;
        CHECK_EQ(replay(&c, 1), MOTECH_OK);
        CHECK_EQ(replay(&c, 1), MOTECH_ERR_NOT_FOUND);
    }
    for (uint32_t i = 1; i < count; i += 2) {
        MoTechGpuCommand c = create(i + 1, 1, 1);
        CHECK_EQ(replay(&c, 1), MOTECH_ERR_EXISTS);
    }
    g_api->forget(g_api->self);
    MoTechGpuCommand c = create(2, 1, 1);
    CHECK_EQ(replay(&c, 1), MOTECH_OK);
}

/* Shows one quad of a run over black on an output of one pixel and gives the red of that pixel. */
static int show_run(const MoTechGpuOverlayRun *run, uint32_t *red) {
    uint32_t pixel = 0;
    MoTechGpuReadback capture = {0, {0, 0, 1, 1}, &pixel, 1, done, nullptr};
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                          .dest = {0, 0, 1, 1},
                          .design_width = 1,
                          .design_height = 1,
                          .overlay = run,
                          .overlay_count = 1,
                          .capture = &capture};
    int rc = g_api->show(g_api->self, &show);
    *red = pixel & 0xffu;
    return rc;
}

/* The refused spreads, and the field of a quad that shows a single point of its texture. */
static void test_field(void) {
    static const float refused[] = {-1.0f, -FLT_MIN, NAN, INFINITY, -INFINITY};
    /* the rgb of a field is not read, and the last texel lies inside of the glyph */
    static const uint32_t texels[2] = {0x7f000000u, 0x81000000u};
    MoTechGpuOverlayQuad q = {0.0f, 0.0f, 1.0f, 1.0f, 0.25f, 0.5f, 0.25f, 0.5f, {1, 1, 1, 1}};
    MoTechGpuOverlayRun run = {.key = 1,
                               .texture_width = 2,
                               .texture_height = 1,
                               .texels = texels,
                               .quads = &q,
                               .quad_count = 1};
    uint32_t red = 0;
    CHECK_EQ(motech_gpu_soft_set_output(g_soft, 1, 1), MOTECH_OK);
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        run.field_spread = refused[i];
        CHECK_EQ(show_run(&run, &red), MOTECH_ERR_INVALID);
        CHECK(strstr(g_api->error(g_api->self), "field spread") != nullptr);
    }
    /* the refused shows left the key new */
    run.field_spread = 1.0f;
    run.texels = nullptr;
    CHECK_EQ(show_run(&run, &red), MOTECH_ERR_INVALID);
    run.texels = texels;
    CHECK_EQ(show_run(&run, &red), MOTECH_OK);
    CHECK_EQ(red, 0u);
    q.u0 = q.u1 = 0.75f;
    CHECK_EQ(show_run(&run, &red), MOTECH_OK);
    CHECK_EQ(red, 255u);
    run.field_spread = FLT_MAX;
    CHECK_EQ(show_run(&run, &red), MOTECH_OK);
    CHECK_EQ(red, 255u);
    /* a field needs a texture, and a run without either is a plain quad */
    run.key = 0;
    CHECK_EQ(show_run(&run, &red), MOTECH_ERR_INVALID);
    CHECK(strstr(g_api->error(g_api->self), "no texture") != nullptr);
    run.quad_count = 0;
    CHECK_EQ(show_run(&run, &red), MOTECH_ERR_INVALID);
    run.quad_count = 1;
    run.field_spread = 0.0f;
    CHECK_EQ(show_run(&run, &red), MOTECH_OK);
    CHECK_EQ(red, 255u);
}

constexpr int32_t BLOCK = 8;
constexpr size_t BLOCK_PIXELS = 64; /* BLOCK by BLOCK */
constexpr uint32_t RED = 0xff0000ffu;

/* A draw of one constant red triangle that covers a target of the given sides. */
static void red_triangle(MoTechGpuVertex v[3], int32_t width, int32_t height) {
    const float corners[3][2] = {
        {0.0f, 0.0f}, {2.0f * (float)width, 0.0f}, {0.0f, 2.0f * (float)height}};
    for (size_t i = 0; i < 3; i++) {
        v[i] = (MoTechGpuVertex){
            .x = corners[i][0], .y = corners[i][1], .w = 1, .q = 1, .r = 1, .a = 1, .fog = 1};
    }
}

static int draw_red(uint32_t target, const MoTechGpuVertex v[3], MoTechGpuRect scissor) {
    MoTechGpuDraw draw = {.pipeline = {.one = 1.0f, .color_mask = 0xf, .scissor = scissor},
                          .vertex_count = 3};
    MoTechGpuCommand pass = {.kind = MOTECH_GPU_PASS};
    pass.as.pass = (MoTechGpuPassCommand){.color = target, .draws = &draw, .draw_count = 1};
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), &pass, 1, v, 3};
    return g_api->replay(g_api->self, &list);
}

static int read_block(uint32_t target, MoTechGpuRect rect, uint32_t *pixels, size_t count) {
    MoTechGpuCommand read = {.kind = MOTECH_GPU_READBACK};
    read.as.readback = (MoTechGpuReadback){target, rect, pixels, count, done, nullptr};
    return replay(&read, 1);
}

/* Draws into the far corner of a target of a weird size and shows it on the largest output. */
static void check_far_corner(uint32_t name, int32_t width, int32_t height) {
    MoTechGpuCommand make = create(name, width, height);
    CHECK_EQ(replay(&make, 1), MOTECH_OK);
    const MoTechGpuRect corner = {width - BLOCK, height - BLOCK, BLOCK, BLOCK};
    MoTechGpuVertex v[3];
    red_triangle(v, width, height);
    CHECK_EQ(draw_red(name, v, corner), MOTECH_OK);
    uint32_t pixels[BLOCK_PIXELS] = {0};
    CHECK_EQ(read_block(name, corner, pixels, BLOCK_PIXELS), MOTECH_OK);
    for (size_t i = 0; i < BLOCK_PIXELS; i++) {
        CHECK_EQ(pixels[i], RED);
    }
    /* the pixel before the scissor is untouched */
    CHECK_EQ(read_block(name, (MoTechGpuRect){corner.x - 1, corner.y, 1, 1}, pixels, 1), MOTECH_OK);
    CHECK_EQ(pixels[0], 0u);

    const int32_t out_w = (int32_t)WEIRD_MAX_W;
    const int32_t out_h = (int32_t)WEIRD_MAX_H;
    CHECK_EQ(motech_gpu_soft_set_output(g_soft, out_w, out_h), MOTECH_OK);
    uint32_t shown[4] = {0};
    MoTechGpuReadback capture = {0, {out_w - 2, out_h - 2, 2, 2}, shown, 4, done, nullptr};
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                          .target = name,
                          .source = {0, 0, width, height},
                          .dest = {0, 0, out_w, out_h},
                          .brightness = 1.0f,
                          .capture = &capture};
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_OK);
    for (size_t i = 0; i < 4; i++) {
        CHECK_EQ(shown[i], RED);
    }
}

static void test_weird_sizes(void) {
    g_api->forget(g_api->self);
    for (unsigned i = 1; i < WEIRD_SURFACES; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
        check_far_corner(i, (int32_t)w, (int32_t)h);
    }
    g_api->forget(g_api->self);
}

/* Rectangles whose sums pass 32 bits are refused, and the readback still wakes its owner. */
static void test_hostile_rects(void) {
    static const MoTechGpuRect hostile[] = {{INT32_MAX, 0, INT32_MAX, 1},
                                            {0, INT32_MAX, 1, INT32_MAX},
                                            {INT32_MIN, INT32_MIN, 1, 1},
                                            {1, 1, INT32_MAX, INT32_MAX},
                                            {0, 0, INT32_MIN, 1}};
    g_api->forget(g_api->self);
    MoTechGpuCommand make = create(1, BLOCK, BLOCK);
    CHECK_EQ(replay(&make, 1), MOTECH_OK);
    uint32_t pixel = 0;
    for (size_t i = 0; i < sizeof hostile / sizeof hostile[0]; i++) {
        MoTechGpuCommand up = {.kind = MOTECH_GPU_UPLOAD_TARGET};
        up.as.upload = (MoTechGpuUploadCommand){.name = 1,
                                                .rect = hostile[i],
                                                .grid_width = 1,
                                                .grid_height = 1,
                                                .pixels = &pixel,
                                                .pixel_count = 1};
        CHECK_EQ(replay(&up, 1), MOTECH_ERR_INVALID);
        g_calls = 0;
        CHECK_EQ(read_block(1, hostile[i], &pixel, 1), MOTECH_ERR_INVALID);
        CHECK_EQ(g_calls, 1);
        CHECK_EQ(g_status, MOTECH_ERR_INVALID);
    }

    MoTechGpuVertex v[3];
    red_triangle(v, BLOCK, BLOCK);
    /* a scissor that ends before the target draws nothing, and one around it draws all */
    CHECK_EQ(draw_red(1, v, (MoTechGpuRect){INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX}),
             MOTECH_OK);
    CHECK_EQ(draw_red(1, v, (MoTechGpuRect){INT32_MAX, INT32_MAX, INT32_MAX, INT32_MAX}),
             MOTECH_OK);
    CHECK_EQ(read_block(1, (MoTechGpuRect){0, 0, 1, 1}, &pixel, 1), MOTECH_OK);
    CHECK_EQ(pixel, 0u);
    CHECK_EQ(draw_red(1, v, (MoTechGpuRect){-BLOCK, -BLOCK, INT32_MAX, INT32_MAX}), MOTECH_OK);
    CHECK_EQ(read_block(1, (MoTechGpuRect){0, 0, 1, 1}, &pixel, 1), MOTECH_OK);
    CHECK_EQ(pixel, RED);
}

/* Vertices that are not finite are refused and the largest finite ones draw without harm. */
static void test_hostile_vertices(void) {
    static const float refused[] = {NAN, INFINITY, -INFINITY};
    MoTechGpuVertex v[3];
    const MoTechGpuRect whole = {0, 0, 0, 0};
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        red_triangle(v, BLOCK, BLOCK);
        v[1].s = refused[i];
        CHECK_EQ(draw_red(1, v, whole), MOTECH_ERR_INVALID);
    }
    red_triangle(v, BLOCK, BLOCK);
    v[2].w = 0.0f;
    CHECK_EQ(draw_red(1, v, whole), MOTECH_ERR_INVALID);
    red_triangle(v, BLOCK, BLOCK);
    v[0].x = v[0].y = -FLT_MAX;
    v[1].x = FLT_MAX;
    v[2].y = FLT_MAX;
    CHECK_EQ(draw_red(1, v, whole), MOTECH_OK);
}

static void test_null(void) {
    uint64_t ns = 0;
    MoTechGpuLimits limits = {.table = MOTECH_TABLE_HEADER(MoTechGpuLimits)};
    CHECK_EQ(g_api->replay(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->replay(g_api->self, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->show(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->show(g_api->self, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->limits(g_api->self, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->limits(nullptr, &limits), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->gpu_time(nullptr, &ns), MOTECH_ERR_INVALID);
    g_api->forget(nullptr);
    CHECK_STR(g_api->error(nullptr), "");
}

int main(void) {
    test_begin();
    g_soft = motech_gpu_soft_create();
    CHECK(g_soft != nullptr);
    g_api = motech_gpu_soft_api(g_soft);
    test_table();
    test_soft_lifecycle();
    test_no_memory();
    test_names();
    test_field();
    test_weird_sizes();
    test_hostile_rects();
    test_hostile_vertices();
    test_null();
    motech_gpu_soft_destroy(g_soft);
    return test_finish();
}

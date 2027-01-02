#include <float.h>
#include <math.h>

#include "check.h"
#include "gpu_cases.h"
#include "motech/gpu.h"
#include "motech/gpu_backend.h"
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

/* The top left of the upright picture lands on the corner of the output that the turn puts it in,
 * and turns past a full circle are refused. */
static void test_turned_show(void) {
    static const size_t corner[4] = {0, 3, 7, 4}; /* in an output of 4 by 2 */
    const MoTechGpuOverlayQuad quad = {
        0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, {1.0f, 0.0f, 0.0f, 1.0f}};
    const MoTechGpuOverlayRun run = {.quads = &quad, .quad_count = 1};
    uint32_t pixels[8] = {0};
    const MoTechGpuReadback capture = {0, {0, 0, 4, 2}, pixels, 8, done, nullptr};
    CHECK_EQ(motech_gpu_soft_set_output(g_soft, 4, 2), MOTECH_OK);
    for (uint32_t turns = 0; turns < 4; turns++) {
        int32_t width = turns % 2 ? 2 : 4;
        int32_t height = turns % 2 ? 4 : 2;
        const MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                                    .dest = {0, 0, width, height},
                                    .turns = turns,
                                    .design_width = width,
                                    .design_height = height,
                                    .overlay = &run,
                                    .overlay_count = 1,
                                    .capture = &capture};
        CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_OK);
        for (size_t i = 0; i < 8; i++) {
            CHECK_EQ(pixels[i], i == corner[turns] ? 0xff0000ffu : 0xff000000u);
        }
    }
    const MoTechGpuShow refused = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow), .turns = 4};
    CHECK_EQ(g_api->show(g_api->self, &refused), MOTECH_ERR_INVALID);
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

/* A zeroed blend and repeat draw as before, and a triangle joins the quads of a run. */
static void test_blend_and_repeat(void) {
    static const uint32_t texels[2] = {0xff000000u, 0xff0000ffu}; /* black, then red */
    static const uint32_t indices[3] = {0, 1, 2};
    /* one pixel, whose center reads u 1.25 */
    MoTechGpuOverlayQuad q = {0.0f, 0.0f, 1.0f, 1.0f, 1.25f, 0.5f, 1.25f, 0.5f, {1, 1, 1, 1}};
    MoTechGpuOverlayRun run = {.key = 2,
                               .texture_width = 2,
                               .texture_height = 1,
                               .texels = texels,
                               .quads = &q,
                               .quad_count = 1};
    uint32_t red = 0;
    CHECK_EQ(show_run(&run, &red), MOTECH_OK);
    CHECK_EQ(red, 255u); /* clamped to the last texel */
    run.repeat = 1;
    CHECK_EQ(show_run(&run, &red), MOTECH_OK);
    CHECK_EQ(red, 0u); /* wrapped to the first */
    q.u0 = q.u1 = -0.25f;
    CHECK_EQ(show_run(&run, &red), MOTECH_OK);
    CHECK_EQ(red, 255u);
    q.u0 = q.u1 = -1.0e-12f; /* the wrap rounds up to 1, which is texel 0 again */
    CHECK_EQ(show_run(&run, &red), MOTECH_OK);
    CHECK_EQ(red, 0u);

    MoTechGpuOverlayQuad lights[2] = {{.width = 1.0f, .height = 1.0f, .color = {0.4f, 0, 0, 0.5f}},
                                      {.width = 1.0f, .height = 1.0f, .color = {0.2f, 0, 0, 1}}};
    run = (MoTechGpuOverlayRun){
        .quads = lights, .quad_count = 2, .blend = MOTECH_GPU_OVERLAY_BLEND_ADDITIVE};
    CHECK_EQ(show_run(&run, &red), MOTECH_OK);
    CHECK_EQ(red, 102u); /* 0.4 * 0.5 + 0.2 */
    run.blend = MOTECH_GPU_OVERLAY_BLEND_SOURCE_OVER;
    CHECK_EQ(show_run(&run, &red), MOTECH_OK);
    CHECK_EQ(red, 51u);
    run.blend = MOTECH_GPU_OVERLAY_BLEND_ADDITIVE;
    const MoTechGpuOverlayVertex v[3] = {{.x = 0.0f, .y = 0.0f, .color = {0.2f, 0, 0, 1}},
                                         {.x = 2.0f, .y = 0.0f, .color = {0.2f, 0, 0, 1}},
                                         {.x = 0.0f, .y = 2.0f, .color = {0.2f, 0, 0, 1}}};
    run.vertices = v;
    run.vertex_count = 3;
    run.indices = indices;
    run.index_count = 3;
    CHECK_EQ(show_run(&run, &red), MOTECH_OK);
    CHECK_EQ(red, 153u); /* the triangle adds its light too */
    run.quads = nullptr;
    run.quad_count = 0;
    CHECK_EQ(show_run(&run, &red), MOTECH_OK);
    CHECK_EQ(red, 51u);
}

/* The color of a mesh with a texture: nearest between texels as a quad reads it. */
static void test_mesh_texels(void) {
    static const uint32_t texels[4] = {0xff000010u, 0xff000020u, 0xff000030u, 0xff000040u};
    static const uint32_t indices[3] = {2, 1, 0}; /* the other winding */
    for (int32_t i = -8; i <= 8; i++) {
        float u = (float)i / 8.0f;
        const MoTechGpuOverlayQuad q = {0.0f, 0.0f, 1.0f, 1.0f, u, 0.5f, u, 0.5f, {1, 1, 1, 1}};
        const MoTechGpuOverlayVertex v[3] = {{0.0f, 0.0f, u, 0.5f, {1, 1, 1, 1}},
                                             {2.0f, 0.0f, u, 0.5f, {1, 1, 1, 1}},
                                             {0.0f, 2.0f, u, 0.5f, {1, 1, 1, 1}}};
        for (uint32_t look = 0; look < 4; look++) {
            MoTechGpuOverlayRun quad = {.key = 3,
                                        .texture_width = 4,
                                        .texture_height = 1,
                                        .texels = texels,
                                        .linear = look % 2,
                                        .repeat = look / 2,
                                        .quads = &q,
                                        .quad_count = 1};
            MoTechGpuOverlayRun mesh = quad;
            mesh.quads = nullptr;
            mesh.quad_count = 0;
            mesh.vertices = v;
            mesh.vertex_count = 3;
            mesh.indices = indices;
            mesh.index_count = 3;
            uint32_t want = 0;
            uint32_t got = 1;
            CHECK_EQ(show_run(&quad, &want), MOTECH_OK);
            CHECK_EQ(show_run(&mesh, &got), MOTECH_OK);
            CHECK_EQ(got, want);
        }
    }
}

/* Every broken mesh is refused with its reason, and hostile corners draw without harm. */
static void test_hostile_mesh(void) {
    static const float broken[] = {NAN, INFINITY, -INFINITY};
    uint32_t indices[3] = {0, 1, 2};
    MoTechGpuOverlayVertex v[3] = {0};
    const MoTechGpuOverlayRun good = {
        .vertices = v, .vertex_count = 3, .indices = indices, .index_count = 3};
    uint32_t red = 0;
    CHECK_EQ(show_run(&good, &red), MOTECH_OK);
    float *const fields[] = {&v[2].x,        &v[2].y,        &v[2].u,        &v[2].v,
                             &v[2].color[0], &v[2].color[1], &v[2].color[2], &v[2].color[3]};
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        for (size_t k = 0; k < sizeof broken / sizeof broken[0]; k++) {
            *fields[i] = broken[k];
            CHECK_EQ(show_run(&good, &red), MOTECH_ERR_INVALID);
            CHECK(strstr(g_api->error(g_api->self), "vertex is not finite") != nullptr);
        }
        *fields[i] = 0.0f;
    }
    indices[1] = 3;
    CHECK_EQ(show_run(&good, &red), MOTECH_ERR_INVALID);
    CHECK(strstr(g_api->error(g_api->self), "past its vertices") != nullptr);
    indices[1] = UINT32_MAX;
    CHECK_EQ(show_run(&good, &red), MOTECH_ERR_INVALID);
    indices[1] = 1;
    MoTechGpuOverlayRun run = good;
    run.index_count = 2;
    CHECK_EQ(show_run(&run, &red), MOTECH_ERR_INVALID);
    CHECK(strstr(g_api->error(g_api->self), "three for each") != nullptr);
    run = good;
    run.vertices = nullptr;
    CHECK_EQ(show_run(&run, &red), MOTECH_ERR_INVALID);
    run = good;
    run.indices = nullptr;
    CHECK_EQ(show_run(&run, &red), MOTECH_ERR_INVALID);
    run = good;
    run.blend = 2;
    CHECK_EQ(show_run(&run, &red), MOTECH_ERR_INVALID);
    CHECK(strstr(g_api->error(g_api->self), "blend") != nullptr);
    run = good;
    run.key = 1;
    run.field_spread = 1.0f;
    CHECK_EQ(show_run(&run, &red), MOTECH_ERR_INVALID);
    CHECK(strstr(g_api->error(g_api->self), "spread and triangles") != nullptr);

    static const uint32_t texel = 0xff0000ffu;
    v[0] = (MoTechGpuOverlayVertex){-FLT_MAX, -FLT_MAX, -FLT_MAX, FLT_MAX, {1, 1, 1, 1}};
    v[1] = (MoTechGpuOverlayVertex){FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MAX, {1, 1, 1, 1}};
    v[2] = (MoTechGpuOverlayVertex){0.0f, FLT_MAX, FLT_MAX, -FLT_MAX, {1, 1, 1, 1}};
    run = good;
    run.key = 4;
    run.texture_width = 1;
    run.texture_height = 1;
    run.texels = &texel;
    for (uint32_t look = 0; look < 4; look++) {
        run.linear = look % 2;
        run.repeat = look / 2;
        CHECK_EQ(show_run(&run, &red), MOTECH_OK);
        CHECK_EQ(red, 255u);
    }
}

/* A corner within half a step of a pixel center lies on it, as a driver rounds it. */
static void test_mesh_grid(void) {
    static const uint32_t indices[3] = {0, 1, 2};
    static const struct {
        float left;
        uint32_t red;
    } cases[] = {{0.5f, 255}, {0.5f + 1.0f / 1024.0f, 255}, {0.5f + 3.0f / 1024.0f, 0}};
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const MoTechGpuOverlayVertex v[3] = {
            {.x = cases[i].left, .color = {1, 1, 1, 1}},
            {.x = 4.0f, .color = {1, 1, 1, 1}},
            {.x = cases[i].left, .y = 4.0f, .color = {1, 1, 1, 1}}};
        const MoTechGpuOverlayRun run = {
            .vertices = v, .vertex_count = 3, .indices = indices, .index_count = 3};
        uint32_t red = 1;
        CHECK_EQ(show_run(&run, &red), MOTECH_OK);
        CHECK_EQ(red, cases[i].red);
    }
}

/* A mesh keeps its place in a capture far from the origin and never draws outside of dest. */
static void test_mesh_capture(void) {
    static const uint32_t indices[6] = {0, 1, 2, 2, 1, 3};
    constexpr int32_t away = 100000;
    const MoTechGpuOverlayVertex v[4] = {{.x = 0.5f, .y = 0.5f, .color = {0, 1, 0, 1}},
                                         {.x = 9.0f, .y = 0.5f, .color = {0, 1, 0, 1}},
                                         {.x = 0.5f, .y = 9.0f, .color = {0, 1, 0, 1}},
                                         {.x = 9.0f, .y = 9.0f, .color = {0, 1, 0, 1}}};
    const MoTechGpuOverlayRun run = {
        .vertices = v, .vertex_count = 4, .indices = indices, .index_count = 6};
    uint32_t shown[16] = {0};
    MoTechGpuReadback capture = {0, {away - 1, away - 1, 4, 4}, shown, 16, done, nullptr};
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                          .dest = {away, away, 2, 2},
                          .design_width = 1,
                          .design_height = 1,
                          .overlay = &run,
                          .overlay_count = 1,
                          .capture = &capture};
    CHECK_EQ(motech_gpu_soft_set_output(g_soft, away * 2, away * 2), MOTECH_OK);
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_OK);
    for (size_t i = 0; i < 16; i++) {
        CHECK_EQ(shown[i], i == 10 ? 0xff00ff00u : 0xff000000u); /* half of dest is free */
    }
    show.dest.x = -away; /* dest is off the output, so the whole capture stays black */
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_OK);
    CHECK_EQ(shown[10], 0xff000000u);
}

constexpr int32_t BLOCK = 8;
constexpr size_t BLOCK_PIXELS = 64; /* BLOCK by BLOCK */
constexpr uint32_t RED = 0xff0000ffu;
constexpr uint32_t GREEN = 0xff00ff00u;
constexpr uint32_t BLACK = 0xff000000u;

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

/* The albedo texel at s and t times the lightmap texel at u2 and v2, in one draw and again as a
 * multiply blend over the albedo. */
static void test_lightmap(void) {
    static const uint32_t albedo[2] = {0x80ff8040u, 0xff000000u};
    static const uint32_t light[2] = {0xff000000u, 0x4080ff80u};
    constexpr uint32_t product = 0x00808020u; /* blue, green and red of the two texels */
    MoTechGpuVertex v[3];
    red_triangle(v, 2, 1);
    for (size_t i = 0; i < 3; i++) {
        v[i].g = v[i].b = 1.0f;
        v[i].s = v[i].t = 0.25f;
        v[i].u2 = 0.75f;
        v[i].v2 = 0.5f;
    }
    MoTechGpuSampler nearest = {.texture = 71, .uv_scale = 1.0f};
    MoTechGpuPipeline one = {.one = 1.0f,
                             .color_mask = 0xf,
                             .textured = 1,
                             .sampler = nearest,
                             .lightmapped = 1,
                             .lightmap = nearest};
    one.sampler.texture = 70;
    one.sampler.function = MOTECH_GPU_TEX_DECAL;
    one.sampler.alpha_from_texture = 1;
    MoTechGpuDraw draws[3] = {{one, 0, 3}, {one, 0, 3}, {one, 0, 3}};
    draws[1].pipeline.lightmapped = 0;
    draws[2].pipeline.lightmapped = 0;
    draws[2].pipeline.sampler = one.lightmap;
    draws[2].pipeline.sampler.function = MOTECH_GPU_TEX_DECAL;
    draws[2].pipeline.sampler.alpha_from_texture = 1;
    draws[2].pipeline.blend = (MoTechGpuBlend){1,
                                               MOTECH_GPU_BLEND_ADD,
                                               MOTECH_GPU_FACTOR_DESTINATION_COLOR,
                                               MOTECH_GPU_FACTOR_ZERO,
                                               0.0f,
                                               1.0f};
    /* the second pass reads its texel at s and t, so those move to the light texel */
    MoTechGpuVertex all[6];
    for (size_t i = 0; i < 3; i++) {
        all[i] = all[3 + i] = v[i];
        all[3 + i].s = 0.75f;
    }
    draws[2].first_vertex = 3;
    uint32_t pixels[2] = {0};
    MoTechGpuCommand c[9] = {{.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {70, 2, 1, 0}},
                             {.kind = MOTECH_GPU_CREATE_TEXTURE, .as.texture = {70, 2, 1, 1}},
                             {.kind = MOTECH_GPU_CREATE_TEXTURE, .as.texture = {71, 2, 1, 1}},
                             {.kind = MOTECH_GPU_UPLOAD_TEXTURE},
                             {.kind = MOTECH_GPU_UPLOAD_TEXTURE},
                             {.kind = MOTECH_GPU_PASS},
                             {.kind = MOTECH_GPU_READBACK},
                             {.kind = MOTECH_GPU_PASS},
                             {.kind = MOTECH_GPU_READBACK}};
    c[3].as.upload = (MoTechGpuUploadCommand){
        .name = 70, .rect = {0, 0, 2, 1}, .pixels = albedo, .pixel_count = 2};
    c[4].as.upload = (MoTechGpuUploadCommand){
        .name = 71, .rect = {0, 0, 2, 1}, .pixels = light, .pixel_count = 2};
    c[5].as.pass = (MoTechGpuPassCommand){.color = 70, .draws = draws, .draw_count = 1};
    c[6].as.readback = (MoTechGpuReadback){70, {0, 0, 1, 1}, &pixels[0], 1, done, nullptr};
    c[7].as.pass =
        (MoTechGpuPassCommand){.color = 70, .clears_color = 1, .draws = draws + 1, .draw_count = 2};
    c[8].as.readback = (MoTechGpuReadback){70, {0, 0, 1, 1}, &pixels[1], 1, done, nullptr};
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), c, 9, all, 6};
    CHECK_EQ(g_api->replay(g_api->self, &list), MOTECH_OK);
    /* one draw keeps the alpha of the albedo, the blend pass stores that of its own fragment */
    CHECK_EQ(pixels[0], 0x80000000u | product);
    CHECK_EQ(pixels[1], 0x40000000u | product);
    MoTechGpuCommand drop[3] = {{.kind = MOTECH_GPU_DESTROY_TEXTURE, .as.texture = {.texture = 70}},
                                {.kind = MOTECH_GPU_DESTROY_TEXTURE, .as.texture = {.texture = 71}},
                                {.kind = MOTECH_GPU_DESTROY_TARGET, .as.target = {.target = 70}}};
    CHECK_EQ(replay(drop, 3), MOTECH_OK);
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
        red_triangle(v, BLOCK, BLOCK);
        v[1].u2 = refused[i];
        CHECK_EQ(draw_red(1, v, whole), MOTECH_ERR_INVALID);
        red_triangle(v, BLOCK, BLOCK);
        v[2].v2 = refused[i];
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

/* Every field of a vertex is read, at every place of a long list, and w of any size above 0 passes.
 */
static void test_every_vertex_field(void) {
    enum { FLOATS = 14, CORNERS = 99, PLACES = 5 };
    static const float refused[] = {NAN, -NAN, INFINITY, -INFINITY};
    static const float kept[] = {FLT_MAX, -FLT_MAX, FLT_TRUE_MIN, -FLT_TRUE_MIN, -0.0f};
    static const float flat[] = {0.0f, -0.0f, -FLT_TRUE_MIN, -1.0f, -FLT_MAX};
    static const float deep[] = {FLT_TRUE_MIN, FLT_MIN, 1.0f, FLT_MAX};
    static const size_t places[PLACES] = {0, 31, 32, 63, CORNERS - 1};
    MoTechGpuVertex v[CORNERS];
    for (size_t i = 0; i < CORNERS; i++) {
        v[i] = (MoTechGpuVertex){.w = 1.0f};
    }
    const MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), nullptr, 0, v, CORNERS};
    for (size_t p = 0; p < PLACES; p++) {
        const MoTechGpuVertex good = v[places[p]];
        float fields[FLOATS];
        for (size_t f = 0; f < FLOATS; f++) {
            memcpy(fields, &good, sizeof fields);
            for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
                fields[f] = refused[i];
                memcpy(&v[places[p]], fields, sizeof fields);
                CHECK_EQ(g_api->replay(g_api->self, &list), MOTECH_ERR_INVALID);
            }
            for (size_t i = 0; f != 3 && i < sizeof kept / sizeof kept[0]; i++) {
                fields[f] = kept[i];
                memcpy(&v[places[p]], fields, sizeof fields);
                CHECK_EQ(g_api->replay(g_api->self, &list), MOTECH_OK);
            }
        }
        v[places[p]] = good;
        for (size_t i = 0; i < sizeof flat / sizeof flat[0]; i++) {
            v[places[p]].w = flat[i];
            CHECK_EQ(g_api->replay(g_api->self, &list), MOTECH_ERR_INVALID);
        }
        for (size_t i = 0; i < sizeof deep / sizeof deep[0]; i++) {
            v[places[p]].w = deep[i];
            CHECK_EQ(g_api->replay(g_api->self, &list), MOTECH_OK);
        }
        v[places[p]] = good;
    }
}

/* Replays one command over three good vertices and gives its status. */
static int run_one(MoTechGpuCommand c) {
    MoTechGpuVertex v[3];
    red_triangle(v, BLOCK, BLOCK);
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), &c, 1, v, 3};
    return g_api->replay(g_api->self, &list);
}

/* Bad names, sides, kinds and levels are refused. Leaves texture 2 with four levels. */
static void test_hostile_surfaces(void) {
    g_api->forget(g_api->self);
    CHECK_EQ(run_one(create(0, 1, 1)), MOTECH_ERR_INVALID);
    CHECK_EQ(run_one(create(1, 0, 1)), MOTECH_ERR_INVALID);
    CHECK_EQ(run_one(create(1, 1, -1)), MOTECH_ERR_INVALID);
    CHECK_EQ(run_one(create(1, INT32_MIN, 1)), MOTECH_ERR_INVALID);
    MoTechGpuCommand c = create(1, 1, 1);
    c.kind = MOTECH_GPU_RESIZE_TARGET;
    CHECK_EQ(run_one(c), MOTECH_ERR_NOT_FOUND);
    c.kind = MOTECH_GPU_DESTROY_TEXTURE;
    CHECK_EQ(run_one(c), MOTECH_ERR_NOT_FOUND);
    static const uint32_t kinds[] = {0, MOTECH_GPU_SHOW_DEPTH + 1, UINT32_MAX};
    for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        c.kind = kinds[i];
        CHECK_EQ(run_one(c), MOTECH_ERR_INVALID);
        CHECK(strstr(g_api->error(g_api->self), "kind is unknown") != nullptr);
    }
    /* 8 by 2 texels halve down to 1 by 1 in four levels */
    static const uint32_t levels[] = {0, 5, UINT32_MAX};
    c = (MoTechGpuCommand){.kind = MOTECH_GPU_CREATE_TEXTURE, .as.texture = {2, 8, 2, 0}};
    for (size_t i = 0; i < sizeof levels / sizeof levels[0]; i++) {
        c.as.texture.levels = levels[i];
        CHECK_EQ(run_one(c), MOTECH_ERR_INVALID);
    }
    c.as.texture.levels = 4;
    CHECK_EQ(run_one(c), MOTECH_OK);
}

/* Uploads, copies and readbacks with wrong pixels or places are refused. Needs texture 2. */
static void test_hostile_transfers(void) {
    uint32_t pixels[BLOCK_PIXELS] = {0};
    CHECK_EQ(run_one(create(1, BLOCK, BLOCK)), MOTECH_OK);
    MoTechGpuCommand up = {.kind = MOTECH_GPU_UPLOAD_TEXTURE};
    up.as.upload = (MoTechGpuUploadCommand){
        .name = 2, .level = 3, .rect = {0, 0, 1, 1}, .pixels = pixels, .pixel_count = 1};
    CHECK_EQ(run_one(up), MOTECH_OK);
    up.as.upload.level = 4;
    CHECK_EQ(run_one(up), MOTECH_ERR_INVALID);
    up.as.upload.level = UINT32_MAX;
    CHECK_EQ(run_one(up), MOTECH_ERR_INVALID);
    up.as.upload.level = 0;
    up.as.upload.pixel_count = SIZE_MAX;
    CHECK_EQ(run_one(up), MOTECH_ERR_INVALID);
    up.as.upload.pixel_count = 1;
    up.as.upload.pixels = nullptr;
    CHECK_EQ(run_one(up), MOTECH_ERR_INVALID);

    up.kind = MOTECH_GPU_UPLOAD_TARGET;
    up.as.upload.name = 1;
    up.as.upload.pixels = pixels;
    static const int32_t grids[] = {0, -1, INT32_MIN, INT32_MAX};
    for (size_t i = 0; i < sizeof grids / sizeof grids[0]; i++) {
        up.as.upload.grid_width = grids[i];
        up.as.upload.grid_height = grids[i];
        CHECK_EQ(run_one(up), MOTECH_ERR_INVALID);
    }

    MoTechGpuCommand copy = {.kind = MOTECH_GPU_COPY_TARGET, .as.copy = {9, 2, {0, 0, 1, 1}}};
    CHECK_EQ(run_one(copy), MOTECH_ERR_NOT_FOUND);
    copy.as.copy = (MoTechGpuCopyCommand){1, 9, {0, 0, 1, 1}};
    CHECK_EQ(run_one(copy), MOTECH_ERR_NOT_FOUND);
    copy.as.copy = (MoTechGpuCopyCommand){1, 2, {0, 0, BLOCK, BLOCK}}; /* texture 2 is 2 high */
    CHECK_EQ(run_one(copy), MOTECH_ERR_INVALID);

    MoTechGpuCommand read = {.kind = MOTECH_GPU_READBACK};
    read.as.readback = (MoTechGpuReadback){1, {0, 0, 1, 1}, pixels, 1, nullptr, nullptr};
    CHECK_EQ(run_one(read), MOTECH_ERR_INVALID);
    read.as.readback.done = done;
    read.as.readback.pixels = nullptr;
    CHECK_EQ(run_one(read), MOTECH_ERR_INVALID);
    read.as.readback.pixels = pixels;
    read.as.readback.pixel_count = 0;
    CHECK_EQ(run_one(read), MOTECH_ERR_INVALID);
}

/* One pass over target 1 with one draw. */
static int draw_with(const MoTechGpuPipeline *pipeline, uint32_t first, uint32_t count) {
    MoTechGpuDraw draw = {*pipeline, first, count};
    MoTechGpuCommand c = {.kind = MOTECH_GPU_PASS};
    c.as.pass = (MoTechGpuPassCommand){.color = 1, .draws = &draw, .draw_count = 1};
    return run_one(c);
}

/* A pipeline float that is not finite and a cut triangle are refused. Needs the transfers. */
static void test_hostile_draws(void) {
    const MoTechGpuPipeline good = {
        .one = 1.0f, .color_mask = 0xf, .textured = 1, .sampler = {.texture = 2, .uv_scale = 1.0f}};
    CHECK_EQ(draw_with(&good, 0, 3), MOTECH_OK);
    CHECK_EQ(draw_with(&good, 0, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(draw_with(&good, UINT32_MAX, 3), MOTECH_ERR_INVALID);
    CHECK_EQ(draw_with(&good, 0, UINT32_MAX), MOTECH_ERR_INVALID);

    static const float broken[] = {NAN, INFINITY, -INFINITY};
    MoTechGpuPipeline lit = good;
    lit.lightmapped = 1;
    lit.lightmap = (MoTechGpuSampler){.texture = 2, .uv_scale = 1.0f};
    CHECK_EQ(draw_with(&lit, 0, 3), MOTECH_OK);
    MoTechGpuPipeline p = lit;
    float *const fields[] = {&p.one,
                             &p.alpha_reference,
                             &p.fog_color[0],
                             &p.fog_color[1],
                             &p.fog_color[2],
                             &p.blend.constant,
                             &p.blend.source_scale,
                             &p.sampler.lod_bias,
                             &p.sampler.uv_scale,
                             &p.lightmap.lod_bias,
                             &p.lightmap.uv_scale};
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        for (size_t k = 0; k < sizeof broken / sizeof broken[0]; k++) {
            p = lit;
            *fields[i] = broken[k];
            CHECK_EQ(draw_with(&p, 0, 3), MOTECH_ERR_INVALID);
        }
    }
    p = good;
    p.scissor.width = -1;
    CHECK_EQ(draw_with(&p, 0, 3), MOTECH_ERR_INVALID);
    p = good;
    p.sampler.texture = 9;
    CHECK_EQ(draw_with(&p, 0, 3), MOTECH_ERR_NOT_FOUND);
    p = lit;
    p.lightmap.texture = 9;
    CHECK_EQ(draw_with(&p, 0, 3), MOTECH_ERR_NOT_FOUND);
    p = lit;
    p.lightmap.function = MOTECH_GPU_TEX_DECAL;
    CHECK_EQ(draw_with(&p, 0, 3), MOTECH_ERR_INVALID);
    p = lit;
    p.lightmap.alpha_from_texture = 1;
    CHECK_EQ(draw_with(&p, 0, 3), MOTECH_ERR_INVALID);
    p = good;
    p.blend.source = MOTECH_GPU_FACTOR_DESTINATION_COLOR + 1;
    CHECK_EQ(draw_with(&p, 0, 3), MOTECH_ERR_INVALID);
    p = good;
    p.depth_write = 1;
    CHECK_EQ(draw_with(&p, 0, 3), MOTECH_ERR_INVALID);
}

/* The sampler of a draw without a texture is not read. Needs target 1. */
static void test_untextured_sampler(void) {
    const MoTechGpuPipeline p = {.one = 1.0f,
                                 .color_mask = 0xf,
                                 .sampler = {.texture = 9, .mip_linear = 1, .lod_bias = NAN}};
    CHECK_EQ(draw_with(&p, 0, 3), MOTECH_OK);
    CHECK(gpu_inverted_region(g_api));
}

/* A pass with a bad depth target or depth clear is refused. Needs target 1. */
static void test_hostile_depth(void) {
    MoTechGpuCommand c = {.kind = MOTECH_GPU_PASS};
    c.as.pass = (MoTechGpuPassCommand){.color = 1, .draw_count = 1};
    CHECK_EQ(run_one(c), MOTECH_ERR_INVALID);
    c.as.pass = (MoTechGpuPassCommand){.color = 1, .clears_depth = 1};
    CHECK_EQ(run_one(c), MOTECH_ERR_INVALID);
    c.as.pass.depth = 9;
    CHECK_EQ(run_one(c), MOTECH_ERR_NOT_FOUND);
    MoTechGpuCommand flat = create(5, BLOCK, BLOCK);
    flat.as.target.with_depth = 0;
    CHECK_EQ(run_one(flat), MOTECH_OK);
    c.as.pass.depth = 5; /* made without a depth plane */
    CHECK_EQ(run_one(c), MOTECH_ERR_INVALID);
    MoTechGpuCommand deep = create(3, BLOCK, BLOCK);
    CHECK_EQ(run_one(deep), MOTECH_OK);
    c.as.pass.color = 3;
    c.as.pass.depth = 3;
    static const float depths[] = {NAN, INFINITY, -INFINITY, -0.5f, 1.5f};
    for (size_t i = 0; i < sizeof depths / sizeof depths[0]; i++) {
        c.as.pass.clear_depth = depths[i];
        CHECK_EQ(run_one(c), MOTECH_ERR_INVALID);
    }
    deep = create(4, BLOCK + 1, BLOCK);
    CHECK_EQ(run_one(deep), MOTECH_OK);
    c.as.pass = (MoTechGpuPassCommand){.color = 1, .depth = 4};
    CHECK_EQ(run_one(c), MOTECH_ERR_INVALID);

    /* target 5 has no depth plane, 9 is unknown and 3 is BLOCK on each side */
    static const struct {
        MoTechGpuDepthCommand command;
        int status;
    } shows[] = {{{9, 3, {0, 0, 1, 1}}, MOTECH_ERR_NOT_FOUND},
                 {{5, 9, {0, 0, 1, 1}}, MOTECH_ERR_NOT_FOUND},
                 {{3, 5, {0, 0, 1, 1}}, MOTECH_ERR_INVALID},
                 {{3, 3, {0, 0, 1, 1}}, MOTECH_ERR_INVALID},
                 {{5, 3, {0, 0, 0, 1}}, MOTECH_ERR_INVALID},
                 {{5, 3, {-1, 0, 1, 1}}, MOTECH_ERR_INVALID},
                 {{5, 3, {1, 0, BLOCK, 1}}, MOTECH_ERR_INVALID},
                 {{5, 3, {0, 1, 1, INT32_MAX}}, MOTECH_ERR_INVALID},
                 {{5, 3, {0, 0, BLOCK, BLOCK}}, MOTECH_OK}};
    for (size_t i = 0; i < sizeof shows / sizeof shows[0]; i++) {
        c = (MoTechGpuCommand){.kind = MOTECH_GPU_SHOW_DEPTH, .as.depth = shows[i].command};
        CHECK_EQ(run_one(c), shows[i].status);
    }
}

/* A list that lies about its arrays is refused, and every readback it holds still wakes. */
static void test_hostile_lists(void) {
    uint32_t pixel = 0;
    MoTechGpuVertex v[3];
    red_triangle(v, BLOCK, BLOCK);
    MoTechGpuCommand commands[2] = {{.kind = MOTECH_GPU_DESTROY_TARGET},
                                    {.kind = MOTECH_GPU_READBACK}};
    commands[0].as.target.target = 9;
    commands[1].as.readback = (MoTechGpuReadback){1, {0, 0, 1, 1}, &pixel, 1, done, nullptr};
    g_calls = 0;
    CHECK_EQ(replay(commands, 2), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(g_calls, 1);
    CHECK_EQ(g_status, MOTECH_ERR_NOT_FOUND);

    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), commands + 1, 1, nullptr, 3};
    CHECK_EQ(g_api->replay(g_api->self, &list), MOTECH_ERR_INVALID);
    CHECK_EQ(g_calls, 2);
    list.vertices = v;
    list.vertex_count = SIZE_MAX; /* refused before a vertex is read */
    CHECK_EQ(g_api->replay(g_api->self, &list), MOTECH_ERR_FULL);
    CHECK_EQ(g_calls, 3);
    CHECK_EQ(g_status, MOTECH_ERR_FULL);
    list = (MoTechGpuList){MOTECH_TABLE_HEADER(MoTechGpuList), nullptr, 1, nullptr, 0};
    CHECK_EQ(g_api->replay(g_api->self, &list), MOTECH_ERR_INVALID);
    list.command_count = 0;
    list.table.struct_size--;
    CHECK_EQ(g_api->replay(g_api->self, &list), MOTECH_ERR_CONTRACT);
    list.table.abi_version = 0;
    CHECK_EQ(g_api->replay(g_api->self, &list), MOTECH_ERR_VERSION);
    CHECK_EQ(g_calls, 3);
}

/* A show of target 1 with a bad number or place is refused and calls its capture back. */
static void test_hostile_show(void) {
    uint32_t pixel = 0;
    const MoTechGpuReadback capture = {0, {0, 0, 1, 1}, &pixel, 1, done, nullptr};
    const MoTechGpuShow good = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                                .target = 1,
                                .source = {0, 0, BLOCK, BLOCK},
                                .dest = {0, 0, BLOCK, BLOCK},
                                .brightness = 1.0f,
                                .capture = &capture};
    CHECK_EQ(motech_gpu_soft_set_output(g_soft, BLOCK, BLOCK), MOTECH_OK);
    CHECK_EQ(motech_gpu_soft_set_output(g_soft, -1, BLOCK), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gpu_soft_set_output(g_soft, BLOCK, INT32_MIN), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->show(g_api->self, &good), MOTECH_OK);

    static const float levels[] = {NAN, INFINITY, -INFINITY, -0.5f, 1.5f};
    MoTechGpuShow show = good;
    for (size_t i = 0; i < sizeof levels / sizeof levels[0]; i++) {
        show.brightness = levels[i];
        g_calls = 0;
        CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_ERR_INVALID);
        CHECK_EQ(g_calls, 1);
        CHECK_EQ(g_status, MOTECH_ERR_INVALID);
    }
    show = good;
    show.parity = 2;
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_ERR_INVALID);
    show = good;
    show.source.width = BLOCK + 1;
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_ERR_INVALID);
    show = good;
    show.dest.width = 0;
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_ERR_INVALID);
    show = good;
    show.other_field = 9;
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_ERR_NOT_FOUND);
    show = good;
    show.dest = (MoTechGpuRect){INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX};
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_OK);
    CHECK_EQ(pixel, BLACK);
    show = good;
    show.table.struct_size = 0;
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_ERR_CONTRACT);
}

/* Overlay quads that are not finite are refused and the largest finite ones draw without harm. */
static void test_hostile_overlay(void) {
    uint32_t pixel = 0;
    MoTechGpuOverlayQuad q = {0};
    MoTechGpuOverlayRun run = {.quads = &q, .quad_count = 1};
    const MoTechGpuReadback capture = {0, {0, 0, 1, 1}, &pixel, 1, done, nullptr};
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                          .dest = {0, 0, BLOCK, BLOCK},
                          .design_width = 1,
                          .design_height = 1,
                          .overlay = &run,
                          .overlay_count = 1,
                          .capture = &capture};
    static const float broken[] = {NAN, INFINITY, -INFINITY};
    float *const fields[] = {&q.x,  &q.y,  &q.width,    &q.height,   &q.u0,       &q.v0,
                             &q.u1, &q.v1, &q.color[0], &q.color[1], &q.color[2], &q.color[3]};
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        for (size_t k = 0; k < sizeof broken / sizeof broken[0]; k++) {
            q = (MoTechGpuOverlayQuad){0};
            *fields[i] = broken[k];
            CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_ERR_INVALID);
        }
    }
    q = (MoTechGpuOverlayQuad){.width = -1.0f};
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_ERR_INVALID);
    q = (MoTechGpuOverlayQuad){.height = -FLT_MIN};
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_ERR_INVALID);
    q = (MoTechGpuOverlayQuad){.x = -FLT_MAX,
                               .y = -FLT_MAX,
                               .width = FLT_MAX,
                               .height = FLT_MAX,
                               .u0 = -FLT_MAX,
                               .v0 = -FLT_MAX,
                               .u1 = FLT_MAX,
                               .v1 = FLT_MAX,
                               .color = {FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MAX}};
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_OK);
    q = (MoTechGpuOverlayQuad){0};
    show.design_width = 0;
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_ERR_INVALID);
    show.design_width = 1;
    run.quads = nullptr;
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_ERR_INVALID);
    show.overlay = nullptr;
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_ERR_INVALID);
}

/* The last design unit of an overlay lands on the last pixel of every weird output. */
static void test_weird_overlay(void) {
    for (unsigned i = 0; i < WEIRD_SURFACES; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
        const int32_t width = (int32_t)w;
        const int32_t height = (int32_t)h;
        MoTechGpuOverlayQuad q = {.x = w - 1.0f,
                                  .y = h - 1.0f,
                                  .width = 1.0f,
                                  .height = 1.0f,
                                  .color = {0.0f, 1.0f, 0.0f, 1.0f}};
        MoTechGpuOverlayRun run = {.quads = &q, .quad_count = 1};
        uint32_t shown[4] = {0};
        MoTechGpuReadback capture = {0, {width - 2, height - 2, 2, 2}, shown, 4, done, nullptr};
        MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                              .dest = {0, 0, width, height},
                              .design_width = width,
                              .design_height = height,
                              .overlay = &run,
                              .overlay_count = 1,
                              .capture = &capture};
        CHECK_EQ(motech_gpu_soft_set_output(g_soft, width, height), MOTECH_OK);
        CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_OK);
        CHECK_EQ(shown[0], BLACK);
        CHECK_EQ(shown[1], BLACK);
        CHECK_EQ(shown[2], BLACK);
        CHECK_EQ(shown[3], GREEN);
    }
}

/* A quad over the whole design space reaches the far corner of the largest output, and a finite
 * quad whose edges pass the float range on the output still covers it. */
static void test_overlay_far_edges(void) {
    static const struct {
        int32_t side;
        MoTechGpuOverlayQuad quad;
    } cases[] = {
        {INT32_MAX, {0.0f, 0.0f, 1.0f, 1.0f, 0, 0, 0, 0, {0.0f, 1.0f, 0.0f, 1.0f}}},
        {BLOCK, {-1.0e38f, -1.0e38f, 2.0e38f, 2.0e38f, 0, 0, 0, 0, {0.0f, 1.0f, 0.0f, 1.0f}}},
        {BLOCK, {-FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MAX, 0, 0, 0, 0, {0.0f, 1.0f, 0.0f, 1.0f}}}};
    static const uint32_t expected[] = {GREEN, GREEN, BLACK}; /* the last one ends at the origin */
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const int32_t side = cases[i].side;
        MoTechGpuOverlayRun run = {.quads = &cases[i].quad, .quad_count = 1};
        uint32_t shown[4] = {0};
        MoTechGpuReadback capture = {0, {side - 2, side - 2, 2, 2}, shown, 4, done, nullptr};
        MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                              .dest = {0, 0, side, side},
                              .design_width = 1,
                              .design_height = 1,
                              .overlay = &run,
                              .overlay_count = 1,
                              .capture = &capture};
        CHECK_EQ(motech_gpu_soft_set_output(g_soft, side, side), MOTECH_OK);
        CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_OK);
        for (size_t k = 0; k < 4; k++) {
            CHECK_EQ(shown[k], expected[i]);
        }
    }
}

enum { LOAN = 40, LOAN_FIELD = 41, LOAN_WIDTH = 3, LOAN_HEIGHT = 4, LOAN_PIXELS = 12 };

static MoTechGpuCommand borrow(uint32_t name, uint32_t *pixels, uint32_t bottom_up) {
    MoTechGpuCommand c = {.kind = MOTECH_GPU_BORROW_TARGET};
    c.as.borrow = (MoTechGpuBorrowCommand){.target = name,
                                           .width = LOAN_WIDTH,
                                           .height = LOAN_HEIGHT,
                                           .bottom_up = bottom_up,
                                           .object = pixels};
    return c;
}

static MoTechGpuCommand end_loan(uint32_t name) {
    MoTechGpuCommand c = {.kind = MOTECH_GPU_DESTROY_TARGET};
    c.as.target.target = name;
    return c;
}

/* Shows a loan pixel by pixel, woven with another one unless that is 0. */
static int show_loan(uint32_t other, uint32_t out[LOAN_PIXELS]) {
    const MoTechGpuRect whole = {0, 0, LOAN_WIDTH, LOAN_HEIGHT};
    const MoTechGpuReadback capture = {0, whole, out, LOAN_PIXELS, done, nullptr};
    const MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                                .target = LOAN,
                                .other_field = other,
                                .source = whole,
                                .dest = whole,
                                .brightness = 1.0f,
                                .capture = &capture};
    CHECK_EQ(motech_gpu_soft_set_output(g_soft, LOAN_WIDTH, LOAN_HEIGHT), MOTECH_OK);
    return g_api->show(g_api->self, &show);
}

/* A show reads the texture of the title in place, in both row orders and also when woven. */
static void test_loan(void) {
    uint32_t scene[LOAN_PIXELS];
    uint32_t field[LOAN_PIXELS];
    uint32_t out[LOAN_PIXELS];
    for (uint32_t i = 0; i < LOAN_PIXELS; i++) {
        scene[i] = BLACK | (i + 1);
        field[i] = BLACK | (i + 1) << 8u;
    }
    for (uint32_t turned = 0; turned < 2; turned++) {
        const MoTechGpuCommand loans[] = {borrow(LOAN, scene, turned),
                                          borrow(LOAN_FIELD, field, turned)};
        CHECK_EQ(replay(loans, 2), MOTECH_OK);
        scene[0] ^= 0x80u; /* the title draws on, and the next show has it */
        CHECK_EQ(show_loan(MOTECH_GPU_NO_NAME, out), MOTECH_OK);
        for (uint32_t i = 0; i < LOAN_PIXELS; i++) {
            uint32_t row = i / LOAN_WIDTH;
            uint32_t stored = turned ? LOAN_HEIGHT - 1 - row : row;
            CHECK_EQ(out[i], scene[stored * LOAN_WIDTH + i % LOAN_WIDTH]);
        }
        /* the parity counts from the top of the picture in both orders */
        CHECK_EQ(show_loan(LOAN_FIELD, out), MOTECH_OK);
        for (uint32_t i = 0; i < LOAN_PIXELS; i++) {
            uint32_t row = i / LOAN_WIDTH;
            uint32_t stored = turned ? LOAN_HEIGHT - 1 - row : row;
            const uint32_t *from = row % 2 == 0 ? scene : field;
            CHECK_EQ(out[i], from[stored * LOAN_WIDTH + i % LOAN_WIDTH]);
        }
        const MoTechGpuCommand ends[] = {end_loan(LOAN), end_loan(LOAN_FIELD)};
        CHECK_EQ(replay(ends, 2), MOTECH_OK);
        CHECK_EQ(show_loan(MOTECH_GPU_NO_NAME, out), MOTECH_ERR_NOT_FOUND);
    }
    CHECK_EQ(field[0], BLACK | 1u << 8u);
}

/* Only a show may use a loan, and a loan names one texture of the right kind. */
static void test_hostile_loan(void) {
    uint32_t scene[LOAN_PIXELS] = {0};
    uint32_t out[LOAN_PIXELS];
    const MoTechGpuCommand good = borrow(LOAN, scene, 0);
    MoTechGpuCommand bad = good;
    bad.as.borrow.object = nullptr;
    CHECK_EQ(run_one(bad), MOTECH_ERR_INVALID);
    bad = good;
    bad.as.borrow.gl_texture = 1;
    CHECK_EQ(run_one(bad), MOTECH_ERR_INVALID);
    bad = good;
    bad.as.borrow.bottom_up = 2;
    CHECK_EQ(run_one(bad), MOTECH_ERR_INVALID);
    bad = good;
    bad.as.borrow.width = 0;
    CHECK_EQ(run_one(bad), MOTECH_ERR_INVALID);
    bad = good;
    bad.as.borrow.target = MOTECH_GPU_NO_NAME;
    CHECK_EQ(run_one(bad), MOTECH_ERR_INVALID);

    const MoTechGpuRect whole = {0, 0, LOAN_WIDTH, LOAN_HEIGHT};
    const MoTechGpuCommand made[] = {good, create(LOAN_FIELD, LOAN_WIDTH, LOAN_HEIGHT)};
    CHECK_EQ(replay(made, 2), MOTECH_OK);
    CHECK_EQ(run_one(good), MOTECH_ERR_EXISTS);
    MoTechGpuCommand texture = {.kind = MOTECH_GPU_CREATE_TEXTURE};
    texture.as.texture = (MoTechGpuTextureCommand){LOAN, LOAN_WIDTH, LOAN_HEIGHT, 1};
    CHECK_EQ(run_one(texture), MOTECH_OK);
    MoTechGpuCommand uses[8] = {
        {.kind = MOTECH_GPU_RESIZE_TARGET}, {.kind = MOTECH_GPU_UPLOAD_TARGET},
        {.kind = MOTECH_GPU_COPY_TARGET},   {.kind = MOTECH_GPU_PASS},
        {.kind = MOTECH_GPU_PASS},          {.kind = MOTECH_GPU_READBACK},
        {.kind = MOTECH_GPU_SHOW_DEPTH},    {.kind = MOTECH_GPU_SHOW_DEPTH}};
    uses[0].as.target = (MoTechGpuTargetCommand){LOAN, 1, 1, 0};
    uses[1].as.upload =
        (MoTechGpuUploadCommand){LOAN, 0, whole, LOAN_WIDTH, LOAN_HEIGHT, out, LOAN_PIXELS};
    uses[2].as.copy = (MoTechGpuCopyCommand){LOAN, LOAN, whole};
    uses[3].as.pass = (MoTechGpuPassCommand){.color = LOAN, .clears_color = 1, .clear_color = 1};
    uses[4].as.pass = (MoTechGpuPassCommand){.color = LOAN_FIELD, .depth = LOAN};
    uses[5].as.readback = (MoTechGpuReadback){LOAN, whole, out, LOAN_PIXELS, done, nullptr};
    uses[6].as.depth = (MoTechGpuDepthCommand){LOAN, LOAN_FIELD, whole};
    uses[7].as.depth = (MoTechGpuDepthCommand){LOAN_FIELD, LOAN, whole};
    for (size_t i = 0; i < sizeof uses / sizeof uses[0]; i++) {
        CHECK_EQ(run_one(uses[i]), MOTECH_ERR_INVALID);
        CHECK(strstr(g_api->error(g_api->self), "a borrowed target is only shown") != nullptr);
    }
    CHECK_EQ(scene[0], 0);

    /* fields of two row orders do not weave */
    const MoTechGpuCommand turned[] = {end_loan(LOAN), borrow(LOAN, scene, 1)};
    CHECK_EQ(replay(turned, 2), MOTECH_OK);
    CHECK_EQ(show_loan(LOAN_FIELD, out), MOTECH_ERR_INVALID);
    texture.kind = MOTECH_GPU_DESTROY_TEXTURE;
    const MoTechGpuCommand ends[] = {end_loan(LOAN), end_loan(LOAN_FIELD), texture};
    CHECK_EQ(replay(ends, 3), MOTECH_OK);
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

enum { SIDE = 8, SIDE_PIXELS = SIDE * SIDE };

/* A triangle over the lower left half of the clip space, white. */
static const MoTechGpuVertex HALF[3] = {{.x = -1, .y = -1, .z = 0.5f, .w = 1, .r = 1, .a = 1},
                                        {.x = 1, .y = -1, .z = 0.5f, .w = 1, .r = 1, .a = 1},
                                        {.x = -1, .y = 1, .z = 0.5f, .w = 1, .r = 1, .a = 1}};
static const uint32_t HALF_ORDER[3] = {0, 1, 2};

static MoTechGpuPlacement identity_of(uint32_t mesh) {
    return (MoTechGpuPlacement){.mesh = mesh,
                                .to_clip = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1},
                                .color = {1, 1, 1, 1}};
}

static MoTechGpuCommand make_mesh(uint32_t name) {
    MoTechGpuCommand c = {.kind = MOTECH_GPU_CREATE_MESH};
    c.as.mesh = (MoTechGpuMeshCommand){
        .mesh = name, .vertices = HALF, .indices = HALF_ORDER, .vertex_count = 3, .index_count = 3};
    return c;
}

/* Clears target 31, draws one draw of the list HALF or of a mesh and reads the pixels. */
static int picture(const MoTechGpuDraw *draw, uint32_t pixels[SIDE_PIXELS]) {
    MoTechGpuCommand c[2] = {{.kind = MOTECH_GPU_PASS}, {.kind = MOTECH_GPU_READBACK}};
    c[0].as.pass =
        (MoTechGpuPassCommand){.color = 31, .clears_color = 1, .draws = draw, .draw_count = 1};
    c[1].as.readback =
        (MoTechGpuReadback){31, {0, 0, SIDE, SIDE}, pixels, SIDE_PIXELS, done, nullptr};
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), c, 2, HALF, 3};
    return g_api->replay(g_api->self, &list);
}

static uint32_t lit_pixels(const uint32_t pixels[SIDE_PIXELS]) {
    uint32_t count = 0;
    for (size_t i = 0; i < SIDE_PIXELS; i++) {
        count += pixels[i] != 0 ? 1 : 0;
    }
    return count;
}

/* A mesh draws as the list of its triangles does, where its matrix puts it and in its color. */
static void test_static_mesh(void) {
    g_api->forget(g_api->self);
    MoTechGpuCommand made[2] = {create(31, SIDE, SIDE), make_mesh(1)};
    CHECK_EQ(replay(made, 2), MOTECH_OK);
    uint32_t listed[SIDE_PIXELS];
    uint32_t placed[SIDE_PIXELS];
    MoTechGpuDraw draw = {
        .pipeline = {.space = MOTECH_GPU_SPACE_CLIP, .one = 1.0f, .color_mask = 0xf},
        .vertex_count = 3};
    CHECK_EQ(picture(&draw, listed), MOTECH_OK);
    MoTechGpuPlacement at = identity_of(1);
    draw.pipeline.placement = &at;
    CHECK_EQ(picture(&draw, placed), MOTECH_OK);
    CHECK(lit_pixels(listed) > 0);
    CHECK(memcmp(listed, placed, sizeof listed) == 0);

    at.color[0] = 0.5f;
    CHECK_EQ(picture(&draw, placed), MOTECH_OK);
    CHECK_EQ(placed[(SIDE - 1) * SIDE], 0xff000080u);
    at = identity_of(1);
    at.to_clip[12] = 4.0f; /* moved out of view */
    CHECK_EQ(picture(&draw, placed), MOTECH_OK);
    CHECK_EQ(lit_pixels(placed), 0u);
    at = identity_of(1);
    at.to_clip[0] = at.to_clip[5] = FLT_MAX; /* corners past the floats draw nothing */
    at.to_clip[12] = FLT_MAX;
    CHECK_EQ(picture(&draw, placed), MOTECH_OK);

    static const float green[12] = {0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1};
    MoTechGpuCommand recolor = {.kind = MOTECH_GPU_COLOR_MESH};
    recolor.as.mesh = (MoTechGpuMeshCommand){.mesh = 1, .colors = green, .vertex_count = 3};
    CHECK_EQ(replay(&recolor, 1), MOTECH_OK);
    at = identity_of(1);
    CHECK_EQ(picture(&draw, placed), MOTECH_OK);
    CHECK_EQ(placed[(SIDE - 1) * SIDE], 0xff00ff00u);
}

/* HALF again, with each corner at the origin of a bone that stands where the corner was. */
static MoTechGpuSkin half_skin(void) {
    MoTechGpuSkin skin = {.bone_count = 3, .ambient = {1, 1, 1}, .most = 1};
    for (size_t i = 0; i < 3; i++) {
        float *m = skin.bones[i].to_model;
        m[0] = m[5] = m[10] = m[15] = 1.0f;
        m[12] = HALF[i].x;
        m[13] = HALF[i].y;
    }
    return skin;
}

static const MoTechGpuSkinVertex HALF_BOUND[3] = {{{0, 0, 1}, 0}, {{0, 0, 1}, 1}, {{0, 0, 1}, 2}};
static const MoTechGpuVertex HALF_ORIGINS[3] = {{.z = 0.5f, .w = 1, .r = 1, .a = 1},
                                                {.z = 0.5f, .w = 1, .r = 1, .a = 1},
                                                {.z = 0.5f, .w = 1, .r = 1, .a = 1}};

static MoTechGpuCommand make_skinned(uint32_t name) {
    MoTechGpuCommand c = make_mesh(name);
    c.as.mesh.skin = HALF_BOUND;
    return c;
}

static MoTechGpuDraw draw_at(const MoTechGpuPlacement *at) {
    return (MoTechGpuDraw){.pipeline = {.space = MOTECH_GPU_SPACE_CLIP,
                                        .one = 1.0f,
                                        .color_mask = 0xf,
                                        .placement = at},
                           .vertex_count = 3};
}

/* Three bones put the corners where the rigid mesh has them, and a mesh with skin vertices draws
 * the same pixels as one without them when no skin is given. */
static void test_skinned_mesh(void) {
    g_api->forget(g_api->self);
    MoTechGpuCommand made[4] = {create(31, SIDE, SIDE), make_mesh(1), make_skinned(2),
                                make_skinned(3)};
    made[3].as.mesh.vertices = HALF_ORIGINS;
    CHECK_EQ(replay(made, 4), MOTECH_OK);
    uint32_t wanted[SIDE_PIXELS];
    uint32_t pixels[SIDE_PIXELS];
    MoTechGpuPlacement at = identity_of(1);
    const MoTechGpuDraw draw = draw_at(&at);
    CHECK_EQ(picture(&draw, wanted), MOTECH_OK);
    CHECK(lit_pixels(wanted) > 0);
    at = identity_of(2);
    CHECK_EQ(picture(&draw, pixels), MOTECH_OK);
    CHECK(memcmp(wanted, pixels, sizeof wanted) == 0);
    at = identity_of(3);
    CHECK_EQ(picture(&draw, pixels), MOTECH_OK);
    CHECK_EQ(lit_pixels(pixels), 0u);
    MoTechGpuSkin skin = half_skin();
    at.skin = &skin;
    CHECK_EQ(picture(&draw, pixels), MOTECH_OK);
    CHECK(memcmp(wanted, pixels, sizeof wanted) == 0);
    /* the bone comes before the placement: half the size, then to the right by one */
    at.to_clip[0] = at.to_clip[5] = 0.5f;
    at.to_clip[12] = 0.5f;
    at.to_clip[13] = -0.5f;
    CHECK_EQ(picture(&draw, pixels), MOTECH_OK);
    CHECK_EQ(pixels[(SIDE - 1) * SIDE + SIDE / 2], 0xff0000ffu);
    CHECK_EQ(pixels[(SIDE - 1) * SIDE], 0u);
    /* both sides of a triangle are drawn */
    at = identity_of(3);
    at.skin = &skin;
    at.to_clip[0] = -1.0f;
    CHECK_EQ(picture(&draw, pixels), MOTECH_OK);
    CHECK_EQ(pixels[SIDE_PIXELS - 1], 0xff0000ffu);
}

/* The one color that a skin gives to all three corners of the shared picture. */
static uint32_t skin_color(const MoTechGpuSkin *skin) {
    static uint32_t pixels[GPU_MESH_PIXELS];
    CHECK(gpu_skin_picture(g_api, skin, pixels));
    uint32_t color = pixels[GPU_MESH_WIDTH * (GPU_MESH_HEIGHT - 10) + 12];
    for (size_t i = 0; i < GPU_MESH_PIXELS; i++) {
        CHECK(pixels[i] == color || pixels[i] == 0xff000000u);
    }
    return color;
}

/* Two lights, one behind the normal, the ambient and the cap. */
static void test_skin_light(void) {
    MoTechGpuSkin skin = gpu_skin();
    CHECK_EQ(skin_color(&skin), GPU_SKIN_LIT);
    MoTechGpuSkin away = skin;
    for (size_t i = 0; i < 3; i++) {
        memcpy(away.bones[i].directions[0], skin.bones[i].directions[2], sizeof(float[3]));
        memcpy(away.bones[i].directions[1], skin.bones[i].directions[2], sizeof(float[3]));
    }
    /* every light is behind, so the ambient is all there is: 0.0625, 0.25 and 0.03125 */
    CHECK_EQ(skin_color(&away), 0xfd084010u);
    skin.most = 2.0f;
    /* without a cap below 1 the green of 2.25 stops at the 1 of the target and alpha stays */
    CHECK_EQ(skin_color(&skin), 0xff18ff50u);
    skin.most = 0.25f;
    CHECK_EQ(skin_color(&skin), 0x40184040u);
}

/* The color of the placement multiplies what the cap left. */
static void test_skin_tint(void) {
    g_api->forget(g_api->self);
    MoTechGpuCommand made[2] = {create(31, SIDE, SIDE), make_skinned(3)};
    made[1].as.mesh.vertices = HALF_ORIGINS;
    CHECK_EQ(replay(made, 2), MOTECH_OK);
    MoTechGpuSkin skin = half_skin();
    skin.ambient[0] = 8.0f;
    MoTechGpuPlacement at = identity_of(3);
    at.skin = &skin;
    at.color[0] = 0.25f;
    const MoTechGpuDraw draw = draw_at(&at);
    uint32_t pixels[SIDE_PIXELS];
    CHECK_EQ(picture(&draw, pixels), MOTECH_OK);
    CHECK_EQ(pixels[(SIDE - 1) * SIDE], 0xff000040u);
}

/* Each broken skin is refused, and nothing past bone_count is read. */
static void test_hostile_skins(void) {
    static const uint32_t order[6] = {0, 0, 0, 0, 1, 2};
    g_api->forget(g_api->self);
    MoTechGpuCommand made[3] = {create(31, SIDE, SIDE), make_mesh(1), make_skinned(2)};
    made[2].as.mesh.indices = order;
    made[2].as.mesh.index_count = 6;
    CHECK_EQ(replay(made, 3), MOTECH_OK);
    uint32_t pixels[SIDE_PIXELS];
    MoTechGpuSkin skin = half_skin();
    MoTechGpuPlacement at = identity_of(1);
    at.skin = &skin;
    MoTechGpuDraw draw = draw_at(&at);
    CHECK_EQ(picture(&draw, pixels), MOTECH_ERR_INVALID);
    at.mesh = 2;
    draw.first_vertex = 3;
    CHECK_EQ(picture(&draw, pixels), MOTECH_OK);
    static const uint32_t counts[] = {0, 1, 2, 4, UINT32_MAX};
    for (size_t i = 0; i < sizeof counts / sizeof counts[0]; i++) {
        skin.bone_count = counts[i];
        CHECK_EQ(picture(&draw, pixels), MOTECH_ERR_INVALID);
    }
    /* the first triangle of the mesh follows bone 0 alone, so a skin of one bone draws it */
    draw.first_vertex = 0;
    skin.bone_count = 1;
    skin.bones[1].to_model[0] = NAN;
    skin.bones[2].directions[0][0] = INFINITY;
    CHECK_EQ(picture(&draw, pixels), MOTECH_OK);
    draw.first_vertex = 3;
    skin = half_skin();
    float *const fields[] = {&skin.bones[0].to_model[3],
                             &skin.bones[2].to_model[15],
                             &skin.bones[1].directions[0][2],
                             &skin.bones[2].directions[2][0],
                             &skin.light_colors[0][0],
                             &skin.light_colors[2][2],
                             &skin.ambient[1],
                             &skin.most};
    static const float broken[] = {NAN, INFINITY, -INFINITY};
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        const float good = *fields[i];
        for (size_t k = 0; k < sizeof broken / sizeof broken[0]; k++) {
            *fields[i] = broken[k];
            CHECK_EQ(picture(&draw, pixels), MOTECH_ERR_INVALID);
        }
        *fields[i] = good;
    }
    CHECK_EQ(picture(&draw, pixels), MOTECH_OK);

    MoTechGpuSkinVertex bound[3] = {HALF_BOUND[0], HALF_BOUND[1], HALF_BOUND[2]};
    MoTechGpuCommand c = make_skinned(4);
    c.as.mesh.skin = bound;
    bound[2].bone = MOTECH_GPU_BONES;
    CHECK_EQ(replay(&c, 1), MOTECH_ERR_INVALID);
    bound[2].bone = UINT32_MAX;
    CHECK_EQ(replay(&c, 1), MOTECH_ERR_INVALID);
    bound[2].bone = 2;
    bound[1].normal[1] = NAN;
    CHECK_EQ(replay(&c, 1), MOTECH_ERR_INVALID);
    bound[1].normal[1] = 0.0f;
    CHECK_EQ(replay(&c, 1), MOTECH_OK);
}

/* Each whole step of a depth gives its own number and nothing outside 0 to 1 passes them. */
static void test_depth_values(void) {
    uint32_t wrong = 0;
    for (uint32_t i = 0; i <= UINT16_MAX; i++) {
        wrong += motech_gpu_depth_color((float)i / 65535.0f) != (0xff000000u | i) ? 1 : 0;
    }
    CHECK_EQ(wrong, 0u);
    static const float low[] = {-0.0f, -1.0f, -FLT_MAX, -INFINITY, NAN, FLT_TRUE_MIN};
    for (size_t i = 0; i < sizeof low / sizeof low[0]; i++) {
        CHECK_EQ(motech_gpu_depth_color(low[i]), 0xff000000u);
    }
    CHECK_EQ(motech_gpu_depth_color(nextafterf(1.0f, 2.0f)), 0xff00ffffu);
    CHECK_EQ(motech_gpu_depth_color(INFINITY), 0xff00ffffu);
}

/* A placed mesh shows its depth as the list of its triangles does, whatever its own color is. */
static void test_depth_color(void) {
    g_api->forget(g_api->self);
    MoTechGpuCommand made[2] = {create(31, SIDE, SIDE), make_mesh(1)};
    CHECK_EQ(replay(made, 2), MOTECH_OK);
    uint32_t listed[SIDE_PIXELS];
    uint32_t placed[SIDE_PIXELS];
    MoTechGpuDraw draw = {.pipeline = {.space = MOTECH_GPU_SPACE_CLIP,
                                       .one = 1.0f,
                                       .color_mask = 0xf,
                                       .fog = 1,
                                       .fog_color = {1.0f, 1.0f, 1.0f},
                                       .depth_color = 1},
                          .vertex_count = 3};
    CHECK_EQ(picture(&draw, listed), MOTECH_OK);
    CHECK_EQ(listed[(SIDE - 1) * SIDE], motech_gpu_depth_color(0.5f));
    MoTechGpuPlacement at = identity_of(1);
    draw.pipeline.placement = &at;
    CHECK_EQ(picture(&draw, placed), MOTECH_OK);
    CHECK(memcmp(listed, placed, sizeof listed) == 0);

    at.to_clip[2] = 0.25f; /* z is now 0.5 + x / 4, so the depth falls by 1 / 16 a column */
    CHECK_EQ(picture(&draw, placed), MOTECH_OK);
    for (size_t x = 0; x + 1 < SIDE; x++) {
        float depth = 0.5f - ((float)x + 0.5f - 4.0f) / 16.0f;
        CHECK_EQ(placed[(SIDE - 1) * SIDE + x], motech_gpu_depth_color(depth));
    }
    draw.pipeline.color_mask = 2;
    CHECK_EQ(picture(&draw, placed), MOTECH_OK);
    CHECK_EQ(placed[(SIDE - 1) * SIDE] & 0xffff00ffu, 0u);
    CHECK(placed[(SIDE - 1) * SIDE] != 0);
}

/* A triangle that passes behind the camera is cut at the near plane, whatever corner is behind. */
static void test_mesh_near_plane(void) {
    for (uint32_t behind = 0; behind < 3; behind++) {
        for (uint32_t count = 1; count <= 3; count++) {
            MoTechGpuVertex v[3] = {HALF[0], HALF[1], HALF[2]};
            for (uint32_t i = 0; i < count; i++) {
                v[(behind + i) % 3].z = -0.5f;
            }
            g_api->forget(g_api->self);
            MoTechGpuCommand made[2] = {create(31, SIDE, SIDE), make_mesh(1)};
            made[1].as.mesh.vertices = v;
            CHECK_EQ(replay(made, 2), MOTECH_OK);
            MoTechGpuPlacement at = identity_of(1);
            MoTechGpuDraw draw = {.pipeline = {.space = MOTECH_GPU_SPACE_CLIP,
                                               .one = 1.0f,
                                               .color_mask = 0xf,
                                               .placement = &at},
                                  .vertex_count = 3};
            uint32_t pixels[SIDE_PIXELS];
            CHECK_EQ(picture(&draw, pixels), MOTECH_OK);
            CHECK_EQ(lit_pixels(pixels) > 0, count < 3);
        }
    }
}

static int run_mesh(MoTechGpuCommand c) {
    return replay(&c, 1);
}

static void test_hostile_meshes(void) {
    g_api->forget(g_api->self);
    CHECK_EQ(run_mesh(make_mesh(0)), MOTECH_ERR_INVALID);
    CHECK_EQ(run_mesh(make_mesh(1)), MOTECH_OK);
    CHECK_EQ(run_mesh(make_mesh(1)), MOTECH_ERR_EXISTS);
    CHECK_STR(g_api->error(g_api->self), "create mesh at index 0: the name is taken");
    static const uint32_t past[3] = {0, 1, 3};
    MoTechGpuCommand c = make_mesh(2);
    c.as.mesh.indices = past;
    CHECK_EQ(run_mesh(c), MOTECH_ERR_INVALID);
    c = make_mesh(2);
    c.as.mesh.index_count = 2;
    CHECK_EQ(run_mesh(c), MOTECH_ERR_INVALID);
    c = make_mesh(2);
    c.as.mesh.indices = nullptr;
    CHECK_EQ(run_mesh(c), MOTECH_ERR_INVALID);
    c = make_mesh(2);
    c.as.mesh.vertices = nullptr;
    CHECK_EQ(run_mesh(c), MOTECH_ERR_INVALID);
    c = make_mesh(2);
    c.as.mesh.vertex_count = UINT32_MAX;
    CHECK_EQ(run_mesh(c), MOTECH_ERR_FULL);
    MoTechGpuVertex broken[3] = {HALF[0], HALF[1], HALF[2]};
    broken[2].y = NAN;
    c = make_mesh(2);
    c.as.mesh.vertices = broken;
    CHECK_EQ(run_mesh(c), MOTECH_ERR_INVALID);

    float colors[4] = {1, 1, 1, 1};
    c = (MoTechGpuCommand){.kind = MOTECH_GPU_COLOR_MESH};
    c.as.mesh = (MoTechGpuMeshCommand){.mesh = 1, .colors = colors, .vertex_count = 1};
    CHECK_EQ(run_mesh(c), MOTECH_OK);
    c.as.mesh.first_vertex = 3;
    CHECK_EQ(run_mesh(c), MOTECH_ERR_INVALID);
    c.as.mesh.first_vertex = UINT32_MAX;
    CHECK_EQ(run_mesh(c), MOTECH_ERR_INVALID);
    c.as.mesh.first_vertex = 0;
    colors[3] = INFINITY;
    CHECK_EQ(run_mesh(c), MOTECH_ERR_INVALID);
    c.as.mesh.colors = nullptr;
    CHECK_EQ(run_mesh(c), MOTECH_ERR_INVALID);
    c.as.mesh.mesh = 9;
    CHECK_EQ(run_mesh(c), MOTECH_ERR_NOT_FOUND);

    CHECK_EQ(run_mesh(create(31, SIDE, SIDE)), MOTECH_OK);
    uint32_t pixels[SIDE_PIXELS];
    MoTechGpuPlacement at = identity_of(1);
    MoTechGpuDraw draw = {.pipeline = {.space = MOTECH_GPU_SPACE_CLIP,
                                       .one = 1.0f,
                                       .color_mask = 0xf,
                                       .placement = &at},
                          .vertex_count = 3};
    draw.first_vertex = 3;
    CHECK_EQ(picture(&draw, pixels), MOTECH_ERR_INVALID);
    draw.first_vertex = 0;
    draw.vertex_count = 2;
    CHECK_EQ(picture(&draw, pixels), MOTECH_ERR_INVALID);
    draw.vertex_count = 3;
    draw.pipeline.space = MOTECH_GPU_SPACE_TARGET;
    CHECK_EQ(picture(&draw, pixels), MOTECH_ERR_INVALID);
    draw.pipeline.space = MOTECH_GPU_SPACE_CLIP;
    at.to_clip[15] = NAN;
    CHECK_EQ(picture(&draw, pixels), MOTECH_ERR_INVALID);
    at = identity_of(1);
    at.color[1] = -1.0f;
    CHECK_EQ(picture(&draw, pixels), MOTECH_ERR_INVALID);
    at = identity_of(9);
    CHECK_EQ(picture(&draw, pixels), MOTECH_ERR_NOT_FOUND);

    c = (MoTechGpuCommand){.kind = MOTECH_GPU_DESTROY_MESH, .as.mesh = {.mesh = 1}};
    CHECK_EQ(run_mesh(c), MOTECH_OK);
    CHECK_EQ(run_mesh(c), MOTECH_ERR_NOT_FOUND);
    CHECK_STR(g_api->error(g_api->self), "destroy mesh at index 0: no mesh has this name");
    CHECK_EQ(run_mesh(make_mesh(1)), MOTECH_OK);
    g_api->forget(g_api->self);
    CHECK_EQ(run_mesh(make_mesh(1)), MOTECH_OK);
}

static int shows_begin(void *device, const MoTechGpuList *list) {
    (void)device;
    (void)list;
    return MOTECH_OK;
}

/* A device that only shows refuses each mesh command by its name. */
static void test_shows_only_meshes(void) {
    static const MoTechGpuBackend shows = {.shows_only = true, .begin = shows_begin};
    MoTechGpuCore core;
    motech_gpu_core_init(&core, &shows, nullptr);
    static const struct {
        uint32_t kind;
        const char *words;
    } rows[] = {{MOTECH_GPU_CREATE_MESH, "create mesh"},
                {MOTECH_GPU_COLOR_MESH, "color mesh"},
                {MOTECH_GPU_DESTROY_MESH, "destroy mesh"},
                {MOTECH_GPU_SHOW_DEPTH, "show depth"}};
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        MoTechGpuCommand c = {.kind = rows[i].kind};
        MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), &c, 1, nullptr, 0};
        CHECK_EQ(core.api.replay(core.api.self, &list), MOTECH_ERR_UNSUPPORTED);
        CHECK(strstr(core.api.error(core.api.self), rows[i].words) != nullptr);
    }
    motech_gpu_core_clear(&core);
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
    test_turned_show();
    test_field();
    test_blend_and_repeat();
    test_mesh_texels();
    test_lightmap();
    test_hostile_mesh();
    test_mesh_grid();
    test_mesh_capture();
    test_weird_sizes();
    test_hostile_rects();
    test_hostile_vertices();
    test_every_vertex_field();
    test_hostile_surfaces();
    test_hostile_transfers();
    test_hostile_draws();
    test_untextured_sampler();
    test_hostile_depth();
    test_hostile_lists();
    test_hostile_show();
    test_hostile_overlay();
    test_weird_overlay();
    test_overlay_far_edges();
    test_loan();
    test_hostile_loan();
    test_null();
    test_static_mesh();
    test_skinned_mesh();
    test_skin_light();
    test_skin_tint();
    test_hostile_skins();
    test_depth_values();
    test_depth_color();
    test_mesh_near_plane();
    test_hostile_meshes();
    test_shows_only_meshes();
    motech_gpu_soft_destroy(g_soft);
    return test_finish();
}

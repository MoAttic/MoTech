#include <stdio.h>
#include <string.h>

#include "fake_sdl.h"
#include "motech_sdl3_gpu.h"

/*
 * The device on a fake SDL that counts what the real one forbids. sdl3_gpu_check compares the
 * pixels of a real driver.
 */

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);         \
            failures++;                                                                            \
        }                                                                                          \
    } while (0)

enum { WIDTH = 320, HEIGHT = 240, SCENE = 1, FIELD = 2, SIDE = 4 };
constexpr SDL_GPUTextureFormat TITLE_FORMAT = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;

static int failures;
static int done_calls;
static int done_status;

static void on_done(void *user, int status) {
    (void)user;
    done_calls++;
    done_status = status;
}

/* A texture as the title makes it for its scene. */
static SDL_GPUTexture *title_texture(uint32_t width, uint32_t height) {
    const SDL_GPUTextureCreateInfo info = {.format = TITLE_FORMAT,
                                           .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER |
                                                    SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
                                           .width = width,
                                           .height = height,
                                           .layer_count_or_depth = 1,
                                           .num_levels = 1};
    SDL_GPUTexture *texture = SDL_CreateGPUTexture(fake_device(), &info);
    CHECK(texture != nullptr);
    return texture;
}

static MoTechSdl3GpuHost host(SDL_Window *window) {
    return (MoTechSdl3GpuHost){
        .table = MOTECH_TABLE_HEADER(MoTechSdl3GpuHost), .device = fake_device(), .window = window};
}

static MoTechSdl3Gpu *open_device(SDL_Window *window) {
    char error[256] = {0};
    MoTechSdl3Gpu *gpu = nullptr;
    const MoTechSdl3GpuHost h = host(window);
    CHECK(motech_sdl3_gpu_create(&h, &gpu, error, sizeof error) == MOTECH_OK);
    CHECK(error[0] == 0);
    return gpu;
}

static int run(const MoTechGpuApi *api, MoTechGpuCommand command) {
    const MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), &command, 1, nullptr, 0};
    return api->replay(api->self, &list);
}

static MoTechGpuCommand loan(uint32_t name, SDL_GPUTexture *texture) {
    return (MoTechGpuCommand){
        .kind = MOTECH_GPU_BORROW_TARGET,
        .as.borrow = {.target = name, .width = WIDTH, .height = HEIGHT, .object = texture}};
}

static MoTechGpuShow scene_show(void) {
    return (MoTechGpuShow){.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                           .target = SCENE,
                           .source = {0, 0, WIDTH, HEIGHT},
                           .dest = {8, 0, 48, 48},
                           .brightness = 0.75f,
                           .linear = 1,
                           .design_width = WIDTH,
                           .design_height = HEIGHT};
}

/* The device is gone, and so is every object it made. `kept` are those of the title. */
static void close_device(MoTechSdl3Gpu *gpu, int kept) {
    motech_sdl3_gpu_destroy(gpu);
    CHECK(g_fake.live == kept);
    CHECK(g_fake.misuse == 0);
}

static void test_picture(void) {
    fake_reset();
    SDL_GPUTexture *scene = title_texture(WIDTH, HEIGHT);
    MoTechSdl3Gpu *gpu = open_device(fake_window());
    const MoTechGpuApi *api = motech_sdl3_gpu_api(gpu);
    CHECK(motech_gpu_api_check(api) == MOTECH_OK);
    CHECK(run(api, loan(SCENE, scene)) == MOTECH_OK);
    const MoTechGpuShow show = scene_show();
    CHECK(api->show(api->self, &show) == MOTECH_OK);

    /* one draw reads the texture of the title and fills the image, without a copy of it */
    CHECK(g_fake.draw_count == 1 && g_fake.uploads == 0 && g_fake.submitted == 1);
    const FakeDraw *draw = &g_fake.draws[0];
    CHECK(draw->into == fake_image() && draw->textures[0] == scene && draw->textures[1] == scene);
    CHECK(draw->strip && !draw->blends && draw->count == 4);
    CHECK(draw->format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM);
    CHECK(draw->scissor.x == 8 && draw->scissor.y == 0);
    CHECK(draw->scissor.w == 48 && draw->scissor.h == 48);
    int32_t block[16];
    float brightness = 0.0f;
    memcpy(block, draw->fragment, sizeof block);
    memcpy(&brightness, &block[8], sizeof brightness);
    CHECK(block[2] == WIDTH && block[3] == HEIGHT);
    CHECK(block[4] == 8 && block[6] == 48 && brightness == 0.75f);
    CHECK(block[12] == 1 && block[13] == 0);
    CHECK(motech_sdl3_gpu_presented(gpu) == 1 && g_fake.waited == 1);

    /* the loan ends and the texture stays */
    MoTechGpuCommand end = {.kind = MOTECH_GPU_DESTROY_TARGET, .as.target = {.target = SCENE}};
    CHECK(run(api, end) == MOTECH_OK);
    CHECK(run(api, end) == MOTECH_ERR_NOT_FOUND);
    CHECK(api->show(api->self, &show) == MOTECH_ERR_NOT_FOUND);
    CHECK(run(api, loan(SCENE, scene)) == MOTECH_OK);
    close_device(gpu, 1);
    SDL_ReleaseGPUTexture(fake_device(), scene);
}

static void test_fields(void) {
    fake_reset();
    SDL_GPUTexture *first = title_texture(WIDTH, HEIGHT);
    SDL_GPUTexture *second = title_texture(WIDTH, HEIGHT);
    MoTechSdl3Gpu *gpu = open_device(fake_window());
    const MoTechGpuApi *api = motech_sdl3_gpu_api(gpu);
    MoTechGpuCommand turned = loan(SCENE, first);
    turned.as.borrow.bottom_up = 1;
    CHECK(run(api, turned) == MOTECH_OK);
    CHECK(run(api, loan(FIELD, second)) == MOTECH_OK);
    MoTechGpuShow show = scene_show();
    show.other_field = FIELD;
    CHECK(api->show(api->self, &show) == MOTECH_ERR_INVALID); /* another row order */
    CHECK(run(api, (MoTechGpuCommand){.kind = MOTECH_GPU_DESTROY_TARGET,
                                      .as.target = {.target = FIELD}}) == MOTECH_OK);
    turned.as.borrow.target = FIELD;
    turned.as.borrow.object = second;
    CHECK(run(api, turned) == MOTECH_OK);
    for (uint32_t parity = 0; parity < 2; parity++) {
        show.parity = parity;
        CHECK(api->show(api->self, &show) == MOTECH_OK);
        const FakeDraw *draw = &g_fake.draws[parity];
        CHECK(draw->textures[parity] == first && draw->textures[1 - parity] == second);
        int32_t block[16];
        memcpy(block, draw->fragment, sizeof block);
        CHECK(block[13] == HEIGHT);
    }
    close_device(gpu, 2);
    SDL_ReleaseGPUTexture(fake_device(), first);
    SDL_ReleaseGPUTexture(fake_device(), second);
}

static const uint32_t TEXELS[SIDE * SIDE] = {0xffffffffu};
static const MoTechGpuOverlayQuad QUADS[2] = {
    {.x = 0, .y = 0, .width = 160, .height = 120, .u1 = 1, .v1 = 1, .color = {1, 0.5f, 0, 1}},
    {.x = 160, .y = 120, .width = 160, .height = 120, .u1 = 1, .v1 = 1, .color = {1, 1, 1, 1}}};

static void test_overlay(void) {
    fake_reset();
    MoTechSdl3Gpu *gpu = open_device(fake_window());
    const MoTechGpuApi *api = motech_sdl3_gpu_api(gpu);
    const MoTechGpuOverlayRun runs[] = {{.quads = QUADS, .quad_count = 2},
                                        {.key = 5},
                                        {.key = 5,
                                         .texture_width = SIDE,
                                         .texture_height = SIDE,
                                         .texels = TEXELS,
                                         .linear = 1,
                                         .repeat = 1,
                                         .blend = MOTECH_GPU_OVERLAY_BLEND_ADDITIVE,
                                         .quads = QUADS,
                                         .quad_count = 1}};
    MoTechGpuShow show = scene_show();
    show.target = MOTECH_GPU_NO_NAME;
    show.overlay = runs;
    show.overlay_count = 3;
    CHECK(api->show(api->self, &show) == MOTECH_ERR_INVALID); /* key 5 comes without texels */
    const MoTechGpuOverlayRun good[] = {runs[0], runs[2]};
    show.overlay = good;
    show.overlay_count = 2;
    CHECK(api->show(api->self, &show) == MOTECH_OK);
    CHECK(g_fake.uploads == 1 && g_fake.draw_count == 2);
    const FakeDraw *plain = &g_fake.draws[0];
    const FakeDraw *added = &g_fake.draws[1];
    CHECK(plain->blends && !plain->adds && plain->first == 0 && plain->count == 12);
    CHECK(added->blends && added->adds && added->first == 12 && added->count == 6);
    CHECK(plain->textures[0] != nullptr && plain->textures[0] != added->textures[0]);
    int32_t kind[4];
    memcpy(kind, plain->fragment, sizeof kind);
    CHECK(kind[0] == 0 && kind[1] == 0 && kind[2] == 0);
    memcpy(kind, added->fragment, sizeof kind);
    CHECK(kind[0] == 1 && kind[1] == 1 && kind[2] == 1);
    /* the first quad covers the upper left quarter of dest */
    float corner[9];
    CHECK(g_fake.corner_bytes == 18 * sizeof corner);
    memcpy(corner, g_fake.corners, sizeof corner);
    CHECK(corner[0] == 8.0f && corner[1] == 0.0f && corner[5] == 0.5f);
    memcpy(corner, g_fake.corners + 2 * sizeof corner, sizeof corner);
    CHECK(corner[0] == 32.0f && corner[1] == 24.0f && corner[2] == 1.0f && corner[3] == 1.0f);

    /* the key is kept, so the next show sends no texels and may leave them out */
    show.overlay = runs;
    show.overlay_count = 3;
    CHECK(api->show(api->self, &show) == MOTECH_OK && g_fake.uploads == 1);
    close_device(gpu, 0);
}

/* An overlay past the first room gets larger buffers, and the old ones are released. */
static void test_large_overlay(void) {
    enum { MANY = 300 };
    static MoTechGpuOverlayQuad many[MANY];
    fake_reset();
    MoTechSdl3Gpu *gpu = open_device(fake_window());
    const MoTechGpuApi *api = motech_sdl3_gpu_api(gpu);
    for (size_t i = 0; i < MANY; i++) {
        many[i] = QUADS[0];
    }
    MoTechGpuOverlayRun one = {.quads = many, .quad_count = 1};
    MoTechGpuShow show = scene_show();
    show.target = MOTECH_GPU_NO_NAME;
    show.overlay = &one;
    show.overlay_count = 1;
    CHECK(api->show(api->self, &show) == MOTECH_OK);
    int live = g_fake.live;
    one.quad_count = MANY;
    CHECK(api->show(api->self, &show) == MOTECH_OK);
    CHECK(g_fake.live == live && g_fake.draws[1].count == MANY * 6);

    /* an overlay whose dest lies outside of the output draws nothing and sends nothing */
    g_fake.corner_bytes = 0;
    show.dest.x = 1000;
    CHECK(api->show(api->self, &show) == MOTECH_OK);
    CHECK(g_fake.draw_count == 2 && g_fake.corner_bytes == 0);
    close_device(gpu, 0);
}

static void test_capture(void) {
    fake_reset();
    SDL_GPUTexture *scene = title_texture(WIDTH, HEIGHT);
    MoTechSdl3Gpu *gpu = open_device(nullptr);
    const MoTechGpuApi *api = motech_sdl3_gpu_api(gpu);
    CHECK(run(api, loan(SCENE, scene)) == MOTECH_OK);
    MoTechGpuShow show = scene_show();
    CHECK(api->show(api->self, &show) == MOTECH_ERR_INVALID); /* no output yet */
    CHECK(motech_sdl3_gpu_set_output(gpu, 0, 48) == MOTECH_ERR_INVALID);
    CHECK(motech_sdl3_gpu_set_output(gpu, 64, 48) == MOTECH_OK);
    CHECK(api->show(api->self, &show) == MOTECH_OK && g_fake.submitted == 0);

    uint32_t pixels[6] = {0};
    MoTechGpuReadback capture = {
        .rect = {10, 20, 3, 2}, .pixels = pixels, .pixel_count = 6, .done = on_done};
    show.capture = &capture;
    done_calls = 0;
    CHECK(api->show(api->self, &show) == MOTECH_OK);
    CHECK(done_calls == 1 && done_status == MOTECH_OK && g_fake.waits_for_fence == 1);
    CHECK(pixels[0] == (0xff000000u | 20u << 12 | 10u) &&
          pixels[5] == (0xff000000u | 21u << 12 | 12u));
    CHECK(g_fake.draw_count == 1 && g_fake.draws[0].format == SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    CHECK(motech_sdl3_gpu_presented(gpu) == 0);
    close_device(gpu, 1);

    /* with a window the picture is drawn for both */
    gpu = open_device(fake_window());
    api = motech_sdl3_gpu_api(gpu);
    CHECK(motech_sdl3_gpu_set_output(gpu, 64, 48) == MOTECH_ERR_INVALID);
    CHECK(run(api, loan(SCENE, scene)) == MOTECH_OK);
    CHECK(api->show(api->self, &show) == MOTECH_OK);
    CHECK(g_fake.draw_count == 3 && g_fake.draws[2].into == fake_image());
    CHECK(motech_sdl3_gpu_presented(gpu) == 1);
    close_device(gpu, 1);
    SDL_ReleaseGPUTexture(fake_device(), scene);
}

static void test_window(void) {
    fake_reset();
    SDL_GPUTexture *scene = title_texture(WIDTH, HEIGHT);
    MoTechSdl3Gpu *gpu = open_device(fake_window());
    const MoTechGpuApi *api = motech_sdl3_gpu_api(gpu);
    CHECK(run(api, loan(SCENE, scene)) == MOTECH_OK);
    MoTechGpuShow show = scene_show();

    /* a minimized window has no image: the show is good, and the buffer still goes to SDL */
    g_fake.image_width = 0;
    CHECK(api->show(api->self, &show) == MOTECH_OK);
    CHECK(g_fake.draw_count == 0 && g_fake.submitted == 1 && motech_sdl3_gpu_presented(gpu) == 0);

    /* without the wait the image is only asked for */
    g_fake.image_width = 64;
    CHECK(motech_sdl3_gpu_set_wait(gpu, false) == MOTECH_OK);
    CHECK(api->show(api->self, &show) == MOTECH_OK && g_fake.polled == 1 && g_fake.waited == 1);

    /* a swapchain that is still larger than the window shows the whole picture */
    g_fake.image_width = 128;
    g_fake.image_height = 96;
    CHECK(api->show(api->self, &show) == MOTECH_OK);
    const FakeDraw *draw = &g_fake.draws[1];
    CHECK(draw->scissor.x == 16 && draw->scissor.w == 96 && draw->scissor.h == 96);
    int32_t block[16];
    memcpy(block, draw->fragment, sizeof block);
    CHECK(block[4] == 16 && block[6] == 96 && block[7] == 96);

    /* the title may change the format, and only SDR with 8 bits is shown */
    int live = g_fake.live;
    g_fake.swapchain = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    CHECK(api->show(api->self, &show) == MOTECH_OK && g_fake.live == live);
    CHECK(g_fake.draws[2].format == SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    g_fake.swapchain = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    CHECK(api->show(api->self, &show) == MOTECH_ERR_UNSUPPORTED);
    g_fake.swapchain = SDL_GPU_TEXTUREFORMAT_INVALID;
    CHECK(api->show(api->self, &show) == MOTECH_ERR_INVALID);
    close_device(gpu, 1);
    SDL_ReleaseGPUTexture(fake_device(), scene);
}

/* Every command that would draw or write is refused, and so is a loan of the wrong kind. */
static void test_refused_commands(void) {
    fake_reset();
    SDL_GPUTexture *scene = title_texture(WIDTH, HEIGHT);
    MoTechSdl3Gpu *gpu = open_device(fake_window());
    const MoTechGpuApi *api = motech_sdl3_gpu_api(gpu);
    for (uint32_t kind = MOTECH_GPU_CREATE_TARGET; kind <= MOTECH_GPU_READBACK; kind++) {
        int want =
            kind == MOTECH_GPU_DESTROY_TARGET ? MOTECH_ERR_NOT_FOUND : MOTECH_ERR_UNSUPPORTED;
        CHECK(run(api, (MoTechGpuCommand){.kind = kind}) == want);
    }
    CHECK(strstr(api->error(api->self), "only shows borrowed targets") != nullptr);
    MoTechGpuCommand bad = loan(SCENE, nullptr);
    CHECK(run(api, bad) == MOTECH_ERR_INVALID);
    bad = loan(SCENE, scene);
    bad.as.borrow.gl_texture = 3;
    CHECK(run(api, bad) == MOTECH_ERR_INVALID);
    bad = loan(SCENE, scene);
    bad.as.borrow.width = MOTECH_SDL3_GPU_MOST_SIDE + 1;
    CHECK(run(api, bad) == MOTECH_ERR_FULL);
    CHECK(run(api, loan(SCENE, scene)) == MOTECH_OK);
    CHECK(run(api, loan(SCENE, scene)) == MOTECH_ERR_EXISTS);
    uint64_t ns = 0;
    CHECK(api->gpu_time(api->self, &ns) == MOTECH_ERR_UNSUPPORTED);
    MoTechGpuLimits limits = {.table = MOTECH_TABLE_HEADER(MoTechGpuLimits)};
    CHECK(api->limits(api->self, &limits) == MOTECH_OK);
    CHECK(limits.output_side == MOTECH_SDL3_GPU_MOST_SIDE);
    close_device(gpu, 1);
    SDL_ReleaseGPUTexture(fake_device(), scene);
}

static void test_refused_creation(void) {
    static const char *const names[] = {"SDL_CreateGPUShader", "SDL_CreateGPUGraphicsPipeline",
                                        "SDL_CreateGPUSampler", "SDL_CreateGPUTexture"};
    static const int calls[] = {4, 3, 1, 1};
    const MoTechSdl3GpuHost good = host(fake_window());
    char error[256];
    MoTechSdl3Gpu *gpu = nullptr;
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        for (int after = 0; after < calls[i]; after++) {
            fake_reset();
            g_fake.fails = names[i];
            g_fake.fails_after = after;
            CHECK(motech_sdl3_gpu_create(&good, &gpu, error, sizeof error) == MOTECH_ERR_IO);
            CHECK(strstr(error, "the driver said no") != nullptr);
            CHECK(gpu == nullptr && g_fake.live == 0);
        }
    }
    fake_reset();
    g_fake.takes = SDL_GPU_SHADERFORMAT_DXBC;
    CHECK(motech_sdl3_gpu_create(&good, &gpu, nullptr, 0) == MOTECH_ERR_UNSUPPORTED);
    fake_reset();
    g_fake.swapchain = SDL_GPU_TEXTUREFORMAT_INVALID; /* the window is not claimed */
    CHECK(motech_sdl3_gpu_create(&good, &gpu, error, sizeof error) == MOTECH_ERR_INVALID);
    CHECK(g_fake.live == 0);

    CHECK(motech_sdl3_gpu_create(nullptr, &gpu, error, sizeof error) == MOTECH_ERR_INVALID);
    CHECK(motech_sdl3_gpu_create(&good, nullptr, error, sizeof error) == MOTECH_ERR_INVALID);
    MoTechSdl3GpuHost bad = good;
    bad.device = nullptr;
    CHECK(motech_sdl3_gpu_create(&bad, &gpu, error, sizeof error) == MOTECH_ERR_INVALID);
    bad = good;
    bad.table.struct_size = 0;
    CHECK(motech_sdl3_gpu_create(&bad, &gpu, error, sizeof error) == MOTECH_ERR_CONTRACT);
    CHECK(gpu == nullptr);
    motech_sdl3_gpu_destroy(nullptr);
    CHECK(motech_sdl3_gpu_api(nullptr) == nullptr);
    CHECK(motech_sdl3_gpu_presented(nullptr) == 0);
    CHECK(motech_sdl3_gpu_set_wait(nullptr, true) == MOTECH_ERR_INVALID);
    CHECK(motech_sdl3_gpu_set_output(nullptr, 1, 1) == MOTECH_ERR_INVALID);
}

/* The other two formats are taken when the device has no SPIR-V. */
static void test_shader_formats(void) {
    static const SDL_GPUShaderFormat formats[] = {
        SDL_GPU_SHADERFORMAT_SPIRV, SDL_GPU_SHADERFORMAT_DXIL, SDL_GPU_SHADERFORMAT_MSL};
    for (size_t i = 0; i < sizeof formats / sizeof formats[0]; i++) {
        fake_reset();
        g_fake.takes = formats[i];
        MoTechSdl3Gpu *gpu = open_device(fake_window());
        CHECK(g_fake.shader_format == formats[i]);
        close_device(gpu, 0);
    }
}

/* Each call of a show fails in turn. The show says so, breaks no rule of SDL and the next is good.
 */
static void test_failing_show(void) {
    static const struct {
        const char *name;
        int calls;
    } rows[] = {
        {"SDL_AcquireGPUCommandBuffer", 2},   {"SDL_BeginGPUCopyPass", 3},
        {"SDL_BeginGPURenderPass", 2},        {"SDL_CreateGPUTexture", 2},
        {"SDL_CreateGPUTransferBuffer", 3},   {"SDL_CreateGPUBuffer", 1},
        {"SDL_CreateGPUGraphicsPipeline", 3}, {"SDL_MapGPUTransferBuffer", 3},
        {"SDL_SubmitGPUCommandBuffer", 1},    {"SDL_SubmitGPUCommandBufferAndAcquireFence", 1},
        {"SDL_WaitForGPUFences", 1},          {"SDL_WaitAndAcquireGPUSwapchainTexture", 1}};
    const MoTechGpuOverlayRun overlay = {.key = 9,
                                         .texture_width = SIDE,
                                         .texture_height = SIDE,
                                         .texels = TEXELS,
                                         .quads = QUADS,
                                         .quad_count = 2};
    uint32_t pixels[4] = {0};
    const MoTechGpuReadback capture = {
        .rect = {0, 0, 2, 2}, .pixels = pixels, .pixel_count = 4, .done = on_done};
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        for (int after = 0; after < rows[i].calls; after++) {
            fake_reset();
            SDL_GPUTexture *scene = title_texture(WIDTH, HEIGHT);
            MoTechSdl3Gpu *gpu = open_device(fake_window());
            const MoTechGpuApi *api = motech_sdl3_gpu_api(gpu);
            CHECK(run(api, loan(SCENE, scene)) == MOTECH_OK);
            MoTechGpuShow show = scene_show();
            show.overlay = &overlay;
            show.overlay_count = 1;
            show.capture = &capture;
            g_fake.fails = rows[i].name;
            g_fake.fails_after = after;
            done_calls = 0;
            if (api->show(api->self, &show) != MOTECH_ERR_IO || done_calls != 1) {
                (void)fprintf(stderr, "%s after %d calls\n", rows[i].name, after);
                failures++;
            }
            CHECK(done_status == MOTECH_ERR_IO && motech_sdl3_gpu_presented(gpu) == 0);
            CHECK(strstr(api->error(api->self), "the driver said no") != nullptr);
            g_fake.fails = nullptr;
            CHECK(api->show(api->self, &show) == MOTECH_OK);
            CHECK(motech_sdl3_gpu_presented(gpu) == 1);
            close_device(gpu, 1);
            SDL_ReleaseGPUTexture(fake_device(), scene);
        }
    }
}

/* A window that gives no size refuses the show, and a lost device is not called again. */
static void test_forget(void) {
    fake_reset();
    SDL_GPUTexture *scene = title_texture(WIDTH, HEIGHT);
    MoTechSdl3Gpu *gpu = open_device(nullptr);
    const MoTechGpuApi *api = motech_sdl3_gpu_api(gpu);
    CHECK(run(api, loan(SCENE, scene)) == MOTECH_OK);
    CHECK(motech_sdl3_gpu_set_output(gpu, 64, 48) == MOTECH_OK);
    int live = g_fake.live;
    api->forget(api->self);
    CHECK(run(api, loan(SCENE, scene)) == MOTECH_ERR_IO);
    MoTechGpuShow show = scene_show();
    show.target = MOTECH_GPU_NO_NAME;
    CHECK(api->show(api->self, &show) == MOTECH_ERR_IO);
    CHECK(g_fake.live == live && g_fake.submitted == 0 && g_fake.misuse == 0);
    motech_sdl3_gpu_destroy(gpu);
    CHECK(g_fake.live == live);
    fake_lose();

    fake_reset();
    gpu = open_device(fake_window());
    api = motech_sdl3_gpu_api(gpu);
    g_fake.fails = "SDL_GetWindowSizeInPixels";
    CHECK(api->show(api->self, &show) == MOTECH_ERR_INVALID);
    close_device(gpu, 0);
}

int main(void) {
    test_picture();
    test_fields();
    test_overlay();
    test_large_overlay();
    test_capture();
    test_window();
    test_refused_commands();
    test_refused_creation();
    test_shader_formats();
    test_failing_show();
    test_forget();
    return failures ? 1 : 0;
}

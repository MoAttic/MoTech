#include <stdlib.h>

#include "bench.h"
#include "null_gl.h"

/*
 * One picture: a pass of 512 draws of two triangles and a show with an overlay. The draws have one
 * state or a new state each. The software device draws every pixel, for the Tiny target, which has
 * no GPU. The GL device runs over a driver that does nothing. It joins draws of one state into one
 * call, and a new state each is its worst case. A new GL profile is a new pair of rows.
 */

enum : uint32_t {
    DRAWS = 512,
    CORNERS = 6,
    TEXTURES = 4,
    TARGET = 1,
    FIRST_TEXTURE = 2,
    TEXTURE_SIDE = 64,
    QUADS = 64,
    SOFTWARE = 0,     /* of a variant: no GL profile */
    MIXED = 1u << 16u /* of a variant: every draw has a new state */
};

constexpr int32_t TINY_WIDTH = 256;
constexpr int32_t TINY_HEIGHT = 144;

typedef struct Device {
    MoTechGpuGl *gl; /* one of the two is set */
    MoTechGpuSoft *soft;
    const MoTechGpuApi *api;
    int32_t width, height;
    uint32_t *shown; /* the finished picture of the software device */
    MoTechGpuVertex vertices[(size_t)DRAWS * CORNERS];
    MoTechGpuDraw draws[DRAWS];
    uint32_t texels[(size_t)TEXTURE_SIDE * TEXTURE_SIDE];
    MoTechGpuOverlayQuad quads[QUADS];
    NullGlCounts counts; /* of the last step */
    uint64_t digest;
} Device;

/** The state of a draw. Neighbors of a mixed list differ in texture, blend and depth write. */
static MoTechGpuPipeline pipeline_of(uint32_t draw, bool mixed) {
    const uint32_t kind = mixed ? draw : 0;
    return (MoTechGpuPipeline){
        .one = 1.0f,
        .blend = {.enabled = kind % 2,
                  .source = MOTECH_GPU_FACTOR_SOURCE_ALPHA,
                  .destination = MOTECH_GPU_FACTOR_ONE_MINUS_SOURCE_ALPHA,
                  .source_scale = 1.0f},
        .depth_test = 1,
        .depth_compare = MOTECH_GPU_COMPARE_GREATER_EQUAL,
        .depth_write = (kind + 1) % 2,
        .color_mask = 15,
        .textured = 1,
        .sampler = {.texture = FIRST_TEXTURE + kind % TEXTURES, .linear = 1, .uv_scale = 1.0f}};
}

static void fill_list(Device *d, bool mixed) {
    static const float corners[CORNERS][2] = {{0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}};
    constexpr uint32_t ROW = 32;
    const float cell = (float)d->width / (float)ROW;
    for (uint32_t i = 0; i < DRAWS; i++) {
        const uint32_t row = i / ROW;
        for (uint32_t c = 0; c < CORNERS; c++) {
            const float u = corners[c][0];
            const float v = corners[c][1];
            d->vertices[(size_t)i * CORNERS + c] =
                (MoTechGpuVertex){.x = ((float)(i % ROW) + u) * cell,
                                  .y = ((float)row + v) * cell,
                                  .z = 0.5f,
                                  .w = 1.0f,
                                  .s = u,
                                  .t = v,
                                  .q = 1.0f,
                                  .r = 1.0f,
                                  .g = 1.0f,
                                  .b = 1.0f,
                                  .a = 1.0f};
        }
        d->draws[i] = (MoTechGpuDraw){pipeline_of(i, mixed), i * CORNERS, CORNERS};
    }
    for (uint32_t i = 0; i < QUADS; i++) {
        d->quads[i] = (MoTechGpuOverlayQuad){.x = (float)i * 16.0f,
                                             .y = 8.0f,
                                             .width = 12.0f,
                                             .height = 12.0f,
                                             .u1 = 1.0f,
                                             .v1 = 1.0f,
                                             .color = {1, 1, 1, 1}};
    }
}

static bool replay(const Device *d, const MoTechGpuCommand *commands, size_t count) {
    const MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), commands, count, d->vertices,
                                sizeof d->vertices / sizeof d->vertices[0]};
    return d->api->replay(d->api->self, &list) == MOTECH_OK;
}

static bool make_surfaces(const Device *d) {
    const MoTechGpuCommand target = {.kind = MOTECH_GPU_CREATE_TARGET,
                                     .as.target = {TARGET, d->width, d->height, 1}};
    bool good = replay(d, &target, 1);
    for (uint32_t i = 0; good && i < TEXTURES; i++) {
        constexpr int32_t SIDE = TEXTURE_SIDE;
        const MoTechGpuCommand texture[] = {
            {.kind = MOTECH_GPU_CREATE_TEXTURE, .as.texture = {FIRST_TEXTURE + i, SIDE, SIDE, 1}},
            {.kind = MOTECH_GPU_UPLOAD_TEXTURE,
             .as.upload = {.name = FIRST_TEXTURE + i,
                           .rect = {0, 0, SIDE, SIDE},
                           .pixels = d->texels,
                           .pixel_count = sizeof d->texels / sizeof d->texels[0]}}};
        good = replay(d, texture, 2);
    }
    return good;
}

static void close_device(void *state) {
    Device *d = state;
    motech_gpu_gl_destroy(d->gl);
    motech_gpu_soft_destroy(d->soft);
    free(d->shown);
    free(d);
}

/** Makes the device of a variant and its table. */
static bool make_device(Device *d, uint32_t profile) {
    if (profile == SOFTWARE) {
        d->shown = calloc((size_t)d->width * (size_t)d->height, sizeof d->shown[0]);
        d->soft = motech_gpu_soft_create();
        d->api = d->soft ? motech_gpu_soft_api(d->soft) : nullptr;
        return d->shown && d->soft &&
               motech_gpu_soft_set_output(d->soft, d->width, d->height) == MOTECH_OK;
    }
    char error[256] = {0};
    const MoTechGlHost host = null_gl_host(profile);
    if (motech_gpu_gl_create(&host, &d->gl, error, sizeof error) != MOTECH_OK) {
        return false;
    }
    d->api = motech_gpu_gl_api(d->gl);
    return true;
}

static void *open_device(const BenchLoad *load) {
    const uint32_t profile = load->variant & ~(uint32_t)MIXED;
    Device *d = calloc(1, sizeof *d);
    if (!d) {
        return nullptr;
    }
    d->digest = BENCH_DIGEST;
    d->width = profile == SOFTWARE ? TINY_WIDTH : NULL_GL_WIDTH;
    d->height = profile == SOFTWARE ? TINY_HEIGHT : NULL_GL_HEIGHT;
    fill_list(d, (load->variant & MIXED) != 0);
    if (!make_device(d, profile) || !make_surfaces(d)) {
        close_device(d);
        return nullptr;
    }
    return d;
}

static void take_picture(void *, int) {
}

static bool draw_picture(void *state, uint32_t) {
    Device *d = state;
    const MoTechGpuCommand pass = {.kind = MOTECH_GPU_PASS,
                                   .as.pass = {.color = TARGET,
                                               .depth = TARGET,
                                               .clears_color = 1,
                                               .clears_depth = 1,
                                               .draws = d->draws,
                                               .draw_count = DRAWS}};
    const MoTechGpuOverlayRun overlay = {.quads = d->quads, .quad_count = QUADS};
    const MoTechGpuRect whole = {0, 0, d->width, d->height};
    const MoTechGpuReadback picture = {.target = TARGET,
                                       .rect = whole,
                                       .pixels = d->shown,
                                       .pixel_count = (size_t)d->width * (size_t)d->height,
                                       .done = take_picture};
    const MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                                .target = TARGET,
                                .source = whole,
                                .dest = whole,
                                .linear = 1,
                                .brightness = 1.0f,
                                .design_width = NULL_GL_WIDTH,
                                .design_height = NULL_GL_HEIGHT,
                                .overlay = &overlay,
                                .overlay_count = 1,
                                .capture = d->shown ? &picture : nullptr};
    null_gl_reset();
    const bool good = replay(d, &pass, 1) && d->api->show(d->api->self, &show) == MOTECH_OK;
    d->counts = null_gl_counts();
    d->digest = bench_mix(d->digest, &d->counts, sizeof d->counts);
    return good;
}

static bool finish_device(void *state, BenchFacts *facts) {
    const Device *d = state;
    if (d->shown) {
        const uint64_t pixels = (uint64_t)d->width * (uint64_t)d->height;
        *facts = (BenchFacts){.digest = bench_mix(d->digest, d->shown, pixels * sizeof d->shown[0]),
                              .counters = {{"draws_recorded", DRAWS}, {"pixels", pixels}}};
        return true;
    }
    *facts = (BenchFacts){.digest = d->digest,
                          .counters = {{"draws_recorded", DRAWS},
                                       {"gl_calls", d->counts.calls},
                                       {"gl_draws", d->counts.draws},
                                       {"gl_state_changes", d->counts.state_changes},
                                       {"gl_texture_binds", d->counts.texture_binds},
                                       {"gl_buffer_bytes", d->counts.buffer_bytes},
                                       {"vertices", d->counts.vertices}}};
    return true;
}

/** A row for one profile with a kind of list. */
#define GPU_LOAD(title, kind, count, times)                                                        \
    {.name = (title),                                                                              \
     .threads = 1,                                                                                 \
     .steps = (count),                                                                             \
     .rounds = (times),                                                                            \
     .smoke_steps = 1,                                                                             \
     .variant = (kind),                                                                            \
     .open = open_device,                                                                          \
     .step = draw_picture,                                                                         \
     .finish = finish_device,                                                                      \
     .close = close_device}

static const BenchLoad GL_LOADS[] = {
    GPU_LOAD("gpu.es30_one_state", MOTECH_GL_ES_30, 200, 40),
    GPU_LOAD("gpu.es30_mixed_state", (uint32_t)MOTECH_GL_ES_30 | MIXED, 200, 40),
};

const BenchGroup BENCH_GPU = {"gpu", GL_LOADS, sizeof GL_LOADS / sizeof GL_LOADS[0]};

static const BenchLoad TINY_LOADS[] = {GPU_LOAD("tiny.raster", (uint32_t)SOFTWARE | MIXED, 30, 10)};

const BenchGroup BENCH_TINY_RASTER = {"tiny_raster", TINY_LOADS,
                                      sizeof TINY_LOADS / sizeof TINY_LOADS[0]};

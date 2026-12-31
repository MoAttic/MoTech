/* motech:cartridge-boundary this file names the picture sizes and rates of the targets */
#include <stdlib.h>

#include "bench.h"
#include "null_gl.h"
#include "worker_pool.h"

/*
 * One picture: a pass of 512 draws of two triangles and a show with an overlay. The draws have one
 * state or a new state each. The software device draws every pixel, for the Tiny target, which has
 * no GPU, and shares them over the threads of a load. A scaled load fills its target with noise
 * once and shows it at each step on an output of full size, so it measures the show alone. A target
 * load draws the same pass over a whole picture of 1080p or 2160p and has a frame budget. The GL
 * device runs over a driver that does nothing. It joins draws of one state into one call, and a new
 * state each is its worst case. A new GL profile is a new pair of rows.
 */

enum : uint32_t {
    DRAWS = 512,
    CORNERS = 6,
    TEXTURES = 4,
    TARGET = 1,
    FIRST_TEXTURE = 2,
    TEXTURE_SIDE = 64,
    ROW = 32, /* draws side by side */
    ROWS = DRAWS / ROW,
    QUADS = 64,
    SOFTWARE = 0,        /* of a variant: no GL profile */
    MIXED = 1u << 16u,   /* of a variant: every draw has a new state */
    SCALED = 1u << 17u,  /* of a variant: the show alone, on an output of full size */
    FULL_HD = 1u << 18u, /* of a variant: the pass covers a picture of 1080p */
    ULTRA_HD = 1u << 19u /* of a variant: the pass covers a picture of 2160p */
};

constexpr int32_t TINY_WIDTH = 256;
constexpr int32_t TINY_HEIGHT = 144;
constexpr int32_t FULL_HD_WIDTH = 1920;
constexpr int32_t FULL_HD_HEIGHT = 1080;
constexpr int32_t ULTRA_HD_WIDTH = 3840;
constexpr int32_t ULTRA_HD_HEIGHT = 2160;
/* The frame rates that the targets ask of the software device at these sizes. */
constexpr uint32_t FULL_HD_HZ = 60;
constexpr uint32_t ULTRA_HD_HZ = 120;
/* A scaled load stretches half the width of the GL output to one and a half times that output. */
constexpr int32_t SCALED_WIDTH = NULL_GL_WIDTH / 2;
constexpr int32_t SCALED_HEIGHT = 448;
constexpr int32_t FULL_WIDTH = NULL_GL_WIDTH * 3 / 2;
constexpr int32_t FULL_HEIGHT = NULL_GL_HEIGHT * 3 / 2;

typedef struct Device {
    MoTechGpuGl *gl; /* one of the two is set */
    MoTechGpuSoft *soft;
    WorkerPool *pool; /* of the software device */
    const MoTechGpuApi *api;
    int32_t width, height; /* of the target */
    int32_t shown_width, shown_height;
    bool scaled;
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

/** Lays the draws out in rows. They are square, or as tall as it takes to cover the target. */
static void fill_list(Device *d, bool mixed, bool covers) {
    static const float corners[CORNERS][2] = {{0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}};
    const float cell = (float)d->width / (float)ROW;
    const float tall = covers ? (float)d->height / (float)ROWS : cell;
    for (uint32_t i = 0; i < DRAWS; i++) {
        const uint32_t row = i / ROW;
        for (uint32_t c = 0; c < CORNERS; c++) {
            const float u = corners[c][0];
            const float v = corners[c][1];
            d->vertices[(size_t)i * CORNERS + c] =
                (MoTechGpuVertex){.x = ((float)(i % ROW) + u) * cell,
                                  .y = ((float)row + v) * tall,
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
    uint32_t seed = 1; /* noise, so that a wrong pixel changes the digest */
    for (size_t i = 0; i < sizeof d->texels / sizeof d->texels[0]; i++) {
        d->texels[i] = bench_next(&seed) << 16u ^ bench_next(&seed);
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
    worker_pool_destroy(d->pool);
    free(d->shown);
    free(d);
}

static size_t shown_pixels(const Device *d) {
    return (size_t)d->shown_width * (size_t)d->shown_height;
}

/** Makes the software device with its threads. */
static bool make_software(Device *d, uint32_t threads) {
    d->shown = calloc(shown_pixels(d), sizeof d->shown[0]);
    d->soft = motech_gpu_soft_create();
    d->pool = worker_pool_create(threads);
    if (!d->shown || !d->soft || !d->pool) {
        return false;
    }
    const MoTechWorkers workers = worker_pool_table(d->pool);
    d->api = motech_gpu_soft_api(d->soft);
    return motech_gpu_soft_set_workers(d->soft, &workers) == MOTECH_OK &&
           motech_gpu_soft_set_output(d->soft, d->shown_width, d->shown_height) == MOTECH_OK;
}

/** Makes the device of a load and its table. */
static bool make_device(Device *d, uint32_t profile, uint32_t threads) {
    if (profile == SOFTWARE) {
        return make_software(d, threads);
    }
    char error[256] = {0};
    const MoTechGlHost host = null_gl_host(profile);
    if (motech_gpu_gl_create(&host, &d->gl, error, sizeof error) != MOTECH_OK) {
        return false;
    }
    d->api = motech_gpu_gl_api(d->gl);
    return true;
}

/** Sets the sizes of a target load, whose output is as large as its target. */
static void size_target(Device *d, int32_t width, int32_t height) {
    d->width = width;
    d->height = height;
    d->shown_width = width;
    d->shown_height = height;
}

/** Sets the sizes of the target and of the output. */
static void size_device(Device *d, uint32_t profile) {
    d->width = profile == SOFTWARE ? TINY_WIDTH : NULL_GL_WIDTH;
    d->height = profile == SOFTWARE ? TINY_HEIGHT : NULL_GL_HEIGHT;
    d->shown_width = d->width;
    d->shown_height = d->height;
    if (d->scaled) {
        d->width = SCALED_WIDTH;
        d->height = SCALED_HEIGHT;
        d->shown_width = FULL_WIDTH;
        d->shown_height = FULL_HEIGHT;
    }
}

static bool draw_pass(const Device *d) {
    const MoTechGpuCommand pass = {.kind = MOTECH_GPU_PASS,
                                   .as.pass = {.color = TARGET,
                                               .depth = TARGET,
                                               .clears_color = 1,
                                               .clears_depth = 1,
                                               .draws = d->draws,
                                               .draw_count = DRAWS}};
    return replay(d, &pass, 1);
}

/** Stretches the noise of the textures over the target. */
static bool fill_target(const Device *d) {
    constexpr int32_t SIDE = TEXTURE_SIDE;
    const MoTechGpuCommand upload = {
        .kind = MOTECH_GPU_UPLOAD_TARGET,
        .as.upload = {.name = TARGET,
                      .rect = {0, 0, d->width, d->height},
                      .grid_width = SIDE,
                      .grid_height = SIDE,
                      .pixels = d->texels,
                      .pixel_count = sizeof d->texels / sizeof d->texels[0]}};
    return replay(d, &upload, 1);
}

static void *open_device(const BenchLoad *load) {
    const uint32_t sized = (uint32_t)FULL_HD | (uint32_t)ULTRA_HD;
    const uint32_t profile = load->variant & ~((uint32_t)MIXED | (uint32_t)SCALED | sized);
    Device *d = calloc(1, sizeof *d);
    if (!d) {
        return nullptr;
    }
    d->digest = BENCH_DIGEST;
    d->scaled = (load->variant & SCALED) != 0;
    size_device(d, profile);
    if (load->variant & FULL_HD) {
        size_target(d, FULL_HD_WIDTH, FULL_HD_HEIGHT);
    }
    if (load->variant & ULTRA_HD) {
        size_target(d, ULTRA_HD_WIDTH, ULTRA_HD_HEIGHT);
    }
    fill_list(d, (load->variant & MIXED) != 0, (load->variant & sized) != 0);
    if (!make_device(d, profile, load->threads) || !make_surfaces(d) ||
        (d->scaled && !fill_target(d))) {
        close_device(d);
        return nullptr;
    }
    return d;
}

static void take_picture(void *, int) {
}

static bool draw_picture(void *state, uint32_t) {
    Device *d = state;
    const MoTechGpuOverlayRun overlay = {.quads = d->quads, .quad_count = QUADS};
    const MoTechGpuRect source = {0, 0, d->width, d->height};
    const MoTechGpuRect whole = {0, 0, d->shown_width, d->shown_height};
    const MoTechGpuReadback picture = {.target = TARGET,
                                       .rect = whole,
                                       .pixels = d->shown,
                                       .pixel_count = shown_pixels(d),
                                       .done = take_picture};
    const MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                                .target = TARGET,
                                .source = source,
                                .dest = whole,
                                .linear = 1,
                                .brightness = 1.0f,
                                .design_width = NULL_GL_WIDTH,
                                .design_height = NULL_GL_HEIGHT,
                                .overlay = &overlay,
                                .overlay_count = 1,
                                .capture = d->shown ? &picture : nullptr};
    null_gl_reset();
    const bool good = (d->scaled || draw_pass(d)) && d->api->show(d->api->self, &show) == MOTECH_OK;
    d->counts = null_gl_counts();
    d->digest = bench_mix(d->digest, &d->counts, sizeof d->counts);
    return good;
}

static bool finish_device(void *state, BenchFacts *facts) {
    const Device *d = state;
    if (d->shown) {
        const uint64_t pixels = shown_pixels(d);
        *facts = (BenchFacts){
            .digest = bench_mix_pixels(d->digest, d->shown, pixels),
            .counters = {{"draws_recorded", d->scaled ? 0 : DRAWS}, {"pixels", pixels}}};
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

/** A row for one profile with a kind of list. A smoke run has no time for each. */
#define GPU_LOAD(title, kind, on, count, smoke, times)                                             \
    {.name = (title),                                                                              \
     .threads = (on),                                                                              \
     .steps = (count),                                                                             \
     .rounds = (times),                                                                            \
     .smoke_steps = (smoke),                                                                       \
     .variant = (kind),                                                                            \
     .open = open_device,                                                                          \
     .step = draw_picture,                                                                         \
     .finish = finish_device,                                                                      \
     .close = close_device}

/** A target load on the software device. It is far past the time of a smoke run. */
#define TARGET_LOAD(title, size, on, hz)                                                           \
    {.name = (title),                                                                              \
     .threads = (on),                                                                              \
     .steps = 4,                                                                                   \
     .rounds = 5,                                                                                  \
     .smoke_steps = 0,                                                                             \
     .variant = (uint32_t)SOFTWARE | (uint32_t)MIXED | (uint32_t)(size),                           \
     .budget_hz = (hz),                                                                            \
     .open = open_device,                                                                          \
     .step = draw_picture,                                                                         \
     .finish = finish_device,                                                                      \
     .close = close_device}

static const BenchLoad GL_LOADS[] = {
    GPU_LOAD("gpu.es30_one_state", MOTECH_GL_ES_30, 1, 200, 1, 40),
    GPU_LOAD("gpu.es30_mixed_state", (uint32_t)MOTECH_GL_ES_30 | MIXED, 1, 200, 1, 40),
};

const BenchGroup BENCH_GPU = {"gpu", GL_LOADS, sizeof GL_LOADS / sizeof GL_LOADS[0]};

constexpr uint32_t RASTER = (uint32_t)SOFTWARE | MIXED;
constexpr uint32_t SCALE = (uint32_t)SOFTWARE | SCALED;

static const BenchLoad TINY_LOADS[] = {
    GPU_LOAD("tiny.raster", RASTER, 1, 30, 1, 20),
    GPU_LOAD("tiny.raster", RASTER, 2, 30, 0, 20),
    GPU_LOAD("tiny.raster", RASTER, 4, 30, 1, 20),
    GPU_LOAD("tiny.raster", RASTER, 8, 30, 0, 20),
    TARGET_LOAD("target.raster_1080p", FULL_HD, 1, FULL_HD_HZ),
    TARGET_LOAD("target.raster_1080p", FULL_HD, 2, FULL_HD_HZ),
    TARGET_LOAD("target.raster_1080p", FULL_HD, 4, FULL_HD_HZ),
    TARGET_LOAD("target.raster_1080p", FULL_HD, 8, FULL_HD_HZ),
    TARGET_LOAD("target.raster_2160p", ULTRA_HD, 1, ULTRA_HD_HZ),
    TARGET_LOAD("target.raster_2160p", ULTRA_HD, 2, ULTRA_HD_HZ),
    TARGET_LOAD("target.raster_2160p", ULTRA_HD, 4, ULTRA_HD_HZ),
    TARGET_LOAD("target.raster_2160p", ULTRA_HD, 8, ULTRA_HD_HZ)};

const BenchGroup BENCH_TINY_RASTER = {"tiny_raster", TINY_LOADS,
                                      sizeof TINY_LOADS / sizeof TINY_LOADS[0]};

static const BenchLoad SCALE_LOADS[] = {
    GPU_LOAD("tiny.scale", SCALE, 1, 20, 0, 10), GPU_LOAD("tiny.scale", SCALE, 2, 20, 0, 10),
    GPU_LOAD("tiny.scale", SCALE, 4, 20, 1, 10), GPU_LOAD("tiny.scale", SCALE, 8, 20, 0, 10)};

const BenchGroup BENCH_TINY_SCALE = {"tiny_scale", SCALE_LOADS,
                                     sizeof SCALE_LOADS / sizeof SCALE_LOADS[0]};

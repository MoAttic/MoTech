#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "conformance_gpu.h"
#include "conformance_toy.h"

/**
 * @module Checks the shows, overlays and captures of a GPU device and compares its picture with the
 * software device. A repeated show MUST give the same pixels.
 */

/* The checks of shows, of sizes and rates, and the pixel bar against the software device. */

constexpr int32_t SIDE = MOTECH_BENCH_SIDE;
constexpr uint32_t BLACK = 0xff000000u;
constexpr uint32_t WHITE = 0xffffffffu;
constexpr uint32_t RED = 0xff0000ffu;
constexpr uint32_t GREEN = 0xff00ff00u;
constexpr uint32_t HALF_WHITE = 0xff808080u;
constexpr float HALF = 0.5f;
constexpr uint32_t CHANNEL_MAX = 0xffu;
constexpr uint32_t CHANNEL_BITS = 8;
constexpr uint32_t WORD_BITS = 32;
constexpr int32_t SHOT_SIDE = 2; /* of the rectangles that a size check captures */

#define EXPECT_SHOW(b, cond) MOTECH_TOY_EXPECT((b)->report, cond)

/** A show of the whole bench target on the whole output, one to one. */
static MoTechGpuShow plain_show(void) {
    return (MoTechGpuShow){.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                           .target = MOTECH_BENCH_MAIN,
                           .source = {0, 0, SIDE, SIDE},
                           .dest = {0, 0, SIDE, SIDE},
                           .brightness = 1.0f,
                           .design_width = SIDE,
                           .design_height = SIDE};
}

void motech_bench_show(MoTechBench *b, MoTechGpuShow *show, MoTechGpuRect rect, int status,
                       int line) {
    MoTechGpuReadback capture = motech_bench_readback(b, MOTECH_GPU_NO_NAME, rect);
    show->capture = &capture;
    b->calls = 0;
    int rc = b->api->show(b->api->self, show);
    show->capture = nullptr;
    motech_toy_expect(b->report, rc == status,
                      rc == MOTECH_OK ? "the show has its status" : b->api->error(b->api->self),
                      line);
    motech_toy_expect(b->report, b->calls == 1 && b->status == rc, "done runs once", line);
}

/** Runs a show that captures the whole output. */
static void show_all(MoTechBench *b, MoTechGpuShow *show, int status, int line) {
    motech_bench_show(b, show, (MoTechGpuRect){0, 0, SIDE, SIDE}, status, line);
}

/** Paints MAIN in columns of two colors and OTHER in one color. */
static void paint_targets(MoTechBench *b) {
    static const uint32_t columns[] = {RED, WHITE};
    static const uint32_t plain = GREEN;
    MoTechGpuCommand c = {.kind = MOTECH_GPU_UPLOAD_TARGET};
    c.as.upload = (MoTechGpuUploadCommand){.name = MOTECH_BENCH_MAIN,
                                           .rect = {0, 0, SIDE, SIDE},
                                           .grid_width = 2,
                                           .grid_height = 1,
                                           .pixels = columns,
                                           .pixel_count = 2};
    motech_bench_begin(b);
    motech_bench_add(b, c);
    c.as.upload.name = MOTECH_BENCH_OTHER;
    c.as.upload.grid_width = 1;
    c.as.upload.pixels = &plain;
    c.as.upload.pixel_count = 1;
    motech_bench_add(b, c);
    motech_bench_expect_run(b, __LINE__);
}

/** The color of MAIN at a pixel after paint_targets. */
static uint32_t painted(int32_t x) {
    return x < SIDE / 2 ? RED : WHITE;
}

/** A plain show, both parities of a woven one, a repeated one and one without a target. */
static void check_fields(MoTechBench *b) {
    MoTechGpuShow show = plain_show();
    show_all(b, &show, MOTECH_OK, __LINE__);
    motech_bench_expect_pixel(b, 0, RED, __LINE__);
    motech_bench_expect_pixel(b, (size_t)SIDE - 1, WHITE, __LINE__);
    uint32_t first[MOTECH_BENCH_PIXELS];
    memcpy(first, b->pixels, sizeof first);
    show_all(b, &show, MOTECH_OK, __LINE__);
    EXPECT_SHOW(b, memcmp(first, b->pixels, sizeof first) == 0);
    show.other_field = MOTECH_BENCH_OTHER;
    for (uint32_t linear = 0; linear < 2; linear++) {
        for (uint32_t parity = 0; parity < 2; parity++) {
            show.parity = parity;
            show.linear = linear;
            show_all(b, &show, MOTECH_OK, __LINE__);
            for (int32_t i = 0; i < SIDE * 2; i++) {
                bool own = (uint32_t)(i / SIDE) == parity;
                motech_bench_expect_pixel(b, (size_t)i, own ? painted(i % SIDE) : GREEN, __LINE__);
            }
        }
    }
    show = plain_show();
    show.target = MOTECH_GPU_NO_NAME;
    show_all(b, &show, MOTECH_OK, __LINE__);
    motech_bench_expect_pixel(b, MOTECH_BENCH_PIXELS / 2, BLACK, __LINE__);
}

/** A dest that reaches past two sides of the output, at half brightness. */
static void check_dest(MoTechBench *b) {
    constexpr int32_t left = -4;
    constexpr int32_t top = 6;
    MoTechGpuShow show = plain_show();
    show.source = (MoTechGpuRect){SIDE / 2, 0, SIDE / 2, SIDE}; /* the white half */
    show.dest = (MoTechGpuRect){left, top, SIDE, SIDE * 2};
    show.brightness = HALF;
    show.linear = 1; /* a sample at the edge of the source reads nothing outside it */
    show_all(b, &show, MOTECH_OK, __LINE__);
    for (int32_t i = 0; i < MOTECH_BENCH_PIXELS; i++) {
        bool inside = i % SIDE < SIDE + left && i / SIDE >= top;
        motech_bench_expect_pixel(b, (size_t)i, inside ? HALF_WHITE : BLACK, __LINE__);
    }
}

/** A quad without a texture, a textured one, its key again without texels, and the clip to dest. */
static void check_overlay(MoTechBench *b) {
    static const uint32_t texels[] = {GREEN, WHITE};
    constexpr uint32_t mixed = 0xff8080ffu; /* half white over red */
    constexpr int32_t design = SIDE / 2;
    constexpr float past = 100.0f;
    MoTechGpuOverlayQuad veil = {
        0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, {1.0f, 1.0f, 1.0f, HALF}};
    MoTechGpuOverlayQuad picture = {
        2.0f, 0.0f, 2.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}};
    MoTechGpuOverlayQuad wide = {
        0.0f, 2.0f, past, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, {0.0f, 1.0f, 0.0f, 1.0f}};
    MoTechGpuOverlayRun runs[] = {{.quads = &veil, .quad_count = 1},
                                  {.key = 1,
                                   .texture_width = 2,
                                   .texture_height = 1,
                                   .texels = texels,
                                   .quads = &picture,
                                   .quad_count = 1},
                                  {.quads = &wide, .quad_count = 1}};
    MoTechGpuShow show = plain_show();
    show.design_width = design;
    show.design_height = design;
    show.overlay = runs;
    show.overlay_count = sizeof runs / sizeof runs[0];
    for (int round = 0; round < 2; round++) {
        show_all(b, &show, MOTECH_OK, __LINE__);
        motech_bench_expect_pixel(b, 0, mixed, __LINE__);
        motech_bench_expect_pixel(b, 2, RED, __LINE__);
        motech_bench_expect_pixel(b, SIDE / 2 / 2, GREEN, __LINE__);
        motech_bench_expect_pixel(b, SIDE / 2 - 1, WHITE, __LINE__);
        runs[1].texels = nullptr; /* the device holds the key now */
    }
    show.dest = (MoTechGpuRect){0, 0, SIDE / 2, SIDE};
    show_all(b, &show, MOTECH_OK, __LINE__);
    size_t row = (size_t)SIDE * (size_t)(SIDE / 2 / 2);
    motech_bench_expect_pixel(b, row + (size_t)(SIDE / 2) - 1, GREEN, __LINE__);
    motech_bench_expect_pixel(b, row + (size_t)(SIDE / 2), BLACK, __LINE__);
    runs[1].key = 2;
    show_all(b, &show, MOTECH_ERR_INVALID, __LINE__);
}

/** Shows one run over the painted target with the whole output as its design space. */
static void show_run(MoTechBench *b, const MoTechGpuOverlayRun *run, int status, int line) {
    MoTechGpuShow show = plain_show();
    show.overlay = run;
    show.overlay_count = 1;
    show_all(b, &show, status, line);
}

/** Added light keeps the pixel below, counts by its alpha and stops at white. */
static void check_additive(MoTechBench *b) {
    constexpr uint32_t lit = 0xff0080ffu;    /* half green on red */
    constexpr uint32_t veiled = 0xff008080u; /* half green over red */
    MoTechGpuOverlayQuad quad = {
        .width = (float)SIDE, .height = (float)SIDE, .color = {0.0f, 1.0f, 0.0f, HALF}};
    MoTechGpuOverlayRun run = {.quads = &quad, .quad_count = 1};
    show_run(b, &run, MOTECH_OK, __LINE__);
    motech_bench_expect_pixel(b, 0, veiled, __LINE__);
    run.blend = MOTECH_GPU_OVERLAY_BLEND_ADDITIVE;
    show_run(b, &run, MOTECH_OK, __LINE__);
    motech_bench_expect_pixel(b, 0, lit, __LINE__);
    motech_bench_expect_pixel(b, (size_t)SIDE - 1, WHITE, __LINE__);
    quad.color[1] = HALF;
    quad.color[MOTECH_BENCH_CHANNELS - 1] = 1.0f;
    show_run(b, &run, MOTECH_OK, __LINE__);
    motech_bench_expect_pixel(b, 0, lit, __LINE__);
    run.blend = MOTECH_GPU_OVERLAY_BLEND_ADDITIVE + 1;
    show_run(b, &run, MOTECH_ERR_INVALID, __LINE__);
}

/** A texture of two texels shown twice across the output, before its start, and across its seam. */
static void check_repeat(MoTechBench *b) {
    static const uint32_t texels[] = {GREEN, WHITE};
    constexpr uint64_t key = 0x200;
    constexpr int32_t texel = SIDE / 4; /* output pixels of one texel when it shows twice */
    constexpr uint32_t seam = 0xff70ff70u;
    MoTechGpuOverlayQuad quad = {.width = (float)SIDE,
                                 .height = (float)SIDE,
                                 .u1 = 2.0f,
                                 .v1 = 2.0f,
                                 .color = {1.0f, 1.0f, 1.0f, 1.0f}};
    MoTechGpuOverlayRun run = {.key = key,
                               .texture_width = 2,
                               .texture_height = 1,
                               .texels = texels,
                               .quads = &quad,
                               .quad_count = 1};
    show_run(b, &run, MOTECH_OK, __LINE__);
    for (int32_t x = 0; x < SIDE; x++) { /* clamped, as a zeroed member says */
        motech_bench_expect_pixel(b, (size_t)x, x < texel ? GREEN : WHITE, __LINE__);
    }
    run.repeat = 1;
    for (int round = 0; round < 2; round++) {
        show_run(b, &run, MOTECH_OK, __LINE__);
        for (int32_t x = 0; x < SIDE; x++) {
            motech_bench_expect_pixel(b, (size_t)x, x / texel % 2 == 0 ? GREEN : WHITE, __LINE__);
        }
        quad.u0 = -2.0f; /* the same texels from below 0 up to 0 */
        quad.u1 = 0.0f;
    }
    quad.u0 = 0.0f;
    quad.u1 = 1.0f;
    run.linear = 1;
    show_run(b, &run, MOTECH_OK, __LINE__);
    motech_bench_expect_pixel(b, 0, seam, __LINE__); /* the last texel lies before the first */
    run.repeat = 0;
    show_run(b, &run, MOTECH_OK, __LINE__);
    motech_bench_expect_pixel(b, 0, GREEN, __LINE__);
}

/** Triangles alone, with a color for each corner, after quads, and what a run may not hold. */
static void check_triangles(MoTechBench *b) {
    static const uint32_t indices[] = {0, 1, 2, 2, 1, 3, 0};
    constexpr size_t corners = 4;
    constexpr size_t used = 6;
    constexpr float side = (float)SIDE;
    MoTechGpuOverlayVertex v[] = {{0.0f, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f, 1.0f}},
                                  {side, 0.0f, 1.0f, 0.0f, {0.0f, 1.0f, 0.0f, 1.0f}},
                                  {0.0f, side, 0.0f, 1.0f, {0.0f, 0.0f, 0.0f, 1.0f}},
                                  {side, side, 1.0f, 1.0f, {0.0f, 1.0f, 0.0f, 1.0f}}};
    static_assert(sizeof v / sizeof v[0] == corners, "a square has four corners");
    const MoTechGpuOverlayRun good = {
        .vertices = v, .vertex_count = corners, .indices = indices, .index_count = used};
    MoTechGpuOverlayRun run = good;
    show_run(b, &run, MOTECH_OK, __LINE__);
    for (int32_t i = 0; i < MOTECH_BENCH_PIXELS; i++) { /* both windings draw, and no seam shows */
        float green = ((float)(i % SIDE) + HALF) / side;
        motech_bench_expect_pixel(b, (size_t)i, motech_bench_pack(0.0f, green, 0.0f, 1.0f),
                                  __LINE__);
    }
    MoTechGpuOverlayQuad quad = {.width = side, .height = side, .color = {1.0f, 0.0f, 0.0f, 1.0f}};
    run.quads = &quad;
    run.quad_count = 1;
    run.index_count = MOTECH_GPU_TRIANGLE_VERTICES;
    show_run(b, &run, MOTECH_OK, __LINE__);
    motech_bench_expect_pixel(b, 0, motech_bench_pack(0.0f, HALF / side, 0.0f, 1.0f), __LINE__);
    motech_bench_expect_pixel(b, MOTECH_BENCH_PIXELS - 1, RED, __LINE__);
    run = good;
    run.index_count = used + 1;
    show_run(b, &run, MOTECH_ERR_INVALID, __LINE__);
    run = good;
    run.vertex_count = corners - 1;
    show_run(b, &run, MOTECH_ERR_INVALID, __LINE__);
    run = good;
    run.indices = nullptr;
    show_run(b, &run, MOTECH_ERR_INVALID, __LINE__);
    run = good;
    run.vertices = nullptr;
    show_run(b, &run, MOTECH_ERR_INVALID, __LINE__);
    v[corners - 1].u = NAN;
    show_run(b, &good, MOTECH_ERR_INVALID, __LINE__);
}

/* A warped grid. */

/** Sizes of the warped grid and of the output that shows it. */
enum {
    GRID_COLUMNS = 15,
    GRID_ROWS = 7,
    GRID_CORNERS = (GRID_COLUMNS + 1) * (GRID_ROWS + 1),
    GRID_INDICES = GRID_COLUMNS * GRID_ROWS * 6,
    GRID_SIDE = 32,
    GRID_PIXELS = GRID_SIDE * GRID_SIDE,
    GRID_TEXELS = 8,
    GRID_SHOWS = 4 /* of one check */
};
constexpr uint32_t GRID_MISSES = GRID_PIXELS / 200; /* half a percent */
constexpr float GRID_TURNS = 2.5f;                  /* how often the texture repeats */

/** The grid and the pictures of the device, of the software device and of plain quads. */
typedef struct Grid {
    uint32_t calls;
    uint32_t texels[GRID_TEXELS * GRID_TEXELS];
    uint32_t indices[GRID_INDICES];
    MoTechGpuOverlayVertex vertices[GRID_CORNERS];
    uint32_t pixels[2][GRID_PIXELS];
} Grid;

/** Counts the calls of done. */
static void grid_done(void *user, int status) {
    ((Grid *)user)->calls += status == MOTECH_OK ? 1u : 0u;
}

/** Fills the texture with soft waves, so a small step gives nearly the same color. */
static void fill_waves(Grid *g) {
    constexpr float turn = 6.2831853f / (float)GRID_TEXELS;
    for (int32_t i = 0; i < GRID_TEXELS * GRID_TEXELS; i++) {
        int32_t column = i % GRID_TEXELS;
        int32_t row = i / GRID_TEXELS;
        float across = HALF + HALF * sinf((float)column * turn);
        float down = HALF + HALF * cosf((float)row * turn);
        g->texels[i] = motech_bench_pack(across, down, HALF, 1.0f);
    }
}

/** Places the corners of the grid, pushed aside by `warp` design units, and joins its cells. */
static void fill_grid(Grid *g, float warp) {
    constexpr float cell = (float)GRID_SIDE / (float)GRID_COLUMNS;
    constexpr float line = (float)GRID_SIDE / (float)GRID_ROWS;
    static const uint32_t cell_corners[] = {
        0, 1, GRID_COLUMNS + 1, GRID_COLUMNS + 1, 1, GRID_COLUMNS + 2};
    for (int32_t i = 0; i < GRID_CORNERS; i++) {
        int32_t across = i % (GRID_COLUMNS + 1);
        int32_t down = i / (GRID_COLUMNS + 1);
        float column = (float)across;
        float row = (float)down;
        g->vertices[i] = (MoTechGpuOverlayVertex){.x = column * cell + warp * sinf(row),
                                                  .y = row * line + warp * cosf(column),
                                                  .u = column / (float)GRID_COLUMNS * GRID_TURNS,
                                                  .v = row / (float)GRID_ROWS * GRID_TURNS,
                                                  .color = {1.0f, 1.0f, 1.0f, 1.0f}};
    }
    constexpr size_t each = sizeof cell_corners / sizeof cell_corners[0];
    for (size_t i = 0; i < GRID_INDICES; i++) {
        size_t at = i / each;
        size_t first = at / GRID_COLUMNS * (GRID_COLUMNS + 1) + at % GRID_COLUMNS;
        g->indices[i] = (uint32_t)first + cell_corners[i % each];
    }
}

/** Shows the grid, or with `quad` one quad with the same texture, on a black output. */
static int show_grid(Grid *g, const MoTechGpuApi *api, const MoTechGpuOverlayQuad *quad,
                     uint32_t *pixels) {
    constexpr uint64_t key = 0x201;
    MoTechGpuOverlayRun run = {.key = key,
                               .texture_width = GRID_TEXELS,
                               .texture_height = GRID_TEXELS,
                               .texels = g->texels,
                               .linear = 1,
                               .repeat = 1,
                               .quads = quad,
                               .quad_count = (size_t)(quad != nullptr),
                               .vertices = g->vertices,
                               .vertex_count = GRID_CORNERS,
                               .indices = g->indices,
                               .index_count = quad ? 0 : GRID_INDICES};
    MoTechGpuRect all = {0, 0, GRID_SIDE, GRID_SIDE};
    MoTechGpuReadback capture = {MOTECH_GPU_NO_NAME, all, pixels, GRID_PIXELS, grid_done, g};
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                          .dest = all,
                          .design_width = GRID_SIDE,
                          .design_height = GRID_SIDE,
                          .overlay = &run,
                          .overlay_count = 1,
                          .capture = &capture};
    return api->show(api->self, &show);
}

/** True when both pictures of a grid agree and most of the output is drawn. */
static bool grids_agree(const Grid *g) {
    uint32_t misses = 0;
    uint32_t drawn = 0;
    for (size_t i = 0; i < GRID_PIXELS; i++) {
        misses += motech_bench_past_bar(g->pixels[0][i], g->pixels[1][i]) ? 1u : 0u;
        drawn += g->pixels[1][i] != BLACK ? 1u : 0u;
    }
    return misses <= GRID_MISSES && drawn > GRID_PIXELS / 2;
}

/** A flat grid is one quad, and a warped one is that of the software device. */
static void check_grid(MoTechBench *b) {
    static const MoTechGpuOverlayQuad whole = {.width = GRID_SIDE,
                                               .height = GRID_SIDE,
                                               .u1 = GRID_TURNS,
                                               .v1 = GRID_TURNS,
                                               .color = {1.0f, 1.0f, 1.0f, 1.0f}};
    constexpr float warp = 1.7f;
    Grid *g = (Grid *)calloc(1, sizeof(Grid));
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    EXPECT_SHOW(b, g && soft);
    if (g && soft) {
        const MoTechGpuApi *reference = motech_gpu_soft_api(soft);
        EXPECT_SHOW(b, motech_gpu_soft_set_output(soft, GRID_SIDE, GRID_SIDE) == MOTECH_OK);
        EXPECT_SHOW(b, b->stage->set_output(b->stage->user, GRID_SIDE, GRID_SIDE) == MOTECH_OK);
        fill_waves(g);
        fill_grid(g, 0.0f);
        EXPECT_SHOW(b, show_grid(g, b->api, nullptr, g->pixels[0]) == MOTECH_OK);
        EXPECT_SHOW(b, show_grid(g, b->api, &whole, g->pixels[1]) == MOTECH_OK);
        EXPECT_SHOW(b, grids_agree(g));
        fill_grid(g, warp);
        EXPECT_SHOW(b, show_grid(g, b->api, nullptr, g->pixels[0]) == MOTECH_OK);
        EXPECT_SHOW(b, show_grid(g, reference, nullptr, g->pixels[1]) == MOTECH_OK);
        EXPECT_SHOW(b, grids_agree(g));
        EXPECT_SHOW(b, g->calls == GRID_SHOWS);
        EXPECT_SHOW(b, b->stage->set_output(b->stage->user, SIDE, SIDE) == MOTECH_OK);
    }
    motech_gpu_soft_destroy(soft);
    free(g);
}

/** The refusals of a show. */
static void check_show_refusals(MoTechBench *b) {
    MoTechGpuShow show = plain_show();
    show.target = MOTECH_BENCH_FREE;
    show_all(b, &show, MOTECH_ERR_NOT_FOUND, __LINE__);
    show = plain_show();
    show.other_field = MOTECH_BENCH_FREE;
    show_all(b, &show, MOTECH_ERR_NOT_FOUND, __LINE__);
    show = plain_show();
    show.source.width = SIDE + 1;
    show_all(b, &show, MOTECH_ERR_INVALID, __LINE__);
    show = plain_show();
    show.brightness = 2.0f;
    show_all(b, &show, MOTECH_ERR_INVALID, __LINE__);
    static const float unlit[] = {NAN, INFINITY, -INFINITY};
    for (size_t i = 0; i < sizeof unlit / sizeof unlit[0]; i++) {
        show = plain_show();
        show.brightness = unlit[i];
        show_all(b, &show, MOTECH_ERR_INVALID, __LINE__);
    }
    MoTechGpuOverlayQuad quad = {.x = NAN, .width = 1.0f, .height = 1.0f};
    MoTechGpuOverlayRun run = {.quads = &quad, .quad_count = 1};
    show = plain_show();
    show.overlay = &run;
    show.overlay_count = 1;
    show_all(b, &show, MOTECH_ERR_INVALID, __LINE__);
    quad.x = 0.0f;
    quad.color[0] = INFINITY;
    show_all(b, &show, MOTECH_ERR_INVALID, __LINE__);
    show = plain_show();
    show.dest.height = 0;
    show_all(b, &show, MOTECH_ERR_INVALID, __LINE__);
    show = plain_show();
    motech_bench_show(b, &show, (MoTechGpuRect){1, 0, SIDE, 1}, MOTECH_ERR_INVALID, __LINE__);
    EXPECT_SHOW(b, b->api->show(b->api->self, &show) == MOTECH_OK); /* without a capture */
}

/* The pixel bar. */

/** Sizes of the pixel bar. */
enum { BAR_SIDE = 64, BAR_PIXELS = BAR_SIDE * BAR_SIDE, BAR_TRIANGLES = 48, BAR_TEXELS = 8 };
constexpr float TEXEL_RANGE = 16777215.0f;        /* the three color bytes */
constexpr uint32_t BAR_STEPS = 8;                 /* of 255 for each channel */
constexpr uint32_t BAR_MISSES = BAR_PIXELS / 200; /* half a percent */
constexpr size_t BAR_VERTICES = (size_t)BAR_TRIANGLES * MOTECH_GPU_TRIANGLE_VERTICES;

/** The random numbers of one corner. */
enum BarNumber : size_t { N_W, N_X, N_Y, N_Z, N_S, N_T, N_R, N_G, N_B, N_A, N_FOG, BAR_NUMBERS };

/** The picture both devices draw. */
typedef struct Bar {
    uint64_t random;
    uint32_t calls;
    uint32_t texels[BAR_TEXELS * BAR_TEXELS];
    MoTechGpuVertex vertices[BAR_VERTICES];
    MoTechGpuDraw draws[BAR_TRIANGLES];
    uint32_t pixels[2][BAR_PIXELS];
} Bar;

/** Draws the next number of 0 to 1 from the bar. */
static float next_unit(Bar *bar) {
    constexpr uint64_t step = 0x9e3779b97f4a7c15u;
    constexpr uint64_t mix = 0xbf58476d1ce4e5b9u;
    constexpr uint32_t fold = 31;
    constexpr uint32_t drop = 40;
    constexpr float scale = 1.0f / 16777216.0f; /* 24 bits */
    bar->random += step;
    uint64_t x = (bar->random ^ (bar->random >> fold)) * mix;
    return (float)((x ^ (x >> fold)) >> drop) * scale;
}

/** Fills one triangle, every second one in clip space with its own w at each corner. */
static void bar_triangle(Bar *bar, uint32_t index) {
    bool clip = index % 2 == 1;
    MoTechGpuPipeline p = motech_bench_pipeline();
    p.space = clip ? MOTECH_GPU_SPACE_CLIP : MOTECH_GPU_SPACE_TARGET;
    p.textured = next_unit(bar) > HALF ? 1 : 0;
    p.sampler.linear = 1;
    p.fog = next_unit(bar) > HALF ? 1 : 0;
    p.fog_color[2] = 1.0f;
    p.depth_test = 1;
    p.depth_write = 1;
    p.depth_compare = MOTECH_GPU_COMPARE_GREATER_EQUAL;
    p.blend = (MoTechGpuBlend){next_unit(bar) > HALF ? 1u : 0u,
                               MOTECH_GPU_BLEND_ADD,
                               MOTECH_GPU_FACTOR_SOURCE_ALPHA,
                               MOTECH_GPU_FACTOR_ONE_MINUS_SOURCE_ALPHA,
                               0.0f,
                               1.0f};
    uint32_t first = index * MOTECH_GPU_TRIANGLE_VERTICES;
    bar->draws[index] = (MoTechGpuDraw){p, first, MOTECH_GPU_TRIANGLE_VERTICES};
    for (uint32_t i = 0; i < MOTECH_GPU_TRIANGLE_VERTICES; i++) {
        float n[BAR_NUMBERS];
        for (size_t k = 0; k < BAR_NUMBERS; k++) {
            n[k] = next_unit(bar);
        }
        float w = clip ? 1.0f + n[N_W] : 1.0f;
        float x = n[N_X];
        float y = n[N_Y];
        if (clip) {
            x = (x * 2.0f - 1.0f) * w;
            y = (y * 2.0f - 1.0f) * w;
        } else {
            x *= (float)BAR_SIDE;
            y *= (float)BAR_SIDE;
        }
        bar->vertices[first + i] = (MoTechGpuVertex){.x = x,
                                                     .y = y,
                                                     .z = n[N_Z] * w,
                                                     .w = w,
                                                     .s = n[N_S],
                                                     .t = n[N_T],
                                                     .q = 1.0f,
                                                     .r = n[N_R],
                                                     .g = n[N_G],
                                                     .b = n[N_B],
                                                     .a = n[N_A],
                                                     .fog = n[N_FOG]};
    }
}

/** Counts the calls of the bar. */
static void bar_done(void *user, int status) {
    Bar *bar = (Bar *)user;
    bar->calls += status == MOTECH_OK ? 1u : 0u;
}

/** Draws the bar on a device and reads it. */
static int bar_draw(Bar *bar, const MoTechGpuApi *api, uint32_t *pixels) {
    constexpr uint32_t color = MOTECH_BENCH_FREE;
    constexpr uint32_t depth = MOTECH_BENCH_TEXTURE + 1;
    constexpr uint32_t texture = MOTECH_BENCH_TEXTURE + 2;
    MoTechGpuRect all = {0, 0, BAR_SIDE, BAR_SIDE};
    for (size_t i = 0; i < BAR_TRIANGLES; i++) {
        bar->draws[i].pipeline.sampler.texture = texture;
    }
    MoTechGpuCommand commands[] = {
        {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {color, BAR_SIDE, BAR_SIDE, 0}},
        {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {depth, BAR_SIDE, BAR_SIDE, 1}},
        {.kind = MOTECH_GPU_CREATE_TEXTURE, .as.texture = {texture, BAR_TEXELS, BAR_TEXELS, 1}},
        {.kind = MOTECH_GPU_UPLOAD_TEXTURE,
         .as.upload = {.name = texture,
                       .rect = {0, 0, BAR_TEXELS, BAR_TEXELS},
                       .pixels = bar->texels,
                       .pixel_count = (size_t)BAR_TEXELS * BAR_TEXELS}},
        {.kind = MOTECH_GPU_PASS,
         .as.pass = {.color = color,
                     .depth = depth,
                     .clears_color = 1,
                     .clear_color = BLACK,
                     .clears_depth = 1,
                     .draws = bar->draws,
                     .draw_count = BAR_TRIANGLES}},
        {.kind = MOTECH_GPU_READBACK,
         .as.readback = {color, all, pixels, BAR_PIXELS, bar_done, bar}},
        {.kind = MOTECH_GPU_DESTROY_TEXTURE, .as.texture = {.texture = texture}},
        {.kind = MOTECH_GPU_DESTROY_TARGET, .as.target = {.target = depth}},
        {.kind = MOTECH_GPU_DESTROY_TARGET, .as.target = {.target = color}}};
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), commands,
                          sizeof commands / sizeof commands[0], bar->vertices, BAR_VERTICES};
    return api->replay(api->self, &list);
}

bool motech_bench_past_bar(uint32_t a, uint32_t b) {
    bool past = false;
    for (uint32_t shift = 0; shift < WORD_BITS; shift += CHANNEL_BITS) {
        uint32_t x = (a >> shift) & CHANNEL_MAX;
        uint32_t y = (b >> shift) & CHANNEL_MAX;
        past = past || x > y + BAR_STEPS || y > x + BAR_STEPS;
    }
    return past;
}

/** Draws one picture on the device and on the software device and compares them. */
static void check_bar(MoTechBench *b) {
    Bar *bar = (Bar *)calloc(1, sizeof(Bar));
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    EXPECT_SHOW(b, bar && soft);
    if (bar && soft) {
        for (size_t i = 0; i < sizeof bar->texels / sizeof bar->texels[0]; i++) {
            bar->texels[i] = BLACK | (uint32_t)(next_unit(bar) * TEXEL_RANGE);
        }
        for (uint32_t i = 0; i < BAR_TRIANGLES; i++) {
            bar_triangle(bar, i);
        }
        EXPECT_SHOW(b, bar_draw(bar, b->api, bar->pixels[0]) == MOTECH_OK);
        EXPECT_SHOW(b, bar_draw(bar, motech_gpu_soft_api(soft), bar->pixels[1]) == MOTECH_OK);
        EXPECT_SHOW(b, bar->calls == 2);
        uint32_t misses = 0;
        uint32_t drawn = 0;
        for (size_t i = 0; i < BAR_PIXELS; i++) {
            misses += motech_bench_past_bar(bar->pixels[0][i], bar->pixels[1][i]) ? 1u : 0u;
            drawn += bar->pixels[1][i] != BLACK ? 1u : 0u;
        }
        EXPECT_SHOW(b, misses <= BAR_MISSES);
        EXPECT_SHOW(b, drawn > BAR_PIXELS / 2);
    }
    motech_gpu_soft_destroy(soft);
    free(bar);
}

void motech_conformance_gpu_shows(MoTechBench *b) {
    EXPECT_SHOW(b, b->stage->set_output(b->stage->user, SIDE, SIDE) == MOTECH_OK);
    paint_targets(b);
    check_fields(b);
    check_dest(b);
    check_overlay(b);
    check_additive(b);
    check_repeat(b);
    check_triangles(b);
    check_grid(b);
    check_show_refusals(b);
    motech_conformance_gpu_fields(b);
    check_bar(b);
}

/* Sizes. */

/** The color of a cell of the size picture. */
static uint32_t cell_color(int32_t column, int32_t row) {
    constexpr uint32_t step = 16;
    return BLACK | ((uint32_t)column * step) | (((uint32_t)row * step) << CHANNEL_BITS);
}

/** The cell that an output pixel shows along one axis. */
static int32_t cell_at(int32_t pixel, int32_t output, int32_t target) {
    int64_t source = ((int64_t)pixel * 2 + 1) * target / ((int64_t)output * 2);
    return (int32_t)(source * SIDE / target);
}

/** Creates the target of a size and fills it with cells. */
static void paint_cells(MoTechBench *b, const MoTechConformanceGpuSize *size) {
    uint32_t cells[MOTECH_BENCH_PIXELS];
    for (int32_t i = 0; i < MOTECH_BENCH_PIXELS; i++) {
        cells[i] = cell_color(i % SIDE, i / SIDE);
    }
    MoTechGpuCommand c = {.kind = MOTECH_GPU_UPLOAD_TARGET};
    c.as.upload = (MoTechGpuUploadCommand){.name = MOTECH_BENCH_OTHER,
                                           .rect = {0, 0, size->target_width, size->target_height},
                                           .grid_width = SIDE,
                                           .grid_height = SIDE,
                                           .pixels = cells,
                                           .pixel_count = MOTECH_BENCH_PIXELS};
    motech_bench_begin(b);
    motech_bench_target(b, MOTECH_BENCH_OTHER, size->target_width, size->target_height);
    motech_bench_add(b, c);
    motech_bench_expect_run(b, __LINE__);
}

/** Destroys the target of a size or a rate. */
static void drop_target(MoTechBench *b) {
    MoTechGpuCommand c = {.kind = MOTECH_GPU_DESTROY_TARGET};
    c.as.target.target = MOTECH_BENCH_OTHER;
    motech_bench_begin(b);
    motech_bench_add(b, c);
    motech_bench_expect_run(b, __LINE__);
}

/** True when a size has room for the shots and a target to show. */
static bool size_usable(const MoTechConformanceGpuSize *size) {
    bool output = size && size->output_width >= SHOT_SIDE && size->output_height >= SHOT_SIDE;
    return output && size->target_width >= 1 && size->target_height >= 1;
}

int motech_conformance_gpu_size(MoTechConformance *report, const MoTechConformanceGpu *stage,
                                const MoTechConformanceGpuSize *size) {
    constexpr size_t PLACES = 5;
    if (!report) {
        return MOTECH_ERR_INVALID;
    }
    MoTechBench *b = size_usable(size) ? motech_bench_create(report, stage) : nullptr;
    MOTECH_TOY_EXPECT(report, b != nullptr);
    if (!b) {
        return motech_toy_verdict(report);
    }
    int32_t right = size->output_width - SHOT_SIDE;
    int32_t bottom = size->output_height - SHOT_SIDE;
    const MoTechGpuRect shots[PLACES] = {{0, 0, SHOT_SIDE, SHOT_SIDE},
                                         {right, 0, SHOT_SIDE, SHOT_SIDE},
                                         {0, bottom, SHOT_SIDE, SHOT_SIDE},
                                         {right, bottom, SHOT_SIDE, SHOT_SIDE},
                                         {right / 2, bottom / 2, SHOT_SIDE, SHOT_SIDE}};
    MoTechGpuLimits limits = {.table = MOTECH_TABLE_HEADER(MoTechGpuLimits)};
    EXPECT_SHOW(b, b->api->limits(b->api->self, &limits) == MOTECH_OK);
    bool fits =
        size->output_width <= limits.output_side && size->output_height <= limits.output_side;
    EXPECT_SHOW(b, stage->set_output(stage->user, size->output_width, size->output_height) ==
                       MOTECH_OK);
    paint_cells(b, size);
    MoTechGpuShow show = plain_show();
    show.target = MOTECH_BENCH_OTHER;
    show.source = (MoTechGpuRect){0, 0, size->target_width, size->target_height};
    show.dest = (MoTechGpuRect){0, 0, size->output_width, size->output_height};
    for (size_t i = 0; i < PLACES; i++) {
        motech_bench_show(b, &show, shots[i], fits ? MOTECH_OK : MOTECH_ERR_FULL, __LINE__);
        for (int32_t k = 0; fits && k < SHOT_SIDE * SHOT_SIDE; k++) {
            int32_t column =
                cell_at(shots[i].x + k % SHOT_SIDE, size->output_width, size->target_width);
            int32_t row =
                cell_at(shots[i].y + k / SHOT_SIDE, size->output_height, size->target_height);
            motech_bench_expect_pixel(b, (size_t)k, cell_color(column, row), __LINE__);
        }
    }
    drop_target(b);
    motech_bench_destroy(b);
    return motech_toy_verdict(report);
}

/* Rates. */

/** The rows of the rate target: a row that adds up, and a row with the number of the last list. */
enum RateRow : int32_t { ROW_SUM, ROW_LAST, RATE_ROWS };
constexpr uint32_t ONCE = 64; /* what one run of a list adds to its column */

/** Draws list `index`: it adds to its own column and writes its number over the whole last row. */
static void run_list(MoTechBench *b, uint32_t index, uint32_t lists) {
    MoTechGpuPipeline adds = motech_bench_pipeline();
    adds.blend = (MoTechGpuBlend){
        1, MOTECH_GPU_BLEND_ADD, MOTECH_GPU_FACTOR_ONE, MOTECH_GPU_FACTOR_ONE, 0.0f, 1.0f};
    MoTechGpuPipeline sets = motech_bench_pipeline();
    MoTechBenchLook look = motech_bench_look((float)ONCE / (float)CHANNEL_MAX, 0.0f, 0.0f, 1.0f);
    motech_bench_begin(b);
    motech_bench_quad(b, &adds, (MoTechGpuRect){(int32_t)index, ROW_SUM, 1, 1}, &look);
    look = motech_bench_look((float)index / (float)CHANNEL_MAX, 0.0f, 0.0f, 1.0f);
    motech_bench_quad(b, &sets, (MoTechGpuRect){0, ROW_LAST, (int32_t)lists, 1}, &look);
    motech_bench_pass(b, BLACK, 0.0f);
    MoTechGpuPassCommand *pass = &b->commands[0].as.pass;
    pass->color = MOTECH_BENCH_OTHER;
    pass->depth = MOTECH_GPU_NO_NAME;
    pass->clears_color = index == 0 ? 1 : 0;
    pass->clears_depth = 0;
    motech_bench_read(b, MOTECH_BENCH_OTHER, (MoTechGpuRect){(int32_t)index, ROW_LAST, 1, 1});
    motech_bench_expect_run(b, __LINE__);
    EXPECT_SHOW(b, (b->pixels[0] & CHANNEL_MAX) == index);
}

/** One second: every show first runs the lists that are due, then shows the newest picture. */
static void run_second(MoTechBench *b, uint32_t shows, uint32_t lists) {
    MoTechGpuShow show = plain_show();
    show.target = MOTECH_BENCH_OTHER;
    show.source = (MoTechGpuRect){0, 0, (int32_t)lists, RATE_ROWS};
    show.dest = show.source;
    uint32_t ran = 0;
    uint32_t last[RATE_ROWS] = {0};
    bool newest = true;
    bool repeats = true;
    for (uint32_t i = 0; i < shows; i++) {
        uint32_t due = (uint32_t)((uint64_t)i * lists / shows) + 1;
        bool fresh = ran < due;
        while (ran < due) {
            run_list(b, ran++, lists);
        }
        motech_bench_show(b, &show, (MoTechGpuRect){(int32_t)ran - 1, 0, 1, RATE_ROWS}, MOTECH_OK,
                          __LINE__);
        newest = newest && (b->pixels[ROW_LAST] & CHANNEL_MAX) == ran - 1;
        if (repeats) {
            repeats = fresh || memcmp(last, b->pixels, sizeof last) == 0;
        }
        memcpy(last, b->pixels, sizeof last);
    }
    while (ran < lists) {
        run_list(b, ran++, lists);
    }
    EXPECT_SHOW(b, newest);
    EXPECT_SHOW(b, repeats);
}

int motech_conformance_gpu_rate(MoTechConformance *report, const MoTechConformanceGpu *stage,
                                uint32_t shows, uint32_t lists) {
    if (!report) {
        return MOTECH_ERR_INVALID;
    }
    bool sizes = shows > 0 && lists > 0 && lists < CHANNEL_MAX;
    MoTechBench *b = sizes ? motech_bench_create(report, stage) : nullptr;
    MOTECH_TOY_EXPECT(report, b != nullptr);
    if (!b) {
        return motech_toy_verdict(report);
    }
    EXPECT_SHOW(b, stage->set_output(stage->user, (int32_t)lists, RATE_ROWS) == MOTECH_OK);
    motech_bench_begin(b);
    motech_bench_target(b, MOTECH_BENCH_OTHER, (int32_t)lists, RATE_ROWS);
    motech_bench_expect_run(b, __LINE__);
    run_second(b, shows, lists);
    motech_bench_begin(b);
    motech_bench_read(b, MOTECH_BENCH_OTHER, (MoTechGpuRect){0, ROW_SUM, (int32_t)lists, 1});
    motech_bench_expect_run(b, __LINE__);
    for (uint32_t i = 0; i < lists; i++) {
        motech_bench_expect_pixel(b, i, BLACK | ONCE, __LINE__); /* each list ran once */
    }
    drop_target(b);
    motech_bench_destroy(b);
    return motech_toy_verdict(report);
}

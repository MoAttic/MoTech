#include <math.h>
#include <stdlib.h>

#include "conformance_gpu.h"
#include "conformance_toy.h"

/**
 * @module Checks overlay runs that draw a distance field, against a formula and against the
 * software device. A device MUST refuse a spread that is negative or not finite.
 */

/* The checks of overlay runs whose texture is a distance field: a ramp against the formula, plain
 * runs of the same texture, the refusals, and glyphs against the software device. */

constexpr int32_t SIDE = MOTECH_BENCH_SIDE;
constexpr float HALF = 0.5f;
constexpr float CHANNEL_MAX = 255.0f;
constexpr uint32_t CHANNEL_MASK = 0xffu;
constexpr uint32_t CHANNEL_BITS = 8;
constexpr uint32_t ALPHA_SHIFT = 24;
constexpr float EDGE = 128.0f;
constexpr float SPREAD = 4.0f;

#define EXPECT_FIELD(b, cond) MOTECH_TOY_EXPECT((b)->report, cond)

/** The textures of the checks. */
enum FieldKey : uint64_t { KEY_RAMP = 0x100, KEY_GLYPH };

/* The ramp. */

/** The ramp grows by the same number for each column and for each row, so it has a formula. */
enum { RAMP_WIDTH = 8, RAMP_HEIGHT = 4, RAMP_FIRST = 16, RAMP_COLUMN = 28, RAMP_ROW = 8 };
constexpr uint32_t RAMP_RGB = 0x804020u; /* a field that reads it draws another color */

/** The color of the quads of the ramp. */
enum Channel : size_t { RED, GREEN, BLUE, ALPHA, CHANNELS };
static const float RAMP_COLOR[CHANNELS] = {1.0f, 0.5f, 0.25f, 0.75f};

/** One size of the ramp in output pixels for each texel. */
typedef struct RampCase {
    float scale_x, scale_y;
    float spread;
    bool mirrored; /* the right column is on the left */
} RampCase;

static const RampCase RAMP_CASES[] = {{0.5f, 0.5f, SPREAD, false}, {1.0f, 1.0f, SPREAD, false},
                                      {3.0f, 3.0f, SPREAD, false}, {3.0f, 1.0f, SPREAD, false},
                                      {1.0f, 3.0f, SPREAD, false}, {3.0f, 3.0f, SPREAD, true},
                                      {0.5f, 0.5f, 0.25f, false},  {3.0f, 3.0f, 0.25f, false}};

/** Fills the texels of the ramp. */
static void fill_ramp(uint32_t texels[RAMP_WIDTH * RAMP_HEIGHT]) {
    for (uint32_t i = 0; i < RAMP_WIDTH * RAMP_HEIGHT; i++) {
        uint32_t distance = RAMP_FIRST + i % RAMP_WIDTH * RAMP_COLUMN + i / RAMP_WIDTH * RAMP_ROW;
        texels[i] = distance << ALPHA_SHIFT | RAMP_RGB;
    }
}

/** Shows the whole ramp in the middle of a black output. The design space is half the output. */
static void show_ramp(MoTechBench *b, const RampCase *c, MoTechGpuOverlayRun run, int line) {
    uint32_t texels[RAMP_WIDTH * RAMP_HEIGHT];
    fill_ramp(texels);
    float width = (float)RAMP_WIDTH * c->scale_x * HALF;
    float height = (float)RAMP_HEIGHT * c->scale_y * HALF;
    float left_u = c->mirrored ? 1.0f : 0.0f;
    MoTechGpuOverlayQuad quad = {
        .x = ((float)SIDE * HALF - width) * HALF,
        .y = ((float)SIDE * HALF - height) * HALF,
        .width = width,
        .height = height,
        .u0 = left_u,
        .u1 = 1.0f - left_u,
        .v1 = 1.0f,
        .color = {RAMP_COLOR[RED], RAMP_COLOR[GREEN], RAMP_COLOR[BLUE], RAMP_COLOR[ALPHA]}};
    run.key = KEY_RAMP;
    run.texture_width = RAMP_WIDTH;
    run.texture_height = RAMP_HEIGHT;
    run.texels = texels;
    run.quads = &quad;
    run.quad_count = 1;
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                          .dest = {0, 0, SIDE, SIDE},
                          .design_width = SIDE / 2,
                          .design_height = SIDE / 2,
                          .overlay = &run,
                          .overlay_count = 1};
    motech_bench_show(b, &show, (MoTechGpuRect){0, 0, SIDE, SIDE}, MOTECH_OK, line);
}

/** The place in texels that the center of an output pixel shows along one axis. */
static float ramp_place(int32_t pixel, float texels, float scale) {
    float first = ((float)SIDE - texels * scale) * HALF;
    return ((float)pixel + HALF - first) / scale;
}

/** The cover of an output pixel by the formula, or 0 outside of the quad. */
static float ramp_cover(const RampCase *c, int32_t x, int32_t y) {
    float u = ramp_place(x, RAMP_WIDTH, c->scale_x);
    float v = ramp_place(y, RAMP_HEIGHT, c->scale_y);
    bool off_columns = u < 0.0f || u > (float)RAMP_WIDTH;
    if (off_columns || v < 0.0f || v > (float)RAMP_HEIGHT) {
        return 0.0f;
    }
    u = c->mirrored ? (float)RAMP_WIDTH - u : u;
    /* between the centers of its texels the ramp is linear, and past the last ones it is flat */
    float column = fminf(fmaxf(u - HALF, 0.0f), (float)(RAMP_WIDTH - 1));
    float row = fminf(fmaxf(v - HALF, 0.0f), (float)(RAMP_HEIGHT - 1));
    float distance = (float)RAMP_FIRST + column * (float)RAMP_COLUMN + row * (float)RAMP_ROW;
    float step = fmaxf(1.0f / c->scale_x, 1.0f / c->scale_y);
    float range = fmaxf(1.0f, 2.0f * c->spread / step);
    return fminf(fmaxf((distance - EDGE) / CHANNEL_MAX * range + HALF, 0.0f), 1.0f);
}

/** Draws the ramp at every size, with both filters, against the formula. */
static void check_ramp(MoTechBench *b) {
    for (size_t i = 0; i < sizeof RAMP_CASES / sizeof RAMP_CASES[0]; i++) {
        const RampCase *c = &RAMP_CASES[i];
        for (uint32_t linear = 0; linear < 2; linear++) {
            show_ramp(b, c, (MoTechGpuOverlayRun){.linear = linear, .field_spread = c->spread},
                      __LINE__);
            for (int32_t k = 0; k < MOTECH_BENCH_PIXELS; k++) {
                float a = RAMP_COLOR[ALPHA] * ramp_cover(c, k % SIDE, k / SIDE);
                uint32_t want = motech_bench_pack(RAMP_COLOR[RED] * a, RAMP_COLOR[GREEN] * a,
                                                  RAMP_COLOR[BLUE] * a, 1.0f);
                motech_bench_expect_pixel(b, (size_t)k, want, __LINE__);
            }
        }
    }
}

/** Draws the key of the ramp without a spread, which gives its texels as they are. */
static void check_plain(MoTechBench *b) {
    static const RampCase c = {1.0f, 1.0f, 0.0f, false};
    constexpr int32_t left = (SIDE - RAMP_WIDTH) / 2;
    constexpr int32_t top = (SIDE - RAMP_HEIGHT) / 2;
    uint32_t texels[RAMP_WIDTH * RAMP_HEIGHT];
    fill_ramp(texels);
    for (uint32_t linear = 0; linear < 2; linear++) {
        show_ramp(b, &c, (MoTechGpuOverlayRun){.linear = linear}, __LINE__);
        for (int32_t i = 0; i < RAMP_WIDTH * RAMP_HEIGHT; i++) {
            float part[CHANNELS];
            for (uint32_t k = 0; k < CHANNELS; k++) {
                uint32_t value = texels[i] >> (k * CHANNEL_BITS) & CHANNEL_MASK;
                part[k] = (float)value / CHANNEL_MAX * RAMP_COLOR[k];
            }
            size_t at =
                (size_t)(top + i / RAMP_WIDTH) * (size_t)SIDE + (size_t)(left + i % RAMP_WIDTH);
            uint32_t want = motech_bench_pack(part[RED] * part[ALPHA], part[GREEN] * part[ALPHA],
                                              part[BLUE] * part[ALPHA], 1.0f);
            motech_bench_expect_pixel(b, at, want, __LINE__);
        }
    }
}

/** A spread that is negative or not finite, and a spread without a texture. */
static void check_field_refusals(MoTechBench *b) {
    static const float refused[] = {-SPREAD, NAN, INFINITY, -INFINITY};
    MoTechGpuOverlayQuad quad = {.width = 1.0f, .height = 1.0f};
    MoTechGpuOverlayRun run = {.key = KEY_RAMP, .quads = &quad, .quad_count = 1};
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                          .dest = {0, 0, SIDE, SIDE},
                          .design_width = SIDE,
                          .design_height = SIDE,
                          .overlay = &run,
                          .overlay_count = 1};
    MoTechGpuRect one = {0, 0, 1, 1};
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        run.field_spread = refused[i];
        motech_bench_show(b, &show, one, MOTECH_ERR_INVALID, __LINE__);
    }
    run.field_spread = SPREAD;
    motech_bench_show(b, &show, one, MOTECH_OK, __LINE__); /* the device holds the key */
    run.key = 0;
    motech_bench_show(b, &show, one, MOTECH_ERR_INVALID, __LINE__);
    run.field_spread = 0.0f;
    motech_bench_show(b, &show, one, MOTECH_OK, __LINE__);
}

/* Glyphs against the software device. */

/** Sizes of the glyph picture. */
enum {
    GLYPH_SIDE = 16,
    GLYPH_TEXELS = GLYPH_SIDE * GLYPH_SIDE,
    GLYPH_QUADS = 24,
    GLYPH_RUNS = 3,
    SHEET_SIDE = 64,
    SHEET_PIXELS = SHEET_SIDE * SHEET_SIDE,
    SHEET_MISSES = SHEET_PIXELS / 200, /* half a percent */
    SHEET_DRAWN = SHEET_PIXELS / 4
};

/** The picture both devices draw. */
typedef struct Sheet {
    uint32_t calls;
    uint32_t texels[GLYPH_TEXELS];
    MoTechGpuOverlayQuad quads[GLYPH_QUADS];
    uint32_t pixels[2][SHEET_PIXELS];
} Sheet;

/** Fills the texels with the distance to a circle. */
static void fill_glyph(uint32_t texels[GLYPH_TEXELS]) {
    constexpr float middle = (float)GLYPH_SIDE * HALF;
    constexpr float radius = 5.0f;
    constexpr uint32_t white = 0xffffffu;
    for (int32_t i = 0; i < GLYPH_TEXELS; i++) {
        int32_t column = i % GLYPH_SIDE;
        int32_t row = i / GLYPH_SIDE;
        float x = (float)column + HALF - middle;
        float y = (float)row + HALF - middle;
        float inside = (radius - hypotf(x, y)) / (2.0f * SPREAD);
        float distance = fminf(fmaxf(EDGE + inside * CHANNEL_MAX, 0.0f), CHANNEL_MAX);
        texels[i] = (uint32_t)(distance + HALF) << ALPHA_SHIFT | white;
    }
}

/** Places the quads at sizes from half to three times the glyph, off the pixel grid. */
static void place_glyphs(MoTechGpuOverlayQuad quads[GLYPH_QUADS]) {
    constexpr float smallest = 0.5f;
    constexpr float growth = 2.5f / (float)(GLYPH_QUADS - 1);
    constexpr float stride_x = 17.3f;
    constexpr float stride_y = 29.7f;
    constexpr float margin = 8.0f;
    constexpr float alpha = 0.8f;
    for (uint32_t i = 0; i < GLYPH_QUADS; i++) {
        float size = (float)GLYPH_SIDE * (smallest + growth * (float)i);
        quads[i] =
            (MoTechGpuOverlayQuad){.x = fmodf((float)i * stride_x, (float)SHEET_SIDE) - margin,
                                   .y = fmodf((float)i * stride_y, (float)SHEET_SIDE) - margin,
                                   .width = size,
                                   .height = size,
                                   .u1 = 1.0f,
                                   .v1 = 1.0f,
                                   .color = {(float)(i % 2), HALF, 1.0f - (float)(i % 2), alpha}};
    }
}

/** Counts the good calls of the sheet. */
static void sheet_done(void *user, int status) {
    Sheet *sheet = (Sheet *)user;
    sheet->calls += status == MOTECH_OK ? 1u : 0u;
}

/** Draws two runs of the field and a plain one of the same texture, and captures the output. */
static int draw_sheet(Sheet *sheet, const MoTechGpuApi *api, uint32_t *pixels) {
    MoTechGpuOverlayRun runs[GLYPH_RUNS];
    constexpr size_t count = GLYPH_QUADS / GLYPH_RUNS;
    for (size_t i = 0; i < GLYPH_RUNS; i++) {
        bool plain = i == GLYPH_RUNS - 1;
        runs[i] = (MoTechGpuOverlayRun){.key = KEY_GLYPH,
                                        .texture_width = GLYPH_SIDE,
                                        .texture_height = GLYPH_SIDE,
                                        .texels = sheet->texels,
                                        .linear = (uint32_t)(i > 0),
                                        .quads = sheet->quads + i * count,
                                        .quad_count = count,
                                        .field_spread = plain ? 0.0f : SPREAD};
    }
    MoTechGpuRect all = {0, 0, SHEET_SIDE, SHEET_SIDE};
    MoTechGpuReadback capture = {MOTECH_GPU_NO_NAME, all, pixels, SHEET_PIXELS, sheet_done, sheet};
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                          .dest = all,
                          .design_width = SHEET_SIDE,
                          .design_height = SHEET_SIDE,
                          .overlay = runs,
                          .overlay_count = GLYPH_RUNS,
                          .capture = &capture};
    return api->show(api->self, &show);
}

/** Draws the sheet on the device and on the software device and compares them. */
static void check_glyphs(MoTechBench *b) {
    Sheet *sheet = (Sheet *)calloc(1, sizeof(Sheet));
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    EXPECT_FIELD(b, sheet && soft);
    if (sheet && soft) {
        fill_glyph(sheet->texels);
        place_glyphs(sheet->quads);
        EXPECT_FIELD(b, motech_gpu_soft_set_output(soft, SHEET_SIDE, SHEET_SIDE) == MOTECH_OK);
        EXPECT_FIELD(b, b->stage->set_output(b->stage->user, SHEET_SIDE, SHEET_SIDE) == MOTECH_OK);
        EXPECT_FIELD(b, draw_sheet(sheet, b->api, sheet->pixels[0]) == MOTECH_OK);
        EXPECT_FIELD(b,
                     draw_sheet(sheet, motech_gpu_soft_api(soft), sheet->pixels[1]) == MOTECH_OK);
        EXPECT_FIELD(b, b->stage->set_output(b->stage->user, SIDE, SIDE) == MOTECH_OK);
        EXPECT_FIELD(b, sheet->calls == 2);
        uint32_t misses = 0;
        uint32_t drawn = 0;
        for (size_t i = 0; i < SHEET_PIXELS; i++) {
            uint32_t got = sheet->pixels[0][i];
            uint32_t want = sheet->pixels[1][i];
            misses += motech_bench_past_bar(got, want) ? 1u : 0u;
            drawn += (want << CHANNEL_BITS) != 0 ? 1u : 0u;
        }
        EXPECT_FIELD(b, misses <= SHEET_MISSES);
        EXPECT_FIELD(b, drawn > SHEET_DRAWN);
    }
    motech_gpu_soft_destroy(soft);
    free(sheet);
}

void motech_conformance_gpu_fields(MoTechBench *b) {
    check_ramp(b);
    check_plain(b);
    check_field_refusals(b);
    check_glyphs(b);
}

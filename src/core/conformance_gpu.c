#include "conformance_gpu.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "conformance_toy.h"

/**
 * @module Checks a GPU device against formulas that are worked out apart from it: blends, compares,
 * fog, wraps, copies and refusals. A refused pass MUST leave every pixel unchanged.
 */

constexpr int32_t SIDE = MOTECH_BENCH_SIDE;
constexpr uint32_t CHANNEL_MAX = 0xffu;
constexpr float CHANNEL_MAX_F = 255.0f;
constexpr uint32_t CHANNEL_BITS = 8;
constexpr uint32_t ALPHA = 3;  /* the last channel */
constexpr uint32_t COLORS = 3; /* red, green and blue */
constexpr uint32_t ORDERS = 3; /* below, equal and above */
constexpr uint32_t WORD_BITS = 32;
constexpr uint32_t STEPS = 4; /* of 255, the rounding of a driver */
constexpr size_t QUAD_VERTICES = 6;
constexpr uint32_t ALL_CHANNELS = 0xfu;
constexpr uint32_t BLACK = 0xff000000u;
constexpr uint32_t WHITE = 0xffffffffu;
constexpr float ONE_AT_128 = 128.0f / 255.0f;
constexpr float QUARTER = 0.25f;
constexpr float HALF = 0.5f;
constexpr float THREE_QUARTERS = 0.75f;
constexpr size_t TEXT_BYTES = 96;

#define EXPECT_GPU(b, cond) MOTECH_TOY_EXPECT((b)->report, cond)

/* The bench. */

MoTechBench *motech_bench_create(MoTechConformance *report, const MoTechConformanceGpu *stage) {
    bool usable = stage && stage->set_output && motech_gpu_api_check(stage->api) == MOTECH_OK;
    MOTECH_TOY_EXPECT(report, usable);
    if (!usable) {
        return nullptr;
    }
    MoTechBench *bench = (MoTechBench *)calloc(1, sizeof(MoTechBench));
    MOTECH_TOY_EXPECT(report, bench != nullptr);
    if (bench) {
        bench->report = report;
        bench->stage = stage;
        bench->api = stage->api;
    }
    return bench;
}

void motech_bench_destroy(MoTechBench *bench) {
    free(bench);
}

void motech_bench_begin(MoTechBench *b) {
    b->command_count = 0;
    b->draw_count = 0;
    b->vertex_count = 0;
    b->first_draw = 0;
    b->calls = 0;
    b->status = MOTECH_ERR_NOT_FOUND;
}

void motech_bench_add(MoTechBench *b, MoTechGpuCommand command) {
    if (b->command_count < MOTECH_BENCH_COMMANDS) {
        b->commands[b->command_count++] = command;
    } else {
        EXPECT_GPU(b, b->command_count < MOTECH_BENCH_COMMANDS);
    }
}

void motech_bench_target(MoTechBench *b, uint32_t name, int32_t width, int32_t height) {
    MoTechGpuCommand c = {.kind = MOTECH_GPU_CREATE_TARGET};
    c.as.target = (MoTechGpuTargetCommand){name, width, height, name == MOTECH_BENCH_MAIN};
    motech_bench_add(b, c);
}

void motech_bench_texture(MoTechBench *b, int32_t width, int32_t height, const uint32_t *pixels) {
    MoTechGpuCommand c = {.kind = MOTECH_GPU_CREATE_TEXTURE};
    c.as.texture = (MoTechGpuTextureCommand){MOTECH_BENCH_TEXTURE, width, height, 1};
    motech_bench_add(b, c);
    c = (MoTechGpuCommand){.kind = MOTECH_GPU_UPLOAD_TEXTURE};
    c.as.upload = (MoTechGpuUploadCommand){.name = MOTECH_BENCH_TEXTURE,
                                           .rect = {0, 0, width, height},
                                           .pixels = pixels,
                                           .pixel_count = (size_t)width * (size_t)height};
    motech_bench_add(b, c);
}

/** Appends the end of the texture of a check. */
static void drop_texture(MoTechBench *b) {
    MoTechGpuCommand c = {.kind = MOTECH_GPU_DESTROY_TEXTURE};
    c.as.texture.texture = MOTECH_BENCH_TEXTURE;
    motech_bench_add(b, c);
}

MoTechGpuPipeline motech_bench_pipeline(void) {
    return (MoTechGpuPipeline){
        .one = 1.0f,
        .alpha_compare = MOTECH_GPU_COMPARE_ALWAYS,
        .depth_compare = MOTECH_GPU_COMPARE_ALWAYS,
        .color_mask = ALL_CHANNELS,
        .sampler = {.texture = MOTECH_BENCH_TEXTURE, .alpha_from_texture = 1, .uv_scale = 1.0f}};
}

/** A pipeline that stores the texel. */
static MoTechGpuPipeline decal(void) {
    MoTechGpuPipeline p = motech_bench_pipeline();
    p.textured = 1;
    p.sampler.function = MOTECH_GPU_TEX_DECAL;
    return p;
}

MoTechBenchLook motech_bench_look(float r, float g, float b, float a) {
    return (MoTechBenchLook){
        .z = HALF, .w = 1.0f, .color = {r, g, b, a}, .s1 = 1.0f, .t1 = 1.0f, .fog = 1.0f};
}

/** Places one corner of a quad in the space of its pipeline. */
static MoTechGpuVertex corner(const MoTechBenchLook *look, uint32_t space, float x, float y) {
    MoTechGpuVertex v = {.x = x,
                         .y = y,
                         .z = look->z,
                         .w = look->w,
                         .q = 1.0f,
                         .r = look->color[0],
                         .g = look->color[1],
                         .b = look->color[2],
                         .a = look->color[ALPHA],
                         .fog = look->fog,
                         .u2 = look->u2,
                         .v2 = look->v2};
    if (space == MOTECH_GPU_SPACE_CLIP) {
        v.x = (x / (float)SIDE * 2.0f - 1.0f) * look->w;
        v.y = (1.0f - y / (float)SIDE * 2.0f) * look->w;
    }
    return v;
}

void motech_bench_quad(MoTechBench *b, const MoTechGpuPipeline *pipeline, MoTechGpuRect rect,
                       const MoTechBenchLook *look) {
    static const bool right[] = {false, true, true, false, true, false};
    static const bool below[] = {false, false, true, false, true, true};
    bool fits = b->draw_count < MOTECH_BENCH_DRAWS;
    if (!fits) {
        EXPECT_GPU(b, fits);
        return;
    }
    b->draws[b->draw_count++] =
        (MoTechGpuDraw){*pipeline, (uint32_t)b->vertex_count, (uint32_t)QUAD_VERTICES};
    for (size_t i = 0; i < QUAD_VERTICES; i++) {
        float x = (float)(rect.x + (right[i] ? rect.width : 0));
        float y = (float)(rect.y + (below[i] ? rect.height : 0));
        MoTechGpuVertex v = corner(look, pipeline->space, x, y);
        v.s = right[i] ? look->s1 : look->s0;
        v.t = below[i] ? look->t1 : look->t0;
        b->vertices[b->vertex_count++] = v;
    }
}

void motech_bench_pass(MoTechBench *b, uint32_t clear_color, float clear_depth) {
    MoTechGpuCommand c = {.kind = MOTECH_GPU_PASS};
    c.as.pass = (MoTechGpuPassCommand){.color = MOTECH_BENCH_MAIN,
                                       .depth = MOTECH_BENCH_MAIN,
                                       .clears_color = 1,
                                       .clear_color = clear_color,
                                       .clears_depth = 1,
                                       .clear_depth = clear_depth,
                                       .draws = b->draws + b->first_draw,
                                       .draw_count = b->draw_count - b->first_draw};
    b->first_draw = b->draw_count;
    motech_bench_add(b, c);
}

/** Counts a call of done and keeps its status. */
static void count_done(void *user, int status) {
    MoTechBench *b = (MoTechBench *)user;
    b->calls++;
    b->status = status;
}

MoTechGpuReadback motech_bench_readback(MoTechBench *b, uint32_t target, MoTechGpuRect rect) {
    return (MoTechGpuReadback){
        target, rect, b->pixels, (size_t)rect.width * (size_t)rect.height, count_done, b};
}

void motech_bench_read(MoTechBench *b, uint32_t target, MoTechGpuRect rect) {
    MoTechGpuCommand c = {.kind = MOTECH_GPU_READBACK};
    c.as.readback = motech_bench_readback(b, target, rect);
    motech_bench_add(b, c);
}

int motech_bench_run(MoTechBench *b) {
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), b->commands, b->command_count,
                          b->vertices, b->vertex_count};
    return b->api->replay(b->api->self, &list);
}

/** Counts the readbacks of the list. */
static uint32_t readbacks(const MoTechBench *b) {
    uint32_t count = 0;
    for (size_t i = 0; i < b->command_count; i++) {
        count += b->commands[i].kind == MOTECH_GPU_READBACK ? 1u : 0u;
    }
    return count;
}

void motech_bench_expect_run(MoTechBench *b, int line) {
    int rc = motech_bench_run(b);
    motech_toy_expect(b->report, rc == MOTECH_OK,
                      rc == MOTECH_OK ? "the list runs" : b->api->error(b->api->self), line);
    motech_toy_expect(b->report, b->calls == readbacks(b), "every readback calls back once", line);
    motech_toy_expect(b->report, b->calls == 0 || b->status == rc, "done has the status", line);
}

/** Reads one channel of a pixel. */
static uint32_t channel(uint32_t pixel, uint32_t index) {
    return (pixel >> (index * CHANNEL_BITS)) & CHANNEL_MAX;
}

void motech_bench_expect_pixel(const MoTechBench *b, size_t index, uint32_t want, int line) {
    uint32_t got = b->pixels[index];
    bool good = true;
    for (uint32_t i = 0; i * CHANNEL_BITS < WORD_BITS; i++) {
        good = good && channel(got, i) <= channel(want, i) + STEPS &&
               channel(want, i) <= channel(got, i) + STEPS;
    }
    char text[TEXT_BYTES];
    int wrote =
        snprintf(text, sizeof text, "pixel %zu is %08x and should be %08x", index, got, want);
    motech_toy_expect(b->report, good, wrote > 0 ? text : "pixel", line);
}

uint32_t motech_bench_pack(float r, float g, float b, float a) {
    const float color[] = {r, g, b, a};
    uint32_t pixel = 0;
    for (uint32_t i = 0; i * CHANNEL_BITS < WORD_BITS; i++) {
        float v = fminf(fmaxf(color[i], 0.0f), 1.0f);
        pixel |= (uint32_t)(v * CHANNEL_MAX_F + HALF) << (i * CHANNEL_BITS);
    }
    return pixel;
}

/** The whole of the bench target. */
static MoTechGpuRect whole(void) {
    return (MoTechGpuRect){0, 0, SIDE, SIDE};
}

/** The rectangle of one pixel by its number. */
static MoTechGpuRect cell(size_t index) {
    return (MoTechGpuRect){(int32_t)index % SIDE, (int32_t)index / SIDE, 1, 1};
}

/** Draws the recorded quads over a clear color and reads the target. */
static void render(MoTechBench *b, uint32_t clear_color, int line) {
    motech_bench_pass(b, clear_color, HALF);
    motech_bench_read(b, MOTECH_BENCH_MAIN, whole());
    motech_bench_expect_run(b, line);
}

/* Blend, tests and fog. */

/** The weight of a blend factor, worked out apart from the device. */
static float weight_of(uint32_t factor, float source, float pixel, float constant, float color) {
    const float weights[] = {0.0f,         1.0f,     source,          1.0f - source, pixel,
                             1.0f - pixel, constant, 1.0f - constant, color};
    return weights[factor];
}

/** Every equation with every pair of factors, one pixel each. */
static void check_blend(MoTechBench *b) {
    constexpr uint32_t factors = MOTECH_GPU_FACTOR_DESTINATION_COLOR + 1;
    constexpr uint32_t equations = MOTECH_GPU_BLEND_REVERSE_SUBTRACT + 1;
    static const float source[] = {0.8f, 0.4f, 0.2f, 0.6f};
    static const float pixel[] = {0.2f, 0.6f, 1.0f, 0.4f};
    constexpr float constant = 0.25f;
    constexpr float scale = 1.5f; /* lifts red past 1, where it is limited before the weight */
    MoTechBenchLook look = motech_bench_look(source[0], source[1], source[2], source[ALPHA]);
    motech_bench_begin(b);
    for (uint32_t i = 0; i < equations * factors * factors; i++) {
        MoTechGpuPipeline p = motech_bench_pipeline();
        p.blend = (MoTechGpuBlend){
            1, i / (factors * factors), i / factors % factors, i % factors, constant, scale};
        motech_bench_quad(b, &p, cell(i), &look);
    }
    render(b, motech_bench_pack(pixel[0], pixel[1], pixel[2], pixel[ALPHA]), __LINE__);
    for (uint32_t i = 0; i < equations * factors * factors; i++) {
        const MoTechGpuBlend *blend = &b->draws[i].pipeline.blend;
        float taken = blend->equation == MOTECH_GPU_BLEND_REVERSE_SUBTRACT ? -1.0f : 1.0f;
        float kept = blend->equation == MOTECH_GPU_BLEND_SUBTRACT ? -1.0f : 1.0f;
        float want[COLORS];
        for (size_t k = 0; k < COLORS; k++) {
            float from =
                weight_of(blend->source, source[ALPHA], pixel[ALPHA], constant, pixel[k]) * taken;
            float onto =
                weight_of(blend->destination, source[ALPHA], pixel[ALPHA], constant, pixel[k]) *
                kept;
            want[k] = fminf(source[k] * scale, 1.0f) * from + pixel[k] * onto;
        }
        motech_bench_expect_pixel(b, i, motech_bench_pack(want[0], want[1], want[2], source[ALPHA]),
                                  __LINE__);
    }
}

/** A channel of a pixel as a share of 1. */
static float share(uint32_t pixel, uint32_t index) {
    uint32_t stored = channel(pixel, index);
    return (float)stored / (float)CHANNEL_MAX;
}

/** Albedo times lightmap, in one draw with two samplers and again as a multiply blend. */
static void check_lightmap(MoTechBench *b) {
    static const uint32_t texels[] = {0xc0ff8040u, 0xff80ff80u}; /* albedo, then light */
    MoTechBenchLook albedo = motech_bench_look(1.0f, 1.0f, 1.0f, 1.0f);
    albedo.s0 = albedo.s1 = QUARTER;
    albedo.u2 = THREE_QUARTERS;
    albedo.v2 = HALF;
    MoTechBenchLook light = albedo;
    light.s0 = light.s1 = THREE_QUARTERS;
    motech_bench_begin(b);
    motech_bench_texture(b, 2, 1, texels);
    MoTechGpuPipeline one = decal();
    one.lightmapped = 1;
    one.lightmap = (MoTechGpuSampler){.texture = MOTECH_BENCH_TEXTURE, .uv_scale = 1.0f};
    motech_bench_quad(b, &one, cell(0), &albedo);
    MoTechGpuPipeline first = decal();
    motech_bench_quad(b, &first, cell(1), &albedo);
    MoTechGpuPipeline second = decal();
    second.blend = (MoTechGpuBlend){1,
                                    MOTECH_GPU_BLEND_ADD,
                                    MOTECH_GPU_FACTOR_DESTINATION_COLOR,
                                    MOTECH_GPU_FACTOR_ZERO,
                                    0.0f,
                                    1.0f};
    motech_bench_quad(b, &second, cell(1), &light);
    render(b, BLACK, __LINE__);
    float want[COLORS];
    for (uint32_t k = 0; k < COLORS; k++) {
        want[k] = share(texels[0], k) * share(texels[1], k);
    }
    /* one draw keeps the alpha of the albedo, and the second pass stores that of its own fragment
     */
    float kept = share(texels[0], ALPHA);
    float stored = share(texels[1], ALPHA);
    motech_bench_expect_pixel(b, 0, motech_bench_pack(want[0], want[1], want[2], kept), __LINE__);
    motech_bench_expect_pixel(b, 1, motech_bench_pack(want[0], want[1], want[2], stored), __LINE__);
    motech_bench_begin(b);
    drop_texture(b);
    motech_bench_expect_run(b, __LINE__);
}

/** What a comparison gives for a value below, equal to or above the other side. */
static bool compare_gives(uint32_t compare, uint32_t order) {
    static const bool table[][ORDERS] = {
        {false, false, false}, {true, true, true},  {true, false, false}, {true, true, false},
        {false, true, false},  {false, true, true}, {false, false, true}, {true, false, true}};
    return table[compare][order];
}

/** The eight compares of the alpha test and of the depth test, below, at and above. */
static void check_compares(MoTechBench *b) {
    constexpr uint32_t cases = (MOTECH_GPU_COMPARE_NOT_EQUAL + 1) * ORDERS;
    static const float values[] = {QUARTER, HALF, THREE_QUARTERS};
    motech_bench_begin(b);
    for (uint32_t i = 0; i < cases * 2; i++) {
        bool depth = i >= cases;
        uint32_t compare = i % cases / ORDERS;
        MoTechGpuPipeline p = motech_bench_pipeline();
        p.alpha_test = depth ? 0 : 1;
        p.alpha_compare = compare;
        p.alpha_reference = HALF;
        p.depth_test = depth ? 1 : 0;
        p.depth_compare = compare;
        MoTechBenchLook look =
            motech_bench_look(1.0f, 1.0f, 1.0f, depth ? 1.0f : values[i % ORDERS]);
        look.z = depth ? values[i % ORDERS] : HALF;
        motech_bench_quad(b, &p, cell(i), &look);
    }
    render(b, BLACK, __LINE__);
    for (uint32_t i = 0; i < cases * 2; i++) {
        bool shown = channel(b->pixels[i], 0) == CHANNEL_MAX;
        EXPECT_GPU(b, shown == compare_gives(i % cases / ORDERS, i % ORDERS));
    }
}

/** Fog at 0, half and 1, the forced alpha after the alpha test, and each bit of the mask. */
static void check_fog_alpha_mask(MoTechBench *b) {
    static const float fogs[] = {0.0f, HALF, 1.0f};
    constexpr uint32_t masks = ALL_CHANNELS + 1;
    MoTechBenchLook look = motech_bench_look(1.0f, 0.0f, HALF, QUARTER);
    motech_bench_begin(b);
    for (uint32_t i = 0; i < masks; i++) {
        MoTechGpuPipeline p = motech_bench_pipeline();
        p.color_mask = i;
        motech_bench_quad(b, &p, cell(i), &look);
    }
    for (size_t i = 0; i < sizeof fogs / sizeof fogs[0]; i++) {
        MoTechGpuPipeline p = motech_bench_pipeline();
        p.fog = 1;
        p.fog_color[1] = 1.0f;
        look.fog = fogs[i];
        motech_bench_quad(b, &p, cell(masks + i), &look);
    }
    for (uint32_t i = 0; i < 2; i++) {
        MoTechGpuPipeline p = motech_bench_pipeline();
        p.force_alpha = 1;
        p.alpha_test = 1;
        p.alpha_compare = i == 0 ? MOTECH_GPU_COMPARE_LESS : MOTECH_GPU_COMPARE_GREATER;
        p.alpha_reference = HALF;
        look.fog = 1.0f;
        motech_bench_quad(b, &p, cell(masks * 2 + i), &look);
    }
    constexpr uint32_t clear = 0x40302010u;
    render(b, clear, __LINE__);
    uint32_t drawn = motech_bench_pack(1.0f, 0.0f, HALF, QUARTER);
    for (uint32_t i = 0; i < masks; i++) {
        uint32_t want = 0;
        for (uint32_t k = 0; k * CHANNEL_BITS < WORD_BITS; k++) {
            want |= channel((i >> k & 1u) != 0 ? drawn : clear, k) << (k * CHANNEL_BITS);
        }
        motech_bench_expect_pixel(b, i, want, __LINE__);
    }
    for (size_t i = 0; i < sizeof fogs / sizeof fogs[0]; i++) {
        motech_bench_expect_pixel(
            b, masks + i, motech_bench_pack(fogs[i], 1.0f - fogs[i], HALF * fogs[i], QUARTER),
            __LINE__);
    }
    motech_bench_expect_pixel(b, (size_t)masks * 2, motech_bench_pack(1.0f, 0.0f, HALF, 1.0f),
                              __LINE__);
    motech_bench_expect_pixel(b, (size_t)masks * 2 + 1, clear, __LINE__);
}

/* Depth, clip space and scissor. */

/** Draws a clip space quad at a depth, then two target space quads just beside that depth. */
static void check_clip_depth(MoTechBench *b) {
    static const float places[] = {0.0f, HALF, 1.0f}; /* z / w: near, middle and far */
    constexpr size_t count = sizeof places / sizeof places[0];
    constexpr float beside = 0.01f;
    constexpr float w = 3.0f;
    constexpr float outside = -0.1f;
    MoTechGpuPipeline mesh = motech_bench_pipeline();
    mesh.space = MOTECH_GPU_SPACE_CLIP;
    mesh.depth_write = 1; /* with the test off, so it replaces the nearer clear value too */
    MoTechBenchLook look = motech_bench_look(0.0f, 1.0f, 0.0f, 1.0f);
    motech_bench_begin(b);
    look.w = w;
    for (size_t i = 0; i < count; i++) {
        look.z = places[i] * w;
        motech_bench_quad(b, &mesh, cell(i), &look);
        motech_bench_quad(b, &mesh, cell(i + count), &look);
    }
    look.z = outside;
    motech_bench_quad(b, &mesh, cell(count * 2), &look);
    MoTechGpuPipeline probe = motech_bench_pipeline();
    probe.depth_test = 1;
    look = motech_bench_look(1.0f, 0.0f, 0.0f, 1.0f);
    for (size_t i = 0; i < count; i++) {
        probe.depth_compare = MOTECH_GPU_COMPARE_LESS; /* passes under the stored depth */
        look.z = fmaxf(1.0f - places[i] - beside, 0.0f);
        motech_bench_quad(b, &probe, cell(i), &look);
        probe.depth_compare = MOTECH_GPU_COMPARE_GREATER;
        look.z = fminf(1.0f - places[i] + beside, 1.0f);
        motech_bench_quad(b, &probe, cell(i + count), &look);
    }
    render(b, BLACK, __LINE__);
    const bool red[] = {true, true, false, false, true, true};
    for (size_t i = 0; i < count * 2; i++) {
        EXPECT_GPU(b, (channel(b->pixels[i], 0) == CHANNEL_MAX) == red[i]);
        EXPECT_GPU(b, (channel(b->pixels[i], 1) == CHANNEL_MAX) != red[i]);
    }
    motech_bench_expect_pixel(b, count * 2, BLACK, __LINE__);
}

/** A quad over the whole target reaches exactly the pixels of the scissor. */
static void check_scissor(MoTechBench *b) {
    static const MoTechGpuRect scissors[] = {{3, 2, 5, 4}, {-2, 9, 6, 100}, {15, 15, 1, 1}};
    constexpr size_t count = sizeof scissors / sizeof scissors[0];
    MoTechBenchLook look = motech_bench_look(1.0f, 1.0f, 1.0f, 1.0f);
    motech_bench_begin(b);
    for (size_t i = 0; i < count; i++) {
        MoTechGpuPipeline p = motech_bench_pipeline();
        p.scissor = scissors[i];
        motech_bench_quad(b, &p, whole(), &look);
    }
    render(b, BLACK, __LINE__);
    bool good = true;
    for (int32_t i = 0; i < MOTECH_BENCH_PIXELS; i++) {
        int32_t x = i % SIDE;
        int32_t y = i / SIDE;
        bool inside = false;
        for (size_t k = 0; k < count; k++) {
            const MoTechGpuRect *s = &scissors[k];
            bool across = x >= s->x && x < s->x + s->width;
            bool down = y >= s->y && y < s->y + s->height;
            bool covered = across && down;
            inside = inside || covered;
        }
        good = good && b->pixels[i] == (inside ? WHITE : BLACK);
    }
    EXPECT_GPU(b, good);
}

/* Textures. */

/** The index a wrap gives, worked out apart from the device. */
static int32_t wrapped(uint32_t wrap, int32_t i, int32_t n, int32_t low, int32_t high) {
    int32_t last = n - 1;
    switch (wrap) {
    case MOTECH_GPU_WRAP_REPEAT:
        return ((i % n) + n) % n;
    case MOTECH_GPU_WRAP_REGION_CLAMP:
        if (i < low) {
            return low;
        }
        return i > high ? high : i;
    case MOTECH_GPU_WRAP_REGION_REPEAT:
        i = (int32_t)(((uint32_t)i & (uint32_t)low) | (uint32_t)high);
        return i > last ? last : i;
    default:
        if (i < 0) {
            return 0;
        }
        return i > last ? last : i;
    }
}

/** The texels ahead of the texture that the wrap check reads. */
constexpr int32_t WRAP_BEFORE = 6;

/** A look whose pixels step through the texels of one axis and stay on the first of the other. */
static MoTechBenchLook wrap_look(int32_t n, bool down) {
    const float from = (float)-WRAP_BEFORE / (float)n;
    const float to = (float)(SIDE - WRAP_BEFORE) / (float)n;
    MoTechBenchLook look = motech_bench_look(1.0f, 1.0f, 1.0f, 1.0f);
    look.s1 = 1.0f / (float)n;
    look.t1 = 1.0f / (float)n;
    float *first = down ? &look.t0 : &look.s0;
    float *last = down ? &look.t1 : &look.s1;
    *first = from;
    *last = to;
    return look;
}

/** The four wraps along one axis, over texels before, inside and after the texture. */
static void check_wrap_axis(MoTechBench *b, const uint32_t *texels, int32_t n, bool down) {
    constexpr int32_t wraps = MOTECH_GPU_WRAP_REGION_REPEAT + 1;
    MoTechBenchLook look = wrap_look(n, down);
    for (int32_t i = 0; i < wraps; i++) {
        MoTechGpuPipeline p = decal();
        p.sampler.wrap_u = MOTECH_GPU_WRAP_CLAMP;
        p.sampler.wrap_v = MOTECH_GPU_WRAP_CLAMP;
        uint32_t *wrap = down ? &p.sampler.wrap_v : &p.sampler.wrap_u;
        *wrap = (uint32_t)i;
        p.sampler.min_u = p.sampler.min_v = 1;
        p.sampler.max_u = p.sampler.max_v = 2;
        MoTechGpuRect row = {0, i, SIDE, 1};
        MoTechGpuRect column = {i, 0, 1, SIDE};
        motech_bench_quad(b, &p, down ? column : row, &look);
    }
    render(b, BLACK, __LINE__);
    for (int32_t k = 0; k < SIDE * wraps; k++) {
        int32_t wrap = k / SIDE;
        int32_t along = k % SIDE;
        int32_t want = wrapped((uint32_t)wrap, along - WRAP_BEFORE, n, 1, 2);
        int32_t at = down ? along * SIDE + wrap : k;
        motech_bench_expect_pixel(b, (size_t)at, texels[down ? want * n : want], __LINE__);
    }
}

/** The four wraps across and then down. */
static void check_wraps(MoTechBench *b) {
    constexpr int32_t n = 4;
    constexpr uint32_t step = 0x40u;
    uint32_t texels[n * n];
    for (int32_t i = 0; i < n * n; i++) {
        texels[i] =
            BLACK | ((uint32_t)(i % n) * step) | (((uint32_t)(i / n) * step) << CHANNEL_BITS);
    }
    motech_bench_begin(b);
    motech_bench_texture(b, n, n, texels);
    check_wrap_axis(b, texels, n, false);
    motech_bench_begin(b);
    check_wrap_axis(b, texels, n, true);
}

/** The color a texture function gives, worked out apart from the device. */
static uint32_t function_gives(uint32_t function, float one, const float t[], const float v[],
                               bool texture_alpha) {
    bool lifts = function >= MOTECH_GPU_TEX_HIGHLIGHT;
    float rgb[COLORS];
    for (size_t i = 0; i < COLORS; i++) {
        rgb[i] = function == MOTECH_GPU_TEX_DECAL ? t[i] : t[i] * v[i];
        rgb[i] += lifts ? v[ALPHA] * one : 0.0f;
    }
    float a = t[ALPHA] / one;
    a = function == MOTECH_GPU_TEX_MODULATE ? a * v[ALPHA] : a;
    a = function == MOTECH_GPU_TEX_HIGHLIGHT ? a + v[ALPHA] : a;
    return motech_bench_pack(rgb[0], rgb[1], rgb[2], texture_alpha ? a : v[ALPHA]);
}

/** The four texture functions and the untextured color, with one at 1 and at 128 / 255. */
static void check_functions(MoTechBench *b) {
    static const float ones[] = {1.0f, ONE_AT_128};
    static const float vertex[] = {1.2f, 0.6f, 0.4f, 0.3f};
    static const float texture[] = {0.4f, 0.2f, 0.8f, 0.2f};
    constexpr uint32_t functions = MOTECH_GPU_TEX_HIGHLIGHT2 + 1;
    constexpr uint32_t cases = functions * 2 * 2;
    uint32_t texel = motech_bench_pack(texture[0], texture[1], texture[2], texture[ALPHA]);
    MoTechBenchLook look = motech_bench_look(vertex[0], vertex[1], vertex[2], vertex[ALPHA]);
    motech_bench_begin(b);
    drop_texture(b);
    motech_bench_texture(b, 1, 1, &texel);
    for (uint32_t i = 0; i < cases + 2; i++) {
        MoTechGpuPipeline p = motech_bench_pipeline();
        p.textured = i < cases;
        p.one = ones[i % 2];
        p.sampler.function = i / 2 % functions;
        p.sampler.alpha_from_texture = i / (functions * 2);
        motech_bench_quad(b, &p, cell(i), &look);
    }
    render(b, BLACK, __LINE__);
    for (uint32_t i = 0; i < cases; i++) {
        motech_bench_expect_pixel(b, i,
                                  function_gives(i / 2 % functions, ones[i % 2], texture, vertex,
                                                 i / (functions * 2) != 0),
                                  __LINE__);
    }
    for (uint32_t i = 0; i < 2; i++) {
        float one = ones[i];
        motech_bench_expect_pixel(
            b, cases + i,
            motech_bench_pack(vertex[0] * one, vertex[1] * one, vertex[2] * one, vertex[ALPHA]),
            __LINE__);
    }
}

/** A texel step of 2 reads level 1 at bias 0 and level 2 at bias 1, and level 0 without mips. */
static void check_levels(MoTechBench *b) {
    static const uint32_t colors[] = {0xff0000ffu, 0xff00ff00u, 0xffff0000u, 0xffffffffu};
    constexpr uint32_t levels = 4;
    constexpr int32_t size = 8;
    constexpr int32_t shown = size / 2; /* pixels for 8 texels, so the step is 2 */
    uint32_t texels[levels][size * size];
    motech_bench_begin(b);
    drop_texture(b);
    MoTechGpuCommand c = {.kind = MOTECH_GPU_CREATE_TEXTURE};
    c.as.texture = (MoTechGpuTextureCommand){MOTECH_BENCH_TEXTURE, size, size, levels};
    motech_bench_add(b, c);
    int32_t side = size;
    for (uint32_t i = 0; i < levels; i++) {
        for (int32_t k = 0; k < side * side; k++) {
            texels[i][k] = colors[i];
        }
        c = (MoTechGpuCommand){.kind = MOTECH_GPU_UPLOAD_TEXTURE};
        c.as.upload = (MoTechGpuUploadCommand){.name = MOTECH_BENCH_TEXTURE,
                                               .level = i,
                                               .rect = {0, 0, side, side},
                                               .pixels = texels[i],
                                               .pixel_count = (size_t)side * (size_t)side};
        motech_bench_add(b, c);
        side /= 2;
    }
    MoTechBenchLook look = motech_bench_look(1.0f, 1.0f, 1.0f, 1.0f);
    static const uint32_t expected[] = {0, 1, 2};
    for (int32_t i = 0; i < (int32_t)(sizeof expected / sizeof expected[0]); i++) {
        MoTechGpuPipeline p = decal();
        p.sampler.mip_linear = i > 0 ? 1 : 0;
        p.sampler.lod_bias = i > 1 ? 1.0f : 0.0f;
        motech_bench_quad(b, &p, (MoTechGpuRect){i * shown, 0, shown, shown}, &look);
    }
    render(b, BLACK, __LINE__);
    for (int32_t i = 0; i < SIDE - shown; i++) {
        motech_bench_expect_pixel(b, (size_t)SIDE + (size_t)i, colors[expected[i / shown]],
                                  __LINE__);
    }
}

/* Surfaces. */

/** A pixel that tells its place. */
static uint32_t place_color(int32_t x, int32_t y) {
    constexpr uint32_t step = 12;
    return BLACK | ((uint32_t)x * step) | (((uint32_t)y * step) << CHANNEL_BITS);
}

/** Compares a stretched grid in the read target with its copy, which is drawn one to one. */
static void check_copy(MoTechBench *b, const MoTechGpuRect *rect, const MoTechGpuRect *grid_size,
                       const uint32_t *grid) {
    MoTechBenchLook look = motech_bench_look(1.0f, 1.0f, 1.0f, 1.0f);
    MoTechGpuPipeline p = decal();
    uint32_t want[MOTECH_BENCH_PIXELS] = {0};
    size_t count = (size_t)rect->width * (size_t)rect->height;
    for (size_t round = 0; round < 2; round++) {
        /* the grid lies at rect in the target and at the top left in its copy */
        size_t start = round == 0 ? (size_t)rect->y * (size_t)SIDE + (size_t)rect->x : 0;
        for (size_t i = 0; i < count; i++) {
            size_t x = i % (size_t)rect->width;
            size_t y = i / (size_t)rect->width;
            size_t column = x * (size_t)grid_size->width / (size_t)rect->width;
            size_t line = y * (size_t)grid_size->height / (size_t)rect->height;
            size_t at = start + y * (size_t)SIDE + x;
            want[at] = grid[line * (size_t)grid_size->width + column];
            motech_bench_expect_pixel(b, at, want[at], __LINE__);
        }
        motech_bench_begin(b);
        motech_bench_quad(b, &p, whole(), &look);
        render(b, BLACK, __LINE__);
    }
}

/** A stretched upload, a copy into a texture and a resize that keeps the overlap. */
static void check_surfaces(MoTechBench *b) {
    constexpr int32_t grid_width = 3;
    constexpr int32_t grid_height = 2;
    constexpr MoTechGpuRect rect = {4, 5, 7, 6};
    uint32_t grid[grid_width * grid_height];
    for (int32_t i = 0; i < grid_width * grid_height; i++) {
        grid[i] = place_color(i % grid_width + 1, i / grid_width + 1);
    }
    MoTechGpuCommand c = {.kind = MOTECH_GPU_UPLOAD_TARGET};
    c.as.upload = (MoTechGpuUploadCommand){.name = MOTECH_BENCH_MAIN,
                                           .rect = rect,
                                           .grid_width = grid_width,
                                           .grid_height = grid_height,
                                           .pixels = grid,
                                           .pixel_count = sizeof grid / sizeof grid[0]};
    motech_bench_begin(b);
    motech_bench_pass(b, WHITE, HALF);
    motech_bench_add(b, c);
    drop_texture(b);
    c = (MoTechGpuCommand){.kind = MOTECH_GPU_CREATE_TEXTURE};
    c.as.texture = (MoTechGpuTextureCommand){MOTECH_BENCH_TEXTURE, SIDE, SIDE, 1};
    motech_bench_add(b, c);
    c = (MoTechGpuCommand){.kind = MOTECH_GPU_COPY_TARGET};
    c.as.copy = (MoTechGpuCopyCommand){MOTECH_BENCH_MAIN, MOTECH_BENCH_TEXTURE, rect};
    motech_bench_add(b, c);
    motech_bench_read(b, MOTECH_BENCH_MAIN, whole());
    motech_bench_expect_run(b, __LINE__);
    size_t row = (size_t)rect.y * (size_t)SIDE;
    const MoTechGpuRect grid_size = {0, 0, grid_width, grid_height};
    motech_bench_expect_pixel(b, row + (size_t)rect.x - 1, WHITE, __LINE__);
    motech_bench_expect_pixel(b, row + (size_t)rect.x + (size_t)rect.width, WHITE, __LINE__);
    check_copy(b, &c.as.copy.rect, &grid_size, grid);
}

/** Resizes the target and checks the color and the depth of what stays and of what is new. */
static void check_resize(MoTechBench *b) {
    constexpr int32_t width = 12;
    constexpr int32_t height = 20;
    constexpr float under = 0.4f; /* below the kept depth of a half and above the new one of 0 */
    MoTechGpuCommand c = {.kind = MOTECH_GPU_RESIZE_TARGET};
    c.as.target = (MoTechGpuTargetCommand){MOTECH_BENCH_MAIN, width, height, 0};
    motech_bench_begin(b);
    motech_bench_pass(b, WHITE, HALF);
    motech_bench_add(b, c);
    motech_bench_read(b, MOTECH_BENCH_MAIN, (MoTechGpuRect){0, 0, width, height});
    motech_bench_expect_run(b, __LINE__);
    bool color = true;
    for (int32_t i = 0; i < width * height; i++) {
        color = color && b->pixels[i] == (i / width < SIDE ? WHITE : 0u);
    }
    EXPECT_GPU(b, color);
    MoTechGpuPipeline p = motech_bench_pipeline();
    p.depth_test = 1;
    p.depth_compare = MOTECH_GPU_COMPARE_GREATER;
    MoTechBenchLook look = motech_bench_look(1.0f, 0.0f, 0.0f, 1.0f);
    look.z = under;
    motech_bench_begin(b);
    motech_bench_quad(b, &p, (MoTechGpuRect){0, 0, width, height}, &look);
    motech_bench_pass(b, WHITE, 0.0f);
    b->commands[0].as.pass.clears_color = 0;
    b->commands[0].as.pass.clears_depth = 0;
    motech_bench_read(b, MOTECH_BENCH_MAIN, (MoTechGpuRect){0, 0, width, height});
    motech_bench_expect_run(b, __LINE__);
    bool depth = true;
    for (int32_t i = 0; i < width * height; i++) {
        depth = depth && (channel(b->pixels[i], 1) == 0) == (i / width >= SIDE);
    }
    EXPECT_GPU(b, depth);
    motech_bench_begin(b);
    c.as.target = (MoTechGpuTargetCommand){MOTECH_BENCH_MAIN, SIDE, SIDE, 0};
    motech_bench_add(b, c);
    motech_bench_expect_run(b, __LINE__);
}

/* Refusals. */

/** Runs a command between two readbacks and checks its status and the calls of done. */
static void refuse(MoTechBench *b, MoTechGpuCommand c, int status, int line) {
    b->command_count = 0;
    b->calls = 0;
    motech_bench_add(b, c);
    motech_bench_read(b, MOTECH_BENCH_MAIN, whole());
    motech_bench_read(b, MOTECH_BENCH_MAIN, whole());
    int rc = motech_bench_run(b);
    uint32_t calls = readbacks(b) - (c.kind == MOTECH_GPU_READBACK && !c.as.readback.done ? 1 : 0);
    motech_toy_expect(b->report, rc == status, "the refusal has its status", line);
    motech_toy_expect(b->report, b->calls == calls, "every readback calls back once", line);
    motech_toy_expect(b->report, b->status == status, "done has the status", line);
    const char *text = b->api->error(b->api->self);
    motech_toy_expect(b->report, text != nullptr && text[0] != 0, "the refusal has a text", line);
}

/** The refusals of names and sizes. */
static void check_name_refusals(MoTechBench *b) {
    MoTechGpuLimits limits = {.table = MOTECH_TABLE_HEADER(MoTechGpuLimits)};
    EXPECT_GPU(b, b->api->limits(b->api->self, &limits) == MOTECH_OK);
    EXPECT_GPU(b, limits.surface_side >= SIDE && limits.output_side >= SIDE);
    MoTechGpuCommand c = {.kind = MOTECH_GPU_CREATE_TARGET};
    c.as.target = (MoTechGpuTargetCommand){MOTECH_BENCH_MAIN, SIDE, SIDE, 0};
    refuse(b, c, MOTECH_ERR_EXISTS, __LINE__);
    c.as.target.target = MOTECH_GPU_NO_NAME;
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    c.as.target = (MoTechGpuTargetCommand){MOTECH_BENCH_FREE, 0, SIDE, 0};
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    if (limits.surface_side < INT32_MAX) {
        c.as.target.width = limits.surface_side + 1;
        refuse(b, c, MOTECH_ERR_FULL, __LINE__);
    }
    c.as.target.width = SIDE;
    c.kind = MOTECH_GPU_RESIZE_TARGET;
    refuse(b, c, MOTECH_ERR_NOT_FOUND, __LINE__);
    c.kind = MOTECH_GPU_DESTROY_TARGET;
    refuse(b, c, MOTECH_ERR_NOT_FOUND, __LINE__);
    c = (MoTechGpuCommand){.kind = MOTECH_GPU_DESTROY_TEXTURE};
    c.as.texture.texture = MOTECH_BENCH_FREE;
    refuse(b, c, MOTECH_ERR_NOT_FOUND, __LINE__);
    c.kind = MOTECH_GPU_CREATE_TEXTURE;
    c.as.texture = (MoTechGpuTextureCommand){MOTECH_BENCH_FREE, 2, 2, 2 + 1};
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__); /* 2 by 2 has two levels */
    c.as.texture = (MoTechGpuTextureCommand){MOTECH_BENCH_TEXTURE, 1, 1, 1};
    refuse(b, c, MOTECH_ERR_EXISTS, __LINE__);
    c = (MoTechGpuCommand){.kind = MOTECH_GPU_BORROW_TARGET + 1};
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
}

/** The refusals of rectangles and pixel counts. */
static void check_pixel_refusals(MoTechBench *b) {
    static const uint32_t pixel = WHITE;
    MoTechGpuCommand c = {.kind = MOTECH_GPU_UPLOAD_TARGET};
    c.as.upload = (MoTechGpuUploadCommand){.name = MOTECH_BENCH_MAIN,
                                           .rect = {0, 0, 1, 1},
                                           .grid_width = 1,
                                           .grid_height = 1,
                                           .pixels = &pixel,
                                           .pixel_count = 2};
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    c.as.upload.pixel_count = 1;
    c.as.upload.rect = (MoTechGpuRect){1, 0, INT32_MAX, 1};
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    c.as.upload.rect = (MoTechGpuRect){0, 0, 0, 1};
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    c.as.upload.name = MOTECH_BENCH_FREE;
    refuse(b, c, MOTECH_ERR_NOT_FOUND, __LINE__);
    c = (MoTechGpuCommand){.kind = MOTECH_GPU_COPY_TARGET};
    c.as.copy = (MoTechGpuCopyCommand){MOTECH_BENCH_MAIN, MOTECH_BENCH_FREE, {0, 0, 1, 1}};
    refuse(b, c, MOTECH_ERR_NOT_FOUND, __LINE__);
    c = (MoTechGpuCommand){.kind = MOTECH_GPU_READBACK};
    c.as.readback = motech_bench_readback(b, MOTECH_BENCH_MAIN, (MoTechGpuRect){SIDE, 0, 1, 1});
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    c.as.readback = motech_bench_readback(b, MOTECH_BENCH_FREE, whole());
    refuse(b, c, MOTECH_ERR_NOT_FOUND, __LINE__);
    c.as.readback = motech_bench_readback(b, MOTECH_BENCH_MAIN, whole());
    c.as.readback.done = nullptr;
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
}

/** Records one quad and gives the pass that draws it. */
static MoTechGpuCommand one_quad(MoTechBench *b, const MoTechGpuPipeline *p) {
    MoTechBenchLook look = motech_bench_look(1.0f, 1.0f, 1.0f, 1.0f);
    motech_bench_begin(b);
    motech_bench_quad(b, p, whole(), &look);
    motech_bench_pass(b, WHITE, HALF);
    return b->commands[0];
}

/** The refusals of passes, pipelines and vertices. */
static void check_draw_refusals(MoTechBench *b) {
    MoTechGpuPipeline p = motech_bench_pipeline();
    MoTechGpuCommand c = one_quad(b, &p);
    b->draws[0].vertex_count = 2;
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    b->draws[0].vertex_count = (uint32_t)QUAD_VERTICES * 2;
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    c = one_quad(b, &p);
    c.as.pass.clear_depth = 2.0f;
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    c.as.pass.color = MOTECH_BENCH_FREE;
    refuse(b, c, MOTECH_ERR_NOT_FOUND, __LINE__);
    c = one_quad(b, &p);
    b->vertices[1].w = 0.0f;
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    b->vertices[1].w = 1.0f;
    b->vertices[2].s = NAN;
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    b->vertices[2].s = INFINITY;
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    p.depth_test = 1;
    c = one_quad(b, &p);
    c.as.pass.depth = MOTECH_GPU_NO_NAME;
    c.as.pass.clears_depth = 0;
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    c.as.pass.depth = MOTECH_BENCH_OTHER;
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    p = motech_bench_pipeline();
    p.one = 0.0f;
    refuse(b, one_quad(b, &p), MOTECH_ERR_INVALID, __LINE__);
    p = motech_bench_pipeline();
    p.blend.source = MOTECH_GPU_FACTOR_DESTINATION_COLOR + 1;
    refuse(b, one_quad(b, &p), MOTECH_ERR_INVALID, __LINE__);
    p = decal();
    p.sampler.texture = MOTECH_BENCH_FREE;
    refuse(b, one_quad(b, &p), MOTECH_ERR_NOT_FOUND, __LINE__);
}

/** A lightmap needs a texture that exists and can only modulate. */
static void check_lightmap_refusals(MoTechBench *b) {
    MoTechGpuPipeline p = motech_bench_pipeline();
    p.lightmapped = 1;
    p.lightmap = (MoTechGpuSampler){.texture = MOTECH_BENCH_FREE, .uv_scale = 1.0f};
    refuse(b, one_quad(b, &p), MOTECH_ERR_NOT_FOUND, __LINE__);
    p.lightmap.function = MOTECH_GPU_TEX_DECAL;
    refuse(b, one_quad(b, &p), MOTECH_ERR_INVALID, __LINE__);
}

/** Every number of a vertex, a pipeline and a depth clear must be finite. */
static void check_finite_refusals(MoTechBench *b) {
    MoTechGpuPipeline p = motech_bench_pipeline();
    MoTechGpuCommand c = one_quad(b, &p);
    MoTechGpuVertex *v = &b->vertices[0];
    float *const fields[] = {&v->x, &v->y, &v->z, &v->w,   &v->q,  &v->r,
                             &v->g, &v->b, &v->a, &v->fog, &v->u2, &v->v2};
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        float kept = *fields[i];
        *fields[i] = NAN;
        refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
        *fields[i] = kept;
    }
    c.as.pass.clear_depth = NAN;
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    p = decal();
    float *const numbers[] = {&p.one,
                              &p.alpha_reference,
                              &p.fog_color[0],
                              &p.fog_color[2],
                              &p.blend.constant,
                              &p.blend.source_scale,
                              &p.sampler.lod_bias,
                              &p.sampler.uv_scale};
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; i++) {
        float kept = *numbers[i];
        *numbers[i] = i % 2 == 0 ? NAN : INFINITY;
        refuse(b, one_quad(b, &p), MOTECH_ERR_INVALID, __LINE__);
        *numbers[i] = kept;
    }
}

/** A refused pass changes no pixel, and the commands before a failure stay done. */
static void check_partial(MoTechBench *b) {
    MoTechGpuPipeline p = motech_bench_pipeline();
    motech_bench_begin(b);
    motech_bench_pass(b, BLACK, HALF);
    motech_bench_target(b, MOTECH_BENCH_FREE, 1, 1);
    motech_bench_expect_run(b, __LINE__);
    MoTechGpuCommand c = one_quad(b, &p);
    b->draws[0].pipeline.color_mask = ALL_CHANNELS + 1;
    refuse(b, c, MOTECH_ERR_INVALID, __LINE__);
    MoTechGpuCommand gone = {.kind = MOTECH_GPU_DESTROY_TARGET};
    gone.as.target.target = MOTECH_BENCH_FREE;
    motech_bench_begin(b);
    motech_bench_add(b, gone);
    motech_bench_add(b, gone);
    EXPECT_GPU(b, motech_bench_run(b) == MOTECH_ERR_NOT_FOUND);
    motech_bench_begin(b);
    motech_bench_target(b, MOTECH_BENCH_FREE, 1, 1); /* free again, so the first one ran */
    motech_bench_add(b, gone);
    motech_bench_read(b, MOTECH_BENCH_MAIN, whole());
    motech_bench_expect_run(b, __LINE__);
    motech_bench_expect_pixel(b, 0, BLACK, __LINE__);
}

/** The refusals of the tables. */
static void check_tables(MoTechBench *b) {
    MoTechGpuList list = {.table = MOTECH_TABLE_HEADER(MoTechGpuList)};
    EXPECT_GPU(b, b->api->replay(b->api->self, &list) == MOTECH_OK);
    EXPECT_GPU(b, b->api->replay(b->api->self, nullptr) == MOTECH_ERR_INVALID);
    list.command_count = 1;
    EXPECT_GPU(b, b->api->replay(b->api->self, &list) == MOTECH_ERR_INVALID);
    list.table.struct_size = (uint32_t)sizeof(MoTechTableHeader);
    EXPECT_GPU(b, b->api->replay(b->api->self, &list) == MOTECH_ERR_CONTRACT);
    list.table.abi_version = 0;
    EXPECT_GPU(b, b->api->replay(b->api->self, &list) == MOTECH_ERR_VERSION);
    EXPECT_GPU(b, b->api->show(b->api->self, nullptr) == MOTECH_ERR_INVALID);
    EXPECT_GPU(b, b->api->limits(b->api->self, nullptr) == MOTECH_ERR_INVALID);
    uint64_t ns = 0;
    int timed = b->api->gpu_time(b->api->self, &ns);
    EXPECT_GPU(b, timed == MOTECH_OK || timed == MOTECH_ERR_NOT_FOUND ||
                      timed == MOTECH_ERR_UNSUPPORTED);
}

int motech_conformance_gpu(MoTechConformance *report, const MoTechConformanceGpu *stage) {
    if (!report) {
        return MOTECH_ERR_INVALID;
    }
    MoTechBench *b = motech_bench_create(report, stage);
    if (!b) {
        return motech_toy_verdict(report);
    }
    motech_bench_begin(b);
    motech_bench_target(b, MOTECH_BENCH_MAIN, SIDE, SIDE);
    motech_bench_target(b, MOTECH_BENCH_OTHER, SIDE, SIDE);
    motech_bench_read(b, MOTECH_BENCH_MAIN, whole());
    motech_bench_expect_run(b, __LINE__);
    EXPECT_GPU(b, b->pixels[0] == 0);
    check_blend(b);
    check_lightmap(b);
    check_compares(b);
    check_fog_alpha_mask(b);
    motech_conformance_gpu_depths(b);
    check_clip_depth(b);
    check_scissor(b);
    check_wraps(b);
    check_functions(b);
    check_levels(b);
    check_surfaces(b);
    check_resize(b);
    check_name_refusals(b);
    check_pixel_refusals(b);
    check_draw_refusals(b);
    check_lightmap_refusals(b);
    check_finite_refusals(b);
    check_partial(b);
    check_tables(b);
    motech_conformance_gpu_shows(b);
    MoTechGpuCommand c = {.kind = MOTECH_GPU_DESTROY_TARGET};
    motech_bench_begin(b);
    drop_texture(b);
    c.as.target.target = MOTECH_BENCH_OTHER;
    motech_bench_add(b, c);
    c.as.target.target = MOTECH_BENCH_MAIN;
    motech_bench_add(b, c);
    motech_bench_expect_run(b, __LINE__);
    motech_bench_destroy(b);
    return motech_toy_verdict(report);
}

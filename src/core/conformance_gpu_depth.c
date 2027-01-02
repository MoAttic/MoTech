#include "conformance_gpu.h"

/**
 * @module Checks that a GPU device shows the depth of a fragment as its color. The draw MUST still
 * run its alpha test, its depth test and its blend. A whole depth plane shows with SHOW_DEPTH.
 */

constexpr int32_t SIDE = MOTECH_BENCH_SIDE;
constexpr uint32_t BLACK = 0xff000000u;
constexpr uint32_t WHITE = 0xffffffffu;
constexpr float HALF = 0.5f;

/* Depths as whole steps of 16 bits. Both bytes of each are far from their ends, so a device that
 * rounds lands beside them. */
static const uint32_t STEPS[] = {0x1864u, 0x8040u, 0xc0a0u};
constexpr size_t COUNT = sizeof STEPS / sizeof STEPS[0];
constexpr float UNITS = 65535.0f;

/** A pipeline that shows its depth, in fog and after an alpha test that the look below passes. */
static MoTechGpuPipeline depth_pipeline(void) {
    MoTechGpuPipeline p = motech_bench_pipeline();
    p.depth_color = 1;
    p.fog = 1;
    p.alpha_test = 1;
    p.alpha_compare = MOTECH_GPU_COMPARE_GREATER;
    p.alpha_reference = HALF;
    p.depth_test = 1;
    return p;
}

/** A look whose own color is none of the depths. */
static MoTechBenchLook depth_look(void) {
    MoTechBenchLook look = motech_bench_look(1.0f, HALF, 0.0f, 1.0f);
    look.fog = HALF;
    return look;
}

/** The pixel of a column in the top row. */
static MoTechGpuRect column(size_t index) {
    return (MoTechGpuRect){(int32_t)index, 0, 1, 1};
}

/** Draws the recorded quads over white and reads the target. */
static void render(MoTechBench *b, int line) {
    motech_bench_pass(b, WHITE, HALF);
    motech_bench_read(b, MOTECH_BENCH_MAIN, (MoTechGpuRect){0, 0, SIDE, SIDE});
    motech_bench_expect_run(b, line);
}

/** The depth as the color in both spaces. */
static void check_spaces(MoTechBench *b) {
    constexpr float w = 3.0f;
    MoTechGpuPipeline p = depth_pipeline();
    MoTechBenchLook look = depth_look();
    motech_bench_begin(b);
    for (size_t i = 0; i < COUNT; i++) {
        float depth = (float)STEPS[i] / UNITS;
        p.space = MOTECH_GPU_SPACE_TARGET;
        look.w = 1.0f;
        look.z = depth;
        motech_bench_quad(b, &p, column(i), &look);
        p.space = MOTECH_GPU_SPACE_CLIP;
        look.w = w;
        look.z = (1.0f - depth) * w;
        motech_bench_quad(b, &p, column(COUNT + i), &look);
    }
    render(b, __LINE__);
    for (size_t i = 0; i < COUNT; i++) {
        motech_bench_expect_pixel(b, i, BLACK | STEPS[i], __LINE__);
        motech_bench_expect_pixel(b, COUNT + i, BLACK | STEPS[i], __LINE__);
    }
}

/** A draw that fails its depth test or its alpha test leaves the pixel, and a blend weighs the
 * color of the depth. */
static void check_tests(MoTechBench *b) {
    MoTechGpuPipeline p = depth_pipeline();
    MoTechBenchLook look = depth_look();
    motech_bench_begin(b);
    p.depth_compare = MOTECH_GPU_COMPARE_LESS; /* fails at the cleared depth */
    motech_bench_quad(b, &p, column(0), &look);
    p.depth_compare = MOTECH_GPU_COMPARE_ALWAYS;
    p.alpha_compare = MOTECH_GPU_COMPARE_LESS;
    motech_bench_quad(b, &p, column(1), &look);
    p.alpha_test = 0;
    p.blend = (MoTechGpuBlend){
        1, MOTECH_GPU_BLEND_ADD, MOTECH_GPU_FACTOR_CONSTANT, MOTECH_GPU_FACTOR_ZERO, HALF, 1.0f};
    look.z = (float)STEPS[1] / UNITS;
    motech_bench_quad(b, &p, column(2), &look);
    render(b, __LINE__);
    motech_bench_expect_pixel(b, 0, WHITE, __LINE__);
    motech_bench_expect_pixel(b, 1, WHITE, __LINE__);
    motech_bench_expect_pixel(b, 2, BLACK | STEPS[1] / 2, __LINE__);
}

/** The stored depth of a target shows in another one of half its scale. Each pixel takes the depth
 * under its center, which is the lower right one of four. */
static void check_plane(MoTechBench *b) {
    MoTechGpuPipeline p = depth_pipeline();
    MoTechBenchLook look = depth_look();
    p.depth_color = 0;
    p.depth_write = 1;
    p.depth_compare = MOTECH_GPU_COMPARE_ALWAYS;
    motech_bench_begin(b);
    for (size_t i = 0; i < COUNT; i++) {
        look.z = (float)STEPS[i] / UNITS;
        motech_bench_quad(b, &p, (MoTechGpuRect){(int32_t)(2 * i) + 1, 1, 1, 1}, &look);
    }
    motech_bench_target(b, MOTECH_BENCH_FREE, (int32_t)COUNT, 1);
    motech_bench_pass(b, WHITE, HALF);
    MoTechGpuCommand show = {.kind = MOTECH_GPU_SHOW_DEPTH};
    show.as.depth = (MoTechGpuDepthCommand){
        MOTECH_BENCH_FREE, MOTECH_BENCH_MAIN, {0, 0, (int32_t)(2 * COUNT), 2}};
    motech_bench_add(b, show);
    motech_bench_read(b, MOTECH_BENCH_FREE, (MoTechGpuRect){0, 0, (int32_t)COUNT, 1});
    MoTechGpuCommand drop = {.kind = MOTECH_GPU_DESTROY_TARGET};
    drop.as.target.target = MOTECH_BENCH_FREE;
    motech_bench_add(b, drop);
    motech_bench_expect_run(b, __LINE__);
    for (size_t i = 0; i < COUNT; i++) {
        motech_bench_expect_pixel(b, i, BLACK | STEPS[i], __LINE__);
    }
}

void motech_conformance_gpu_depths(MoTechBench *b) {
    check_spaces(b);
    check_tests(b);
    check_plane(b);
}

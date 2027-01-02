#ifndef MOTECH_CONFORMANCE_GPU_H
#define MOTECH_CONFORMANCE_GPU_H

#include "motech/conformance.h"

/*
 * Private seams of the GPU checks: a bench that records one list at a time into a small target and
 * reads it back. No game includes this file.
 */

/** Sizes of the bench. */
enum {
    MOTECH_BENCH_SIDE = 16, /* the target and the output of most checks */
    MOTECH_BENCH_PIXELS = MOTECH_BENCH_SIDE * MOTECH_BENCH_SIDE,
    MOTECH_BENCH_COMMANDS = 16,
    MOTECH_BENCH_CHANNELS = 4,
    MOTECH_BENCH_DRAWS = 256,
    MOTECH_BENCH_VERTICES = MOTECH_BENCH_DRAWS * 6
};

/** The names the bench gives to its surfaces. */
enum : uint32_t {
    MOTECH_BENCH_MAIN = 1, /* a target with depth */
    MOTECH_BENCH_OTHER,    /* a target without depth */
    MOTECH_BENCH_FREE,     /* a name that stays unknown */
    MOTECH_BENCH_TEXTURE   /* the texture of the running check */
};

/** What the corners of a quad carry beyond their place. */
typedef struct MoTechBenchLook {
    float z, w;
    float color[MOTECH_BENCH_CHANNELS];
    float s0, t0, s1, t1;
    float fog;
    float u2, v2; /* of the lightmap, the same at every corner */
} MoTechBenchLook;

/** One device under test with the list that is being recorded. */
typedef struct MoTechBench {
    MoTechConformance *report;
    const MoTechConformanceGpu *stage;
    const MoTechGpuApi *api;
    size_t command_count, draw_count, vertex_count;
    size_t first_draw; /* the first draw of the open pass */
    uint32_t calls;    /* of done since the list was begun */
    int status;        /* of the last call */
    MoTechGpuCommand commands[MOTECH_BENCH_COMMANDS];
    MoTechGpuDraw draws[MOTECH_BENCH_DRAWS];
    MoTechGpuVertex vertices[MOTECH_BENCH_VERTICES];
    uint32_t pixels[MOTECH_BENCH_PIXELS];
} MoTechBench;

/** Creates a bench, or returns nullptr and reports it. */
MoTechBench *motech_bench_create(MoTechConformance *report, const MoTechConformanceGpu *stage);
/** Frees a bench. */
void motech_bench_destroy(MoTechBench *bench);
/** Starts an empty list. */
void motech_bench_begin(MoTechBench *bench);
/** Appends a command. */
void motech_bench_add(MoTechBench *bench, MoTechGpuCommand command);
/** Appends the creation of a target. */
void motech_bench_target(MoTechBench *bench, uint32_t name, int32_t width, int32_t height);
/** Appends the creation of the texture and an upload into its level 0. */
void motech_bench_texture(MoTechBench *bench, int32_t width, int32_t height,
                          const uint32_t *pixels);
/** A pipeline that stores the vertex color. */
MoTechGpuPipeline motech_bench_pipeline(void);
/** A look of one color with coordinates from 0 to 1. */
MoTechBenchLook motech_bench_look(float r, float g, float b, float a);
/** Records a quad over a rectangle of the target. */
void motech_bench_quad(MoTechBench *bench, const MoTechGpuPipeline *pipeline, MoTechGpuRect rect,
                       const MoTechBenchLook *look);
/** Appends a pass on MAIN with the quads recorded since the last one. */
void motech_bench_pass(MoTechBench *bench, uint32_t clear_color, float clear_depth);
/** A readback into the pixels of the bench that counts its calls. */
MoTechGpuReadback motech_bench_readback(MoTechBench *bench, uint32_t target, MoTechGpuRect rect);
/** Appends a readback of a rectangle. */
void motech_bench_read(MoTechBench *bench, uint32_t target, MoTechGpuRect rect);
/** Replays the list and returns its status. */
int motech_bench_run(MoTechBench *bench);
/** Replays the list and checks that it succeeds and calls every readback back once. */
void motech_bench_expect_run(MoTechBench *bench, int line);
/** Runs a show that captures a rectangle and checks its status and the one call of done. */
void motech_bench_show(MoTechBench *bench, MoTechGpuShow *show, MoTechGpuRect rect, int status,
                       int line);
/** True when a channel of two pixels differs by more than the pixel bar allows. */
bool motech_bench_past_bar(uint32_t a, uint32_t b);
/** Checks one read pixel against 0xAABBGGRR within a few steps for each channel. */
void motech_bench_expect_pixel(const MoTechBench *bench, size_t index, uint32_t want, int line);
/** Packs a color of 0 to 1, limited and rounded. */
uint32_t motech_bench_pack(float r, float g, float b, float a);

/** The checks of shows, fields, overlays and the pixel bar against the software device. */
void motech_conformance_gpu_shows(MoTechBench *bench);
/** The checks of draws that show their depth as their color. */
void motech_conformance_gpu_depths(MoTechBench *bench);
/** The checks of overlay runs that draw a distance field, on an output of the bench side. */
void motech_conformance_gpu_fields(MoTechBench *bench);

#endif

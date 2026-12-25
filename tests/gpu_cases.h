#ifndef MOTECH_TEST_GPU_CASES_H
#define MOTECH_TEST_GPU_CASES_H

#include "motech/conformance.h"

/* The sizes and rates that every GPU device is checked at. */

static const MoTechConformanceGpuSize GPU_SIZES[] = {
    {20000, 10984, 640, 448}, {1337, 777, 1337, 777}, {419, 1999, 419, 1999}};
static const uint32_t GPU_SHOW_RATES[] = {984, 37};
constexpr uint32_t GPU_LIST_RATE = 60;

enum { GPU_REGION_PIXELS = 4 };

static inline void gpu_region_done(void *user, int status) {
    *(int *)user = status;
}

/* Draws a row of four texels through a region clamp whose low end lies past its high end. Texels
 * left of the low end read the low end and the rest read the high end, on every device. Gives true
 * when the pixels say so. */
static inline bool gpu_inverted_region(const MoTechGpuApi *api) {
    static const uint32_t texels[GPU_REGION_PIXELS] = {0xff000010u, 0xff000020u, 0xff000030u,
                                                       0xff000040u};
    const uint32_t wanted[GPU_REGION_PIXELS] = {texels[2], texels[2], texels[0], texels[0]};
    uint32_t pixels[GPU_REGION_PIXELS] = {0};
    int status = MOTECH_ERR_IO;
    MoTechGpuVertex v[3] = {{.w = 1, .t = 0.5f, .q = 1, .a = 1},
                            {.x = 8, .w = 1, .s = 2, .t = 0.5f, .q = 1, .a = 1},
                            {.y = 2, .w = 1, .t = 0.5f, .q = 1, .a = 1}};
    MoTechGpuDraw draw = {.pipeline = {.one = 1.0f,
                                       .color_mask = 0xf,
                                       .textured = 1,
                                       .sampler = {.texture = 902,
                                                   .wrap_u = MOTECH_GPU_WRAP_REGION_CLAMP,
                                                   .wrap_v = MOTECH_GPU_WRAP_CLAMP,
                                                   .min_u = 2,
                                                   .max_u = 0,
                                                   .function = MOTECH_GPU_TEX_DECAL,
                                                   .alpha_from_texture = 1,
                                                   .uv_scale = 1.0f}},
                          .vertex_count = 3};
    MoTechGpuCommand c[7] = {
        {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {901, GPU_REGION_PIXELS, 1, 0}},
        {.kind = MOTECH_GPU_CREATE_TEXTURE, .as.texture = {902, GPU_REGION_PIXELS, 1, 1}},
        {.kind = MOTECH_GPU_UPLOAD_TEXTURE},
        {.kind = MOTECH_GPU_PASS},
        {.kind = MOTECH_GPU_READBACK},
        {.kind = MOTECH_GPU_DESTROY_TEXTURE, .as.texture = {.texture = 902}},
        {.kind = MOTECH_GPU_DESTROY_TARGET, .as.target = {.target = 901}}};
    c[2].as.upload = (MoTechGpuUploadCommand){.name = 902,
                                              .rect = {0, 0, GPU_REGION_PIXELS, 1},
                                              .pixels = texels,
                                              .pixel_count = GPU_REGION_PIXELS};
    c[3].as.pass = (MoTechGpuPassCommand){.color = 901, .draws = &draw, .draw_count = 1};
    c[4].as.readback = (MoTechGpuReadback){
        901, {0, 0, GPU_REGION_PIXELS, 1}, pixels, GPU_REGION_PIXELS, gpu_region_done, &status};
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), c, 7, v, 3};
    bool same = api->replay(api->self, &list) == MOTECH_OK && status == MOTECH_OK;
    for (size_t i = 0; i < GPU_REGION_PIXELS; i++) {
        same = same && pixels[i] == wanted[i];
    }
    return same;
}

/* Runs every size and rate and returns the number of failures. */
static inline uint32_t gpu_check_cases(const MoTechConformanceGpu *stage,
                                       MoTechConformanceLogFn log) {
    MoTechConformance report;
    motech_conformance_init(&report, log, nullptr);
    for (size_t i = 0; i < sizeof GPU_SIZES / sizeof GPU_SIZES[0]; i++) {
        (void)motech_conformance_gpu_size(&report, stage, &GPU_SIZES[i]);
    }
    for (size_t i = 0; i < sizeof GPU_SHOW_RATES / sizeof GPU_SHOW_RATES[0]; i++) {
        (void)motech_conformance_gpu_rate(&report, stage, GPU_SHOW_RATES[i], GPU_LIST_RATE);
    }
    return report.failed;
}

#endif

#ifndef MOTECH_TEST_GPU_LOAN_H
#define MOTECH_TEST_GPU_LOAN_H

#include <stdlib.h>
#include <string.h>

#include "motech/conformance.h"

/* Shows two borrowed textures on a real device and on the software device and compares the output.
 */

enum {
    GPU_LOAN_WIDTH = 61,
    GPU_LOAN_HEIGHT = 45,
    GPU_LOAN_FIELDS = 2,
    GPU_LOAN_CASES = 80, /* each of the five places with each of the 16 settings */
    GPU_LOAN_STEP = 2    /* the most that a byte of a driver may differ */
};

/* The pictures of the title, in the order in which their rows are stored. */
typedef struct GpuLoanScene {
    uint32_t pixels[GPU_LOAN_FIELDS][GPU_LOAN_WIDTH * GPU_LOAN_HEIGHT];
} GpuLoanScene;

static inline void gpu_loan_done(void *user, int status) {
    *(int *)user = status;
}

/* Paints both pictures so that no two rows or columns are alike. */
static inline void gpu_loan_paint(GpuLoanScene *scene) {
    for (uint32_t i = 0; i < GPU_LOAN_WIDTH * GPU_LOAN_HEIGHT; i++) {
        uint32_t x = i % GPU_LOAN_WIDTH;
        uint32_t y = i / GPU_LOAN_WIDTH;
        scene->pixels[0][i] = 0xff000000u | (x * 4) | (y * 5) << 8 | ((x * y) & 0xffu) << 16;
        scene->pixels[1][i] = 0x80000000u | (y * 5) | (255 - x * 4) << 8 | ((x ^ y) & 0xffu) << 16;
    }
}

/* Replays the start or the end of both loans on one device. */
static inline int gpu_loan_switch(const MoTechGpuApi *api, const MoTechGpuBorrowCommand *lent,
                                  uint32_t bottom_up, bool starts) {
    MoTechGpuCommand c[GPU_LOAN_FIELDS] = {{.kind = MOTECH_GPU_DESTROY_TARGET},
                                           {.kind = MOTECH_GPU_DESTROY_TARGET}};
    for (uint32_t i = 0; i < GPU_LOAN_FIELDS; i++) {
        if (starts) {
            c[i].kind = MOTECH_GPU_BORROW_TARGET;
            c[i].as.borrow = lent[i];
            c[i].as.borrow.target = i + 1;
            c[i].as.borrow.width = GPU_LOAN_WIDTH;
            c[i].as.borrow.height = GPU_LOAN_HEIGHT;
            c[i].as.borrow.bottom_up = bottom_up;
        } else {
            c[i].as.target.target = i + 1;
        }
    }
    const MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), c, GPU_LOAN_FIELDS, nullptr, 0};
    return api->replay(api->self, &list);
}

/* One show of the loans: a picture in black bars, the whole output, a zoomed block, or the whole
 * picture or a block past the edge, each at its own size. */
static inline MoTechGpuShow gpu_loan_show(uint32_t n, int32_t width, int32_t height) {
    static const uint32_t texels[4] = {0xff0000ffu, 0x8000ff00u, 0x40ff0000u, 0xc0ffffffu};
    static const uint32_t indices[3] = {0, 1, 2};
    static const MoTechGpuOverlayVertex corners[3] = {{10, 90, 0, 0, {1, 0, 0, 0.5f}},
                                                      {90, 200, 1, 0, {0, 1, 0, 1}},
                                                      {20, 220, 0, 1, {0, 0, 1, 0.25f}}};
    static const MoTechGpuOverlayQuad quads[2] = {
        {10.3f, 8.7f, 90, 40, 0, 0, 1, 1, {1, 1, 1, 0.5f}},
        {150, 100, 99, 77, -0.5f, 0, 1.5f, 1, {1, 0.5f, 1, 1}}};
    static const MoTechGpuOverlayRun runs[3] = {{.quads = quads,
                                                 .quad_count = 1,
                                                 .vertices = corners,
                                                 .vertex_count = 3,
                                                 .indices = indices,
                                                 .index_count = 3},
                                                {.key = 71,
                                                 .texture_width = 2,
                                                 .texture_height = 2,
                                                 .texels = texels,
                                                 .linear = 1,
                                                 .repeat = 1,
                                                 .blend = MOTECH_GPU_OVERLAY_BLEND_ADDITIVE,
                                                 .quads = &quads[1],
                                                 .quad_count = 1},
                                                {.key = 72,
                                                 .texture_width = 2,
                                                 .texture_height = 2,
                                                 .texels = texels,
                                                 .field_spread = 1.5f,
                                                 .quads = quads,
                                                 .quad_count = 2}};
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                          .target = 1,
                          .other_field = n / 2 % 2 == 0 ? MOTECH_GPU_NO_NAME : 2,
                          .source = {0, 0, GPU_LOAN_WIDTH, GPU_LOAN_HEIGHT},
                          .parity = n / 4 % 2,
                          .dest = {(width - height * 4 / 3) / 2, 0, height * 4 / 3, height},
                          .linear = n % 2,
                          .brightness = 0.85f,
                          .design_width = 320,
                          .design_height = 240,
                          .overlay = runs,
                          .overlay_count = n / 8 % 2 == 0 ? 0 : 3};
    if (n % 5 == 1) {
        show.dest = (MoTechGpuRect){0, 0, width, height};
    } else if (n % 5 == 2) {
        show.source = (MoTechGpuRect){7, 5, 31, 22};
        show.dest = (MoTechGpuRect){-9, -4, width + 20, height + 3};
    } else if (n % 5 == 3) {
        show.dest = (MoTechGpuRect){19, 33, GPU_LOAN_WIDTH, GPU_LOAN_HEIGHT};
    } else if (n % 5 == 4) {
        show.source = (MoTechGpuRect){7, 5, 31, 22};
        show.dest = (MoTechGpuRect){-9, height - 13, 31, 22};
    }
    return show;
}

/* The largest difference of any byte of two pictures. */
static inline uint32_t gpu_loan_worst(const uint32_t *a, const uint32_t *b, size_t count) {
    uint32_t worst = 0;
    for (size_t i = 0; i < count; i++) {
        for (uint32_t shift = 0; shift < 32; shift += 8) {
            int apart = abs((int)(a[i] >> shift & 0xffu) - (int)(b[i] >> shift & 0xffu));
            worst = (uint32_t)apart > worst ? (uint32_t)apart : worst;
        }
    }
    return worst;
}

/* Shows every case at one output size and returns the number that differ. */
static inline uint32_t gpu_loan_size(const MoTechConformanceGpu *stages, uint32_t *pixels,
                                     int32_t width, int32_t height, MoTechConformanceLogFn log) {
    uint32_t failed = 0;
    size_t count = (size_t)width * (size_t)height;
    for (uint32_t n = 0; n < GPU_LOAN_CASES; n++) {
        MoTechGpuShow show = gpu_loan_show(n, width, height);
        bool good = true;
        for (size_t i = 0; i < 2; i++) {
            int status = MOTECH_ERR_IO;
            const MoTechGpuReadback capture = {0,     {0, 0, width, height}, pixels + i * count,
                                               count, gpu_loan_done,         &status};
            show.capture = &capture;
            const MoTechGpuApi *api = stages[i].api;
            if (api->show(api->self, &show) != MOTECH_OK || status != MOTECH_OK) {
                log(nullptr, api->error(api->self));
                good = false;
            }
        }
        if (!good || gpu_loan_worst(pixels, pixels + count, count) > GPU_LOAN_STEP) {
            log(nullptr, "a borrowed picture differs from the software device");
            failed++;
        }
    }
    return failed;
}

static inline int gpu_loan_soft_output(void *user, int32_t width, int32_t height) {
    return motech_gpu_soft_set_output((MoTechGpuSoft *)user, width, height);
}

/* Lends both pictures in both row orders and compares every case at 4:3, 16:9 and an upright size.
 * `lent` names the textures of the device, which hold the pixels of the scene. */
static inline uint32_t gpu_loan_compare(const MoTechConformanceGpu *stage, GpuLoanScene *scene,
                                        const MoTechGpuBorrowCommand *lent,
                                        MoTechConformanceLogFn log) {
    static const int32_t sizes[][2] = {{320, 240}, {427, 240}, {101, 199}};
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    uint32_t *pixels = (uint32_t *)calloc((size_t)2 * 427 * 240, sizeof(uint32_t));
    if (!soft || !pixels) {
        motech_gpu_soft_destroy(soft);
        free(pixels);
        log(nullptr, "no memory for the borrowed pictures");
        return 1;
    }
    const MoTechConformanceGpu stages[2] = {
        *stage, {motech_gpu_soft_api(soft), gpu_loan_soft_output, soft}};
    const MoTechGpuBorrowCommand held[GPU_LOAN_FIELDS] = {{.object = scene->pixels[0]},
                                                          {.object = scene->pixels[1]}};
    uint32_t failed = 0;
    for (uint32_t bottom_up = 0; bottom_up < 2; bottom_up++) {
        failed += gpu_loan_switch(stages[0].api, lent, bottom_up, true) != MOTECH_OK;
        failed += gpu_loan_switch(stages[1].api, held, bottom_up, true) != MOTECH_OK;
        for (size_t i = 0; failed == 0 && i < sizeof sizes / sizeof sizes[0]; i++) {
            for (size_t s = 0; s < 2; s++) {
                failed +=
                    stages[s].set_output(stages[s].user, sizes[i][0], sizes[i][1]) != MOTECH_OK;
            }
            failed += gpu_loan_size(stages, pixels, sizes[i][0], sizes[i][1], log);
        }
        failed += gpu_loan_switch(stages[0].api, lent, bottom_up, false) != MOTECH_OK;
        failed += gpu_loan_switch(stages[1].api, held, bottom_up, false) != MOTECH_OK;
    }
    motech_gpu_soft_destroy(soft);
    free(pixels);
    return failed;
}

#endif

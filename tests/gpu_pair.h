#ifndef MOTECH_TEST_GPU_PAIR_H
#define MOTECH_TEST_GPU_PAIR_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "motech/conformance.h"

/*
 * Runs one list on the software device and on a GL device and compares the pixels they give. The
 * software device is the reference.
 */

enum { PAIR_DRAWS = 3074, PAIR_CORNERS = 6, PAIR_TEXT = 320, PAIR_CHANNELS = 4 };
constexpr uint32_t PAIR_ALL = 0xfu;
constexpr uint32_t PAIR_BYTE = 0xffu;

typedef struct GpuPair {
    MoTechConformanceGpu soft, gl;
    MoTechConformanceLogFn log;
    uint32_t failed;
    uint64_t seed;
    /* the draws of the next pass and their vertices */
    MoTechGpuDraw draws[PAIR_DRAWS];
    MoTechGpuVertex vertices[PAIR_DRAWS * PAIR_CORNERS];
    uint32_t draw_count, vertex_count;
} GpuPair;

/* What the corners of a quad carry. */
typedef struct PairLook {
    float z, w, fog;
    float color[PAIR_CHANNELS];
    float s0, t0, s1, t1;
    float u0, v0, u1, v1; /* of the lightmap */
} PairLook;

static inline void pair_fail(GpuPair *pair, const char *line) {
    pair->failed++;
    pair->log(nullptr, line);
}

/* A number from 0 below `count`, the same on every run. */
static inline uint32_t pair_random(GpuPair *pair, uint32_t count) {
    pair->seed ^= pair->seed << 13;
    pair->seed ^= pair->seed >> 7;
    pair->seed ^= pair->seed << 17;
    return (uint32_t)((pair->seed >> 16) % count);
}

/* The same number as a float. */
static inline float pair_number(GpuPair *pair, uint32_t count) {
    uint32_t number = pair_random(pair, count);
    return (float)number;
}

static inline float pair_byte(GpuPair *pair) {
    return pair_number(pair, PAIR_BYTE + 1) / (float)PAIR_BYTE;
}

static inline PairLook pair_look(float r, float g, float b, float a) {
    return (PairLook){.z = 0.5f,
                      .w = 1.0f,
                      .fog = 1.0f,
                      .color = {r, g, b, a},
                      .s1 = 1.0f,
                      .t1 = 1.0f,
                      .u1 = 1.0f,
                      .v1 = 1.0f};
}

static inline MoTechGpuPipeline pair_pipeline(void) {
    return (MoTechGpuPipeline){.one = 1.0f,
                               .alpha_compare = MOTECH_GPU_COMPARE_ALWAYS,
                               .depth_compare = MOTECH_GPU_COMPARE_ALWAYS,
                               .color_mask = PAIR_ALL,
                               .sampler = {.alpha_from_texture = 1, .uv_scale = 1.0f}};
}

/* Records one triangle in target pixels as a draw of its own. */
static inline void pair_triangle(GpuPair *pair, const MoTechGpuPipeline *p,
                                 const MoTechGpuVertex corners[3]) {
    if (pair->draw_count >= PAIR_DRAWS) {
        pair_fail(pair, "too many draws in one pass");
        return;
    }
    pair->draws[pair->draw_count++] = (MoTechGpuDraw){*p, pair->vertex_count, 3};
    memcpy(&pair->vertices[pair->vertex_count], corners, 3 * sizeof corners[0]);
    pair->vertex_count += 3;
}

/* Records a quad over a rectangle of a target of the given size, in the space of the pipeline. */
static inline void pair_quad(GpuPair *pair, const MoTechGpuPipeline *p, MoTechGpuRect r,
                             const PairLook *look, int32_t width, int32_t height) {
    static const bool right[PAIR_CORNERS] = {false, true, true, false, true, false};
    static const bool below[PAIR_CORNERS] = {false, false, true, false, true, true};
    if (pair->draw_count >= PAIR_DRAWS) {
        pair_fail(pair, "too many draws in one pass");
        return;
    }
    pair->draws[pair->draw_count++] = (MoTechGpuDraw){*p, pair->vertex_count, PAIR_CORNERS};
    for (size_t i = 0; i < PAIR_CORNERS; i++) {
        float x = (float)(r.x + (right[i] ? r.width : 0));
        float y = (float)(r.y + (below[i] ? r.height : 0));
        MoTechGpuVertex v = {.x = x,
                             .y = y,
                             .z = look->z,
                             .w = look->w,
                             .s = right[i] ? look->s1 : look->s0,
                             .t = below[i] ? look->t1 : look->t0,
                             .q = 1.0f,
                             .r = look->color[0],
                             .g = look->color[1],
                             .b = look->color[2],
                             .a = look->color[3],
                             .fog = look->fog,
                             .u2 = right[i] ? look->u1 : look->u0,
                             .v2 = below[i] ? look->v1 : look->v0};
        if (p->space == MOTECH_GPU_SPACE_CLIP) {
            v.x = (x / (float)width * 2.0f - 1.0f) * look->w;
            v.y = (1.0f - y / (float)height * 2.0f) * look->w;
            v.z = (1.0f - look->z) * look->w;
        }
        pair->vertices[pair->vertex_count++] = v;
    }
}

/* Replays one list on both devices. */
static inline void pair_replay(GpuPair *pair, const MoTechGpuCommand *commands, size_t count) {
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), commands, count, pair->vertices,
                          pair->vertex_count};
    const MoTechGpuApi *apis[] = {pair->soft.api, pair->gl.api};
    for (size_t i = 0; i < 2; i++) {
        if (apis[i]->replay(apis[i]->self, &list) != MOTECH_OK) {
            pair_fail(pair, apis[i]->error(apis[i]->self));
        }
    }
}

static inline void pair_command(GpuPair *pair, MoTechGpuCommand command) {
    pair_replay(pair, &command, 1);
}

static inline void pair_target(GpuPair *pair, uint32_t name, int32_t width, int32_t height) {
    pair_command(pair, (MoTechGpuCommand){.kind = MOTECH_GPU_CREATE_TARGET,
                                          .as.target = {name, width, height, 1}});
}

static inline void pair_drop_target(GpuPair *pair, uint32_t name) {
    pair_command(
        pair, (MoTechGpuCommand){.kind = MOTECH_GPU_DESTROY_TARGET, .as.target = {.target = name}});
}

static inline void pair_drop_texture(GpuPair *pair, uint32_t name) {
    pair_command(pair, (MoTechGpuCommand){.kind = MOTECH_GPU_DESTROY_TEXTURE,
                                          .as.texture = {.texture = name}});
}

/* Makes a texture whose texels of every level are noise. */
static inline void pair_texture(GpuPair *pair, uint32_t name, int32_t width, int32_t height,
                                uint32_t levels) {
    pair_command(pair, (MoTechGpuCommand){.kind = MOTECH_GPU_CREATE_TEXTURE,
                                          .as.texture = {name, width, height, levels}});
    uint32_t *texels = (uint32_t *)malloc((size_t)width * (size_t)height * sizeof(uint32_t));
    if (!texels) {
        pair_fail(pair, "no memory for texels");
        return;
    }
    for (uint32_t level = 0; level < levels; level++) {
        size_t count = (size_t)width * (size_t)height;
        for (size_t i = 0; i < count; i++) {
            texels[i] = pair_random(pair, 0xffffffu) | (pair_random(pair, PAIR_BYTE + 1) << 24);
        }
        MoTechGpuCommand c = {.kind = MOTECH_GPU_UPLOAD_TEXTURE};
        c.as.upload = (MoTechGpuUploadCommand){.name = name,
                                               .level = level,
                                               .rect = {0, 0, width, height},
                                               .pixels = texels,
                                               .pixel_count = count};
        pair_command(pair, c);
        width = width > 1 ? width / 2 : 1;
        height = height > 1 ? height / 2 : 1;
    }
    free(texels);
}

/* Runs the recorded draws as one pass and forgets them. */
static inline void pair_pass(GpuPair *pair, MoTechGpuPassCommand pass) {
    pass.draws = pair->draws;
    pass.draw_count = pair->draw_count;
    pair_command(pair, (MoTechGpuCommand){.kind = MOTECH_GPU_PASS, .as.pass = pass});
    pair->draw_count = 0;
    pair->vertex_count = 0;
}

static inline MoTechGpuPassCommand pair_clear(uint32_t target, uint32_t color, float depth) {
    return (MoTechGpuPassCommand){.color = target,
                                  .depth = target,
                                  .clears_color = 1,
                                  .clear_color = color,
                                  .clears_depth = 1,
                                  .clear_depth = depth};
}

static inline void pair_done(void *user, int status) {
    *(int *)user = status;
}

/* True when every channel of two pixels is within the tolerance. */
static inline bool pair_near(uint32_t a, uint32_t b, int32_t tolerance) {
    for (uint32_t i = 0; i < PAIR_CHANNELS; i++) {
        int32_t d = (int32_t)((a >> (i * 8)) & PAIR_BYTE) - (int32_t)((b >> (i * 8)) & PAIR_BYTE);
        if (d > tolerance || d < -tolerance) {
            return false;
        }
    }
    return true;
}

/* Counts the pixels that differ and names the first. */
static inline void pair_judge(GpuPair *pair, const uint32_t *soft, const uint32_t *gl, size_t count,
                              int32_t width, int32_t tolerance, const char *what) {
    size_t wrong = 0;
    size_t first = 0;
    for (size_t i = 0; i < count; i++) {
        if (!pair_near(soft[i], gl[i], tolerance)) {
            first = wrong == 0 ? i : first;
            wrong++;
        }
    }
    if (wrong > 0) {
        char text[PAIR_TEXT];
        int wrote = snprintf(
            text, sizeof text, "%s: %zu pixels differ, first at %zu,%zu software %08x GL %08x",
            what, wrong, first % (size_t)width, first / (size_t)width, soft[first], gl[first]);
        pair_fail(pair, wrote > 0 ? text : what);
    }
}

/* Reads a whole target from both devices and compares. Gives the software pixels to `keep`. */
static inline void pair_compare(GpuPair *pair, uint32_t target, int32_t width, int32_t height,
                                int32_t tolerance, const char *what, uint32_t *keep) {
    size_t count = (size_t)width * (size_t)height;
    uint32_t *pixels = (uint32_t *)calloc(count * 2, sizeof(uint32_t));
    if (!pixels) {
        pair_fail(pair, "no memory for a readback");
        return;
    }
    const MoTechGpuApi *apis[] = {pair->soft.api, pair->gl.api};
    for (size_t i = 0; i < 2; i++) {
        int status = MOTECH_ERR_IO;
        MoTechGpuCommand c = {.kind = MOTECH_GPU_READBACK};
        c.as.readback = (MoTechGpuReadback){
            target, {0, 0, width, height}, pixels + i * count, count, pair_done, &status};
        MoTechGpuList list = {
            .table = MOTECH_TABLE_HEADER(MoTechGpuList), .commands = &c, .command_count = 1};
        if (apis[i]->replay(apis[i]->self, &list) != MOTECH_OK || status != MOTECH_OK) {
            pair_fail(pair, apis[i]->error(apis[i]->self));
        }
    }
    pair_judge(pair, pixels, pixels + count, count, width, tolerance, what);
    if (keep) {
        memcpy(keep, pixels, count * sizeof(uint32_t));
    }
    free(pixels);
}

#endif

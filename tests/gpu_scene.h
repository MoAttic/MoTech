#ifndef MOTECH_TEST_GPU_SCENE_H
#define MOTECH_TEST_GPU_SCENE_H

#include <stdlib.h>

#include "motech/gpu.h"

/*
 * Made up pictures that use every state of a draw and of a show. One seed gives one picture, so two
 * devices that draw it can be compared pixel by pixel.
 */

enum : uint32_t {
    SCENE_TARGET = 1,
    SCENE_OTHER = 2, /* the target of the other rows of a woven show */
    SCENE_MIPPED = 1,
    SCENE_ODD = 2, /* sides that are no power of two */
    SCENE_DRAWS = 8,
    SCENE_CORNERS = 9, /* of a draw */
    SCENE_QUADS = 3
};
constexpr int32_t SCENE_WIDTH = 99;
constexpr int32_t SCENE_HEIGHT = 85;
constexpr int32_t SCENE_SHOW_WIDTH = 149;
constexpr int32_t SCENE_SHOW_HEIGHT = 111;
constexpr size_t SCENE_SHOW_PIXELS = (size_t)SCENE_SHOW_WIDTH * (size_t)SCENE_SHOW_HEIGHT;
constexpr int32_t SCENE_MIPPED_SIDE = 16;
constexpr size_t SCENE_MIPPED_TEXELS = 341; /* of the levels 16, 8, 4, 2 and 1 */
constexpr uint32_t SCENE_LEVELS = 5;
constexpr int32_t SCENE_ODD_WIDTH = 13;
constexpr int32_t SCENE_ODD_HEIGHT = 7;
constexpr size_t SCENE_ODD_TEXELS = 91;

typedef struct Scene {
    uint32_t state; /* of the numbers */
    MoTechGpuVertex vertices[(size_t)SCENE_DRAWS * SCENE_CORNERS];
    MoTechGpuDraw draws[SCENE_DRAWS];
    uint32_t mipped[SCENE_MIPPED_TEXELS];
    uint32_t odd[SCENE_ODD_TEXELS];
    MoTechGpuOverlayQuad quads[SCENE_QUADS];
    MoTechGpuOverlayVertex corners[SCENE_CORNERS];
    uint32_t shown[SCENE_SHOW_PIXELS];
} Scene;

/* A number below a limit. */
static inline uint32_t scene_below(Scene *s, uint32_t limit) {
    s->state = s->state * 1664525u + 1013904223u;
    return (s->state >> 8u) % limit;
}

/* A number from low to high in 4096 steps. */
static inline float scene_between(Scene *s, float low, float high) {
    const uint32_t steps = scene_below(s, 4097);
    return low + (high - low) * (float)steps / 4096.0f;
}

static inline uint32_t scene_flag(Scene *s) {
    return scene_below(s, 2);
}

static inline void scene_texels(Scene *s, uint32_t *texels, size_t count) {
    for (size_t i = 0; i < count; i++) {
        texels[i] = scene_below(s, 1u << 16u) << 16u | scene_below(s, 1u << 16u);
    }
}

static inline MoTechGpuSampler scene_sampler(Scene *s) {
    const bool mipped = scene_flag(s) != 0;
    return (MoTechGpuSampler){.texture = mipped ? SCENE_MIPPED : SCENE_ODD,
                              .linear = scene_flag(s),
                              .mip_linear = scene_flag(s),
                              .wrap_u = scene_below(s, 4),
                              .wrap_v = scene_below(s, 4),
                              .min_u = (int32_t)scene_below(s, 8),
                              .max_u = (int32_t)scene_below(s, 16),
                              .min_v = (int32_t)scene_below(s, 8),
                              .max_v = (int32_t)scene_below(s, 16),
                              .function = scene_below(s, 4),
                              .alpha_from_texture = scene_flag(s),
                              .lod_bias = scene_between(s, -1.0f, 1.0f),
                              .uv_scale = 1.0f};
}

static inline MoTechGpuPipeline scene_pipeline(Scene *s) {
    MoTechGpuPipeline p = {.space = scene_flag(s),
                           .one = scene_flag(s) != 0 ? 1.0f : 128.0f / 255.0f,
                           .blend = {.enabled = scene_flag(s),
                                     .equation = scene_below(s, 3),
                                     .source = scene_below(s, 9),
                                     .destination = scene_below(s, 9),
                                     .constant = scene_between(s, 0.0f, 1.0f),
                                     .source_scale = scene_between(s, 0.5f, 2.0f)},
                           .alpha_test = scene_flag(s),
                           .alpha_compare = scene_below(s, 8),
                           .alpha_reference = scene_between(s, 0.0f, 1.0f),
                           .depth_test = scene_flag(s),
                           .depth_compare = scene_below(s, 8),
                           .depth_write = scene_flag(s),
                           .color_mask = scene_flag(s) != 0 ? 15u : scene_below(s, 16),
                           .textured = scene_flag(s),
                           .sampler = scene_sampler(s),
                           .lightmapped = scene_flag(s),
                           .lightmap = scene_sampler(s),
                           .fog = scene_flag(s),
                           .fog_color = {scene_between(s, 0.0f, 1.0f), 0.5f, 0.25f},
                           .force_alpha = scene_flag(s)};
    p.lightmap.function = MOTECH_GPU_TEX_MODULATE;
    p.lightmap.alpha_from_texture = 0;
    if (scene_below(s, 4) == 0) {
        p.scissor =
            (MoTechGpuRect){(int32_t)scene_below(s, 90), (int32_t)scene_below(s, 60), 80, 50};
    }
    return p;
}

/* A corner. A flat draw has one color, and one of target space reaches past the target. */
static inline MoTechGpuVertex scene_corner(Scene *s, bool clip, bool flat) {
    const float w = clip ? scene_between(s, 0.25f, 9.0f) : 1.0f;
    MoTechGpuVertex v = {.x = clip ? scene_between(s, -1.5f, 1.5f) * w : scene_between(s, -30, 130),
                         .y = clip ? scene_between(s, -1.5f, 1.5f) * w : scene_between(s, -30, 115),
                         .z = scene_between(s, -0.1f, 1.1f) * w,
                         .w = w,
                         .s = scene_between(s, -2.0f, 3.0f),
                         .t = scene_between(s, -2.0f, 3.0f),
                         .q = scene_flag(s) != 0 ? 1.0f : scene_between(s, 0.5f, 2.0f),
                         .r = 0.75f,
                         .g = 0.5f,
                         .b = 0.25f,
                         .a = 0.5f,
                         .fog = scene_between(s, 0.0f, 1.0f),
                         .u2 = scene_between(s, -1.0f, 2.0f),
                         .v2 = scene_between(s, -1.0f, 2.0f)};
    if (!flat) {
        v.r = scene_between(s, 0.0f, 2.0f);
        v.g = scene_between(s, 0.0f, 2.0f);
        v.b = scene_between(s, 0.0f, 2.0f);
        v.a = scene_between(s, 0.0f, 1.0f);
    }
    return v;
}

/* The corners of a draw. Its last two triangles share an edge, and one of three draws has a row of
 * whole pixels as an edge. */
static inline void scene_shape(Scene *s, MoTechGpuVertex v[SCENE_CORNERS], bool clip) {
    const bool flat = scene_flag(s) != 0;
    for (size_t i = 0; i < SCENE_CORNERS; i++) {
        v[i] = scene_corner(s, clip, flat);
    }
    v[6] = v[5];
    v[7] = v[4];
    if (!clip && scene_below(s, 3) == 0) {
        v[0].y = v[1].y = 40.5f;
        v[2].x = v[0].x = 20.5f;
    }
    if (scene_below(s, 4) == 0) { /* one value for the whole triangle */
        const MoTechGpuVertex a = v[0];
        for (size_t i = 1; i < 3; i++) {
            const MoTechGpuVertex at = v[i];
            v[i] = a;
            v[i].x = at.x;
            v[i].y = at.y;
        }
    }
}

static inline void scene_make(Scene *s, uint32_t seed) {
    s->state = seed * 7919u + 1u;
    scene_texels(s, s->mipped, SCENE_MIPPED_TEXELS);
    scene_texels(s, s->odd, SCENE_ODD_TEXELS);
    for (uint32_t i = 0; i < SCENE_DRAWS; i++) {
        const uint32_t first = i * SCENE_CORNERS;
        s->draws[i] = (MoTechGpuDraw){scene_pipeline(s), first, SCENE_CORNERS};
        scene_shape(s, &s->vertices[first], s->draws[i].pipeline.space == MOTECH_GPU_SPACE_CLIP);
    }
    for (size_t i = 0; i < SCENE_QUADS; i++) {
        s->quads[i] = (MoTechGpuOverlayQuad){.x = scene_between(s, -10, 80),
                                             .y = scene_between(s, -10, 80),
                                             .width = scene_between(s, 0, 60),
                                             .height = scene_between(s, 0, 60),
                                             .u1 = 1.5f,
                                             .v1 = 1.0f,
                                             .color = {1.0f, 0.5f, 1.0f, 0.5f}};
    }
    for (size_t i = 0; i < SCENE_CORNERS; i++) {
        s->corners[i] = (MoTechGpuOverlayVertex){.x = scene_between(s, -10, 110),
                                                 .y = scene_between(s, -10, 110),
                                                 .u = scene_between(s, -1, 2),
                                                 .v = scene_between(s, -1, 2),
                                                 .color = {scene_between(s, 0, 1), 1, 1, 0.5f}};
    }
}

static inline void scene_done(void *user, int status) {
    *(int *)user = status;
}

static inline bool scene_replay(const Scene *s, const MoTechGpuApi *api,
                                const MoTechGpuCommand *commands, size_t count) {
    const MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), commands, count, s->vertices,
                                sizeof s->vertices / sizeof s->vertices[0]};
    return api->replay(api->self, &list) == MOTECH_OK;
}

/* Makes the targets and the textures of a scene on a new device. */
static inline bool scene_load(const Scene *s, const MoTechGpuApi *api) {
    MoTechGpuCommand c[4 + SCENE_LEVELS + 1] = {
        {.kind = MOTECH_GPU_CREATE_TARGET,
         .as.target = {SCENE_TARGET, SCENE_WIDTH, SCENE_HEIGHT, 1}},
        {.kind = MOTECH_GPU_CREATE_TARGET,
         .as.target = {SCENE_OTHER, SCENE_WIDTH, SCENE_HEIGHT, 0}},
        {.kind = MOTECH_GPU_CREATE_TEXTURE,
         .as.texture = {SCENE_MIPPED, SCENE_MIPPED_SIDE, SCENE_MIPPED_SIDE, SCENE_LEVELS}},
        {.kind = MOTECH_GPU_CREATE_TEXTURE,
         .as.texture = {SCENE_ODD, SCENE_ODD_WIDTH, SCENE_ODD_HEIGHT, 1}},
        {.kind = MOTECH_GPU_UPLOAD_TEXTURE,
         .as.upload = {.name = SCENE_ODD,
                       .rect = {0, 0, SCENE_ODD_WIDTH, SCENE_ODD_HEIGHT},
                       .pixels = s->odd,
                       .pixel_count = SCENE_ODD_TEXELS}}};
    size_t first = 0;
    for (uint32_t level = 0; level < SCENE_LEVELS; level++) {
        const int32_t side = (int32_t)((uint32_t)SCENE_MIPPED_SIDE >> level);
        const size_t count = (size_t)side * (size_t)side;
        c[5 + level] = (MoTechGpuCommand){.kind = MOTECH_GPU_UPLOAD_TEXTURE,
                                          .as.upload = {.name = SCENE_MIPPED,
                                                        .level = level,
                                                        .rect = {0, 0, side, side},
                                                        .pixels = &s->mipped[first],
                                                        .pixel_count = count}};
        first += count;
    }
    return scene_replay(s, api, c, sizeof c / sizeof c[0]);
}

/* Shows the drawn target into `shown`. The seed picks the filter, the place and the weave. */
static inline bool scene_show(Scene *s, const MoTechGpuApi *api, uint32_t seed) {
    static const uint32_t indices[SCENE_CORNERS] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
    static const MoTechGpuRect dests[] = {{0, 0, SCENE_SHOW_WIDTH, SCENE_SHOW_HEIGHT},
                                          {-30, 20, 260, 140},
                                          {17, -50, 90, 400},
                                          {40, 30, SCENE_WIDTH, SCENE_HEIGHT}};
    const MoTechGpuOverlayRun overlay[] = {{.quads = s->quads, .quad_count = SCENE_QUADS},
                                           {.key = 1,
                                            .texture_width = SCENE_ODD_WIDTH,
                                            .texture_height = SCENE_ODD_HEIGHT,
                                            .texels = s->odd,
                                            .linear = seed % 2,
                                            .blend = seed / 2 % 2,
                                            .quads = s->quads,
                                            .quad_count = SCENE_QUADS,
                                            .repeat = seed / 4 % 2,
                                            .vertices = s->corners,
                                            .vertex_count = SCENE_CORNERS,
                                            .indices = indices,
                                            .index_count = SCENE_CORNERS}};
    int status = MOTECH_ERR_IO;
    const MoTechGpuReadback capture = {.rect = {0, 0, SCENE_SHOW_WIDTH, SCENE_SHOW_HEIGHT},
                                       .pixels = s->shown,
                                       .pixel_count = SCENE_SHOW_PIXELS,
                                       .done = scene_done,
                                       .user = &status};
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                          .target = SCENE_TARGET,
                          .other_field = seed % 3 == 0 ? SCENE_OTHER : MOTECH_GPU_NO_NAME,
                          .source = {0, 0, SCENE_WIDTH, SCENE_HEIGHT},
                          .parity = seed / 2 % 2,
                          .dest = dests[seed % 4],
                          .linear = (uint32_t)(seed % 5 != 0),
                          .brightness = seed % 7 == 0 ? 0.6f : 1.0f,
                          .design_width = 100,
                          .design_height = 100,
                          .overlay = overlay,
                          .overlay_count = seed / 8 % 3,
                          .capture = &capture};
    if (seed % 4 == 1) {
        show.source = (MoTechGpuRect){11, 7, 60, 41};
    }
    return api->show(api->self, &show) == MOTECH_OK && status == MOTECH_OK;
}

/* Draws the scene of a seed on a device and shows it into `shown`. */
static inline bool scene_draw(Scene *s, MoTechGpuSoft *soft, uint32_t seed) {
    const MoTechGpuApi *api = motech_gpu_soft_api(soft);
    scene_make(s, seed);
    const MoTechGpuCommand passes[] = {
        {.kind = MOTECH_GPU_PASS,
         .as.pass = {.color = SCENE_TARGET,
                     .depth = SCENE_TARGET,
                     .clears_color = 1,
                     .clear_color = 0x80402010u,
                     .clears_depth = 1,
                     .clear_depth = 0.25f,
                     .draws = s->draws,
                     .draw_count = SCENE_DRAWS}},
        {.kind = MOTECH_GPU_PASS,
         .as.pass = {.color = SCENE_OTHER, .clears_color = 1, .clear_color = 0xffeeddccu}}};
    api->forget(api->self);
    return motech_gpu_soft_set_output(soft, SCENE_SHOW_WIDTH, SCENE_SHOW_HEIGHT) == MOTECH_OK &&
           scene_load(s, api) && scene_replay(s, api, passes, 2) && scene_show(s, api, seed);
}

#endif

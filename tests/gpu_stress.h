#ifndef MOTECH_TEST_GPU_STRESS_H
#define MOTECH_TEST_GPU_STRESS_H

#include <stdint.h>

#include "gpu_pair.h"
#include "motech/text.h"

/* Scenes that look for places where the shaders and the software rasterizer part ways. */

enum {
    STRESS_TARGET = 5000,
    STRESS_OTHER = 5001,
    STRESS_TEXTURE = 5100,
    STRESS_TEXTURES = 4,
    STRESS_BLENDS = 3 * 9 * 9,
    STRESS_MASKS = 16,
    STRESS_DEPTHS = 8 * 2 * 2 * 3,
    STRESS_ALPHA_WIDE = 256,
    STRESS_REFERENCES = 10,
    STRESS_PASSES = 100,
    STRESS_DRAWS = 24,
    STRESS_SHOWS = 120
};

static inline MoTechGpuBlend stress_blend(uint32_t n) {
    return (MoTechGpuBlend){1, n / 81, n / 9 % 9, n % 9, 0.25f, 1.5f};
}

/* A third of the blends, with every equation, factor and mask among them. The conformance checks
 * draw every blend with the full mask. Then every depth compare, test and write at three depths
 * with masked draws, and a second pass that probes the depth each cell was left with. A driver
 * builds a program for each such state, which is slow in software, so the full product is left
 * out. */
static inline void stress_blend_depth(GpuPair *pair) {
    constexpr int32_t width = STRESS_BLENDS / 3;
    static const float depths[] = {0.25f, 0.5f, 0.75f};
    static const uint32_t blends[] = {21, 183};
    constexpr int32_t height = 1;
    pair_target(pair, STRESS_TARGET, width, height);
    PairLook look = pair_look(0.8f, 0.4f, 0.2f, 0.6f);
    for (uint32_t i = 0; i < STRESS_BLENDS / 3; i++) {
        MoTechGpuPipeline p = pair_pipeline();
        p.blend = stress_blend(i * 3 + i / 3 % 3);
        p.color_mask = (i * 7 + 1) % STRESS_MASKS;
        pair_quad(pair, &p, (MoTechGpuRect){(int32_t)i, 0, 1, 1}, &look, width, height);
    }
    pair_pass(pair, pair_clear(STRESS_TARGET, 0x66ff9933u, 0.5f));
    pair_compare(pair, STRESS_TARGET, width, height, 1, "blends and masks", nullptr);
    for (uint32_t d = 0; d < STRESS_DEPTHS; d++) {
        look.z = depths[d / 32];
        for (uint32_t i = 0; i < 2; i++) {
            MoTechGpuPipeline p = pair_pipeline();
            p.blend = stress_blend(blends[i]);
            p.blend.enabled = i;
            p.color_mask = (d * 2 + i) % STRESS_MASKS;
            p.depth_compare = d % 8;
            p.depth_test = d / 8 % 2;
            p.depth_write = d / 16 % 2;
            pair_quad(pair, &p, (MoTechGpuRect){(int32_t)i, 0, 1, 1}, &look, width, height);
        }
        pair_pass(pair, pair_clear(STRESS_TARGET, 0x66ff9933u, 0.5f));
        pair_compare(pair, STRESS_TARGET, width, height, 1, "mask and depth", nullptr);
        MoTechGpuPipeline probe = pair_pipeline();
        probe.depth_test = 1;
        for (uint32_t k = 0; k < 2; k++) {
            probe.color_mask = k == 0 ? 2u : 4u;
            probe.depth_compare = k == 0 ? MOTECH_GPU_COMPARE_GREATER : MOTECH_GPU_COMPARE_LESS;
            PairLook at = pair_look(1.0f, 1.0f, 1.0f, 1.0f);
            at.z = k == 0 ? 0.625f : 0.375f;
            pair_quad(pair, &probe, (MoTechGpuRect){0, 0, width, height}, &at, width, height);
        }
        pair_pass(pair, (MoTechGpuPassCommand){.color = STRESS_TARGET, .depth = STRESS_TARGET});
        pair_compare(pair, STRESS_TARGET, width, height, 1, "depth left behind", nullptr);
    }
    pair_drop_target(pair, STRESS_TARGET);
}

/* A fragment at the depth of the clear value meets it under every compare, at depths that a
 * driver cannot carry through its clip space without rounding. */
static inline void stress_depth_values(GpuPair *pair) {
    static const float values[] = {0.0f, 1e-7f,       0.001f, 0.1f,       0.2f, 0.3f,
                                   0.6f, 1.0f / 3.0f, 0.9f,   0.9999999f, 1.0f};
    pair_target(pair, STRESS_TARGET, 8, 1);
    for (size_t n = 0; n < sizeof values / sizeof values[0]; n++) {
        for (uint32_t i = 0; i < 8; i++) {
            MoTechGpuPipeline p = pair_pipeline();
            p.depth_test = 1;
            p.depth_compare = i;
            PairLook look = pair_look(1.0f, 1.0f, 1.0f, 1.0f);
            look.z = values[n];
            pair_quad(pair, &p, (MoTechGpuRect){(int32_t)i, 0, 1, 1}, &look, 8, 1);
        }
        pair_pass(pair, pair_clear(STRESS_TARGET, 0xff000000u, values[n]));
        char what[48];
        motech_text_message(what, sizeof what, "depth value %zu", n);
        pair_compare(pair, STRESS_TARGET, 8, 1, 0, what, nullptr);
    }
    pair_drop_target(pair, STRESS_TARGET);
}

/* Depths that are whole steps of 16 bits show the same color on both devices, to the bit and in
 * both spaces, and beside them draws of the same state without the flag. */
static inline void stress_depth_color(GpuPair *pair) {
    constexpr int32_t width = 128;
    constexpr uint32_t stride = 509; /* odd, so every low byte comes up */
    pair_target(pair, STRESS_TARGET, width, 2);
    for (uint32_t i = 0; i < (uint32_t)width * 2; i++) {
        MoTechGpuPipeline p = pair_pipeline();
        p.space = i / (uint32_t)width == 0 ? MOTECH_GPU_SPACE_TARGET : MOTECH_GPU_SPACE_CLIP;
        p.depth_color = i % 7 != 0;
        p.fog = i % 3 == 0;
        p.depth_test = i % 2;
        p.depth_write = i % 5 == 0;
        PairLook look = pair_look(1.0f, 0.0f, 1.0f, 1.0f);
        look.z = (float)(i * stride % 65536u) / 65535.0f;
        look.fog = 0.0f;
        pair_quad(pair, &p, (MoTechGpuRect){(int32_t)i % width, (int32_t)i / width, 1, 1}, &look,
                  width, 2);
    }
    pair_pass(pair, pair_clear(STRESS_TARGET, 0x66ff9933u, 0.5f));
    pair_compare(pair, STRESS_TARGET, width, 2, 0, "depth as color", nullptr);
    pair_drop_target(pair, STRESS_TARGET);
}

/* A compare boundary for every texel alpha, with both scales of one and every compare. */
static inline void stress_alpha_edges(GpuPair *pair) {
    static const float references[STRESS_REFERENCES] = {0.0f,
                                                        1.0f / 255.0f,
                                                        100.0f / 255.0f,
                                                        127.0f / 255.0f,
                                                        128.0f / 255.0f,
                                                        0.5f,
                                                        254.0f / 255.0f,
                                                        1.0f,
                                                        -1.0f,
                                                        2.0f};
    constexpr int32_t rows = 2 * 2 * 8 * STRESS_REFERENCES;
    uint32_t texels[STRESS_ALPHA_WIDE];
    for (uint32_t i = 0; i < STRESS_ALPHA_WIDE; i++) {
        texels[i] = (i << 24) | 0x00408020u;
    }
    pair_texture(pair, STRESS_TEXTURE, STRESS_ALPHA_WIDE, 1, 1);
    MoTechGpuCommand upload = {.kind = MOTECH_GPU_UPLOAD_TEXTURE};
    upload.as.upload = (MoTechGpuUploadCommand){.name = STRESS_TEXTURE,
                                                .rect = {0, 0, STRESS_ALPHA_WIDE, 1},
                                                .pixels = texels,
                                                .pixel_count = STRESS_ALPHA_WIDE};
    pair_command(pair, upload);
    pair_target(pair, STRESS_TARGET, STRESS_ALPHA_WIDE, rows);
    for (int32_t i = 0; i < rows; i++) {
        MoTechGpuPipeline p = pair_pipeline();
        p.one = i % 2 == 0 ? 1.0f : 128.0f / 255.0f;
        p.textured = 1;
        p.sampler.texture = STRESS_TEXTURE;
        p.sampler.function = i / 2 % 2 == 0 ? MOTECH_GPU_TEX_DECAL : MOTECH_GPU_TEX_MODULATE;
        p.alpha_test = 1;
        p.alpha_compare = (uint32_t)i / 4 % 8;
        p.alpha_reference = references[i / 32];
        PairLook look = pair_look(1.0f, 1.0f, 1.0f, 1.0f);
        pair_quad(pair, &p, (MoTechGpuRect){0, i, STRESS_ALPHA_WIDE, 1}, &look, STRESS_ALPHA_WIDE,
                  rows);
    }
    pair_pass(pair, pair_clear(STRESS_TARGET, 0xffff00ffu, 0.5f));
    pair_compare(pair, STRESS_TARGET, STRESS_ALPHA_WIDE, rows, 1, "texel alpha boundaries",
                 nullptr);
    /* the alpha of the vertices against the same reference, in both spaces */
    for (int32_t i = 0; i < rows; i++) {
        MoTechGpuPipeline p = pair_pipeline();
        p.space = i % 2 == 0 ? MOTECH_GPU_SPACE_TARGET : MOTECH_GPU_SPACE_CLIP;
        p.alpha_test = 1;
        p.alpha_compare = (uint32_t)i / 4 % 8;
        p.alpha_reference = references[i / 32];
        PairLook look = pair_look(1.0f, 1.0f, 1.0f, references[i / 32]);
        look.w = i / 2 % 2 == 0 ? 1.0f : 3.0f;
        pair_quad(pair, &p, (MoTechGpuRect){0, i, STRESS_ALPHA_WIDE, 1}, &look, STRESS_ALPHA_WIDE,
                  rows);
    }
    pair_pass(pair, pair_clear(STRESS_TARGET, 0xffff00ffu, 0.5f));
    pair_compare(pair, STRESS_TARGET, STRESS_ALPHA_WIDE, rows, 1, "vertex alpha boundaries",
                 nullptr);
    pair_drop_target(pair, STRESS_TARGET);
    pair_drop_texture(pair, STRESS_TEXTURE);
}

/* A scissor from a set of edge cases for a target of the given size. */
static inline MoTechGpuRect stress_scissor(GpuPair *pair, int32_t width, int32_t height) {
    int32_t x = (int32_t)pair_random(pair, (uint32_t)width);
    int32_t y = (int32_t)pair_random(pair, (uint32_t)height);
    const MoTechGpuRect rows[] = {{0, 0, 0, 0},
                                  {0, 0, 0, 0},
                                  {0, 0, 0, 0},
                                  {x, y, 1 + x % 17, 1 + y % 13},
                                  {-5, -3, x + 1, y + 1},
                                  {x, y, INT32_MAX, INT32_MAX},
                                  {INT32_MIN, 0, INT32_MAX, height},
                                  {-7, y, INT32_MAX, 3},
                                  {INT32_MAX - 2, 0, 5, 5},
                                  {width, 0, 4, 4},
                                  {x, y, 0, 5},
                                  {INT32_MIN, INT32_MIN, 1, 1}};
    return rows[pair_random(pair, sizeof rows / sizeof rows[0])];
}

/* Scissors that reach past every side and past the range of an int32_t, one pass each. */
static inline void stress_scissors(GpuPair *pair) {
    constexpr int32_t width = 61;
    constexpr int32_t height = 47;
    static const MoTechGpuRect rows[] = {{5, 3, INT32_MAX, INT32_MAX},
                                         {INT32_MAX, INT32_MAX, INT32_MAX, INT32_MAX},
                                         {INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX},
                                         {INT32_MIN, 0, INT32_MAX, height},
                                         {-7, 9, INT32_MAX, 3},
                                         {9, -7, 3, INT32_MAX},
                                         {INT32_MAX - 2, 0, 5, 5},
                                         {-5, -3, 20, 20},
                                         {width - 1, height - 1, 9, 9},
                                         {width, 0, 4, 4},
                                         {0, height, 4, 4},
                                         {5, 5, 0, 5},
                                         {5, 5, 5, 0}};
    pair_target(pair, STRESS_TARGET, width, height);
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        MoTechGpuPipeline p = pair_pipeline();
        p.scissor = rows[i];
        PairLook look = pair_look(1.0f, 1.0f, 1.0f, 1.0f);
        pair_quad(pair, &p, (MoTechGpuRect){0, 0, width, height}, &look, width, height);
        pair_pass(pair, pair_clear(STRESS_TARGET, 0xff000000u, 0.0f));
        char what[48];
        motech_text_message(what, sizeof what, "scissor %zu", i);
        pair_compare(pair, STRESS_TARGET, width, height, 0, what, nullptr);
    }
    pair_drop_target(pair, STRESS_TARGET);
}

/* A random sampler over one of the noise textures. */
static inline MoTechGpuSampler stress_sampler(GpuPair *pair) {
    static const float scales[] = {1.0f, 1.0f, 0.5f, 0.25f, 0.3f, 2.0f};
    static const float biases[] = {-1.0f, 0.0f, 1.25f, 20.0f};
    return (MoTechGpuSampler){.texture = STRESS_TEXTURE + pair_random(pair, STRESS_TEXTURES),
                              .linear = pair_random(pair, 2),
                              .mip_linear = pair_random(pair, 2),
                              .wrap_u = pair_random(pair, 4),
                              .wrap_v = pair_random(pair, 4),
                              .min_u = (int32_t)pair_random(pair, 9),
                              .max_u = (int32_t)pair_random(pair, 17),
                              .min_v = (int32_t)pair_random(pair, 9),
                              .max_v = (int32_t)pair_random(pair, 17),
                              .function = pair_random(pair, 4),
                              .alpha_from_texture = pair_random(pair, 2),
                              .lod_bias = biases[pair_random(pair, 4)],
                              .uv_scale = scales[pair_random(pair, 6)]};
}

/* A random lightmap over one of the noise textures. */
static inline MoTechGpuSampler stress_lightmap(GpuPair *pair) {
    MoTechGpuSampler s = stress_sampler(pair);
    s.function = MOTECH_GPU_TEX_MODULATE;
    s.alpha_from_texture = 0;
    return s;
}

/* Gives a pipeline one of a fixed set of blends, masks and depth states. */
static inline void stress_state(GpuPair *pair, MoTechGpuPipeline *p) {
    uint32_t n = pair_random(pair, 16);
    uint32_t blend = n * 37 % STRESS_BLENDS;
    p->blend.enabled = n % 3 != 0;
    p->blend.equation = blend / 81;
    p->blend.source = blend / 9 % 9;
    p->blend.destination = blend % 9;
    p->color_mask = n % 4 == 0 ? n / 4 * 2 : PAIR_ALL;
    p->depth_test = n / 2 % 2;
    p->depth_compare = n * 3 % 8;
    p->depth_write = n / 4 % 2;
}

/* Changes a few things of a pipeline, so neighbors share much state and differ in some. */
static inline void stress_mutate(GpuPair *pair, MoTechGpuPipeline *p, int32_t width,
                                 int32_t height) {
    for (uint32_t n = pair_random(pair, 4); n > 0; n--) {
        switch (pair_random(pair, 13)) {
        case 0:
        case 1:
            stress_state(pair, p);
            break;
        case 2:
            p->blend.constant = pair_byte(pair);
            break;
        case 3:
            p->blend.source_scale = 1.0f + pair_byte(pair);
            break;
        case 4:
            p->scissor = stress_scissor(pair, width, height);
            break;
        case 5:
            p->alpha_test = pair_random(pair, 2);
            p->alpha_compare = pair_random(pair, 8);
            p->alpha_reference = (pair_number(pair, 255) + 0.5f) / 255.0f;
            break;
        case 6:
            p->textured = pair_random(pair, 2);
            break;
        case 7:
            p->sampler = stress_sampler(pair);
            break;
        case 8:
            p->fog = pair_random(pair, 2);
            p->fog_color[0] = pair_byte(pair);
            p->fog_color[1] = pair_byte(pair);
            break;
        case 11:
            p->lightmapped = pair_random(pair, 2);
            break;
        case 12:
            p->lightmap = stress_lightmap(pair);
            break;
        case 9:
            p->one = pair_random(pair, 2) == 0 ? 1.0f : 128.0f / 255.0f;
            p->force_alpha = pair_random(pair, 2);
            break;
        default:
            p->space = pair_random(pair, 2);
            break;
        }
    }
}

/* One random quad. Its texture steps a fixed share of a texel per pixel from between texels. */
static inline void stress_quad(GpuPair *pair, const MoTechGpuPipeline *p, int32_t width,
                               int32_t height) {
    static const float steps[] = {0.73f, -0.73f, 1.9f, 3.3f};
    static const float depths[] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
    static const float ws[] = {1.0f, 2.0f, 4.0f};
    MoTechGpuRect r = {(int32_t)pair_random(pair, (uint32_t)width) - 3,
                       (int32_t)pair_random(pair, (uint32_t)height) - 3,
                       1 + (int32_t)pair_random(pair, 20), 1 + (int32_t)pair_random(pair, 20)};
    PairLook look = pair_look(pair_byte(pair), pair_byte(pair), pair_byte(pair), pair_byte(pair));
    look.z = depths[pair_random(pair, 5)];
    look.w = ws[pair_random(pair, 3)];
    look.fog = pair_byte(pair);
    float step = steps[pair_random(pair, 4)];
    look.s0 = (pair_number(pair, 31) - 15.0f + 0.137f) / 16.0f;
    look.t0 = (pair_number(pair, 31) - 15.0f + 0.293f) / 16.0f;
    look.s1 = look.s0 + step * (float)r.width / 16.0f;
    look.t1 = look.t0 + step * (float)r.height / 16.0f;
    float light = steps[pair_random(pair, 4)];
    look.u0 = (pair_number(pair, 31) - 15.0f + 0.211f) / 16.0f;
    look.v0 = (pair_number(pair, 31) - 15.0f + 0.371f) / 16.0f;
    look.u1 = look.u0 + light * (float)r.width / 16.0f;
    look.v1 = look.v0 + light * (float)r.height / 16.0f;
    pair_quad(pair, p, r, &look, width, height);
}

/* Many passes of random state changes, with shows between them and depth of another target. The
 * color is brought level after each pass, so rounding does not add up. */
static inline void stress_state_walk(GpuPair *pair) {
    constexpr int32_t width = 61;
    constexpr int32_t height = 47;
    static const int32_t sizes[STRESS_TEXTURES][3] = {
        {16, 16, 5}, {13, 7, 4}, {5, 1, 3}, {1, 9, 4}};
    static uint32_t level[61 * 47];
    for (uint32_t i = 0; i < STRESS_TEXTURES; i++) {
        pair_texture(pair, STRESS_TEXTURE + i, sizes[i][0], sizes[i][1], (uint32_t)sizes[i][2]);
    }
    pair_target(pair, STRESS_TARGET, width, height);
    pair_target(pair, STRESS_OTHER, width, height);
    pair_pass(pair, pair_clear(STRESS_TARGET, 0x80402010u, 0.5f));
    pair_pass(pair, pair_clear(STRESS_OTHER, 0, 0.25f));
    MoTechGpuPipeline p = pair_pipeline();
    p.sampler = stress_sampler(pair);
    p.lightmap = stress_lightmap(pair);
    for (uint32_t pass = 0; pass < STRESS_PASSES; pass++) {
        for (uint32_t i = 0; i < STRESS_DRAWS; i++) {
            stress_mutate(pair, &p, width, height);
            stress_quad(pair, &p, width, height);
        }
        MoTechGpuPassCommand c = {.color = STRESS_TARGET,
                                  .depth = pass % 3 == 0 ? STRESS_OTHER : STRESS_TARGET,
                                  .clears_depth = pass % 7 == 0,
                                  .clear_depth = 0.5f};
        pair_pass(pair, c);
        char what[48];
        motech_text_message(what, sizeof what, "state walk pass %u", pass);
        uint32_t before = pair->failed;
        pair_compare(pair, STRESS_TARGET, width, height, 3, what, level);
        if (pair->failed != before) {
            break; /* later passes start from a depth that may differ */
        }
        MoTechGpuCommand upload = {.kind = MOTECH_GPU_UPLOAD_TARGET};
        upload.as.upload = (MoTechGpuUploadCommand){.name = STRESS_TARGET,
                                                    .rect = {0, 0, width, height},
                                                    .grid_width = width,
                                                    .grid_height = height,
                                                    .pixels = level,
                                                    .pixel_count = (size_t)width * height};
        pair_command(pair, upload);
    }
    pair_drop_target(pair, STRESS_TARGET);
    pair_drop_target(pair, STRESS_OTHER);
    for (uint32_t i = 0; i < STRESS_TEXTURES; i++) {
        pair_drop_texture(pair, STRESS_TEXTURE + i);
    }
}

/* A corner at a place that no pixel center meets, in one color. */
static inline MoTechGpuVertex stress_corner(float x, float y, const float *color) {
    return (MoTechGpuVertex){.x = x,
                             .y = y,
                             .z = 0.5f,
                             .w = 1.0f,
                             .q = 1.0f,
                             .r = color[0],
                             .g = color[1],
                             .b = color[2],
                             .a = 1.0f};
}

/* Triangles of no area, far off the target and at random places on a target of a weird size. */
static inline void stress_triangles(GpuPair *pair, int32_t width, int32_t height) {
    /* past about 1e5 the float clipper of a driver loses whole pixels, so none goes further */
    static const float shapes[][6] = {
        {5, 5, 5, 5, 5, 5},                         /* one point */
        {0, 0, 10, 10, 20, 20},                     /* a line */
        {-9e4f, -9e4f, -8e4f, -9e4f, -9e4f, -8e4f}, /* off the target */
        {-1e5f, -1e5f, 2e5f, -1e5f, -1e5f, 9},      /* most of it outside */
        {5e4f, 5e4f, -5e4f, 30.3f, 5e4f, -5e4f}};
    MoTechGpuPipeline p = pair_pipeline();
    for (size_t i = 0; i < sizeof shapes / sizeof shapes[0]; i++) {
        const float color[] = {(float)i / 8.0f, 1.0f, 0.5f};
        const MoTechGpuVertex v[3] = {stress_corner(shapes[i][0], shapes[i][1], color),
                                      stress_corner(shapes[i][2], shapes[i][3], color),
                                      stress_corner(shapes[i][4], shapes[i][5], color)};
        pair_triangle(pair, &p, v);
    }
    /* inside the target, since a driver rounds the corners it makes when it clips a triangle */
    for (uint32_t i = 0; i < 200; i++) {
        const float color[] = {pair_byte(pair), pair_byte(pair), pair_byte(pair)};
        MoTechGpuVertex v[3];
        for (size_t k = 0; k < 3; k++) {
            float x = pair_number(pair, (uint32_t)width);
            float y = pair_number(pair, (uint32_t)height);
            v[k] = stress_corner(x + 37.0f / 256.0f, y + 91.0f / 256.0f, color);
        }
        p.scissor = i % 4 == 0 ? stress_scissor(pair, width, height) : (MoTechGpuRect){0};
        pair_triangle(pair, &p, v);
    }
}

/* Weird target sizes: interpolated colors, a stretched texture and the triangles. */
static inline void stress_sizes(GpuPair *pair) {
    static const int32_t sizes[][2] = {{1337, 777}, {419, 1999}, {1, 1}, {4093, 1}, {1, 4093}};
    pair_texture(pair, STRESS_TEXTURE, 13, 7, 4);
    for (size_t n = 0; n < sizeof sizes / sizeof sizes[0]; n++) {
        int32_t width = sizes[n][0];
        int32_t height = sizes[n][1];
        MoTechGpuRect whole = {0, 0, width, height};
        pair_target(pair, STRESS_TARGET, width, height);
        MoTechGpuPipeline p = pair_pipeline();
        p.textured = 1;
        p.sampler.texture = STRESS_TEXTURE;
        p.sampler.linear = 1;
        p.sampler.mip_linear = 1;
        PairLook look = pair_look(1.0f, 1.0f, 1.0f, 1.0f);
        look.s0 = -1.37f;
        look.t0 = -0.61f;
        look.s1 = 2.29f;
        look.t1 = 1.83f;
        pair_quad(pair, &p, whole, &look, width, height);
        pair_pass(pair, pair_clear(STRESS_TARGET, 0, 0.0f));
        pair_compare(pair, STRESS_TARGET, width, height, 2, "stretched texture", nullptr);
        stress_triangles(pair, width, height);
        pair_pass(pair, pair_clear(STRESS_TARGET, 0x10203040u, 0.0f));
        pair_compare(pair, STRESS_TARGET, width, height, 1, "triangles", nullptr);
        pair_drop_target(pair, STRESS_TARGET);
    }
    pair_drop_texture(pair, STRESS_TEXTURE);
}

/* Shows a random block of a target and an overlay on both outputs and compares the captures. */
static inline void stress_one_show(GpuPair *pair, uint32_t n, int32_t width, int32_t height,
                                   uint32_t *pixels) {
    static const uint32_t texels[6] = {0xff0000ffu, 0x8000ff00u, 0x40ff0000u,
                                       0xc0ffffffu, 0x00808080u, 0x80402010u};
    MoTechGpuOverlayQuad quads[3];
    for (size_t i = 0; i < 3; i++) {
        quads[i] = (MoTechGpuOverlayQuad){
            pair_number(pair, 300) + 0.3f - 20.0f,
            pair_number(pair, 200) + 0.3f,
            pair_number(pair, 90),
            pair_number(pair, 70),
            -0.25f,
            0.0f,
            1.25f,
            1.0f,
            {pair_byte(pair), pair_byte(pair), pair_byte(pair), pair_byte(pair)}};
    }
    /* a warped square whose inner edge is shared by both of its triangles */
    static const uint32_t indices[6] = {0, 1, 2, 2, 1, 3};
    MoTechGpuOverlayVertex corners[4];
    for (size_t i = 0; i < 4; i++) {
        const float right = i % 2 == 1 ? 90.0f : 0.0f;
        const float below = i >= 2 ? 70.0f : 0.0f;
        corners[i] = (MoTechGpuOverlayVertex){
            right + pair_number(pair, 60) + 0.3f,
            below + pair_number(pair, 50) + 0.3f,
            0.0f,
            0.0f,
            {pair_byte(pair), pair_byte(pair), pair_byte(pair), pair_byte(pair)}};
    }
    const MoTechGpuOverlayRun runs[4] = {{.quads = &quads[0],
                                          .quad_count = 1,
                                          .blend = n / 2 % 2,
                                          .vertices = corners,
                                          .vertex_count = 4,
                                          .indices = indices,
                                          .index_count = n % 4 == 1 ? 6 : 0},
                                         {.key = 7001,
                                          .texture_width = 3,
                                          .texture_height = 2,
                                          .texels = texels,
                                          .linear = n % 2,
                                          .quads = &quads[1],
                                          .quad_count = 1,
                                          .repeat = n / 3 % 2},
                                         {.key = 7002,
                                          .texture_width = 3,
                                          .texture_height = 2,
                                          .texels = texels,
                                          .quads = &quads[2],
                                          .quad_count = 1,
                                          .field_spread = 2.0f},
                                         {.blend = MOTECH_GPU_OVERLAY_BLEND_ADDITIVE}};
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                          .target = STRESS_TARGET,
                          .other_field = n % 3 == 0 ? STRESS_OTHER : MOTECH_GPU_NO_NAME,
                          .parity = n % 2,
                          .linear = n / 2 % 2,
                          .brightness = pair_byte(pair),
                          .design_width = 320,
                          .design_height = 224,
                          .overlay = runs,
                          .overlay_count = 4};
    show.source =
        (MoTechGpuRect){(int32_t)pair_random(pair, 20), (int32_t)pair_random(pair, 11), 0, 0};
    show.source.width = 1 + (int32_t)pair_random(pair, (uint32_t)(37 - show.source.x));
    show.source.height = 1 + (int32_t)pair_random(pair, (uint32_t)(23 - show.source.y));
    show.dest =
        (MoTechGpuRect){(int32_t)pair_random(pair, 60) - 30, (int32_t)pair_random(pair, 60) - 30,
                        1 + (int32_t)pair_random(pair, (uint32_t)width + 40),
                        1 + (int32_t)pair_random(pair, (uint32_t)height + 40)};
    size_t count = (size_t)width * (size_t)height;
    const MoTechConformanceGpu *stages[] = {&pair->soft, &pair->gl};
    for (size_t i = 0; i < 2; i++) {
        int status = MOTECH_ERR_IO;
        const MoTechGpuReadback capture = {
            0, {0, 0, width, height}, pixels + i * count, count, pair_done, &status};
        show.capture = &capture;
        const MoTechGpuApi *api = stages[i]->api;
        if (api->show(api->self, &show) != MOTECH_OK || status != MOTECH_OK) {
            pair_fail(pair, api->error(api->self));
        }
    }
    char what[96];
    motech_text_message(what, sizeof what, "show %u on %dx%d, dest %d,%d %dx%d", n, width, height,
                        show.dest.x, show.dest.y, show.dest.width, show.dest.height);
    pair_judge(pair, pixels, pixels + count, count, width, 2, what);
}

/* Shows of random blocks on outputs of weird sizes, with a pass between them. */
static inline void stress_shows(GpuPair *pair) {
    static const int32_t sizes[][2] = {{319, 223}, {101, 67}, {1, 1}};
    constexpr size_t most = (size_t)319 * 223;
    uint32_t *pixels = (uint32_t *)calloc(most * 2, sizeof(uint32_t));
    if (!pixels) {
        pair_fail(pair, "no memory for the captures");
        return;
    }
    pair_texture(pair, STRESS_TEXTURE, 37, 23, 1);
    pair_target(pair, STRESS_TARGET, 37, 23);
    pair_target(pair, STRESS_OTHER, 37, 23);
    for (uint32_t i = 0; i < 2; i++) {
        MoTechGpuPipeline p = pair_pipeline();
        p.textured = 1;
        p.sampler.texture = STRESS_TEXTURE;
        p.sampler.function = MOTECH_GPU_TEX_DECAL;
        PairLook look = pair_look(1.0f, 1.0f, 1.0f, 1.0f);
        look.s0 = (float)i / 3.0f;
        look.s1 = look.s0 + 1.0f;
        pair_quad(pair, &p, (MoTechGpuRect){0, 0, 37, 23}, &look, 37, 23);
        pair_pass(pair, pair_clear(i == 0 ? STRESS_TARGET : STRESS_OTHER, 0, 0.0f));
    }
    for (size_t s = 0; s < sizeof sizes / sizeof sizes[0]; s++) {
        int32_t width = sizes[s][0];
        int32_t height = sizes[s][1];
        if (pair->soft.set_output(pair->soft.user, width, height) != MOTECH_OK ||
            pair->gl.set_output(pair->gl.user, width, height) != MOTECH_OK) {
            pair_fail(pair, "the output is not made");
            continue;
        }
        for (uint32_t n = 0; n < STRESS_SHOWS; n++) {
            stress_one_show(pair, n, width, height, pixels);
            /* a pass after a show sets all of its own state */
            MoTechGpuPipeline p = pair_pipeline();
            PairLook look = pair_look(pair_byte(pair), pair_byte(pair), pair_byte(pair), 1.0f);
            stress_quad(pair, &p, 37, 23);
            pair_quad(pair, &p, (MoTechGpuRect){(int32_t)n % 37, (int32_t)n % 23, 3, 3}, &look, 37,
                      23);
            pair_pass(pair, (MoTechGpuPassCommand){.color = STRESS_TARGET});
            pair_compare(pair, STRESS_TARGET, 37, 23, 1, "a pass after a show", nullptr);
        }
    }
    free(pixels);
    pair_drop_target(pair, STRESS_TARGET);
    pair_drop_target(pair, STRESS_OTHER);
    pair_drop_texture(pair, STRESS_TEXTURE);
}

/* Runs every scene and returns the number of failures. */
static inline uint32_t gpu_stress(const MoTechConformanceGpu *soft, const MoTechConformanceGpu *gl,
                                  MoTechConformanceLogFn log) {
    static void (*const scenes[])(GpuPair *) = {
        stress_blend_depth, stress_alpha_edges, stress_scissors,     stress_state_walk,
        stress_sizes,       stress_shows,       stress_depth_values, stress_depth_color};
    static const char *const names[] = {"blend and depth", "alpha edges",   "scissors",
                                        "state walk",      "weird sizes",   "shows",
                                        "depth values",    "depth as color"};
    static_assert(sizeof names / sizeof names[0] == sizeof scenes / sizeof scenes[0],
                  "every scene has a name");
    GpuPair *pair = (GpuPair *)calloc(1, sizeof(GpuPair));
    if (!pair) {
        log(nullptr, "no memory for the stress scenes");
        return 1;
    }
    pair->soft = *soft;
    pair->gl = *gl;
    pair->log = log;
    for (size_t i = 0; i < sizeof scenes / sizeof scenes[0]; i++) {
        uint32_t before = pair->failed;
        pair->seed = UINT64_C(0x9e3779b97f4a7c15) + i;
        scenes[i](pair);
        (void)printf("  %s: %u differences\n", names[i], pair->failed - before);
    }
    uint32_t failed = pair->failed;
    free(pair);
    return failed;
}

#endif

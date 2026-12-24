#ifndef MOTECH_GPU_DRAW_H
#define MOTECH_GPU_DRAW_H

#include <stdint.h>

/**
 * @module What one GPU draw is made of: the vertex, the blend, the sampler and the pipeline. A
 * title includes motech/gpu.h, which includes this header. The header builds as C23 and as C++17.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* The corners of one triangle. */
#define MOTECH_GPU_TRIANGLE_VERTICES 3u

/**
 * A rectangle in pixels from the top left corner.
 * @behavior Names a block of pixels of a target, a texture or the output.
 * @invariant A rectangle that a command reads or writes has sides of 1 or more and lies inside its
 * surface, or the command returns MOTECH_ERR_INVALID. Sums are computed without overflow.
 */
typedef struct MoTechGpuRect {
    int32_t x, y, width, height;
} MoTechGpuRect;

/**
 * How the weighted fragment and the weighted pixel combine.
 * @behavior ADD sums both, SUBTRACT is fragment minus pixel and REVERSE_SUBTRACT pixel minus
 * fragment.
 */
typedef enum MoTechGpuBlendEquation : uint32_t {
    MOTECH_GPU_BLEND_ADD = 0,
    MOTECH_GPU_BLEND_SUBTRACT,
    MOTECH_GPU_BLEND_REVERSE_SUBTRACT
} MoTechGpuBlendEquation;

/**
 * The weight of one blend term.
 * @behavior Takes the weight from the fragment, the stored pixel or the constant of the blend.
 */
typedef enum MoTechGpuBlendFactor : uint32_t {
    MOTECH_GPU_FACTOR_ZERO = 0,
    MOTECH_GPU_FACTOR_ONE,
    MOTECH_GPU_FACTOR_SOURCE_ALPHA,
    MOTECH_GPU_FACTOR_ONE_MINUS_SOURCE_ALPHA,
    MOTECH_GPU_FACTOR_DESTINATION_ALPHA,
    MOTECH_GPU_FACTOR_ONE_MINUS_DESTINATION_ALPHA,
    MOTECH_GPU_FACTOR_CONSTANT,
    MOTECH_GPU_FACTOR_ONE_MINUS_CONSTANT
} MoTechGpuBlendFactor;

/**
 * The comparison of the alpha test and of the depth test.
 * @behavior Compares the value of the fragment on the left with the reference or the stored depth
 * on the right.
 */
typedef enum MoTechGpuCompare : uint32_t {
    MOTECH_GPU_COMPARE_NEVER = 0,
    MOTECH_GPU_COMPARE_ALWAYS,
    MOTECH_GPU_COMPARE_LESS,
    MOTECH_GPU_COMPARE_LESS_EQUAL,
    MOTECH_GPU_COMPARE_EQUAL,
    MOTECH_GPU_COMPARE_GREATER_EQUAL,
    MOTECH_GPU_COMPARE_GREATER,
    MOTECH_GPU_COMPARE_NOT_EQUAL
} MoTechGpuCompare;

/**
 * How the texel T and the vertex color V give the fragment.
 * @behavior Names one of four functions. MoTechGpuPipeline says how `one` scales T and V.
 */
typedef enum MoTechGpuTexFunction : uint32_t {
    MOTECH_GPU_TEX_MODULATE = 0, /* rgb T * V, alpha T * V */
    MOTECH_GPU_TEX_DECAL,        /* rgb T, alpha T */
    MOTECH_GPU_TEX_HIGHLIGHT,    /* rgb T * V + V.a, alpha T + V */
    MOTECH_GPU_TEX_HIGHLIGHT2    /* rgb T * V + V.a, alpha T */
} MoTechGpuTexFunction;

/**
 * What a texel index outside the texture reads.
 * @behavior Maps an index to one inside the level, for each axis on its own.
 */
typedef enum MoTechGpuWrap : uint32_t {
    MOTECH_GPU_WRAP_REPEAT = 0,
    MOTECH_GPU_WRAP_CLAMP,
    MOTECH_GPU_WRAP_REGION_CLAMP, /* clamp to min and max */
    MOTECH_GPU_WRAP_REGION_REPEAT /* (index & min) | max */
} MoTechGpuWrap;

/**
 * The space of the vertex positions.
 * @behavior TARGET takes x and y in target pixels and z as the depth. CLIP takes x, y, z and w with
 * +y up, z 0 at the near plane and w at the far plane, and stores 1 - z / w as the depth.
 * @invariant In both spaces a nearer pixel has the larger depth and the stored depth is from 0 to
 * 1. A fragment outside that range is dropped, with or without a depth test.
 */
typedef enum MoTechGpuSpace : uint32_t {
    MOTECH_GPU_SPACE_TARGET = 0,
    MOTECH_GPU_SPACE_CLIP
} MoTechGpuSpace;

/**
 * The blend of a draw.
 * @behavior rgb is fragment * source_scale * source, combined with pixel * destination.
 * @invariant The scaled fragment is limited to 0 to 1 before it is weighted, and so is the
 * constant. The stored alpha is always the fragment alpha, never blended.
 */
typedef struct MoTechGpuBlend {
    uint32_t enabled;
    uint32_t equation;    /* MoTechGpuBlendEquation */
    uint32_t source;      /* MoTechGpuBlendFactor */
    uint32_t destination; /* MoTechGpuBlendFactor */
    float constant;
    float source_scale;
} MoTechGpuBlend;

/**
 * How a draw reads its texture.
 * @behavior Coordinates are s / q and t / q times the size of the level. Linear filtering is
 * bilinear inside one level. With mip_linear the level is the nearest whole number to the log2 of
 * the texel step plus lod_bias. Without it the level is 0.
 * @invariant Levels are never blended. Both backends pick the same level for a triangle with a
 * constant texel step. min and max count in texels of level 0 and are 0 or more. uv_scale is the
 * resolution of a copied target over its nominal one, is above 0 and scales the limits of
 * REGION_CLAMP only. A |q| of 1e-12 or less counts as 1.
 */
typedef struct MoTechGpuSampler {
    uint32_t texture;
    uint32_t linear;
    uint32_t mip_linear;
    uint32_t wrap_u, wrap_v; /* MoTechGpuWrap */
    int32_t min_u, max_u, min_v, max_v;
    uint32_t function;           /* MoTechGpuTexFunction */
    uint32_t alpha_from_texture; /* 0 takes the vertex alpha */
    float lod_bias;
    float uv_scale;
} MoTechGpuSampler;

/**
 * Everything one run of triangles is drawn with.
 * @behavior The order is texture, fog, alpha test, forced alpha, depth test, blend, mask. `one` is
 * the stored value that counts as 1 in vertex colors and texel alpha: 1 for a usual title and
 * 128 / 255 for a PS2 title. Without a texture rgb is V * one and alpha is V. With one, texel rgb
 * is the stored value, texel alpha is the stored value / one, and the V.a term of the highlights is
 * V.a * one. Fog mixes from fog_color at 0 to the fragment at 1.
 * @invariant A depth write with the test off stores every fragment that passes the alpha test. A
 * scissor with a side of 0 is the whole target, and one that reaches past the target is clipped. No
 * color space conversion happens anywhere. The sampler is read only when textured is set.
 */
typedef struct MoTechGpuPipeline {
    uint32_t space; /* MoTechGpuSpace */
    float one;      /* above 0 and at most 1 */
    MoTechGpuBlend blend;
    uint32_t alpha_test;
    uint32_t alpha_compare; /* MoTechGpuCompare */
    float alpha_reference;  /* in the units of the vertex alpha */
    uint32_t depth_test;
    uint32_t depth_compare; /* MoTechGpuCompare */
    uint32_t depth_write;
    uint32_t color_mask; /* bit 0 red, 1 green, 2 blue, 3 alpha */
    uint32_t textured;
    MoTechGpuSampler sampler;
    uint32_t fog;
    float fog_color[3];
    uint32_t force_alpha; /* stores alpha 1, after the alpha test */
    MoTechGpuRect scissor;
} MoTechGpuPipeline;

/**
 * One corner of a triangle.
 * @behavior Attributes are interpolated with perspective from w. In TARGET space w is 1.
 * @invariant Every field is finite and w is above 0, or the list returns MOTECH_ERR_INVALID. The
 * title clips at the near plane before it records.
 */
typedef struct MoTechGpuVertex {
    float x, y, z, w;
    float s, t, q;
    float r, g, b, a;
    float fog; /* 0 to 1 */
} MoTechGpuVertex;

static_assert(sizeof(MoTechGpuVertex) == 48, "a GPU vertex is 12 floats without padding");

/**
 * Triangles with one pipeline.
 * @behavior Draws the vertices of its list three at a time, in order.
 * @invariant vertex_count is a multiple of 3 and stays inside the list.
 */
typedef struct MoTechGpuDraw {
    MoTechGpuPipeline pipeline;
    uint32_t first_vertex;
    uint32_t vertex_count;
} MoTechGpuDraw;

#ifdef __cplusplus
}
#endif

#endif

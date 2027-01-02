#ifndef MOTECH_GPU_DRAW_H
#define MOTECH_GPU_DRAW_H

#include <stdint.h>

#include "motech/safety.h"

/**
 * @module What one GPU draw is made of: the vertex, the blend, the sampler and the pipeline. A
 * title includes motech/gpu.h, which includes this header. Every vertex field MUST be finite and w
 * MUST be above 0. A draw takes its vertices from its list, or from a static mesh of the device
 * that a matrix places and up to three bones may pose and light.
 */

/* The corners of one triangle. */
#define MOTECH_GPU_TRIANGLE_VERTICES 3u

/* The channels of a color, those of the fog, which has no alpha, and the floats of each vertex
 * and of a matrix. */
constexpr uint32_t MOTECH_GPU_COLOR_CHANNELS = 4;
constexpr uint32_t MOTECH_GPU_FOG_CHANNELS = 3;
constexpr uint32_t MOTECH_GPU_VERTEX_FLOATS = 14;
constexpr uint32_t MOTECH_GPU_OVERLAY_VERTEX_FLOATS = 8;
constexpr uint32_t MOTECH_GPU_MATRIX_FLOATS = 16;

/* The bones of one draw, the lights of each bone and the numbers of a direction or an rgb. */
constexpr uint32_t MOTECH_GPU_BONES = 3;
constexpr uint32_t MOTECH_GPU_SKIN_LIGHTS = 3;
constexpr uint32_t MOTECH_GPU_SKIN_AXES = 3;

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
 * @behavior `ADD` sums both, `SUBTRACT` is fragment minus pixel and `REVERSE_SUBTRACT` pixel minus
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
 * DESTINATION_COLOR weights each channel by the same channel of the stored pixel. As the source
 * factor over a ZERO destination it multiplies the fragment into the pixel.
 */
typedef enum MoTechGpuBlendFactor : uint32_t {
    MOTECH_GPU_FACTOR_ZERO = 0,
    MOTECH_GPU_FACTOR_ONE,
    MOTECH_GPU_FACTOR_SOURCE_ALPHA,
    MOTECH_GPU_FACTOR_ONE_MINUS_SOURCE_ALPHA,
    MOTECH_GPU_FACTOR_DESTINATION_ALPHA,
    MOTECH_GPU_FACTOR_ONE_MINUS_DESTINATION_ALPHA,
    MOTECH_GPU_FACTOR_CONSTANT,
    MOTECH_GPU_FACTOR_ONE_MINUS_CONSTANT,
    MOTECH_GPU_FACTOR_DESTINATION_COLOR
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
 * @behavior `TARGET` takes x and y in target pixels and z as the depth. `CLIP` takes x, y, z and w
 * with +y up, z 0 at the near plane and w at the far plane. It stores 1 - z / w as the depth.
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
 * What a skin needs of one vertex of a static mesh.
 * @behavior Binds the vertex to one whole bone and holds its normal in the space of that bone.
 * @invariant The normal is finite and bone is below MOTECH_GPU_BONES, or CREATE_MESH returns
 * MOTECH_ERR_INVALID. The device takes the normal as it is and never makes it a unit.
 */
typedef struct MoTechGpuSkinVertex {
    float normal[MOTECH_GPU_SKIN_AXES];
    uint32_t bone;
} MoTechGpuSkinVertex;

/**
 * One bone of a draw.
 * @behavior to_model is column major and takes a position of the bone to the model. Each direction
 * points to one light, in the space of the bone.
 * @invariant Every value of a bone below the bone_count of its skin is finite.
 */
typedef struct MoTechGpuBone {
    float to_model[MOTECH_GPU_MATRIX_FLOATS];
    float directions[MOTECH_GPU_SKIN_LIGHTS][MOTECH_GPU_SKIN_AXES];
} MoTechGpuBone;

/**
 * The pose and the light of one draw of a static mesh.
 * @behavior Each vertex follows its one bone: clip = to_clip * to_model[bone] * (x, y, z, w). L[i]
 * is max(0, dot(directions[i], normal)) with the directions of that bone. Then rgb is
 * min(rgb * (L[0] * light_colors[0] + L[1] * light_colors[1] + L[2] * light_colors[2] + ambient),
 * most) and alpha is min(alpha, most). The color of the placement multiplies after that. Both sides
 * of a triangle are drawn.
 * @invariant bone_count is from 1 to MOTECH_GPU_BONES and every value is finite. The mesh has skin
 * vertices and every vertex that the draw reaches names a bone below bone_count. Otherwise the list
 * returns MOTECH_ERR_INVALID. Bones from bone_count on are never read.
 */
typedef struct MoTechGpuSkin {
    uint32_t bone_count;
    MoTechGpuBone bones[MOTECH_GPU_BONES];
    float light_colors[MOTECH_GPU_SKIN_LIGHTS][MOTECH_GPU_SKIN_AXES];
    float ambient[MOTECH_GPU_SKIN_AXES];
    float most; /* the cap of the lit rgb and of alpha */
} MoTechGpuSkin;

/**
 * Where a draw of a static mesh puts it.
 * @behavior The device takes clip = to_clip * (x, y, z, w) of each vertex, with to_clip column
 * major and clip in the CLIP space, and multiplies the vertex color by `color`, channel by channel.
 * Every other field of the vertex stays. With a skin, its bones pose and light the vertex first.
 * @invariant mesh names a static mesh of the device. Every value of to_clip is finite. Every value
 * of color is finite and 0 or more, and 1, 1, 1, 1 leaves the colors as they are. Several draws MAY
 * share one placement, and placements of many views SHOULD name one skin by one address, since a
 * device checks, poses and uploads each address once for a list. Both are borrowed for the call
 * only.
 */
typedef struct MoTechGpuPlacement {
    uint32_t mesh;
    float to_clip[MOTECH_GPU_MATRIX_FLOATS];
    float color[MOTECH_GPU_COLOR_CHANNELS];
    MOTECH_NULLABLE(const MoTechGpuSkin *) skin; /* nullptr draws the mesh rigid and unlit */
} MoTechGpuPlacement;

/**
 * Everything one run of triangles is drawn with.
 * @behavior The order is texture, fog, alpha test, forced alpha, depth as color, depth test, blend,
 * mask. `one` is the stored value that counts as 1 in vertex colors and texel alpha. It is 1 for a
 * usual title and 128 / 255 where 128 stands for full. Without a texture rgb is V * one and alpha
 * is V. With one, texel rgb is the stored value and texel alpha is the stored value / one. The V.a
 * term of the highlights is then V.a * one. A lightmap multiplies the rgb of the result by its
 * texel rgb, before the fog, and keeps the alpha. It reads u2 and v2 of the vertex, which q does
 * not divide. Fog mixes from fog_color at 0 to the fragment at 1. With depth_color the fragment
 * takes the color that motech_gpu_depth_color gives for its depth in place of its own, so a pass
 * shows the depth of lists and placed meshes alike.
 * @invariant A depth write with the test off stores every fragment that passes the alpha test. A
 * scissor with a side of 0 is the whole target, and one that reaches past the target is clipped. No
 * color space conversion happens anywhere. The sampler is read only when textured is set and the
 * lightmap only when lightmapped is set. The function of a lightmap is MODULATE and its
 * alpha_from_texture is 0, or the list returns MOTECH_ERR_INVALID. A pipeline with a placement has
 * the CLIP space.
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
    uint32_t lightmapped;
    MoTechGpuSampler lightmap;
    uint32_t fog;
    float fog_color[MOTECH_GPU_FOG_CHANNELS];
    uint32_t force_alpha; /* stores alpha 1, after the alpha test */
    uint32_t depth_color; /* stores the depth of the fragment as its color */
    MoTechGpuRect scissor;
    MOTECH_NULLABLE(const MoTechGpuPlacement *) placement; /* nullptr draws the list */
} MoTechGpuPipeline;

/**
 * One corner of a triangle.
 * @behavior Attributes are interpolated with perspective from w. In `TARGET` space w is 1.
 * @invariant Every field is finite and w is above 0, or the list returns MOTECH_ERR_INVALID. The
 * title clips at the near plane before it records. A vertex of a static mesh holds a position of
 * the mesh instead, and the device clips what the matrix puts behind the near plane.
 */
typedef struct MoTechGpuVertex {
    float x, y, z, w;
    float s, t, q;
    float r, g, b, a;
    float fog;    /* 0 to 1 */
    float u2, v2; /* of the lightmap, as fractions of its size */
} MoTechGpuVertex;

static_assert(sizeof(MoTechGpuVertex) == sizeof(float[MOTECH_GPU_VERTEX_FLOATS]),
              "a GPU vertex is 14 floats without padding");

/**
 * Triangles with one pipeline.
 * @behavior Without a placement in the pipeline it draws the vertices of its list three at a time,
 * in order. With one it draws the mesh of the placement: first_vertex and vertex_count then count
 * in the indices of that mesh.
 * @invariant vertex_count is a multiple of 3 and the range stays inside the list, or inside the
 * indices of the mesh.
 */
typedef struct MoTechGpuDraw {
    MoTechGpuPipeline pipeline;
    uint32_t first_vertex;
    uint32_t vertex_count;
} MoTechGpuDraw;

#endif

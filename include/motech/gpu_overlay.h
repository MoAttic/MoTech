#ifndef MOTECH_GPU_OVERLAY_H
#define MOTECH_GPU_OVERLAY_H

#include <stddef.h>
#include <stdint.h>

#include "motech/gpu_draw.h"
#include "motech/safety.h"

/**
 * @module What a show draws over its picture: runs of quads and triangles in the design space, each
 * with one texture. A title includes motech/gpu.h, which includes this header. Every number MUST be
 * finite.
 */

/**
 * One overlay rectangle.
 * @behavior Places a rectangle in the design space, with texture coordinates from 0 to 1.
 * @invariant Every field is finite and no side is negative.
 */
typedef struct MoTechGpuOverlayQuad {
    float x, y, width, height;
    float u0, v0, u1, v1;
    float color[MOTECH_GPU_COLOR_CHANNELS];
} MoTechGpuOverlayQuad;

/**
 * One corner of an overlay triangle.
 * @behavior Places the corner in the design space, rounded to 1/256 of an output pixel. Place,
 * texture place and color are interpolated in a straight line over the triangle.
 * @invariant Every field is finite.
 */
typedef struct MoTechGpuOverlayVertex {
    float x, y;
    float u, v;
    float color[MOTECH_GPU_COLOR_CHANNELS];
} MoTechGpuOverlayVertex;

static_assert(sizeof(MoTechGpuOverlayVertex) == sizeof(float[MOTECH_GPU_OVERLAY_VERTEX_FLOATS]),
              "an overlay vertex is 8 floats without padding");

/**
 * How a run combines with the pixels below it.
 * @behavior SOURCE_OVER mixes from the pixel to the run by its alpha. ADDITIVE adds the color of
 * the run times its alpha to the pixel and stops at 1.
 */
typedef enum MoTechGpuOverlayBlend : uint32_t {
    MOTECH_GPU_OVERLAY_BLEND_SOURCE_OVER = 0,
    MOTECH_GPU_OVERLAY_BLEND_ADDITIVE = 1
} MoTechGpuOverlayBlend;

/**
 * Overlay quads and triangles with one texture.
 * @behavior Draws the quads and then the triangles, with straight alpha. Key 0 has no texture. With
 * field_spread above 0 the alpha of a texel is a distance, and 128 of 255 is the edge of the glyph.
 * The run then draws the quad color with an edge that is one output pixel wide at any size.
 * @invariant The texture of a key is uploaded once and kept. `texels` may be nullptr only for a key
 * the device holds. New pixels need a new key. A field is always sampled bilinear and its rgb is
 * not read. field_spread is finite and not negative, and it is 0 for key 0 and for a run with
 * indices. index_count is a multiple of 3 and every index is below vertex_count. An unknown blend
 * returns MOTECH_ERR_INVALID, as does every other broken rule. A zeroed member keeps its default:
 * source over, clamped and without triangles.
 */
typedef struct MoTechGpuOverlayRun {
    uint64_t key;
    int32_t texture_width, texture_height;
    MOTECH_NULLABLE(const uint32_t *) texels;
    uint32_t linear;
    uint32_t blend; /* MoTechGpuOverlayBlend */
    MOTECH_NULLABLE(const MoTechGpuOverlayQuad *) quads MOTECH_COUNTED_BY_OR_NULL(quad_count);
    size_t quad_count;
    float field_spread; /* texels from the edge to the end of the field, 0 for a plain texture */
    uint32_t repeat;    /* 0 clamps u and v to 0 to 1, any other value wraps them */
    MOTECH_NULLABLE(const MoTechGpuOverlayVertex *)
    vertices MOTECH_COUNTED_BY_OR_NULL(vertex_count);
    size_t vertex_count;
    MOTECH_NULLABLE(const uint32_t *) indices MOTECH_COUNTED_BY_OR_NULL(index_count);
    size_t index_count; /* three for each triangle, in any winding */
} MoTechGpuOverlayRun;

#endif

#ifndef MOTECH_FILL_H
#define MOTECH_FILL_H

#include <stddef.h>
#include <stdint.h>

#include "motech/mat4.h"

/**
 * @module Whether a rectangle paints a whole target in one color. A renderer that finds one at the
 * start of a picture clears to its color and draws nothing, so no pixel is painted that the next
 * surface covers again. It works on corners that the renderer has placed already and knows no list,
 * no state and no device.
 */

/* The corners of a rectangle, and the indices of its two triangles. */
constexpr size_t MOTECH_FILL_CORNERS = 4;
constexpr size_t MOTECH_FILL_INDICES = 6;

/**
 * One corner as the rasterizer takes it.
 * @behavior Holds clip x, y, z and w, with z from 0 at the near plane to w at the far one, and the
 * color with its alpha.
 */
typedef struct MoTechFillCorner {
    float clip[MOTECH_VEC4_FLOATS];
    float color[MOTECH_VEC4_FLOATS];
} MoTechFillCorner;

/**
 * Two triangles over a target.
 * @behavior Holds the corners, which of them each triangle takes and the sides of the target in
 * pixels, which its viewport and its scissor leave whole.
 * @invariant Every index is under MOTECH_FILL_CORNERS, and both sides are 1 or more.
 */
typedef struct MoTechFill {
    MoTechFillCorner corner[MOTECH_FILL_CORNERS];
    uint32_t index[MOTECH_FILL_INDICES];
    uint32_t width, height;
} MoTechFill;

/**
 * Tells whether two triangles give every pixel of a target one and the same opaque color.
 * @behavior Asks for a corner of the rectangle at or past each corner of the target, short of it by
 * less than half a pixel at most, in one color with an alpha of 1, with no perspective and at a
 * depth that a cleared target shows. The triangles may run either way and share either diagonal.
 * @invariant True only when the middle of every pixel lies in one of the triangles. What a draw
 * does beside that, such as a texture, a blend, fog or a depth write, is for the caller to ask.
 */
[[nodiscard]] bool motech_fill_covers(const MoTechFill *fill);

#endif

#ifndef MOTECH_VIEWPORT_H
#define MOTECH_VIEWPORT_H

#include <stdint.h>

#include "motech/status.h"

/**
 * @module Generic normalized layout, aspect derivation and safe inset math for any surface size. A
 * surface size MUST be finite and positive.
 */

/**
 * A rectangle in surface units.
 * @behavior Holds the origin x, y and the size w, h as floats.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechViewportRect {
    float x, y, w, h;
} MoTechViewportRect;

/**
 * A rectangle in normalized units, where 0 to 1 spans the whole surface on each axis.
 * @behavior Holds the origin x, y and the size w, h as fractions of the surface.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechNormRect {
    float x, y, w, h;
} MoTechNormRect;

/**
 * Border widths as fractions of the surface: left and right of the width, top and bottom of the
 * height.
 * @behavior Holds the four normalized insets.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechNormInsets {
    float left, top, right, bottom;
} MoTechNormInsets;

/**
 * The orientation of a surface.
 * @behavior Names whether a surface is wider than tall, taller than wide or square.
 * @invariant MOTECH_VIEWPORT_LANDSCAPE is 0.
 */
typedef enum MoTechViewportOrientation {
    MOTECH_VIEWPORT_LANDSCAPE = 0,
    MOTECH_VIEWPORT_PORTRAIT,
    MOTECH_VIEWPORT_SQUARE
} MoTechViewportOrientation;

#define MOTECH_VIEWPORT_MAX_SAFE_PERCENT 15.0f

/**
 * Aspect of a surface.
 * @behavior Writes width divided by height.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a size that is not finite
 * and positive, a quotient that a float holds only as zero or infinity, or a null out.
 */
int motech_viewport_aspect(float width, float height, float *out);
/**
 * Orientation of a surface.
 * @behavior Writes whether the size is wide, tall or square.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a size that is not finite
 * and positive, or a null out.
 */
int motech_viewport_orientation(float width, float height, MoTechViewportOrientation *out);
/**
 * Derives a width from a height and an aspect.
 * @behavior Writes height times aspect.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged when an input or the result is not
 * finite and positive, or out is null.
 */
int motech_viewport_width_for(float height, float aspect, float *out);
/**
 * Derives a height from a width and an aspect.
 * @behavior Writes width divided by aspect.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged when an input or the result is not
 * finite and positive, or out is null.
 */
int motech_viewport_height_for(float width, float aspect, float *out);
/**
 * The unit of a surface, the length of its shorter side, so one layout reads the same in
 * landscape and portrait.
 * @behavior Writes the smaller of width and height.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a size that is not finite
 * and positive, or a null out.
 */
int motech_viewport_unit(float width, float height, float *out);
/**
 * Fits the largest rectangle of a given aspect inside a surface, centered, so the rest is a
 * letterbox or pillarbox.
 * @behavior Writes the fitted rectangle in surface units.
 * @invariant The rectangle lies inside the surface and keeps the requested aspect. Returns
 * MOTECH_ERR_INVALID and leaves out unchanged for an input that is not finite and positive, a
 * fitted side too small for a float to hold or a null out.
 */
int motech_viewport_fit(float width, float height, float aspect, MoTechViewportRect *out);

/**
 * A surface size in whole pixels.
 * @behavior Holds the width and the height.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechViewportSize {
    uint32_t width, height;
} MoTechViewportSize;

/**
 * What a device takes of one surface.
 * @behavior Holds the longest side and the most pixels.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechViewportLimit {
    uint32_t max_side;
    uint64_t max_pixels;
} MoTechViewportLimit;

/**
 * Scales a surface size down to what a device takes, keeping its shape. A game sizes its targets
 * and its drawable with the side limit of the GPU, and a software surface with a pixel budget too.
 * @behavior Writes the size unchanged when it fits. Otherwise it writes the same shape at the
 * largest scale, rounded down, whose sides are at most max_side and whose pixels are at most
 * max_pixels.
 * @invariant No product overflows for any input. Neither side of the result is below 1 or above
 * the side asked for. Returns MOTECH_ERR_INVALID and leaves out unchanged for a size or a limit of
 * 0 or a null out.
 */
int motech_viewport_clamp(MoTechViewportSize size, MoTechViewportLimit limit,
                          MoTechViewportSize *out);
/**
 * Turns a normalized rectangle into surface units.
 * @behavior Scales x and w by the width and y and h by the height.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a bad size, a non finite or
 * negative sized rectangle, an origin below 0, a far edge that passes 1 by more than float
 * rounding, a result beyond the float range or a null out.
 */
int motech_viewport_resolve(float width, float height, MoTechNormRect norm,
                            MoTechViewportRect *out);
/**
 * Turns a rectangle in surface units into a normalized one.
 * @behavior Divides x and w by the width and y and h by the height.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a bad size, a non finite or
 * negative sized rectangle, an origin below 0, a far edge that passes the surface by more than
 * float rounding or a null out.
 */
int motech_viewport_normalize(float width, float height, MoTechViewportRect rect,
                              MoTechNormRect *out);
/**
 * Safe inset of a surface: percent of each dimension cut from every side.
 * @behavior Writes the same normalized fraction on all four sides.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a percent that is not
 * finite, below 0 or above MOTECH_VIEWPORT_MAX_SAFE_PERCENT, or a null out. The percent is never
 * clamped.
 */
int motech_viewport_safe_insets(float percent, MoTechNormInsets *out);
/**
 * Applies normalized insets to a surface.
 * @behavior Writes the rectangle left inside the insets, in surface units.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a bad size, an inset that is
 * not finite or below 0, insets that leave no area on either axis or a null out.
 */
int motech_viewport_inset(float width, float height, MoTechNormInsets insets,
                          MoTechViewportRect *out);

#endif

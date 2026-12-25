#ifndef MOTECH_UI_H
#define MOTECH_UI_H

#include "motech/status.h"

/**
 * @module UI math: 9 slice, safe zone, anchors and refresh rate independent transitions. A caller
 * MUST advance a transition by elapsed time, never by a frame count.
 */

/**
 * A rectangle.
 * @behavior Holds the origin x, y and the size w, h as floats.
 * @invariant The rectangle is a plain value.
 */
typedef struct MoTechRect {
    float x, y, w, h;
} MoTechRect;

/**
 * Border widths.
 * @behavior Holds the left, top, right and bottom insets.
 * @invariant The insets are a plain value.
 */
typedef struct MoTechInsets {
    float left, top, right, bottom;
} MoTechInsets;

/**
 * 9 slice. Fills out[9] row by row: top left, top, top right, left, center,
 * right, bottom left, bottom, bottom right. Insets that do not fit shrink
 * together. The same call splits a source texture rect.
 * @behavior Splits the rectangle into nine parts around the insets.
 * @invariant Insets that do not fit shrink together. A side or an inset that is not above 0 counts
 * as 0 and an infinite one as the largest float. No width or height is negative.
 */
void motech_ui_nine_slice(MoTechRect dst, MoTechInsets insets, MoTechRect out[9]);

#define MOTECH_UI_MAX_SAFE_PERCENT 15.0f

/**
 * Safe zone: `percent` (clamped to 0..15) of each dimension is cut from every side.
 * @behavior Returns the rectangle left inside the safe zone.
 * @invariant The percent is clamped to MOTECH_UI_MAX_SAFE_PERCENT and a NaN counts as 0. A side
 * that is not above 0 counts as 0 and an infinite one as the largest float.
 */
MoTechRect motech_ui_safe_rect(float width, float height, float percent);

/**
 * A screen anchor.
 * @behavior Names the corner or the center that an element hangs on.
 * @invariant MOTECH_ANCHOR_TOP_LEFT is 0.
 */
typedef enum MoTechAnchor {
    MOTECH_ANCHOR_TOP_LEFT = 0,
    MOTECH_ANCHOR_TOP_RIGHT,
    MOTECH_ANCHOR_BOTTOM_LEFT,
    MOTECH_ANCHOR_BOTTOM_RIGHT,
    MOTECH_ANCHOR_CENTER
} MoTechAnchor;

/**
 * The layout of one screen.
 * @behavior Holds the screen, the safe rectangle and the center column.
 * @invariant The corners anchor to the safe rectangle and the center is centered in it.
 */
typedef struct MoTechUiLayout {
    MoTechRect screen;
    MoTechRect safe;   /* corners anchor to this */
    MoTechRect center; /* centered in safe, at most max_aspect wide */
} MoTechUiLayout;

/**
 * Computes a layout. max_aspect <= 0 disables the center limit.
 * @behavior Fills the layout for the screen size, the safe percent and the aspect limit.
 * @invariant Ultrawide screens keep the center column narrow.
 */
void motech_ui_layout_compute(MoTechUiLayout *layout, float width, float height, float safe_percent,
                              float max_aspect);

/**
 * Places an element. Offsets move the element inward from its corner. For the center they move
 * right and down.
 * @behavior Returns the rectangle of an element of size w by h at the anchor.
 * @invariant The offsets move inward from the corner. An unknown anchor places it at 0, 0.
 */
MoTechRect motech_ui_anchor_rect(const MoTechUiLayout *layout, MoTechAnchor anchor, float w,
                                 float h, float off_x, float off_y);

/**
 * Transition helpers take any delta time. A dt or a rate that is not above 0
 * changes nothing, an infinite dt arrives at the target, and splitting dt in
 * parts gives the same result as one step up to float rounding, so the result
 * does not depend on the refresh rate. A NaN target changes nothing.
 * @behavior Moves current toward target at the rate over dt.
 * @invariant A part of the way that rounds back to current takes one float step toward the target,
 * so a far value keeps moving at a high refresh rate. Split steps match one step up to such
 * rounding.
 */
float motech_ui_approach(float current, float target, float rate, double dt);
/**
 * Smooth approach, see motech_ui_approach for the dt rules.
 * @behavior Moves current toward target at the rate over dt in the smoothed variant.
 * @invariant Rounding is that of motech_ui_approach.
 */
float motech_ui_smooth(float current, float target, float rate, double dt);

/**
 * A timed transition.
 * @behavior Holds the start value, the end value, the duration and the elapsed time.
 * @invariant The value is eased from the elapsed time and the duration. The elapsed time is kept
 * in double, so a transition of many hours neither drifts nor stalls at any refresh rate.
 */
typedef struct MoTechUiTransition {
    float from, to, duration;
    double elapsed;
} MoTechUiTransition;

/**
 * Starts a transition.
 * @behavior Sets the endpoints and the duration and resets the elapsed time.
 * @invariant The elapsed time is 0 afterwards.
 */
void motech_ui_transition_start(MoTechUiTransition *t, float from, float to, float duration);
/**
 * Advances a transition.
 * @behavior Adds dt to the elapsed time, up to the duration.
 * @invariant A dt that is not above 0, or a finished transition, changes nothing.
 */
void motech_ui_transition_advance(MoTechUiTransition *t, double dt);
/**
 * Reads a transition. Eased with smoothstep.
 * @behavior Returns the value between from and to for the elapsed time.
 * @invariant The value equals from at the start and to at the end. A duration that is not above 0
 * is done at once and reads as to.
 */
float motech_ui_transition_value(const MoTechUiTransition *t);
/**
 * Tests a transition.
 * @behavior Returns true when the elapsed time has reached the duration.
 * @invariant The transition is not changed.
 */
bool motech_ui_transition_done(const MoTechUiTransition *t);

#endif

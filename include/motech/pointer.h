#ifndef MOTECH_POINTER_H
#define MOTECH_POINTER_H

#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"
#include "motech/viewport.h"

/**
 * @module Pointer: maps window coordinates into a letterboxed target, finds the box under the
 * pointer and turns a stream of pointer events into UI gestures. The serial of an event MUST be
 * greater than the last one.
 */

/**
 * A point in window or target coordinates.
 * @behavior Holds the x and y position as floats.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechPointerPoint {
    float x, y;
} MoTechPointerPoint;

/**
 * The window and the target it shows.
 * @behavior Holds the window size in window units and the target size in target units. The target
 * is shown at its own aspect, centered in the window, through motech_viewport_fit.
 * @invariant Every size must be finite and positive when the surface is used.
 */
typedef struct MoTechPointerSurface {
    float window_w, window_h;
    float target_w, target_h;
} MoTechPointerSurface;

/**
 * The kind of a pointer box.
 * @behavior Names how a box reacts to a press.
 * @invariant MOTECH_POINTER_BUTTON is 1, so 0 is never a valid kind.
 */
typedef enum MoTechPointerBoxKind {
    MOTECH_POINTER_BUTTON = 1, /* activates when pressed and released on the same box */
    MOTECH_POINTER_SLIDER,     /* a press or drag on its track sets a level */
    MOTECH_POINTER_STEPPER,    /* left half turns minus one, right half turns one */
    MOTECH_POINTER_TAB         /* left half turns minus one, right half turns one */
} MoTechPointerBoxKind;

/**
 * One box a pointer can hit, in target coordinates.
 * @behavior Holds the id, the kind, the box rectangle, whether it takes focus and, for a slider,
 * the track rectangle. A slider MUST have a track with a positive size, other kinds ignore it.
 * @invariant Boxes are ordered from back to front, so a later box is deeper than an earlier one.
 * Every box of a list has its own id, focusable or not.
 */
typedef struct MoTechPointerBox {
    uint32_t id;
    MoTechPointerBoxKind kind;
    MoTechViewportRect rect;
    MoTechViewportRect track;
    bool focusable;
} MoTechPointerBox;

/**
 * The kind of a pointer event.
 * @behavior Names what the pointer did.
 * @invariant MOTECH_POINTER_MOVE is 1, so 0 is never a valid kind.
 */
typedef enum MoTechPointerEventKind {
    MOTECH_POINTER_MOVE = 1,
    MOTECH_POINTER_PRESS,
    MOTECH_POINTER_RELEASE,
    MOTECH_POINTER_WHEEL,
    MOTECH_POINTER_BACK
} MoTechPointerEventKind;

/**
 * A pointer button.
 * @behavior Names the button of a press or release. Only the primary button acts.
 * @invariant MOTECH_POINTER_PRIMARY is 0.
 */
typedef enum MoTechPointerButton {
    MOTECH_POINTER_PRIMARY = 0,
    MOTECH_POINTER_SECONDARY,
    MOTECH_POINTER_MIDDLE
} MoTechPointerButton;

/**
 * One pointer event.
 * @behavior Holds the serial, the kind, the button for a press or release and the point already
 * mapped into target coordinates. A wheel event also holds the signed number of wheel steps.
 * @invariant The serial of a stream starts at 1 and only grows. A wheel event has a nonzero wheel.
 */
typedef struct MoTechPointerEvent {
    uint64_t serial;
    MoTechPointerEventKind kind;
    MoTechPointerButton button;
    MoTechPointerPoint point;
    int wheel;
} MoTechPointerEvent;

/**
 * The kind of a gesture.
 * @behavior Names what a step produced.
 * @invariant MOTECH_GESTURE_NONE is 0.
 */
typedef enum MoTechPointerGestureKind {
    MOTECH_GESTURE_NONE = 0,
    MOTECH_GESTURE_HOVER,
    MOTECH_GESTURE_ACTIVATE,
    MOTECH_GESTURE_SET_LEVEL,
    MOTECH_GESTURE_TURN,
    MOTECH_GESTURE_WHEEL_TURN,
    MOTECH_GESTURE_BACK
} MoTechPointerGestureKind;

/**
 * One gesture of a pointer.
 * @behavior Holds the kind, the id of the box it targets and the level fraction of a set level. It
 * also holds the direction of a turn or wheel turn.
 * @invariant A fraction lies in 0 to 1 and a turn is minus one or one. Unused fields are 0.
 */
typedef struct MoTechPointerGesture {
    MoTechPointerGestureKind kind;
    uint32_t id;
    float fraction;
    int turn;
} MoTechPointerGesture;

/**
 * The state of one pointer stream.
 * @behavior Remembers the last consumed serial, the box a press began on and the slider being
 * dragged. Start it with motech_pointer_state_init.
 * @invariant Fields are private to the module.
 */
typedef struct MoTechPointerState {
    uint64_t last_serial;
    bool pressed;
    bool dragging;
    uint32_t press_id;
} MoTechPointerState;

/**
 * Starts a pointer stream.
 * @behavior Clears the state so the next serial can be any value from 1.
 * @invariant Returns MOTECH_ERR_INVALID for a null state and writes nothing.
 */
int motech_pointer_state_init(MoTechPointerState *state);

/**
 * Maps a window point into target coordinates.
 * @behavior Fits the target aspect inside the window with motech_viewport_fit and writes the point
 * as a position in the target. The fitted rectangle origin maps to 0 and its far edge to the target
 * size. A point within float rounding of the fitted edge counts as on it and is clamped to it.
 * @invariant Returns MOTECH_ERR_INVALID for a bad surface, a non finite point or a null out, and
 * MOTECH_ERR_NOT_FOUND for a point in the letterbox bars or outside the window. Out is unchanged
 * on any failure.
 */
int motech_pointer_map(MoTechPointerSurface surface, MoTechPointerPoint window,
                       MoTechPointerPoint *out);

/**
 * Finds the deepest focusable box under a point.
 * @behavior Writes the index of the last focusable box whose rectangle holds the point. A box holds
 * its left and top edge and not its right and bottom edge.
 * @invariant Returns MOTECH_ERR_INVALID for a null list with a count, a null out, a non finite
 * point, a box with a bad kind or an id used twice, and MOTECH_ERR_NOT_FOUND when no focusable box
 * holds the point.
 * Out is unchanged on any failure.
 */
int motech_pointer_hit(const MoTechPointerBox *boxes, size_t count, MoTechPointerPoint point,
                       size_t *out);

/**
 * Turns one pointer event into a gesture.
 * @behavior A move hovers the box under the pointer, or sets the level while a slider is dragged.
 * A press on a slider track sets the level and starts a drag that lasts until release. A press on
 * the left half of a stepper or tab turns minus one and on the right half turns one. A button
 * activates when released on the box it was pressed on. A press of another button cancels a
 * pending press or drag. A wheel over a box gives a wheel turn by the sign of the wheel. Back
 * gives a back gesture. Anything else gives MOTECH_GESTURE_NONE.
 * @invariant Every serial is consumed once. Returns MOTECH_ERR_INVALID for a null argument, a bad
 * event, serial 0, a box id used twice, a bad box kind met while looking under the pointer or a
 * pressed or dragged slider without a track, and MOTECH_ERR_EXISTS for a serial that is not
 * greater than the last consumed one. A dragged slider that left the list returns
 * MOTECH_ERR_NOT_FOUND and ends the drag. Out is unchanged on a refusal, and MOTECH_ERR_INVALID
 * also leaves the state unchanged.
 */
int motech_pointer_step(MoTechPointerState *state, const MoTechPointerBox *boxes, size_t count,
                        const MoTechPointerEvent *event, MoTechPointerGesture *out);

#endif

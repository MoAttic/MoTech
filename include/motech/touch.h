#ifndef MOTECH_TOUCH_H
#define MOTECH_TOUCH_H

#include <stddef.h>
#include <stdint.h>

#include "motech/input.h"
#include "motech/safety.h"
#include "motech/status.h"
#include "motech/viewport.h"

/**
 * @module Touch controls: a stick zone, a look zone and four buttons derived from any surface size
 * and orientation. A step turns the finger set into input events. A state MUST pass through
 * motech_touch_state_init before the first step.
 */

#define MOTECH_TOUCH_BUTTONS 4
#define MOTECH_TOUCH_MAX_FINGERS 10
/* The most events one step can write: two stick axes, one look motion and four button edges. */
#define MOTECH_TOUCH_MAX_EVENTS 7

/**
 * Event codes on MOTECH_DEVICE_TOUCH.
 * @behavior `MOVE_X` and `MOVE_Y` are axis codes, `LOOK` is a motion code and BUTTON_0 to BUTTON_3
 * are button codes. The look event carries both deltas in dx and dy.
 * @invariant Every code is nonzero and unique.
 */
enum {
    MOTECH_TOUCH_MOVE_X = 1,
    MOTECH_TOUCH_MOVE_Y = 2,
    MOTECH_TOUCH_LOOK = 3,
    MOTECH_TOUCH_BUTTON_0 = 4,
    MOTECH_TOUCH_BUTTON_1 = 5,
    MOTECH_TOUCH_BUTTON_2 = 6,
    MOTECH_TOUCH_BUTTON_3 = 7
};

/**
 * The touch layout of one surface, in surface units.
 * @behavior Holds the surface size, the stick zone, the look zone and the four button rectangles.
 * @invariant Every rectangle lies inside the surface and no button overlaps the stick zone or
 * another button. The stick zone and the look zone do not overlap.
 */
typedef struct MoTechTouchLayout {
    float width, height;
    MoTechViewportRect stick;
    MoTechViewportRect look;
    MoTechViewportRect buttons[MOTECH_TOUCH_BUTTONS];
} MoTechTouchLayout;

/**
 * One finger sample.
 * @behavior Holds the finger id, its position as fractions of the surface (0 to 1 on each axis,
 * y down) and whether the finger is touching.
 * @invariant The id is unique among the fingers of one step.
 */
typedef struct MoTechTouchPoint {
    uint32_t id;
    float x, y;
    bool down;
} MoTechTouchPoint;

/**
 * What a tracked finger does.
 * @behavior Names the owner of a finger until it lifts.
 * @invariant Values start at 1, so 0 means no role.
 */
typedef enum MoTechTouchRole {
    MOTECH_TOUCH_ROLE_STICK = 1,
    MOTECH_TOUCH_ROLE_LOOK,
    MOTECH_TOUCH_ROLE_BUTTON
} MoTechTouchRole;

/**
 * One tracked finger.
 * @behavior Holds the id, the role, the button index for a button finger and the last position in
 * surface units.
 * @invariant A slot is in use while role is nonzero.
 */
typedef struct MoTechTouchFinger {
    uint32_t id;
    uint32_t role;
    uint32_t button;
    float x, y;
    float fx, fy; /* the same position as fractions of the surface, which a resize keeps */
} MoTechTouchFinger;

/**
 * The memory of the touch controls between steps.
 * @behavior Remembers which finger owns the stick, the look and each button.
 * @invariant Initialize it with motech_touch_state_init before the first step.
 */
typedef struct MoTechTouchState {
    MoTechTouchFinger fingers[MOTECH_TOUCH_MAX_FINGERS];
    size_t count;
    uint32_t ready; /* set by motech_touch_state_init */
} MoTechTouchState;

/**
 * Prepares a state.
 * @behavior Clears every tracked finger.
 * @invariant Returns MOTECH_ERR_INVALID for a null state.
 */
int motech_touch_state_init(MoTechTouchState *state);

/**
 * Derives the touch layout of a surface.
 * @behavior Writes the stick zone, the look zone and four buttons. On a wide surface the stick zone
 * is the left half and the buttons form a two by two grid in the lower right. On a tall one the
 * stick zone is the lower left and the buttons sit in the lower right. A square surface uses the
 * wide layout.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a size that is not finite and
 * positive, an orientation that is not a MoTechViewportOrientation, or a null out. Every rectangle
 * fits inside the surface.
 */
int motech_touch_layout(float width, float height, MoTechViewportOrientation orientation,
                        MoTechTouchLayout *out);

/**
 * The finger set of one step.
 * @behavior Points at count finger samples.
 * @invariant Points may be null only when count is 0.
 */
typedef struct MoTechTouchFrame {
    const MoTechTouchPoint *points MOTECH_COUNTED_BY(count);
    size_t count;
} MoTechTouchFrame;

/**
 * The events written by one step.
 * @behavior Holds count events in items, in the order stick axes, look motion, button edges.
 * @invariant Count never exceeds MOTECH_TOUCH_MAX_EVENTS.
 */
typedef struct MoTechTouchEvents {
    MoTechInputEvent items[MOTECH_TOUCH_MAX_EVENTS];
    size_t count;
} MoTechTouchEvents;

/**
 * Turns the finger set into input events on MOTECH_DEVICE_TOUCH.
 * @behavior Takes every finger that is down this step. A finger missing from the set, or with down
 * false, has lifted. The first new finger inside the stick zone owns the stick until it lifts. It
 * writes `MOVE_X` and `MOVE_Y` every step in -1 to 1, where up on screen is positive y. It writes
 * zero on both when it lifts. Every other new finger that presses no button owns look. A step
 * whose look fingers moved writes one `LOOK` motion event with the summed raw deltas in surface
 * units, held in the float range. A new finger inside a free button presses it, writes value 1,
 * and writes value 0 when it lifts. A look finger that slides from outside a free button into it
 * becomes that button finger and adds no delta on that step. A stick finger never changes owner.
 * @invariant Writes at most MOTECH_TOUCH_MAX_EVENTS events. Returns MOTECH_ERR_INVALID for a null
 * argument, an uninitialized state, a bad layout size, a duplicate id or a finger outside 0 to 1 or
 * not finite, and MOTECH_ERR_FULL when the frame holds more than MOTECH_TOUCH_MAX_FINGERS fingers.
 * On an error the state and the events are unchanged.
 */
int motech_touch_step(MoTechTouchState *state, const MoTechTouchLayout *layout,
                      const MoTechTouchFrame *frame, MoTechTouchEvents *out);

#endif

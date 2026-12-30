#ifndef MOTECH_TOUCH_H
#define MOTECH_TOUCH_H

#include <stddef.h>
#include <stdint.h>

#include "motech/input.h"
#include "motech/safety.h"
#include "motech/status.h"
#include "motech/viewport.h"

/**
 * @module Touch controls: a list of zones on a surface, where each zone is a stick, a drag or a
 * button. A step turns the finger set into input events. A title brings its own list or takes the
 * ready made one of motech_touch_layout. A state MUST pass through motech_touch_state_init before
 * the first step.
 */

#define MOTECH_TOUCH_MAX_ZONES 16
#define MOTECH_TOUCH_MAX_FINGERS 10
/* No step writes more events: two for each zone, and two for each finger whose zone went away. */
#define MOTECH_TOUCH_MAX_EVENTS (2 * MOTECH_TOUCH_MAX_ZONES + 2 * MOTECH_TOUCH_MAX_FINGERS)
/* The buttons of the ready made list. */
#define MOTECH_TOUCH_BUTTONS 4

/**
 * Event codes of the ready made list on MOTECH_DEVICE_TOUCH.
 * @behavior `MOVE_X` and `MOVE_Y` are axis codes, `LOOK` is a motion code and BUTTON_0 to BUTTON_3
 * are button codes. The look event carries both deltas in dx and dy.
 * @invariant Every code is nonzero and unique. A list of a title picks its own codes.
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
 * What a zone does with a finger.
 * @behavior A stick writes two axes, a drag writes one motion and a button writes its edges.
 * @invariant Values start at 1, so 0 means no zone.
 */
typedef enum MoTechTouchZoneKind : uint32_t {
    MOTECH_TOUCH_ZONE_STICK = 1, /* one finger, x on `code` and y on `code` + 1 */
    MOTECH_TOUCH_ZONE_DRAG,      /* any number of fingers, which add up */
    MOTECH_TOUCH_ZONE_BUTTON     /* one finger */
} MoTechTouchZoneKind;

/**
 * One zone of a layout.
 * @behavior Holds the kind, the event code that the zone writes and its place in surface units.
 * @invariant The code is nonzero. The rectangle is finite and its size is not negative.
 */
typedef struct MoTechTouchZone {
    uint32_t kind; /* MoTechTouchZoneKind */
    uint32_t code;
    MoTechViewportRect rect;
} MoTechTouchZone;

/**
 * The touch layout of one surface, in surface units.
 * @behavior Holds the surface size and a list of zones. The events of a step follow the order of
 * the list. Zones may overlap: a button lies over a stick and a stick over a drag. The first of two
 * zones of one kind wins.
 * @invariant No two zones share a code, and the second code of a stick counts too.
 */
typedef struct MoTechTouchLayout {
    float width, height;
    uint32_t zone_count;
    MoTechTouchZone zones[MOTECH_TOUCH_MAX_ZONES];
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
 * One tracked finger.
 * @behavior Holds the id, the kind and the code of the zone that owns it and the last position in
 * surface units.
 * @invariant The kind and the code are 0 for a finger that no zone owns.
 */
typedef struct MoTechTouchFinger {
    uint32_t id;
    uint32_t kind; /* MoTechTouchZoneKind */
    uint32_t code;
    float x, y;
    float fx, fy; /* the same position as fractions of the surface, which a resize keeps */
} MoTechTouchFinger;

/**
 * The memory of the touch controls between steps.
 * @behavior Remembers which zone owns each finger.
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
 * Derives the ready made layout of a surface.
 * @behavior Writes a list of one stick, one drag that turns the view and four buttons, in this
 * order. On a wide surface the stick zone is the left half and the buttons form a two by two grid
 * in the lower right. On a tall one the stick zone is the lower left and the buttons sit in the
 * lower right. A square surface uses the wide layout.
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
 * @behavior Holds count events in items. Releases of zones that left the list come first, then the
 * events of each zone in the order of the list.
 * @invariant Count never exceeds MOTECH_TOUCH_MAX_EVENTS.
 */
typedef struct MoTechTouchEvents {
    MoTechInputEvent items[MOTECH_TOUCH_MAX_EVENTS];
    size_t count;
} MoTechTouchEvents;

/**
 * Turns the finger set into input events on MOTECH_DEVICE_TOUCH.
 * @behavior Takes every finger that is down this step. A finger missing from the set, or with down
 * false, has lifted. A new finger goes to the free button under it, else to the free stick under
 * it, else to the drag under it, else to the first drag of the list. Without a drag it does
 * nothing. A stick or a button keeps its finger until it lifts. A stick writes both axes every step
 * in -1 to 1, where up on screen is positive y, and zero on both when its finger lifts. A drag
 * whose fingers moved writes one motion event with the summed raw deltas in surface units, held in
 * the float range. A button writes value 1 when it is pressed and 0 when its finger lifts. A finger
 * of a drag or of no zone that slides from outside a free button into it presses it and adds no
 * delta on that step. A layout may change between two steps. A finger keeps its zone while the list
 * has the same kind and code. Otherwise the zone is released, and the finger belongs to no zone.
 * @invariant Writes at most MOTECH_TOUCH_MAX_EVENTS events. Returns MOTECH_ERR_INVALID for a null
 * argument, an uninitialized state, a bad layout size, a zone that breaks its invariants, more than
 * MOTECH_TOUCH_MAX_ZONES zones, a duplicate id or a finger outside 0 to 1 or not finite, and
 * MOTECH_ERR_FULL when the frame holds more than MOTECH_TOUCH_MAX_FINGERS fingers. On an error the
 * state and the events are unchanged.
 */
int motech_touch_step(MoTechTouchState *state, const MoTechTouchLayout *layout,
                      const MoTechTouchFrame *frame, MoTechTouchEvents *out);

#endif

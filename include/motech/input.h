#ifndef MOTECH_INPUT_H
#define MOTECH_INPUT_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/state.h"
#include "motech/status.h"

/**
 * @module Native input: the Input plugin contract and the action and axis map. A backend MUST
 * report motion as raw device deltas.
 */

/**
 * An input device class.
 * @behavior Names the device that raised an event.
 * @invariant The values start at 1, so 0 means no device.
 */
typedef enum MoTechInputDevice {
    MOTECH_DEVICE_KEYBOARD = 1,
    MOTECH_DEVICE_MOUSE,
    MOTECH_DEVICE_GAMEPAD,
    MOTECH_DEVICE_TOUCH
} MoTechInputDevice;

/**
 * An input event type.
 * @behavior Names whether an event is a button, an axis or a motion.
 * @invariant Motion deltas are raw device deltas and are never smoothed.
 */
typedef enum MoTechInputEventType {
    MOTECH_INPUT_BUTTON = 1, /* value 0 released, 1 pressed, an action holds from 0.5 */
    MOTECH_INPUT_AXIS,       /* value is the analog position, usually -1 to 1 */
    MOTECH_INPUT_MOTION      /* dx, dy are raw device deltas, never smoothed */
} MoTechInputEventType;

/**
 * The two components of a motion.
 * @behavior Motion sources use the device code to pick the x or the y component.
 * @invariant MOTECH_MOTION_X is 0 and MOTECH_MOTION_Y is 1.
 */
enum { MOTECH_MOTION_X = 0, MOTECH_MOTION_Y = 1 };

/**
 * One input event. Device codes are defined by the Input plugin and are opaque to the engine.
 * @behavior Carries the type, the device, the code and the value or the deltas.
 * @invariant The code is opaque to the engine.
 */
typedef struct MoTechInputEvent {
    uint32_t type;
    uint32_t device;
    uint32_t code;
    float value;
    float dx;
    float dy;
} MoTechInputEvent;

/**
 * Input plugin contract: a backend that turns hardware into events.
 * @behavior Hands out the pending events one at a time through poll.
 * @invariant Poll returns 1 when it wrote an event and 0 when drained.
 */
typedef struct MoTechInputApi {
    void *self;
    /* Writes the next pending event. Returns 1 when written, 0 when drained. */
    int (*poll)(void *self, MoTechInputEvent *event);
} MoTechInputApi;

/**
 * Identifies one physical control.
 * @behavior Names a control by device, event type and code.
 * @invariant The type is the MoTechInputEventType the source reacts to.
 */
typedef struct MoTechInputSource {
    uint32_t device;
    uint32_t type; /* MoTechInputEventType the source reacts to */
    uint32_t code;
} MoTechInputSource;

#define MOTECH_INPUT_MAX_ACTIONS 64
#define MOTECH_INPUT_MAX_AXES 32
#define MOTECH_INPUT_MAX_BINDINGS 8

/**
 * Maps sources to named actions (digital) and axes (analog). Bindings can be
 * replaced at any time. Values pass through untouched except for an optional
 * hard dead zone: there is no smoothing, curve or acceleration.
 * @behavior Turns events from sources into the state of named actions and axes.
 * @invariant Values are never smoothed, curved or accelerated.
 */
typedef struct MoTechInputMap MoTechInputMap;

/**
 * Creates a map.
 * @behavior Returns an empty input map, or nullptr on failure.
 * @invariant The caller destroys the map exactly once.
 */
MOTECH_NULLABLE(MoTechInputMap *) motech_input_create(void);
/**
 * Destroys a map.
 * @behavior Frees the map.
 * @invariant The map is invalid afterwards.
 */
void motech_input_destroy(MoTechInputMap *map);

/**
 * Defines an action. Returns the id, or a negative status.
 * @behavior Adds a named digital action.
 * @invariant Defining an existing name returns its id. Returns MOTECH_ERR_INVALID for a null map
 * or a name that is null, empty or longer than 47 bytes, and MOTECH_ERR_FULL when
 * MOTECH_INPUT_MAX_ACTIONS are defined.
 */
int motech_input_define_action(MoTechInputMap *map, const char *name);
/**
 * Defines an axis.
 * @behavior Adds a named analog axis, limited to -1..1 when clamp_unit is nonzero.
 * @invariant Defining an existing name returns its id and keeps its clamp. Returns
 * MOTECH_ERR_INVALID for a null map or a name that is null, empty or longer than 47 bytes, and
 * MOTECH_ERR_FULL when MOTECH_INPUT_MAX_AXES are defined.
 */
int motech_input_define_axis(MoTechInputMap *map, const char *name, int clamp_unit);
/**
 * Finds an action.
 * @behavior Returns the id of the action, or MOTECH_ERR_NOT_FOUND, also for a null argument.
 * @invariant The map is not changed.
 */
int motech_input_find_action(const MoTechInputMap *map, const char *name);
/**
 * Finds an axis.
 * @behavior Returns the id of the axis, or MOTECH_ERR_NOT_FOUND, also for a null argument.
 * @invariant The map is not changed.
 */
int motech_input_find_axis(const MoTechInputMap *map, const char *name);

/**
 * Binds a source to an action.
 * @behavior Adds the source to the bindings of the action.
 * @invariant An action holds at most MOTECH_INPUT_MAX_BINDINGS bindings. Returns
 * MOTECH_ERR_INVALID for an unknown action, device or type or a motion source,
 * MOTECH_ERR_EXISTS for a source already bound and MOTECH_ERR_FULL when no binding is free.
 */
int motech_input_bind_action(MoTechInputMap *map, int action, MoTechInputSource source);
/**
 * Drops all bindings of the action, then binds the single source.
 * @behavior Replaces the bindings of the action with one source. A held action goes up with a
 * release edge.
 * @invariant The action has exactly one binding afterwards. A refused call keeps the old ones.
 */
int motech_input_rebind_action(MoTechInputMap *map, int action, MoTechInputSource source);
/**
 * Clears an action.
 * @behavior Drops every binding of the action. A held action goes up with a release edge.
 * @invariant The action stays defined. Returns MOTECH_ERR_INVALID for an unknown action.
 */
int motech_input_clear_action(MoTechInputMap *map, int action);

/**
 * Axis contribution = source value * scale. The value of a motion source is the
 * raw delta sum of the frame and ignores dead_zone. Any other source gives 0
 * when |value| < dead_zone. Contributions add up. With clamp_unit the total is
 * limited to -1..1.
 * @behavior Adds a source to an axis with a scale and a dead zone.
 * @invariant Contributions add up and stay finite, held at the largest finite float. A motion
 * source has the code MOTECH_MOTION_X or MOTECH_MOTION_Y. Returns MOTECH_ERR_INVALID for any
 * other motion code, an unknown axis, device or type, a scale that is not finite or a dead_zone
 * that is negative or not a number. Returns MOTECH_ERR_EXISTS for a source already bound and
 * MOTECH_ERR_FULL when no binding is free.
 */
int motech_input_bind_axis(MoTechInputMap *map, int axis, MoTechInputSource source, float scale,
                           float dead_zone);
/**
 * Replaces the bindings of an axis with one source.
 * @behavior Drops all bindings of the axis, then binds the single source.
 * @invariant The axis has exactly one binding afterwards. A refused call keeps the old ones.
 */
int motech_input_rebind_axis(MoTechInputMap *map, int axis, MoTechInputSource source, float scale,
                             float dead_zone);
/**
 * Clears an axis.
 * @behavior Drops every binding of the axis.
 * @invariant The axis stays defined. Returns MOTECH_ERR_INVALID for an unknown axis.
 */
int motech_input_clear_axis(MoTechInputMap *map, int axis);

/**
 * Clears per frame edges and accumulated motion. Call once per frame before events.
 * @behavior Resets the pressed and released edges and the motion sums.
 * @invariant The held state of actions is kept.
 */
void motech_input_begin_frame(MoTechInputMap *map);
/**
 * Feeds one event.
 * @behavior Updates the actions and axes bound to the source of the event.
 * @invariant An event with no binding changes nothing. A value or a delta that is not finite
 * reads as 0.
 */
void motech_input_handle_event(MoTechInputMap *map, const MoTechInputEvent *event);

/**
 * Tests an action.
 * @behavior Returns true while the action is held: a bound source has a value of at least 0.5
 * in magnitude. An unknown action gives false.
 * @invariant The map is not changed.
 */
bool motech_input_action_down(const MoTechInputMap *map, int action);
/**
 * Tests a press edge.
 * @behavior Returns true when the action went down this frame.
 * @invariant The edge is cleared by motech_input_begin_frame.
 */
bool motech_input_action_pressed(const MoTechInputMap *map, int action);
/**
 * Tests a release edge.
 * @behavior Returns true when the action went up this frame.
 * @invariant The edge is cleared by motech_input_begin_frame.
 */
bool motech_input_action_released(const MoTechInputMap *map, int action);
/**
 * Reads an axis.
 * @behavior Returns the sum of the contributions of the bound sources.
 * @invariant The value is within -1..1 when the axis clamps to the unit.
 */
float motech_input_axis_value(const MoTechInputMap *map, int axis);
/**
 * Makes the part "input" of the tick state from a map that a tick reads.
 * @behavior Fills a part that saves, restores and hashes every value and every binding.
 * @invariant The map outlives the part and has all its actions and axes. A restore into a map with
 * another number of them, or of saved values that no map could hold, returns MOTECH_ERR_FORMAT and
 * changes nothing. A save into too little room returns MOTECH_ERR_FULL. A null argument returns
 * MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_input_state_part(MoTechInputMap *map, MoTechStatePart *out);

#endif

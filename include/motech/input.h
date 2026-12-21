#ifndef MOTECH_INPUT_H
#define MOTECH_INPUT_H

#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"

MOTECH_EXTERN_C_BEGIN

typedef enum MoTechInputDevice {
    MOTECH_DEVICE_KEYBOARD = 1,
    MOTECH_DEVICE_MOUSE,
    MOTECH_DEVICE_GAMEPAD
} MoTechInputDevice;

typedef enum MoTechInputEventType {
    MOTECH_INPUT_BUTTON = 1, /* value 0 released, nonzero pressed */
    MOTECH_INPUT_AXIS,       /* value is the analog position, usually -1 to 1 */
    MOTECH_INPUT_MOTION      /* dx, dy are raw device deltas, never smoothed */
} MoTechInputEventType;

/* Motion sources use the device code to pick a component. */
enum { MOTECH_MOTION_X = 0, MOTECH_MOTION_Y = 1 };

/* Device codes are defined by the Input plugin and are opaque to the engine. */
typedef struct MoTechInputEvent {
    uint32_t type;
    uint32_t device;
    uint32_t code;
    float value;
    float dx;
    float dy;
} MoTechInputEvent;

/* Input plugin contract: a backend that turns hardware into events. */
typedef struct MoTechInputApi {
    void *self;
    /* Writes the next pending event. Returns 1 when written, 0 when drained. */
    int (*poll)(void *self, MoTechInputEvent *event);
} MoTechInputApi;

/* Identifies one physical control. */
typedef struct MoTechInputSource {
    uint32_t device;
    uint32_t type; /* MoTechInputEventType the source reacts to */
    uint32_t code;
} MoTechInputSource;

#define MOTECH_INPUT_MAX_ACTIONS 64
#define MOTECH_INPUT_MAX_AXES 32
#define MOTECH_INPUT_MAX_BINDINGS 8

/*
 * Maps sources to named actions (digital) and axes (analog). Bindings can be
 * replaced at any time. Values pass through untouched except for an optional
 * hard dead zone: there is no smoothing, curve or acceleration.
 */
typedef struct MoTechInputMap MoTechInputMap;

MoTechInputMap *motech_input_create(void);
void motech_input_destroy(MoTechInputMap *map);

/* Returns the id, or a negative status. Defining an existing name returns its id. */
int motech_input_define_action(MoTechInputMap *map, const char *name);
int motech_input_define_axis(MoTechInputMap *map, const char *name, int clamp_unit);
int motech_input_find_action(const MoTechInputMap *map, const char *name);
int motech_input_find_axis(const MoTechInputMap *map, const char *name);

int motech_input_bind_action(MoTechInputMap *map, int action, MoTechInputSource source);
/* Drops all bindings of the action, then binds the single source. */
int motech_input_rebind_action(MoTechInputMap *map, int action, MoTechInputSource source);
int motech_input_clear_action(MoTechInputMap *map, int action);

/*
 * Axis contribution = source value * scale, or the raw delta sum for motion
 * sources, or 0 when |value| < dead_zone. Contributions add up. With clamp_unit
 * the total is limited to -1..1.
 */
int motech_input_bind_axis(MoTechInputMap *map, int axis, MoTechInputSource source, float scale,
                           float dead_zone);
int motech_input_rebind_axis(MoTechInputMap *map, int axis, MoTechInputSource source, float scale,
                             float dead_zone);
int motech_input_clear_axis(MoTechInputMap *map, int axis);

/* Clears per frame edges and accumulated motion. Call once per frame before events. */
void motech_input_begin_frame(MoTechInputMap *map);
void motech_input_handle_event(MoTechInputMap *map, const MoTechInputEvent *event);

int motech_input_action_down(const MoTechInputMap *map, int action);
int motech_input_action_pressed(const MoTechInputMap *map, int action);
int motech_input_action_released(const MoTechInputMap *map, int action);
float motech_input_axis_value(const MoTechInputMap *map, int axis);

MOTECH_EXTERN_C_END

#endif

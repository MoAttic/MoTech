#ifndef MOTECH_PLUGIN_SDL_INPUT_H
#define MOTECH_PLUGIN_SDL_INPUT_H

#include <SDL3/SDL_events.h>
#include <stddef.h>
#include <stdint.h>

#include "motech/controller_types.h"
#include "motech/plugin.h"
#include "motech/safety.h"

/**
 * @module The Input plugin over SDL3: keyboard, mouse, gamepads with rumble, and the motion sensors
 * of a pad or of a handheld. The title keeps its one SDL event loop and hands each event to the
 * plugin, so nobody pumps SDL twice. Every call MUST come from the thread that pumps SDL.
 */

/* The pads at a time. They are the devices 0 to 7. */
constexpr uint32_t MOTECH_SDL_INPUT_PADS = 8;
/* The device of the sensors that a phone, a tablet or a handheld PC has in itself. */
constexpr uint32_t MOTECH_SDL_INPUT_HANDHELD = MOTECH_SDL_INPUT_PADS;
/* The place of the device in the code of a gamepad event. */
constexpr uint32_t MOTECH_SDL_INPUT_DEVICE_SHIFT = 16;

/**
 * The buttons of a wheel. A notch is a press and a release.
 * @behavior Names the four directions after the buttons 1 to 8 of a mouse, in the order of SDL.
 * @invariant A mouse button and a wheel never share a code.
 */
typedef enum MoTechSdlInputWheel {
    MOTECH_SDL_INPUT_WHEEL_UP = 9,
    MOTECH_SDL_INPUT_WHEEL_DOWN,
    MOTECH_SDL_INPUT_WHEEL_RIGHT,
    MOTECH_SDL_INPUT_WHEEL_LEFT
} MoTechSdlInputWheel;

/**
 * The code of a control on one pad, so each seat of a split screen binds its own.
 * @behavior Returns the SDL_GamepadButton or SDL_GamepadAxis with the device in the high 16 bits.
 * @invariant The codes of device 0 are those of SDL itself.
 */
static inline uint32_t motech_sdl_input_code(uint32_t device_id, uint32_t control) {
    return device_id << MOTECH_SDL_INPUT_DEVICE_SHIFT | control;
}

/**
 * A pad that is plugged in.
 * @behavior Holds its name, its SDL instance, its profile and whether its sensors run.
 * @invariant The gyro and the rumble of the profile are those that SDL found in this pad. The name
 * is never null and ends with the pad.
 */
typedef struct MoTechSdlInputPad {
    const char *name;
    SDL_JoystickID joystick;
    MoTechControllerProfile profile;
    bool has_accel;
    bool sensing;
} MoTechSdlInputPad;

/**
 * The plugin.
 * @behavior Holds the open pads and sensors and the events that wait for a poll.
 */
typedef struct MoTechSdlInput MoTechSdlInput;

/**
 * Creates the plugin.
 * @behavior Starts the gamepads and the sensors of SDL, opens the pads that are plugged in and
 * writes the plugin.
 * @invariant Returns MOTECH_ERR_INVALID for a null out, MOTECH_ERR_NOMEM without memory and
 * MOTECH_ERR_IO on a failure of SDL. A refusal writes no plugin and writes the reason.
 */
[[nodiscard]] int motech_sdl_input_create(MoTechSdlInput **out, char *error, size_t error_bytes);
/**
 * Destroys the plugin.
 * @behavior Closes the pads and the sensors and gives the subsystems of SDL back. A null plugin is
 * ignored.
 * @invariant The plugin is unregistered first.
 */
void motech_sdl_input_destroy(MoTechSdlInput *input);
/**
 * The plugin for the registry.
 * @behavior Returns the info to register, of the kind MOTECH_PLUGIN_INPUT, or nullptr for a null
 * plugin.
 * @invariant It lives as long as the plugin. Its table has the sensors of ABI 1.1, whose device_id
 * is the number of the pad or MOTECH_SDL_INPUT_HANDHELD.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechPluginInfo *)
    motech_sdl_input_plugin(const MoTechSdlInput *input MOTECH_BORROWED);

/**
 * Takes one event of SDL.
 * @behavior Queues what the event says for the next polls. A new pad takes the lowest free device,
 * and one that leaves lets go of all it held. Other events change nothing. Motion and axes that
 * wait are brought up to date, so only presses and readings fill the queues.
 * @invariant Returns MOTECH_ERR_FULL and takes nothing while a queue has no room, so the title
 * polls and hands the same event over again. Returns MOTECH_ERR_INVALID for a null argument,
 * MOTECH_ERR_UNSUPPORTED for a pad past the last device and MOTECH_ERR_IO when SDL cannot open a
 * pad.
 */
[[nodiscard]] int motech_sdl_input_feed(MoTechSdlInput *input, const SDL_Event *event);

/**
 * Reads a pad.
 * @behavior Writes what is plugged in as the device.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument and MOTECH_ERR_NOT_FOUND without a pad,
 * and then writes nothing.
 */
[[nodiscard]] int motech_sdl_input_pad(const MoTechSdlInput *input, uint32_t device_id,
                                       MoTechSdlInputPad *out);
/**
 * Tells whether this machine has a gyro in itself.
 * @behavior Returns true when set_sensor_enabled can start MOTECH_SDL_INPUT_HANDHELD.
 * @invariant No sensor is opened.
 */
[[nodiscard]] bool motech_sdl_input_has_handheld(void);
/**
 * Shakes a pad.
 * @behavior Runs the slow and the fast motor, each from 0 to 1, for the milliseconds. It replaces
 * the shake before it, and two zeros end it.
 * @invariant Returns MOTECH_ERR_INVALID for a null plugin or a strength outside 0 to 1,
 * MOTECH_ERR_NOT_FOUND without a pad and MOTECH_ERR_UNSUPPORTED when the pad does not shake.
 */
[[nodiscard]] int motech_sdl_input_rumble(MoTechSdlInput *input, uint32_t device_id, float slow,
                                          float fast, uint32_t milliseconds);

#endif

#ifndef MOTECH_GYRO_H
#define MOTECH_GYRO_H

#include <stdbool.h>
#include <stdint.h>

#include "motech/input.h"
#include "motech/look.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module Gyro aim: readings of a gyro and an accelerometer become angles for motech_look_turn. A
 * gyro turns the view like a mouse, by the exact angle the hands turned and never as a speed, so it
 * adds to a stick with no special case. Each seat owns one MoTechGyro, which holds no pointer and
 * no lock. Nothing here smooths, accelerates or cuts small turns. A caller MUST zero the gyro of a
 * seat when another device takes the seat.
 */

/* The limits of Real World Sensitivity. At 1 the view turns exactly as far as the device. */
constexpr double MOTECH_GYRO_SENSITIVITY_MIN = 0.25;
constexpr double MOTECH_GYRO_SENSITIVITY_MAX = 10.0;
/* The limits of the vertical ratio, 25 to 200 percent. */
constexpr double MOTECH_GYRO_VERTICAL_MIN = 0.25;
constexpr double MOTECH_GYRO_VERTICAL_MAX = 2.0;

/**
 * When a gyro turns the view.
 * @behavior Names the five choices of a menu.
 * @invariant The values start at 0 for off and end before MOTECH_GYRO_MODE_COUNT, so a setting can
 * store them.
 */
typedef enum MoTechGyroMode {
    MOTECH_GYRO_OFF = 0,
    MOTECH_GYRO_ALWAYS_ON,
    MOTECH_GYRO_WHILE_AIMING,
    MOTECH_GYRO_HOLD_TO_ENABLE,
    MOTECH_GYRO_HOLD_TO_PAUSE,
    MOTECH_GYRO_MODE_COUNT
} MoTechGyroMode;

/**
 * Which turn of the device is a yaw.
 * @behavior PLAYER takes the turn around the vertical of the room, however the device is held, and
 * falls back to LOCAL until an accelerometer has shown where up is. LOCAL takes the turn around the
 * up axis of the device alone. The pitch is the turn around the right axis of the device in both.
 * @invariant The values start at 0 and end before MOTECH_GYRO_SPACE_COUNT.
 */
typedef enum MoTechGyroSpace {
    MOTECH_GYRO_SPACE_PLAYER = 0,
    MOTECH_GYRO_SPACE_LOCAL,
    MOTECH_GYRO_SPACE_COUNT
} MoTechGyroSpace;

/**
 * The gyro settings of a seat.
 * @behavior Holds the mode, the space, the sensitivity, the vertical sensitivity as a part of it
 * and one flip for each axis. The flips are apart from the invert_pitch of the look.
 * @invariant No field has a default. A sensitivity or a ratio outside its limits is refused, so a
 * zeroed tune is refused too.
 */
typedef struct MoTechGyroTune {
    MoTechGyroMode mode;
    MoTechGyroSpace space;
    double sensitivity;
    double vertical_ratio;
    bool invert_x;
    bool invert_y;
} MoTechGyroTune;

/**
 * What the player does at the time of a reading.
 * @behavior Says whether the seat aims and whether it holds the gyro button.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechGyroHold {
    bool aiming;
    bool button;
} MoTechGyroHold;

/**
 * The span of some readings.
 * @behavior Holds the least and the largest value of each axis.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechGyroSpan {
    MoTechVec3 low;
    MoTechVec3 high;
} MoTechGyroSpan;

/**
 * The gyro of one seat.
 * @behavior Holds the direction up and the drift of the gyro, both in the axes of the device, the
 * times of the last readings and the quiet stretch that runs now.
 * @invariant A zeroed value is a device that has sent nothing yet. Up is a unit vector, or zero
 * while it is unknown.
 */
typedef struct MoTechGyro {
    MoTechVec3 up;
    MoTechVec3 drift; /* radians per second at rest */
    bool calibrated;  /* the device lay still once, so the drift is measured */
    uint64_t gyro_ns;
    uint64_t accel_ns;
    uint64_t still_ns; /* the start of the quiet stretch */
    uint32_t still_readings;
    uint32_t still_accels;
    MoTechVec3 still_mean;
    MoTechGyroSpan still_rate;
    MoTechGyroSpan still_accel;
} MoTechGyro;

/**
 * Tests whether a gyro turns the view now.
 * @behavior Returns what the mode makes of the hold.
 * @invariant An unknown mode gives false.
 */
[[nodiscard]] bool motech_gyro_active(MoTechGyroMode mode, MoTechGyroHold hold);

/**
 * Takes one reading of a sensor.
 * @behavior Writes the yaw and the pitch that the reading adds to the view, for motech_look_turn.
 * An accelerometer adds none and keeps the direction up. A device that lies still for a second
 * shows its drift, which later readings lose. Both go on while the mode keeps the view still.
 * @invariant The angle is the rate without the drift times the time since the last reading of the
 * gyro. The first reading, one that is not newer and one after a gap of over a tenth of a second
 * have no such time and add none. Returns MOTECH_ERR_INVALID and changes nothing for a null
 * argument, a bad tune, a type that is no sensor or a value that is not finite.
 */
[[nodiscard]] int motech_gyro_integrate(MoTechGyro *gyro, const MoTechGyroTune *tune,
                                        const MoTechSensorEvent *event, MoTechGyroHold hold,
                                        MoTechLookAngles *turned);

#endif

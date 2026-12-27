#ifndef MOTECH_MOUSE_TO_STICK_H
#define MOTECH_MOUSE_TO_STICK_H

#include <stdint.h>

#include "motech/plugin.h"
#include "motech/status.h"

/**
 * @module Turns mouse counts into the levels of an analog stick, for a game that reads only a
 * stick. It undoes the dead zone and the response curve of the game, each axis on its own, and has
 * no smoothing. Nothing here locks, so the caller MUST keep one state on one thread.
 */

/**
 * How one game reads one stick axis.
 * @behavior Holds the travel the game ignores and the travel where it reaches full speed, both as
 * parts of the full travel, the exponent of its response curve, its full turn speed, its tick
 * rate, the turn that a fast flick may carry to later ticks and the stick levels from the center
 * to one end.
 * @invariant The game turns at max_degrees_per_second times the used part of the travel to the
 * power of curve_exponent. inner_deadzone is from 0 to below outer_cap, outer_cap is at most 1,
 * the exponent, the speed and the steps are above 0 and the budget is 0 or more. No field has a
 * default.
 */
typedef struct MoTechStickProfile {
    double inner_deadzone;
    double outer_cap;
    double curve_exponent;
    double max_degrees_per_second;
    double overflow_budget_degrees;
    MoTechTickRate tick_rate;
    int32_t axis_steps;
} MoTechStickProfile;

/**
 * The turn that mouse counts ask for and no stick level has made yet.
 * @behavior Holds the degrees waiting on each axis as fractions.
 * @invariant A zeroed value is a valid empty state.
 */
typedef struct MoTechMouseStick {
    double x_degrees;
    double y_degrees;
} MoTechMouseStick;

/**
 * The degrees that one mouse count asks for.
 * @behavior Holds one scale for each axis. A negative scale flips the axis.
 * @invariant Both must be finite.
 */
typedef struct MoTechStickSensitivity {
    double x_degrees_per_count;
    double y_degrees_per_count;
} MoTechStickSensitivity;

/**
 * The stick of one tick.
 * @behavior Holds the level of each axis in steps from the center.
 * @invariant Each level is 0 or past the dead zone, and within axis_steps of the center.
 */
typedef struct MoTechStickLevels {
    int32_t x;
    int32_t y;
} MoTechStickLevels;

/**
 * Adds mouse counts.
 * @behavior Adds the counts, whole or fractional, as degrees to the waiting turn.
 * @invariant Returns MOTECH_ERR_INVALID and leaves the state unchanged for a null argument or a
 * turn that is not finite. No count is cut to an integer.
 */
int motech_mouse_to_stick_add(MoTechMouseStick *state, const MoTechStickSensitivity *sensitivity,
                              double dx, double dy);

/**
 * The stick for the next game tick.
 * @behavior Picks for each axis the highest level that does not turn past the waiting turn, takes
 * that turn away and keeps the rest. A turn below the smallest level but above half of it gives
 * that level. At full speed the rest is cut to the overflow budget.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing for a null argument or a bad profile.
 * While no flick is cut, the turns of the levels and the rest add up to the turn of the counts.
 * The rest is below one gap between two levels, and a still mouse never turns the view back.
 */
int motech_mouse_to_stick_sample(MoTechMouseStick *state, const MoTechStickProfile *profile,
                                 MoTechStickLevels *out);

#endif

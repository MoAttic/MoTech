#ifndef MOTECH_STEP_H
#define MOTECH_STEP_H

#include <stdint.h>

#include "motech/plugin.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The fixed step clock: frame time goes in, whole ticks of an exact rate come out and the
 * rest is the interpolation alpha. The engine loop runs on it. Tick boundaries MUST come from the
 * two integers of the rate, so a long run never drifts.
 */

/**
 * The time that a fixed loop holds.
 * @behavior Holds the rate, the whole nanoseconds since the tick origin, the part below one
 * nanosecond and the ticks taken since the origin.
 * @invariant A value is a plain copy with no hidden state. motech_step_clock_init comes first and
 * only the functions of this header change it.
 */
typedef struct MoTechStepClock {
    MoTechTickRate rate;
    uint64_t elapsed_ns;
    uint64_t steps;
    double sub_ns;
} MoTechStepClock;

/**
 * Starts a clock at its origin.
 * @behavior Sets the rate and clears the held time and the ticks taken.
 * @invariant Returns MOTECH_ERR_INVALID and leaves the clock unchanged on a null clock or a rate
 * that motech_tick_rate_valid refuses.
 */
[[nodiscard]] int motech_step_clock_init(MoTechStepClock *clock, MoTechTickRate rate);
/**
 * Adds frame time.
 * @behavior Adds the seconds and carries the part below a nanosecond, so no time is lost. One call
 * adds at most 1e9 seconds.
 * @invariant Returns MOTECH_ERR_INVALID on a null clock or seconds that are negative or not finite,
 * and MOTECH_ERR_FULL when the held time would pass its range. A refused call changes nothing.
 */
[[nodiscard]] int motech_step_clock_add(MoTechStepClock *clock, double seconds);
/**
 * Takes the next tick when it is due.
 * @behavior Returns true and counts one tick when the held time reaches its start.
 * @invariant A tick within 1 nanosecond of its start is due, which absorbs float frame times. A
 * tick that starts past the range of the clock is never due. The clock must not be null.
 */
[[nodiscard]] bool motech_step_clock_take(MOTECH_NONNULL(MoTechStepClock *) clock);
/**
 * Drops the time that a capped frame could not run.
 * @behavior Returns true when a tick was still due and sets the held time back to the last tick
 * taken, so the alpha is 0.
 * @invariant Without a due tick it changes nothing and returns false. The clock must not be null.
 */
bool motech_step_clock_drop(MOTECH_NONNULL(MoTechStepClock *) clock);
/**
 * Changes the rate and keeps the alpha.
 * @behavior Starts a new tick origin at the new rate with the same fraction of a tick held.
 * @invariant Returns MOTECH_ERR_INVALID and leaves the clock unchanged on a null clock or an
 * invalid rate.
 */
int motech_step_clock_retime(MoTechStepClock *clock, MoTechTickRate rate);
/**
 * The interpolation alpha.
 * @behavior Returns the fraction of a tick that is held past the last tick taken.
 * @invariant The value is from 0 to 1. Equal calls on equal clocks give equal bits. The clock must
 * not be null.
 */
[[nodiscard]] double motech_step_clock_alpha(MOTECH_NONNULL(const MoTechStepClock *) clock);

#endif

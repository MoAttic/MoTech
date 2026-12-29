#ifndef MOTECH_PICTURE_CLOCK_H
#define MOTECH_PICTURE_CLOCK_H

#include <stdint.h>

#include "motech/safety.h"

/**
 * @module The time of the pictures. A display shows them evenly, but a loop wakes up a little early
 * or late, and a step measured from one wake up to the next moves the world by that error. This
 * clock is locked to the pictures instead. It reads no clock of its own and MUST be fed each wake
 * up once.
 */

/**
 * The state of the clock.
 * @behavior Holds the last wake up, the time not yet given out and the period as the wake ups show
 * it.
 * @invariant All zero is a clock that has seen no picture. A value is a plain copy with no hidden
 * state and only the functions of this header change it.
 */
typedef struct MoTechPictureClock {
    uint64_t last_ns;        /* the wake up before this one */
    uint64_t loose_ns;       /* steps are as measured until this time, 0 while locked */
    double ahead_ns;         /* the measured time less the time given out */
    double nominal_ns;       /* the period the caller named last */
    double locked_ns;        /* the named period, or the measured one of a faster display */
    double period_ns;        /* the period as the wake ups show it */
    uint32_t strikes;        /* rises while the wake ups do not fit the period */
    uint32_t loose_pictures; /* the pictures since the clock let go of the period */
    bool started;
} MoTechPictureClock;

/**
 * The seconds that the next picture stands after the one before it.
 * @behavior Returns a whole number of periods, steered slowly to the measured time, so an early or
 * late wake up moves nothing on the screen. A period of 0 means no fixed rate, and the step is as
 * measured.
 * @invariant The first picture passes 0 seconds and no step is negative. The time given out stays
 * within a few periods of the clock. Wake ups that keep missing the period are followed as measured
 * for a second. A display that proves faster than its name in that second is then locked at its
 * measured period, until the wake ups miss that one too. The clock must not be null.
 */
[[nodiscard]] double motech_picture_clock_step(MOTECH_NONNULL(MoTechPictureClock *) clock,
                                               uint64_t now_ns, double period_ns);
/**
 * The seconds that move a picture off the edge of a tick.
 * @behavior Returns the time to add to the step of a picture whose last alpha was exactly 0 or 1,
 * as after a start or a dropped stall, where the least error runs no tick or two. It returns 0 for
 * any other alpha.
 * @invariant The result is from 0 up to one tick. The tick must be above 0.
 */
[[nodiscard]] double motech_picture_clock_settle(double alpha, double step, double tick);

#endif

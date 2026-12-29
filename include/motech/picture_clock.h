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

/** The wake ups that the clock looks back on. */
#define MOTECH_PICTURE_RUN 33U

/**
 * The state of the clock.
 * @behavior Holds the last wake up, the time not yet given out, the period as the wake ups show it
 * and the last run of even wake ups.
 * @invariant All zero is a clock that has seen no picture. A value is a plain copy with no hidden
 * state and only the functions of this header change it.
 */
typedef struct MoTechPictureClock {
    uint64_t last_ns;        /* the wake up before this one */
    double ahead_ns;         /* the measured time less the time given out */
    double nominal_ns;       /* the period the caller named last */
    double locked_ns;        /* the named period or the one of the run, 0 while not locked */
    double period_ns;        /* the locked period as the wake ups show it */
    double low_ns;           /* the least error of the lock in this run */
    double high_ns;          /* the greatest one */
    uint32_t strikes;        /* rises while the wake ups do not fit the period */
    uint32_t named_pictures; /* the pictures since the caller named the period, up to a full run */
    uint32_t run_newest;     /* the slot of the last wake up of the run */
    uint32_t run_count;      /* the wake ups in the run */
    uint64_t run_ns[MOTECH_PICTURE_RUN]; /* the wake ups of the run, a ring */
    uint32_t run_at[MOTECH_PICTURE_RUN]; /* the number of the picture that each of them shows */
    bool started;
} MoTechPictureClock;

/**
 * The seconds that the next picture stands after the one before it.
 * @behavior Returns a whole number of periods, steered slowly to the measured time, so an early or
 * late wake up moves nothing on the screen. A display that shows another rate than the named one,
 * faster or slower, is followed by its last even wake ups and then locked at its own period. A
 * period of 0 means no fixed rate, and the last even wake ups give every step.
 * @invariant The first picture passes 0 seconds and no step is negative. The time given out stays
 * within a few periods of the clock. Missed pictures are no slower display. A frame that is longer
 * or shorter than the even ones before it, by more than a wake up is early or late, is followed as
 * measured at once while no period is locked. The clock must not be null.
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

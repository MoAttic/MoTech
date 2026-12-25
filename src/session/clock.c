#include "internal.h"

#include <float.h>
#include <math.h>

/**
 * @module The steered clock of a client. Its time MUST NOT fall.
 */

/* The wanted lead of commands in 1/256 ticks, and the error that gives the full correction. */
static constexpr int32_t STEER_LEAD_MIN = (int32_t)MOTECH_TICK_FRACTIONS;
static constexpr int32_t STEER_LEAD_MAX = 2 * (int32_t)MOTECH_TICK_FRACTIONS;
static constexpr int32_t STEER_FULL_ERROR = 2 * (int32_t)MOTECH_TICK_FRACTIONS;
static constexpr double STEER_PER = 1000.0;

double motech_steered_clock_at(MoTechSteeredClock *clock, double base) {
    /* A reading that is not finite changes nothing, so it cannot start or poison the clock. */
    if (!(fabs(base) <= DBL_MAX)) {
        return clock->value;
    }
    if (!clock->started) {
        clock->started = true;
        clock->base = base;
        clock->value = base;
        if (clock->rate <= 0.0) {
            clock->rate = 1.0;
        }
        return clock->value;
    }
    double elapsed = base - clock->base;
    if (elapsed > 0.0) {
        /* Two finite readings can still lie too far apart for a finite time. */
        double value = clock->value + elapsed * clock->rate;
        if (fabs(value) <= DBL_MAX) {
            clock->value = value;
            clock->base = base;
        }
    }
    return clock->value;
}

/** Gives how many 1/256 ticks the commands lack, negative when they come too early. */
static int32_t lead_error(int32_t margin) {
    if (margin < STEER_LEAD_MIN) {
        int32_t floor_margin = STEER_LEAD_MIN - STEER_FULL_ERROR;
        return STEER_LEAD_MIN - (margin < floor_margin ? floor_margin : margin);
    }
    if (margin > STEER_LEAD_MAX) {
        int32_t ceiling = STEER_LEAD_MAX + STEER_FULL_ERROR;
        return STEER_LEAD_MAX - (margin > ceiling ? ceiling : margin);
    }
    return 0;
}

void motech_steered_clock_steer(MoTechSteeredClock *clock, int32_t margin) {
    int32_t error = lead_error(margin);
    double share = (double)error / (double)STEER_FULL_ERROR;
    double most = (double)MOTECH_SESSION_STEER_MAX_PER_1000 / STEER_PER;
    clock->rate = 1.0 + share * most;
}

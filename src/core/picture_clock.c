#include "motech/picture_clock.h"

#include <math.h>

#include "motech/plugin.h"

/* The share of an error that one picture takes into the time and into the period. They settle in
 * about a second with no overshoot, so a wake up 2 ms late moves its picture by less than 0.07 ms.
 */
constexpr double PHASE_SHARE = 1.0 / 32.0;
constexpr double PERIOD_SHARE = PHASE_SHARE * PHASE_SHARE / 4.0;
/* A display is this close to the rate it names. */
constexpr double PERIOD_RANGE = 0.02;
/* An error past this part of a period is a wake up that does not fit. */
constexpr double MISFIT_PART = 1.0 / 3.0;
constexpr uint32_t MISFIT_STRIKES = 4;
constexpr uint32_t STRIKES_MAX = 32;
/* Where a settled picture stands in its tick: near the newest one, and clear of both edges at one,
 * two and four pictures a tick. */
constexpr double SETTLED_ALPHA = 0.875;

constexpr double NS_PER_SECOND = (double)MOTECH_NS_PER_SECOND;

/** Starts to count in the period with nothing held. */
static void lock_period(MoTechPictureClock *clock, double period_ns) {
    clock->locked_ns = period_ns;
    clock->period_ns = period_ns;
    clock->ahead_ns = 0.0;
    clock->strikes = 0;
    clock->loose_ns = 0;
}

/** Takes the period that the caller names. */
static void name_period(MoTechPictureClock *clock, double period_ns) {
    clock->nominal_ns = period_ns;
    lock_period(clock, period_ns);
}

/** Counts a picture of the loose second. Its end locks to the named period, or to the mean of the
 * second on a display that is faster than its name. A slower mean only shows missed pictures. */
static void learn_period(MoTechPictureClock *clock, uint64_t now_ns) {
    clock->loose_pictures++;
    if (now_ns < clock->loose_ns) {
        return;
    }
    const uint64_t start_ns = clock->loose_ns - MOTECH_NS_PER_SECOND;
    const double mean = (double)(now_ns - start_ns) / clock->loose_pictures;
    const bool faster = mean < clock->nominal_ns * (1.0 - PERIOD_RANGE);
    lock_period(clock, faster ? mean : clock->nominal_ns);
}

/** Counts how badly the wake ups fit the period, and lets go of it when they keep missing. */
static bool misfits(MoTechPictureClock *clock, double error, uint64_t now_ns) {
    if (fabs(error) > clock->period_ns * MISFIT_PART) {
        clock->strikes += MISFIT_STRIKES;
    } else if (clock->strikes > 0) {
        clock->strikes--;
    }
    if (clock->strikes < STRIKES_MAX) {
        return false;
    }
    clock->loose_ns = now_ns + MOTECH_NS_PER_SECOND;
    clock->loose_pictures = 0;
    return true;
}

/** The nanoseconds of a picture on a display with a fixed rate. */
static double locked_step(MoTechPictureClock *clock, double measured, uint64_t now_ns) {
    clock->ahead_ns += measured;
    /* A loop that wakes up has shown a picture, so a step is one period at least. */
    const double pictures = fmax(1.0, round(clock->ahead_ns / clock->period_ns));
    const double error = clock->ahead_ns - pictures * clock->period_ns;
    if (misfits(clock, error, now_ns)) {
        return measured;
    }
    const double bounded = fmax(-clock->period_ns, fmin(clock->period_ns, error));
    const double step = pictures * clock->period_ns + bounded * PHASE_SHARE;
    const double low = clock->locked_ns * (1.0 - PERIOD_RANGE);
    const double high = clock->locked_ns * (1.0 + PERIOD_RANGE);
    clock->ahead_ns -= step;
    clock->period_ns = fmax(low, fmin(high, clock->period_ns + bounded * PERIOD_SHARE));
    return step;
}

double motech_picture_clock_step(MoTechPictureClock *clock, uint64_t now_ns, double period_ns) {
    const bool later = clock->started && now_ns > clock->last_ns;
    const double measured = later ? (double)(now_ns - clock->last_ns) : 0.0;
    clock->last_ns = now_ns;
    if (!clock->started) {
        clock->started = true;
        name_period(clock, period_ns);
        return 0.0;
    }
    if (clock->nominal_ns != period_ns) {
        name_period(clock, period_ns);
    }
    if (!(period_ns > 0.0)) {
        return measured / NS_PER_SECOND;
    }
    if (clock->loose_ns > 0) {
        learn_period(clock, now_ns);
        return measured / NS_PER_SECOND;
    }
    return locked_step(clock, measured, now_ns) / NS_PER_SECOND;
}

double motech_picture_clock_settle(double alpha, double step, double tick) {
    if (alpha > 0.0 && alpha < 1.0) {
        return 0.0;
    }
    const double ticks = SETTLED_ALPHA - alpha - step / tick;
    return (ticks - floor(ticks)) * tick;
}

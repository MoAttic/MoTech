#include "motech/picture_clock.h"

#include <math.h>

#include "motech/plugin.h"

/* The share of an error that one picture takes into the time and into the period. They settle in
 * about a second with no overshoot, so a wake up 2 ms late moves its picture by less than 0.07 ms.
 */
constexpr double PHASE_SHARE = 1.0 / 32.0;
constexpr double PERIOD_SHARE = PHASE_SHARE * PHASE_SHARE / 4.0;
/* A locked period moves by this part at most, and so does a loose step that is steered. */
constexpr double PERIOD_RANGE = 0.02;
/* An error past this part of a period is a wake up that does not fit. */
constexpr double MISFIT_PART = 1.0 / 3.0;
constexpr uint32_t MISFIT_STRIKES = 2;
constexpr uint32_t STRIKES_MAX = 24;
/* How early or late a wake up is at most: the lower of a time and a part of the period. Errors that
 * spread over twice that are no late wake ups but another rate. */
constexpr double LATE_NS = 2.25e6;
constexpr double LATE_PART = 0.4;
/* A run this close to the named period, in periods over its whole length, is at that period. */
constexpr double NAMED_PART = 0.3;
/* A wake up this far off the line of its run, in periods, starts a new run. In a settled run so
 * does one past this many times the usual error, but never one within the given part of the limit.
 */
constexpr double MISS_PART = 0.5;
constexpr double MISS_ERRORS = 4.5;
constexpr double MISS_FLOOR = 1.0 / 8.0;
/* The wake ups of a run that show its rate, on a clock whose name was good and on a new one, and
 * those that show its usual error and a change of its rate. */
constexpr uint32_t SHORT_RUN = 5;
constexpr uint32_t FIRST_RUN = 3;
constexpr uint32_t SETTLED_RUN = 8;
/* A run bends when a curve leaves less than this part of the error of a line. Below the error of a
 * tenth of a microsecond, here squared, it is the rounding of the time that bends. */
constexpr double BEND_PART = 1.0 / 1.6;
constexpr double ROUNDING_NS2 = 1e4;
/* A step this close to the measured one is as measured, so an even loop is followed exactly. */
constexpr double EXACT_NS = 5e4;
/* Where a settled picture stands in its tick: near the newest one, and clear of both edges at one,
 * two and four pictures a tick. */
constexpr double SETTLED_ALPHA = 0.875;

constexpr double NS_PER_SECOND = (double)MOTECH_NS_PER_SECOND;

/** A line or a curve through a run of wake ups by least squares. Both axes count from the newest
 * wake up: x in pictures and y in nanoseconds. */
typedef struct RunFit {
    double middle_x;
    double middle_y;
    double slope;  /* the period in the middle of the run */
    double bend;   /* 0 on a line */
    double skew;   /* with spread, what keeps the curve apart from the line */
    double spread; /* the mean square of x around its middle */
    double error;  /* the mean square of what the fit leaves */
} RunFit;

/** Starts a run at a wake up. */
static void start_run(MoTechPictureClock *clock, uint64_t now_ns) {
    clock->run_newest = 0;
    clock->run_count = 1;
    clock->run_ns[0] = now_ns;
    clock->run_at[0] = 0;
    clock->low_ns = clock->ahead_ns;
    clock->high_ns = clock->ahead_ns;
}

/** Adds a wake up to the run, which drops the oldest one when it is full. */
static void add_to_run(MoTechPictureClock *clock, uint64_t now_ns, uint32_t pictures) {
    const uint32_t at = clock->run_at[clock->run_newest] + pictures;
    clock->run_newest = (clock->run_newest + 1) % MOTECH_PICTURE_RUN;
    clock->run_ns[clock->run_newest] = now_ns;
    clock->run_at[clock->run_newest] = at;
    if (clock->run_count < MOTECH_PICTURE_RUN) {
        clock->run_count++;
    }
}

/** The place in the ring of the wake up that came some wake ups before the newest. */
static uint32_t run_slot(const MoTechPictureClock *clock, uint32_t before) {
    return (clock->run_newest + MOTECH_PICTURE_RUN - before) % MOTECH_PICTURE_RUN;
}

/** The pictures from the newest wake up back to the one in a slot, 0 or less. */
static double run_x(const MoTechPictureClock *clock, uint32_t slot) {
    return -(double)(clock->run_at[clock->run_newest] - clock->run_at[slot]);
}

/** The nanoseconds from the newest wake up back to the one in a slot, 0 or less. */
static double run_y(const MoTechPictureClock *clock, uint32_t slot) {
    return -(double)(clock->run_ns[clock->run_newest] - clock->run_ns[slot]);
}

/** Fits the run, which must hold two wake ups at least. It is a curve where that fits far better,
 * as on a display that changes its rate all the time. */
static RunFit fit_run(const MoTechPictureClock *clock) {
    const double count = clock->run_count;
    RunFit fit = {0};
    for (uint32_t i = 0; i < clock->run_count; i++) {
        const uint32_t slot = run_slot(clock, i);
        fit.middle_x += run_x(clock, slot) / count;
        fit.middle_y += run_y(clock, slot) / count;
    }
    double xx = 0.0;
    double xxx = 0.0;
    double xxxx = 0.0;
    double xy = 0.0;
    double xxy = 0.0;
    double yy = 0.0;
    for (uint32_t i = 0; i < clock->run_count; i++) {
        const uint32_t slot = run_slot(clock, i);
        const double x = run_x(clock, slot) - fit.middle_x;
        const double y = run_y(clock, slot) - fit.middle_y;
        xx += x * x;
        xxx += x * x * x;
        xxxx += x * x * x * x;
        xy += x * y;
        xxy += x * x * y;
        yy += y * y;
    }
    fit.slope = xy / xx;
    fit.spread = xx / count;
    fit.error = fmax(0.0, yy - fit.slope * xy) / count;
    if (clock->run_count < SETTLED_RUN || fit.error < ROUNDING_NS2) {
        return fit;
    }
    const double skew = xxx / xx;
    const double along = xxy - skew * xy;
    const double bend = along / (xxxx - skew * xxx - fit.spread * xx);
    const double left = fmax(0.0, fit.error - bend * along / count);
    if (left < fit.error * BEND_PART) {
        fit.skew = skew;
        fit.bend = bend;
        fit.error = left;
    }
    return fit;
}

/** Where the fit has a picture, in nanoseconds after the newest wake up. */
static double fit_at(const RunFit *fit, double pictures) {
    const double x = pictures - fit->middle_x;
    return fit->middle_y + fit->slope * x + fit->bend * (x * x - fit->skew * x - fit->spread);
}

/** How far off the fit a wake up may be. */
static double miss_limit(const MoTechPictureClock *clock, const RunFit *fit, double unit) {
    double limit = unit * MISS_PART;
    if (!(clock->nominal_ns > 0.0)) {
        limit = fmin(limit, LATE_NS); /* a longer frame at no fixed rate is real */
    }
    if (clock->run_count < SETTLED_RUN) {
        return limit;
    }
    return fmin(limit, fmax(limit * MISS_FLOOR, MISS_ERRORS * sqrt(fit->error)));
}

/** Takes a later wake up into the run, or starts a new run with it. Returns the pictures since the
 * wake up before it. */
static double follow_run(MoTechPictureClock *clock, uint64_t now_ns, double measured) {
    const bool locked = clock->locked_ns > 0.0;
    const bool lone = clock->run_count < 2;
    const bool brief = clock->run_count < SHORT_RUN;
    const uint64_t before_ns = clock->run_ns[clock->run_newest];
    const RunFit fit = lone ? (RunFit){.slope = measured} : fit_run(clock);
    const double unit = locked ? clock->period_ns : fit.slope;
    const double since = brief ? measured : measured - fit_at(&fit, 0.0);
    /* A loop that wakes up has shown a picture. A short run knows no period to count in. */
    double pictures = brief && !locked ? 1.0 : fmax(1.0, round(since / unit));
    if (!(pictures < MOTECH_PICTURE_RUN)) {
        start_run(clock, now_ns);
        return pictures;
    }
    const double miss = fabs(measured - fit_at(&fit, pictures));
    if (!lone && miss > miss_limit(clock, &fit, unit)) {
        start_run(clock, before_ns);
        pictures = locked ? pictures : 1.0;
    }
    add_to_run(clock, now_ns, (uint32_t)pictures);
    return pictures;
}

/** Counts in a period from now on. */
static void lock_period(MoTechPictureClock *clock, double period_ns) {
    clock->locked_ns = period_ns;
    clock->period_ns = period_ns;
    clock->low_ns = clock->ahead_ns;
    clock->high_ns = clock->ahead_ns;
    clock->strikes = 0;
}

/** Takes the period that the caller names. */
static void name_period(MoTechPictureClock *clock, double period_ns) {
    clock->nominal_ns = period_ns;
    clock->named_pictures = 0;
    clock->ahead_ns = 0.0;
    lock_period(clock, period_ns);
}

/** The time from the first wake up of the run to its last, less that many periods. */
static double run_drift(const MoTechPictureClock *clock, double period_ns) {
    const uint32_t oldest = run_slot(clock, clock->run_count - 1);
    return run_x(clock, oldest) * period_ns - run_y(clock, oldest);
}

/** Locks to a full run on a line: to the named period, or to that of the run on a display that is
 * faster or slower than its name. */
static void lock_to_run(MoTechPictureClock *clock) {
    if (!(clock->nominal_ns > 0.0) || clock->run_count < MOTECH_PICTURE_RUN) {
        return;
    }
    const RunFit fit = fit_run(clock);
    if (fit.bend != 0.0 || fabs(clock->ahead_ns) > fmin(LATE_NS, fit.slope * LATE_PART)) {
        return;
    }
    const double near = fmin(LATE_NS, clock->nominal_ns * NAMED_PART);
    const bool named = fabs(run_drift(clock, clock->nominal_ns)) <= near;
    lock_period(clock, named ? clock->nominal_ns : fit.slope);
}

/** The nanoseconds of a picture with no lock: what the run has between its last two wake ups. */
static double loose_step(MoTechPictureClock *clock, double measured) {
    double step = measured;
    if (clock->run_count > 1) {
        const RunFit fit = fit_run(clock);
        const double fitted = fit_at(&fit, 0.0) - fit_at(&fit, run_x(clock, run_slot(clock, 1)));
        step = fabs(fitted - measured) < EXACT_NS ? measured : fmax(0.0, fitted);
    }
    clock->ahead_ns += measured - step;
    const double most = step * PERIOD_RANGE;
    const double steer = fmax(-most, fmin(most, clock->ahead_ns * PHASE_SHARE));
    clock->ahead_ns -= steer;
    lock_to_run(clock);
    return step + steer;
}

/** Counts how badly the wake ups fit the period. True when they show another rate: an even run
 * whose errors spread too far, or wake ups that keep missing. */
static bool misfits(MoTechPictureClock *clock, double error) {
    const bool proven = clock->named_pictures >= MOTECH_PICTURE_RUN;
    const double late = fmin(LATE_NS, clock->period_ns * LATE_PART);
    clock->low_ns = fmin(clock->low_ns, error);
    clock->high_ns = fmax(clock->high_ns, error);
    if (fabs(error) > clock->period_ns * MISFIT_PART) {
        clock->strikes += MISFIT_STRIKES;
    } else if (clock->strikes > 0) {
        clock->strikes--;
    }
    const bool even = clock->run_count >= (proven ? SHORT_RUN : FIRST_RUN);
    const bool other_rate = even && clock->high_ns - clock->low_ns > 2.0 * late;
    return other_rate || clock->strikes >= STRIKES_MAX;
}

/** Lets go of the period. A wake up that was counted as more than one picture was counted in the
 * wrong period, so its run starts over. */
static void unlock_period(MoTechPictureClock *clock, uint64_t before_ns) {
    const uint32_t oldest = run_slot(clock, clock->run_count - 1);
    const uint64_t now_ns = clock->run_ns[clock->run_newest];
    const bool counted = run_x(clock, oldest) == 1.0 - clock->run_count;
    clock->locked_ns = 0.0;
    if (clock->named_pictures < MOTECH_PICTURE_RUN) {
        clock->ahead_ns = 0.0; /* the name was wrong from the start, and so is this */
    }
    if (!counted) {
        start_run(clock, before_ns);
        add_to_run(clock, now_ns, 1);
    }
}

/** The nanoseconds of a picture on a display with a fixed rate. */
static double locked_step(MoTechPictureClock *clock, double measured, double followed,
                          uint64_t before_ns) {
    const double ahead = clock->ahead_ns + measured;
    const bool settled = clock->run_count > SETTLED_RUN;
    const double pictures = settled ? followed : fmax(1.0, round(ahead / clock->period_ns));
    const double error = ahead - pictures * clock->period_ns;
    if (misfits(clock, error)) {
        unlock_period(clock, before_ns);
        return loose_step(clock, measured);
    }
    const double bounded = fmax(-clock->period_ns, fmin(clock->period_ns, error));
    const double step = pictures * clock->period_ns + bounded * PHASE_SHARE;
    const double low = clock->locked_ns * (1.0 - PERIOD_RANGE);
    const double high = clock->locked_ns * (1.0 + PERIOD_RANGE);
    clock->ahead_ns = ahead - step;
    clock->period_ns = fmax(low, fmin(high, clock->period_ns + bounded * PERIOD_SHARE));
    return step;
}

double motech_picture_clock_step(MoTechPictureClock *clock, uint64_t now_ns, double period_ns) {
    const uint64_t before_ns = clock->last_ns;
    const bool first = !clock->started;
    const bool later = !first && now_ns > before_ns;
    const double measured = later ? (double)(now_ns - before_ns) : 0.0;
    clock->last_ns = now_ns;
    clock->started = true;
    if (first || clock->nominal_ns != period_ns) {
        name_period(clock, period_ns);
        start_run(clock, first ? now_ns : before_ns);
    }
    if (first) {
        return 0.0;
    }
    double pictures = 1.0;
    if (later) {
        pictures = follow_run(clock, now_ns, measured);
    } else {
        start_run(clock, now_ns);
    }
    if (clock->named_pictures < MOTECH_PICTURE_RUN) {
        clock->named_pictures++;
    }
    const double step = clock->locked_ns > 0.0 ? locked_step(clock, measured, pictures, before_ns)
                                               : loose_step(clock, measured);
    return step / NS_PER_SECOND;
}

double motech_picture_clock_settle(double alpha, double step, double tick) {
    if (alpha > 0.0 && alpha < 1.0) {
        return 0.0;
    }
    const double ticks = SETTLED_ALPHA - alpha - step / tick;
    return (ticks - floor(ticks)) * tick;
}

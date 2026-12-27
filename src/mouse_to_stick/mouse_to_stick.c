#include "motech/mouse_to_stick.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>

/** Absorbs the rounding of a level that stands exactly on a step. */
static constexpr double STEP_SLACK = 1e-9;

/** A profile reduced to the numbers of one tick. */
typedef struct Curve {
    const MoTechStickProfile *profile;
    double full;   /* degrees of one tick at full speed */
    int32_t first; /* lowest level past the dead zone */
    int32_t last;  /* lowest level at full speed */
} Curve;

/** True for a double that is neither infinite nor a NaN. */
static bool finite_double(double value) {
    return fabs(value) <= DBL_MAX;
}

/** True for a finite number above zero. */
static bool positive(double value) {
    return finite_double(value) && value > 0.0;
}

/** True when the dead zone and the cap are in order inside the travel. */
static bool travel_valid(const MoTechStickProfile *profile) {
    bool from = profile->inner_deadzone >= 0.0;
    bool order = profile->inner_deadzone < profile->outer_cap;
    return from && order && profile->outer_cap <= 1.0;
}

/** True when every field of the profile is inside its range. */
static bool profile_valid(const MoTechStickProfile *profile) {
    bool curved = positive(profile->curve_exponent) && positive(profile->max_degrees_per_second);
    bool budget = finite_double(profile->overflow_budget_degrees) &&
                  profile->overflow_budget_degrees >= 0.0;
    bool ticking = profile->tick_rate.ticks > 0 && profile->tick_rate.period_ns > 0;
    bool stepped = travel_valid(profile) && profile->axis_steps > 0;
    bool speeds = curved && budget;
    return speeds && ticking && stepped;
}

/** The degrees one tick turns at a level. */
static double turn_of(const Curve *curve, int32_t level) {
    const MoTechStickProfile *p = curve->profile;
    const double travel = (double)level / (double)p->axis_steps;
    const double used = (travel - p->inner_deadzone) / (p->outer_cap - p->inner_deadzone);
    return curve->full * pow(fmax(0.0, fmin(used, 1.0)), p->curve_exponent);
}

/** The highest level that turns no more than a turn between the first and the full level. */
static int32_t level_below(const Curve *curve, double turn) {
    const MoTechStickProfile *p = curve->profile;
    const double used = pow(turn / curve->full, 1.0 / p->curve_exponent);
    const double travel = p->inner_deadzone + used * (p->outer_cap - p->inner_deadzone);
    const double level = floor(travel * (double)p->axis_steps + STEP_SLACK);
    const double held = fmax((double)curve->first, fmin(level, (double)curve->last));
    return (int32_t)held;
}

/** Takes one tick of one axis out of the waiting turn. */
static int32_t take_axis(const Curve *curve, double *waiting) {
    const double size = fabs(*waiting);
    const int32_t sign = *waiting < 0.0 ? -1 : 1;
    if (size >= curve->full) {
        const double rest = fmin(size - curve->full, curve->profile->overflow_budget_degrees);
        *waiting = (double)sign * rest;
        return sign * curve->last;
    }
    const double least = turn_of(curve, curve->first);
    /* half of the smallest step or less waits, so what a rounding up owes never turns back */
    if (size <= least * 0.5) {
        return 0;
    }
    int32_t level = curve->first;
    if (size >= least) {
        level = level_below(curve, size);
    }
    *waiting -= (double)sign * turn_of(curve, level);
    return sign * level;
}

int motech_mouse_to_stick_add(MoTechMouseStick *state, const MoTechStickSensitivity *sensitivity,
                              double dx, double dy) {
    if (!state || !sensitivity) {
        return MOTECH_ERR_INVALID;
    }
    const double x = state->x_degrees + dx * sensitivity->x_degrees_per_count;
    const double y = state->y_degrees + dy * sensitivity->y_degrees_per_count;
    if (!finite_double(x) || !finite_double(y)) {
        return MOTECH_ERR_INVALID;
    }
    *state = (MoTechMouseStick){x, y};
    return MOTECH_OK;
}

int motech_mouse_to_stick_sample(MoTechMouseStick *state, const MoTechStickProfile *profile,
                                 MoTechStickLevels *out) {
    if (!state || !profile || !out) {
        return MOTECH_ERR_INVALID;
    }
    if (!profile_valid(profile)) {
        return MOTECH_ERR_INVALID;
    }
    const double seconds = (double)profile->tick_rate.period_ns /
                           (double)profile->tick_rate.ticks / (double)MOTECH_NS_PER_SECOND;
    const double steps = (double)profile->axis_steps;
    const double dead = floor(profile->inner_deadzone * steps + STEP_SLACK);
    const double capped = ceil(profile->outer_cap * steps - STEP_SLACK);
    const Curve curve = {
        .profile = profile,
        .full = profile->max_degrees_per_second * seconds,
        .first = (int32_t)dead + 1,
        .last = (int32_t)capped,
    };
    out->x = take_axis(&curve, &state->x_degrees);
    out->y = take_axis(&curve, &state->y_degrees);
    return MOTECH_OK;
}

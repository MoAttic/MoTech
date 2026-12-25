#include "motech/step.h"

#include <float.h>

/* A tick runs when the held time is this close to its start, which absorbs float frame times. */
constexpr uint64_t SLACK_NS = 1;
/* Longest time one call adds. A step cap drops all of it far earlier. */
constexpr double MAX_ADD_SECONDS = 1e9;

/** The start of a tick, in nanoseconds since the tick origin. */
static uint64_t tick_start(const MoTechStepClock *clock, uint64_t step) {
    return motech_tick_rate_time_ns(clock->rate, step);
}

/**
 * True when the held time reaches the start of the next tick. A start past the range of the clock
 * reads as UINT64_MAX, and such a tick is never due, or the slack would make every later one due.
 */
static bool tick_due(const MoTechStepClock *clock) {
    const uint64_t start = tick_start(clock, clock->steps + 1);
    return start != UINT64_MAX && clock->elapsed_ns + SLACK_NS >= start;
}

int motech_step_clock_init(MoTechStepClock *clock, MoTechTickRate rate) {
    if (clock == nullptr || !motech_tick_rate_valid(rate)) {
        return MOTECH_ERR_INVALID;
    }
    *clock = (MoTechStepClock){.rate = rate};
    return MOTECH_OK;
}

int motech_step_clock_add(MoTechStepClock *clock, double seconds) {
    /* a NaN fails the first test and an infinity the second */
    if (clock == nullptr || !(seconds >= 0.0) || seconds > DBL_MAX) {
        return MOTECH_ERR_INVALID;
    }
    double added = seconds > MAX_ADD_SECONDS ? MAX_ADD_SECONDS : seconds;
    double held = added * (double)MOTECH_NS_PER_SECOND + clock->sub_ns;
    uint64_t whole = (uint64_t)held;
    if (whole > UINT64_MAX - SLACK_NS - clock->elapsed_ns) {
        return MOTECH_ERR_FULL;
    }
    clock->elapsed_ns += whole;
    clock->sub_ns = held - (double)whole;
    return MOTECH_OK;
}

bool motech_step_clock_take(MoTechStepClock *clock) {
    if (!tick_due(clock)) {
        return false;
    }
    clock->steps++;
    return true;
}

bool motech_step_clock_drop(MoTechStepClock *clock) {
    if (!tick_due(clock)) {
        return false;
    }
    clock->elapsed_ns = tick_start(clock, clock->steps);
    clock->sub_ns = 0.0;
    return true;
}

int motech_step_clock_retime(MoTechStepClock *clock, MoTechTickRate rate) {
    if (clock == nullptr || !motech_tick_rate_valid(rate)) {
        return MOTECH_ERR_INVALID;
    }
    double alpha = motech_step_clock_alpha(clock);
    clock->rate = rate;
    clock->steps = 0;
    const uint64_t length = tick_start(clock, 1);
    double held = alpha * (double)length;
    clock->elapsed_ns = (uint64_t)held;
    clock->sub_ns = held - (double)clock->elapsed_ns;
    return MOTECH_OK;
}

double motech_step_clock_alpha(const MoTechStepClock *clock) {
    uint64_t start = tick_start(clock, clock->steps);
    if (clock->elapsed_ns < start) {
        return 0.0;
    }
    uint64_t length = tick_start(clock, clock->steps + 1) - start;
    double alpha = ((double)(clock->elapsed_ns - start) + clock->sub_ns) / (double)length;
    return alpha > 1.0 ? 1.0 : alpha;
}

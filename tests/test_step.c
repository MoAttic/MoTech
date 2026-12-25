#include <float.h>

#include "check.h"
#include "matrix.h"
#include "motech/interp.h"
#include "motech/step.h"

/* The fixed step clock at weird rates, its determinism and the picture that interp draws from it.
 */

enum { SECONDS = 2 };

static MoTechTickRate per_second(double hz) {
    return (MoTechTickRate){(uint64_t)hz, MOTECH_NS_PER_SECOND};
}

/* Takes every due tick and returns how many there were. */
static uint64_t take_all(MoTechStepClock *clock) {
    uint64_t taken = 0;
    while (motech_step_clock_take(clock)) {
        taken++;
    }
    return taken;
}

/* The distance of two fractions of a tick, where 1 and 0 meet. */
static double phase_gap(double a, double b) {
    const double gap = fabs(a - b);
    return fmin(gap, 1.0 - gap);
}

/*
 * A point crosses a surface in SECONDS of fixed ticks. Drawn between its last two ticks it sits
 * where the time of the frame says, one tick late. Two clocks fed alike stay bit equal.
 */
static void check_run(double fixed_hz, double render_hz, const MatrixSize *size) {
    MoTechStepClock clock;
    MoTechStepClock twin;
    CHECK_EQ(motech_step_clock_init(&clock, per_second(fixed_hz)), MOTECH_OK);
    CHECK_EQ(motech_step_clock_init(&twin, per_second(fixed_hz)), MOTECH_OK);
    const double total = fixed_hz * (double)SECONDS;
    const MoTechInterpVec2 far = {(float)size->width, (float)size->height};
    const uint32_t frames = (uint32_t)render_hz * SECONDS;
    uint64_t ticks = 0;
    for (uint32_t f = 1; f <= frames; f++) {
        CHECK_EQ(motech_step_clock_add(&clock, 1.0 / render_hz), MOTECH_OK);
        CHECK_EQ(motech_step_clock_add(&twin, 1.0 / render_hz), MOTECH_OK);
        ticks += take_all(&clock);
        (void)take_all(&twin);
        const double alpha = motech_step_clock_alpha(&clock);
        CHECK(alpha == motech_step_clock_alpha(&twin) && clock.steps == twin.steps);
        const double exact = (double)f * fixed_hz / render_hz;
        CHECK(phase_gap(alpha, exact - floor(exact)) < 1e-5);
        if (ticks == 0) {
            continue;
        }
        const float older = (float)((double)(ticks - 1) / total);
        const float newer = (float)((double)ticks / total);
        MoTechInterpVec2 shown = {0, 0};
        CHECK_EQ(motech_interp_vec2((MoTechInterpVec2){older * far.x, older * far.y},
                                    (MoTechInterpVec2){newer * far.x, newer * far.y}, alpha,
                                    &shown),
                 MOTECH_OK);
        CHECK_NEAR(shown.x, (exact - 1.0) / total * wd(far.x), 1e-5 * wd(far.x));
        CHECK_NEAR(shown.y, (exact - 1.0) / total * wd(far.y), 1e-5 * wd(far.y));
    }
    CHECK_EQ(ticks, (uint64_t)fixed_hz * SECONDS);
}

static void test_weird_rates(void) {
    for (size_t i = 0; i < WEIRD_SURFACES; i++) {
        check_run(WEIRD_HZ_LOW, WEIRD_HZ_HIGH, &MATRIX_SIZES[i]);
        check_run(WEIRD_HZ_HIGH, WEIRD_HZ_LOW, &MATRIX_SIZES[i]);
    }
}

/* A capped frame drops its surplus, and a new rate keeps the alpha. */
static void test_drop_and_retime(void) {
    MoTechStepClock clock;
    CHECK_EQ(motech_step_clock_init(&clock, per_second(WEIRD_HZ_LOW)), MOTECH_OK);
    CHECK_EQ(motech_step_clock_add(&clock, 0.5 / WEIRD_HZ_LOW), MOTECH_OK);
    CHECK(!motech_step_clock_drop(&clock));
    CHECK_NEAR(motech_step_clock_alpha(&clock), 0.5, 1e-6);
    CHECK_EQ(motech_step_clock_retime(&clock, per_second(WEIRD_HZ_HIGH)), MOTECH_OK);
    CHECK_NEAR(motech_step_clock_alpha(&clock), 0.5, 1e-6);
    CHECK_EQ(motech_step_clock_add(&clock, 1.0e30), MOTECH_OK); /* one call adds 1e9 s at most */
    CHECK(motech_step_clock_take(&clock));
    CHECK(motech_step_clock_drop(&clock));
    CHECK_EQ(motech_step_clock_alpha(&clock), 0.0);
    CHECK(!motech_step_clock_take(&clock));
}

static void test_refusals(void) {
    MoTechStepClock clock;
    const MoTechTickRate none = {0, 0};
    CHECK_EQ(motech_step_clock_init(&clock, per_second(WEIRD_HZ_LOW)), MOTECH_OK);
    CHECK_EQ(motech_step_clock_init(nullptr, per_second(WEIRD_HZ_LOW)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_step_clock_init(&clock, none), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_step_clock_retime(&clock, none), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_step_clock_retime(nullptr, none), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_step_clock_add(nullptr, 0.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_step_clock_add(&clock, -1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_step_clock_add(&clock, (double)NAN), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_step_clock_add(&clock, (double)INFINITY), MOTECH_ERR_INVALID);
    CHECK(clock.elapsed_ns == 0 && clock.rate.ticks == (uint64_t)WEIRD_HZ_LOW);
    /* a negative zero and the smallest subnormal are times too, and neither makes a tick due */
    CHECK_EQ(motech_step_clock_add(&clock, -0.0), MOTECH_OK);
    CHECK_EQ(motech_step_clock_add(&clock, DBL_TRUE_MIN), MOTECH_OK);
    CHECK(!motech_step_clock_take(&clock));
    CHECK(clock.elapsed_ns == 0 && motech_step_clock_alpha(&clock) >= 0.0);
    /* a caller that never takes a tick is refused at the end of the range, never wrapped */
    int status = MOTECH_OK;
    for (int i = 0; status == MOTECH_OK && i < 32; i++) {
        status = motech_step_clock_add(&clock, 1.0e9);
    }
    CHECK_EQ(status, MOTECH_ERR_FULL);
}

/* A tick is due 1 ns before its start and no earlier. */
static void check_due_edge(double hz) {
    MoTechStepClock clock;
    CHECK_EQ(motech_step_clock_init(&clock, per_second(hz)), MOTECH_OK);
    const uint64_t start = motech_tick_rate_time_ns(per_second(hz), 1);
    clock.elapsed_ns = start - 2;
    CHECK(!motech_step_clock_take(&clock));
    clock.elapsed_ns = start - 1;
    CHECK(motech_step_clock_take(&clock));
    CHECK(!motech_step_clock_take(&clock));
    CHECK_EQ(motech_step_clock_alpha(&clock), 0.0);
}

/* A tick that starts past the range of the clock is never due, however full the clock is. */
static void check_end_of_range(double hz) {
    MoTechStepClock clock;
    CHECK_EQ(motech_step_clock_init(&clock, per_second(hz)), MOTECH_OK);
    clock.steps = UINT64_MAX / 2;
    clock.elapsed_ns = UINT64_MAX - 1;
    CHECK(!motech_step_clock_take(&clock));
    CHECK(!motech_step_clock_drop(&clock));
    CHECK(clock.steps == UINT64_MAX / 2 && clock.elapsed_ns == UINT64_MAX - 1);
    CHECK_EQ(motech_step_clock_alpha(&clock), 0.0);
    CHECK_EQ(motech_step_clock_add(&clock, 1.0), MOTECH_ERR_FULL);
}

int main(void) {
    test_begin();
    check_due_edge(WEIRD_HZ_LOW);
    check_due_edge(WEIRD_HZ_HIGH);
    check_end_of_range(WEIRD_HZ_LOW);
    check_end_of_range(WEIRD_HZ_HIGH);
    test_weird_rates();
    test_drop_and_retime();
    test_refusals();
    return test_finish();
}

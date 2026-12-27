#include <float.h>

#include "check.h"
#include "motech/mouse_to_stick.h"

static constexpr double DEADZONE = 0.24;
static constexpr double CAP = 0.95;
static constexpr double SPEED = 240.0;
static constexpr int32_t STEPS = 127;

static MoTechStickProfile profile_of(double exponent, uint64_t tick_hz, double budget) {
    return (MoTechStickProfile){.inner_deadzone = DEADZONE,
                                .outer_cap = CAP,
                                .curve_exponent = exponent,
                                .max_degrees_per_second = SPEED,
                                .overflow_budget_degrees = budget,
                                .tick_rate = {tick_hz, MOTECH_NS_PER_SECOND},
                                .axis_steps = STEPS};
}

/* What the game under test turns in one tick for a stick level. */
static double game_turn(const MoTechStickProfile *p, int32_t level) {
    const double travel = fabs((double)level) / (double)p->axis_steps;
    double used = (travel - p->inner_deadzone) / (p->outer_cap - p->inner_deadzone);
    used = fmax(0.0, fmin(used, 1.0));
    const double turn = p->max_degrees_per_second / (double)p->tick_rate.ticks *
                        pow(used, p->curve_exponent);
    return level < 0 ? -turn : turn;
}

/* The widest gap between two levels, at the top of a curve of exponent 1 or more. */
static double widest_gap(const MoTechStickProfile *p) {
    return p->curve_exponent * p->max_degrees_per_second / (double)p->tick_rate.ticks /
           ((p->outer_cap - p->inner_deadzone) * (double)p->axis_steps);
}

/* One second of slow counts from a mouse at its own rate: the game turns what the mouse asked,
 * in one direction, on each axis. */
static void run_slow(double exponent, int picture_hz, double per_count) {
    const MoTechStickProfile p = profile_of(exponent, 60, 0.0);
    const MoTechStickSensitivity sense = {per_count, -per_count};
    MoTechMouseStick state = {0};
    double turned_x = 0.0;
    double turned_y = 0.0;
    int ticks = 0;
    for (int frame = 0; frame < picture_hz; frame++) {
        CHECK_EQ(motech_mouse_to_stick_add(&state, &sense, 1.0, 1.0), MOTECH_OK);
        while (ticks < (frame + 1) * 60 / picture_hz) {
            MoTechStickLevels out;
            CHECK_EQ(motech_mouse_to_stick_sample(&state, &p, &out), MOTECH_OK);
            CHECK(out.x >= 0);
            CHECK(out.y <= 0);
            CHECK(out.x == 0 || out.x > (int32_t)(DEADZONE * STEPS));
            turned_x += game_turn(&p, out.x);
            turned_y += game_turn(&p, out.y);
            ticks++;
        }
    }
    CHECK_NEAR(turned_x + state.x_degrees, (double)picture_hz * per_count, 1e-9);
    CHECK(fabs(state.x_degrees) <= widest_gap(&p));
    CHECK_NEAR(turned_y, -turned_x, 1e-9);
}

static void test_slow(void) {
    static const int pictures[] = {60, 144, 240};
    static const double exponents[] = {1.0, 2.0};
    for (size_t i = 0; i < sizeof pictures / sizeof pictures[0]; i++) {
        for (size_t e = 0; e < sizeof exponents / sizeof exponents[0]; e++) {
            run_slow(exponents[e], pictures[i], 0.022);
            run_slow(exponents[e], pictures[i], 0.3);
        }
    }
}

/* One count gives a level past the dead zone on the next tick, and a still mouse gives no turn
 * back. */
static void test_one_count(void) {
    const MoTechStickProfile p = profile_of(1.0, 60, 0.0);
    const MoTechStickSensitivity sense = {0.022, 0.022};
    MoTechMouseStick state = {0};
    MoTechStickLevels out;
    CHECK_EQ(motech_mouse_to_stick_add(&state, &sense, -1.0, 0.0), MOTECH_OK);
    CHECK_EQ(motech_mouse_to_stick_sample(&state, &p, &out), MOTECH_OK);
    CHECK(out.x < -(int32_t)(DEADZONE * STEPS));
    CHECK(game_turn(&p, out.x) < 0.0);
    CHECK_EQ(out.y, 0);
    for (int tick = 0; tick < 120; tick++) {
        CHECK_EQ(motech_mouse_to_stick_sample(&state, &p, &out), MOTECH_OK);
        CHECK(out.x <= 0);
    }
}

/* A flick turns at full speed and carries at most the budget. */
static void test_overflow(void) {
    static const double budgets[] = {0.0, 10.0, 1000.0};
    for (size_t i = 0; i < sizeof budgets / sizeof budgets[0]; i++) {
        const MoTechStickProfile p = profile_of(2.0, 30, budgets[i]);
        const MoTechStickSensitivity sense = {1.0, 1.0};
        const double full = SPEED / 30.0;
        MoTechMouseStick state = {0};
        MoTechStickLevels out;
        double turned = 0.0;
        CHECK_EQ(motech_mouse_to_stick_add(&state, &sense, 100.0, 0.0), MOTECH_OK);
        for (int tick = 0; tick < 300; tick++) {
            CHECK_EQ(motech_mouse_to_stick_sample(&state, &p, &out), MOTECH_OK);
            CHECK(out.x >= 0 && out.x <= STEPS);
            turned += game_turn(&p, out.x);
        }
        CHECK_NEAR(turned, fmin(100.0, full + budgets[i]), widest_gap(&p));
    }
}

static void test_refusals(void) {
    const MoTechStickProfile good = profile_of(1.0, 60, 0.0);
    const MoTechStickSensitivity sense = {1.0, 1.0};
    MoTechStickProfile bad[8];
    for (size_t i = 0; i < 8; i++) {
        bad[i] = good;
    }
    bad[0].inner_deadzone = -0.1;
    bad[1].outer_cap = DEADZONE;
    bad[2].outer_cap = 1.5;
    bad[3].curve_exponent = 0.0;
    bad[4].max_degrees_per_second = (double)NAN;
    bad[5].overflow_budget_degrees = -1.0;
    bad[6].tick_rate.ticks = 0;
    bad[7].axis_steps = 0;
    MoTechMouseStick state = {5.0, 5.0};
    MoTechStickLevels out = {7, 7};
    for (size_t i = 0; i < 8; i++) {
        CHECK_EQ(motech_mouse_to_stick_sample(&state, &bad[i], &out), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_mouse_to_stick_sample(&state, nullptr, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_mouse_to_stick_add(&state, &sense, (double)INFINITY, 0.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_mouse_to_stick_add(&state, nullptr, 1.0, 0.0), MOTECH_ERR_INVALID);
    CHECK_EQ(state.x_degrees, 5.0);
    CHECK_EQ(out.x, 7);
}

int main(void) {
    test_begin();
    test_slow();
    test_one_count();
    test_overflow();
    test_refusals();
    return test_finish();
}

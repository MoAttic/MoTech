#include "check.h"
#include "motech/picture_clock.h"

/* Even steps from uneven wake ups at usual and weird rates, a display off its named rate, a missed
 * refresh, a stall, a rate that is wrong and pictures at no fixed rate. */

constexpr double START = 5.0;
constexpr double PERIOD = 1.0 / 60.0;
constexpr double NS = 1e9;

static uint32_t seed;

/* An even spread from -1 to 1 that is the same in every run. */
static double noise(void) {
    seed = seed * 1664525u + 1013904223u;
    return (double)(seed >> 8u) / 8388607.5 - 1.0;
}

static uint64_t at(double seconds) {
    return (uint64_t)llround((START + seconds) * NS);
}

/* Shows pictures at one rate under the name of another and returns the worst step after six
 * seconds, as a part of a period. */
static double worst_step(double hz, double named_hz, double wake_error) {
    MoTechPictureClock clock = {0};
    const double period = 1.0 / hz;
    const int pictures = (int)(hz * 12.0);
    double worst = 0.0;
    double given = 0.0;
    bool kept = true;
    seed = 7;
    for (int i = 0; i <= pictures; i++) {
        const double shown = i * period;
        const uint64_t now = at(shown + wake_error * noise());
        const double step = motech_picture_clock_step(&clock, now, NS / named_hz);
        given += step;
        kept = kept && step >= 0.0 && fabs(given - shown) < 0.05;
        if (i > pictures / 2) {
            worst = fmax(worst, fabs(step / period - 1.0));
        }
    }
    CHECK(kept);
    return worst;
}

static void test_even_steps(void) {
    static const double rates[] = {24.0, 37.0, 59.94, 60.0, 120.0, 144.0, 240.0, 984.0};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        const double hz = rates[i];
        const double error = fmin(0.002, 0.25 / hz);
        CHECK(worst_step(hz, hz, 0.0) < 1e-6);
        CHECK(worst_step(hz, hz, error) < 0.06 * error * hz + 1e-4);
        CHECK(worst_step(hz, hz * 1.001, 0.0) < 1e-3); /* a display slower than its name */
    }
}

static void test_missed_refresh_and_stall(void) {
    MoTechPictureClock clock = {0};
    CHECK_NEAR(motech_picture_clock_step(&clock, at(0.0), NS * PERIOD), 0.0, 0.0);
    double last = 0.0;
    for (int i = 1; i < 100; i++) {
        last = motech_picture_clock_step(&clock, at(i * PERIOD), NS * PERIOD);
    }
    CHECK_NEAR(last, PERIOD, 1e-6);
    last = motech_picture_clock_step(&clock, at(101.0 * PERIOD + 0.003), NS * PERIOD);
    CHECK_NEAR(last, 2.0 * PERIOD, 2e-4);
    last = motech_picture_clock_step(&clock, at(102.0 * PERIOD + 1.0), NS * PERIOD);
    CHECK_NEAR(last, PERIOD + 1.0, 2e-4);
}

/* A display at twice the rate it names never runs the game twice as fast. */
static void test_wrong_rate(void) {
    MoTechPictureClock clock = {0};
    double given = 0.0;
    for (int i = 0; i <= 1200; i++) {
        given += motech_picture_clock_step(&clock, at(i * PERIOD * 0.5), NS * PERIOD);
    }
    CHECK_NEAR(given, 600.0 * PERIOD, 0.6);
}

static void test_no_fixed_rate(void) {
    MoTechPictureClock clock = {0};
    CHECK_NEAR(motech_picture_clock_step(&clock, at(0.0), 0.0), 0.0, 0.0);
    CHECK_NEAR(motech_picture_clock_step(&clock, at(0.0123), 0.0), 0.0123, 1e-9);
    CHECK_NEAR(motech_picture_clock_step(&clock, at(0.01), 0.0), 0.0, 0.0); /* it went back */
}

static void test_settle(void) {
    CHECK_NEAR(motech_picture_clock_settle(0.4, PERIOD, PERIOD), 0.0, 0.0);
    CHECK_NEAR(motech_picture_clock_settle(0.0, PERIOD, PERIOD), 0.875 * PERIOD, 1e-12);
    CHECK_NEAR(motech_picture_clock_settle(1.0, PERIOD, PERIOD), 0.875 * PERIOD, 1e-12);
    CHECK_NEAR(motech_picture_clock_settle(0.0, 0.4 * PERIOD, PERIOD), 0.475 * PERIOD, 1e-12);
}

int main(void) {
    test_begin();
    test_even_steps();
    test_missed_refresh_and_stall();
    test_wrong_rate();
    test_no_fixed_rate();
    test_settle();
    return test_finish();
}

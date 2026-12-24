#include "session/internal.h"

#include "check.h"

static void zeroed_clock_runs_at_base_rate(void) {
    MoTechSteeredClock clock = {0};
    CHECK_NEAR(motech_steered_clock_at(&clock, 10.0), 10.0, 1e-9);
    CHECK_NEAR(motech_steered_clock_at(&clock, 11.0), 11.0, 1e-9);
}

/* Commands aim to arrive 1 to 2 ticks early, and the rate moves at most 20 per 1000. */
static void steering_is_limited(void) {
    MoTechSteeredClock clock = {0};
    (void)motech_steered_clock_at(&clock, 0.0);
    motech_steered_clock_steer(&clock, 384);
    CHECK_NEAR(clock.rate, 1.0, 1e-9);
    motech_steered_clock_steer(&clock, 0);
    CHECK_NEAR(clock.rate, 1.01, 1e-9);
    motech_steered_clock_steer(&clock, -100000);
    CHECK_NEAR(clock.rate, 1.02, 1e-9);
    motech_steered_clock_steer(&clock, 100000);
    CHECK_NEAR(clock.rate, 0.98, 1e-9);
}

static void time_never_falls(void) {
    MoTechSteeredClock clock = {0};
    (void)motech_steered_clock_at(&clock, 5.0);
    motech_steered_clock_steer(&clock, -100000);
    double fast = motech_steered_clock_at(&clock, 15.0);
    CHECK_NEAR(fast, 15.2, 1e-9);
    CHECK_NEAR(motech_steered_clock_at(&clock, 14.0), fast, 1e-9);
    motech_steered_clock_steer(&clock, 100000);
    CHECK(motech_steered_clock_at(&clock, 16.0) > fast);
}

static void match_digest_reduces_the_rate(void) {
    MoTechMatchRules rules = {.tick_rate = {60, 1000000000ull}, .tier = MOTECH_SIM_TIER_LOCKSTEP};
    uint8_t first[MOTECH_SESSION_DIGEST_BYTES];
    uint8_t second[MOTECH_SESSION_DIGEST_BYTES];
    motech_match_digest(&rules, nullptr, first);
    rules.tick_rate = (MoTechTickRate){120, 2000000000ull};
    motech_match_digest(&rules, nullptr, second);
    CHECK(memcmp(first, second, sizeof(first)) == 0);
    rules.tier = MOTECH_SIM_TIER_ROLLBACK;
    motech_match_digest(&rules, nullptr, second);
    CHECK(memcmp(first, second, sizeof(first)) != 0);
    rules.tier = MOTECH_SIM_TIER_LOCKSTEP;
    rules.title_digest[0] = 1;
    motech_match_digest(&rules, nullptr, second);
    CHECK(memcmp(first, second, sizeof(first)) != 0);
}

int main(void) {
    test_begin();
    zeroed_clock_runs_at_base_rate();
    steering_is_limited();
    time_never_falls();
    match_digest_reduces_the_rate();
    return test_finish();
}

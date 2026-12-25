#include "session/internal.h"

#include <float.h>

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

/* The extreme margins of the wire steer no harder than the limit. */
static void steering_takes_extreme_margins(void) {
    MoTechSteeredClock clock = {0};
    (void)motech_steered_clock_at(&clock, 0.0);
    motech_steered_clock_steer(&clock, INT32_MIN);
    CHECK_NEAR(clock.rate, 1.02, 1e-9);
    motech_steered_clock_steer(&clock, INT32_MAX);
    CHECK_NEAR(clock.rate, 0.98, 1e-9);
}

/* Two spellings of 984 Hz and of 37 Hz agree, and the two rates never do. */
static void match_digest_tells_rates_apart(void) {
    MoTechMatchRules rules = {.tier = MOTECH_SIM_TIER_PREDICT};
    uint8_t digest[4][MOTECH_SESSION_DIGEST_BYTES];
    const MoTechTickRate rates[4] = {{984, MOTECH_NS_PER_SECOND},
                                     {123, 125000000},
                                     {37, MOTECH_NS_PER_SECOND},
                                     {74, 2 * MOTECH_NS_PER_SECOND}};
    for (int i = 0; i < 4; i++) {
        rules.tick_rate = rates[i];
        motech_match_digest(&rules, nullptr, digest[i]);
    }
    CHECK(memcmp(digest[0], digest[1], sizeof(digest[0])) == 0);
    CHECK(memcmp(digest[2], digest[3], sizeof(digest[0])) == 0);
    CHECK(memcmp(digest[0], digest[2], sizeof(digest[0])) != 0);
}

/* A first reading that is not finite does not start the clock, and a later one moves nothing. */
static void wild_base_adds_nothing(void) {
    static const double rates[] = {37.0, 984.0};
    const double wild[] = {(double)NAN, (double)INFINITY, -(double)INFINITY};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        const double tick = 1.0 / rates[i];
        for (size_t j = 0; j < sizeof(wild) / sizeof(wild[0]); j++) {
            MoTechSteeredClock clock = {0};
            CHECK_NEAR(motech_steered_clock_at(&clock, wild[j]), 0.0, 0);
            CHECK(!clock.started);
            CHECK_NEAR(motech_steered_clock_at(&clock, tick), tick, 0);
            CHECK_NEAR(motech_steered_clock_at(&clock, wild[j]), tick, 0);
            CHECK_NEAR(motech_steered_clock_at(&clock, 2.0 * tick), 2.0 * tick, 1e-12);
        }
    }
}

/* A step too long for a finite time is refused, and the clock runs on from before it. */
static void overlong_step_adds_nothing(void) {
    MoTechSteeredClock clock = {0};
    (void)motech_steered_clock_at(&clock, -DBL_MAX);
    CHECK(motech_steered_clock_at(&clock, DBL_MAX) == -DBL_MAX);
    CHECK_NEAR(motech_steered_clock_at(&clock, 0.0), 0.0, 0);
}

/* The wanted lead runs from one tick to two, and one fraction outside it already steers. */
static void steering_starts_one_fraction_outside_the_lead(void) {
    constexpr int32_t tick = (int32_t)MOTECH_TICK_FRACTIONS;
    const double least = (double)MOTECH_SESSION_STEER_MAX_PER_1000 / 1000.0 / (2.0 * tick);
    MoTechSteeredClock clock = {0};
    motech_steered_clock_steer(&clock, tick);
    CHECK_NEAR(clock.rate, 1.0, 0);
    motech_steered_clock_steer(&clock, 2 * tick);
    CHECK_NEAR(clock.rate, 1.0, 0);
    motech_steered_clock_steer(&clock, tick - 1);
    CHECK_NEAR(clock.rate, 1.0 + least, 1e-15);
    motech_steered_clock_steer(&clock, 2 * tick + 1);
    CHECK_NEAR(clock.rate, 1.0 - least, 1e-15);
}

/* A rate steered before the first reading stays, and no time passes between equal readings. */
static void early_rate_is_kept(void) {
    MoTechSteeredClock clock = {0};
    motech_steered_clock_steer(&clock, INT32_MIN);
    CHECK_NEAR(motech_steered_clock_at(&clock, -0.0), 0.0, 0);
    CHECK(clock.started);
    CHECK_NEAR(motech_steered_clock_at(&clock, DBL_TRUE_MIN), 0.0, DBL_MIN);
    CHECK_NEAR(motech_steered_clock_at(&clock, 1.0), 1.02, 1e-12);
    CHECK_NEAR(motech_steered_clock_at(&clock, 1.0), 1.02, 1e-12);
}

/* A rate of nothing or of the largest integers still has a digest, and every byte counts. */
static void match_digest_takes_hostile_rates(void) {
    MoTechMatchRules rules = {.tier = MOTECH_SIM_TIER_LOCKSTEP};
    uint8_t none[MOTECH_SESSION_DIGEST_BYTES];
    uint8_t most[MOTECH_SESSION_DIGEST_BYTES];
    uint8_t one[MOTECH_SESSION_DIGEST_BYTES];
    motech_match_digest(&rules, nullptr, none);
    rules.tick_rate = (MoTechTickRate){UINT64_MAX, UINT64_MAX};
    motech_match_digest(&rules, nullptr, most);
    rules.tick_rate = (MoTechTickRate){1, 1};
    motech_match_digest(&rules, nullptr, one);
    CHECK(memcmp(most, one, sizeof(one)) == 0);
    CHECK(memcmp(none, one, sizeof(one)) != 0);
    rules.title_digest[MOTECH_SESSION_DIGEST_BYTES - 1] = 1;
    motech_match_digest(&rules, nullptr, most);
    CHECK(memcmp(most, one, sizeof(one)) != 0);
}

/* At 1, 37 and 984 Hz a run of extreme margins stays inside 2 percent and never falls. */
static void steering_holds_at_weird_rates(void) {
    static const double rates[] = {1.0, 37.0, 984.0};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        MoTechSteeredClock clock = {0};
        double last = motech_steered_clock_at(&clock, 0.0);
        for (int frame = 1; frame <= 64; frame++) {
            motech_steered_clock_steer(&clock, frame % 2 == 0 ? INT32_MIN : INT32_MAX);
            const double now = motech_steered_clock_at(&clock, (double)frame / rates[i]);
            CHECK(now - last >= 0.98 / rates[i] - 1e-12);
            CHECK(now - last <= 1.02 / rates[i] + 1e-12);
            last = now;
        }
    }
}

int main(void) {
    test_begin();
    steering_takes_extreme_margins();
    match_digest_tells_rates_apart();
    zeroed_clock_runs_at_base_rate();
    steering_is_limited();
    time_never_falls();
    wild_base_adds_nothing();
    overlong_step_adds_nothing();
    steering_holds_at_weird_rates();
    steering_starts_one_fraction_outside_the_lead();
    early_rate_is_kept();
    match_digest_takes_hostile_rates();
    match_digest_reduces_the_rate();
    return test_finish();
}

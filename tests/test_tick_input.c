#include "check.h"
#include "motech/tick_input.h"

/* The clock is mocked: a pulse and the tick boundaries are numbers, so no test waits. */

static constexpr uint64_t MS = 1000000;
static constexpr MoTechTickRate RATE_30 = {30, MOTECH_NS_PER_SECOND};
static const uint64_t HERTZ[] = {30, 60, 120, 240};

/** One press of one button: down at `down_ns`, up at `up_ns`. */
typedef struct Pulse {
    uint64_t down_ns;
    uint64_t up_ns;
} Pulse;

/** Plays one pulse against the ticks of a rate and checks every snapshot. */
static void play(MoTechTickRate rate, Pulse pulse) {
    MoTechTickAccumulator *acc = motech_tick_input_create();
    CHECK(acc != nullptr);
    const uint64_t down_tick = motech_tick_rate_tick_at(rate, pulse.down_ns);
    const uint64_t up_tick = motech_tick_rate_tick_at(rate, pulse.up_ns);
    for (uint64_t tick = 0; tick <= up_tick + 1; tick++) {
        if (tick == down_tick) {
            CHECK_EQ(motech_tick_input_record(acc, 3, true), MOTECH_OK);
        }
        if (tick == up_tick) {
            CHECK_EQ(motech_tick_input_record(acc, 3, false), MOTECH_OK);
        }
        MoTechTickInput input;
        CHECK_EQ(motech_tick_input_commit(acc, rate, &input), MOTECH_OK);
        const bool held = tick >= down_tick && tick < up_tick;
        CHECK_EQ(input.tick, tick);
        CHECK_EQ(input.pressed_in_window, tick == down_tick ? 8U : 0U);
        CHECK_EQ(input.released_in_window, tick == up_tick ? 8U : 0U);
        CHECK_EQ(input.held_now, held ? 8U : 0U);
        CHECK_EQ(input.active_in_window, held || tick == down_tick ? 8U : 0U);
    }
    motech_tick_input_destroy(acc);
}

/* Clicks of 8 and 16 ms inside one 33.3 ms tick and across its end, then the same at every rate. */
static void test_brief_clicks(void) {
    const uint64_t starts[] = {1 * MS, 12 * MS, 30 * MS, 40 * MS};
    const uint64_t lengths[] = {8 * MS, 16 * MS};
    for (size_t r = 0; r < sizeof HERTZ / sizeof HERTZ[0]; r++) {
        const MoTechTickRate rate = {HERTZ[r], MOTECH_NS_PER_SECOND};
        for (size_t s = 0; s < sizeof starts / sizeof starts[0]; s++) {
            for (size_t l = 0; l < sizeof lengths / sizeof lengths[0]; l++) {
                play(rate, (Pulse){starts[s], starts[s] + lengths[l]});
            }
        }
    }
}

static MoTechTickInput commit(MoTechTickAccumulator *acc, MoTechTickRate rate) {
    MoTechTickInput input = {0};
    CHECK_EQ(motech_tick_input_commit(acc, rate, &input), MOTECH_OK);
    return input;
}

/* Polls of an unchanged level add no edge, and a release and press keep both in one window. */
static void test_levels(void) {
    MoTechTickAccumulator *acc = motech_tick_input_create();
    CHECK(acc != nullptr);
    CHECK_EQ(motech_tick_input_record(acc, 63, true), MOTECH_OK);
    CHECK_EQ(commit(acc, RATE_30).pressed_in_window, UINT64_C(1) << 63);
    CHECK_EQ(motech_tick_input_record(acc, 63, true), MOTECH_OK);
    MoTechTickInput input = commit(acc, RATE_30);
    CHECK_EQ(input.pressed_in_window, 0U);
    CHECK_EQ(input.held_now, UINT64_C(1) << 63);
    CHECK_EQ(motech_tick_input_record(acc, 63, false), MOTECH_OK);
    CHECK_EQ(motech_tick_input_record(acc, 63, true), MOTECH_OK);
    input = commit(acc, RATE_30);
    CHECK_EQ(input.pressed_in_window, UINT64_C(1) << 63);
    CHECK_EQ(input.released_in_window, UINT64_C(1) << 63);
    CHECK_EQ(input.held_now, UINT64_C(1) << 63);
    motech_tick_input_destroy(acc);
}

/* fixed_dt follows the rate of each commit and the tick number counts on. */
static void test_rates(void) {
    MoTechTickAccumulator *acc = motech_tick_input_create();
    CHECK(acc != nullptr);
    for (size_t r = 0; r < sizeof HERTZ / sizeof HERTZ[0]; r++) {
        const MoTechTickInput input =
            commit(acc, (MoTechTickRate){HERTZ[r], MOTECH_NS_PER_SECOND});
        CHECK_EQ(input.tick, r);
        CHECK(input.fixed_dt == 1.0 / (double)HERTZ[r]);
    }
    motech_tick_input_destroy(acc);
}

/* A full ring refuses the edge and keeps the level, so the same call works after a commit. */
static void test_full(void) {
    MoTechTickAccumulator *acc = motech_tick_input_create();
    CHECK(acc != nullptr);
    for (uint32_t i = 0; i < MOTECH_TICK_EDGES_MAX; i++) {
        CHECK_EQ(motech_tick_input_record(acc, 0, i % 2 == 0), MOTECH_OK);
    }
    CHECK_EQ(motech_tick_input_record(acc, 0, true), MOTECH_ERR_FULL);
    CHECK_EQ(commit(acc, RATE_30).held_now, 0U);
    CHECK_EQ(motech_tick_input_record(acc, 0, true), MOTECH_OK);
    CHECK_EQ(commit(acc, RATE_30).pressed_in_window, 1U);
    motech_tick_input_destroy(acc);
}

static void test_refusals(void) {
    MoTechTickAccumulator *acc = motech_tick_input_create();
    CHECK(acc != nullptr);
    MoTechTickInput input = {.tick = 7};
    CHECK_EQ(motech_tick_input_record(nullptr, 0, true), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_tick_input_record(acc, MOTECH_TICK_BUTTONS_MAX, true), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_tick_input_commit(nullptr, RATE_30, &input), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_tick_input_commit(acc, RATE_30, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_tick_input_commit(acc, (MoTechTickRate){0, 0}, &input), MOTECH_ERR_INVALID);
    CHECK_EQ(input.tick, 7U);
    CHECK_EQ(commit(acc, RATE_30).tick, 0U);
    motech_tick_input_destroy(acc);
    motech_tick_input_destroy(nullptr);
}

int main(void) {
    test_begin();
    test_brief_clicks();
    test_levels();
    test_rates();
    test_full();
    test_refusals();
    return test_finish();
}

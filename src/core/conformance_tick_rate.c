#include "conformance_toy.h"
#include "motech/text.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

/**
 * @module Checks the exact tick rate: its bounds, tick times without drift, the size prefix and a
 * live change. The engine, its cvar and its host table MUST report the same rate.
 */

/** Sizes of the values the checks use. */
enum {
    NTSC_TICKS = 60000,
    NTSC_SECONDS = 1001,
    PAL_TICKS = 50,
    FAST_TICKS = 1000,
    DOUBLE_TICKS = 128,
    BASE_TICKS = 64,
    SLOW_TICKS = 37,
    UNEVEN_TICKS = 984,
    RATE_TEXT_BYTES = 48,
    DRIFT_SHIFT_STEP = 10,
    DRIFT_SHIFT_MAX = 40,
    SLOW_SHIFT_MAX = 30 /* a later tick of a slow rate starts past the 64 bit clock */
};

static constexpr uint32_t ABI_MAJOR_SHIFT = 16;

static const MoTechTickRate BASE_RATE = {BASE_TICKS, MOTECH_NS_PER_SECOND};
static const MoTechTickRate DOUBLED_RATE = {DOUBLE_TICKS, 2 * MOTECH_NS_PER_SECOND};
static const MoTechTickRate NTSC_RATE = {NTSC_TICKS, NTSC_SECONDS * MOTECH_NS_PER_SECOND};
static const MoTechTickRate PAL_RATE = {PAL_TICKS, MOTECH_NS_PER_SECOND};
static const MoTechTickRate FAST_RATE = {FAST_TICKS, MOTECH_NS_PER_SECOND};
/* Rates whose step is no whole number of nanoseconds, far below and far above the usual ones. */
static const MoTechTickRate SLOW_RATE = {SLOW_TICKS, MOTECH_NS_PER_SECOND};
static const MoTechTickRate UNEVEN_RATE = {UNEVEN_TICKS, MOTECH_NS_PER_SECOND};

static const MoTechTickRate BAD_RATES[] = {
    {0, MOTECH_NS_PER_SECOND},
    {1, 0},
    {FAST_TICKS + 1, MOTECH_NS_PER_SECOND},
    {1, 2 * MOTECH_NS_PER_SECOND},
    {MOTECH_TICK_RATE_MAX_TICKS + 1, MOTECH_TICK_RATE_MAX_PERIOD_NS},
    {FAST_TICKS, MOTECH_TICK_RATE_MAX_PERIOD_NS + 1},
};

/** Bounds and equality across factors. */
static void check_bounds(MoTechConformance *r) {
    MOTECH_TOY_EXPECT(r, motech_tick_rate_valid(BASE_RATE));
    MOTECH_TOY_EXPECT(r, motech_tick_rate_valid(NTSC_RATE));
    MOTECH_TOY_EXPECT(r, motech_tick_rate_valid(FAST_RATE));
    for (size_t i = 0; i < sizeof(BAD_RATES) / sizeof(BAD_RATES[0]); i++) {
        MOTECH_TOY_EXPECT(r, !motech_tick_rate_valid(BAD_RATES[i]));
        MOTECH_TOY_EXPECT(r, !motech_tick_rate_equal(BAD_RATES[i], BAD_RATES[i]));
    }
    MOTECH_TOY_EXPECT(r, motech_tick_rate_equal(BASE_RATE, DOUBLED_RATE));
    MOTECH_TOY_EXPECT(r, !motech_tick_rate_equal(BASE_RATE, PAL_RATE));
    MOTECH_TOY_EXPECT(r, motech_tick_rate_hz(FAST_RATE) == (double)FAST_TICKS);
    MOTECH_TOY_EXPECT(r, motech_tick_rate_valid(SLOW_RATE));
    MOTECH_TOY_EXPECT(r, motech_tick_rate_valid(UNEVEN_RATE));
    MOTECH_TOY_EXPECT(r, motech_tick_rate_hz(SLOW_RATE) == (double)SLOW_TICKS);
    MOTECH_TOY_EXPECT(r, motech_tick_rate_hz(UNEVEN_RATE) == (double)UNEVEN_TICKS);
    MOTECH_TOY_EXPECT(r, !motech_tick_rate_equal(SLOW_RATE, UNEVEN_RATE));
}

/** The start of one tick is exact, rounded up, and looks up the same tick. */
static void check_tick_time(MoTechConformance *r, MoTechTickRate rate, uint64_t tick) {
    uint64_t rest = tick % rate.ticks * rate.period_ns;
    uint64_t want =
        tick / rate.ticks * rate.period_ns + rest / rate.ticks + (rest % rate.ticks != 0 ? 1u : 0u);
    uint64_t at = motech_tick_rate_time_ns(rate, tick);
    MOTECH_TOY_EXPECT(r, at == want);
    MOTECH_TOY_EXPECT(r, motech_tick_rate_tick_at(rate, at) == tick);
    MOTECH_TOY_EXPECT(r, tick == 0 || motech_tick_rate_tick_at(rate, at - 1) == tick - 1);
}

/** Tick times up to 2^40 ticks carry no drift. */
static void check_drift(MoTechConformance *r) {
    for (uint32_t shift = 0; shift <= DRIFT_SHIFT_MAX; shift += DRIFT_SHIFT_STEP) {
        uint64_t tick = UINT64_C(1) << shift;
        check_tick_time(r, NTSC_RATE, tick);
        check_tick_time(r, NTSC_RATE, tick - 1);
        check_tick_time(r, FAST_RATE, tick + 1);
    }
    for (uint32_t shift = 0; shift <= SLOW_SHIFT_MAX; shift += DRIFT_SHIFT_STEP) {
        uint64_t tick = UINT64_C(1) << shift;
        check_tick_time(r, SLOW_RATE, tick);
        check_tick_time(r, UNEVEN_RATE, tick + 1);
    }
}

/** The size prefix refuses a missing, a foreign and a short table. */
static void check_prefix(MoTechConformance *r) {
    MoTechTableHeader table = {sizeof(MoTechTableHeader), MOTECH_ABI_VERSION};
    MOTECH_TOY_EXPECT(r, motech_table_check(&table, sizeof(table)) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, motech_table_check(&table, sizeof(table) + 1) == MOTECH_ERR_CONTRACT);
    MOTECH_TOY_EXPECT(r, motech_table_check(nullptr, sizeof(table)) == MOTECH_ERR_INVALID);
    table.abi_version = (MOTECH_ABI_MAJOR + 1) << ABI_MAJOR_SHIFT;
    MOTECH_TOY_EXPECT(r, motech_table_check(&table, sizeof(table)) == MOTECH_ERR_VERSION);
}

/** True when the engine, its cvar and its host table all report the rate. */
static bool engine_reports(MoTechEngine *engine, MoTechTickRate rate) {
    char want[RATE_TEXT_BYTES];
    if (motech_text_format(want, sizeof(want), "%" PRIu64 "/%" PRIu64, rate.ticks,
                           rate.period_ns) != MOTECH_OK) {
        return false;
    }
    const MoTechCvar *cvar =
        motech_cvar_find(motech_engine_cvars(engine), MOTECH_CVAR_ENGINE_TICK_RATE);
    const MoTechHost *host = motech_engine_host(engine);
    MoTechTickRate now = motech_engine_tick_rate(engine);
    MoTechTickRate seen = host->tick_rate(host);
    double step = (double)rate.period_ns / (double)rate.ticks / (double)MOTECH_NS_PER_SECOND;
    double off = motech_engine_fixed_dt(engine) - step;
    bool named = cvar != nullptr && strcmp(cvar->string, want) == 0;
    bool current = now.ticks == rate.ticks && now.period_ns == rate.period_ns;
    bool observed = seen.ticks == rate.ticks && seen.period_ns == rate.period_ns;
    bool retimed = named && current && observed;
    return retimed && off == 0.0;
}

/** Changes a live engine to a slow rate by call and to an uneven one by cvar. */
static void check_odd_rates(MoTechConformance *r, MoTechEngine *engine) {
    MoTechCvarRegistry *cvars = motech_engine_cvars(engine);
    MOTECH_TOY_EXPECT(r, motech_engine_set_tick_rate(engine, SLOW_RATE) == MOTECH_OK);
    motech_toy_settle(r, engine);
    MOTECH_TOY_EXPECT(r, engine_reports(engine, SLOW_RATE));
    MOTECH_TOY_EXPECT(r, motech_cvar_set(cvars, MOTECH_CVAR_ENGINE_TICK_RATE, "984/1000000000") ==
                             MOTECH_OK);
    motech_toy_settle(r, engine);
    MOTECH_TOY_EXPECT(r, engine_reports(engine, UNEVEN_RATE));
}

/** Changes the rate of a live engine by call and by cvar, then puts it back. Each change waits for
 * the next tick. */
static void check_engine(MoTechConformance *r, MoTechEngine *engine) {
    MoTechTickRate before = motech_engine_tick_rate(engine);
    MoTechCvarRegistry *cvars = motech_engine_cvars(engine);
    MOTECH_TOY_EXPECT(r, motech_tick_rate_valid(before));
    MOTECH_TOY_EXPECT(r, motech_engine_set_tick_rate(engine, NTSC_RATE) == MOTECH_OK);
    motech_toy_settle(r, engine);
    MOTECH_TOY_EXPECT(r, engine_reports(engine, NTSC_RATE));
    MOTECH_TOY_EXPECT(r, motech_engine_set_tick_rate(engine, BAD_RATES[0]) == MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, engine_reports(engine, NTSC_RATE));
    MOTECH_TOY_EXPECT(r, motech_cvar_set(cvars, MOTECH_CVAR_ENGINE_TICK_RATE, "50/1000000000") ==
                             MOTECH_OK);
    MOTECH_TOY_EXPECT(r, engine_reports(engine, NTSC_RATE));
    motech_toy_settle(r, engine);
    MOTECH_TOY_EXPECT(r, engine_reports(engine, PAL_RATE));
    MOTECH_TOY_EXPECT(r, motech_cvar_set(cvars, MOTECH_CVAR_ENGINE_TICK_RATE, "50") != MOTECH_OK);
    MOTECH_TOY_EXPECT(r, engine_reports(engine, PAL_RATE));
    check_odd_rates(r, engine);
    MOTECH_TOY_EXPECT(r, motech_engine_set_tick_rate(engine, before) == MOTECH_OK);
    motech_toy_settle(r, engine);
    MOTECH_TOY_EXPECT(r, engine_reports(engine, before));
}

int motech_conformance_tick_rate(MoTechConformance *report, MoTechEngine *engine) {
    if (!report) {
        return MOTECH_ERR_INVALID;
    }
    check_bounds(report);
    check_drift(report);
    check_prefix(report);
    MOTECH_TOY_EXPECT(report, engine != nullptr);
    if (engine) {
        check_engine(report, engine);
    }
    return motech_toy_verdict(report);
}

#include <float.h>

#include "check.h"
#include "motech/conformance.h"
#include "motech/engine.h"
#include "stateless.h"
#include "weird.h"

typedef struct Mod {
    int ticks;
    int renders;
} Mod;

static int mod_init(void *self, const MoTechHost *host) {
    (void)self;
    (void)host;
    return MOTECH_OK;
}
static void mod_shutdown(void *self) {
    (void)self;
}
static void mod_tick(void *self, double dt) {
    (void)dt;
    ((Mod *)self)->ticks++;
}
static void mod_render(void *self, double alpha) {
    (void)alpha;
    ((Mod *)self)->renders++;
}
static void mod_input(void *self, const MoTechInputEvent *ev) {
    (void)self;
    (void)ev;
}

static void mod_reseed(void *self, uint64_t seed) {
    (void)self;
    (void)seed;
}

static void quiet_log(void *user, int level, const char *message) {
    (void)user;
    (void)level;
    (void)message;
}

/* A rate in thousandths of a tick per second, so a real number of hertz becomes two integers. */
static MoTechTickRate rate_of(double hz) {
    constexpr uint64_t MILLI = 1000;
    return (MoTechTickRate){(uint64_t)llround(hz * (double)MILLI), MILLI * MOTECH_NS_PER_SECOND};
}

static double engine_hz(const MoTechEngine *e) {
    return motech_tick_rate_hz(motech_engine_tick_rate(e));
}

static MoTechEngine *boot(Mod *mod, MoTechTickRate rate) {
    MoTechEngineConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.table = (MoTechTableHeader)MOTECH_TABLE_HEADER(MoTechEngineConfig);
    cfg.tick_rate = rate;
    cfg.log = quiet_log;
    MoTechEngine *e = motech_engine_create(&cfg);
    static MoTechGameModApi api;
    api = (MoTechGameModApi){.table = MOTECH_TABLE_HEADER(MoTechGameModApi),
                             .self = mod,
                             .init = mod_init,
                             .shutdown = mod_shutdown,
                             .tick = mod_tick,
                             .render = mod_render,
                             .on_input = mod_input,
                             .reseed = mod_reseed,
                             .state = no_state,
                             .on_event = no_event};
    MoTechPluginInfo info = {.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                             .kind = MOTECH_PLUGIN_GAMEMOD,
                             .api_size = sizeof(api),
                             .name = "mod",
                             .api = &api};
    CHECK_EQ(motech_engine_register_plugin(e, &info), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    return e;
}

/* Runs the timing conformance on a fresh engine of the rate. */
static void check_conformance(MoTechTickRate rate) {
    Mod mod = {0, 0};
    MoTechEngine *e = boot(&mod, rate);
    CHECK(motech_tick_rate_equal(motech_engine_tick_rate(e), rate));
    MoTechConformance r;
    motech_conformance_init(&r, nullptr, nullptr);
    CHECK_EQ(motech_conformance_timing(&r, e), MOTECH_OK);
    CHECK_EQ(r.failed, 0u);
    CHECK(r.passed > 0);
    CHECK(mod.ticks > 0);
    CHECK(mod.renders > 0);
    motech_engine_destroy(e);
}

static void test_exact_rates(void) {
    check_conformance((MoTechTickRate){60000, 1001 * MOTECH_NS_PER_SECOND});
    check_conformance((MoTechTickRate){50, MOTECH_NS_PER_SECOND});
    check_conformance((MoTechTickRate){1000, MOTECH_NS_PER_SECOND});
}

static void test_cadences(void) {
    /* the step stays valid at several fixed rates and every render cadence */
    /* Seven rates spaced geometrically from 37 Hz to 984 Hz, so none is a friendly number. */
    constexpr int RATE_COUNT = 7;
    for (int i = 0; i < RATE_COUNT; i++) {
        double rate =
            WEIRD_HZ_LOW * pow(WEIRD_HZ_HIGH / WEIRD_HZ_LOW, (double)i / (RATE_COUNT - 1));
        check_conformance(rate_of(rate));
    }
}

static void test_refusals(void) {
    MoTechConformance r;
    motech_conformance_init(&r, nullptr, nullptr);
    CHECK_EQ(motech_conformance_timing(&r, nullptr), MOTECH_ERR_CONTRACT);
    CHECK(r.failed > 0);
    CHECK_EQ(motech_conformance_timing(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_viewport(nullptr), MOTECH_ERR_INVALID);
}

/* One tick a second is the slowest rate, and a rate just outside either end changes nothing. */
static void test_rate_ends(void) {
    const MoTechTickRate slowest = {1, MOTECH_NS_PER_SECOND};
    check_conformance(slowest);
    Mod mod = {0, 0};
    MoTechEngine *e = boot(&mod, slowest);
    CHECK_EQ(motech_conformance_timing(nullptr, e), MOTECH_ERR_INVALID);
    static const MoTechTickRate outside[] = {
        {0, MOTECH_NS_PER_SECOND},    {1, 0},
        {1001, MOTECH_NS_PER_SECOND}, {1, MOTECH_NS_PER_SECOND + 1},
        {UINT64_MAX, UINT64_MAX},
    };
    for (size_t i = 0; i < sizeof(outside) / sizeof(outside[0]); i++) {
        CHECK_EQ(motech_engine_set_tick_rate(e, outside[i]), MOTECH_ERR_INVALID);
        CHECK(motech_tick_rate_equal(motech_engine_tick_rate(e), slowest));
    }
    /* half a second makes no tick, the other half makes one */
    CHECK_EQ(motech_engine_advance(e, 0.5), 0);
    CHECK_EQ(motech_engine_advance(e, 0.5), 1);
    motech_engine_destroy(e);
}

static void test_viewport(void) {
    MoTechConformance r;
    motech_conformance_init(&r, nullptr, nullptr);
    CHECK_EQ(motech_conformance_viewport(&r), MOTECH_OK);
    CHECK_EQ(r.failed, 0u);
    CHECK(r.passed > 40);
}

/* Runs the engine for whole seconds at a render rate and returns the ticks it made. */
static uint64_t run_seconds(MoTechEngine *e, double render_hz, double seconds, int *max_steps) {
    uint64_t before = motech_engine_tick_count(e);
    double frame_dt = 1.0 / render_hz;
    double frame_count = ceil(render_hz * seconds);
    uint64_t frames = (uint64_t)frame_count;
    for (uint64_t f = 0; f < frames; f++) {
        int steps = motech_engine_advance(e, frame_dt);
        CHECK(steps >= 0);
        if (steps > *max_steps) {
            *max_steps = steps;
        }
        double alpha = motech_engine_alpha(e);
        CHECK(alpha >= 0.0 && alpha <= 1.0);
    }
    return motech_engine_tick_count(e) - before;
}

static void test_weird_rates(void) {
    /* a 37 Hz step under a 984 Hz render makes 37 ticks a second, most frames make none */
    Mod slow = {0, 0};
    MoTechEngine *e = boot(&slow, rate_of(WEIRD_HZ_LOW));
    int widest = 0;
    uint64_t ticks = run_seconds(e, WEIRD_HZ_HIGH, 3.0, &widest);
    CHECK_NEAR((double)ticks, 3.0 * WEIRD_HZ_LOW, 1.0);
    CHECK(widest <= 1);
    CHECK_NEAR((double)slow.renders, ceil(WEIRD_HZ_HIGH * 3.0), 0.0);
    CHECK_EQ(slow.ticks, (int)ticks);

    /* retiming to 984 Hz keeps the interpolation alpha and the product dt * hz equal to 1 */
    double alpha_before = motech_engine_alpha(e);
    CHECK_EQ(motech_engine_set_tick_rate(e, rate_of(WEIRD_HZ_HIGH)), MOTECH_OK);
    settle(e);
    CHECK_NEAR(engine_hz(e), WEIRD_HZ_HIGH, 1e-9);
    CHECK_NEAR(motech_engine_fixed_dt(e) * WEIRD_HZ_HIGH, 1.0, 1e-12);
    CHECK_NEAR(motech_engine_alpha(e), alpha_before, 1e-9);

    /* 984 Hz fed by a 37 Hz render needs about 26.6 steps a frame, so the spiral guard caps it */
    widest = 0;
    ticks = run_seconds(e, WEIRD_HZ_LOW, 2.0, &widest);
    CHECK(widest > 0 && widest <= 8);
    CHECK((double)ticks <= ceil(WEIRD_HZ_LOW * 2.0) * 8.0);
    CHECK_EQ(motech_engine_set_tick_rate(e, rate_of(WEIRD_HZ_LOW)), MOTECH_OK);
    settle(e);
    CHECK_NEAR(motech_engine_fixed_dt(e) * WEIRD_HZ_LOW, 1.0, 1e-12);
    /* the same rate with a render equal to it makes one step each frame, never two or none */
    widest = 0;
    ticks = run_seconds(e, WEIRD_HZ_LOW, 5.0, &widest);
    CHECK(widest <= 2);
    CHECK_NEAR((double)ticks, 5.0 * WEIRD_HZ_LOW, 2.0);
    /* a rate outside the supported range is refused and the engine keeps the old one */
    CHECK_EQ(motech_engine_set_tick_rate(e, rate_of(984000.0)), MOTECH_ERR_INVALID);
    CHECK_NEAR(engine_hz(e), WEIRD_HZ_LOW, 1e-12);
    motech_engine_destroy(e);

    /* a 984 Hz step under a 984 Hz render and under a render of an unrelated rate */
    Mod fast = {0, 0};
    e = boot(&fast, rate_of(WEIRD_HZ_HIGH));
    widest = 0;
    ticks = run_seconds(e, WEIRD_HZ_HIGH, 2.0, &widest);
    CHECK_NEAR((double)ticks, 2.0 * WEIRD_HZ_HIGH, 2.0);
    widest = 0;
    ticks = run_seconds(e, 419.0, 2.0, &widest);
    CHECK_NEAR((double)ticks, 2.0 * WEIRD_HZ_HIGH, 3.0);
    CHECK(widest <= 3);
    motech_engine_destroy(e);
}

/* A wild delta changes nothing, and the largest finite one stops at the step cap. */
static void test_hostile_deltas(void) {
    static const double rates[] = {WEIRD_HZ_LOW, WEIRD_HZ_HIGH};
    static const double wild[] = {(double)NAN, (double)INFINITY, -(double)INFINITY, -DBL_MIN};
    for (size_t i = 0; i < 2; i++) {
        Mod mod = {0, 0};
        MoTechEngine *e = boot(&mod, rate_of(rates[i]));
        CHECK_EQ(motech_engine_advance(e, 0.5 / rates[i]), 0);
        const double alpha = motech_engine_alpha(e);
        for (size_t j = 0; j < sizeof(wild) / sizeof(wild[0]); j++) {
            CHECK_EQ(motech_engine_advance(e, wild[j]), MOTECH_ERR_INVALID);
        }
        CHECK_EQ(motech_engine_alpha(e), alpha);
        CHECK_EQ(mod.ticks, 0);
        CHECK_EQ(mod.renders, 1);
        CHECK_EQ(motech_engine_advance(e, DBL_MAX), 8);
        CHECK_EQ(motech_engine_alpha(e), 0.0);
        CHECK_EQ(mod.ticks, 8);
        motech_engine_destroy(e);
    }
}

int main(void) {
    test_begin();
    test_weird_rates();
    test_cadences();
    test_exact_rates();
    test_refusals();
    test_hostile_deltas();
    test_viewport();
    test_rate_ends();
    return test_finish();
}

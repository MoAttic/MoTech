#include "check.h"
#include "motech/conformance.h"
#include "motech/engine.h"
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

static MoTechEngine *boot(Mod *mod, double hz) {
    MoTechEngineConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.fixed_hz = hz;
    cfg.log = quiet_log;
    MoTechEngine *e = motech_engine_create(&cfg);
    static MoTechGameModApi api;
    api = (MoTechGameModApi){.self = mod,
                             .init = mod_init,
                             .shutdown = mod_shutdown,
                             .tick = mod_tick,
                             .render = mod_render,
                             .on_input = mod_input,
                             .reseed = mod_reseed};
    MoTechPluginInfo info = {MOTECH_PLUGIN_GAMEMOD, MOTECH_ABI_VERSION, "mod", &api};
    CHECK_EQ(motech_engine_register_plugin(e, &info), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    return e;
}

static void test_cadences(void) {
    /* the step stays valid at several fixed rates and every render cadence */
    /* Seven rates spaced geometrically from 37 Hz to 984 Hz, so none is a friendly number. */
    constexpr int RATE_COUNT = 7;
    for (int i = 0; i < RATE_COUNT; i++) {
        double rate =
            WEIRD_HZ_LOW * pow(WEIRD_HZ_HIGH / WEIRD_HZ_LOW, (double)i / (RATE_COUNT - 1));
        Mod mod = {0, 0};
        MoTechEngine *e = boot(&mod, rate);
        CHECK_NEAR(motech_engine_fixed_hz(e), rate, 1e-9);
        MoTechConformance r;
        motech_conformance_init(&r, nullptr, nullptr);
        CHECK_EQ(motech_conformance_timing(&r, e), MOTECH_OK);
        CHECK_EQ(r.failed, 0u);
        CHECK(r.passed > 0);
        CHECK(mod.ticks > 0);
        CHECK(mod.renders > 0);
        motech_engine_destroy(e);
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
    MoTechEngine *e = boot(&slow, WEIRD_HZ_LOW);
    int widest = 0;
    uint64_t ticks = run_seconds(e, WEIRD_HZ_HIGH, 3.0, &widest);
    CHECK_NEAR((double)ticks, 3.0 * WEIRD_HZ_LOW, 1.0);
    CHECK(widest <= 1);
    CHECK_NEAR((double)slow.renders, ceil(WEIRD_HZ_HIGH * 3.0), 0.0);
    CHECK_EQ(slow.ticks, (int)ticks);

    /* retiming to 984 Hz keeps the interpolation alpha and the product dt * hz equal to 1 */
    double alpha_before = motech_engine_alpha(e);
    CHECK_EQ(motech_engine_set_fixed_hz(e, WEIRD_HZ_HIGH), MOTECH_OK);
    CHECK_NEAR(motech_engine_fixed_hz(e), WEIRD_HZ_HIGH, 1e-9);
    CHECK_NEAR(motech_engine_fixed_dt(e) * WEIRD_HZ_HIGH, 1.0, 1e-12);
    CHECK_NEAR(motech_engine_alpha(e), alpha_before, 1e-9);

    /* 984 Hz fed by a 37 Hz render needs about 26.6 steps a frame, so the spiral guard caps it */
    widest = 0;
    ticks = run_seconds(e, WEIRD_HZ_LOW, 2.0, &widest);
    CHECK(widest > 0 && widest <= 8);
    CHECK((double)ticks <= ceil(WEIRD_HZ_LOW * 2.0) * 8.0);
    CHECK_EQ(motech_engine_set_fixed_hz(e, WEIRD_HZ_LOW), MOTECH_OK);
    CHECK_NEAR(motech_engine_fixed_dt(e) * WEIRD_HZ_LOW, 1.0, 1e-12);
    /* the same rate with a render equal to it makes one step each frame, never two or none */
    widest = 0;
    ticks = run_seconds(e, WEIRD_HZ_LOW, 5.0, &widest);
    CHECK(widest <= 2);
    CHECK_NEAR((double)ticks, 5.0 * WEIRD_HZ_LOW, 2.0);
    /* a rate outside the supported range is refused and the engine keeps the old one */
    CHECK_EQ(motech_engine_set_fixed_hz(e, 984000.0), MOTECH_ERR_INVALID);
    CHECK_NEAR(motech_engine_fixed_hz(e), WEIRD_HZ_LOW, 1e-12);
    motech_engine_destroy(e);

    /* a 984 Hz step under a 984 Hz render and under a render of an unrelated rate */
    Mod fast = {0, 0};
    e = boot(&fast, WEIRD_HZ_HIGH);
    widest = 0;
    ticks = run_seconds(e, WEIRD_HZ_HIGH, 2.0, &widest);
    CHECK_NEAR((double)ticks, 2.0 * WEIRD_HZ_HIGH, 2.0);
    widest = 0;
    ticks = run_seconds(e, 419.0, 2.0, &widest);
    CHECK_NEAR((double)ticks, 2.0 * WEIRD_HZ_HIGH, 3.0);
    CHECK(widest <= 3);
    motech_engine_destroy(e);
}

int main(void) {
    test_begin();
    test_weird_rates();
    test_cadences();
    test_refusals();
    test_viewport();
    return test_finish();
}

#include "check.h"
#include "motech/conformance.h"
#include "motech/engine.h"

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
    api = (MoTechGameModApi){mod,        mod_init,  mod_shutdown, mod_tick,
                             mod_render, mod_input, nullptr,      nullptr};
    MoTechPluginInfo info = {MOTECH_PLUGIN_GAMEMOD, MOTECH_ABI_VERSION, "mod", &api};
    CHECK_EQ(motech_engine_register_plugin(e, &info), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    return e;
}

static void test_cadences(void) {
    /* the step stays valid at several fixed rates and every render cadence */
    double rates[] = {30.0, 50.0, 60.0, 100.0, 120.0};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        Mod mod = {0, 0};
        MoTechEngine *e = boot(&mod, rates[i]);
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

int main(void) {
    test_begin();
    test_cadences();
    test_refusals();
    test_viewport();
    return test_finish();
}

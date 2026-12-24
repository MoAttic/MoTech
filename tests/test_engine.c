#include "check.h"
#include "motech/engine.h"
#include "motech/pack.h"

typedef struct Mod {
    int inits;
    int shutdowns;
    int ticks;
    int renders;
    int inputs;
    int fail_init;
    double last_dt;
    double last_alpha;
    uint32_t last_code;
    const MoTechHost *host;
    int reloads;
    int reconfigs;
    double last_hz;
    int reseeds;
    uint64_t last_seed;
    int inits_at_reseed;
    int ticks_at_reseed;
} Mod;

static void mod_reload(void *self, const MoTechHost *host) {
    Mod *m = (Mod *)self;
    m->reloads++;
    m->host = host;
}
static void mod_reconfigure(void *self, double hz) {
    Mod *m = (Mod *)self;
    m->reconfigs++;
    m->last_hz = hz;
}

static int mod_init(void *self, const MoTechHost *host) {
    Mod *m = (Mod *)self;
    m->inits++;
    m->host = host;
    return m->fail_init ? MOTECH_ERR_IO : MOTECH_OK;
}
static void mod_shutdown(void *self) {
    ((Mod *)self)->shutdowns++;
}
static void mod_tick(void *self, double dt) {
    Mod *m = (Mod *)self;
    m->ticks++;
    m->last_dt = dt;
}
static void mod_render(void *self, double alpha) {
    Mod *m = (Mod *)self;
    m->renders++;
    m->last_alpha = alpha;
}
static void mod_input(void *self, const MoTechInputEvent *ev) {
    Mod *m = (Mod *)self;
    m->inputs++;
    m->last_code = ev->code;
}
/* Records the seed and how far the GameMod had come when it arrived. */
static void mod_reseed(void *self, uint64_t seed) {
    Mod *m = (Mod *)self;
    m->reseeds++;
    m->last_seed = seed;
    m->inits_at_reseed = m->inits;
    m->ticks_at_reseed = m->ticks;
}

typedef struct Feed {
    MoTechInputEvent events[4];
    int count;
    int next;
} Feed;

static int feed_poll(void *self, MoTechInputEvent *out) {
    Feed *f = (Feed *)self;
    if (f->next >= f->count) {
        return 0;
    }
    *out = f->events[f->next++];
    return 1;
}

typedef struct Fake {
    double now;
    char log[256];
    int level;
} Fake;

static double fake_clock(void *user) {
    return ((Fake *)user)->now;
}
static void fake_log(void *user, int level, const char *msg) {
    Fake *f = (Fake *)user;
    f->level = level;
    test_append(f->log, sizeof(f->log), msg);
}

static int pack_exists(void *self, const char *path) {
    (void)self;
    return strcmp(path, "data/x.json") == 0;
}
static int pack_read(void *self, const char *path, void **data, size_t *size) {
    (void)self;
    if (!pack_exists(self, path)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *data = malloc(3);
    memcpy(*data, "{}", 3);
    *size = 2;
    return MOTECH_OK;
}
static void pack_release(void *self, void *data) {
    (void)self;
    free(data);
}

static void hello(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    (void)argc;
    (void)argv;
    (*(int *)user)++;
    motech_console_print(con, "hello");
}

static MoTechEngine *make(Fake *fake, double hz, uint32_t max_steps) {
    MoTechEngineConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.fixed_hz = hz;
    cfg.max_steps_per_frame = max_steps;
    cfg.clock = fake_clock;
    cfg.clock_user = fake;
    cfg.log = fake_log;
    cfg.log_user = fake;
    return motech_engine_create(&cfg);
}

static MoTechGameModApi mod_api(Mod *m) {
    MoTechGameModApi api = {.self = m,
                            .init = mod_init,
                            .shutdown = mod_shutdown,
                            .tick = mod_tick,
                            .render = mod_render,
                            .on_input = mod_input,
                            .reseed = mod_reseed};
    return api;
}

static int reg_mod(MoTechEngine *e, const MoTechGameModApi *api) {
    MoTechPluginInfo info = {MOTECH_PLUGIN_GAMEMOD, MOTECH_ABI_VERSION, "mod", api};
    return motech_engine_register_plugin(e, &info);
}

static void test_live_reconfigure(void) {
    Fake fake;
    memset(&fake, 0, sizeof(fake));
    MoTechEngine *e = make(&fake, 64.0, 8);
    Mod mod;
    memset(&mod, 0, sizeof(mod));
    MoTechGameModApi api = mod_api(&mod);
    api.reload = mod_reload;
    api.reconfigure = mod_reconfigure;
    CHECK_EQ(reg_mod(e, &api), MOTECH_OK);
    CHECK_NEAR(motech_engine_fixed_hz(e), 64.0, 1e-12);
    CHECK_EQ(motech_engine_reload(e), MOTECH_ERR_INVALID); /* not booted */
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);

    /* the setter retimes the loop, keeps the alpha and mirrors into the cvar */
    CHECK_EQ(motech_engine_advance(e, 0.5 / 64.0), 0);
    CHECK_NEAR(motech_engine_alpha(e), 0.5, 1e-9);
    CHECK_EQ(motech_engine_set_fixed_hz(e, 30.0), MOTECH_OK);
    CHECK_NEAR(motech_engine_fixed_hz(e), 30.0, 1e-12);
    CHECK_NEAR(motech_engine_fixed_dt(e), 1.0 / 30.0, 1e-12);
    CHECK_NEAR(motech_engine_alpha(e), 0.5, 1e-9);
    CHECK_EQ(mod.reconfigs, 1);
    CHECK_NEAR(mod.last_hz, 30.0, 1e-12);
    CHECK_EQ(motech_cvar_find(motech_engine_cvars(e), "engine.fixed_hz")->integer, 30);
    CHECK_EQ(motech_engine_advance(e, 1.0 / 30.0), 1);

    /* a set of the cvar does the same through the observer, with no feedback loop */
    CHECK_EQ(motech_console_exec(motech_engine_console(e), "set engine.fixed_hz 120"), MOTECH_OK);
    CHECK_NEAR(motech_engine_fixed_hz(e), 120.0, 1e-12);
    CHECK_EQ(mod.reconfigs, 2);
    CHECK_NEAR(mod.last_hz, 120.0, 1e-12);
    uint64_t ticks = motech_engine_tick_count(e);
    CHECK_EQ(motech_engine_advance(e, 1.0 / 120.0 * 3.0), 3);
    CHECK_EQ(motech_engine_tick_count(e) - ticks, 3u);

    /* refused rates change nothing */
    CHECK_EQ(motech_engine_set_fixed_hz(e, 0.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_set_fixed_hz(e, -5.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_set_fixed_hz(e, 5000.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_set_fixed_hz(e, (double)NAN), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_set_fixed_hz(nullptr, 60.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_cvar_set(motech_engine_cvars(e), "engine.fixed_hz", "abc"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_cvar_set(motech_engine_cvars(e), "engine.fixed_hz", "0"), MOTECH_ERR_INVALID);
    CHECK_NEAR(motech_engine_fixed_hz(e), 120.0, 1e-12);
    CHECK_EQ(mod.reconfigs, 2);

    /* the reload hook reaches the GameMod with the host */
    mod.host = nullptr;
    CHECK_EQ(motech_engine_reload(e), MOTECH_OK);
    CHECK_EQ(mod.reloads, 1);
    CHECK(mod.host == motech_engine_host(e));
    motech_engine_destroy(e);

    /* a GameMod without the optional hooks still boots, and a reload says so */
    e = make(&fake, 60.0, 8);
    Mod plain;
    memset(&plain, 0, sizeof(plain));
    MoTechGameModApi plain_api = mod_api(&plain);
    CHECK_EQ(reg_mod(e, &plain_api), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK_EQ(motech_engine_reload(e), MOTECH_ERR_UNSUPPORTED);
    CHECK_EQ(motech_engine_set_fixed_hz(e, 90.0), MOTECH_OK);
    CHECK_NEAR(motech_engine_fixed_hz(e), 90.0, 1e-12);
    motech_engine_destroy(e);

    /* a configured rate outside the live range is refused at creation */
    CHECK(make(&fake, 5000.0, 4) == nullptr);
}

int main(void) {
    test_begin();
    test_live_reconfigure();
    Fake fake;
    memset(&fake, 0, sizeof(fake));

    /* defaults */
    MoTechEngine *d = motech_engine_create(nullptr);
    CHECK(d != nullptr);
    CHECK_NEAR(motech_engine_fixed_dt(d), 1.0 / 60.0, 1e-12);
    CHECK_EQ(motech_engine_boot(d), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_engine_advance(d, 0.1), MOTECH_ERR_INVALID);
    motech_engine_destroy(d);

    /* boot without a mod, then with a failing init, then success */
    MoTechEngine *e = make(&fake, 64.0, 4);
    Mod mod;
    memset(&mod, 0, sizeof(mod));
    mod.fail_init = 1;
    MoTechGameModApi api = mod_api(&mod);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(reg_mod(e, &api), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_IO);
    CHECK_EQ(mod.inits, 1);
    CHECK_EQ(mod.reseeds, 0);                                    /* a failed init seeds nothing */
    CHECK_EQ(motech_engine_advance(e, 0.1), MOTECH_ERR_INVALID); /* not booted */
    mod.fail_init = 0;
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    /* boot seeds the GameMod once, after init and before any tick */
    CHECK_EQ(mod.reseeds, 1);
    CHECK_EQ(mod.inits_at_reseed, 2);
    CHECK_EQ(mod.ticks_at_reseed, 0);
    CHECK(mod.last_seed != 0);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_EXISTS);
    CHECK(mod.host == motech_engine_host(e));
    CHECK_EQ(mod.host->abi_version, (uint32_t)MOTECH_ABI_VERSION);

    /* fixed step: 64 Hz is exact in binary floating point */
    double step = 1.0 / 64.0;
    CHECK_NEAR(motech_engine_fixed_dt(e), step, 1e-15);
    CHECK_EQ(motech_engine_advance(e, step * 0.5), 0);
    CHECK_EQ(mod.ticks, 0);
    CHECK_EQ(mod.renders, 1);
    CHECK_NEAR(mod.last_alpha, 0.5, 1e-9);
    CHECK_EQ(motech_engine_advance(e, step * 0.75), 1); /* 1.25 steps accumulated */
    CHECK_EQ(mod.ticks, 1);
    CHECK_NEAR(mod.last_dt, step, 1e-15);
    CHECK_NEAR(mod.last_alpha, 0.25, 1e-9);
    CHECK_NEAR(motech_engine_alpha(e), 0.25, 1e-9);
    CHECK_EQ(motech_engine_advance(e, step * 2.75), 3); /* 3.0 steps */
    CHECK_NEAR(mod.last_alpha, 0.0, 1e-9);
    CHECK_EQ(motech_engine_tick_count(e), 4u);
    CHECK_EQ(motech_engine_advance(e, 0.0), 0);
    CHECK_EQ(mod.reseeds, 1); /* ticks never reseed */

    /* alpha stays below one */
    for (int i = 0; i < 100; i++) {
        motech_engine_advance(e, 0.0137);
        CHECK(mod.last_alpha >= 0.0 && mod.last_alpha <= 1.0);
    }

    /* spiral guard: at most 4 steps and the surplus time is dropped */
    uint64_t before = motech_engine_tick_count(e);
    CHECK_EQ(motech_engine_advance(e, 10.0), 4);
    CHECK_EQ(motech_engine_tick_count(e) - before, 4u);
    CHECK_NEAR(mod.last_alpha, 0.0, 1e-9);

    /* bad deltas */
    CHECK_EQ(motech_engine_advance(e, -1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_advance(e, (double)NAN), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_advance(e, (double)INFINITY), MOTECH_ERR_INVALID);

    /* frame uses the injected clock: first call measures zero */
    int renders = mod.renders;
    fake.now = 100.0;
    CHECK_EQ(motech_engine_frame(e), 0);
    fake.now = 100.0 + step * 2.0;
    CHECK_EQ(motech_engine_frame(e), 2);
    CHECK_EQ(mod.renders, renders + 2);
    fake.now = 50.0; /* a clock that goes backwards adds nothing */
    CHECK_EQ(motech_engine_frame(e), 0);

    /* shutdown is idempotent and destroy shuts down too */
    motech_engine_shutdown(e);
    motech_engine_shutdown(e);
    CHECK_EQ(mod.shutdowns, 1);
    CHECK_EQ(motech_engine_advance(e, step), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK_EQ(motech_engine_tick_count(e), 0u); /* boot restarts the loop */
    motech_engine_destroy(e);
    CHECK_EQ(mod.shutdowns, 2);

    /* every GameMod callback is mandatory */
    e = make(&fake, 64.0, 0);
    MoTechGameModApi bare = {nullptr, nullptr, nullptr, nullptr, nullptr,
                             nullptr, nullptr, nullptr, nullptr};
    CHECK_EQ(reg_mod(e, &bare), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_CONTRACT);
    CHECK(strstr(motech_engine_contract_error(e), "init") != nullptr);
    CHECK_EQ(motech_engine_advance(e, step * 2), MOTECH_ERR_INVALID);
    motech_engine_destroy(e);

    /* host services */
    e = make(&fake, 64.0, 4);
    api = mod_api(&mod);
    reg_mod(e, &api);
    const MoTechHost *h = motech_engine_host(e);
    const MoTechCvar *cv = h->cvar_register(h, "svc_value", "4", MOTECH_CVAR_ARCHIVE);
    CHECK(cv != nullptr);
    CHECK(motech_cvar_find(motech_engine_cvars(e), "svc_value") == cv);
    CHECK_EQ(h->cvar_set(h, "svc_value", "8"), MOTECH_OK);
    CHECK_EQ(cv->integer, 8);
    int hellos = 0;
    CHECK_EQ(h->cmd_register(h, "hello", hello, &hellos, "greets"), MOTECH_OK);
    fake.log[0] = 0;
    CHECK_EQ(h->cmd_exec(h, "hello; svc_value 9"), MOTECH_OK);
    CHECK_EQ(hellos, 1);
    CHECK_EQ(cv->integer, 9);
    CHECK_STR(fake.log, "hello"); /* console output goes to the log */
    CHECK_EQ(fake.level, MOTECH_LOG_INFO);
    fake.log[0] = 0;
    h->log(h, MOTECH_LOG_WARN, "careful");
    CHECK_STR(fake.log, "careful");
    CHECK_EQ(fake.level, MOTECH_LOG_WARN);
    fake.now = 12.5;
    CHECK_NEAR(h->clock(h), 12.5, 1e-12);
    CHECK(h->query_plugin(h, MOTECH_PLUGIN_GAMEMOD) != nullptr);
    CHECK(h->query_plugin(h, MOTECH_PLUGIN_PHYSICS) == nullptr);

    /* pack services need a Pack plugin */
    void *data = nullptr;
    size_t size = 0;
    CHECK_EQ(h->pack_exists(h, "data/x.json"), 0);
    CHECK_EQ(h->pack_read(h, "data/x.json", &data, &size), MOTECH_ERR_NOT_FOUND);
    MoTechPackApi pack = {nullptr, pack_exists, pack_read, pack_release};
    MoTechPluginInfo pinfo = {MOTECH_PLUGIN_PACK, MOTECH_ABI_VERSION, "fakepack", &pack};
    CHECK_EQ(motech_engine_register_plugin(e, &pinfo), MOTECH_OK);
    CHECK_EQ(h->pack_exists(h, "data/x.json"), 1);
    CHECK_EQ(h->pack_exists(h, "data/y.json"), 0);
    CHECK_EQ(h->pack_read(h, "data/x.json", &data, &size), MOTECH_OK);
    CHECK_EQ(size, 2u);
    CHECK_STR((const char *)data, "{}");
    h->pack_free(h, data);

    /* input pump: drains the Input plugin into the mod */
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK_EQ(motech_engine_pump_input(e), 0); /* no Input plugin yet */
    Feed feed;
    memset(&feed, 0, sizeof(feed));
    feed.count = 3;
    for (uint32_t i = 0; i < 3; i++) {
        feed.events[i].type = MOTECH_INPUT_BUTTON;
        feed.events[i].device = MOTECH_DEVICE_KEYBOARD;
        feed.events[i].code = 10 + i;
        feed.events[i].value = 1.0f;
    }
    MoTechInputApi input = {&feed, feed_poll};
    MoTechPluginInfo iinfo = {MOTECH_PLUGIN_INPUT, MOTECH_ABI_VERSION, "feed", &input};
    CHECK_EQ(motech_engine_register_plugin(e, &iinfo), MOTECH_OK);
    mod.inputs = 0;
    CHECK_EQ(motech_engine_pump_input(e), 3);
    CHECK_EQ(mod.inputs, 3);
    CHECK_EQ(mod.last_code, 12u);
    CHECK_EQ(motech_engine_pump_input(e), 0);

    CHECK_EQ(motech_engine_register_plugin(nullptr, &iinfo), MOTECH_ERR_INVALID);
    motech_engine_destroy(e);
    return test_finish();
}

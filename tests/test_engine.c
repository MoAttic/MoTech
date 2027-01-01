#include <float.h>

#include "check.h"
#include "motech/engine.h"
#include "motech/pack.h"
#include "stateless.h"
#include "test_cvars.h"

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
    MoTechTickRate last_rate;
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
static void mod_reconfigure(void *self, MoTechTickRate rate) {
    Mod *m = (Mod *)self;
    m->reconfigs++;
    m->last_rate = rate;
}

static MoTechTickRate per_second(uint64_t ticks) {
    return (MoTechTickRate){ticks, MOTECH_NS_PER_SECOND};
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
    if (strcmp(path, "data/torn.cfg") == 0) {
        return MOTECH_ERR_IO;
    }
    if (!pack_exists(self, path)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *data = malloc(3);
    if (*data == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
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

static MoTechEngine *make(Fake *fake, uint64_t ticks, uint32_t max_steps) {
    MoTechEngineConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.table = (MoTechTableHeader)MOTECH_TABLE_HEADER(MoTechEngineConfig);
    cfg.tick_rate = per_second(ticks);
    cfg.max_steps_per_frame = max_steps;
    cfg.clock = fake_clock;
    cfg.clock_user = fake;
    cfg.log = fake_log;
    cfg.log_user = fake;
    return motech_engine_create(&cfg);
}

static MoTechGameModApi mod_api(Mod *m) {
    MoTechGameModApi api = {.table = MOTECH_TABLE_HEADER(MoTechGameModApi),
                            .self = m,
                            .init = mod_init,
                            .shutdown = mod_shutdown,
                            .tick = mod_tick,
                            .render = mod_render,
                            .on_input = mod_input,
                            .reseed = mod_reseed,
                            .state = no_state,
                            .on_event = no_event};
    return api;
}

static MoTechPluginInfo plugin_of(uint32_t kind, const char *name, const void *api, size_t size) {
    return (MoTechPluginInfo){.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                              .kind = kind,
                              .api_size = (uint32_t)size,
                              .name = name,
                              .api = api};
}

static int reg_mod(MoTechEngine *e, const MoTechGameModApi *api) {
    MoTechPluginInfo info = plugin_of(MOTECH_PLUGIN_GAMEMOD, "mod", api, sizeof(*api));
    return motech_engine_register_plugin(e, &info);
}

/* The rate cvar admits strict decimal "ticks/period_ns" of a valid rate and nothing else. */
static void check_refused_rates(MoTechEngine *e) {
    CHECK_EQ(motech_engine_set_tick_rate(e, per_second(0)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_set_tick_rate(e, per_second(5000)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_set_tick_rate(e, (MoTechTickRate){1, 2 * MOTECH_NS_PER_SECOND}),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_set_tick_rate(nullptr, per_second(60)), MOTECH_ERR_INVALID);
    static const char *const bad[] = {"",
                                      "abc",
                                      "60",
                                      "60/",
                                      "/1000000000",
                                      "0/1000000000",
                                      "-60/1000000000",
                                      "+60/1000000000",
                                      " 60/1000000000",
                                      "60/1000000000 ",
                                      "60.0/1000000000",
                                      "99999999999999999999/1000000000"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_EQ(motech_cvar_set(motech_engine_cvars(e), MOTECH_CVAR_ENGINE_TICK_RATE, bad[i]),
                 MOTECH_ERR_INVALID);
    }
}

/* Every entry point refuses or ignores a null engine. */
static void test_null_engine(void) {
    CHECK_EQ(motech_engine_boot(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_advance(nullptr, 0.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_frame(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_pump_input(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_reload(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_reset_rng(nullptr), MOTECH_ERR_INVALID);
    CHECK_STR(motech_engine_contract_error(nullptr), "");
    motech_engine_shutdown(nullptr);
    motech_engine_destroy(nullptr);
}

/* A clock that reads NaN or infinity runs no tick, and the loop picks up once it is sane. */
static void test_hostile_clock(void) {
    static const double wild[] = {(double)NAN, (double)INFINITY};
    static const uint64_t rates[] = {37, 984};
    for (size_t i = 0; i < 2; i++) {
        Fake fake;
        memset(&fake, 0, sizeof(fake));
        MoTechEngine *e = make(&fake, rates[i], 0);
        Mod mod;
        memset(&mod, 0, sizeof(mod));
        MoTechGameModApi api = mod_api(&mod);
        CHECK_EQ(reg_mod(e, &api), MOTECH_OK);
        CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
        CHECK_EQ(motech_engine_frame(e), 0);
        fake.now = wild[i];
        CHECK(motech_engine_frame(e) <= 0);
        CHECK_EQ(mod.ticks, 0);
        CHECK_EQ(motech_engine_alpha(e), 0.0);
        fake.now = 1.0;
        CHECK(motech_engine_frame(e) <= 0); /* the reading after the wild one only resyncs */
        CHECK_EQ(mod.ticks, 0);
        fake.now = 1.0 + 1.5 / (double)rates[i];
        CHECK_EQ(motech_engine_frame(e), 1);

        /* a step cap of 0 selects 8, and even the largest delta stops there */
        CHECK_EQ(motech_engine_advance(e, DBL_MAX), 8);
        CHECK_EQ(motech_engine_alpha(e), 0.0);
        CHECK_EQ(motech_engine_tick_count(e), 9u);

        /* absurd rates are refused and nothing waits for the next tick */
        CHECK_EQ(motech_engine_set_tick_rate(e, (MoTechTickRate){984, 0}), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_engine_set_tick_rate(e, (MoTechTickRate){0, 0}), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_engine_set_tick_rate(e, (MoTechTickRate){UINT64_MAX, UINT64_MAX}),
                 MOTECH_ERR_INVALID);
        settle(e);
        CHECK(motech_tick_rate_equal(motech_engine_tick_rate(e), per_second(rates[i])));
        CHECK_EQ(motech_engine_register_plugin(e, nullptr), MOTECH_ERR_INVALID);
        motech_engine_destroy(e);
        CHECK(make(&fake, 0, 4) == nullptr);
    }
}

/* A config or a GameMod table with a bad size prefix is refused. */
static void test_table_refusals(void) {
    MoTechEngineConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    CHECK(motech_engine_create(&cfg) == nullptr);
    Fake fake;
    memset(&fake, 0, sizeof(fake));
    Mod mod;
    memset(&mod, 0, sizeof(mod));
    MoTechEngine *e = make(&fake, 60, 8);
    MoTechGameModApi api = mod_api(&mod);
    MoTechPluginInfo info =
        plugin_of(MOTECH_PLUGIN_GAMEMOD, "mod", &api, sizeof(MoTechTableHeader));
    CHECK_EQ(motech_engine_register_plugin(e, &info), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_CONTRACT);
    CHECK(strstr(motech_engine_contract_error(e), "api_size") != nullptr);
    CHECK_EQ(motech_plugin_unregister(motech_engine_plugins(e), MOTECH_PLUGIN_GAMEMOD), MOTECH_OK);
    api.table.abi_version = 0;
    CHECK_EQ(reg_mod(e, &api), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_VERSION);
    CHECK_EQ(mod.inits, 0);
    motech_engine_destroy(e);
}

static void test_live_reconfigure(void) {
    Fake fake;
    memset(&fake, 0, sizeof(fake));
    MoTechEngine *e = make(&fake, 64, 8);
    Mod mod;
    memset(&mod, 0, sizeof(mod));
    MoTechGameModApi api = mod_api(&mod);
    api.reload = mod_reload;
    api.reconfigure = mod_reconfigure;
    CHECK_EQ(reg_mod(e, &api), MOTECH_OK);
    CHECK(motech_tick_rate_equal(motech_engine_tick_rate(e), per_second(64)));
    CHECK_EQ(motech_engine_reload(e), MOTECH_ERR_INVALID); /* not booted */
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);

    /* the setter retimes the loop, keeps the alpha and mirrors into the cvar */
    CHECK_EQ(motech_engine_advance(e, 0.5 / 64.0), 0);
    CHECK_NEAR(motech_engine_alpha(e), 0.5, 1e-9);
    CHECK_EQ(motech_engine_set_tick_rate(e, per_second(30)), MOTECH_OK);
    CHECK(motech_tick_rate_equal(motech_engine_tick_rate(e), per_second(64))); /* it waits */
    settle(e);
    CHECK(motech_tick_rate_equal(motech_engine_tick_rate(e), per_second(30)));
    CHECK_NEAR(motech_engine_fixed_dt(e), 1.0 / 30.0, 1e-12);
    CHECK_NEAR(motech_engine_alpha(e), 0.5, 1e-9);
    CHECK_EQ(mod.reconfigs, 1);
    CHECK(motech_tick_rate_equal(mod.last_rate, per_second(30)));
    CHECK_STR(test_cvar(motech_engine_cvars(e), MOTECH_CVAR_ENGINE_TICK_RATE)->string,
              "30/1000000000");
    CHECK_EQ(motech_engine_advance(e, 1.0 / 30.0), 1);

    /* a set of the cvar retimes the loop the same way */
    CHECK_EQ(motech_console_exec(motech_engine_console(e), "set engine.tick_rate 120/1000000000"),
             MOTECH_OK);
    settle(e);
    CHECK(motech_tick_rate_equal(motech_engine_tick_rate(e), per_second(120)));
    CHECK_EQ(mod.reconfigs, 2);
    CHECK(motech_tick_rate_equal(mod.last_rate, per_second(120)));
    uint64_t ticks = motech_engine_tick_count(e);
    CHECK_EQ(motech_engine_advance(e, 1.0 / 120.0 * 3.0), 3);
    CHECK_EQ(motech_engine_tick_count(e) - ticks, 3u);

    /* refused rates change nothing */
    check_refused_rates(e);
    CHECK(motech_tick_rate_equal(motech_engine_tick_rate(e), per_second(120)));
    CHECK_EQ(mod.reconfigs, 2);

    /* the reload hook reaches the GameMod with the host */
    mod.host = nullptr;
    CHECK_EQ(motech_engine_reload(e), MOTECH_OK);
    CHECK_EQ(mod.reloads, 1);
    CHECK(mod.host == motech_engine_host(e));
    motech_engine_destroy(e);

    /* a GameMod without the optional hooks still boots, and a reload says so */
    e = make(&fake, 60, 8);
    Mod plain;
    memset(&plain, 0, sizeof(plain));
    MoTechGameModApi plain_api = mod_api(&plain);
    CHECK_EQ(reg_mod(e, &plain_api), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK_EQ(motech_engine_reload(e), MOTECH_ERR_UNSUPPORTED);
    CHECK_EQ(motech_engine_set_tick_rate(e, per_second(90)), MOTECH_OK);
    settle(e);
    CHECK(motech_tick_rate_equal(motech_engine_tick_rate(e), per_second(90)));
    motech_engine_destroy(e);

    /* a configured rate outside the live range is refused at creation */
    CHECK(make(&fake, 5000, 4) == nullptr);
}

/* A Pack that answers an empty script with no buffer at all. */
static int empty_read(void *self, const char *path, void **data, size_t *size) {
    (void)self;
    (void)path;
    *data = nullptr;
    *size = 0;
    return MOTECH_OK;
}

/* A table whose api_size ends before a callback is never called through, and an empty file runs. */
static void test_plugin_seams(void) {
    Fake fake;
    memset(&fake, 0, sizeof(fake));
    MoTechEngine *e = make(&fake, 37, 8);
    Mod mod;
    memset(&mod, 0, sizeof(mod));
    MoTechGameModApi api = mod_api(&mod);
    CHECK_EQ(reg_mod(e, &api), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    const MoTechHost *h = motech_engine_host(e);

    MoTechPackApi pack = {nullptr, pack_exists, pack_read, pack_release};
    MoTechPluginInfo pinfo =
        plugin_of(MOTECH_PLUGIN_PACK, "short", &pack, offsetof(MoTechPackApi, release));
    CHECK_EQ(motech_engine_register_plugin(e, &pinfo), MOTECH_OK);
    void *data = nullptr;
    size_t size = 0;
    CHECK_EQ(h->pack_exists(h, "data/x.json"), 0);
    int read = h->pack_read(h, "data/x.json", &data, &size);
    CHECK_EQ(read, MOTECH_ERR_NOT_FOUND);
    if (read == MOTECH_OK) {
        pack_release(nullptr, data);
    }

    Feed feed;
    memset(&feed, 0, sizeof(feed));
    feed.count = 1;
    MoTechInputApi input = {.self = &feed, .poll = feed_poll};
    MoTechPluginInfo iinfo =
        plugin_of(MOTECH_PLUGIN_INPUT, "short", &input, offsetof(MoTechInputApi, poll));
    CHECK_EQ(motech_engine_register_plugin(e, &iinfo), MOTECH_OK);
    CHECK_EQ(motech_engine_pump_input(e), MOTECH_ERR_CONTRACT);
    CHECK_EQ(feed.next, 0);

    CHECK_EQ(motech_plugin_unregister(motech_engine_plugins(e), MOTECH_PLUGIN_PACK), MOTECH_OK);
    pack.read = empty_read;
    pinfo = plugin_of(MOTECH_PLUGIN_PACK, "empty", &pack, sizeof(pack));
    CHECK_EQ(motech_engine_register_plugin(e, &pinfo), MOTECH_OK);
    fake.log[0] = 0;
    CHECK_EQ(h->cmd_exec(h, "exec data/empty.cfg"), MOTECH_OK);
    CHECK_STR(fake.log, "");
    motech_engine_destroy(e);
}

/* Notes the number of the last frame that the ring of the engine called a spike. */
static void note_spike(void *user, const MoTechFrameSample *sample) {
    *(uint64_t *)user = sample->frame + 1;
}

/* Every frame that renders reaches the ring, also while paused, until the ring is removed. */
static void test_frame_ring(void) {
    Fake fake;
    memset(&fake, 0, sizeof(fake));
    MoTechEngine *e = make(&fake, 984, 8);
    Mod mod;
    memset(&mod, 0, sizeof(mod));
    MoTechGameModApi api = mod_api(&mod);
    CHECK_EQ(reg_mod(e, &api), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);

    MoTechFrameSample samples[3];
    MoTechFrameRing ring;
    uint64_t spiked = 0;
    CHECK_EQ(motech_frame_ring_init(&ring, samples, 3, 0.025), MOTECH_OK);
    motech_frame_ring_set_hook(&ring, note_spike, &spiked);
    motech_engine_set_frame_ring(e, &ring);

    CHECK_EQ(motech_engine_advance(e, 1.5 / 984.0), 1);
    CHECK_EQ(spiked, 0u);
    CHECK_EQ(motech_engine_advance(e, 1.0 / 37.0), 8); /* the step cap drops the rest */
    CHECK_EQ(spiked, 2u);
    motech_engine_set_paused(e, true);
    CHECK_EQ(motech_engine_advance(e, 1.0 / 984.0), 0);
    CHECK_EQ(ring.frames, 3u);
    CHECK_EQ(ring.spikes, 1u);

    MoTechFrameSample got;
    CHECK_EQ(motech_frame_ring_sample(&ring, 2, &got), MOTECH_OK);
    CHECK_EQ(got.ticks, 1u);
    CHECK_NEAR(got.alpha, 0.5, 1e-5);
    CHECK_EQ(motech_frame_ring_sample(&ring, 1, &got), MOTECH_OK);
    CHECK_EQ(got.ticks, 8u);
    CHECK_EQ(got.seconds, 1.0 / 37.0);
    CHECK_EQ(got.alpha, 0.0);

    motech_engine_set_frame_ring(e, nullptr);
    CHECK_EQ(motech_engine_advance(e, 1.0 / 37.0), 0);
    CHECK_EQ(ring.frames, 3u);
    motech_engine_set_frame_ring(nullptr, &ring);
    motech_engine_destroy(e);
}

/* A booted engine on a fake clock. */
typedef struct Paced {
    Fake fake;
    Mod mod;
    MoTechGameModApi api;
    MoTechEngine *engine;
} Paced;

static void paced_boot(Paced *p) {
    memset(p, 0, sizeof(*p));
    p->engine = make(&p->fake, 60, 0);
    p->api = mod_api(&p->mod);
    CHECK_EQ(reg_mod(p->engine, &p->api), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(p->engine), MOTECH_OK);
    p->fake.now = 1000.0;
    CHECK_EQ(motech_engine_frame(p->engine), 0);
}

/* A wake up error for each frame, in seconds, up to 2 ms early or late. */
static const double LATE[] = {2.0e-3, -2.0e-3, 0.7e-3,   -0.057e-3,
                              1.6e-3, -1.1e-3, 0.004e-3, -2.0e-3};

static double woken(double shown, int frame) {
    return 1000.0 + shown + LATE[(size_t)frame % (sizeof(LATE) / sizeof(LATE[0]))];
}

/* The simulated seconds up to the picture that was drawn last. */
static double drawn_at(const Paced *p) {
    const uint64_t ticks = motech_engine_tick_count(p->engine);
    return ((double)ticks + motech_engine_alpha(p->engine)) * motech_engine_fixed_dt(p->engine);
}

/* Shows pictures at a rate and returns the worst step of the world, as a part of a period. */
static double worst_step(Paced *p, double hz, int frames) {
    double worst = 0.0;
    double before = 0.0;
    for (int f = 1; f <= frames; f++) {
        p->fake.now = woken(f / hz, f);
        CHECK(motech_engine_frame(p->engine) >= 0);
        const double now = drawn_at(p);
        if (f > frames / 2) {
            worst = fmax(worst, fabs((now - before) * hz - 1.0));
        }
        before = now;
    }
    return worst;
}

/* On a display with a fixed rate every picture moves the world alike, however late the loop is. */
static void test_even_pictures(void) {
    static const double rates[] = {30.0, 59.94, 60.0, 90.0, 120.0, 144.0};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        const int frames = (int)rates[i] * 8;
        Paced p;
        paced_boot(&p);
        CHECK(worst_step(&p, rates[i], frames) > 0.05); /* no period: 2 ms off is no even run */
        motech_engine_destroy(p.engine);
        paced_boot(&p);
        CHECK_EQ(motech_engine_set_picture_period(p.engine, 1e9 / rates[i]), MOTECH_OK);
        CHECK(worst_step(&p, rates[i], frames) < 0.02);
        CHECK_NEAR(drawn_at(&p), (double)frames / rates[i], 0.05);
        CHECK_NEAR(p.mod.last_dt, 1.0 / 60.0, 0.0);
        motech_engine_destroy(p.engine);
    }
}

/* At the tick rate each picture runs one tick, also after a stall that dropped time. */
static void test_picture_stall(void) {
    const double tick = 1.0 / 60.0;
    Paced p;
    paced_boot(&p);
    CHECK_EQ(motech_engine_set_picture_period(p.engine, tick * 1e9), MOTECH_OK);
    double shown = 0.0;
    for (int stall = 0; stall < 2; stall++) {
        shown += tick;
        p.fake.now = woken(shown, 0);
        CHECK(motech_engine_frame(p.engine) >= 0); /* it leaves the edge of the tick */
        bool one = true;
        for (int f = 1; f < 200; f++) {
            shown += tick;
            p.fake.now = woken(shown, f);
            one = motech_engine_frame(p.engine) == 1 && one;
        }
        CHECK(one);
        shown += 5.0;
        p.fake.now = woken(shown, 3);
        CHECK_EQ(motech_engine_frame(p.engine), 8);
        CHECK_EQ(motech_engine_alpha(p.engine), 0.0);
    }
    motech_engine_destroy(p.engine);
}

/* A minute of wake ups up to 0.84 ms off at the tick rate has no picture with no tick or two. */
static void test_one_tick_a_picture(void) {
    const double tick = 1.0 / 60.0;
    Paced p;
    paced_boot(&p);
    CHECK_EQ(motech_engine_set_picture_period(p.engine, tick * 1e9), MOTECH_OK);
    p.fake.now = 1000.0 + tick;
    CHECK(motech_engine_frame(p.engine) >= 0); /* it leaves the edge of the tick */
    int odd = 0;
    for (int f = 2; f <= 3600; f++) {
        const double shown = f * tick;
        p.fake.now = 1000.0 + shown + 0.42 * (woken(shown, f) - 1000.0 - shown);
        odd += motech_engine_frame(p.engine) != 1;
    }
    CHECK_EQ(odd, 0);
    motech_engine_destroy(p.engine);
}

/* A display at 120 or 50 Hz that names 60 still moves the world alike with every picture, and the
 * game keeps up with it. */
static void test_other_display(void) {
    static const double rates[] = {120.0, 50.0};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        const int frames = (int)rates[i] * 8;
        Paced p;
        paced_boot(&p);
        CHECK_EQ(motech_engine_set_picture_period(p.engine, 1e9 / 60.0), MOTECH_OK);
        CHECK(worst_step(&p, rates[i], frames) < 0.02);
        CHECK_NEAR(drawn_at(&p), (double)frames / rates[i], 0.03);
        motech_engine_destroy(p.engine);
    }
}

/* With no named period wake ups up to 0.84 ms off move no picture by more than a fiftieth. */
static void test_variable_display(void) {
    const double hz = 90.0;
    Paced p;
    paced_boot(&p);
    double worst = 0.0;
    double before = 0.0;
    for (int f = 1; f <= 720; f++) {
        const double shown = f / hz;
        p.fake.now = 1000.0 + shown + 0.42 * (woken(shown, f) - 1000.0 - shown);
        CHECK(motech_engine_frame(p.engine) >= 0);
        const double now = drawn_at(&p);
        worst = f > 60 ? fmax(worst, fabs((now - before) * hz - 1.0)) : 0.0;
        before = now;
    }
    CHECK(worst < 0.02);
    motech_engine_destroy(p.engine);
}

static void test_picture_period_refusals(void) {
    Paced p;
    paced_boot(&p);
    CHECK_EQ(motech_engine_set_picture_period(nullptr, 1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_set_picture_period(p.engine, -1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_set_picture_period(p.engine, (double)NAN), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_set_picture_period(p.engine, (double)INFINITY), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_set_picture_period(p.engine, 0.0), MOTECH_OK);
    motech_engine_destroy(p.engine);
}

int main(void) {
    test_begin();
    test_even_pictures();
    test_picture_stall();
    test_one_tick_a_picture();
    test_other_display();
    test_variable_display();
    test_picture_period_refusals();
    test_frame_ring();
    test_live_reconfigure();
    test_table_refusals();
    test_null_engine();
    test_hostile_clock();
    test_plugin_seams();
    Fake fake;
    memset(&fake, 0, sizeof(fake));

    /* defaults */
    MoTechEngine *d = motech_engine_create(nullptr);
    CHECK(d != nullptr);
    CHECK_NEAR(motech_engine_fixed_dt(d), 1.0 / 60.0, 1e-12);
    const MoTechHost *dh = motech_engine_host(d);
    double first = dh->clock(dh);
    CHECK(first > 0.0 && first < 1.0e9); /* time since the machine started, not since 1970 */
    CHECK(dh->clock(dh) >= first);
    CHECK_EQ(motech_engine_boot(d), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_engine_advance(d, 0.1), MOTECH_ERR_INVALID);
    motech_engine_destroy(d);

    /* boot without a mod, then with a failing init, then success */
    MoTechEngine *e = make(&fake, 64, 4);
    Mod mod;
    memset(&mod, 0, sizeof(mod));
    mod.fail_init = 1;
    MoTechGameModApi api = mod_api(&mod);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(reg_mod(e, &api), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_IO);
    CHECK(strstr(motech_engine_contract_error(e), "init failed") != nullptr);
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
    CHECK_EQ(mod.host->table.abi_version, (uint32_t)MOTECH_ABI_VERSION);
    CHECK(motech_tick_rate_equal(mod.host->tick_rate(mod.host), per_second(64)));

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
    e = make(&fake, 64, 0);
    MoTechGameModApi bare = {.table = MOTECH_TABLE_HEADER(MoTechGameModApi)};
    CHECK_EQ(reg_mod(e, &bare), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_CONTRACT);
    CHECK(strstr(motech_engine_contract_error(e), "init") != nullptr);
    CHECK_EQ(motech_engine_advance(e, step * 2), MOTECH_ERR_INVALID);
    motech_engine_destroy(e);

    /* host services */
    e = make(&fake, 64, 4);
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
    MoTechPluginInfo pinfo = plugin_of(MOTECH_PLUGIN_PACK, "fakepack", &pack, sizeof(pack));
    CHECK_EQ(motech_engine_register_plugin(e, &pinfo), MOTECH_OK);
    CHECK_EQ(h->pack_exists(h, "data/x.json"), 1);
    CHECK_EQ(h->pack_exists(h, "data/y.json"), 0);
    CHECK_EQ(h->pack_read(h, "data/x.json", &data, &size), MOTECH_OK);
    CHECK_EQ(size, 2u);
    CHECK_STR((const char *)data, "{}");
    h->pack_free(h, data);
    /* a pack file that fails to read is reported, not looked up somewhere else */
    fake.log[0] = 0;
    CHECK_EQ(h->cmd_exec(h, "exec data/torn.cfg"), MOTECH_OK);
    CHECK(strstr(fake.log, "io error") != nullptr);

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
    MoTechInputApi input = {.self = &feed, .poll = feed_poll};
    MoTechPluginInfo iinfo = plugin_of(MOTECH_PLUGIN_INPUT, "feed", &input, sizeof(input));
    CHECK_EQ(motech_engine_register_plugin(e, &iinfo), MOTECH_OK);
    mod.inputs = 0;
    CHECK_EQ(motech_engine_pump_input(e), 3);
    CHECK_EQ(mod.inputs, 0);
    settle(e);
    CHECK_EQ(mod.inputs, 3);
    CHECK_EQ(mod.last_code, 12u);
    CHECK_EQ(motech_engine_pump_input(e), 0);

    CHECK_EQ(motech_engine_register_plugin(nullptr, &iinfo), MOTECH_ERR_INVALID);
    motech_engine_destroy(e);
    return test_finish();
}

#include "fake_game.h"
#include "param.h"
#include "weird.h"

/*
 * The shared lighting checks on the software scene renderer: they pass on it, they give the same
 * frames beside an engine at any weird tick rate, and they fail a renderer that breaks a toggle.
 */

enum { FRAMES_MAX = 128 };

/* How the wrapped renderer breaks the contract. */
typedef enum Fault {
    FAULT_NONE,
    FAULT_STUCK_ON,   /* the toggle `bit` never goes off */
    FAULT_STUCK_OFF,  /* the toggle `bit` never goes on */
    FAULT_COUPLED,    /* switching the toggle `bit` off also drops the baked light */
    FAULT_LAX_TOGGLE, /* accepts a bit outside the toggles */
    FAULT_LAX_BAKE,   /* reports a refused bake as taken */
    FAULT_LAX_SCENE,  /* reports a toggle change inside a scene as taken */
    FAULT_DEAF_MESH,  /* reports a mesh as hidden and still draws it */
    FAULT_BARE_MESH,  /* hiding a mesh drops the baked light */
    FAULT_LAX_MESH,   /* reports a refused mesh as taken */
    FAULT_LOST_MESH,  /* a hidden mesh stays hidden in new geometry */
    FAULT_DRIFT       /* every other frame differs in one pixel */
} Fault;

/* A renderer around the software one that records its frames and may break. */
typedef struct Wrap {
    const MoTechSceneApi *inner;
    Fault fault;
    uint32_t bit;
    bool open;
    bool hid;             /* the blocker is hidden */
    MoTechEngine *engine; /* advanced once for every frame, may be nullptr */
    double frame_dt;
    uint64_t hashes[FRAMES_MAX];
    size_t frames;
} Wrap;

static int w_geometry(void *self, const MoTechSceneGeometry *geometry) {
    const Wrap *w = self;
    int rc = w->inner->set_geometry(w->inner->self, geometry);
    if (w->fault == FAULT_LOST_MESH && w->hid && geometry) {
        CHECK_EQ(w->inner->set_mesh_shown(w->inner->self, 1, false), MOTECH_OK);
    }
    return rc;
}

static int w_mesh(void *self, uint32_t mesh, bool shown) {
    Wrap *w = self;
    int rc = w->inner->set_mesh_shown(w->inner->self, mesh, shown || w->fault == FAULT_DEAF_MESH);
    if (rc == MOTECH_OK && mesh == 1) {
        w->hid = !shown;
    }
    if (rc == MOTECH_OK && w->fault == FAULT_BARE_MESH) {
        CHECK_EQ(w->inner->set_baked_light(w->inner->self, nullptr), MOTECH_OK);
    }
    return w->fault == FAULT_LAX_MESH ? MOTECH_OK : rc;
}

static int w_bake(void *self, const MoTechSceneBake *bake) {
    const Wrap *w = self;
    int rc = w->inner->set_baked_light(w->inner->self, bake);
    return w->fault == FAULT_LAX_BAKE ? MOTECH_OK : rc;
}

static int w_level(void *self, const MoTechLevelLight *level) {
    const Wrap *w = self;
    return w->inner->set_level_light(w->inner->self, level);
}

/* The toggles that the broken renderer sets in place of the wanted ones. */
static uint32_t broken_toggles(const Wrap *w, uint32_t toggles) {
    if (w->fault == FAULT_STUCK_ON) {
        return toggles | w->bit;
    }
    if (w->fault == FAULT_STUCK_OFF) {
        return toggles & ~w->bit;
    }
    if (w->fault == FAULT_COUPLED && (toggles & w->bit) == 0) {
        return toggles & ~(uint32_t)MOTECH_LIGHTING_BAKED;
    }
    return toggles;
}

static int w_lighting(void *self, uint32_t toggles) {
    const Wrap *w = self;
    if (w->fault == FAULT_LAX_TOGGLE) {
        toggles &= (uint32_t)MOTECH_LIGHTING_ALL;
    }
    if (w->fault == FAULT_LAX_SCENE && w->open) {
        return MOTECH_OK;
    }
    if ((toggles & ~(uint32_t)MOTECH_LIGHTING_ALL) == 0) {
        toggles = broken_toggles(w, toggles);
    }
    return w->inner->set_lighting(w->inner->self, toggles);
}

static int w_begin(void *self, uint32_t width, uint32_t height) {
    Wrap *w = self;
    if (w->engine) {
        CHECK(motech_engine_advance(w->engine, w->frame_dt) >= 0);
    }
    int rc = w->inner->begin_scene(w->inner->self, width, height);
    w->open = w->open || rc == MOTECH_OK;
    return rc;
}

static int w_camera(void *self, const MoTechSceneCamera *camera) {
    const Wrap *w = self;
    return w->inner->set_camera(w->inner->self, camera);
}

static int w_environment(void *self, const MoTechSceneEnvironment *environment) {
    const Wrap *w = self;
    return w->inner->set_environment(w->inner->self, environment);
}

static int w_light(void *self, const MoTechLight *light) {
    const Wrap *w = self;
    return w->inner->submit_light(w->inner->self, light);
}

static int w_instance(void *self, const MoTechSceneInstance *instance) {
    const Wrap *w = self;
    return w->inner->submit_instance(w->inner->self, instance);
}

static int w_end(void *self) {
    Wrap *w = self;
    w->open = false;
    return w->inner->end_scene(w->inner->self);
}

static int w_readback(void *self, uint8_t *out, size_t capacity, uint32_t *width,
                      uint32_t *height) {
    Wrap *w = self;
    int rc = w->inner->readback_rgba(w->inner->self, out, capacity, width, height);
    if (rc == MOTECH_OK && out) {
        if (w->fault == FAULT_DRIFT && w->frames % 2 != 0) {
            out[0] = (uint8_t)(out[0] ^ 1u);
        }
        if (w->frames < FRAMES_MAX) {
            w->hashes[w->frames] = motech_render_hash(out, capacity);
        }
        w->frames++;
    }
    return rc;
}

/* Runs the shared check through the wrapper and returns its status and report. */
static int judge(Wrap *wrap, MoTechConformance *report) {
    MoTechSoftScene *scene = motech_soft_scene_create();
    CHECK(scene != nullptr);
    wrap->inner = motech_soft_scene_api(scene);
    const MoTechSceneApi api = {wrap,    wrap->inner->limits, w_geometry, w_bake,    w_mesh,
                                w_level, w_lighting,          w_begin,    w_camera,  w_environment,
                                w_light, w_instance,          w_end,      w_readback};
    motech_conformance_init(report, nullptr, nullptr);
    int status = motech_conformance_lighting(report, &api);
    motech_soft_scene_destroy(scene);
    return status;
}

static void test_passes(Wrap *reference) {
    MoTechConformance report;
    CHECK_EQ(judge(reference, &report), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    CHECK(report.passed > 200u);
    CHECK(reference->frames > 64 && reference->frames <= FRAMES_MAX);
}

/* The frames beside an engine at the rate of the case match the ones without any engine. */
static bool same_at_rate(const MoTechParamCase *item, void *user) {
    const Wrap *reference = user;
    Env env;
    const Setup setup = {.fixed_hz = (double)item->hz, .side = SMALL_SIDE, .physics = true};
    MoTechEngine *engine = build(&env, &setup);
    CHECK_EQ(motech_engine_boot(engine), MOTECH_OK);
    /* at 1 hertz a frame takes a quarter of a tick, so that the engine ticks during the check */
    Wrap wrap = {.engine = engine, .frame_dt = item->hz == 1 ? 0.25 : 1.0 / WEIRD_HZ_HIGH};
    MoTechConformance report;
    int status = judge(&wrap, &report);
    bool ticked = env.game.ticks > 0;
    teardown(&env);
    return status == MOTECH_OK && ticked && wrap.frames == reference->frames &&
           memcmp(wrap.hashes, reference->hashes, wrap.frames * sizeof(wrap.hashes[0])) == 0;
}

static void test_tick_rates(Wrap *reference) {
    static const int rates[3] = {(int)WEIRD_HZ_HIGH, (int)WEIRD_HZ_LOW, 1};
    const MoTechParamTable table = {.rates = rates, .rate_count = 3};
    const MoTechParamRun run = {same_at_rate, motech_param_print, reference};
    CHECK(motech_param_ok(motech_param_run(&table, &run)));
}

static bool caught(Fault fault, uint32_t bit) {
    Wrap wrap = {.fault = fault, .bit = bit};
    MoTechConformance report;
    return judge(&wrap, &report) == MOTECH_ERR_CONTRACT && report.failed > 0 &&
           report.first_failure[0] != 0;
}

static void test_broken_renderers(void) {
    for (uint32_t bit = 1; bit <= (uint32_t)MOTECH_LIGHTING_EFFECT; bit <<= 1) {
        CHECK(caught(FAULT_STUCK_ON, bit));
        CHECK(caught(FAULT_STUCK_OFF, bit));
    }
    CHECK(caught(FAULT_COUPLED, MOTECH_LIGHTING_BUMP));
    CHECK(caught(FAULT_LAX_TOGGLE, 0));
    CHECK(caught(FAULT_LAX_BAKE, 0));
    CHECK(caught(FAULT_LAX_SCENE, 0));
    CHECK(caught(FAULT_DEAF_MESH, 0));
    CHECK(caught(FAULT_BARE_MESH, 0));
    CHECK(caught(FAULT_LAX_MESH, 0));
    CHECK(caught(FAULT_LOST_MESH, 0));
    CHECK(caught(FAULT_DRIFT, 0));
}

/* A renderer that already ran the check, and was left dark, draws the same frames again. */
static void test_reused_renderer(const Wrap *reference) {
    MoTechSoftScene *scene = motech_soft_scene_create();
    CHECK(scene != nullptr);
    Wrap wrap = {.inner = motech_soft_scene_api(scene)};
    const MoTechSceneApi api = {&wrap,   wrap.inner->limits, w_geometry, w_bake,    w_mesh,
                                w_level, w_lighting,         w_begin,    w_camera,  w_environment,
                                w_light, w_instance,         w_end,      w_readback};
    MoTechConformance first;
    MoTechConformance again;
    motech_conformance_init(&first, nullptr, nullptr);
    motech_conformance_init(&again, nullptr, nullptr);
    CHECK_EQ(motech_conformance_lighting(&first, &api), MOTECH_OK);
    CHECK_EQ(api.set_lighting(api.self, 0), MOTECH_OK);
    wrap.frames = 0;
    CHECK_EQ(motech_conformance_lighting(&again, &api), MOTECH_OK);
    CHECK_EQ(first.passed, again.passed);
    CHECK_EQ(wrap.frames, reference->frames);
    CHECK(memcmp(wrap.hashes, reference->hashes, wrap.frames * sizeof(wrap.hashes[0])) == 0);
    motech_soft_scene_destroy(scene);
}

static void test_refused_arguments(void) {
    MoTechSoftScene *scene = motech_soft_scene_create();
    CHECK(scene != nullptr);
    const MoTechSceneApi *api = motech_soft_scene_api(scene);
    MoTechSceneApi holed = *api;
    holed.set_lighting = nullptr;
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_lighting(nullptr, api), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_lighting_size(nullptr, api, 8, 8), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_lighting_size(&report, &holed, 8, 8), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_lighting_size(&report, nullptr, 8, 8), MOTECH_ERR_INVALID);
    const uint32_t bad[5] = {0, 1, MOTECH_RENDER_MAX_DIMENSION + 1u, UINT32_MAX - 1u, UINT32_MAX};
    for (size_t i = 0; i < 5; i++) {
        CHECK_EQ(motech_conformance_lighting_size(&report, api, bad[i], 8), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_conformance_lighting_size(&report, api, 8, bad[i]), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(report.passed + report.failed, 0u);
    CHECK_EQ(motech_conformance_lighting(&report, &holed), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_lighting(&report, nullptr), MOTECH_ERR_CONTRACT);
    motech_soft_scene_destroy(scene);
}

int main(void) {
    test_begin();
    make_game_files();
    Wrap reference = {0};
    test_passes(&reference);
    test_tick_rates(&reference);
    test_reused_renderer(&reference);
    test_broken_renderers();
    test_refused_arguments();
    memfs_free(&g_fs);
    return test_finish();
}

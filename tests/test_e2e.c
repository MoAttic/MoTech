#include "assets.h"
#include "motech/conformance.h"
#include "motech/engine.h"
#include "motech/input.h"
#include "motech/pack.h"
#include "motech/physics.h"
#include "motech/ui.h"
#include "ref_physics.h"

enum { KEY_FIRE = 42 };

/* A fake game mod: reads its config from the pack, owns a ragdoll, reacts to input. */
typedef struct Game {
    const MoTechPhysicsApi *physics;
    MoTechInputMap *map;
    int fire;
    char config[128];
    int ticks;
    int renders;
    int shots;
    double alpha;
    double tick_dt;
    MoTechRagdollId ragdoll;
    MoTechBodyId head;
    MoTechBodyId hips;
} Game;

static void cmd_shots(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    (void)argc;
    (void)argv;
    char text[32];
    snprintf(text, sizeof(text), "shots=%d", ((Game *)user)->shots);
    motech_console_print(con, text);
}

static int game_init(void *self, const MoTechHost *host) {
    Game *g = (Game *)self;
    host->cvar_register(host, "g_gravity", "0", MOTECH_CVAR_ARCHIVE);
    host->cmd_register(host, "shots", cmd_shots, g, "prints the shot count");

    void *data = nullptr;
    size_t size = 0;
    int rc = host->pack_read(host, "data/game.json", &data, &size);
    if (rc != MOTECH_OK) {
        return rc;
    }
    snprintf(g->config, sizeof(g->config), "%s", (const char *)data);
    host->pack_free(host, data);

    const MoTechPluginInfo *info = host->query_plugin(host, MOTECH_PLUGIN_PHYSICS);
    if (!info) {
        return MOTECH_ERR_NOT_FOUND;
    }
    g->physics = (const MoTechPhysicsApi *)info->api;
    MoTechBodyDesc b = {MOTECH_SHAPE_SPHERE, {0.5f, 0, 0}, {0, 0, 0}, 5.0f};
    MoTechRagdollJoint joints[2] = {{"hips", -1, b}, {"head", 0, b}};
    joints[1].body.position = motech_vec3(0, 2, 0);
    MoTechRagdollDesc desc = {joints, 2};
    g->ragdoll = g->physics->ragdoll_create(g->physics->self, &desc);
    if (!g->ragdoll) {
        return MOTECH_ERR_INVALID;
    }
    g->head = g->physics->ragdoll_bone(g->physics->self, g->ragdoll, "head");
    g->hips = g->physics->ragdoll_bone(g->physics->self, g->ragdoll, "hips");

    g->map = motech_input_create();
    g->fire = motech_input_define_action(g->map, "fire");
    MoTechInputSource key = {MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, KEY_FIRE};
    return motech_input_bind_action(g->map, g->fire, key);
}

static void game_shutdown(void *self) {
    Game *g = (Game *)self;
    g->physics->ragdoll_destroy(g->physics->self, g->ragdoll);
    motech_input_destroy(g->map);
    g->map = nullptr;
}

static void game_tick(void *self, double dt) {
    Game *g = (Game *)self;
    g->physics->step(g->physics->self, dt);
    g->tick_dt = dt;
    g->ticks++;
}

static void game_render(void *self, double alpha) {
    Game *g = (Game *)self;
    g->renders++;
    g->alpha = alpha;
    motech_input_begin_frame(g->map);
}

static void game_input(void *self, const MoTechInputEvent *ev) {
    Game *g = (Game *)self;
    motech_input_handle_event(g->map, ev);
    if (ev->value != 0.0f && motech_input_action_pressed(g->map, g->fire)) {
        int rc = motech_physics_hit_impulse(g->physics, motech_vec3(-10, 2, 0),
                                            motech_vec3(1, 0, 0), 50, 10, nullptr);
        g->shots += rc == 1 ? 1 : 0;
    }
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

static int noop_init(void *, const MoTechHost *) {
    return MOTECH_OK;
}
static void noop_shutdown(void *) {
}
static void noop_tick(void *, double) {
}
static void noop_render(void *, double) {
}
static void noop_input(void *, const MoTechInputEvent *) {
}

static void report_line(void *, const char *line) {
    fprintf(stderr, "%s\n", line);
}

typedef struct Env {
    MoTechEngine *engine;
    MoTechVfs *vfs;
    RefWorld *world;
    Game game;
    Feed feed;
    MoTechPackApi pack;
    MoTechPhysicsApi physics;
    MoTechInputApi input;
    MoTechGameModApi mod;
    int ref_physics_enabled;
} Env;

static void quiet_log(void *user, int level, const char *msg) {
    (void)user;
    (void)level;
    (void)msg;
}

static MoTechEngine *build(Env *env, const char *root, const char *const *mods, size_t mod_count,
                           int with_physics) {
    memset(env, 0, sizeof(*env));
    MoTechEngineConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.fixed_hz = 64.0;
    cfg.log = quiet_log;
    env->engine = motech_engine_create(&cfg);
    env->vfs = motech_vfs_create();
    CHECK_EQ(motech_vfs_mount(env->vfs, root, mods, mod_count), MOTECH_OK);

    motech_vfs_pack_api(env->vfs, &env->pack);
    MoTechPluginInfo pack_info = {MOTECH_PLUGIN_PACK, MOTECH_ABI_VERSION, "vfs", &env->pack};
    CHECK_EQ(motech_engine_register_plugin(env->engine, &pack_info), MOTECH_OK);

    if (with_physics) {
        env->world = ref_physics_create();
        ref_physics_api(env->world, &env->physics);
        MoTechPluginInfo p = {MOTECH_PLUGIN_PHYSICS, MOTECH_ABI_VERSION, "reference",
                              &env->physics};
        CHECK_EQ(motech_engine_register_plugin(env->engine, &p), MOTECH_OK);
    }

    env->input.self = &env->feed;
    env->input.poll = feed_poll;
    MoTechPluginInfo in = {MOTECH_PLUGIN_INPUT, MOTECH_ABI_VERSION, "scripted", &env->input};
    CHECK_EQ(motech_engine_register_plugin(env->engine, &in), MOTECH_OK);

    env->mod.self = &env->game;
    env->mod.init = game_init;
    env->mod.shutdown = game_shutdown;
    env->mod.tick = game_tick;
    env->mod.render = game_render;
    env->mod.on_input = game_input;
    MoTechPluginInfo gm = {MOTECH_PLUGIN_GAMEMOD, MOTECH_ABI_VERSION, "fake-game", &env->mod};
    CHECK_EQ(motech_engine_register_plugin(env->engine, &gm), MOTECH_OK);
    return env->engine;
}

static void teardown(Env *env) {
    motech_engine_destroy(env->engine);
    motech_vfs_destroy(env->vfs);
    ref_physics_destroy(env->world);
}

static void make_game_files(const char *root) {
    test_scratch(root);
    test_write_text(root, "base/data/game.json", "{\"title\":\"base\"}");
    test_write_png(root, "base/images/sprite.png");
    test_write_wav(root, "base/audio/shot.wav");
    test_write_mid(root, "base/music/loop.mid");
    test_write_text(root, "mods/override/data/game.json", "{\"title\":\"override\"}");
    test_write_text(root, "mods/override/data/extra.json", "{\"extra\":true}");
}

int main(int argc, char **argv) {
    if (argc < 2) {
        return 1;
    }
    const char *root = argv[1];
    make_game_files(root);
    double step = 1.0 / 64.0;

    /* boot, tick, interpolation alpha */
    Env env;
    MoTechEngine *e = build(&env, root, nullptr, 0, 1);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    Game *g = &env.game;
    CHECK(strstr(g->config, "\"base\"") != nullptr);
    CHECK(motech_cvar_find(motech_engine_cvars(e), "g_gravity") != nullptr);
    CHECK_EQ(motech_engine_advance(e, step * 3.5), 3);
    CHECK_EQ(g->ticks, 3);
    CHECK_NEAR(g->tick_dt, step, 1e-12);
    CHECK_NEAR(g->alpha, 0.5, 1e-9);
    CHECK_EQ(g->renders, 1);

    /* host console reaches mod commands and cvars */
    CHECK_EQ(motech_console_exec(motech_engine_console(e), "g_gravity -10; shots"), MOTECH_OK);
    CHECK_EQ(motech_cvar_find(motech_engine_cvars(e), "g_gravity")->integer, -10);

    /* ragdoll hit impulse: scripted fire key goes engine -> input plugin -> mod -> physics */
    env.feed.count = 2;
    env.feed.events[0] =
        (MoTechInputEvent){MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, KEY_FIRE, 1, 0, 0};
    env.feed.events[1] =
        (MoTechInputEvent){MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, KEY_FIRE, 0, 0, 0};
    MoTechBodyState head0, head1, hips1;
    env.physics.body_state(env.physics.self, g->head, &head0);
    CHECK_EQ(motech_engine_pump_input(e), 2);
    CHECK_EQ(g->shots, 1);
    env.physics.body_state(env.physics.self, g->head, &head1);
    CHECK_NEAR(head1.velocity.x, 2.0, 1e-5);              /* impulse 10 over mass 5 */
    CHECK_NEAR(head1.position.x, head0.position.x, 1e-9); /* moves on the next tick */
    CHECK_EQ(motech_engine_advance(e, step), 1);
    env.physics.body_state(env.physics.self, g->head, &head1);
    env.physics.body_state(env.physics.self, g->hips, &hips1);
    CHECK_NEAR(head1.position.x, 2.0 * step, 1e-6);
    CHECK_NEAR(hips1.velocity.x, 0.0, 1e-9);
    CHECK_EQ(motech_console_exec(motech_engine_console(e), "shots"), MOTECH_OK);
    teardown(&env);

    /* mod override: the layered pack decides what the mod reads */
    const char *mods[] = {"override"};
    e = build(&env, root, mods, 1, 1);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK(strstr(env.game.config, "\"override\"") != nullptr);
    CHECK(strstr(env.game.config, "\"base\"") == nullptr);
    const MoTechHost *host = motech_engine_host(e);
    CHECK_EQ(host->pack_exists(host, "data/extra.json"), 1);
    CHECK_EQ(host->pack_exists(host, "images/sprite.png"), 1); /* base assets stay visible */
    size_t problems = 99;
    CHECK_EQ(motech_vfs_validate(env.vfs, nullptr, nullptr, &problems), MOTECH_OK);
    CHECK_EQ(problems, 0u);
    CHECK_EQ(motech_engine_advance(e, step * 2.0), 2);
    teardown(&env);

    /* the same base without the mod does not see the extra file */
    e = build(&env, root, nullptr, 0, 1);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK_EQ(motech_engine_host(e)->pack_exists(motech_engine_host(e), "data/extra.json"), 0);
    teardown(&env);

    /* a mod that cannot find a required plugin fails to boot and never ticks */
    e = build(&env, root, nullptr, 0, 0);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_engine_advance(e, step), MOTECH_ERR_INVALID);
    CHECK_EQ(env.game.ticks, 0);
    env.game.physics = nullptr;
    teardown(&env);

    /* a mod that declares a newer ABI is refused */
    e = motech_engine_create(nullptr);
    MoTechGameModApi bare = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    MoTechPluginInfo future = {MOTECH_PLUGIN_GAMEMOD, MOTECH_ABI_VERSION + 1, "future", &bare};
    CHECK_EQ(motech_engine_register_plugin(e, &future), MOTECH_ERR_VERSION);
    motech_engine_destroy(e);

    /* ui math is part of the same umbrella */
    MoTechUiLayout layout;
    motech_ui_layout_compute(&layout, 1920, 1080, 5, 0);
    CHECK_NEAR(layout.safe.x, 96, 1e-3);

    /* the full conformance suite passes on a booted game with a mod layer */
    e = build(&env, root, mods, 1, 1);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    char scratch[1024];
    snprintf(scratch, sizeof(scratch), "%s_conformance", root);
    MoTechConformance report;
    motech_conformance_init(&report, report_line, nullptr);
    CHECK_EQ(motech_conformance_run_all(&report, e, scratch), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    CHECK(report.passed > 100u);
    CHECK_EQ(report.skipped, 0u);

    /* exec runs a script from the layered pack (written late: scripts are not canonical assets) */
    test_write_text(root, "base/data/boot.cfg", "g_gravity -3\necho booted");
    CHECK_EQ(motech_console_exec(motech_engine_console(e), "exec data/boot.cfg"), MOTECH_OK);
    CHECK_EQ(motech_cvar_find(motech_engine_cvars(e), "g_gravity")->integer, -3);

    /* console open captures input so the game never sees it, closing releases it */
    MoTechConsole *con = motech_engine_console(e);
    MoTechInputEvent fire = {MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, KEY_FIRE, 1, 0, 0};
    MoTechInputEvent toggle = {
        MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, MOTECH_CONSOLE_TOGGLE_CODE, 1, 0, 0};
    int shots = env.game.shots;
    env.feed = (Feed){{toggle, fire}, 2, 0};
    CHECK_EQ(motech_engine_pump_input(e), 2);
    CHECK(motech_console_is_open(con));
    CHECK_EQ(env.game.shots, shots);
    env.feed = (Feed){{toggle, fire}, 2, 0};
    CHECK_EQ(motech_engine_pump_input(e), 2);
    CHECK(!motech_console_is_open(con));
    CHECK_EQ(env.game.shots, shots + 1);

    /* a conformance run reports a damaged console */
    CHECK_EQ(motech_console_unregister(con, "toggle"), MOTECH_OK);
    MoTechConformance broken;
    motech_conformance_init(&broken, nullptr, nullptr);
    CHECK_EQ(motech_conformance_console(&broken, e), MOTECH_ERR_CONTRACT);
    CHECK(broken.failed > 0);
    CHECK(broken.first_failure[0] != 0);
    teardown(&env);

    /* boot refuses a missing console command, before any game code runs */
    e = build(&env, root, nullptr, 0, 1);
    CHECK_EQ(motech_console_unregister(motech_engine_console(e), "help"), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_CONSOLE);
    CHECK(strstr(motech_engine_contract_error(e), "console") != nullptr);
    CHECK_EQ(env.game.config[0], 0);
    CHECK_EQ(motech_engine_advance(e, step), MOTECH_ERR_INVALID);
    teardown(&env);

    /* boot refuses a GameMod that leaves any callback out */
    static const char *const names[] = {"init", "shutdown", "tick", "render", "on_input"};
    for (size_t i = 0; i < 5; i++) {
        e = motech_engine_create(nullptr);
        MoTechGameModApi api = {nullptr,   noop_init,   noop_shutdown,
                                noop_tick, noop_render, noop_input};
        CHECK_EQ(motech_engine_register_plugin(
                     e, &(MoTechPluginInfo){MOTECH_PLUGIN_GAMEMOD, MOTECH_ABI_VERSION, "n", &api}),
                 MOTECH_OK);
        switch (i) {
        case 0:
            api.init = nullptr;
            break;
        case 1:
            api.shutdown = nullptr;
            break;
        case 2:
            api.tick = nullptr;
            break;
        case 3:
            api.render = nullptr;
            break;
        default:
            api.on_input = nullptr;
            break;
        }
        CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_CONTRACT);
        CHECK(strstr(motech_engine_contract_error(e), names[i]) != nullptr);
        motech_engine_destroy(e);
    }

    /* the complete no-op GameMod boots, proving the checks are the only gate */
    e = motech_engine_create(nullptr);
    MoTechGameModApi full = {nullptr, noop_init, noop_shutdown, noop_tick, noop_render, noop_input};
    CHECK_EQ(motech_engine_register_plugin(
                 e, &(MoTechPluginInfo){MOTECH_PLUGIN_GAMEMOD, MOTECH_ABI_VERSION, "ok", &full}),
             MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK_STR(motech_engine_contract_error(e), "");
    motech_engine_destroy(e);

    /* an ABI mismatch never reaches boot: another major or a newer minor is refused */
    e = motech_engine_create(nullptr);
    MoTechPluginInfo major = {MOTECH_PLUGIN_GAMEMOD, MOTECH_ABI_VERSION + (1u << 16), "major",
                              &full};
    CHECK_EQ(motech_engine_register_plugin(e, &major), MOTECH_ERR_VERSION);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_NOT_FOUND);
    motech_engine_destroy(e);
    return test_finish();
}

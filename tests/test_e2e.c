#include "fake_game.h"
#include "stateless.h"

static const char *const g_mods[] = {"override"};
static const Setup g_base = {.fixed_hz = 64.0, .side = FULL_SIDE, .physics = true};
static const Setup g_override = {
    .fixed_hz = 64.0, .side = FULL_SIDE, .physics = true, .mods = g_mods, .mod_count = 1};
static const Setup g_no_physics = {.fixed_hz = 64.0, .side = FULL_SIDE};
static constexpr double STEP = 1.0 / 64.0;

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
static void noop_reseed(void *, uint64_t) {
}

/* A complete GameMod that does nothing. */
static MoTechGameModApi noop_mod(void) {
    return (MoTechGameModApi){.table = MOTECH_TABLE_HEADER(MoTechGameModApi),
                              .init = noop_init,
                              .shutdown = noop_shutdown,
                              .tick = noop_tick,
                              .render = noop_render,
                              .on_input = noop_input,
                              .reseed = noop_reseed,
                              .state = no_state,
                              .on_event = no_event};
}

static void test_play(void) {
    /* boot, tick, interpolation alpha */
    Env env;
    MoTechEngine *e = build(&env, &g_base);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    Game *g = &env.game;
    CHECK(strstr(g->config, "\"base\"") != nullptr);
    CHECK(motech_cvar_find(motech_engine_cvars(e), "g_gravity") != nullptr);
    CHECK_EQ(motech_engine_advance(e, STEP * 3.5), 3);
    CHECK_EQ(g->ticks, 3);
    CHECK_NEAR(g->tick_dt, STEP, 1e-12);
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
    CHECK_EQ(g->physics->body_state(g->world, g->head, &head0), MOTECH_OK);
    CHECK_EQ(motech_engine_pump_input(e), 2);
    CHECK_EQ(g->shots, 0); /* the key waits for the next tick */
    CHECK_EQ(g->physics->body_state(g->world, g->head, &head1), MOTECH_OK);
    CHECK_NEAR(head1.velocity.x, head0.velocity.x, 1e-9);
    CHECK_EQ(motech_engine_advance(e, STEP), 1);
    CHECK_EQ(g->shots, 1);
    CHECK_EQ(g->physics->body_state(g->world, g->head, &head1), MOTECH_OK);
    CHECK_NEAR(head1.velocity.x, 2.0, 1e-5); /* impulse 10 over mass 5 */
    CHECK_EQ(g->physics->body_state(g->world, g->hips, &hips1), MOTECH_OK);
    CHECK_NEAR(head1.position.x, 2.0 * STEP, 1e-6);
    CHECK_NEAR(hips1.velocity.x, 0.0, 1e-9);
    CHECK_EQ(motech_console_exec(motech_engine_console(e), "shots"), MOTECH_OK);

    /* the HUD went through the Renderer plugin: bar and panel are in the frame */
    CHECK(g->frames_drawn >= 1);
    uint8_t shot[64 * 64 * 4];
    uint32_t sw = 0, sh = 0;
    CHECK_EQ(env.gfx_info.kind, (uint32_t)MOTECH_PLUGIN_RENDERER);
    CHECK_EQ(g->renderer->readback_rgba(g->renderer->self, shot, sizeof(shot), &sw, &sh),
             MOTECH_OK);
    CHECK_EQ(sw, 64u);
    CHECK_EQ(sh, 64u);
    CHECK_EQ(shot[((size_t)10 * 64 + 10) * 4], 200); /* the red bar */
    CHECK_EQ(shot[((size_t)40 * 64 + 20) * 4], 20);  /* the panel center */
    CHECK_EQ(shot[((size_t)26 * 64 + 20) * 4], 90);  /* the panel edge */
    CHECK_EQ(shot[((size_t)25 * 64 + 5) * 4], 255);  /* the panel corner */
    CHECK_EQ(shot[((size_t)60 * 64 + 60) * 4], 0);   /* clear color */
    CHECK_EQ(g->frame_hash, motech_render_hash(shot, sizeof(shot)));

    /* the shot played a voice on the Audio plugin and the volume cvars are live */
    CHECK_EQ(motech_soft_mixer_active_voices(env.mixer), 1u);
    int16_t pcm[16];
    CHECK_EQ(g->audio->mix_frames(g->audio->self, pcm, 8), 8);
    CHECK(pcm[0] > 0 && pcm[0] == pcm[1]);
    CHECK_EQ(motech_console_exec(motech_engine_console(e), "s_volume 0"), MOTECH_OK);
    CHECK(env.audio_info.kind == MOTECH_PLUGIN_AUDIO);
    CHECK(motech_cvar_find(motech_engine_cvars(e), "s_musicvolume") != nullptr);
    teardown(&env);
}

static void test_mod_layers(void) {
    /* mod override: the layered pack decides what the mod reads */
    Env env;
    MoTechEngine *e = build(&env, &g_override);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK(strstr(env.game.config, "\"override\"") != nullptr);
    CHECK(strstr(env.game.config, "\"base\"") == nullptr);
    const MoTechHost *host = motech_engine_host(e);
    CHECK_EQ(host->pack_exists(host, "data/extra.json"), 1);
    CHECK_EQ(host->pack_exists(host, "images/sprite.png"), 1); /* base assets stay visible */
    size_t problems = 99;
    CHECK_EQ(motech_vfs_validate(env.vfs, nullptr, nullptr, &problems), MOTECH_OK);
    CHECK_EQ(problems, 0u);
    CHECK_EQ(motech_engine_advance(e, STEP * 2.0), 2);
    teardown(&env);

    /* the same base without the mod does not see the extra file */
    e = build(&env, &g_base);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK_EQ(motech_engine_host(e)->pack_exists(motech_engine_host(e), "data/extra.json"), 0);
    teardown(&env);
}

static void test_missing_plugin(void) {
    /* a mod that cannot find a required plugin fails to boot and never ticks */
    Env env;
    MoTechEngine *e = build(&env, &g_no_physics);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_engine_advance(e, STEP), MOTECH_ERR_INVALID);
    CHECK_EQ(env.game.ticks, 0);
    env.game.physics = nullptr;
    teardown(&env);
}

static void test_refused_abi(void) {
    /* a mod that declares a newer ABI is refused */
    MoTechEngine *e = motech_engine_create(nullptr);
    MoTechGameModApi bare = {.table = MOTECH_TABLE_HEADER(MoTechGameModApi)};
    MoTechPluginInfo future = plugin(MOTECH_PLUGIN_GAMEMOD, "future", &bare, sizeof(bare));
    future.table.abi_version = MOTECH_ABI_VERSION + 1;
    CHECK_EQ(motech_engine_register_plugin(e, &future), MOTECH_ERR_VERSION);
    motech_engine_destroy(e);

    /* an ABI mismatch never reaches boot: another major or a newer minor is refused */
    e = motech_engine_create(nullptr);
    MoTechGameModApi full = noop_mod();
    MoTechPluginInfo major = plugin(MOTECH_PLUGIN_GAMEMOD, "major", &full, sizeof(full));
    major.table.abi_version = MOTECH_ABI_VERSION + (1u << 16);
    CHECK_EQ(motech_engine_register_plugin(e, &major), MOTECH_ERR_VERSION);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_NOT_FOUND);
    motech_engine_destroy(e);
}

static void test_ui(void) {
    /* ui math is part of the same umbrella */
    MoTechUiLayout layout;
    motech_ui_layout_compute(&layout, 1920, 1080, 5, 0);
    CHECK_NEAR(layout.safe.x, 96, 1e-3);
}

static void test_refused_console(void) {
    /* boot refuses a missing console command, before any game code runs */
    Env env;
    MoTechEngine *e = build(&env, &g_base);
    CHECK_EQ(motech_console_unregister(motech_engine_console(e), "help"), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_CONSOLE);
    CHECK(strstr(motech_engine_contract_error(e), "console") != nullptr);
    CHECK_EQ(env.game.config[0], 0);
    CHECK_EQ(motech_engine_advance(e, STEP), MOTECH_ERR_INVALID);
    teardown(&env);
}

static void test_callbacks(void) {
    /* boot refuses a GameMod that leaves any callback out */
    static const char *const names[] = {"init",     "shutdown", "tick",  "render",
                                        "on_input", "reseed",   "state", "on_event"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        MoTechEngine *e = motech_engine_create(nullptr);
        MoTechGameModApi api = noop_mod();
        MoTechPluginInfo info = plugin(MOTECH_PLUGIN_GAMEMOD, "n", &api, sizeof(api));
        CHECK_EQ(motech_engine_register_plugin(e, &info), MOTECH_OK);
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
        case 4:
            api.on_input = nullptr;
            break;
        case 5:
            api.reseed = nullptr;
            break;
        case 6:
            api.state = nullptr;
            break;
        default:
            api.on_event = nullptr;
            break;
        }
        CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_CONTRACT);
        CHECK(strstr(motech_engine_contract_error(e), names[i]) != nullptr);
        motech_engine_destroy(e);
    }

    /* the complete no-op GameMod boots, proving the checks are the only gate */
    MoTechEngine *e = motech_engine_create(nullptr);
    MoTechGameModApi full = noop_mod();
    MoTechPluginInfo ok_info = plugin(MOTECH_PLUGIN_GAMEMOD, "ok", &full, sizeof(full));
    CHECK_EQ(motech_engine_register_plugin(e, &ok_info), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK_STR(motech_engine_contract_error(e), "");
    motech_engine_destroy(e);
}

static void test_saved_config(void) {
    /* config persistence: bind and cvars written by one run come back in the next */
    CHECK_EQ(g_fs.api.remove_all(g_fs.api.self, g_config_dir), MOTECH_OK);
    CHECK_EQ(motech_fs_mkdirs(&g_fs.api, g_config_dir), MOTECH_OK);
    Env env;
    MoTechEngine *e = build(&env, &g_base);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    MoTechConsole *cmd = motech_engine_console(e);
    CHECK_EQ(
        motech_console_exec(cmd, "g_gravity -4; bind f7 \"g_gravity -9\"; bind 9 \"echo nine\""),
        MOTECH_OK);
    MoTechInputEvent f7_down = {MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, 0x127, 1, 0, 0};
    MoTechInputEvent f7_up = {MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, 0x127, 0, 0, 0};
    MoTechInputEvent fire_down = {MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, KEY_FIRE, 1, 0, 0};
    env.feed = (Feed){{f7_down, f7_up, fire_down}, 3, 0};
    CHECK_EQ(motech_engine_pump_input(e), 3);
    CHECK_EQ(motech_cvar_find(motech_engine_cvars(e), "g_gravity")->integer, -9);
    CHECK_EQ(motech_engine_advance(e, STEP), 1);
    CHECK_EQ(env.game.inputs_seen, 1); /* the bound key never reached the GameMod */
    CHECK_EQ(env.game.shots, 1);       /* the unbound fire key did */
    CHECK_EQ(motech_console_exec(cmd, "writeconfig"), MOTECH_OK);
    char saved_path[1100];
    (void)snprintf(saved_path, sizeof(saved_path), "%s/config.cfg", g_config_dir);
    CHECK_EQ(memfs_kind(&g_fs, saved_path), MOTECH_FS_FILE);
    teardown(&env);

    e = build(&env, &g_base);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    cmd = motech_engine_console(e);
    CHECK_EQ(motech_cvar_find(motech_engine_cvars(e), "g_gravity")->integer, -9);
    CHECK_STR(motech_config_binding(motech_engine_config(e), "f7"), "g_gravity -9");
    CHECK_STR(motech_config_binding(motech_engine_config(e), "9"), "echo nine");
    CHECK_EQ(motech_console_exec(cmd, "g_gravity 0; unbindall; exec config.cfg"), MOTECH_OK);
    CHECK_EQ(motech_cvar_find(motech_engine_cvars(e), "g_gravity")->integer, -9);
    CHECK_EQ(motech_config_bind_count(motech_engine_config(e)), 2u);
    teardown(&env);
}

int main(void) {
    test_begin();
    make_game_files();
    test_play();
    test_mod_layers();
    test_missing_plugin();
    test_refused_abi();
    test_ui();
    test_refused_console();
    test_callbacks();
    test_saved_config();
    memfs_free(&g_fs);
    return test_finish();
}

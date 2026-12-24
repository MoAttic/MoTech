#include "memfs.h"
#include "motech/audio.h"
#include "motech/conformance.h"
#include "motech/engine.h"
#include "motech/input.h"
#include "motech/interp.h"
#include "motech/net.h"
#include "motech/pack.h"
#include "motech/physics.h"
#include "motech/render.h"
#include "motech/ui.h"
#include "motech/viewport.h"
#include "ref_animation.h"
#include "ref_physics.h"
#include "weird.h"

enum { KEY_FIRE = 42 };

/* The registry record of a plugin whose table is `size` bytes. */
static MoTechPluginInfo plugin(uint32_t kind, const char *name, const void *api, size_t size) {
    return (MoTechPluginInfo){.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                              .kind = kind,
                              .api_size = (uint32_t)size,
                              .name = name,
                              .api = api};
}

/* A rate of whole ticks per second. */
static MoTechTickRate per_second(double hz) {
    return (MoTechTickRate){(uint64_t)hz, MOTECH_NS_PER_SECOND};
}

/* A fake game mod: reads its config from the pack, owns a ragdoll, reacts to input. */
typedef struct Game {
    const MoTechPhysicsApi *physics;
    MoTechPhysicsWorld *world;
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
    const MoTechRendererApi *renderer;
    const MoTechAudioApi *audio;
    int frames_drawn;
    int inputs_seen;
    uint64_t frame_hash;
} Game;

/* A short looping tone the mod plays when it fires. */
static int16_t g_shot_samples[64];
static MoTechPcm g_shot_pcm = {g_shot_samples, 64, 1, 48000};
/* The in memory disk every engine and vfs of this test uses. */
static MemFs g_fs;
static const char g_root[] = "/mem/e2e";
static const char g_config_dir[] = "/mem/e2e_config";
static const char g_scratch[] = "/mem/e2e_conformance";

/* The fixed rate every engine of this test boots with. */
static double g_fixed_hz = 64.0;

static void cmd_shots(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    (void)argc;
    (void)argv;
    char text[32];
    (void)snprintf(text, sizeof(text), "shots=%d", ((Game *)user)->shots);
    motech_console_print(con, text);
}

/* Opens a world at the rate of the engine and puts the ragdoll of the player into it. */
static int game_make_ragdoll(Game *g, MoTechTickRate rate) {
    MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                  .tick_rate = rate,
                                  .max_bodies = 16,
                                  .max_ragdolls = 1,
                                  .max_speed = 25,
                                  .max_spin = 25,
                                  .max_kick = 15,
                                  .rest_speed = 0.05f,
                                  .rest_seconds = 0.5f};
    int rc = g->physics->world_create(g->physics->self, &config, &g->world);
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechBodyDesc b = {.shape = MOTECH_SHAPE_SPHERE,
                        .motion = MOTECH_MOTION_FREE,
                        .size = {0.5f, 0, 0},
                        .rotation = {0, 0, 0, 1},
                        .mass = 5.0f,
                        .group = 1,
                        .mask = 1};
    MoTechPose middle = {{0, 1, 0}, {0, 0, 0, 1}};
    MoTechPose below = {{0, -1, 0}, {0, 0, 0, 1}};
    MoTechRagdollJoint joints[2] = {
        {.bone = "hips", .parent = -1, .body = b},
        {.bone = "head",
         .parent = 0,
         .kind = MOTECH_JOINT_BALL,
         .body = b,
         .parent_frame = middle,
         .child_frame = below,
         .swing = 1},
    };
    joints[1].body.position = motech_vec3(0, 2, 0);
    MoTechRagdollDesc desc = {joints, 2};
    rc = g->physics->ragdoll_create(g->world, &desc, &g->ragdoll);
    if (rc != MOTECH_OK) {
        return rc;
    }
    rc = g->physics->ragdoll_bone(g->world, g->ragdoll, "head", &g->head);
    return rc != MOTECH_OK ? rc : g->physics->ragdoll_bone(g->world, g->ragdoll, "hips", &g->hips);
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
    (void)snprintf(g->config, sizeof(g->config), "%s", (const char *)data);
    host->pack_free(host, data);

    const MoTechPluginInfo *info = host->query_plugin(host, MOTECH_PLUGIN_PHYSICS);
    if (!info) {
        return MOTECH_ERR_NOT_FOUND;
    }
    g->physics = (const MoTechPhysicsApi *)info->api;
    const MoTechPluginInfo *rend = host->query_plugin(host, MOTECH_PLUGIN_RENDERER);
    const MoTechPluginInfo *aud = host->query_plugin(host, MOTECH_PLUGIN_AUDIO);
    if (!rend || !aud) {
        return MOTECH_ERR_NOT_FOUND;
    }
    g->renderer = (const MoTechRendererApi *)rend->api;
    g->audio = (const MoTechAudioApi *)aud->api;
    rc = game_make_ragdoll(g, host->tick_rate(host));
    if (rc != MOTECH_OK) {
        return rc;
    }

    g->map = motech_input_create();
    g->fire = motech_input_define_action(g->map, "fire");
    MoTechInputSource key = {MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, KEY_FIRE};
    return motech_input_bind_action(g->map, g->fire, key);
}

static void game_shutdown(void *self) {
    Game *g = (Game *)self;
    g->physics->world_destroy(g->world);
    g->world = nullptr;
    motech_input_destroy(g->map);
    g->map = nullptr;
}

static void game_tick(void *self, double dt) {
    Game *g = (Game *)self;
    CHECK_EQ(g->physics->step(g->world), MOTECH_OK);
    g->tick_dt = dt;
    g->ticks++;
}

static void game_render(void *self, double alpha) {
    Game *g = (Game *)self;
    g->renders++;
    g->alpha = alpha;
    motech_input_begin_frame(g->map);

    /* draw a small HUD through the Renderer plugin and keep the frame hash */
    const MoTechRendererApi *r = g->renderer;
    static const uint8_t hud[3 * 3 * 4] = {255, 255, 255, 255, 90, 90, 90, 255, 90, 90, 90, 255,
                                           90,  90,  90,  255, 20, 20, 20, 255, 90, 90, 90, 255,
                                           90,  90,  90,  255, 90, 90, 90, 255, 90, 90, 90, 255};
    MoTechImage image = {3, 3, hud};
    MoTechQuad bar = {{8, 8, 32, 8}, {0, 0, 0, 0}, nullptr, {200, 30, 30, 255}};
    MoTech9Slice panel = {
        {4, 24, 40, 30}, {4, 4, 4, 4}, &image, {1, 1, 1, 1}, {255, 255, 255, 255}};
    static uint8_t pixels[64 * 64 * 4];
    uint32_t w = 0, h = 0;
    if (r->begin_frame(r->self, 64, 64) == MOTECH_OK) {
        (void)r->clear(r->self, (MoTechColor){0, 0, 0, 255});
        (void)r->draw_quad(r->self, &bar);
        (void)r->draw_9slice(r->self, &panel);
        (void)r->end_frame(r->self);
        if (r->readback_rgba(r->self, pixels, sizeof(pixels), &w, &h) == MOTECH_OK) {
            g->frame_hash = motech_render_hash(pixels, sizeof(pixels));
            g->frames_drawn++;
        }
    }
}

static void game_input(void *self, const MoTechInputEvent *ev) {
    Game *g = (Game *)self;
    g->inputs_seen++;
    motech_input_handle_event(g->map, ev);
    if (ev->value != 0.0f && motech_input_action_pressed(g->map, g->fire)) {
        MoTechPlayDesc shot = {&g_shot_pcm, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false};
        (void)g->audio->play_pcm(g->audio->self, &shot);
        MoTechRay ray = {{-10, 2, 0}, {1, 0, 0}, 50, 1};
        int rc = motech_physics_hit_impulse(g->physics, g->world, &ray, 10, nullptr);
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

/* The fake game draws no random numbers, so a seed changes nothing in it. */
static void game_reseed(void *, uint64_t) {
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
static void noop_reseed(void *, uint64_t) {
}

static void report_line(void *, const char *line) {
    (void)fprintf(stderr, "%s\n", line);
}

typedef struct Env {
    MoTechEngine *engine;
    MoTechVfs *vfs;
    RefAnimation *animation;
    MoTechNetLoopback *network;
    Game game;
    Feed feed;
    MoTechPackApi pack;
    MoTechAnimationApi animation_api;
    MoTechNetApi net;
    MoTechInputApi input;
    MoTechGameModApi mod;
    int ref_physics_enabled;
    MoTechSoftRenderer *gfx;
    MoTechSoftMixer *mixer;
    MoTechPluginInfo gfx_info;
    MoTechPluginInfo audio_info;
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
    cfg.table = (MoTechTableHeader)MOTECH_TABLE_HEADER(MoTechEngineConfig);
    cfg.tick_rate = per_second(g_fixed_hz);
    cfg.log = quiet_log;
    cfg.config_dir = g_config_dir;
    cfg.fs = &g_fs.api;
    env->engine = motech_engine_create(&cfg);
    env->vfs = motech_vfs_create();
    motech_vfs_set_fs(env->vfs, &g_fs.api);
    CHECK_EQ(motech_vfs_mount(env->vfs, root, mods, mod_count), MOTECH_OK);

    motech_vfs_pack_api(env->vfs, &env->pack);
    MoTechPluginInfo pack_info = plugin(MOTECH_PLUGIN_PACK, "vfs", &env->pack, sizeof(env->pack));
    CHECK_EQ(motech_engine_register_plugin(env->engine, &pack_info), MOTECH_OK);

    if (with_physics) {
        MoTechPluginInfo p =
            plugin(MOTECH_PLUGIN_PHYSICS, "reference", ref_physics_api(), sizeof(MoTechPhysicsApi));
        CHECK_EQ(motech_engine_register_plugin(env->engine, &p), MOTECH_OK);
        env->animation = ref_animation_create();
        CHECK(env->animation != nullptr);
        ref_animation_api(env->animation, &env->animation_api);
        MoTechPluginInfo a = plugin(MOTECH_PLUGIN_ANIMATION, "reference", &env->animation_api,
                                    sizeof(env->animation_api));
        CHECK_EQ(motech_engine_register_plugin(env->engine, &a), MOTECH_OK);
    }
    MoTechNetLoopbackConfig link = {.table = MOTECH_TABLE_HEADER(MoTechNetLoopbackConfig),
                                    .endpoint_count = 1};
    CHECK_EQ(motech_net_loopback_create(&link, &env->network), MOTECH_OK);
    CHECK_EQ(motech_net_loopback_api(env->network, 0, &env->net), MOTECH_OK);
    MoTechPluginInfo n = plugin(MOTECH_PLUGIN_NET, "loopback", &env->net, sizeof(env->net));
    CHECK_EQ(motech_engine_register_plugin(env->engine, &n), MOTECH_OK);

    /* the software reference renderer and mixer, as ordinary plugins */
    env->gfx = motech_soft_renderer_create();
    env->mixer = motech_soft_mixer_create(48000, motech_engine_cvars(env->engine));
    CHECK(env->gfx != nullptr && env->mixer != nullptr);
    env->gfx_info = plugin(MOTECH_PLUGIN_RENDERER, "soft-render",
                           motech_soft_renderer_api(env->gfx), sizeof(MoTechRendererApi));
    env->audio_info = plugin(MOTECH_PLUGIN_AUDIO, "soft-mixer", motech_soft_mixer_api(env->mixer),
                             sizeof(MoTechAudioApi));
    CHECK_EQ(motech_engine_register_plugin(env->engine, &env->gfx_info), MOTECH_OK);
    CHECK_EQ(motech_engine_register_plugin(env->engine, &env->audio_info), MOTECH_OK);

    env->input.self = &env->feed;
    env->input.poll = feed_poll;
    MoTechPluginInfo in = plugin(MOTECH_PLUGIN_INPUT, "scripted", &env->input, sizeof(env->input));
    CHECK_EQ(motech_engine_register_plugin(env->engine, &in), MOTECH_OK);

    env->mod.table = (MoTechTableHeader)MOTECH_TABLE_HEADER(MoTechGameModApi);
    env->mod.self = &env->game;
    env->mod.init = game_init;
    env->mod.shutdown = game_shutdown;
    env->mod.tick = game_tick;
    env->mod.render = game_render;
    env->mod.on_input = game_input;
    env->mod.reseed = game_reseed;
    MoTechPluginInfo gm = plugin(MOTECH_PLUGIN_GAMEMOD, "fake-game", &env->mod, sizeof(env->mod));
    CHECK_EQ(motech_engine_register_plugin(env->engine, &gm), MOTECH_OK);
    return env->engine;
}

static void teardown(Env *env) {
    motech_engine_destroy(env->engine);
    motech_soft_mixer_destroy(env->mixer);
    motech_soft_renderer_destroy(env->gfx);
    motech_vfs_destroy(env->vfs);
    motech_net_loopback_destroy(env->network);
    ref_animation_destroy(env->animation);
}

static void make_game_files(const char *root) {
    memfs_init(&g_fs);
    memfs_text(&g_fs, root, "base/data/game.json", "{\"title\":\"base\"}");
    memfs_png(&g_fs, root, "base/images/sprite.png");
    memfs_wav(&g_fs, root, "base/audio/shot.wav");
    memfs_mid(&g_fs, root, "base/music/loop.mid");
    memfs_text(&g_fs, root, "mods/override/data/game.json", "{\"title\":\"override\"}");
    memfs_text(&g_fs, root, "mods/override/data/extra.json", "{\"extra\":true}");
}

/* A booted game at one weird fixed rate, driven by a render of another rate, with no table. */
static void run_weird_rate(const char *root, double fixed_hz, double render_hz, double seconds) {
    Env env;
    g_fixed_hz = fixed_hz;
    MoTechEngine *e = build(&env, root, nullptr, 0, 1);
    g_fixed_hz = 64.0;
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK_NEAR(motech_tick_rate_hz(motech_engine_tick_rate(e)), fixed_hz, 1e-9);
    double frame_count = ceil(render_hz * seconds);
    uint64_t frames = (uint64_t)frame_count;
    double frame_dt = 1.0 / render_hz;
    for (uint64_t f = 0; f < frames; f++) {
        CHECK(motech_engine_advance(e, frame_dt) >= 0);
        CHECK(env.game.alpha >= 0.0 && env.game.alpha < 1.0);
    }
    double simulated = (double)frames * frame_dt;
    CHECK_NEAR((double)env.game.ticks, floor(simulated * fixed_hz), 1.0);
    CHECK_NEAR(env.game.tick_dt * fixed_hz, 1.0, 1e-12);
    CHECK_EQ((uint64_t)env.game.renders, frames);
    CHECK_EQ((uint64_t)env.game.frames_drawn, frames);
    teardown(&env);
}

/* Layout, viewport and interpolation math at the largest and the oddest surfaces. */
static void check_weird_math(void) {
    for (unsigned i = 0; i < WEIRD_SURFACES + 3; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
        double percent = weird_fraction(i + 40) * (double)MOTECH_UI_MAX_SAFE_PERCENT;
        MoTechUiLayout layout;
        motech_ui_layout_compute(&layout, w, h, (float)percent, 0.0f);
        CHECK_REL(layout.safe.x, (double)w * percent / 100.0, 5e-5);
        CHECK_REL(layout.safe.y, (double)h * percent / 100.0, 5e-5);
        CHECK_REL(2.0 * wd(layout.safe.x) + wd(layout.safe.w), w, 5e-5);

        MoTechViewportRect fit = {0, 0, 0, 0};
        CHECK_EQ(motech_viewport_fit(w, h, layout.safe.w / layout.safe.h, &fit), MOTECH_OK);
        CHECK_REL(wd(fit.w) / wd(fit.h), wd(layout.safe.w) / wd(layout.safe.h), 5e-5);
        CHECK(wd(fit.w) <= wd(w) * (1.0 + 1e-6) && wd(fit.h) <= wd(h) * (1.0 + 1e-6));

        /* the engine alpha at a weird rate drives the interpolation of an x position over w */
        double alpha = weird_fraction(i + 80);
        float at = 0.0f;
        CHECK_EQ(motech_interp_scalar(0.0f, w, alpha, &at), MOTECH_OK);
        CHECK_REL(at, alpha * (double)w, 5e-6);
    }
}

static void test_weird(const char *root) {
    check_weird_math();
    run_weird_rate(root, WEIRD_HZ_HIGH, 419.0, 0.15);
    run_weird_rate(root, WEIRD_HZ_LOW, WEIRD_HZ_HIGH, 0.15);
    run_weird_rate(root, 419.0, WEIRD_HZ_LOW * 13.0, 0.1);
    MoTechConformance report;
    motech_conformance_init(&report, report_line, nullptr);
    CHECK_EQ(motech_conformance_viewport(&report), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
}

int main(void) {
    test_begin();
    const char *root = g_root;
    make_game_files(root);
    double step = 1.0 / 64.0;
    for (size_t i = 0; i < 64; i++) {
        g_shot_samples[i] = (int16_t)(i % 2 ? -6000 : 6000);
    }
    CHECK_EQ(motech_fs_mkdirs(&g_fs.api, g_config_dir), MOTECH_OK);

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
    CHECK_EQ(g->physics->body_state(g->world, g->head, &head0), MOTECH_OK);
    CHECK_EQ(motech_engine_pump_input(e), 2);
    CHECK_EQ(g->shots, 1);
    CHECK_EQ(g->physics->body_state(g->world, g->head, &head1), MOTECH_OK);
    CHECK_NEAR(head1.velocity.x, 2.0, 1e-5);              /* impulse 10 over mass 5 */
    CHECK_NEAR(head1.position.x, head0.position.x, 1e-9); /* moves on the next tick */
    CHECK_EQ(motech_engine_advance(e, step), 1);
    CHECK_EQ(g->physics->body_state(g->world, g->head, &head1), MOTECH_OK);
    CHECK_EQ(g->physics->body_state(g->world, g->hips, &hips1), MOTECH_OK);
    CHECK_NEAR(head1.position.x, 2.0 * step, 1e-6);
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
    MoTechGameModApi bare = {.table = MOTECH_TABLE_HEADER(MoTechGameModApi)};
    MoTechPluginInfo future = plugin(MOTECH_PLUGIN_GAMEMOD, "future", &bare, sizeof(bare));
    future.table.abi_version = MOTECH_ABI_VERSION + 1;
    CHECK_EQ(motech_engine_register_plugin(e, &future), MOTECH_ERR_VERSION);
    motech_engine_destroy(e);

    /* ui math is part of the same umbrella */
    MoTechUiLayout layout;
    motech_ui_layout_compute(&layout, 1920, 1080, 5, 0);
    CHECK_NEAR(layout.safe.x, 96, 1e-3);

    /* the full conformance suite passes on a booted game with a mod layer */
    e = build(&env, root, mods, 1, 1);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    MoTechConformance report;
    motech_conformance_init(&report, report_line, nullptr);
    CHECK_EQ(motech_conformance_run_all(&report, e, g_scratch), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    CHECK(report.passed > 100u);
    CHECK_EQ(report.skipped, 0u);

    /* exec runs a script from the layered pack (written late: scripts are text assets below data)
     */
    memfs_text(&g_fs, root, "base/data/boot.cfg", "g_gravity -3\necho booted");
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
    static const char *const names[] = {"init", "shutdown", "tick", "render", "on_input", "reseed"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        e = motech_engine_create(nullptr);
        MoTechGameModApi api = {.table = MOTECH_TABLE_HEADER(MoTechGameModApi),
                                .init = noop_init,
                                .shutdown = noop_shutdown,
                                .tick = noop_tick,
                                .render = noop_render,
                                .on_input = noop_input,
                                .reseed = noop_reseed};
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
        default:
            api.reseed = nullptr;
            break;
        }
        CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_CONTRACT);
        CHECK(strstr(motech_engine_contract_error(e), names[i]) != nullptr);
        motech_engine_destroy(e);
    }

    /* the complete no-op GameMod boots, proving the checks are the only gate */
    e = motech_engine_create(nullptr);
    MoTechGameModApi full = {.table = MOTECH_TABLE_HEADER(MoTechGameModApi),
                             .init = noop_init,
                             .shutdown = noop_shutdown,
                             .tick = noop_tick,
                             .render = noop_render,
                             .on_input = noop_input,
                             .reseed = noop_reseed};
    MoTechPluginInfo ok_info = plugin(MOTECH_PLUGIN_GAMEMOD, "ok", &full, sizeof(full));
    CHECK_EQ(motech_engine_register_plugin(e, &ok_info), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK_STR(motech_engine_contract_error(e), "");
    motech_engine_destroy(e);

    /* an ABI mismatch never reaches boot: another major or a newer minor is refused */
    e = motech_engine_create(nullptr);
    MoTechPluginInfo major = plugin(MOTECH_PLUGIN_GAMEMOD, "major", &full, sizeof(full));
    major.table.abi_version = MOTECH_ABI_VERSION + (1u << 16);
    CHECK_EQ(motech_engine_register_plugin(e, &major), MOTECH_ERR_VERSION);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_NOT_FOUND);
    motech_engine_destroy(e);

    /* config persistence: bind and cvars written by one run come back in the next */
    CHECK_EQ(g_fs.api.remove_all(g_fs.api.self, g_config_dir), MOTECH_OK);
    CHECK_EQ(motech_fs_mkdirs(&g_fs.api, g_config_dir), MOTECH_OK);
    e = build(&env, root, nullptr, 0, 1);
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
    CHECK_EQ(env.game.inputs_seen, 1); /* the bound key never reached the GameMod */
    CHECK_EQ(env.game.shots, 1);       /* the unbound fire key did */
    CHECK_EQ(motech_console_exec(cmd, "writeconfig"), MOTECH_OK);
    char saved_path[1100];
    (void)snprintf(saved_path, sizeof(saved_path), "%s/config.cfg", g_config_dir);
    CHECK_EQ(memfs_kind(&g_fs, saved_path), MOTECH_FS_FILE);
    teardown(&env);

    e = build(&env, root, nullptr, 0, 1);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    cmd = motech_engine_console(e);
    CHECK_EQ(motech_cvar_find(motech_engine_cvars(e), "g_gravity")->integer, -9);
    CHECK_STR(motech_config_binding(motech_engine_config(e), "f7"), "g_gravity -9");
    CHECK_STR(motech_config_binding(motech_engine_config(e), "9"), "echo nine");
    CHECK_EQ(motech_console_exec(cmd, "g_gravity 0; unbindall; exec config.cfg"), MOTECH_OK);
    CHECK_EQ(motech_cvar_find(motech_engine_cvars(e), "g_gravity")->integer, -9);
    CHECK_EQ(motech_config_bind_count(motech_engine_config(e)), 2u);
    teardown(&env);

    /* weird sizes and rates: 984 Hz, 37 Hz and 20000 by 10984, 1337 by 777, 419 by 1999 */
    test_weird(root);
    memfs_free(&g_fs);
    return test_finish();
}

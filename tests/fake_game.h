#ifndef MOTECH_TEST_FAKE_GAME_H
#define MOTECH_TEST_FAKE_GAME_H

#include "memfs.h"
#include "motech/audio.h"
#include "motech/conformance.h"
#include "motech/engine.h"
#include "motech/input.h"
#include "motech/interp.h"
#include "motech/net.h"
#include "motech/pack.h"
#include "motech/physics.h"
#include "motech/physics_state.h"
#include "motech/render.h"
#include "motech/ui.h"
#include "motech/viewport.h"
#include "motech/ragdoll_anatomy.h"
#include "ref_animation.h"
#include "ref_physics.h"

/* The reference fake GameMod and the engine around it, shared by the end to end tests. */

enum { KEY_FIRE = 42, FULL_SIDE = 64, SMALL_SIDE = 16, EVENT_SHOT = 1 };
static constexpr size_t GAME_STATE_BYTES = 65536;

/* The registry record of a plugin whose table is `size` bytes. */
static inline MoTechPluginInfo plugin(uint32_t kind, const char *name, const void *api,
                                      size_t size) {
    return (MoTechPluginInfo){.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                              .kind = kind,
                              .api_size = (uint32_t)size,
                              .name = name,
                              .api = api};
}

/* A rate of whole ticks per second. */
static inline MoTechTickRate per_second(double hz) {
    return (MoTechTickRate){(uint64_t)hz, MOTECH_NS_PER_SECOND};
}

/* A fake game mod: reads its config from the pack, owns a ragdoll, reacts to input. The tick state
 * is the shot count, the input map and the world. Every other member only watches. */
typedef struct Game {
    const MoTechHost *host;
    MoTechPhysicsState world_state;
    MoTechStatePart parts[3];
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
    uint32_t side; /* the width and height of the frame it draws */
} Game;

/* A short looping tone the mod plays when it fires. */
static int16_t g_shot_samples[64];
static MoTechPcm g_shot_pcm = {g_shot_samples, 64, 1, 48000};
/* The in memory disk every engine and vfs of a test uses. */
static MemFs g_fs;
static const char g_root[] = "/mem/e2e";
static const char g_config_dir[] = "/mem/e2e_config";

static inline void cmd_shots(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    (void)argc;
    (void)argv;
    char text[32];
    test_format(text, sizeof(text), "shots=%d", ((Game *)user)->shots);
    motech_console_print(con, text);
}

/* Opens a world at the rate of the engine and puts the ragdoll of the player into it. */
static inline int game_make_ragdoll(Game *g, MoTechTickRate rate) {
    MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                  .tick_rate = rate,
                                  .max_bodies = 16,
                                  .max_ragdolls = 1,
                                  .threads = 1,
                                  .max_speed = 25,
                                  .max_spin = 25,
                                  .max_kick = 15,
                                  .rest_speed = 0.05f,
                                  .rest_seconds = 0.5f,
                                  .state_bytes = GAME_STATE_BYTES,
                                  .collision_steps = 1};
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
    const MoTechJointPlace neck = {.anatomy = MOTECH_ANATOMY_NECK,
                                   .parent = {{0, 0, 0}, {0, 0, 0, 1}},
                                   .child = {{0, 2, 0}, {0, 0, 0, 1}},
                                   .pivot = {0, 1, 0},
                                   .bone = {0, 1, 0},
                                   .along = {0, 1, 0},
                                   .bend = {0, 0, 1},
                                   .out = {1, 0, 0}};
    MoTechRagdollJoint joints[2] = {{.bone = "hips", .parent = -1, .body = b},
                                    {.bone = "head", .parent = 0, .body = b}};
    rc = motech_joint_bind(&neck, &joints[1]);
    if (rc != MOTECH_OK) {
        return rc;
    }
    joints[1].body.position = motech_vec3(0, 2, 0);
    MoTechRagdollDesc desc = {joints, 2};
    rc = g->physics->ragdoll_create(g->world, &desc, &g->ragdoll);
    if (rc != MOTECH_OK) {
        return rc;
    }
    rc = g->physics->ragdoll_bone(g->world, g->ragdoll, "head", &g->head);
    return rc != MOTECH_OK ? rc : g->physics->ragdoll_bone(g->world, g->ragdoll, "hips", &g->hips);
}

static inline int game_init(void *self, const MoTechHost *host) {
    Game *g = (Game *)self;
    g->host = host;
    host->cvar_register(host, "g_gravity", "0", MOTECH_CVAR_ARCHIVE);
    host->cmd_register(host, "shots", cmd_shots, g, "prints the shot count");

    void *data = nullptr;
    size_t size = 0;
    int rc = host->pack_read(host, "data/game.json", &data, &size);
    if (rc != MOTECH_OK) {
        return rc;
    }
    test_format(g->config, sizeof(g->config), "%s", (const char *)data);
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

static inline void game_shutdown(void *self) {
    Game *g = (Game *)self;
    g->physics->world_destroy(g->world);
    g->world = nullptr;
    motech_input_destroy(g->map);
    g->map = nullptr;
}

static inline void game_tick(void *self, double dt) {
    Game *g = (Game *)self;
    CHECK_EQ(g->physics->step(g->world), MOTECH_OK);
    motech_input_begin_frame(g->map); /* a press counts for the tick that it entered */
    g->tick_dt = dt;
    g->ticks++;
}

static inline void game_render(void *self, double alpha) {
    Game *g = (Game *)self;
    g->renders++;
    g->alpha = alpha;

    /* draw a small HUD through the Renderer plugin and keep the frame hash */
    const MoTechRendererApi *r = g->renderer;
    static const uint8_t hud[3 * 3 * 4] = {255, 255, 255, 255, 90, 90, 90, 255, 90, 90, 90, 255,
                                           90,  90,  90,  255, 20, 20, 20, 255, 90, 90, 90, 255,
                                           90,  90,  90,  255, 90, 90, 90, 255, 90, 90, 90, 255};
    MoTechImage image = {3, 3, hud};
    MoTechQuad bar = {{8, 8, 32, 8}, {0, 0, 0, 0}, nullptr, {200, 30, 30, 255}};
    MoTech9Slice panel = {
        {4, 24, 40, 30}, {4, 4, 4, 4}, &image, {1, 1, 1, 1}, {255, 255, 255, 255}};
    static uint8_t pixels[(size_t)FULL_SIDE * FULL_SIDE * 4];
    uint32_t w = 0, h = 0;
    if (r->begin_frame(r->self, g->side, g->side) == MOTECH_OK) {
        (void)r->clear(r->self, (MoTechColor){0, 0, 0, 255});
        (void)r->draw_quad(r->self, &bar);
        (void)r->draw_9slice(r->self, &panel);
        (void)r->end_frame(r->self);
        if (r->readback_rgba(r->self, pixels, sizeof(pixels), &w, &h) == MOTECH_OK) {
            g->frame_hash = motech_render_hash(pixels, (size_t)w * h * 4);
            g->frames_drawn++;
        }
    }
}

static inline void game_input(void *self, const MoTechInputEvent *ev) {
    Game *g = (Game *)self;
    g->inputs_seen++;
    motech_input_handle_event(g->map, ev);
    if (ev->value != 0.0f && motech_input_action_pressed(g->map, g->fire)) {
        const MoTechTickEvent shot = {.tick = g->host->tick(g->host), .kind = EVENT_SHOT};
        CHECK_EQ(g->host->emit(g->host, &shot), MOTECH_OK);
        MoTechRay ray = {{-10, 2, 0}, {1, 0, 0}, 50, 1};
        int rc = motech_physics_hit_impulse(g->physics, g->world, &ray, 10, nullptr);
        g->shots += rc == 1 ? 1 : 0;
    }
}

/* The sound of a shot follows the tick. */
static inline void game_event(void *self, const MoTechTickEvent *event) {
    Game *g = (Game *)self;
    if (event->kind == EVENT_SHOT) {
        MoTechPlayDesc shot = {.pcm = &g_shot_pcm, .audio_class = MOTECH_AUDIO_SFX, .gain = 1.0f};
        (void)g->audio->play_pcm(g->audio->self, &shot);
    }
}

static inline int shots_save(void *self, void *bytes, size_t capacity, size_t *size) {
    *size = sizeof(uint32_t);
    if (capacity < sizeof(uint32_t)) {
        return MOTECH_ERR_FULL;
    }
    motech_state_put_u32(bytes, (uint32_t)((const Game *)self)->shots);
    return MOTECH_OK;
}

static inline int shots_restore(void *self, const void *bytes, size_t size) {
    if (size != sizeof(uint32_t)) {
        return MOTECH_ERR_FORMAT;
    }
    ((Game *)self)->shots = (int)motech_state_get_u32(bytes);
    return MOTECH_OK;
}

static inline int shots_hash(void *self, uint64_t *out) {
    *out = (uint64_t)((const Game *)self)->shots;
    return MOTECH_OK;
}

static inline int game_state(void *self, MoTechStateSet *out) {
    Game *g = (Game *)self;
    g->parts[0] = (MoTechStatePart){.name = "game",
                                    .self = g,
                                    .max_bytes = sizeof(uint32_t),
                                    .save = shots_save,
                                    .restore = shots_restore,
                                    .hash = shots_hash};
    g->world_state = (MoTechPhysicsState){g->physics, g->world, GAME_STATE_BYTES};
    int rc = motech_input_state_part(g->map, &g->parts[1]);
    *out = (MoTechStateSet){.parts = g->parts, .count = 3};
    return rc == MOTECH_OK ? motech_physics_state_part(&g->world_state, &g->parts[2]) : rc;
}

typedef struct Feed {
    MoTechInputEvent events[4];
    int count;
    int next;
} Feed;

static inline int feed_poll(void *self, MoTechInputEvent *out) {
    Feed *f = (Feed *)self;
    if (f->next >= f->count) {
        return 0;
    }
    *out = f->events[f->next++];
    return 1;
}

/* The fake game draws no random numbers, so a seed changes nothing in it. */
static inline void game_reseed(void *, uint64_t) {
}

static inline void report_line(void *, const char *line) {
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

/* What a test boots. */
typedef struct Setup {
    double fixed_hz;
    uint32_t side; /* FULL_SIDE shows the whole HUD, a smaller frame costs less per render */
    bool physics;
    const char *const *mods;
    size_t mod_count;
    double (*clock)(void *user); /* nullptr keeps the system clock */
    void *clock_user;
} Setup;

static inline void quiet_log(void *user, int level, const char *msg) {
    (void)user;
    (void)level;
    (void)msg;
}

/* Creates the engine of a setup with every plugin registered. The caller boots it. */
static inline MoTechEngine *build(Env *env, const Setup *setup) {
    memset(env, 0, sizeof(*env));
    env->game.side = setup->side;
    MoTechEngineConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.table = (MoTechTableHeader)MOTECH_TABLE_HEADER(MoTechEngineConfig);
    cfg.tick_rate = per_second(setup->fixed_hz);
    cfg.log = quiet_log;
    cfg.clock = setup->clock;
    cfg.clock_user = setup->clock_user;
    cfg.config_dir = g_config_dir;
    cfg.fs = &g_fs.api;
    env->engine = motech_engine_create(&cfg);
    env->vfs = motech_vfs_create();
    motech_vfs_set_fs(env->vfs, &g_fs.api);
    CHECK_EQ(motech_vfs_mount(env->vfs, g_root, setup->mods, setup->mod_count), MOTECH_OK);

    motech_vfs_pack_api(env->vfs, &env->pack);
    MoTechPluginInfo pack_info = plugin(MOTECH_PLUGIN_PACK, "vfs", &env->pack, sizeof(env->pack));
    CHECK_EQ(motech_engine_register_plugin(env->engine, &pack_info), MOTECH_OK);

    if (setup->physics) {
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
    env->mixer =
        motech_soft_mixer_create(48000, motech_engine_cvars(env->engine), MOTECH_AUDIO_CEILING);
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
    env->mod.state = game_state;
    env->mod.on_event = game_event;
    MoTechPluginInfo gm = plugin(MOTECH_PLUGIN_GAMEMOD, "fake-game", &env->mod, sizeof(env->mod));
    CHECK_EQ(motech_engine_register_plugin(env->engine, &gm), MOTECH_OK);
    return env->engine;
}

static inline void teardown(Env *env) {
    motech_engine_destroy(env->engine);
    motech_soft_mixer_destroy(env->mixer);
    motech_soft_renderer_destroy(env->gfx);
    motech_vfs_destroy(env->vfs);
    motech_net_loopback_destroy(env->network);
    ref_animation_destroy(env->animation);
}

/* Fills the disk with the packs of the game, and the tone. Call first, end with memfs_free. */
static inline void make_game_files(void) {
    for (size_t i = 0; i < sizeof(g_shot_samples) / sizeof(g_shot_samples[0]); i++) {
        g_shot_samples[i] = (int16_t)(i % 2 ? -6000 : 6000);
    }
    memfs_init(&g_fs);
    memfs_text(&g_fs, g_root, "base/data/game.json", "{\"title\":\"base\"}");
    memfs_png(&g_fs, g_root, "base/images/sprite.png");
    memfs_wav(&g_fs, g_root, "base/audio/shot.wav");
    memfs_mid(&g_fs, g_root, "base/music/loop.mid");
    memfs_text(&g_fs, g_root, "mods/override/data/game.json", "{\"title\":\"override\"}");
    memfs_text(&g_fs, g_root, "mods/override/data/extra.json", "{\"extra\":true}");
    CHECK_EQ(motech_fs_mkdirs(&g_fs.api, g_config_dir), MOTECH_OK);
}

#endif

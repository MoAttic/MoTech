#include "motech/conformance_proof.h"

#include <stdio.h>
#include <string.h>

#include "conformance_toy.h"
#include "motech/physics_state.h"
#include "motech/ragdoll_anatomy.h"
#include "motech/shared_random.h"
#include "motech/text.h"

/**
 * @module The reference GameMod of the determinism proof. It drives every call of a Physics and an
 * Animation plugin that changes later ticks. Its whole state MUST stay in its parts.
 */

#define PUSH_CVAR "g_proofPush"
#define KICK_COMMAND "proof_kick"

/** Counts and periods of the game. */
enum {
    BALLS = 8,
    BONES = 3,
    JOINTS = 3,
    KEYS = 3,
    CURSORS = 2,
    PARTS = 4,
    TICKS_PER_SECOND = 64,
    BODIES_MAX = 32,
    NEW_BALL_TICKS = 16,
    MATTER_TICKS = 7,
    MASK_TICKS = 11,
    RAGDOLL_TICKS = 48,
    RAGDOLL_FIRST = 17,
    DRIVE_TICKS = 13,
    CLIP_TICKS = 50,
    KEY_ODDS = 3,
    KICK_ODDS = 7,
    PUSH_ODDS = 11,
    PUSH_VALUES = 8,
    PUSH_KEY = 1
};
constexpr uint64_t PROOF_SEED = 20260;
constexpr size_t PROOF_STATE_BYTES = 262144;

/** The tags of the keyed draws. */
enum { TAG_BALL = 1, TAG_MATTER, TAG_PICK };
/** The kinds of the events. */
enum { EVENT_PUSH = 1, EVENT_KICK };

/* The shape of the world. */
constexpr float GROUND_RADIUS = 20.0f;
constexpr float BALL_RADIUS = 0.5f;
constexpr float BONE_RADIUS = 0.1f;
constexpr float BONE_GAP = 0.5f;
constexpr float SPREAD = 3.0f;
constexpr float DROP_LOW = 2.0f;
constexpr float DROP_HIGH = 5.0f;
constexpr float MASS_HIGH = 4.0f;
constexpr float HALF = 0.5f;
constexpr float SMALL = 0.1f;
constexpr float SPEED_MOST = 25.0f;
constexpr float KICK_MOST = 15.0f;
constexpr float REST_SPEED = 0.05f;
constexpr float GRAVITY = -10.0f;
constexpr float KICK = 6.0f;
constexpr float DRIVE_HERTZ = 8.0f;
constexpr float DRIVE_TORQUE = 50.0f;
constexpr float TURN_SIN = 0.24740396f; /* a turn of half a radian */
constexpr float TURN_COS = 0.96891242f;

/** The plain state of the game: 4 byte words only, so it has no padding. */
typedef struct Words {
    MoTechBodyId balls[BALLS];
    MoTechBodyId ground;
    MoTechBodyId lift;
    MoTechRagdollId ragdoll; /* 0 while there is none */
    uint32_t held;           /* the push key is down */
    uint32_t kicks;
    uint32_t refused; /* calls of a plugin that failed */
} Words;

constexpr size_t WORD_COUNT = sizeof(Words) / sizeof(uint32_t);

/** One engine with its game. */
typedef struct Game {
    const MoTechReferenceProof *spec;
    const MoTechHost *host;
    const MoTechCvar *push;
    uint32_t threads;
    MoTechPhysicsWorld *world;
    MoTechSkeletonId skeleton;
    MoTechClipId clips[1]; /* by the clip number of a cursor */
    MoTechClipCursor cursors[CURSORS];
    MoTechTransform pose[JOINTS];
    MoTechSharedRandom shared;
    Words now;
    MoTechPhysicsState physics;
    MoTechAnimationState animation;
    MoTechStatePart parts[PARTS];
    MoTechGameModApi mod;
} Game;

/** What the callbacks of the proof share. */
typedef struct Reference {
    MoTechConformance *report;
    const MoTechReferenceProof *spec;
    Game game;
} Reference;

/** Counts a plugin call that failed, which is part of the state and fails the proof. */
static void must(Game *g, int status) {
    g->now.refused += status == MOTECH_OK ? 0 : 1;
}

/** Draws a float from a range. */
static float draw(MoTechRng *rng, float low, float high) {
    float value = low;
    return motech_rng_range_f32(rng, low, high, &value) == MOTECH_OK ? value : low;
}

/* ---- the physics of the game ---- */

/** A sphere with every field set. */
static MoTechBodyDesc sphere(uint32_t motion, MoTechVec3 position, float radius) {
    return (MoTechBodyDesc){.shape = MOTECH_SHAPE_SPHERE,
                            .motion = motion,
                            .size = {radius, 0, 0},
                            .position = position,
                            .rotation = {0, 0, 0, 1},
                            .mass = motion == MOTECH_MOTION_FREE ? 1.0f : 0.0f,
                            .friction = HALF,
                            .bounce = SMALL,
                            .damping = SMALL,
                            .spin_damping = SMALL,
                            .group = 1,
                            .mask = 1};
}

/** Opens the world and puts the ground, the lift and the balls into it. */
static int open_world(Game *g) {
    const MoTechPhysicsApi *api = g->spec->physics;
    const MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                        .tick_rate = {TICKS_PER_SECOND, MOTECH_NS_PER_SECOND},
                                        .gravity = {0, GRAVITY, 0},
                                        .max_bodies = BODIES_MAX,
                                        .max_ragdolls = 2,
                                        .threads = g->threads,
                                        .max_speed = SPEED_MOST,
                                        .max_spin = SPEED_MOST,
                                        .max_kick = KICK_MOST,
                                        .rest_speed = REST_SPEED,
                                        .rest_seconds = HALF,
                                        .state_bytes = PROOF_STATE_BYTES,
                                        .collision_steps = 1};
    int rc = api->world_create(api->self, &config, &g->world);
    if (rc != MOTECH_OK) {
        return rc;
    }
    g->physics = (MoTechPhysicsState){api, g->world, PROOF_STATE_BYTES};
    MoTechBodyDesc desc =
        sphere(MOTECH_MOTION_FIXED, motech_vec3(0, -GROUND_RADIUS, 0), GROUND_RADIUS);
    must(g, api->body_create(g->world, &desc, &g->now.ground));
    desc = sphere(MOTECH_MOTION_MOVED, motech_vec3(0, 0, 0), 1.0f);
    must(g, api->body_create(g->world, &desc, &g->now.lift));
    for (int i = 0; i < BALLS; i++) {
        desc = sphere(MOTECH_MOTION_FREE, motech_vec3((float)i - (float)BALLS * HALF, DROP_LOW, 0),
                      BALL_RADIUS);
        must(g, api->body_create(g->world, &desc, &g->now.balls[i]));
    }
    return MOTECH_OK;
}

/** Replaces a ball, so ids and generations change. */
static void renew_ball(Game *g, uint32_t which, MoTechRng *rng) {
    const MoTechPhysicsApi *api = g->spec->physics;
    must(g, api->body_destroy(g->world, g->now.balls[which]));
    const float x = draw(rng, -SPREAD, SPREAD);
    const float y = draw(rng, DROP_LOW, DROP_HIGH);
    const float z = draw(rng, -SPREAD, SPREAD);
    MoTechBodyDesc desc = sphere(MOTECH_MOTION_FREE, motech_vec3(x, y, z), BALL_RADIUS);
    /* one draw per statement, since C leaves the order of arguments to the compiler */
    desc.velocity.x = draw(rng, -SPREAD, SPREAD);
    desc.velocity.z = draw(rng, -SPREAD, SPREAD);
    desc.fast = which % 2;
    must(g, api->body_create(g->world, &desc, &g->now.balls[which]));
}

/** Changes what a ball is made of, which no engine saves by itself. */
static void change_matter(Game *g, uint32_t which, MoTechRng *rng) {
    const MoTechPhysicsApi *api = g->spec->physics;
    MoTechBodyMatter matter;
    matter.mass = draw(rng, HALF, MASS_HIGH);
    matter.friction = draw(rng, 0.0f, 1.0f);
    matter.bounce = draw(rng, 0.0f, 1.0f);
    matter.damping = draw(rng, 0.0f, 1.0f);
    matter.spin_damping = draw(rng, 0.0f, 1.0f);
    must(g, api->body_set_matter(g->world, g->now.balls[which], &matter));
    if (g->now.ragdoll == 0) {
        return;
    }
    MoTechBodyId bone = 0;
    matter.mass = 1.0f; /* a bone keeps its mass */
    must(g, api->ragdoll_bone(g->world, g->now.ragdoll, "arm", &bone));
    must(g, api->body_set_matter(g->world, bone, &matter));
}

/** Creates a chain of three bones with a shoulder and an elbow, or removes it. */
static void toggle_ragdoll(Game *g) {
    static const char *const names[BONES] = {"chest", "arm", "hand"};
    const MoTechPhysicsApi *api = g->spec->physics;
    if ((api->capabilities & MOTECH_PHYSICS_CAP_RAGDOLL) == 0) {
        return;
    }
    if (g->now.ragdoll != 0) {
        must(g, api->ragdoll_destroy(g->world, g->now.ragdoll));
        g->now.ragdoll = 0;
        return;
    }
    MoTechRagdollJoint joints[BONES];
    static const uint32_t anatomy[BONES] = {0, MOTECH_ANATOMY_SHOULDER, MOTECH_ANATOMY_ELBOW};
    MoTechJointPlace at = {
        .bone = {0, 1, 0}, .along = {0, 1, 0}, .bend = {0, 0, 1}, .out = {1, 0, 0}};
    for (int i = 0; i < BONES; i++) {
        const MoTechVec3 place = motech_vec3(SMALL, DROP_LOW + (float)i * BONE_GAP, SPREAD);
        joints[i] = (MoTechRagdollJoint){.bone = names[i],
                                         .parent = i - 1,
                                         .body = sphere(MOTECH_MOTION_FREE, place, BONE_RADIUS),
                                         .friction_torque = SMALL};
        at.parent = at.child;
        at.child = (MoTechPose){place, {0, 0, 0, 1}};
        at.pivot = motech_vec3(place.x, place.y - BONE_GAP / 2, place.z);
        at.anatomy = anatomy[i];
        if (i > 0) {
            must(g, motech_joint_bind(&at, &joints[i]));
        }
    }
    const MoTechRagdollDesc desc = {joints, BONES};
    must(g, api->ragdoll_create(g->world, &desc, &g->now.ragdoll));
}

/** Stiffens the ragdoll towards a pose, or lets it go limp. */
static void drive_ragdoll(Game *g, bool stiff) {
    const MoTechPhysicsApi *api = g->spec->physics;
    if (g->now.ragdoll == 0 || (api->capabilities & MOTECH_PHYSICS_CAP_POSE_DRIVE) == 0) {
        return;
    }
    const float strength = stiff ? 1.0f : 0.0f;
    const MoTechQuat turn = {TURN_SIN, 0, 0, TURN_COS};
    const MoTechQuat targets[BONES] = {{0, 0, 0, 1}, turn, turn};
    const float strengths[BONES] = {strength, strength, strength * HALF};
    const MoTechRagdollDrive drive = {targets, strengths, BONES, DRIVE_HERTZ, 1.0f, DRIVE_TORQUE};
    must(g, api->ragdoll_drive(g->world, g->now.ragdoll, &drive));
}

/** Pushes a ball and tells the outside about it. */
static void push_ball(Game *g, uint32_t which, MoTechVec3 impulse, uint32_t kind) {
    const MoTechPhysicsApi *api = g->spec->physics;
    if (g->world != nullptr) {
        must(g, api->body_impulse(g->world, g->now.balls[which], impulse, nullptr));
    }
    const MoTechTickEvent event = {.tick = g->host->tick(g->host), .kind = kind, .entity = which};
    must(g, g->host->emit(g->host, &event));
}

/** Runs the physics of one tick: the changes that are due, the moved body and one step. */
static void tick_physics(Game *g) {
    const MoTechPhysicsApi *api = g->spec->physics;
    const uint64_t step = g->shared.step;
    MoTechRng pick = motech_shared_random_keyed(&g->shared, step, 0, TAG_PICK);
    const uint32_t which = motech_rng_next_u32(&pick) % BALLS;
    if (step % NEW_BALL_TICKS == 0) {
        MoTechRng rng = motech_shared_random_keyed(&g->shared, step, which, TAG_BALL);
        renew_ball(g, which, &rng);
    }
    if (step % MATTER_TICKS == 0) {
        MoTechRng rng = motech_shared_random_keyed(&g->shared, step, which, TAG_MATTER);
        change_matter(g, which, &rng);
    }
    if (step % MASK_TICKS == 0) {
        must(g, api->body_set_mask(g->world, g->now.balls[which], (uint16_t)(step % 2)));
    }
    if (step % RAGDOLL_TICKS == RAGDOLL_FIRST) {
        toggle_ragdoll(g);
    }
    if (step % DRIVE_TICKS == 0) {
        drive_ragdoll(g, step % 2 == 0);
    }
    const MoTechPose lift = {motech_vec3(0, g->pose[0].position.y, 0), {0, 0, 0, 1}};
    must(g, api->body_move(g->world, g->now.lift, &lift));
    must(g, api->step(g->world));
}

/* ---- the animation of the game ---- */

/** Builds a skeleton of three joints and a clip that moves the root and turns the others. */
static int open_animation(Game *g) {
    static const char *const names[JOINTS] = {"root", "middle", "tip"};
    const MoTechAnimationApi *api = g->spec->animation;
    const MoTechTransform rest = {{0, HALF, 0}, {0, 0, 0, 1}, {1, 1, 1}};
    MoTechSkeletonJoint joints[JOINTS];
    for (int i = 0; i < JOINTS; i++) {
        joints[i] = (MoTechSkeletonJoint){names[i], i - 1, rest};
    }
    const MoTechSkeletonDesc skeleton = {joints, JOINTS};
    int rc = api->skeleton_create(api->self, &skeleton, &g->skeleton);
    if (rc != MOTECH_OK) {
        return rc;
    }
    const MoTechVec3Key moves[KEYS] = {{0, {0, 0, 0}}, {HALF, {0, 1, 0}}, {1, {0, 0, 0}}};
    const MoTechQuatKey turns[KEYS] = {
        {0, {0, 0, 0, 1}}, {HALF, {TURN_SIN, 0, 0, TURN_COS}}, {1, {0, 0, 0, 1}}};
    const MoTechClipTrack turned = {.rotations = turns, .rotation_count = KEYS};
    const MoTechClipTrack tracks[JOINTS] = {
        {.positions = moves, .position_count = KEYS}, turned, turned};
    const MoTechClipDesc clip = {g->skeleton, 1.0f, tracks, JOINTS};
    return api->clip_create(api->self, &clip, &g->clips[0]);
}

/** Moves both cursors, one forward and one backward, and blends what they sample. */
static void tick_animation(Game *g) {
    const MoTechAnimationApi *api = g->spec->animation;
    const float at = (float)(g->shared.step % CLIP_TICKS) / (float)CLIP_TICKS;
    MoTechTransform samples[CURSORS][JOINTS];
    MoTechBlendLayer layers[CURSORS];
    g->cursors[0] = (MoTechClipCursor){.seconds = at, .weight = 1.0f - at};
    g->cursors[1] = (MoTechClipCursor){.seconds = 1.0f - at, .weight = at};
    for (int i = 0; i < CURSORS; i++) {
        const MoTechClipCursor *cursor = &g->cursors[i];
        must(g,
             api->sample(api->self, g->clips[cursor->clip], cursor->seconds, samples[i], JOINTS));
        layers[i] = (MoTechBlendLayer){.pose = samples[i], .weight = cursor->weight};
    }
    must(g, api->blend(api->self, g->skeleton, layers, CURSORS, g->pose, JOINTS));
}

/* ---- the GameMod ---- */

/** The command proof_kick: throws the next ball up. */
static void cmd_kick(MoTechConsole *, void *user, int, const char *const *) {
    Game *g = user;
    push_ball(g, g->now.kicks % BALLS, motech_vec3(0, KICK, 0), EVENT_KICK);
    g->now.kicks++;
}

/** Opens the world and the content and registers the simulation cvar and command. */
static int game_init(void *self, const MoTechHost *host) {
    Game *g = self;
    g->host = host;
    for (int i = 0; i < JOINTS; i++) {
        g->pose[i] = (MoTechTransform){{0, 0, 0}, {0, 0, 0, 1}, {1, 1, 1}};
    }
    g->push = host->cvar_register(host, PUSH_CVAR, "1", MOTECH_CVAR_SIMULATION);
    int rc = host->cmd_register_simulation(host, KICK_COMMAND, cmd_kick, g, "throws a ball up");
    if (rc == MOTECH_OK && g->spec->physics) {
        rc = open_world(g);
    }
    if (rc == MOTECH_OK && g->spec->animation) {
        rc = open_animation(g);
    }
    return g->push != nullptr ? rc : MOTECH_ERR_NOMEM;
}

/** Closes the world and the content. */
static void game_shutdown(void *self) {
    Game *g = self;
    if (g->world) {
        g->spec->physics->world_destroy(g->world);
        g->world = nullptr;
    }
    const MoTechAnimationApi *api = g->spec->animation;
    if (api) {
        must(g, api->clip_destroy(api->self, g->clips[0]));
        must(g, api->skeleton_destroy(api->self, g->skeleton));
    }
}

/** One tick: the random step, the animation, the held key and the physics. */
static void game_tick(void *self, double) {
    Game *g = self;
    motech_shared_random_advance(&g->shared);
    if (g->spec->animation) {
        tick_animation(g);
    }
    if (g->now.held != 0) {
        const uint32_t which = (uint32_t)(g->shared.step % BALLS);
        push_ball(g, which, motech_vec3(g->push->value, 0, 0), EVENT_PUSH);
    }
    if (g->spec->physics) {
        tick_physics(g);
    }
}

/** Stands in for the picture, which the proof never looks at. */
static void game_render(void *, double) {
}

/** Keeps the push key. */
static void game_input(void *self, const MoTechInputEvent *event) {
    Game *g = self;
    if (event->type == MOTECH_INPUT_BUTTON && event->code == PUSH_KEY) {
        g->now.held = event->value != 0.0f ? 1 : 0;
    }
}

/** Starts the shared random record. */
static void game_reseed(void *self, uint64_t seed) {
    motech_shared_random_start(&((Game *)self)->shared, seed);
}

/** Stands in for the sound, which the proof never plays. */
static void game_event(void *, const MoTechTickEvent *) {
}

/** Writes the plain words of the game in their saved form. */
static void write_words(const Words *words, uint8_t out[sizeof(Words)]) {
    uint32_t list[WORD_COUNT];
    memcpy(list, words, sizeof(list));
    for (size_t i = 0; i < WORD_COUNT; i++) {
        motech_state_put_u32(out + i * sizeof(uint32_t), list[i]);
    }
}

/** Saves the plain words of the game. */
static int save_words(void *self, void *bytes, size_t capacity, size_t *size) {
    if (capacity < sizeof(Words)) {
        return MOTECH_ERR_FULL;
    }
    write_words(self, bytes);
    *size = sizeof(Words);
    return MOTECH_OK;
}

/** Restores the plain words of the game. */
static int restore_words(void *self, const void *bytes, size_t size) {
    if (size != sizeof(Words)) {
        return MOTECH_ERR_FORMAT;
    }
    const uint8_t *in = bytes;
    uint32_t list[WORD_COUNT];
    for (size_t i = 0; i < WORD_COUNT; i++) {
        list[i] = motech_state_get_u32(in + i * sizeof(uint32_t));
    }
    memcpy(self, list, sizeof(list));
    return MOTECH_OK;
}

/** Digests the plain words of the game. */
static int hash_words(void *self, uint64_t *out) {
    uint8_t bytes[sizeof(Words)];
    write_words(self, bytes);
    *out = motech_state_mix(MOTECH_STATE_HASH_START, bytes, sizeof(bytes));
    return MOTECH_OK;
}

/** Lists the parts: the random record, the words, and what the plugins hold. */
static int game_state(void *self, MoTechStateSet *out) {
    Game *g = self;
    uint32_t count = 0;
    int rc = motech_shared_random_state_part(&g->shared, &g->parts[count++]);
    g->parts[count++] = (MoTechStatePart){.name = "game",
                                          .self = &g->now,
                                          .max_bytes = sizeof(Words),
                                          .save = save_words,
                                          .restore = restore_words,
                                          .hash = hash_words};
    if (rc == MOTECH_OK && g->spec->animation) {
        g->animation = (MoTechAnimationState){g->cursors, g->pose, CURSORS, JOINTS};
        rc = motech_animation_state_part(&g->animation, &g->parts[count++]);
    }
    if (rc == MOTECH_OK && g->spec->physics) {
        rc = motech_physics_state_part(&g->physics, &g->parts[count++]);
    }
    *out = (MoTechStateSet){.parts = g->parts, .count = count};
    return rc;
}

/* ---- the callbacks of the proof ---- */

/** Drops the log lines of the engine. */
static void quiet_log(void *, int, const char *) {
}

/** Creates an engine with a fresh game. */
static int open_engine(void *user, uint32_t threads, MoTechEngine **out) {
    Reference *ref = user;
    Game *g = &ref->game;
    memset(g, 0, sizeof(*g));
    g->spec = ref->spec;
    g->threads = threads;
    g->mod = (MoTechGameModApi){.table = MOTECH_TABLE_HEADER(MoTechGameModApi),
                                .self = g,
                                .init = game_init,
                                .shutdown = game_shutdown,
                                .tick = game_tick,
                                .render = game_render,
                                .on_input = game_input,
                                .reseed = game_reseed,
                                .state = game_state,
                                .on_event = game_event};
    const MoTechEngineConfig config = {.table = MOTECH_TABLE_HEADER(MoTechEngineConfig),
                                       .tick_rate = {TICKS_PER_SECOND, MOTECH_NS_PER_SECOND},
                                       .log = quiet_log};
    const MoTechPluginInfo info = {.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                                   .kind = MOTECH_PLUGIN_GAMEMOD,
                                   .api_size = (uint32_t)sizeof(g->mod),
                                   .name = "proof",
                                   .api = &g->mod};
    MoTechEngine *engine = motech_engine_create(&config);
    if (!engine) {
        return MOTECH_ERR_NOMEM;
    }
    int rc = motech_engine_register_plugin(engine, &info);
    if (rc != MOTECH_OK) {
        motech_engine_destroy(engine);
        return rc;
    }
    *out = engine;
    return MOTECH_OK;
}

/** Destroys an engine. No plugin call of its game may have failed. */
static void close_engine(void *user, MoTechEngine *engine) {
    Reference *ref = user;
    motech_engine_destroy(engine);
    MOTECH_TOY_EXPECT(ref->report, ref->game.now.refused == 0);
}

/** The scripted inputs of a tick: a key, a command and a cvar, each now and then. */
static size_t script(void *, uint64_t tick, MoTechTickEntry *out, size_t capacity) {
    MoTechRng rng;
    motech_rng_seed(&rng, tick, motech_rng_key("proof.inputs"));
    size_t count = 0;
    if (motech_rng_next_u32(&rng) % KEY_ODDS == 0 && count < capacity) {
        const float value = motech_rng_next_u32(&rng) % 2 == 0 ? 0.0f : 1.0f;
        out[count++] = (MoTechTickEntry){.kind = MOTECH_TICK_ENTRY_EVENT,
                                         .event = {.type = MOTECH_INPUT_BUTTON,
                                                   .device = MOTECH_DEVICE_KEYBOARD,
                                                   .code = PUSH_KEY,
                                                   .value = value}};
    }
    if (motech_rng_next_u32(&rng) % KICK_ODDS == 0 && count < capacity) {
        out[count++] = (MoTechTickEntry){.kind = MOTECH_TICK_ENTRY_COMMAND, .text = KICK_COMMAND};
    }
    if (motech_rng_next_u32(&rng) % PUSH_ODDS == 0 && count < capacity) {
        MoTechTickEntry push = {.kind = MOTECH_TICK_ENTRY_CVAR};
        if (motech_text_format(push.text, sizeof(push.text), PUSH_CVAR " %u.5",
                               motech_rng_next_u32(&rng) % PUSH_VALUES) == MOTECH_OK) {
            out[count++] = push;
        }
    }
    return count;
}

/** True when a spec names a plugin and every table that it names has all its slots. */
static bool spec_usable(const MoTechReferenceProof *spec) {
    bool empty = spec == nullptr;
    if (!empty) {
        empty = !spec->physics && !spec->animation;
    }
    if (empty) {
        return false;
    }
    if (spec->physics && motech_physics_api_check(spec->physics) != MOTECH_OK) {
        return false;
    }
    return !spec->animation || motech_animation_api_check(spec->animation) == MOTECH_OK;
}

int motech_conformance_reference_proof(MoTechConformance *report, const MoTechReferenceProof *spec,
                                       MoTechProofResult *result) {
    if (!report) {
        return MOTECH_ERR_INVALID;
    }
    if (result) {
        *result = (MoTechProofResult){0};
    }
    const bool usable = spec_usable(spec);
    MOTECH_TOY_EXPECT(report, usable);
    if (!usable) {
        return MOTECH_ERR_CONTRACT;
    }
    Reference ref = {.report = report, .spec = spec};
    const MoTechConformanceProof proof = {.table = MOTECH_TABLE_HEADER(MoTechConformanceProof),
                                          .ticks = spec->ticks,
                                          .back = spec->back,
                                          .threads = spec->threads,
                                          .seed = PROOF_SEED,
                                          .open = open_engine,
                                          .close = close_engine,
                                          .inputs = script,
                                          .user = &ref};
    return motech_conformance_proof(report, &proof, result);
}

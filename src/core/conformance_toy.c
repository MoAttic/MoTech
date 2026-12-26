#include "conformance_toy.h"
#include "motech/text.h"

#include <stdio.h>
#include <string.h>

/**
 * @module The toy world that the netplay checks step, a game of tag: integer movement, one instant
 * reach and one thrown ball. Equal seeds and commands MUST give equal worlds on every platform.
 */

/** The rules of the toy world. */
enum {
    TOY_ARENA = 4096,
    TOY_SPAWN_COLUMNS = 4,
    TOY_SPAWN_SPACING = 96,
    TOY_AXIS_DIVISOR = 1024,
    TOY_COOLDOWN = 6,
    TOY_STAMINA = 100,
    TOY_TOUCH_COST = 34,
    TOY_RANGE = 1024,
    TOY_RADIUS = 48,
    TOY_SPREAD = 16,
    TOY_BALL_SPEED = 40,
    TOY_BALL_LIFE = 32,
    TOY_DIRECTIONS = 4
};

/** The tags of the keyed draws. */
enum { TOY_TAG_SWAY = 1, TOY_TAG_SPREAD = 2 };

/** The shape of the scripted command. */
enum {
    TOY_STRIDE_TICKS = 16,
    TOY_REACH_ODDS = 12,
    TOY_THROW_ODDS = 24,
    TOY_AXIS_SPAN = 65535,
    TOY_AXIS_HALF = 32767,
    TOY_FRACTIONS = 256
};

/** The widths of the canonical forms. */
enum {
    WORD_BYTES = 4,
    LONG_BYTES = 8,
    PLAYER_WORDS = 6,
    BALL_WORDS = 7,
    PLAYER_BYTES = PLAYER_WORDS * WORD_BYTES,
    POSE_BYTES = 2 * WORD_BYTES,
    WORLD_BYTES = MOTECH_SHARED_RANDOM_BYTES + LONG_BYTES + WORD_BYTES +
        MOTECH_TOY_PARTICIPANTS * PLAYER_BYTES + MOTECH_TOY_BALLS * BALL_WORDS * WORD_BYTES
};

static constexpr uint32_t U32_BITS = 32;
static constexpr uint32_t BYTE_BITS = 8;
static constexpr uint32_t TOY_QUARTER_SHIFT = 30;
static constexpr uint32_t TOY_SWAY_SHIFT = 8;

static const int32_t TOY_DIR_X[TOY_DIRECTIONS] = {1, 0, -1, 0};
static const int32_t TOY_DIR_Y[TOY_DIRECTIONS] = {0, 1, 0, -1};

void motech_toy_expect(MoTechConformance *report, bool ok, const char *expr, int line) {
    if (ok) {
        report->passed++;
        return;
    }
    report->failed++;
    char text[sizeof(report->first_failure)];
    /* a plugin under test may have no text for its own refusal */
    motech_text_message(text, sizeof(text), "conformance failed (line %d): %s", line,
                        expr != nullptr ? expr : "no error text");
    if (!report->first_failure[0]) {
        motech_text_message(report->first_failure, sizeof(report->first_failure), "%s", text);
    }
    if (report->log) {
        report->log(report->log_user, text);
    }
}

int motech_toy_verdict(const MoTechConformance *report) {
    return report->failed == 0 ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

void motech_toy_settle(MoTechConformance *report, MoTechEngine *engine) {
    const bool paused = motech_engine_paused(engine);
    MOTECH_TOY_EXPECT(report, motech_engine_step(engine) == MOTECH_OK);
    motech_engine_set_paused(engine, paused);
}

/** Appends a little endian word and moves the cursor. */
static void put_word(uint8_t **at, uint32_t value) {
    uint8_t bytes[WORD_BYTES];
    for (uint32_t i = 0; i < WORD_BYTES; i++) {
        bytes[i] = (uint8_t)(value >> (BYTE_BITS * i));
    }
    memcpy(*at, bytes, sizeof(bytes));
    *at += WORD_BYTES;
}

/** Reads a little endian word and moves the cursor. */
static uint32_t get_word(const uint8_t **at) {
    uint8_t bytes[WORD_BYTES];
    memcpy(bytes, *at, sizeof(bytes));
    uint32_t value = 0;
    for (uint32_t i = 0; i < WORD_BYTES; i++) {
        value |= (uint32_t)bytes[i] << (BYTE_BITS * i);
    }
    *at += WORD_BYTES;
    return value;
}

/** Keeps a coordinate inside the arena. */
static int32_t clamp_arena(int32_t value) {
    if (value > TOY_ARENA) {
        return TOY_ARENA;
    }
    return value < -TOY_ARENA ? -TOY_ARENA : value;
}

/** Puts a participant on its spawn point with full stamina. */
static void spawn(MoTechToy *toy, uint32_t id) {
    MoTechToyPlayer *p = &toy->players[id];
    p->x = (int32_t)(id % TOY_SPAWN_COLUMNS) * TOY_SPAWN_SPACING;
    p->y = (int32_t)(id / TOY_SPAWN_COLUMNS) * TOY_SPAWN_SPACING;
    p->stamina = TOY_STAMINA;
    toy->hit_x[id] = p->x;
    toy->hit_y[id] = p->y;
}

void motech_toy_reset(MoTechToy *toy, uint64_t seed) {
    MoTechToy fresh = {.lag = toy->lag,
                       .view = toy->view,
                       .view_user = toy->view_user,
                       .probe = toy->probe,
                       .probe_user = toy->probe_user,
                       .part = toy->part};
    *toy = fresh;
    motech_shared_random_start(&toy->shared, seed);
    for (uint32_t id = 0; id < MOTECH_TOY_PARTICIPANTS; id++) {
        spawn(toy, id);
    }
}

/** The shared move step. It reads the record for its keyed draw and never moves it. */
static void move_player(const MoTechSharedRandom *shared, MoTechParticipantId id,
                        const MoTechMoveCmd *cmd, MoTechToyPlayer *p) {
    if (p->cooldown > 0) {
        p->cooldown--;
    }
    p->x = clamp_arena(p->x + cmd->axes[0] / TOY_AXIS_DIVISOR);
    p->y = clamp_arena(p->y + cmd->axes[1] / TOY_AXIS_DIVISOR);
    p->yaw = cmd->yaw;
    if ((cmd->buttons & (MOTECH_TOY_REACH | MOTECH_TOY_THROW)) != 0u && p->cooldown == 0) {
        p->cooldown = TOY_COOLDOWN;
        MoTechRng rng = motech_shared_random_keyed(shared, cmd->tick, id, TOY_TAG_SWAY);
        p->yaw += motech_rng_next_u32(&rng) >> TOY_SWAY_SHIFT;
    }
}

/** Takes stamina from a target. A target without any left starts over and the actor scores. */
static void touch(MoTechToy *toy, uint32_t actor, uint32_t target) {
    if (toy->players[target].stamina > TOY_TOUCH_COST) {
        toy->players[target].stamina -= TOY_TOUCH_COST;
        return;
    }
    spawn(toy, target);
    toy->players[actor].score++;
}

/** The nearest live hit volume on the line of a reach, or MOTECH_PARTICIPANT_NONE. */
static uint32_t trace_reach(const MoTechToy *toy, uint32_t actor, const MoTechMoveCmd *cmd) {
    const MoTechToyPlayer *p = &toy->players[actor];
    uint32_t dir = p->yaw >> TOY_QUARTER_SHIFT;
    MoTechRng rng = motech_shared_random_keyed(&toy->shared, cmd->tick, actor, TOY_TAG_SPREAD);
    int32_t spread = (int32_t)(motech_rng_next_u32(&rng) % (2 * TOY_SPREAD + 1)) - TOY_SPREAD;
    uint32_t target = MOTECH_PARTICIPANT_NONE;
    int32_t nearest = TOY_RANGE + 1;
    for (uint32_t id = 0; id < MOTECH_TOY_PARTICIPANTS; id++) {
        if (id == actor || (toy->active & (UINT64_C(1) << id)) == 0u) {
            continue;
        }
        int32_t dx = toy->hit_x[id] - p->x;
        int32_t dy = toy->hit_y[id] - p->y;
        int32_t along = dx * TOY_DIR_X[dir] + dy * TOY_DIR_Y[dir];
        int32_t across = dx * TOY_DIR_Y[dir] - dy * TOY_DIR_X[dir] - spread;
        bool in_lane = across <= TOY_RADIUS && across >= -TOY_RADIUS;
        if (along > 0 && along < nearest && in_lane) {
            target = id;
            nearest = along;
        }
    }
    return target;
}

/** Moves the others to the view of the actor when the host asked for lag compensation. */
static bool rewind_for(MoTechToy *toy, MoTechParticipantId actor, uint64_t tick) {
    MoTechTickTime view = {0};
    MoTechTickTime used = {0};
    if (toy->lag == nullptr || toy->view == nullptr ||
        toy->view(toy->view_user, actor, tick, &view) != MOTECH_OK) {
        return false;
    }
    return motech_rollback_rewind(toy->lag, actor, &view, &used) == MOTECH_OK;
}

/** Runs the instant reach of one participant. */
static void reach(MoTechToy *toy, MoTechParticipantId id, const MoTechSimInput *input) {
    bool rewound = rewind_for(toy, id, input->tick);
    uint32_t target = trace_reach(toy, id, &input->cmds[id]);
    if (rewound) {
        int rc = motech_rollback_restore(toy->lag);
        toy->fault = toy->fault != MOTECH_OK ? toy->fault : rc;
    }
    if (target != MOTECH_PARTICIPANT_NONE) {
        touch(toy, id, target);
    }
}

/** Puts a ball into the first free slot. A full world drops it. */
static void throw_ball(MoTechToy *toy, uint32_t owner) {
    const MoTechToyPlayer *p = &toy->players[owner];
    uint32_t dir = p->yaw >> TOY_QUARTER_SHIFT;
    for (uint32_t i = 0; i < MOTECH_TOY_BALLS; i++) {
        MoTechToyBall *ball = &toy->balls[i];
        if (ball->life == 0) {
            *ball = (MoTechToyBall){p->x,
                                    p->y,
                                    TOY_DIR_X[dir] * TOY_BALL_SPEED,
                                    TOY_DIR_Y[dir] * TOY_BALL_SPEED,
                                    owner,
                                    TOY_BALL_LIFE,
                                    ball->generation + 1};
            return;
        }
    }
}

/** True when a ball is inside the box of a participant. */
static bool ball_touches(const MoTechToy *toy, const MoTechToyBall *ball, uint32_t id) {
    int32_t dx = ball->x - toy->players[id].x;
    int32_t dy = ball->y - toy->players[id].y;
    bool target = id != ball->owner && (toy->active & (UINT64_C(1) << id)) != 0u;
    target = target && dx <= TOY_RADIUS && dx >= -TOY_RADIUS;
    return target && dy <= TOY_RADIUS && dy >= -TOY_RADIUS;
}

/** Moves one ball and lets it touch. */
static void step_ball(MoTechToy *toy, MoTechToyBall *ball) {
    if (ball->life == 0) {
        return;
    }
    ball->life--;
    ball->x += ball->vx;
    ball->y += ball->vy;
    if (ball->x != clamp_arena(ball->x) || ball->y != clamp_arena(ball->y)) {
        ball->life = 0;
        return;
    }
    for (uint32_t id = 0; id < MOTECH_TOY_PARTICIPANTS; id++) {
        if (ball_touches(toy, ball, id)) {
            touch(toy, ball->owner, id);
            ball->life = 0;
            return;
        }
    }
}

/** Moves every live participant and aligns its hit volume. */
static void move_all(MoTechToy *toy, const MoTechSimInput *input) {
    for (uint32_t id = 0; id < MOTECH_TOY_PARTICIPANTS; id++) {
        if ((toy->active & (UINT64_C(1) << id)) != 0u) {
            move_player(&toy->shared, (MoTechParticipantId)id, &input->cmds[id], &toy->players[id]);
            toy->hit_x[id] = toy->players[id].x;
            toy->hit_y[id] = toy->players[id].y;
        }
    }
}

/** Runs the action of every participant that started one this tick. */
static void act_all(MoTechToy *toy, const MoTechSimInput *input) {
    for (uint32_t id = 0; id < MOTECH_TOY_PARTICIPANTS; id++) {
        bool acted =
            (toy->active & (UINT64_C(1) << id)) != 0u && toy->players[id].cooldown == TOY_COOLDOWN;
        if (acted && (input->cmds[id].buttons & MOTECH_TOY_REACH) != 0u) {
            reach(toy, (MoTechParticipantId)id, input);
        } else if (acted) {
            throw_ball(toy, id);
        }
    }
}

/** One whole tick of the toy. */
static int toy_step_world(void *self, const MoTechSimInput *input) {
    MoTechToy *toy = self;
    motech_shared_random_advance(&toy->shared);
    toy->active = input->participants;
    move_all(toy, input);
    if (toy->probe != nullptr) {
        int rc = toy->probe(toy->probe_user);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    act_all(toy, input);
    for (uint32_t i = 0; i < MOTECH_TOY_BALLS; i++) {
        step_ball(toy, &toy->balls[i]);
    }
    toy->pickup = motech_rng_next_u32(motech_shared_random_authority(&toy->shared));
    return toy->fault;
}

/** Writes the canonical state of one participant. */
static void write_player(const MoTechToyPlayer *p, uint8_t **at) {
    put_word(at, (uint32_t)p->x);
    put_word(at, (uint32_t)p->y);
    put_word(at, p->yaw);
    put_word(at, (uint32_t)p->stamina);
    put_word(at, p->score);
    put_word(at, p->cooldown);
}

/** Reads the canonical state of one participant. */
static void read_player(MoTechToyPlayer *p, const uint8_t **at) {
    p->x = (int32_t)get_word(at);
    p->y = (int32_t)get_word(at);
    p->yaw = get_word(at);
    p->stamina = (int32_t)get_word(at);
    p->score = get_word(at);
    p->cooldown = get_word(at);
}

/** The shared move step on a participant state. */
static int toy_step_move(void *self, MoTechParticipantId id, const MoTechMoveCmd *cmd,
                         void *state) {
    MoTechToy *toy = self;
    if (id >= MOTECH_TOY_PARTICIPANTS) {
        return MOTECH_ERR_INVALID;
    }
    MoTechToyPlayer player;
    const uint8_t *in = state;
    read_player(&player, &in);
    move_player(&toy->shared, id, cmd, &player);
    uint8_t *out = state;
    write_player(&player, &out);
    if (toy->rogue_move) {
        (void)motech_rng_next_u32(motech_shared_random_authority(&toy->shared));
    }
    return MOTECH_OK;
}

/** Copies one participant out of the world. */
static int toy_participant_save(void *self, MoTechParticipantId id, void *state) {
    const MoTechToy *toy = self;
    if (id >= MOTECH_TOY_PARTICIPANTS) {
        return MOTECH_ERR_INVALID;
    }
    uint8_t *out = state;
    write_player(&toy->players[id], &out);
    return MOTECH_OK;
}

/** Copies one participant into the world. */
static int toy_participant_load(void *self, MoTechParticipantId id, const void *state) {
    MoTechToy *toy = self;
    if (id >= MOTECH_TOY_PARTICIPANTS) {
        return MOTECH_ERR_INVALID;
    }
    const uint8_t *in = state;
    read_player(&toy->players[id], &in);
    toy->hit_x[id] = toy->players[id].x;
    toy->hit_y[id] = toy->players[id].y;
    return MOTECH_OK;
}

/** Writes one ball. */
static void write_ball(const MoTechToyBall *ball, uint8_t **at) {
    put_word(at, (uint32_t)ball->x);
    put_word(at, (uint32_t)ball->y);
    put_word(at, (uint32_t)ball->vx);
    put_word(at, (uint32_t)ball->vy);
    put_word(at, ball->owner);
    put_word(at, ball->life);
    put_word(at, ball->generation);
}

/** Reads one ball. */
static void read_ball(MoTechToyBall *ball, const uint8_t **at) {
    ball->x = (int32_t)get_word(at);
    ball->y = (int32_t)get_word(at);
    ball->vx = (int32_t)get_word(at);
    ball->vy = (int32_t)get_word(at);
    ball->owner = get_word(at);
    ball->life = get_word(at);
    ball->generation = get_word(at);
}

/** Copies everything a step reads or writes. */
static int toy_world_save(void *self, void *state, size_t capacity, size_t *size) {
    const MoTechToy *toy = self;
    uint8_t *out = state;
    if (capacity < WORLD_BYTES) {
        return MOTECH_ERR_FULL;
    }
    *size = WORLD_BYTES;
    int rc = motech_shared_random_write(&toy->shared, out);
    if (rc != MOTECH_OK) {
        return rc;
    }
    out += MOTECH_SHARED_RANDOM_BYTES;
    put_word(&out, (uint32_t)toy->active);
    put_word(&out, (uint32_t)(toy->active >> U32_BITS));
    put_word(&out, toy->pickup);
    for (uint32_t id = 0; id < MOTECH_TOY_PARTICIPANTS; id++) {
        write_player(&toy->players[id], &out);
    }
    for (uint32_t i = 0; i < MOTECH_TOY_BALLS; i++) {
        write_ball(&toy->balls[i], &out);
    }
    return MOTECH_OK;
}

/** Loads a saved world. */
static int toy_world_load(void *self, const void *state, size_t size) {
    MoTechToy *toy = self;
    const uint8_t *in = state;
    if (size != WORLD_BYTES) {
        return MOTECH_ERR_FORMAT;
    }
    int rc = motech_shared_random_read(&toy->shared, in, MOTECH_SHARED_RANDOM_BYTES);
    if (rc != MOTECH_OK) {
        return rc;
    }
    in += MOTECH_SHARED_RANDOM_BYTES;
    uint64_t low = get_word(&in);
    toy->active = low | (uint64_t)get_word(&in) << U32_BITS;
    toy->pickup = get_word(&in);
    for (uint32_t id = 0; id < MOTECH_TOY_PARTICIPANTS; id++) {
        read_player(&toy->players[id], &in);
        toy->hit_x[id] = toy->players[id].x;
        toy->hit_y[id] = toy->players[id].y;
    }
    for (uint32_t i = 0; i < MOTECH_TOY_BALLS; i++) {
        read_ball(&toy->balls[i], &in);
    }
    return MOTECH_OK;
}

/** Digests the saved form of the world. */
static int toy_hash_world(void *self, uint64_t *out) {
    uint8_t bytes[WORLD_BYTES];
    size_t size = 0;
    int rc = toy_world_save(self, bytes, sizeof(bytes), &size);
    if (rc == MOTECH_OK) {
        *out = motech_state_mix(MOTECH_STATE_HASH_START, bytes, size);
    }
    return rc;
}

/** The record inside the world. */
static MoTechSharedRandom *toy_shared_random(void *self) {
    return &((MoTechToy *)self)->shared;
}

MoTechSimOps motech_toy_sim_ops(MoTechToy *toy) {
    toy->part = (MoTechStatePart){.name = "toy",
                                  .self = toy,
                                  .max_bytes = WORLD_BYTES,
                                  .save = toy_world_save,
                                  .restore = toy_world_load,
                                  .hash = toy_hash_world};
    return (MoTechSimOps){
        .table = MOTECH_TABLE_HEADER(MoTechSimOps),
        .self = toy,
        .capabilities = MOTECH_SIM_CAP_STEP_WORLD | MOTECH_SIM_CAP_STEP_MOVE |
                        MOTECH_SIM_CAP_PARTICIPANT_STATE | MOTECH_SIM_CAP_WORLD_STATE |
                        MOTECH_SIM_CAP_SHARED_RANDOM,
        .participant_state_bytes = PLAYER_BYTES,
        .state = {.parts = &toy->part, .count = 1},
        .step_world = toy_step_world,
        .step_move = toy_step_move,
        .participant_save = toy_participant_save,
        .participant_load = toy_participant_load,
        .shared_random = toy_shared_random,
    };
}

/** Copies the hit volume of a participant into a pose. */
static int toy_capture(void *self, MoTechParticipantId id, void *pose) {
    const MoTechToy *toy = self;
    if (id >= MOTECH_TOY_PARTICIPANTS) {
        return MOTECH_ERR_INVALID;
    }
    uint8_t *out = pose;
    put_word(&out, (uint32_t)toy->hit_x[id]);
    put_word(&out, (uint32_t)toy->hit_y[id]);
    return MOTECH_OK;
}

/** Puts a saved pose back into the hit volume. */
static int toy_restore(void *self, MoTechParticipantId id, const void *present) {
    MoTechToy *toy = self;
    if (id >= MOTECH_TOY_PARTICIPANTS) {
        return MOTECH_ERR_INVALID;
    }
    const uint8_t *in = present;
    toy->hit_x[id] = (int32_t)get_word(&in);
    toy->hit_y[id] = (int32_t)get_word(&in);
    return MOTECH_OK;
}

/** Moves the hit volume to a blend of two poses. */
static int toy_shift(void *self, MoTechParticipantId id, const void *older, const void *newer,
                     uint32_t fraction) {
    MoTechToy *toy = self;
    if (id >= MOTECH_TOY_PARTICIPANTS) {
        return MOTECH_ERR_INVALID;
    }
    const uint8_t *from = older;
    const uint8_t *to = newer;
    int32_t x = (int32_t)get_word(&from);
    int32_t y = (int32_t)get_word(&from);
    int32_t dx = (int32_t)get_word(&to) - x;
    int32_t dy = (int32_t)get_word(&to) - y;
    toy->hit_x[id] = x + dx * (int32_t)fraction / TOY_FRACTIONS;
    toy->hit_y[id] = y + dy * (int32_t)fraction / TOY_FRACTIONS;
    return MOTECH_OK;
}

MoTechLagOps motech_toy_lag_ops(MoTechToy *toy) {
    return (MoTechLagOps){
        .table = MOTECH_TABLE_HEADER(MoTechLagOps),
        .self = toy,
        .pose_bytes = POSE_BYTES,
        .capture = toy_capture,
        .shift = toy_shift,
        .restore = toy_restore,
    };
}

/** Fills the scripted command from the match seed. */
static int toy_fill(void *self, MoTechParticipantId id, uint64_t tick, MoTechMoveCmd *out) {
    const MoTechToy *toy = self;
    motech_toy_command(toy->shared.seed, id, tick, out);
    return MOTECH_OK;
}

MoTechController motech_toy_controller(MoTechToy *toy) {
    return (MoTechController){.table = MOTECH_TABLE_HEADER(MoTechController),
                              .self = toy,
                              .kind = MOTECH_CONTROLLER_BOT_AI,
                              .fill = toy_fill};
}

/** One axis value from a draw, centered on 0. */
static int16_t draw_axis(MoTechRng *rng) {
    return (int16_t)((int32_t)(motech_rng_next_u32(rng) % TOY_AXIS_SPAN) - TOY_AXIS_HALF);
}

void motech_toy_command(uint64_t seed, MoTechParticipantId id, uint64_t tick, MoTechMoveCmd *out) {
    *out = (MoTechMoveCmd){.tick = (uint32_t)tick};
    MoTechRng stride;
    motech_rng_seed(&stride, seed, (uint64_t)id << U32_BITS | tick / TOY_STRIDE_TICKS);
    out->axes[0] = draw_axis(&stride);
    out->axes[1] = draw_axis(&stride);
    out->yaw = motech_rng_next_u32(&stride);
    MoTechRng now;
    motech_rng_seed(&now, ~seed, (uint64_t)id << U32_BITS | (uint32_t)tick);
    if (motech_rng_next_u32(&now) % TOY_REACH_ODDS == 0u) {
        out->buttons = MOTECH_TOY_REACH;
        out->flags = MOTECH_MOVE_TIMED;
        out->action_fraction = (uint8_t)(motech_rng_next_u32(&now) % TOY_FRACTIONS);
    } else if (motech_rng_next_u32(&now) % TOY_THROW_ODDS == 0u) {
        out->buttons = MOTECH_TOY_THROW;
    }
}

/** The widths of the replicated fields. */
enum { FIELD_COORD_BITS = 16, FIELD_OWNER_BITS = 8 };

/** The replicated state of a participant. */
typedef struct ToyPlayerView {
    int32_t x;
    int32_t y;
    uint32_t yaw;
    int32_t stamina;
    uint32_t score;
} ToyPlayerView;

/** The replicated state of a ball. */
typedef struct ToyBallView {
    int32_t x;
    int32_t y;
    uint32_t owner;
} ToyBallView;

static const MoTechFieldDef PLAYER_FIELDS[] = {
    {offsetof(ToyPlayerView, x), MOTECH_FIELD_SINT, FIELD_COORD_BITS, 0.0f, 0.0f},
    {offsetof(ToyPlayerView, y), MOTECH_FIELD_SINT, FIELD_COORD_BITS, 0.0f, 0.0f},
    {offsetof(ToyPlayerView, yaw), MOTECH_FIELD_TURN, FIELD_COORD_BITS, 0.0f, 0.0f},
    {offsetof(ToyPlayerView, stamina), MOTECH_FIELD_SINT, FIELD_COORD_BITS, 0.0f, 0.0f},
    {offsetof(ToyPlayerView, score), MOTECH_FIELD_UINT, FIELD_COORD_BITS, 0.0f, 0.0f},
};

static const MoTechFieldDef BALL_FIELDS[] = {
    {offsetof(ToyBallView, x), MOTECH_FIELD_SINT, FIELD_COORD_BITS, 0.0f, 0.0f},
    {offsetof(ToyBallView, y), MOTECH_FIELD_SINT, FIELD_COORD_BITS, 0.0f, 0.0f},
    {offsetof(ToyBallView, owner), MOTECH_FIELD_UINT, FIELD_OWNER_BITS, 0.0f, 0.0f},
};

/** The two entity classes, a participant and a ball. */
enum { CLASS_PLAYER = 0, CLASS_BALL = 1, CLASS_COUNT = 2 };

static const MoTechEntityClass TOY_CLASSES[CLASS_COUNT] = {
    [CLASS_PLAYER] = {PLAYER_FIELDS, sizeof(PLAYER_FIELDS) / sizeof(PLAYER_FIELDS[0]),
                      sizeof(ToyPlayerView), 0},
    [CLASS_BALL] = {BALL_FIELDS, sizeof(BALL_FIELDS) / sizeof(BALL_FIELDS[0]), sizeof(ToyBallView),
                    0},
};

/** Lists the live participants and then the live balls. */
static int toy_gather(void *self, MoTechEntityRef *out, uint32_t capacity) {
    const MoTechToy *toy = self;
    if (capacity < MOTECH_TOY_PARTICIPANTS + MOTECH_TOY_BALLS) {
        return MOTECH_ERR_FULL;
    }
    int count = 0;
    for (uint32_t id = 0; id < MOTECH_TOY_PARTICIPANTS; id++) {
        if ((toy->active & (UINT64_C(1) << id)) != 0u) {
            out[count++] = (MoTechEntityRef){(uint16_t)id, 0, CLASS_PLAYER};
        }
    }
    for (uint32_t i = 0; i < MOTECH_TOY_BALLS; i++) {
        if (toy->balls[i].life > 0) {
            out[count++] = (MoTechEntityRef){(uint16_t)(MOTECH_TOY_PARTICIPANTS + i),
                                             (uint8_t)toy->balls[i].generation, CLASS_BALL};
        }
    }
    return count;
}

/** Writes the replicated state of one entity. */
static int toy_read(void *self, const MoTechEntityRef *entity, void *state) {
    const MoTechToy *toy = self;
    if (entity->entity_class == CLASS_PLAYER && entity->id < MOTECH_TOY_PARTICIPANTS) {
        const MoTechToyPlayer *p = &toy->players[entity->id];
        ToyPlayerView view = {p->x, p->y, p->yaw, p->stamina, p->score};
        memcpy(state, &view, sizeof(view));
        return MOTECH_OK;
    }
    uint32_t slot = entity->id - MOTECH_TOY_PARTICIPANTS;
    if (entity->entity_class != CLASS_BALL || slot >= MOTECH_TOY_BALLS) {
        return MOTECH_ERR_NOT_FOUND;
    }
    ToyBallView view = {toy->balls[slot].x, toy->balls[slot].y, toy->balls[slot].owner};
    memcpy(state, &view, sizeof(view));
    return MOTECH_OK;
}

/** The scale of the replication priority. */
enum { URGENT = 255, NEAR_UNIT = 64, FAR_LIMIT = 200 };

/** Near entities are more urgent and none is hidden. */
static uint8_t toy_priority(void *self, const MoTechEntityRef *entity, MoTechParticipantId viewer) {
    const MoTechToy *toy = self;
    if (entity->entity_class != CLASS_PLAYER || viewer >= MOTECH_TOY_PARTICIPANTS) {
        return URGENT;
    }
    int32_t dx = toy->players[entity->id].x - toy->players[viewer].x;
    int32_t dy = toy->players[entity->id].y - toy->players[viewer].y;
    int32_t across = dx < 0 ? -dx : dx;
    int32_t along = dy < 0 ? -dy : dy;
    int32_t far = (across + along) / NEAR_UNIT;
    return (uint8_t)(URGENT - (far > FAR_LIMIT ? FAR_LIMIT : far));
}

/** Adds one wall of the world log. */
static int toy_log_apply(void *self, uint32_t kind, const void *data, size_t size) {
    MoTechToy *toy = self;
    if (kind != MOTECH_TOY_LOG_WALL || size != WORD_BYTES) {
        return MOTECH_ERR_FORMAT;
    }
    if (toy->wall_count >= MOTECH_TOY_LOG_MAX) {
        return MOTECH_ERR_FULL;
    }
    const uint8_t *in = data;
    toy->walls[toy->wall_count++] = get_word(&in);
    return MOTECH_OK;
}

/** Writes the count of walls and each wall. */
static int toy_baseline_save(void *self, void *data, size_t capacity, size_t *size) {
    const MoTechToy *toy = self;
    size_t need = (size_t)(toy->wall_count + 1) * WORD_BYTES;
    if (capacity < need) {
        return MOTECH_ERR_FULL;
    }
    uint8_t *out = data;
    put_word(&out, toy->wall_count);
    for (uint32_t i = 0; i < toy->wall_count; i++) {
        put_word(&out, toy->walls[i]);
    }
    *size = need;
    return MOTECH_OK;
}

/** Replaces the walls with those of a baseline. */
static int toy_baseline_load(void *self, const void *data, size_t size) {
    MoTechToy *toy = self;
    const uint8_t *in = data;
    if (size < WORD_BYTES) {
        return MOTECH_ERR_FORMAT;
    }
    uint32_t count = get_word(&in);
    if (count > MOTECH_TOY_LOG_MAX || size != (size_t)(count + 1) * WORD_BYTES) {
        return MOTECH_ERR_FORMAT;
    }
    toy->wall_count = count;
    for (uint32_t i = 0; i < count; i++) {
        toy->walls[i] = get_word(&in);
    }
    return MOTECH_OK;
}

MoTechReplicationOps motech_toy_replication_ops(MoTechToy *toy) {
    return (MoTechReplicationOps){
        .table = MOTECH_TABLE_HEADER(MoTechReplicationOps),
        .self = toy,
        .classes = TOY_CLASSES,
        .class_count = CLASS_COUNT,
        .gather = toy_gather,
        .read = toy_read,
        .priority = toy_priority,
        .log_apply = toy_log_apply,
        .baseline_save = toy_baseline_save,
        .baseline_load = toy_baseline_load,
    };
}

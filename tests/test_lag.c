#include "check.h"
#include "motech/rollback.h"
#include "motech/shared_random.h"

enum {
    TOY_PLAYERS = 4,
    TOY_HISTORY = 16,
    TOY_LAG = 4,
    TOY_CAP_US = 60000, /* three ticks */
    TOY_TICKS_PER_SECOND = 50,
    TOY_STRIDE = 256, /* movement per tick, one unit per tick fraction */
    TOY_WARMUP = 10
};

typedef struct Toy {
    int32_t pos[TOY_PLAYERS];
    int32_t volume[TOY_PLAYERS]; /* the hit volume that a rewind moves */
    int32_t seen[TOY_PLAYERS];
    MoTechSharedRandom shared;
    MoTechRollback *ring;
    MoTechTickTime view;
    MoTechTickTime used;
    bool shoot;
    bool forget_restore;
} Toy;

static void shoot(Toy *toy) {
    CHECK_EQ(motech_rollback_rewind(toy->ring, 0, &toy->view, &toy->used), MOTECH_OK);
    memcpy(toy->seen, toy->volume, sizeof(toy->seen));
    MoTechTickTime again = {0};
    CHECK_EQ(motech_rollback_rewind(toy->ring, 0, &toy->view, &again), MOTECH_ERR_EXISTS);
    if (!toy->forget_restore) {
        CHECK_EQ(motech_rollback_restore(toy->ring), MOTECH_OK);
        CHECK_EQ(motech_rollback_restore(toy->ring), MOTECH_ERR_INVALID);
    }
}

static int step_world(void *self, const MoTechSimInput *input) {
    Toy *toy = self;
    for (uint32_t p = 0; p < TOY_PLAYERS; p++) {
        if ((input->participants >> p & 1u) != 0) {
            toy->pos[p] += input->cmds[p].axes[0];
            toy->volume[p] = toy->pos[p];
        }
    }
    if (toy->shoot) {
        shoot(toy);
    }
    return MOTECH_OK;
}

static int step_move(void *self, MoTechParticipantId participant, const MoTechMoveCmd *cmd,
                     void *state) {
    (void)self;
    (void)participant;
    (void)cmd;
    (void)state;
    return MOTECH_OK;
}

static int participant_save(void *self, MoTechParticipantId participant, void *state) {
    const Toy *toy = self;
    memcpy(state, &toy->pos[participant], sizeof(toy->pos[0]));
    return MOTECH_OK;
}

static int participant_load(void *self, MoTechParticipantId participant, const void *state) {
    Toy *toy = self;
    memcpy(&toy->pos[participant], state, sizeof(toy->pos[0]));
    return MOTECH_OK;
}

static MoTechSharedRandom *shared_random(void *self) {
    Toy *toy = self;
    return &toy->shared;
}

static int capture(void *self, MoTechParticipantId participant, void *pose) {
    const Toy *toy = self;
    memcpy(pose, &toy->volume[participant], sizeof(toy->volume[0]));
    return MOTECH_OK;
}

static int shift(void *self, MoTechParticipantId participant, const void *older, const void *newer,
                 uint32_t fraction) {
    Toy *toy = self;
    int32_t from = 0;
    int32_t to = 0;
    memcpy(&from, older, sizeof(from));
    memcpy(&to, newer, sizeof(to));
    toy->volume[participant] =
        from + (to - from) * (int32_t)fraction / (int32_t)MOTECH_TICK_FRACTIONS;
    return MOTECH_OK;
}

static int restore(void *self, MoTechParticipantId participant, const void *present) {
    Toy *toy = self;
    memcpy(&toy->volume[participant], present, sizeof(toy->volume[0]));
    return MOTECH_OK;
}

static MoTechRollback *toy_create(Toy *toy, bool with_lag) {
    MoTechSimOps sim = {
        .table = MOTECH_TABLE_HEADER(MoTechSimOps),
        .self = toy,
        .capabilities = MOTECH_SIM_CAP_STEP_WORLD | MOTECH_SIM_CAP_STEP_MOVE |
                        MOTECH_SIM_CAP_PARTICIPANT_STATE | MOTECH_SIM_CAP_SHARED_RANDOM,
        .participant_state_bytes = sizeof(toy->pos[0]),
        .step_world = step_world,
        .step_move = step_move,
        .participant_save = participant_save,
        .participant_load = participant_load,
        .shared_random = shared_random,
    };
    MoTechLagOps lag = {.table = MOTECH_TABLE_HEADER(MoTechLagOps),
                        .self = toy,
                        .pose_bytes = sizeof(toy->volume[0]),
                        .capture = capture,
                        .shift = shift,
                        .restore = restore};
    MoTechRollbackConfig config = {
        .table = MOTECH_TABLE_HEADER(MoTechRollbackConfig),
        .tier = MOTECH_SIM_TIER_PREDICT,
        .authority = 1,
        .tick_rate = {TOY_TICKS_PER_SECOND, MOTECH_NS_PER_SECOND},
        .sim = &sim,
        .lag = with_lag ? &lag : nullptr,
        .history_ticks = TOY_HISTORY,
        .lag_ticks = with_lag ? TOY_LAG : 0,
        .lag_cap_us = with_lag ? TOY_CAP_US : 0,
    };
    MoTechRollback *ring = nullptr;
    CHECK_EQ(motech_rollback_create(&config, &ring), MOTECH_OK);
    return ring;
}

/* Steps one tick in which participant 1 moves one stride. */
static int step(Toy *toy) {
    uint64_t tick = motech_rollback_tick(toy->ring);
    MoTechMoveCmd cmd = {.tick = (uint32_t)tick, .axes = {TOY_STRIDE}};
    CHECK_EQ(motech_rollback_store(toy->ring, 1, tick, &cmd), MOTECH_OK);
    return motech_rollback_advance(toy->ring);
}

/* Builds a warmed up ring, so participant 1 stands at one stride per stepped tick. */
static void toy_start(Toy *toy) {
    toy->ring = toy_create(toy, true);
    CHECK_EQ(motech_rollback_reset(toy->ring, 0), MOTECH_OK);
    CHECK_EQ(motech_rollback_set_participants(toy->ring, 3, 1), MOTECH_OK);
    for (int i = 0; i < TOY_WARMUP; i++) {
        CHECK_EQ(step(toy), 1);
    }
    toy->shoot = true;
}

static void fire(Toy *toy, uint64_t tick, uint32_t fraction) {
    toy->view = (MoTechTickTime){.tick = tick, .fraction = fraction};
    CHECK_EQ(step(toy), 1);
}

static void test_blend(void) {
    Toy toy = {0};
    toy_start(&toy);
    fire(&toy, TOY_WARMUP - 2, TOY_STRIDE / 2);
    CHECK_EQ(toy.used.tick, (uint64_t)TOY_WARMUP - 2u);
    CHECK_EQ(toy.used.fraction, (uint32_t)TOY_STRIDE / 2u);
    CHECK_EQ(toy.seen[1], TOY_STRIDE * (TOY_WARMUP - 1) + TOY_STRIDE / 2);
    CHECK_EQ(toy.volume[1], TOY_STRIDE * (TOY_WARMUP + 1));
    motech_rollback_destroy(toy.ring);
}

static void test_limits(void) {
    Toy toy = {0};
    toy_start(&toy);
    fire(&toy, 0, 0);
    CHECK_EQ(toy.used.tick, (uint64_t)TOY_WARMUP - 4u);
    CHECK_EQ(toy.seen[1], TOY_STRIDE * (TOY_WARMUP - 3));
    MoTechRollbackStats stats = {.table = MOTECH_TABLE_HEADER(MoTechRollbackStats)};
    CHECK_EQ(motech_rollback_stats(toy.ring, &stats), MOTECH_OK);
    CHECK_EQ(stats.capped_rewinds, 1u);
    fire(&toy, (uint64_t)TOY_WARMUP * 10, 0);
    CHECK_EQ(toy.used.tick, (uint64_t)TOY_WARMUP);
    CHECK_EQ(toy.used.fraction, 0u);
    motech_rollback_destroy(toy.ring);
}

static void test_missing_pose_stays(void) {
    Toy toy = {0};
    toy_start(&toy);
    toy.pos[2] = TOY_STRIDE;
    toy.volume[2] = TOY_STRIDE;
    CHECK_EQ(motech_rollback_set_participants(toy.ring, 7, 1), MOTECH_OK);
    fire(&toy, TOY_WARMUP - 2, 0);
    CHECK_EQ(toy.seen[2], TOY_STRIDE);
    motech_rollback_destroy(toy.ring);
}

static void test_open_rewind(void) {
    Toy toy = {0};
    toy_start(&toy);
    toy.forget_restore = true;
    toy.view = (MoTechTickTime){.tick = TOY_WARMUP - 2};
    CHECK_EQ(step(&toy), MOTECH_ERR_CONTRACT);
    CHECK_EQ(toy.volume[1], TOY_STRIDE * (TOY_WARMUP + 1));
    motech_rollback_destroy(toy.ring);
}

static void test_refusals(void) {
    Toy toy = {0};
    toy_start(&toy);
    MoTechTickTime view = {0};
    MoTechTickTime used = {0};
    CHECK_EQ(motech_rollback_rewind(toy.ring, 0, &view, &used), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_restore(toy.ring), MOTECH_ERR_INVALID);
    motech_rollback_destroy(toy.ring);
    MoTechRollback *plain = toy_create(&toy, false);
    CHECK_EQ(motech_rollback_reset(plain, 0), MOTECH_OK);
    CHECK_EQ(motech_rollback_rewind(plain, 0, &view, &used), MOTECH_ERR_UNSUPPORTED);
    motech_rollback_destroy(plain);
}

int main(void) {
    test_begin();
    test_blend();
    test_limits();
    test_missing_pose_stays();
    test_open_rewind();
    test_refusals();
    return test_finish();
}

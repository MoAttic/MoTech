#include "check.h"
#include "motech/rollback.h"
#include "motech/shared_random.h"

enum { TOY_PLAYERS = 4, TOY_HISTORY = 8, TOY_RESIM = 4, TOY_RUN = 12, TOY_TICKS_PER_SECOND = 50 };

typedef struct Toy {
    int32_t pos[TOY_PLAYERS];
    MoTechSharedRandom shared;
    bool move_draws;
    MoTechStatePart part;
} Toy;

static int step_world(void *self, const MoTechSimInput *input) {
    Toy *toy = self;
    motech_shared_random_advance(&toy->shared);
    for (uint32_t p = 0; p < TOY_PLAYERS; p++) {
        if ((input->participants >> p & 1u) != 0) {
            toy->pos[p] += input->cmds[p].axes[0];
        }
    }
    return MOTECH_OK;
}

static int hash_world(void *self, uint64_t *out) {
    const Toy *toy = self;
    uint64_t hash = toy->shared.step;
    for (uint32_t p = 0; p < TOY_PLAYERS; p++) {
        hash = hash * 1099511628211u + (uint32_t)toy->pos[p];
    }
    *out = hash;
    return MOTECH_OK;
}

static int step_move(void *self, MoTechParticipantId participant, const MoTechMoveCmd *cmd,
                     void *state) {
    Toy *toy = self;
    int32_t pos = 0;
    (void)participant;
    memcpy(&pos, state, sizeof(pos));
    pos += cmd->axes[0];
    memcpy(state, &pos, sizeof(pos));
    if (toy->move_draws) {
        motech_shared_random_advance(&toy->shared);
    }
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

static constexpr size_t TOY_BYTES = TOY_PLAYERS * sizeof(int32_t) + MOTECH_SHARED_RANDOM_BYTES;

static int world_save(void *self, void *state, size_t capacity, size_t *size) {
    const Toy *toy = self;
    uint8_t *bytes = state;
    CHECK(capacity >= TOY_BYTES);
    *size = TOY_BYTES;
    memcpy(bytes, toy->pos, sizeof(toy->pos));
    return motech_shared_random_write(&toy->shared, bytes + sizeof(toy->pos));
}

static int world_restore(void *self, const void *state, size_t size) {
    Toy *toy = self;
    const uint8_t *bytes = state;
    CHECK_EQ(size, TOY_BYTES);
    memcpy(toy->pos, bytes, sizeof(toy->pos));
    return motech_shared_random_read(&toy->shared, bytes + sizeof(toy->pos),
                                     MOTECH_SHARED_RANDOM_BYTES);
}

static MoTechSharedRandom *shared_random(void *self) {
    Toy *toy = self;
    return &toy->shared;
}

static MoTechSimOps toy_ops(Toy *toy) {
    toy->part = (MoTechStatePart){.name = "toy",
                                  .self = toy,
                                  .max_bytes = TOY_BYTES,
                                  .save = world_save,
                                  .restore = world_restore,
                                  .hash = hash_world};
    MoTechSimOps ops = {
        .table = MOTECH_TABLE_HEADER(MoTechSimOps),
        .self = toy,
        .capabilities = MOTECH_SIM_CAP_STEP_WORLD | MOTECH_SIM_CAP_STEP_MOVE |
                        MOTECH_SIM_CAP_PARTICIPANT_STATE | MOTECH_SIM_CAP_WORLD_STATE |
                        MOTECH_SIM_CAP_SHARED_RANDOM,
        .participant_state_bytes = sizeof(toy->pos[0]),
        .state = {.parts = &toy->part, .count = 1},
        .step_world = step_world,
        .step_move = step_move,
        .participant_save = participant_save,
        .participant_load = participant_load,
        .shared_random = shared_random,
    };
    return ops;
}

static MoTechRollbackConfig toy_config(const MoTechSimOps *ops, uint32_t tier, uint32_t authority) {
    MoTechRollbackConfig config = {
        .table = MOTECH_TABLE_HEADER(MoTechRollbackConfig),
        .tier = tier,
        .authority = authority,
        .tick_rate = {TOY_TICKS_PER_SECOND, MOTECH_NS_PER_SECOND},
        .sim = ops,
        .history_ticks = TOY_HISTORY,
        .resim_ticks = tier == MOTECH_SIM_TIER_ROLLBACK ? TOY_RESIM : 0,
        .blend_us = MOTECH_ROLLBACK_BLEND_USUAL_US,
    };
    return config;
}

static MoTechRollback *toy_ring(Toy *toy, uint32_t tier, uint32_t authority, uint64_t mask) {
    motech_shared_random_start(&toy->shared, 1);
    MoTechSimOps ops = toy_ops(toy);
    MoTechRollbackConfig config = toy_config(&ops, tier, authority);
    MoTechRollback *ring = nullptr;
    CHECK_EQ(motech_rollback_create(&config, &ring), MOTECH_OK);
    CHECK_EQ(motech_rollback_reset(ring, 0), MOTECH_OK);
    CHECK_EQ(motech_rollback_set_participants(ring, mask, mask), MOTECH_OK);
    return ring;
}

static int store(MoTechRollback *ring, uint32_t participant, uint64_t tick, int move) {
    MoTechMoveCmd cmd = {.tick = (uint32_t)tick, .axes = {(int16_t)move}};
    return motech_rollback_store(ring, (MoTechParticipantId)participant, tick, &cmd);
}

static MoTechRollbackStats stats_of(const MoTechRollback *ring) {
    MoTechRollbackStats stats = {.table = MOTECH_TABLE_HEADER(MoTechRollbackStats)};
    CHECK_EQ(motech_rollback_stats(ring, &stats), MOTECH_OK);
    return stats;
}

static void test_refusals(void) {
    Toy toy = {0};
    MoTechSimOps ops = toy_ops(&toy);
    MoTechRollbackConfig config = toy_config(&ops, MOTECH_SIM_TIER_LOCKSTEP, 0);
    MoTechRollback *ring = nullptr;
    CHECK_EQ(motech_rollback_create(&config, &ring), MOTECH_ERR_INVALID);
    config.authority = 1;
    config.resim_ticks = 1;
    CHECK_EQ(motech_rollback_create(&config, &ring), MOTECH_ERR_INVALID);
    config.resim_ticks = 0;
    config.history_ticks = 1;
    CHECK_EQ(motech_rollback_create(&config, &ring), MOTECH_ERR_INVALID);
    CHECK(ring == nullptr);
    config.history_ticks = TOY_HISTORY;
    CHECK_EQ(motech_rollback_create(&config, &ring), MOTECH_OK);
    CHECK_EQ(motech_rollback_advance(ring), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_set_participants(ring, 1, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_tick(ring), 0u);
    CHECK_EQ(motech_rollback_reset(ring, 0), MOTECH_OK);
    CHECK_EQ(motech_rollback_set_participants(ring, 1, 2), MOTECH_ERR_INVALID);
    motech_rollback_destroy(ring);
    motech_rollback_destroy(nullptr);
}

static void test_lockstep(void) {
    Toy toy = {0};
    MoTechRollback *ring = toy_ring(&toy, MOTECH_SIM_TIER_LOCKSTEP, 1, 3);
    uint64_t tick = 0;
    CHECK_EQ(motech_rollback_confirmed_tick(ring, &tick), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(store(ring, 0, 0, 1), MOTECH_OK);
    CHECK_EQ(motech_rollback_advance(ring), 0);
    CHECK_EQ(store(ring, 1, 0, 2), MOTECH_OK);
    CHECK_EQ(motech_rollback_advance(ring), 1);
    CHECK_EQ(toy.pos[1], 2);
    CHECK_EQ(motech_rollback_confirmed_tick(ring, &tick), MOTECH_OK);
    CHECK_EQ(tick, 0u);
    CHECK_EQ(motech_rollback_hash(ring, 0, &tick), MOTECH_OK);
    CHECK_EQ(store(ring, 1, 0, 2), MOTECH_OK);
    CHECK_EQ(store(ring, 1, 0, 3), MOTECH_ERR_EXISTS);
    CHECK_EQ(store(ring, 1, 1 + TOY_HISTORY, 1), MOTECH_ERR_FULL);
    CHECK_EQ(store(ring, 1, TOY_HISTORY, 1), MOTECH_OK);
    CHECK_EQ(stats_of(ring).waits, 1u);
    motech_rollback_destroy(ring);
}

static void test_predict_host(void) {
    Toy toy = {0};
    MoTechRollback *ring = toy_ring(&toy, MOTECH_SIM_TIER_PREDICT, 1, 3);
    CHECK_EQ(store(ring, 1, 0, 5), MOTECH_OK);
    CHECK_EQ(motech_rollback_advance(ring), 1);
    CHECK_EQ(motech_rollback_advance(ring), 1);
    CHECK_EQ(toy.pos[1], 10);
    CHECK_EQ(store(ring, 1, 1, 7), MOTECH_ERR_READONLY);
    MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX];
    uint64_t received = 0;
    uint64_t repeated = 0;
    CHECK_EQ(motech_rollback_commands(ring, 1, cmds, &received, &repeated), MOTECH_OK);
    CHECK_EQ(received, 0u);
    CHECK_EQ(repeated, 3u);
    CHECK_EQ(cmds[1].axes[0], 5);
    CHECK_EQ(stats_of(ring).late, 1u);
    CHECK_EQ(stats_of(ring).repeated, 3u);
    CHECK_EQ(motech_rollback_hash(ring, 0, &received), MOTECH_ERR_UNSUPPORTED);
    motech_rollback_destroy(ring);
}

/* Runs a ring whose every command is on time and keeps the hash of each tick. */
static void reference_hashes(uint64_t hashes[TOY_RUN]) {
    Toy toy = {0};
    MoTechRollback *ring = toy_ring(&toy, MOTECH_SIM_TIER_ROLLBACK, 1, 3);
    for (uint64_t t = 0; t < TOY_RUN; t++) {
        CHECK_EQ(store(ring, 0, t, 1), MOTECH_OK);
        CHECK_EQ(store(ring, 1, t, (int)t * 3 + 1), MOTECH_OK);
        CHECK_EQ(motech_rollback_advance(ring), 1);
        CHECK_EQ(motech_rollback_hash(ring, t, &hashes[t]), MOTECH_OK);
    }
    motech_rollback_destroy(ring);
}

static void test_rollback_matches(void) {
    uint64_t expected[TOY_RUN] = {0};
    reference_hashes(expected);
    Toy toy = {0};
    MoTechRollback *ring = toy_ring(&toy, MOTECH_SIM_TIER_ROLLBACK, 1, 3);
    for (uint64_t t = 0; t < TOY_RUN; t++) {
        CHECK_EQ(store(ring, 0, t, 1), MOTECH_OK);
        if (t >= 2) {
            CHECK_EQ(store(ring, 1, t - 2, (int)(t - 2) * 3 + 1), MOTECH_OK);
        }
        CHECK_EQ(motech_rollback_advance(ring), 1);
    }
    for (uint64_t t = TOY_RUN - 5; t < TOY_RUN - 2; t++) {
        uint64_t hash = 0;
        CHECK_EQ(motech_rollback_hash(ring, t, &hash), MOTECH_OK);
        CHECK_EQ(hash, expected[t]);
    }
    CHECK(stats_of(ring).resimulated > 0);
    motech_rollback_destroy(ring);
}

static void test_rollback_waits(void) {
    Toy toy = {0};
    MoTechRollback *ring = toy_ring(&toy, MOTECH_SIM_TIER_ROLLBACK, 1, 3);
    for (uint64_t t = 0; t < TOY_RESIM; t++) {
        CHECK_EQ(store(ring, 0, t, 1), MOTECH_OK);
        CHECK_EQ(motech_rollback_advance(ring), 1);
    }
    CHECK_EQ(motech_rollback_advance(ring), 0);
    CHECK_EQ(store(ring, 1, 0, 9), MOTECH_OK);
    CHECK_EQ(motech_rollback_advance(ring), 1);
    CHECK_EQ(toy.pos[1], 9 * (TOY_RESIM + 1));
    CHECK_EQ(toy.shared.step, (uint64_t)TOY_RESIM + 1u);
    CHECK_EQ(stats_of(ring).waits, 1u);
    CHECK_EQ(stats_of(ring).resimulated, (uint64_t)TOY_RESIM);
    motech_rollback_destroy(ring);
}

static int reconcile(MoTechRollback *ring, uint64_t tick, int32_t pos) {
    return motech_rollback_reconcile(ring, 0, tick, &pos, sizeof(pos));
}

static void test_reconcile(void) {
    Toy toy = {0};
    MoTechRollback *ring = toy_ring(&toy, MOTECH_SIM_TIER_PREDICT, 0, 1);
    for (uint64_t t = 0; t < 3; t++) {
        CHECK_EQ(store(ring, 0, t, 1), MOTECH_OK);
        CHECK_EQ(motech_rollback_advance(ring), 1);
    }
    CHECK_EQ(toy.pos[0], 3);
    CHECK_EQ(toy.shared.step, 0u);
    CHECK_EQ(reconcile(ring, 3, 0), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_rollback_reconcile(ring, 0, 0, &toy, 1), MOTECH_ERR_FORMAT);
    CHECK_EQ(reconcile(ring, 0, 5), 1);
    CHECK_EQ(toy.pos[0], 7);
    CHECK_EQ(reconcile(ring, 1, 6), 0);
    CHECK_EQ(reconcile(ring, 0, 100), 0);
    uint64_t confirmed = 0;
    CHECK_EQ(motech_rollback_confirmed_tick(ring, &confirmed), MOTECH_OK);
    CHECK_EQ(confirmed, 1u);
    motech_rollback_destroy(ring);
}

static void test_correction_fades(void) {
    Toy toy = {0};
    MoTechRollback *ring = toy_ring(&toy, MOTECH_SIM_TIER_PREDICT, 0, 1);
    MoTechCorrection correction = {0};
    CHECK_EQ(motech_rollback_advance(ring), 1);
    CHECK_EQ(motech_rollback_correction(ring, 0, 0.0f, &correction), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(reconcile(ring, 0, 4), 1);
    CHECK_EQ(motech_rollback_correction(ring, 0, 1.0f, &correction), MOTECH_OK);
    CHECK_NEAR(correction.weight, 0.8, 1e-5);
    int32_t before = -1;
    int32_t after = -1;
    memcpy(&before, correction.before, sizeof(before));
    memcpy(&after, correction.after, sizeof(after));
    CHECK_EQ(before, 0);
    CHECK_EQ(after, 4);
    for (int i = 0; i < 5; i++) {
        CHECK_EQ(motech_rollback_advance(ring), 1);
    }
    CHECK_EQ(motech_rollback_correction(ring, 0, 0.0f, &correction), MOTECH_ERR_NOT_FOUND);
    motech_rollback_destroy(ring);
}

static void test_move_may_not_draw(void) {
    Toy toy = {.move_draws = true};
    MoTechRollback *ring = toy_ring(&toy, MOTECH_SIM_TIER_PREDICT, 0, 1);
    CHECK_EQ(motech_rollback_advance(ring), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_rollback_advance(ring), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_reset(ring, 0), MOTECH_OK);
    motech_rollback_destroy(ring);
}

static MoTechRollback *rate_ring(Toy *toy, uint64_t hz, uint32_t tier, uint32_t authority) {
    motech_shared_random_start(&toy->shared, 1);
    MoTechSimOps ops = toy_ops(toy);
    MoTechRollbackConfig config = toy_config(&ops, tier, authority);
    config.tick_rate = (MoTechTickRate){hz, MOTECH_NS_PER_SECOND};
    uint64_t mask = authority == 0 ? 1 : 3;
    MoTechRollback *ring = nullptr;
    CHECK_EQ(motech_rollback_create(&config, &ring), MOTECH_OK);
    CHECK_EQ(motech_rollback_reset(ring, 0), MOTECH_OK);
    CHECK_EQ(motech_rollback_set_participants(ring, mask, mask), MOTECH_OK);
    return ring;
}

/* A correction fades over the same time at any rate, so over a different count of ticks. */
static void test_correction_follows_tick_rate(uint64_t hz) {
    Toy toy = {0};
    MoTechRollback *ring = rate_ring(&toy, hz, MOTECH_SIM_TIER_PREDICT, 0);
    MoTechCorrection correction = {0};
    CHECK_EQ(motech_rollback_advance(ring), 1);
    CHECK_EQ(reconcile(ring, 0, 4), 1);
    double blend_s = (double)MOTECH_ROLLBACK_BLEND_USUAL_US / 1e6;
    uint64_t fading = 0;
    while (motech_rollback_correction(ring, 0, 0.0f, &correction) == MOTECH_OK) {
        CHECK_NEAR(correction.weight, 1.0 - (double)fading / (double)hz / blend_s, 1e-5);
        CHECK_EQ(motech_rollback_advance(ring), 1);
        fading++;
    }
    CHECK_EQ(fading, (hz + 9) / 10); /* the ticks that start within 100 ms */
    CHECK_EQ(motech_rollback_correction(ring, 0, 1.5f, &correction), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_correction(ring, 0, NAN, &correction), MOTECH_ERR_INVALID);
    motech_rollback_destroy(ring);
}

/* Ticks cross the 32 bit wrap of a command while a late one still resimulates. */
static void test_rollback_across_wire_wrap(uint64_t hz) {
    constexpr uint64_t start = UINT32_MAX - 1ull;
    Toy toy = {0};
    MoTechRollback *ring = rate_ring(&toy, hz, MOTECH_SIM_TIER_ROLLBACK, 1);
    CHECK_EQ(motech_rollback_reset(ring, start), MOTECH_OK);
    for (uint64_t t = start; t < start + TOY_RESIM; t++) {
        CHECK_EQ(store(ring, 0, t, 1), MOTECH_OK);
        CHECK_EQ(motech_rollback_advance(ring), 1);
    }
    CHECK_EQ(motech_rollback_advance(ring), 0);
    for (uint64_t t = start; t < start + TOY_RESIM; t++) {
        CHECK_EQ(store(ring, 1, t, 2), MOTECH_OK);
    }
    CHECK_EQ(motech_rollback_advance(ring), 1);
    uint64_t confirmed = 0;
    CHECK_EQ(motech_rollback_confirmed_tick(ring, &confirmed), MOTECH_OK);
    CHECK_EQ(confirmed, start + TOY_RESIM - 1);
    CHECK_EQ(toy.pos[1], 2 * (TOY_RESIM + 1));
    CHECK_EQ(store(ring, 1, start, 3), MOTECH_ERR_EXISTS);
    CHECK_EQ(store(ring, 1, start - 1, 3), MOTECH_ERR_READONLY);
    CHECK_EQ(store(ring, MOTECH_PARTICIPANT_MAX, start, 3), MOTECH_ERR_INVALID);
    motech_rollback_destroy(ring);
}

static int pose_capture(void *self, MoTechParticipantId participant, void *pose) {
    const Toy *toy = self;
    memcpy(pose, &toy->pos[participant], sizeof(toy->pos[0]));
    return MOTECH_OK;
}

static int pose_shift(void *, MoTechParticipantId, const void *, const void *, uint32_t) {
    return MOTECH_OK;
}

static int pose_restore(void *, MoTechParticipantId, const void *) {
    return MOTECH_OK;
}

/* A title that rewinds once per step to a view at tick 0. */
typedef struct Rewinder {
    Toy toy; /* first, so the toy callbacks take the same self */
    MoTechRollback *ring;
    MoTechTickTime used;
} Rewinder;

static int rewinding_step(void *self, const MoTechSimInput *input) {
    Rewinder *rewinder = self;
    MoTechTickTime view = {0};
    CHECK_EQ(motech_rollback_rewind(rewinder->ring, 0, &view, &rewinder->used), MOTECH_OK);
    CHECK_EQ(motech_rollback_restore(rewinder->ring), MOTECH_OK);
    return step_world(self, input);
}

/* The rewind reaches the cap in time or the depth of the pose ring, whichever is shorter. */
static void test_rewind_window_follows_tick_rate(uint64_t hz, uint64_t scale, uint64_t oldest_age) {
    constexpr uint64_t ticks = MOTECH_ROLLBACK_LAG_MAX_TICKS + 8;
    Rewinder rewinder = {0};
    motech_shared_random_start(&rewinder.toy.shared, 1);
    MoTechSimOps ops = toy_ops(&rewinder.toy);
    ops.self = &rewinder;
    ops.step_world = rewinding_step;
    MoTechLagOps lag = {.table = MOTECH_TABLE_HEADER(MoTechLagOps),
                        .self = &rewinder.toy,
                        .pose_bytes = sizeof(rewinder.toy.pos[0]),
                        .capture = pose_capture,
                        .shift = pose_shift,
                        .restore = pose_restore};
    MoTechRollbackConfig config = toy_config(&ops, MOTECH_SIM_TIER_PREDICT, 1);
    /* The same rate in larger terms must not overflow the window math. */
    config.tick_rate = (MoTechTickRate){hz * scale, MOTECH_NS_PER_SECOND * scale};
    config.lag = &lag;
    config.lag_ticks = MOTECH_ROLLBACK_LAG_MAX_TICKS;
    config.lag_cap_us = MOTECH_ROLLBACK_LAG_CAP_USUAL_US;
    CHECK_EQ(motech_rollback_create(&config, &rewinder.ring), MOTECH_OK);
    CHECK_EQ(motech_rollback_reset(rewinder.ring, 0), MOTECH_OK);
    CHECK_EQ(motech_rollback_set_participants(rewinder.ring, 3, 0), MOTECH_OK);
    for (uint64_t t = 0; t < ticks; t++) {
        CHECK_EQ(motech_rollback_advance(rewinder.ring), 1);
    }
    /* The last step saw the tick before it as the present. */
    uint64_t age = (ticks - 2) * MOTECH_TICK_FRACTIONS -
                   (rewinder.used.tick * MOTECH_TICK_FRACTIONS + rewinder.used.fraction);
    CHECK_EQ(age, oldest_age);
    motech_rollback_destroy(rewinder.ring);
}

/* Refuses one hostile config and writes no ring. */
static void expect_refused(const MoTechRollbackConfig *config, int status) {
    MoTechRollback *ring = nullptr;
    CHECK_EQ(motech_rollback_create(config, &ring), status);
    CHECK(ring == nullptr);
}

static void test_hostile_configs(void) {
    Toy toy = {0};
    MoTechSimOps ops = toy_ops(&toy);
    MoTechRollbackConfig good = toy_config(&ops, MOTECH_SIM_TIER_ROLLBACK, 1);
    MoTechRollback *ring = nullptr;
    CHECK_EQ(motech_rollback_create(nullptr, &ring), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_create(&good, nullptr), MOTECH_ERR_INVALID);

    const uint32_t histories[] = {0, 1, MOTECH_ROLLBACK_HISTORY_MAX_TICKS + 1u, UINT32_MAX};
    for (size_t i = 0; i < sizeof(histories) / sizeof(histories[0]); i++) {
        MoTechRollbackConfig config = good;
        config.history_ticks = histories[i];
        expect_refused(&config, MOTECH_ERR_INVALID);
    }
    const uint32_t resims[] = {0, TOY_HISTORY, MOTECH_ROLLBACK_RESIM_MAX_TICKS + 1u, UINT32_MAX};
    for (size_t i = 0; i < sizeof(resims) / sizeof(resims[0]); i++) {
        MoTechRollbackConfig config = good;
        config.resim_ticks = resims[i];
        expect_refused(&config, MOTECH_ERR_INVALID);
    }
    const MoTechTickRate rates[] = {
        {0, MOTECH_NS_PER_SECOND},
        {37, 0},
        {1001, MOTECH_NS_PER_SECOND},
        {MOTECH_TICK_RATE_MAX_TICKS + 1u, MOTECH_TICK_RATE_MAX_PERIOD_NS},
        {984, MOTECH_TICK_RATE_MAX_PERIOD_NS + 1u},
        {UINT64_MAX, UINT64_MAX}};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        MoTechRollbackConfig config = good;
        config.tick_rate = rates[i];
        expect_refused(&config, MOTECH_ERR_INVALID);
    }
    MoTechRollbackConfig config = good;
    config.authority = 2;
    expect_refused(&config, MOTECH_ERR_INVALID);
    config = good;
    config.reserved = 1;
    expect_refused(&config, MOTECH_ERR_INVALID);
    config = good;
    config.lag_cap_us = 1; /* a cap without lag compensation */
    expect_refused(&config, MOTECH_ERR_INVALID);
    config = good;
    config.sim = nullptr;
    expect_refused(&config, MOTECH_ERR_INVALID);
    config = good;
    config.table.struct_size = 0;
    expect_refused(&config, MOTECH_ERR_CONTRACT);

    MoTechLagOps lag = {.table = MOTECH_TABLE_HEADER(MoTechLagOps),
                        .self = &toy,
                        .pose_bytes = sizeof(toy.pos[0]),
                        .capture = pose_capture,
                        .shift = pose_shift,
                        .restore = pose_restore};
    MoTechRollbackConfig lagged = toy_config(&ops, MOTECH_SIM_TIER_PREDICT, 1);
    lagged.lag = &lag;
    lagged.lag_ticks = MOTECH_ROLLBACK_LAG_MAX_TICKS + 1u;
    lagged.lag_cap_us = MOTECH_ROLLBACK_LAG_CAP_USUAL_US;
    expect_refused(&lagged, MOTECH_ERR_INVALID);
    lagged.lag_ticks = MOTECH_ROLLBACK_LAG_MAX_TICKS;
    lagged.lag_cap_us = MOTECH_ROLLBACK_LAG_CAP_MAX_US + 1u;
    expect_refused(&lagged, MOTECH_ERR_INVALID);
    lagged.lag_cap_us = UINT32_MAX;
    expect_refused(&lagged, MOTECH_ERR_INVALID);
}

static void test_null_ring(void) {
    MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX] = {0};
    MoTechCorrection correction = {0};
    MoTechRollbackStats stats = {.table = MOTECH_TABLE_HEADER(MoTechRollbackStats)};
    MoTechTickTime view = {0};
    uint64_t a = 0;
    uint64_t b = 0;
    int32_t pos = 0;
    CHECK_EQ(motech_rollback_reset(nullptr, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_set_participants(nullptr, 1, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(store(nullptr, 0, 0, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_advance(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_tick(nullptr), 0u);
    CHECK_EQ(motech_rollback_confirmed_tick(nullptr, &a), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_commands(nullptr, 0, cmds, &a, &b), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_reconcile(nullptr, 0, 0, &pos, sizeof(pos)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_correction(nullptr, 0, 0.0f, &correction), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_hash(nullptr, 0, &a), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_stats(nullptr, &stats), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_rewind(nullptr, 0, &view, &view), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_restore(nullptr), MOTECH_ERR_INVALID);
}

/* Ticks, sizes, ids and alphas far out of range on a running ring. */
static void test_hostile_calls(void) {
    Toy toy = {0};
    MoTechRollback *ring = toy_ring(&toy, MOTECH_SIM_TIER_PREDICT, 0, 1);
    CHECK_EQ(motech_rollback_advance(ring), 1);
    CHECK_EQ(store(ring, 0, UINT64_MAX, 1), MOTECH_ERR_FULL);
    CHECK_EQ(motech_rollback_store(ring, 0, 1, nullptr), MOTECH_ERR_INVALID);
    MoTechMoveCmd other = {.tick = 2};
    CHECK_EQ(motech_rollback_store(ring, 0, 1, &other), MOTECH_ERR_INVALID);

    MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX] = {0};
    uint64_t received = 0;
    uint64_t repeated = 0;
    CHECK_EQ(motech_rollback_commands(ring, UINT64_MAX, cmds, &received, &repeated),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_rollback_commands(ring, 0, nullptr, &received, &repeated), MOTECH_ERR_INVALID);

    int32_t pos = 0;
    CHECK_EQ(reconcile(ring, UINT64_MAX, 0), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_rollback_reconcile(ring, 0, 0, &pos, 0), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_rollback_reconcile(ring, 0, 0, &pos, SIZE_MAX), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_rollback_reconcile(ring, 0, 0, nullptr, sizeof(pos)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_reconcile(ring, 1, 0, &pos, sizeof(pos)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_reconcile(ring, MOTECH_PARTICIPANT_MAX, 0, &pos, sizeof(pos)),
             MOTECH_ERR_INVALID);

    MoTechCorrection correction = {0};
    const float alphas[] = {-0.5f, INFINITY, -INFINITY, NAN};
    for (size_t i = 0; i < sizeof(alphas) / sizeof(alphas[0]); i++) {
        CHECK_EQ(motech_rollback_correction(ring, 0, alphas[i], &correction), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_rollback_correction(ring, MOTECH_PARTICIPANT_MAX, 0.0f, &correction),
             MOTECH_ERR_INVALID);

    MoTechRollbackStats stats = {.table = MOTECH_TABLE_HEADER(MoTechRollbackStats)};
    stats.table.struct_size = 0;
    CHECK_EQ(motech_rollback_stats(ring, &stats), MOTECH_ERR_CONTRACT);
    MoTechTickTime view = {0};
    CHECK_EQ(motech_rollback_rewind(ring, 0, &view, &view), MOTECH_ERR_UNSUPPORTED);
    CHECK_EQ(motech_rollback_restore(ring), MOTECH_ERR_INVALID);
    motech_rollback_destroy(ring);
}

/* A blend of 0 snaps at once and the longest blend barely fades in three ticks. */
static void test_blend_extremes(uint64_t hz) {
    const uint32_t blends[] = {0, UINT32_MAX};
    for (size_t i = 0; i < sizeof(blends) / sizeof(blends[0]); i++) {
        Toy toy = {0};
        motech_shared_random_start(&toy.shared, 1);
        MoTechSimOps ops = toy_ops(&toy);
        MoTechRollbackConfig config = toy_config(&ops, MOTECH_SIM_TIER_PREDICT, 0);
        config.tick_rate = (MoTechTickRate){hz, MOTECH_NS_PER_SECOND};
        config.blend_us = blends[i];
        MoTechRollback *ring = nullptr;
        CHECK_EQ(motech_rollback_create(&config, &ring), MOTECH_OK);
        CHECK_EQ(motech_rollback_reset(ring, 0), MOTECH_OK);
        CHECK_EQ(motech_rollback_set_participants(ring, 1, 1), MOTECH_OK);
        CHECK_EQ(motech_rollback_advance(ring), 1);
        CHECK_EQ(reconcile(ring, 0, 4), 1);
        for (int tick = 0; tick < 3; tick++) {
            CHECK_EQ(motech_rollback_advance(ring), 1);
        }
        MoTechCorrection correction = {0};
        int rc = motech_rollback_correction(ring, 0, 1.0f, &correction);
        CHECK_EQ(rc, blends[i] == 0 ? MOTECH_ERR_NOT_FOUND : MOTECH_OK);
        if (rc == MOTECH_OK) {
            CHECK_NEAR(correction.weight, 1.0 - 4.0 / (double)hz / ((double)blends[i] / 1e6), 1e-5);
        }
        motech_rollback_destroy(ring);
    }
}

/* A title that offers hostile views before a view from the far future. */
typedef struct Cheater {
    Toy toy; /* first, so the toy callbacks take the same self */
    MoTechRollback *ring;
} Cheater;

static int cheating_step(void *self, const MoTechSimInput *input) {
    Cheater *cheater = self;
    MoTechRollback *ring = cheater->ring;
    MoTechTickTime used = {0};
    const MoTechTickTime bad[] = {
        {.fraction = MOTECH_TICK_FRACTIONS}, {.fraction = UINT32_MAX}, {.reserved = 1}};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_EQ(motech_rollback_rewind(ring, 0, &bad[i], &used), MOTECH_ERR_INVALID);
    }
    MoTechTickTime future = {.tick = UINT64_MAX, .fraction = MOTECH_TICK_FRACTIONS - 1u};
    CHECK_EQ(motech_rollback_rewind(ring, MOTECH_PARTICIPANT_MAX, &future, &used),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_rewind(ring, 0, nullptr, &used), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_rewind(ring, 0, &future, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_restore(ring), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_rewind(ring, 0, &future, &used), MOTECH_OK);
    CHECK_EQ(used.tick, input->tick > 0 ? input->tick - 1u : 0u);
    CHECK_EQ(used.fraction, 0u);
    CHECK_EQ(motech_rollback_rewind(ring, 0, &future, &used), MOTECH_ERR_EXISTS);
    CHECK_EQ(motech_rollback_restore(ring), MOTECH_OK);
    CHECK_EQ(motech_rollback_restore(ring), MOTECH_ERR_INVALID);
    return step_world(self, input);
}

static void test_hostile_views(uint64_t hz) {
    Cheater cheater = {0};
    motech_shared_random_start(&cheater.toy.shared, 1);
    MoTechSimOps ops = toy_ops(&cheater.toy);
    ops.self = &cheater;
    ops.step_world = cheating_step;
    MoTechLagOps lag = {.table = MOTECH_TABLE_HEADER(MoTechLagOps),
                        .self = &cheater.toy,
                        .pose_bytes = sizeof(cheater.toy.pos[0]),
                        .capture = pose_capture,
                        .shift = pose_shift,
                        .restore = pose_restore};
    MoTechRollbackConfig config = toy_config(&ops, MOTECH_SIM_TIER_PREDICT, 1);
    config.tick_rate = (MoTechTickRate){hz, MOTECH_NS_PER_SECOND};
    config.lag = &lag;
    config.lag_ticks = 1;
    config.lag_cap_us = MOTECH_ROLLBACK_LAG_CAP_MAX_US;
    CHECK_EQ(motech_rollback_create(&config, &cheater.ring), MOTECH_OK);
    CHECK_EQ(motech_rollback_reset(cheater.ring, 0), MOTECH_OK);
    CHECK_EQ(motech_rollback_set_participants(cheater.ring, 3, 0), MOTECH_OK);
    for (int tick = 0; tick < 3; tick++) {
        CHECK_EQ(motech_rollback_advance(cheater.ring), 1);
    }
    motech_rollback_destroy(cheater.ring);
}

/* No tick follows the last number, so the ring refuses to step it and stays usable. */
static void test_last_tick(uint32_t tier) {
    Toy toy = {0};
    MoTechRollback *ring = toy_ring(&toy, tier, 1, 1);
    CHECK_EQ(motech_rollback_reset(ring, UINT64_MAX - 1), MOTECH_OK);
    CHECK_EQ(store(ring, 0, UINT64_MAX - 1, 1), MOTECH_OK);
    CHECK_EQ(motech_rollback_advance(ring), 1);
    CHECK_EQ(motech_rollback_advance(ring), MOTECH_ERR_FULL);
    CHECK_EQ(motech_rollback_tick(ring), UINT64_MAX);
    uint64_t confirmed = 0;
    CHECK_EQ(motech_rollback_confirmed_tick(ring, &confirmed), MOTECH_OK);
    CHECK_EQ(confirmed, UINT64_MAX - 1);
    motech_rollback_destroy(ring);
}

/* A title whose shot looks as far back as the pose ring goes and counts who it moved. */
typedef struct Rejoin {
    Toy toy; /* first, so the toy callbacks take the same self */
    MoTechRollback *ring;
    uint32_t shifted[TOY_PLAYERS];
    bool leave; /* participant 1 leaves inside this step */
} Rejoin;

static int rejoin_step(void *self, const MoTechSimInput *input) {
    Rejoin *rejoin = self;
    MoTechTickTime view = {0};
    MoTechTickTime used = {0};
    CHECK_EQ(motech_rollback_rewind(rejoin->ring, 0, &view, &used), MOTECH_OK);
    CHECK_EQ(motech_rollback_restore(rejoin->ring), MOTECH_OK);
    if (rejoin->leave) {
        CHECK_EQ(motech_rollback_set_participants(rejoin->ring, 1, 0), MOTECH_OK);
    }
    return step_world(self, input);
}

static int rejoin_shift(void *self, MoTechParticipantId participant, const void *, const void *,
                        uint32_t) {
    Rejoin *rejoin = self; /* the toy is the first member */
    rejoin->shifted[participant]++;
    return MOTECH_OK;
}

/* Whoever takes a free id is never rewound to where the one before stood. */
static void test_rejoin_has_no_old_poses(bool inside_step) {
    Rejoin rejoin = {0};
    motech_shared_random_start(&rejoin.toy.shared, 1);
    MoTechSimOps ops = toy_ops(&rejoin.toy);
    ops.self = &rejoin;
    ops.step_world = rejoin_step;
    MoTechLagOps lag = {.table = MOTECH_TABLE_HEADER(MoTechLagOps),
                        .self = &rejoin,
                        .pose_bytes = sizeof(rejoin.toy.pos[0]),
                        .capture = pose_capture,
                        .shift = rejoin_shift,
                        .restore = pose_restore};
    MoTechRollbackConfig config = toy_config(&ops, MOTECH_SIM_TIER_PREDICT, 1);
    config.lag = &lag;
    config.lag_ticks = MOTECH_ROLLBACK_LAG_USUAL_TICKS;
    config.lag_cap_us = MOTECH_ROLLBACK_LAG_CAP_MAX_US;
    CHECK_EQ(motech_rollback_create(&config, &rejoin.ring), MOTECH_OK);
    CHECK_EQ(motech_rollback_reset(rejoin.ring, 0), MOTECH_OK);
    CHECK_EQ(motech_rollback_set_participants(rejoin.ring, 3, 0), MOTECH_OK);
    for (int tick = 0; tick < 3; tick++) {
        CHECK_EQ(motech_rollback_advance(rejoin.ring), 1);
    }
    CHECK_EQ(rejoin.shifted[1], 2u); /* the first tick has no pose yet */
    rejoin.leave = inside_step;
    if (inside_step) {
        CHECK_EQ(motech_rollback_advance(rejoin.ring), 1);
        rejoin.leave = false;
    } else {
        CHECK_EQ(motech_rollback_set_participants(rejoin.ring, 1, 0), MOTECH_OK);
    }
    CHECK_EQ(motech_rollback_set_participants(rejoin.ring, 3, 0), MOTECH_OK);
    rejoin.shifted[1] = 0;
    CHECK_EQ(motech_rollback_advance(rejoin.ring), 1);
    CHECK_EQ(rejoin.shifted[1], 0u);
    for (int tick = 0; tick < 32; tick++) {
        CHECK_EQ(motech_rollback_advance(rejoin.ring), 1);
    }
    CHECK(rejoin.shifted[1] > 0); /* its own poses serve again */
    motech_rollback_destroy(rejoin.ring);
}

/* A client keeps no prediction, fade or settled tick of an id that stops being local. */
static void test_rejoin_has_no_old_prediction(uint64_t stay) {
    Toy toy = {0};
    MoTechRollback *ring = toy_ring(&toy, MOTECH_SIM_TIER_PREDICT, 0, 1);
    CHECK_EQ(store(ring, 0, 0, 1), MOTECH_OK);
    CHECK_EQ(motech_rollback_advance(ring), 1);
    CHECK_EQ(motech_rollback_advance(ring), 1);
    CHECK_EQ(reconcile(ring, 0, 5), 1);
    CHECK_EQ(motech_rollback_set_participants(ring, stay, 0), MOTECH_OK);
    CHECK_EQ(motech_rollback_set_participants(ring, 1, 1), MOTECH_OK);
    toy.pos[0] = 100;
    MoTechCorrection correction = {0};
    CHECK_EQ(motech_rollback_correction(ring, 0, 0.0f, &correction), MOTECH_ERR_NOT_FOUND);
    uint64_t confirmed = 0;
    CHECK_EQ(motech_rollback_confirmed_tick(ring, &confirmed), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(reconcile(ring, 1, 9), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(toy.pos[0], 100);
    CHECK_EQ(motech_rollback_advance(ring), 1);
    CHECK_EQ(reconcile(ring, 2, 9), 1); /* its own predictions serve again */
    motech_rollback_destroy(ring);
}

int main(void) {
    test_begin();
    test_rejoin_has_no_old_poses(false);
    test_rejoin_has_no_old_poses(true);
    test_rejoin_has_no_old_prediction(0); /* left the match */
    test_rejoin_has_no_old_prediction(1); /* stayed, driven elsewhere for a while */
    test_last_tick(MOTECH_SIM_TIER_PREDICT);
    test_last_tick(MOTECH_SIM_TIER_ROLLBACK);
    test_hostile_configs();
    test_null_ring();
    test_hostile_calls();
    test_blend_extremes(984);
    test_blend_extremes(37);
    test_hostile_views(984);
    test_hostile_views(37);
    test_correction_follows_tick_rate(984);
    test_correction_follows_tick_rate(37);
    test_rollback_across_wire_wrap(984);
    test_rollback_across_wire_wrap(37);
    /* 150 ms is 147.6 ticks at 984 Hz, past the ring, and 5.55 ticks at 37 Hz. */
    const uint64_t full_ring = (uint64_t)MOTECH_ROLLBACK_LAG_MAX_TICKS * MOTECH_TICK_FRACTIONS;
    const uint64_t capped = 150ull * 37 * MOTECH_TICK_FRACTIONS / 1000;
    test_rewind_window_follows_tick_rate(984, 1, full_ring);
    test_rewind_window_follows_tick_rate(984, 1000, full_ring);
    test_rewind_window_follows_tick_rate(37, 1, capped);
    test_rewind_window_follows_tick_rate(37, 1000, capped);
    test_refusals();
    test_lockstep();
    test_predict_host();
    test_rollback_matches();
    test_rollback_waits();
    test_reconcile();
    test_correction_fades();
    test_move_may_not_draw();
    return test_finish();
}

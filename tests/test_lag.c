#include "check.h"
#include "motech/rollback.h"
#include "motech/shared_random.h"
#include "weird.h"

enum {
    TOY_PLAYERS = 4,
    TOY_HISTORY = 16,
    TOY_LAG = 4,
    TOY_CAP_US = 60000, /* three ticks */
    TOY_TICKS_PER_SECOND = 50,
    TOY_STRIDE = 256, /* movement per tick, one unit per tick fraction */
    TOY_WARMUP = 10
};

typedef struct Toy Toy;

struct Toy {
    int32_t pos[TOY_PLAYERS];
    int32_t volume[TOY_PLAYERS]; /* the hit volume that a rewind moves */
    int32_t seen[TOY_PLAYERS];
    MoTechSharedRandom shared;
    MoTechRollback *ring;
    MoTechTickTime view;
    MoTechTickTime used;
    void (*in_step)(Toy *toy); /* runs inside step_world */
    MoTechParticipantId actor;
    uint64_t hz; /* 0 for the usual rate */
    int shift_status, restore_status;
    bool forget_restore;
};

static void look_back(Toy *toy) {
    CHECK_EQ(motech_rollback_rewind(toy->ring, toy->actor, &toy->view, &toy->used), MOTECH_OK);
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
    if (toy->in_step) {
        toy->in_step(toy);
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
    return toy->shift_status;
}

static int restore(void *self, MoTechParticipantId participant, const void *present) {
    Toy *toy = self;
    memcpy(&toy->volume[participant], present, sizeof(toy->volume[0]));
    return toy->restore_status;
}

/* The tables of a toy and the config that names them. */
typedef struct Setup {
    MoTechSimOps sim;
    MoTechLagOps lag;
    MoTechRollbackConfig config;
} Setup;

static void toy_setup(Toy *toy, bool with_lag, Setup *setup) {
    setup->sim = (MoTechSimOps){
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
    setup->lag = (MoTechLagOps){.table = MOTECH_TABLE_HEADER(MoTechLagOps),
                                .self = toy,
                                .pose_bytes = sizeof(toy->volume[0]),
                                .capture = capture,
                                .shift = shift,
                                .restore = restore};
    setup->config = (MoTechRollbackConfig){
        .table = MOTECH_TABLE_HEADER(MoTechRollbackConfig),
        .tier = MOTECH_SIM_TIER_PREDICT,
        .authority = 1,
        .tick_rate = {toy->hz ? toy->hz : TOY_TICKS_PER_SECOND, MOTECH_NS_PER_SECOND},
        .sim = &setup->sim,
        .lag = with_lag ? &setup->lag : nullptr,
        .history_ticks = TOY_HISTORY,
        .lag_ticks = with_lag ? TOY_LAG : 0,
        .lag_cap_us = with_lag ? TOY_CAP_US : 0,
    };
}

static MoTechRollback *toy_create(Toy *toy, bool with_lag) {
    Setup setup;
    toy_setup(toy, with_lag, &setup);
    MoTechRollback *ring = nullptr;
    CHECK_EQ(motech_rollback_create(&setup.config, &ring), MOTECH_OK);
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
    toy->in_step = look_back;
}

static void act(Toy *toy, uint64_t tick, uint32_t fraction) {
    toy->view = (MoTechTickTime){.tick = tick, .fraction = fraction};
    CHECK_EQ(step(toy), 1);
}

static void test_blend(void) {
    Toy toy = {0};
    toy_start(&toy);
    act(&toy, TOY_WARMUP - 2, TOY_STRIDE / 2);
    CHECK_EQ(toy.used.tick, (uint64_t)TOY_WARMUP - 2u);
    CHECK_EQ(toy.used.fraction, (uint32_t)TOY_STRIDE / 2u);
    CHECK_EQ(toy.seen[1], TOY_STRIDE * (TOY_WARMUP - 1) + TOY_STRIDE / 2);
    CHECK_EQ(toy.volume[1], TOY_STRIDE * (TOY_WARMUP + 1));
    motech_rollback_destroy(toy.ring);
}

static void test_limits(void) {
    Toy toy = {0};
    toy_start(&toy);
    act(&toy, 0, 0);
    CHECK_EQ(toy.used.tick, (uint64_t)TOY_WARMUP - 4u);
    CHECK_EQ(toy.seen[1], TOY_STRIDE * (TOY_WARMUP - 3));
    MoTechRollbackStats stats = {.table = MOTECH_TABLE_HEADER(MoTechRollbackStats)};
    CHECK_EQ(motech_rollback_stats(toy.ring, &stats), MOTECH_OK);
    CHECK_EQ(stats.capped_rewinds, 1u);
    act(&toy, (uint64_t)TOY_WARMUP * 10, 0);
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
    act(&toy, TOY_WARMUP - 2, 0);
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

/* The cap is a time, so the ticks it spans follow the rate until the pose ring ends. */
static void test_weird_rates(void) {
    static const double rates[] = {1.0, WEIRD_HZ_LOW, WEIRD_HZ_HIGH};
    constexpr uint64_t us_per_second = 1000000;
    for (size_t i = 0; i < sizeof rates / sizeof rates[0]; i++) {
        Toy toy = {.hz = (uint64_t)rates[i]};
        toy_start(&toy);
        act(&toy, 0, 0);
        uint64_t cap = (uint64_t)TOY_CAP_US * toy.hz * MOTECH_TICK_FRACTIONS / us_per_second;
        uint64_t ring = (uint64_t)TOY_LAG * MOTECH_TICK_FRACTIONS;
        uint64_t window = cap < ring ? cap : ring;
        uint64_t at = (uint64_t)(TOY_WARMUP - 1) * MOTECH_TICK_FRACTIONS - window;
        CHECK_EQ(toy.used.tick, at / MOTECH_TICK_FRACTIONS);
        CHECK_EQ(toy.used.fraction, (uint32_t)(at % MOTECH_TICK_FRACTIONS));
        CHECK_EQ(toy.seen[1], (int32_t)at + TOY_STRIDE);
        CHECK_EQ(toy.volume[1], TOY_STRIDE * (TOY_WARMUP + 1));
        motech_rollback_destroy(toy.ring);
    }
}

/* The actor stays put, and the farthest views give the two ends of what was captured. */
static void test_hostile_views(void) {
    Toy toy = {.actor = 1};
    toy_start(&toy);
    act(&toy, TOY_WARMUP - 2, 0);
    CHECK_EQ(toy.seen[1], TOY_STRIDE * (TOY_WARMUP + 1));
    toy.actor = 0;
    act(&toy, UINT64_MAX, MOTECH_TICK_FRACTIONS - 1);
    CHECK_EQ(toy.used.tick, (uint64_t)TOY_WARMUP);
    CHECK_EQ(toy.used.fraction, 0u);
    CHECK_EQ(motech_rollback_reset(toy.ring, 0), MOTECH_OK);
    toy.in_step = nullptr;
    CHECK_EQ(step(&toy), 1);
    toy.in_step = look_back;
    act(&toy, 0, 0);
    CHECK_EQ(toy.used.tick, 0u);
    CHECK_EQ(toy.used.fraction, 0u);
    motech_rollback_destroy(toy.ring);
}

/* Fires once and checks the view that was used. Gives the capped rewinds so far. */
static uint64_t fire_expect(Toy *toy, MoTechTickTime view, MoTechTickTime expected) {
    act(toy, view.tick, view.fraction);
    CHECK_EQ(toy->used.tick, expected.tick);
    CHECK_EQ(toy->used.fraction, expected.fraction);
    MoTechRollbackStats stats = {.table = MOTECH_TABLE_HEADER(MoTechRollbackStats)};
    CHECK_EQ(motech_rollback_stats(toy->ring, &stats), MOTECH_OK);
    return stats.capped_rewinds;
}

/* The cap is three ticks here: exactly that passes whole, one fraction more is capped. */
static void test_window_edge(void) {
    constexpr uint32_t last = MOTECH_TICK_FRACTIONS - 1;
    constexpr uint64_t now = TOY_WARMUP - 1; /* each shot moves the present by one tick */
    Toy toy = {0};
    toy_start(&toy);
    CHECK_EQ(
        fire_expect(&toy, (MoTechTickTime){.tick = now - 3}, (MoTechTickTime){.tick = now - 3}),
        0u);
    CHECK_EQ(fire_expect(&toy, (MoTechTickTime){.tick = now - 3, .fraction = last},
                         (MoTechTickTime){.tick = now - 2}),
             1u);
    /* a fraction on the present tick lies in the future and shows the present */
    CHECK_EQ(fire_expect(&toy, (MoTechTickTime){.tick = now + 2, .fraction = last},
                         (MoTechTickTime){.tick = now + 2}),
             1u);
    CHECK_EQ(fire_expect(&toy, (MoTechTickTime){.tick = now + 2, .fraction = last},
                         (MoTechTickTime){.tick = now + 2, .fraction = last}),
             1u);
    motech_rollback_destroy(toy.ring);
}

/* The largest lag settings build a ring. */
static void test_largest_config(void) {
    Toy toy = {.hz = 1000};
    Setup setup;
    toy_setup(&toy, true, &setup);
    setup.config.lag_ticks = MOTECH_ROLLBACK_LAG_MAX_TICKS;
    setup.config.lag_cap_us = MOTECH_ROLLBACK_LAG_CAP_MAX_US;
    MoTechRollback *ring = nullptr;
    CHECK_EQ(motech_rollback_create(&setup.config, &ring), MOTECH_OK);
    motech_rollback_destroy(ring);
}

/* Bad arguments inside a step open no rewind. */
static void probe_arguments(Toy *toy) {
    MoTechTickTime view = {0};
    MoTechTickTime used = {0};
    CHECK_EQ(motech_rollback_rewind(toy->ring, MOTECH_PARTICIPANT_MAX, &view, &used),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_rewind(toy->ring, 0, nullptr, &used), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_rewind(toy->ring, 0, &view, nullptr), MOTECH_ERR_INVALID);
    view.fraction = MOTECH_TICK_FRACTIONS;
    CHECK_EQ(motech_rollback_rewind(toy->ring, 0, &view, &used), MOTECH_ERR_INVALID);
    view = (MoTechTickTime){.reserved = 1};
    CHECK_EQ(motech_rollback_rewind(toy->ring, 0, &view, &used), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_restore(toy->ring), MOTECH_ERR_INVALID);
}

/* A failed shift puts everyone back and a failed restore still closes the rewind. */
static void probe_failures(Toy *toy) {
    MoTechTickTime view = {.tick = TOY_WARMUP - 2};
    MoTechTickTime used = {0};
    int32_t present = toy->volume[1];
    toy->shift_status = MOTECH_ERR_IO;
    CHECK_EQ(motech_rollback_rewind(toy->ring, 0, &view, &used), MOTECH_ERR_IO);
    CHECK_EQ(toy->volume[1], present);
    CHECK_EQ(motech_rollback_restore(toy->ring), MOTECH_ERR_INVALID);
    toy->shift_status = MOTECH_OK;
    CHECK_EQ(motech_rollback_rewind(toy->ring, 0, &view, &used), MOTECH_OK);
    toy->restore_status = MOTECH_ERR_IO;
    CHECK_EQ(motech_rollback_restore(toy->ring), MOTECH_ERR_IO);
    CHECK_EQ(toy->volume[1], present);
    CHECK_EQ(motech_rollback_restore(toy->ring), MOTECH_ERR_INVALID);
    toy->restore_status = MOTECH_OK;
}

static void test_inside_step(void) {
    static void (*const probes[])(Toy *) = {probe_arguments, probe_failures};
    for (size_t i = 0; i < sizeof probes / sizeof probes[0]; i++) {
        Toy toy = {0};
        toy_start(&toy);
        toy.in_step = probes[i];
        CHECK_EQ(step(&toy), 1);
        motech_rollback_destroy(toy.ring);
    }
}

/* A lag setting outside its bounds or a broken table writes no ring. */
static void test_refused_configs(void) {
    Toy toy = {0};
    Setup setup;
    MoTechRollback *ring = nullptr;
    static const uint32_t ticks[] = {0, MOTECH_ROLLBACK_LAG_MAX_TICKS + 1, UINT32_MAX};
    static const uint32_t caps[] = {0, MOTECH_ROLLBACK_LAG_CAP_MAX_US + 1, UINT32_MAX};
    for (size_t i = 0; i < sizeof ticks / sizeof ticks[0]; i++) {
        toy_setup(&toy, true, &setup);
        setup.config.lag_ticks = ticks[i];
        CHECK_EQ(motech_rollback_create(&setup.config, &ring), MOTECH_ERR_INVALID);
        toy_setup(&toy, true, &setup);
        setup.config.lag_cap_us = caps[i];
        CHECK_EQ(motech_rollback_create(&setup.config, &ring), MOTECH_ERR_INVALID);
    }
    static const uint32_t poses[] = {0, MOTECH_SIM_POSE_MAX_BYTES + 1, UINT32_MAX};
    for (size_t i = 0; i < sizeof poses / sizeof poses[0]; i++) {
        toy_setup(&toy, true, &setup);
        setup.lag.pose_bytes = poses[i];
        CHECK_EQ(motech_rollback_create(&setup.config, &ring), MOTECH_ERR_CONTRACT);
    }
    toy_setup(&toy, true, &setup);
    setup.lag.shift = nullptr;
    CHECK_EQ(motech_rollback_create(&setup.config, &ring), MOTECH_ERR_CONTRACT);
    CHECK(ring == nullptr);
    CHECK_EQ(motech_rollback_create(nullptr, &ring), MOTECH_ERR_INVALID);
    toy_setup(&toy, true, &setup);
    CHECK_EQ(motech_rollback_create(&setup.config, nullptr), MOTECH_ERR_INVALID);
    MoTechTickTime view = {0};
    CHECK_EQ(motech_rollback_rewind(nullptr, 0, &view, &view), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rollback_restore(nullptr), MOTECH_ERR_INVALID);
}

int main(void) {
    test_begin();
    test_blend();
    test_limits();
    test_missing_pose_stays();
    test_open_rewind();
    test_refusals();
    test_weird_rates();
    test_hostile_views();
    test_inside_step();
    test_refused_configs();
    test_window_edge();
    test_largest_config();
    return test_finish();
}

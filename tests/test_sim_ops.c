#include "check.h"
#include "motech/sim.h"

static int step_world(void *self, const MoTechSimInput *input) {
    (void)self;
    (void)input;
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
    (void)self;
    (void)participant;
    (void)state;
    return MOTECH_OK;
}

static int participant_load(void *self, MoTechParticipantId participant, const void *state) {
    (void)self;
    (void)participant;
    (void)state;
    return MOTECH_OK;
}

static int world_save(void *, void *, size_t, size_t *size) {
    *size = 0;
    return MOTECH_OK;
}

static int world_restore(void *, const void *, size_t) {
    return MOTECH_OK;
}

static int world_hash(void *, uint64_t *out) {
    *out = 0;
    return MOTECH_OK;
}

static MoTechStatePart g_part;

static MoTechSharedRandom *shared_random(void *self) {
    (void)self;
    return nullptr;
}

static MoTechSimOps full_ops(void) {
    g_part = (MoTechStatePart){.name = "world",
                               .max_bytes = 16,
                               .save = world_save,
                               .restore = world_restore,
                               .hash = world_hash};
    MoTechSimOps ops = {
        .table = MOTECH_TABLE_HEADER(MoTechSimOps),
        .capabilities = MOTECH_SIM_CAP_STEP_WORLD | MOTECH_SIM_CAP_STEP_MOVE |
                        MOTECH_SIM_CAP_PARTICIPANT_STATE | MOTECH_SIM_CAP_WORLD_STATE |
                        MOTECH_SIM_CAP_SHARED_RANDOM,
        .participant_state_bytes = 4,
        .state = {.parts = &g_part, .count = 1},
        .step_world = step_world,
        .step_move = step_move,
        .participant_save = participant_save,
        .participant_load = participant_load,
        .shared_random = shared_random,
    };
    return ops;
}

static void test_tiers(void) {
    MoTechSimOps ops = full_ops();
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_LOCKSTEP), MOTECH_OK);
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_PREDICT), MOTECH_OK);
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_ROLLBACK), MOTECH_OK);
    CHECK_EQ(motech_sim_ops_check(&ops, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_sim_ops_check(nullptr, MOTECH_SIM_TIER_LOCKSTEP), MOTECH_ERR_INVALID);
    ops.capabilities &= ~(uint32_t)MOTECH_SIM_CAP_WORLD_STATE;
    ops.state = (MoTechStateSet){0};
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_LOCKSTEP), MOTECH_ERR_UNSUPPORTED);
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_PREDICT), MOTECH_OK);
}

static void test_disagreement(void) {
    MoTechSimOps ops = full_ops();
    g_part.restore = nullptr;
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_PREDICT), MOTECH_ERR_CONTRACT);
    ops = full_ops();
    ops.capabilities &= ~(uint32_t)MOTECH_SIM_CAP_WORLD_STATE;
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_PREDICT), MOTECH_ERR_CONTRACT);
    ops = full_ops();
    ops.participant_state_bytes = MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES + 1;
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_PREDICT), MOTECH_ERR_CONTRACT);
    ops = full_ops();
    ops.state.count = 0;
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_ROLLBACK), MOTECH_ERR_CONTRACT);
}

/* Every size is tried at its limits, and a state list past its limit is never walked. */
static void test_limits(void) {
    MoTechSimOps ops = full_ops();
    ops.participant_state_bytes = MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES;
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_PREDICT), MOTECH_OK);
    ops.participant_state_bytes = 0;
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_PREDICT), MOTECH_ERR_CONTRACT);
    ops.participant_state_bytes = UINT32_MAX;
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_PREDICT), MOTECH_ERR_CONTRACT);
    ops = full_ops();
    ops.state.count = UINT32_MAX;
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_ROLLBACK), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_sim_ops_check(&ops, UINT32_MAX), MOTECH_ERR_INVALID);
}

static void test_prefix(void) {
    MoTechSimOps ops = full_ops();
    ops.table.struct_size = sizeof(MoTechTableHeader);
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_LOCKSTEP), MOTECH_ERR_CONTRACT);
    ops = full_ops();
    ops.table.abi_version = (MOTECH_ABI_MAJOR + 1u) << 16;
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_LOCKSTEP), MOTECH_ERR_VERSION);
}

static int capture(void *self, MoTechParticipantId participant, void *pose) {
    (void)self;
    (void)participant;
    (void)pose;
    return MOTECH_OK;
}

static int shift(void *self, MoTechParticipantId participant, const void *older, const void *newer,
                 uint32_t fraction) {
    (void)self;
    (void)participant;
    (void)older;
    (void)newer;
    (void)fraction;
    return MOTECH_OK;
}

static int restore(void *self, MoTechParticipantId participant, const void *present) {
    (void)self;
    (void)participant;
    (void)present;
    return MOTECH_OK;
}

static void test_lag_ops(void) {
    MoTechLagOps ops = {.table = MOTECH_TABLE_HEADER(MoTechLagOps),
                        .pose_bytes = 4,
                        .capture = capture,
                        .shift = shift,
                        .restore = restore};
    CHECK_EQ(motech_lag_ops_check(&ops), MOTECH_OK);
    CHECK_EQ(motech_lag_ops_check(nullptr), MOTECH_ERR_INVALID);
    ops.pose_bytes = MOTECH_SIM_POSE_MAX_BYTES + 1;
    CHECK_EQ(motech_lag_ops_check(&ops), MOTECH_ERR_CONTRACT);
    ops.pose_bytes = 4;
    ops.restore = nullptr;
    CHECK_EQ(motech_lag_ops_check(&ops), MOTECH_ERR_CONTRACT);
}

/* A pose size at each end of its range, and the tier just above the known ones. */
static void test_size_ends(void) {
    MoTechLagOps lag = {.table = MOTECH_TABLE_HEADER(MoTechLagOps),
                        .pose_bytes = MOTECH_SIM_POSE_MAX_BYTES,
                        .capture = capture,
                        .shift = shift,
                        .restore = restore};
    CHECK_EQ(motech_lag_ops_check(&lag), MOTECH_OK);
    lag.pose_bytes = 0;
    CHECK_EQ(motech_lag_ops_check(&lag), MOTECH_ERR_CONTRACT);
    lag.pose_bytes = UINT32_MAX;
    CHECK_EQ(motech_lag_ops_check(&lag), MOTECH_ERR_CONTRACT);
    const MoTechSimOps ops = full_ops();
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_ROLLBACK + 1), MOTECH_ERR_INVALID);
}

int main(void) {
    test_begin();
    test_size_ends();
    test_tiers();
    test_disagreement();
    test_limits();
    test_prefix();
    test_lag_ops();
    return test_finish();
}

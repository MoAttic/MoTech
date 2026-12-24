#include "check.h"
#include "motech/sim.h"

static int step_world(void *self, const MoTechSimInput *input) {
    (void)self;
    (void)input;
    return MOTECH_OK;
}

static int hash_world(void *self, uint64_t *out) {
    (void)self;
    *out = 0;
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

static int world_save(void *self, void *state) {
    (void)self;
    (void)state;
    return MOTECH_OK;
}

static int world_load(void *self, const void *state) {
    (void)self;
    (void)state;
    return MOTECH_OK;
}

static MoTechSharedRandom *shared_random(void *self) {
    (void)self;
    return nullptr;
}

static MoTechSimOps full_ops(void) {
    MoTechSimOps ops = {
        .table = MOTECH_TABLE_HEADER(MoTechSimOps),
        .capabilities = MOTECH_SIM_CAP_STEP_WORLD | MOTECH_SIM_CAP_HASH_WORLD |
                        MOTECH_SIM_CAP_STEP_MOVE | MOTECH_SIM_CAP_PARTICIPANT_STATE |
                        MOTECH_SIM_CAP_WORLD_STATE | MOTECH_SIM_CAP_SHARED_RANDOM,
        .participant_state_bytes = 4,
        .world_state_bytes = 16,
        .step_world = step_world,
        .hash_world = hash_world,
        .step_move = step_move,
        .participant_save = participant_save,
        .participant_load = participant_load,
        .world_save = world_save,
        .world_load = world_load,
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
    ops.capabilities &= ~(uint32_t)MOTECH_SIM_CAP_HASH_WORLD;
    ops.hash_world = nullptr;
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_LOCKSTEP), MOTECH_ERR_UNSUPPORTED);
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_PREDICT), MOTECH_OK);
}

static void test_disagreement(void) {
    MoTechSimOps ops = full_ops();
    ops.world_load = nullptr;
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_PREDICT), MOTECH_ERR_CONTRACT);
    ops = full_ops();
    ops.capabilities &= ~(uint32_t)MOTECH_SIM_CAP_WORLD_STATE;
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_PREDICT), MOTECH_ERR_CONTRACT);
    ops = full_ops();
    ops.participant_state_bytes = MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES + 1;
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_PREDICT), MOTECH_ERR_CONTRACT);
    ops = full_ops();
    ops.world_state_bytes = 0;
    CHECK_EQ(motech_sim_ops_check(&ops, MOTECH_SIM_TIER_ROLLBACK), MOTECH_ERR_CONTRACT);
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

int main(void) {
    test_begin();
    test_tiers();
    test_disagreement();
    test_prefix();
    test_lag_ops();
    return test_finish();
}

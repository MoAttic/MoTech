#include "motech/sim.h"

/**
 * @module The checks of the simulation and the lag compensation tables. A capability bit and its
 * callbacks MUST agree.
 */

/** The capability rows that bind a bit to its callbacks. */
enum { SIM_SLOT_ROWS = 6 };

/** One capability bit beside the truth about its callbacks. */
typedef struct SimSlotRow {
    uint32_t bit;
    bool all;
    bool any;
} SimSlotRow;

/** Lists the capability bits that a tier cannot run without. */
static uint32_t tier_capabilities(uint32_t tier) {
    if (tier == MOTECH_SIM_TIER_LOCKSTEP) {
        return MOTECH_SIM_CAP_STEP_WORLD | MOTECH_SIM_CAP_HASH_WORLD;
    }
    if (tier == MOTECH_SIM_TIER_PREDICT) {
        return MOTECH_SIM_CAP_STEP_WORLD | MOTECH_SIM_CAP_STEP_MOVE |
               MOTECH_SIM_CAP_PARTICIPANT_STATE | MOTECH_SIM_CAP_SHARED_RANDOM;
    }
    if (tier == MOTECH_SIM_TIER_ROLLBACK) {
        return MOTECH_SIM_CAP_STEP_WORLD | MOTECH_SIM_CAP_HASH_WORLD | MOTECH_SIM_CAP_WORLD_STATE |
               MOTECH_SIM_CAP_SHARED_RANDOM;
    }
    return 0;
}

/** Tests that every bit and its callback slots agree. */
static bool slots_agree(const MoTechSimOps *ops) {
    const SimSlotRow rows[SIM_SLOT_ROWS] = {
        {MOTECH_SIM_CAP_STEP_WORLD, ops->step_world != nullptr, ops->step_world != nullptr},
        {MOTECH_SIM_CAP_HASH_WORLD, ops->hash_world != nullptr, ops->hash_world != nullptr},
        {MOTECH_SIM_CAP_STEP_MOVE, ops->step_move != nullptr, ops->step_move != nullptr},
        {MOTECH_SIM_CAP_PARTICIPANT_STATE,
         ops->participant_save != nullptr && ops->participant_load != nullptr,
         ops->participant_save != nullptr || ops->participant_load != nullptr},
        {MOTECH_SIM_CAP_WORLD_STATE, ops->world_save != nullptr && ops->world_load != nullptr,
         ops->world_save != nullptr || ops->world_load != nullptr},
        {MOTECH_SIM_CAP_SHARED_RANDOM, ops->shared_random != nullptr,
         ops->shared_random != nullptr},
    };
    for (size_t i = 0; i < SIM_SLOT_ROWS; i++) {
        bool set = (ops->capabilities & rows[i].bit) != 0;
        if (set ? !rows[i].all : rows[i].any) {
            return false;
        }
    }
    return true;
}

/** Tests that a state size is set exactly when its capability bit is. */
static bool size_agrees(uint32_t capabilities, uint32_t bit, uint64_t bytes, uint64_t max) {
    if ((capabilities & bit) == 0) {
        return bytes == 0;
    }
    return bytes >= 1 && bytes <= max;
}

int motech_sim_ops_check(const MoTechSimOps *ops, uint32_t tier) {
    if (ops == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int rc =
        motech_table_check(&ops->table, MOTECH_TABLE_BYTES_THROUGH(MoTechSimOps, shared_random));
    if (rc != MOTECH_OK) {
        return rc;
    }
    uint32_t needed = tier_capabilities(tier);
    if (needed == 0) {
        return MOTECH_ERR_INVALID;
    }
    if ((ops->capabilities & needed) != needed) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    bool sized =
        size_agrees(ops->capabilities, MOTECH_SIM_CAP_PARTICIPANT_STATE,
                    ops->participant_state_bytes, MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES) &&
        size_agrees(ops->capabilities, MOTECH_SIM_CAP_WORLD_STATE, ops->world_state_bytes,
                    MOTECH_SIM_WORLD_STATE_MAX_BYTES);
    return sized && slots_agree(ops) ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

int motech_lag_ops_check(const MoTechLagOps *ops) {
    if (ops == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(&ops->table, MOTECH_TABLE_BYTES_THROUGH(MoTechLagOps, restore));
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool sized = ops->pose_bytes >= 1 && ops->pose_bytes <= MOTECH_SIM_POSE_MAX_BYTES;
    bool slots = ops->capture != nullptr && ops->shift != nullptr && ops->restore != nullptr;
    return sized && slots ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

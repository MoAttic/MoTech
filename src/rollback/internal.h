#ifndef MOTECH_ROLLBACK_INTERNAL_H
#define MOTECH_ROLLBACK_INTERNAL_H

#include "motech/rollback.h"

/*
 * Private seams of the rollback module. No game includes this file.
 *
 * The command ring has twice history_ticks slots, so a command stored history_ticks ahead never
 * overwrites one of the last history_ticks stepped ticks. Participant states, world states and
 * poses are written only by a step, so each has a ring of its own depth.
 */

/** Sizes of the fixed rings. */
enum {
    MOTECH_ROLLBACK_SLOT_FACTOR = 2,
    MOTECH_ROLLBACK_POSE_SLOTS = MOTECH_ROLLBACK_LAG_MAX_TICKS + 1
};

/** Everything the ring knows about the commands of one tick. */
typedef struct MoTechRollbackSlot {
    uint64_t tick;
    uint64_t active;   /* participants of the step */
    uint64_t received; /* commands that arrived */
    uint64_t repeated; /* stand ins of the step */
    uint64_t saved;    /* participants with a predicted state */
    uint64_t hash;
    size_t world_bytes; /* the size of the world saved before the tick */
    bool dirty;         /* a guess of this stepped tick was wrong */
    bool held;          /* the slot holds its tick, false while it is empty */
    MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX];
} MoTechRollbackSlot;

/** The tick ring. The regions behind the pointers share its one allocation. */
struct MoTechRollback {
    MoTechSimOps sim;
    MoTechLagOps lag;
    MoTechTickRate tick_rate;
    MoTechRollbackStats stats;
    uint32_t tier;
    uint32_t authority;
    uint32_t history_ticks;
    uint32_t resim_ticks;
    uint32_t lag_ticks;
    uint32_t lag_cap_us;
    uint32_t blend_us;
    bool has_lag;
    bool live;    /* reset and not ended by a failure */
    bool in_step; /* inside step_world */
    bool rewound;
    bool claimed; /* a slot was used since the ring was all zero */
    uint64_t next;
    uint64_t start;
    uint64_t open; /* the first tick that may still change */
    uint64_t active;
    uint64_t local;
    uint64_t shifted;
    uint64_t reconciled;
    uint64_t fading;
    uint64_t reconciled_tick[MOTECH_PARTICIPANT_MAX];
    uint64_t corrected_at[MOTECH_PARTICIPANT_MAX];
    uint64_t pose_tick[MOTECH_ROLLBACK_POSE_SLOTS];
    uint64_t pose_mask[MOTECH_ROLLBACK_POSE_SLOTS];
    MoTechMoveCmd last[MOTECH_PARTICIPANT_MAX];
    MoTechMoveCmd input[MOTECH_PARTICIPANT_MAX];
    size_t state_stride;
    size_t world_stride;
    size_t pose_stride;
    MoTechRollbackSlot *slots;
    uint8_t *states;
    uint8_t *worlds;
    uint8_t *poses;
    uint8_t *present;
    uint8_t *before;
    uint8_t *after;
    uint8_t *work;
};

/** Gives the mask bit of one participant id. */
static inline uint64_t motech_rollback_bit(uint32_t participant) {
    return (uint64_t)1 << participant;
}

/** Captures the poses of a stepped tick into the pose ring. */
int motech_lag_capture(MoTechRollback *rollback, const MoTechRollbackSlot *slot);
/** Restores every shifted participant in reverse order and closes the rewind. */
int motech_lag_restore_all(MoTechRollback *rollback);

#endif

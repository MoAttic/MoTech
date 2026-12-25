#ifndef MOTECH_ROLLBACK_H
#define MOTECH_ROLLBACK_H

#include <stddef.h>
#include <stdint.h>

#include "motech/participant.h"
#include "motech/plugin.h"
#include "motech/sim.h"
#include "motech/status.h"

/**
 * @module Layer 3 of netplay: one preallocated tick ring and the pose ring for lag compensation.
 * The tick ring steps a title through its simulation callbacks in the Lockstep, Predict or Rollback
 * tier. It knows no session and no transport. The caller moves commands, host states and hashes
 * between this layer and the session. The caller MUST reset a ring before any other call.
 */

#define MOTECH_ROLLBACK_HISTORY_MAX_TICKS 256u
#define MOTECH_ROLLBACK_RESIM_MAX_TICKS 16u
#define MOTECH_ROLLBACK_LAG_MAX_TICKS 64u
#define MOTECH_ROLLBACK_LAG_CAP_MAX_US 250000u

/* The values a title starts from. Nothing applies them silently. */
#define MOTECH_ROLLBACK_HISTORY_USUAL_TICKS 64u
#define MOTECH_ROLLBACK_RESIM_USUAL_TICKS 8u
#define MOTECH_ROLLBACK_LAG_USUAL_TICKS 16u
#define MOTECH_ROLLBACK_LAG_CAP_USUAL_US 150000u
#define MOTECH_ROLLBACK_BLEND_USUAL_US 100000u

/**
 * The settings of a tick ring.
 * @behavior Selects the tier, the rate, the side and the bounds of the ring. `authority` is 1 on
 * the host of a Predict match and on every machine of a Lockstep or Rollback match, and 0 on a
 * Predict client. `lag` with `lag_ticks` and `lag_cap_us` turns lag compensation on for a Predict
 * host.
 * @invariant history_ticks is from 2 to its maximum. resim_ticks is from 1 to its maximum and below
 * history_ticks for ROLLBACK and is 0 for every other tier. lag_ticks and lag_cap_us are both 0
 * exactly when `lag` is nullptr, and `lag` is nullptr unless the tier is PREDICT with authority.
 * The tables are copied. Their `self` and their state parts outlive the ring.
 */
typedef struct MoTechRollbackConfig {
    MoTechTableHeader table;
    uint32_t tier; /* MoTechSimTier */
    uint32_t authority;
    MoTechTickRate tick_rate;
    const MoTechSimOps *sim;
    const MoTechLagOps *lag;
    uint32_t history_ticks;
    uint32_t resim_ticks;
    uint32_t lag_ticks;
    uint32_t lag_cap_us;
    uint32_t blend_us; /* time over which a correction fades, 0 snaps */
    uint32_t reserved;
} MoTechRollbackConfig;

/**
 * The tick ring.
 * @behavior Holds commands, states and poses of the last history_ticks ticks.
 * @invariant All memory is allocated at creation. No later call allocates.
 */
typedef struct MoTechRollback MoTechRollback;

/**
 * Creates a tick ring.
 * @behavior Checks the config and the tables and writes a ring that waits for its first reset.
 * @invariant Returns the refusals of motech_table_check, motech_sim_ops_check and
 * motech_lag_ops_check, MOTECH_ERR_INVALID on a value outside the bounds of the config or
 * MOTECH_ERR_NOMEM. A refusal writes nothing and runs no callback.
 */
[[nodiscard]] int motech_rollback_create(const MoTechRollbackConfig *config, MoTechRollback **out);
/**
 * Destroys a tick ring.
 * @behavior Frees the ring. A null ring is ignored.
 * @invariant No callback runs.
 */
void motech_rollback_destroy(MoTechRollback *rollback);
/**
 * Starts the ring at a tick, as at match start or after a late join.
 * @behavior Drops all history and makes `tick` the next tick to step. The world is taken as it
 * stands.
 * @invariant Every other call returns MOTECH_ERR_INVALID before the first reset.
 */
[[nodiscard]] int motech_rollback_reset(MoTechRollback *rollback, uint64_t tick);
/**
 * Sets who takes part from the next tick on.
 * @behavior Stores the mask of live participants and the mask of those driven on this machine.
 * @invariant `local` is a subset of `active`, or the call returns MOTECH_ERR_INVALID. The poses of
 * an id that leaves `active` are dropped, and so are the predictions, the correction and the
 * reconciled tick of an id that leaves `local`. A later holder of the id inherits none of them.
 */
[[nodiscard]] int motech_rollback_set_participants(MoTechRollback *rollback, uint64_t active,
                                                   uint64_t local);
/**
 * Stores the command of one participant for the tick it names.
 * @behavior Clears the seat of the stored copy. In `ROLLBACK` a command that differs from the guess
 * of a stepped tick marks that tick for resimulation at the next advance. A host in `PREDICT` never
 * steps a past tick again, so a late command is refused there.
 * @invariant Returns MOTECH_OK for a new command and for an equal repeat, MOTECH_ERR_EXISTS for a
 * different command in a filled place, MOTECH_ERR_READONLY for a tick that can no longer change,
 * MOTECH_ERR_FULL for a tick beyond the ring and MOTECH_ERR_INVALID for bad arguments. Only
 * MOTECH_OK stores a command.
 */
[[nodiscard]] int motech_rollback_store(MoTechRollback *rollback, MoTechParticipantId participant,
                                        uint64_t tick, const MoTechMoveCmd *cmd);
/**
 * Runs the next tick.
 * @behavior Returns 1 after a step and 0 when the tick waits. `LOCKSTEP` waits until every live
 * participant has a command. A `PREDICT` host and `ROLLBACK` repeat the last command of a
 * participant that has none. `ROLLBACK` first resimulates from the oldest marked tick. It waits
 * when the oldest unconfirmed tick is resim_ticks old. A `PREDICT` client runs step_move for each
 * local participant and never runs step_world. A `PREDICT` host captures the poses after its step.
 * @invariant No controller runs in here. A callback failure is returned as is and ends the ring
 * until the next reset. A step_move that moved the shared random record returns
 * MOTECH_ERR_CONTRACT. A ring whose next tick is UINT64_MAX returns MOTECH_ERR_FULL instead of
 * stepping it, since no tick could follow it. The ring stays usable.
 */
[[nodiscard]] int motech_rollback_advance(MoTechRollback *rollback);
/**
 * The next tick to step.
 * @behavior Returns the tick that the next successful advance runs.
 * @invariant A ring before its first reset gives 0.
 */
[[nodiscard]] uint64_t motech_rollback_tick(const MoTechRollback *rollback);
/**
 * The newest tick that can no longer change.
 * @behavior Writes the last stepped tick whose commands were all received.
 * @invariant Returns MOTECH_ERR_NOT_FOUND while no such tick exists.
 */
[[nodiscard]] int motech_rollback_confirmed_tick(const MoTechRollback *rollback, uint64_t *out);
/**
 * Reads the commands that a stepped or waiting tick holds.
 * @behavior Writes one command per participant id, the mask of received commands and the mask of
 * repeats that stand in for missing ones.
 * @invariant `cmds` holds MOTECH_PARTICIPANT_MAX entries. A tick outside the ring returns
 * MOTECH_ERR_NOT_FOUND.
 */
[[nodiscard]] int motech_rollback_commands(const MoTechRollback *rollback, uint64_t tick,
                                           MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX],
                                           uint64_t *received, uint64_t *repeated);
/**
 * Checks a prediction against the host, in PREDICT without authority.
 * @behavior Compares the host state after `tick` with the stored prediction byte by byte. On a
 * difference it takes the host state, runs step_move for the later stored commands and loads the
 * result into the world. Returns 1 after a correction and 0 when the prediction was right.
 * @invariant A tick older than the newest reconciled one is ignored and gives 0. A tick outside the
 * ring returns MOTECH_ERR_NOT_FOUND and a wrong size returns MOTECH_ERR_FORMAT.
 */
[[nodiscard]] int motech_rollback_reconcile(MoTechRollback *rollback,
                                            MoTechParticipantId participant, uint64_t tick,
                                            const void *state, size_t size);

/**
 * The visible remainder of a correction.
 * @behavior Gives the predicted state before the last correction and the state after it at the same
 * tick. The weight of the old one falls from 1 to 0 over blend_us.
 * @invariant The views stay valid until the next call that takes the ring. A title that finds the
 * two states too far apart ignores the weight and draws the new one.
 */
typedef struct MoTechCorrection {
    const void *before;
    const void *after;
    float weight;
    uint32_t reserved;
} MoTechCorrection;

/**
 * Reads the correction that still fades.
 * @behavior Writes the correction of a local participant for the picture, `alpha` of a step after
 * the last tick.
 * @invariant Returns MOTECH_ERR_NOT_FOUND when nothing fades. The simulation never reads it.
 */
[[nodiscard]] int motech_rollback_correction(const MoTechRollback *rollback,
                                             MoTechParticipantId participant, float alpha,
                                             MoTechCorrection *out);
/**
 * The state hash of a tick, in LOCKSTEP and ROLLBACK.
 * @behavior Writes the total of motech_state_hash after a stepped and confirmed tick.
 * @invariant A tick that is not confirmed or left the ring returns MOTECH_ERR_NOT_FOUND. PREDICT
 * returns MOTECH_ERR_UNSUPPORTED.
 */
[[nodiscard]] int motech_rollback_hash(const MoTechRollback *rollback, uint64_t tick,
                                       uint64_t *out);

/**
 * Moves the other participants to where the actor saw them, on a PREDICT host.
 * @behavior Limits `view` to the lag cap and to the pose ring and writes the time it used. It
 * shifts every live participant other than the actor to that time.
 * @invariant Runs only inside step_world. A second rewind before motech_rollback_restore returns
 * MOTECH_ERR_EXISTS. A ring without lag compensation returns MOTECH_ERR_UNSUPPORTED. A view in the
 * future is limited to the present. The world and every loose object stay at the present.
 */
[[nodiscard]] int motech_rollback_rewind(MoTechRollback *rollback, MoTechParticipantId actor,
                                         const MoTechTickTime *view, MoTechTickTime *used);
/**
 * Puts every shifted participant back.
 * @behavior Runs restore for each participant that the last rewind shifted.
 * @invariant Returns MOTECH_ERR_INVALID without an open rewind. An advance that ends with an open
 * rewind returns MOTECH_ERR_CONTRACT.
 */
[[nodiscard]] int motech_rollback_restore(MoTechRollback *rollback);

/**
 * The counters of a ring since its last reset.
 * @behavior Counts steps, resimulated steps, corrections, repeated commands, refused late commands,
 * waits and rewinds that hit the cap.
 * @invariant The caller sets the size prefix. No counter ever falls between two resets.
 */
typedef struct MoTechRollbackStats {
    MoTechTableHeader table;
    uint64_t steps;
    uint64_t resimulated;
    uint64_t corrections;
    uint64_t repeated;
    uint64_t late;
    uint64_t waits;
    uint64_t capped_rewinds;
} MoTechRollbackStats;

/**
 * Reads the counters.
 * @behavior Writes the counters of the ring.
 * @invariant A null argument returns MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_rollback_stats(const MoTechRollback *rollback, MoTechRollbackStats *out);

#endif

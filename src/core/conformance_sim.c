#include "conformance_toy.h"
#include "motech/text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/**
 * @module Runs the simulation of a title twice from one saved state and compares every tick. A
 * failure names the first tick and the state part that differ. The move step MUST NOT move the
 * shared random record.
 */

/** The state of one two pass comparison of a title. */
typedef struct SimRun {
    MoTechConformance *report;
    const MoTechSimOps *ops;
    const MoTechMoveCmd *cmds;
    uint32_t ticks;
    uint64_t live;  /* participants with a command that is not all zero */
    size_t record;  /* bytes of the trace of one tick */
    uint8_t *trace; /* the first pass */
    uint8_t *again; /* the second pass */
    uint8_t *start; /* the saved world, or nullptr without world state */
    size_t start_bytes;
    uint8_t *states; /* the saved participant states, or nullptr */
} SimRun;

/** True when the simulation declares a capability. */
static bool has(const MoTechSimOps *ops, uint32_t cap) {
    return (ops->capabilities & cap) != 0u;
}

/** True when the id takes part in the run. */
static bool alive(const SimRun *run, uint32_t id) {
    return (run->live & (UINT64_C(1) << id)) != 0u;
}

/** Finds the participants of the run. */
static uint64_t live_mask(const MoTechMoveCmd *cmds, uint32_t ticks) {
    static const MoTechMoveCmd zero;
    uint64_t mask = 0;
    for (uint64_t i = 0; i < (uint64_t)ticks * MOTECH_PARTICIPANT_MAX; i++) {
        if (memcmp(&cmds[i], &zero, sizeof(zero)) != 0) {
            mask |= UINT64_C(1) << (i % MOTECH_PARTICIPANT_MAX);
        }
    }
    return mask;
}

/** Saves or restores every live participant state. */
static int copy_states(const SimRun *run, uint8_t *states, bool load) {
    const MoTechSimOps *ops = run->ops;
    for (uint32_t id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        if (!alive(run, id)) {
            continue;
        }
        uint8_t *at = states + (size_t)id * ops->participant_state_bytes;
        int rc = load ? ops->participant_load(ops->self, (MoTechParticipantId)id, at)
                      : ops->participant_save(ops->self, (MoTechParticipantId)id, at);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return MOTECH_OK;
}

/** Writes the hash, the shared record and the participant states after one tick. */
static int write_trace(const SimRun *run, uint8_t *out) {
    const MoTechSimOps *ops = run->ops;
    memset(out, 0, run->record);
    MoTechStateHash hash;
    int hashed = motech_state_hash(&ops->state, &hash);
    if (hashed != MOTECH_OK) {
        return hashed;
    }
    memcpy(out, &hash, sizeof(hash));
    out += sizeof(hash);
    if (has(ops, MOTECH_SIM_CAP_SHARED_RANDOM)) {
        int rc = motech_shared_random_write(ops->shared_random(ops->self), out);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    out += MOTECH_SHARED_RANDOM_BYTES;
    return has(ops, MOTECH_SIM_CAP_PARTICIPANT_STATE) ? copy_states(run, out, false) : MOTECH_OK;
}

/** Runs the world step of one tick. */
static int step_tick(const SimRun *run, uint32_t tick) {
    const MoTechSimOps *ops = run->ops;
    if (!has(ops, MOTECH_SIM_CAP_WORLD_STATE)) {
        return MOTECH_OK;
    }
    MoTechSimInput input = {.tick = tick,
                            .participants = run->live,
                            .cmds = run->cmds + (size_t)tick * MOTECH_PARTICIPANT_MAX};
    return ops->step_world(ops->self, &input);
}

/** Runs every tick once and writes one trace record per tick. */
static int run_pass(const SimRun *run, uint8_t *trace) {
    for (uint32_t tick = 0; tick < run->ticks; tick++) {
        int rc = step_tick(run, tick);
        rc = rc == MOTECH_OK ? write_trace(run, trace + (size_t)tick * run->record) : rc;
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return MOTECH_OK;
}

/** Runs the shared move step of one participant over every tick from its saved state. */
static int move_pass(const SimRun *run, uint32_t id, uint8_t *state) {
    const MoTechSimOps *ops = run->ops;
    memcpy(state, run->states + (size_t)id * ops->participant_state_bytes,
           ops->participant_state_bytes);
    for (uint32_t tick = 0; tick < run->ticks; tick++) {
        const MoTechMoveCmd *cmd = &run->cmds[(size_t)tick * MOTECH_PARTICIPANT_MAX + id];
        int rc = ops->step_move(ops->self, (MoTechParticipantId)id, cmd, state);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return MOTECH_OK;
}

/** True when the record of the simulation still has the given bytes. */
static bool record_is(const MoTechSimOps *ops, const uint8_t *want) {
    uint8_t now[MOTECH_SHARED_RANDOM_BYTES] = {0};
    return motech_shared_random_write(ops->shared_random(ops->self), now) == MOTECH_OK &&
           memcmp(now, want, sizeof(now)) == 0;
}

/** A moved state loads and saves back with the same bytes. The saved state is loaded again. */
static void check_round_trip(const SimRun *run, uint32_t id, const uint8_t *moved) {
    const MoTechSimOps *ops = run->ops;
    MoTechConformance *r = run->report;
    const MoTechParticipantId who = (MoTechParticipantId)id;
    uint8_t back[MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES] = {0};
    MOTECH_TOY_EXPECT(r, ops->participant_load(ops->self, who, moved) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, ops->participant_save(ops->self, who, back) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, memcmp(back, moved, ops->participant_state_bytes) == 0);
    const uint8_t *saved = run->states + (size_t)id * ops->participant_state_bytes;
    MOTECH_TOY_EXPECT(r, ops->participant_load(ops->self, who, saved) == MOTECH_OK);
}

/** The move step gives equal states twice and never moves the shared record. */
static void check_moves(const SimRun *run) {
    const MoTechSimOps *ops = run->ops;
    MoTechConformance *r = run->report;
    if (!has(ops, MOTECH_SIM_CAP_STEP_MOVE) || run->states == nullptr) {
        return;
    }
    uint8_t before[MOTECH_SHARED_RANDOM_BYTES] = {0};
    bool shared = has(ops, MOTECH_SIM_CAP_SHARED_RANDOM);
    if (shared) {
        MOTECH_TOY_EXPECT(r, motech_shared_random_write(ops->shared_random(ops->self), before) ==
                                 MOTECH_OK);
    }
    uint8_t first[MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES];
    uint8_t second[MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES];
    for (uint32_t id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        if (!alive(run, id)) {
            continue;
        }
        MOTECH_TOY_EXPECT(r, move_pass(run, id, first) == MOTECH_OK);
        MOTECH_TOY_EXPECT(r, move_pass(run, id, second) == MOTECH_OK);
        MOTECH_TOY_EXPECT(r, memcmp(first, second, ops->participant_state_bytes) == 0);
        check_round_trip(run, id, first);
    }
    MOTECH_TOY_EXPECT(r, !shared || record_is(ops, before));
}

/** Compares both passes and names the first tick and the part that differ. */
static void compare_passes(const SimRun *run) {
    enum { REASON_BYTES = 96 };
    for (uint32_t tick = 0; tick < run->ticks; tick++) {
        const size_t at = (size_t)tick * run->record;
        if (memcmp(run->trace + at, run->again + at, run->record) == 0) {
            continue;
        }
        MoTechStateHash first;
        MoTechStateHash second;
        memcpy(&first, run->trace + at, sizeof(first));
        memcpy(&second, run->again + at, sizeof(second));
        const uint32_t part = motech_state_diverged(&first, &second);
        const char *name =
            part < run->ops->state.count ? run->ops->state.parts[part].name : "participant state";
        char reason[REASON_BYTES];
        motech_text_message(reason, sizeof(reason), "tick %u differs first, in %s", tick, name);
        motech_toy_expect(run->report, false, reason, __LINE__);
        return;
    }
    MOTECH_TOY_EXPECT(run->report, run->ticks > 0);
}

/** Runs the world twice from the saved state and compares every tick. */
static void check_world(const SimRun *run) {
    const MoTechSimOps *ops = run->ops;
    MoTechConformance *r = run->report;
    if (run->start == nullptr) {
        return;
    }
    const bool first_ran = run_pass(run, run->trace) == MOTECH_OK;
    MOTECH_TOY_EXPECT(r, first_ran);
    MOTECH_TOY_EXPECT(r,
                      motech_state_restore(&ops->state, run->start, run->start_bytes) == MOTECH_OK);
    const bool second_ran = run_pass(run, run->again) == MOTECH_OK;
    MOTECH_TOY_EXPECT(r, second_ran);
    /* a pass that stopped early left the rest of its trace unwritten */
    if (first_ran && second_ran) {
        compare_passes(run);
    }
    MOTECH_TOY_EXPECT(r,
                      motech_state_restore(&ops->state, run->start, run->start_bytes) == MOTECH_OK);
}

/** Allocates the buffers of the run and saves the state it starts from. */
static int prepare(SimRun *run) {
    const MoTechSimOps *ops = run->ops;
    size_t state_bytes = (size_t)MOTECH_PARTICIPANT_MAX * ops->participant_state_bytes;
    run->record = sizeof(MoTechStateHash) + MOTECH_SHARED_RANDOM_BYTES + state_bytes;
    /* a long run of large states passes a 32 bit address space */
    if (run->ticks > SIZE_MAX / run->record) {
        return MOTECH_ERR_NOMEM;
    }
    run->trace = malloc((size_t)run->ticks * run->record);
    run->again = malloc((size_t)run->ticks * run->record);
    if (!run->trace || !run->again) {
        return MOTECH_ERR_NOMEM;
    }
    if (has(ops, MOTECH_SIM_CAP_PARTICIPANT_STATE)) {
        run->states = malloc(state_bytes);
        int rc = run->states ? copy_states(run, run->states, false) : MOTECH_ERR_NOMEM;
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    if (has(ops, MOTECH_SIM_CAP_WORLD_STATE)) {
        const size_t room = motech_state_bytes(&ops->state);
        run->start = malloc(room);
        return run->start ? motech_state_save(&ops->state, run->start, room, &run->start_bytes)
                          : MOTECH_ERR_NOMEM;
    }
    return MOTECH_OK;
}

int motech_conformance_sim(MoTechConformance *report, const MoTechSimOps *ops, uint32_t tier,
                           const MoTechMoveCmd *cmds, uint32_t ticks) {
    if (!report) {
        return MOTECH_ERR_INVALID;
    }
    int checked = motech_sim_ops_check(ops, tier);
    MOTECH_TOY_EXPECT(report, checked == MOTECH_OK);
    MOTECH_TOY_EXPECT(report, cmds != nullptr && ticks > 0);
    if (checked != MOTECH_OK || !cmds || ticks == 0) {
        return MOTECH_ERR_CONTRACT;
    }
    SimRun run = {
        .report = report, .ops = ops, .cmds = cmds, .ticks = ticks, .live = live_mask(cmds, ticks)};
    int rc = prepare(&run);
    MOTECH_TOY_EXPECT(report, rc == MOTECH_OK);
    if (rc == MOTECH_OK) {
        check_moves(&run);
        check_world(&run);
        if (run.states && !run.start) {
            MOTECH_TOY_EXPECT(report, copy_states(&run, run.states, true) == MOTECH_OK);
        }
    }
    free(run.trace);
    free(run.again);
    free(run.start);
    free(run.states);
    return motech_toy_verdict(report);
}

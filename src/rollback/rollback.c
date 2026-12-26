#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "motech/shared_random.h"

/** Unit factor between microseconds and nanoseconds. */
constexpr double ROLLBACK_NS_PER_US = 1000.0;

/** Byte offsets of the regions inside the one allocation of a ring. */
typedef struct RingLayout {
    size_t state_stride;
    size_t world_stride;
    size_t pose_stride;
    size_t slots;
    size_t states;
    size_t worlds;
    size_t poses;
    size_t present;
    size_t before;
    size_t after;
    size_t work;
    size_t total;
} RingLayout;

/** Rounds a size up to the strictest alignment of the machine. */
static size_t aligned(size_t size) {
    size_t unit = alignof(max_align_t);
    return (size + unit - 1u) / unit * unit;
}

/** Tests whether the config describes a Predict client. */
static bool is_client(const MoTechRollback *rollback) {
    return rollback->tier == MOTECH_SIM_TIER_PREDICT && rollback->authority == 0;
}

/** Tests the bounds of the history and resimulation settings. */
static bool depths_valid(const MoTechRollbackConfig *config) {
    if (config->history_ticks < 2 || config->history_ticks > MOTECH_ROLLBACK_HISTORY_MAX_TICKS) {
        return false;
    }
    if (config->tier != MOTECH_SIM_TIER_ROLLBACK) {
        return config->resim_ticks == 0;
    }
    return config->resim_ticks >= 1 && config->resim_ticks <= MOTECH_ROLLBACK_RESIM_MAX_TICKS &&
           config->resim_ticks < config->history_ticks;
}

/** Tests that lag compensation is either fully off or fully set for a Predict host. */
static bool lag_valid(const MoTechRollbackConfig *config) {
    if (config->lag == nullptr) {
        return config->lag_ticks == 0 && config->lag_cap_us == 0;
    }
    bool predicted = config->tier == MOTECH_SIM_TIER_PREDICT && config->authority == 1;
    bool ticks = config->lag_ticks >= 1 && config->lag_ticks <= MOTECH_ROLLBACK_LAG_MAX_TICKS;
    bool capped = config->lag_cap_us >= 1 && config->lag_cap_us <= MOTECH_ROLLBACK_LAG_CAP_MAX_US;
    return predicted && ticks && capped;
}

/** Checks the config and both tables before anything is allocated. */
static int config_check(const MoTechRollbackConfig *config) {
    int rc = motech_table_check(&config->table,
                                MOTECH_TABLE_BYTES_THROUGH(MoTechRollbackConfig, reserved));
    if (rc != MOTECH_OK) {
        return rc;
    }
    rc = motech_sim_ops_check(config->sim, config->tier);
    if (rc != MOTECH_OK) {
        return rc;
    }
    rc = config->lag != nullptr ? motech_lag_ops_check(config->lag) : MOTECH_OK;
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool predicting = config->authority == 0 && config->tier == MOTECH_SIM_TIER_PREDICT;
    bool sided = config->authority == 1 || predicting;
    bool stated = sided && config->reserved == 0 && motech_tick_rate_valid(config->tick_rate);
    bool valid = stated && depths_valid(config) && lag_valid(config);
    return valid ? MOTECH_OK : MOTECH_ERR_INVALID;
}

/** Places every region behind the ring and sums the size of the block. */
static RingLayout ring_layout(const MoTechRollbackConfig *config) {
    RingLayout at = {0};
    at.state_stride = aligned(config->sim->participant_state_bytes);
    at.world_stride = aligned(motech_state_bytes(&config->sim->state));
    at.pose_stride = config->lag != nullptr ? aligned(config->lag->pose_bytes) : 0;
    size_t pose_depth = config->lag != nullptr ? config->lag_ticks + 1u : 0;
    size_t states = MOTECH_PARTICIPANT_MAX * at.state_stride;
    size_t poses = MOTECH_PARTICIPANT_MAX * at.pose_stride;
    at.slots = aligned(sizeof(MoTechRollback));
    at.states = at.slots + aligned((size_t)config->history_ticks * MOTECH_ROLLBACK_SLOT_FACTOR *
                                   sizeof(MoTechRollbackSlot));
    at.worlds = at.states + config->history_ticks * states;
    at.poses = at.worlds + config->resim_ticks * at.world_stride;
    at.present = at.poses + pose_depth * poses;
    at.before = at.present + poses;
    at.after = at.before + states;
    at.work = at.after + states;
    at.total = at.work + at.state_stride;
    return at;
}

/** Points the ring at the regions of its block. */
static void ring_bind(MoTechRollback *rollback, const RingLayout *at) {
    uint8_t *block = (uint8_t *)rollback;
    void *slots = block + at->slots;
    rollback->slots = slots;
    rollback->state_stride = at->state_stride;
    rollback->world_stride = at->world_stride;
    rollback->pose_stride = at->pose_stride;
    rollback->states = block + at->states;
    rollback->worlds = block + at->worlds;
    rollback->poses = block + at->poses;
    rollback->present = block + at->present;
    rollback->before = block + at->before;
    rollback->after = block + at->after;
    rollback->work = block + at->work;
}

/** Copies the settings and the tables of a checked config. */
static void ring_configure(MoTechRollback *rollback, const MoTechRollbackConfig *config) {
    memcpy(&rollback->sim, config->sim, MOTECH_TABLE_BYTES_THROUGH(MoTechSimOps, shared_random));
    rollback->has_lag = config->lag != nullptr;
    if (config->lag != nullptr) {
        memcpy(&rollback->lag, config->lag, MOTECH_TABLE_BYTES_THROUGH(MoTechLagOps, restore));
    }
    rollback->tick_rate = config->tick_rate;
    rollback->tier = config->tier;
    rollback->authority = config->authority;
    rollback->history_ticks = config->history_ticks;
    rollback->resim_ticks = config->resim_ticks;
    rollback->lag_ticks = config->lag_ticks;
    rollback->lag_cap_us = config->lag_cap_us;
    rollback->blend_us = config->blend_us;
}

int motech_rollback_create(const MoTechRollbackConfig *config, MoTechRollback **out) {
    if (config == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int rc = config_check(config);
    if (rc != MOTECH_OK) {
        return rc;
    }
    RingLayout at = ring_layout(config);
    MoTechRollback *rollback = calloc(1, at.total);
    if (rollback == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    ring_bind(rollback, &at);
    ring_configure(rollback, config);
    *out = rollback;
    return MOTECH_OK;
}

void motech_rollback_destroy(MoTechRollback *rollback) {
    free(rollback);
}

int motech_rollback_reset(MoTechRollback *rollback, uint64_t tick) {
    if (rollback == nullptr || rollback->in_step) {
        return MOTECH_ERR_INVALID;
    }
    if (rollback->claimed) {
        size_t count = (size_t)rollback->history_ticks * MOTECH_ROLLBACK_SLOT_FACTOR;
        memset(rollback->slots, 0, count * sizeof(MoTechRollbackSlot));
        rollback->claimed = false;
    }
    memset(rollback->last, 0, sizeof(rollback->last));
    memset(rollback->pose_mask, 0, sizeof(rollback->pose_mask));
    memset(&rollback->stats, 0, sizeof(rollback->stats));
    rollback->next = tick;
    rollback->start = tick;
    rollback->open = tick;
    rollback->shifted = 0;
    rollback->reconciled = 0;
    rollback->fading = 0;
    rollback->rewound = false;
    rollback->live = true;
    return MOTECH_OK;
}

/**
 * Drops what the ring holds of ids that leave, so the next holder of an id inherits none of it.
 * Commands stay, since every machine must resimulate from the same ones.
 */
static void forget_leavers(MoTechRollback *rollback, uint64_t active, uint64_t local) {
    uint64_t gone = rollback->active & ~active;
    uint64_t handed = gone | (rollback->local & ~local);
    if (handed == 0) {
        return;
    }
    for (size_t i = 0; i < MOTECH_ROLLBACK_POSE_SLOTS; i++) {
        rollback->pose_mask[i] &= ~gone;
    }
    size_t count = (size_t)rollback->history_ticks * MOTECH_ROLLBACK_SLOT_FACTOR;
    for (size_t i = 0; i < count; i++) {
        rollback->slots[i].saved &= ~handed;
    }
    rollback->reconciled &= ~handed;
    rollback->fading &= ~handed;
}

int motech_rollback_set_participants(MoTechRollback *rollback, uint64_t active, uint64_t local) {
    if (rollback == nullptr || !rollback->live || (local & ~active) != 0) {
        return MOTECH_ERR_INVALID;
    }
    forget_leavers(rollback, active, local);
    rollback->active = active;
    rollback->local = local;
    return MOTECH_OK;
}

/** Gives the slot that a tick maps to. */
static MoTechRollbackSlot *slot_at(const MoTechRollback *rollback, uint64_t tick) {
    return &rollback
                ->slots[tick % ((uint64_t)rollback->history_ticks * MOTECH_ROLLBACK_SLOT_FACTOR)];
}

/** Gives the slot of a tick, emptied first when it held another one. */
static MoTechRollbackSlot *slot_claim(MoTechRollback *rollback, uint64_t tick) {
    MoTechRollbackSlot *slot = slot_at(rollback, tick);
    if (!slot->held || slot->tick != tick) {
        memset(slot, 0, sizeof(*slot));
        slot->tick = tick;
        slot->held = true;
        rollback->claimed = true;
    }
    return slot;
}

/** Tests whether a stepped tick is still held. */
static bool stepped_in_ring(const MoTechRollback *rollback, uint64_t tick) {
    return tick >= rollback->start && tick < rollback->next &&
           rollback->next - tick <= rollback->history_ticks;
}

/** Gives the predicted state of a participant after a tick. */
static uint8_t *state_at(const MoTechRollback *rollback, uint64_t tick, uint32_t participant) {
    size_t index = (size_t)(tick % rollback->history_ticks) * MOTECH_PARTICIPANT_MAX + participant;
    return rollback->states + index * rollback->state_stride;
}

/** Gives the world state saved before a tick. */
static uint8_t *world_at(const MoTechRollback *rollback, uint64_t tick) {
    return rollback->worlds + (size_t)(tick % rollback->resim_ticks) * rollback->world_stride;
}

/** Moves the confirmed edge over every ROLLBACK tick that is complete and simulated. */
static void confirm_ticks(MoTechRollback *rollback) {
    while (rollback->open < rollback->next) {
        const MoTechRollbackSlot *slot = slot_at(rollback, rollback->open);
        if ((slot->active & ~slot->received) != 0 || slot->dirty) {
            return;
        }
        rollback->open++;
    }
}

/** Answers for a command whose place is already filled. */
static int repeat_result(const MoTechRollbackSlot *slot, uint32_t participant,
                         const MoTechMoveCmd *cmd) {
    return memcmp(&slot->cmds[participant], cmd, sizeof(*cmd)) == 0 ? MOTECH_OK : MOTECH_ERR_EXISTS;
}

/** Stores a command for the next tick or a later one. */
static int store_ahead(MoTechRollback *rollback, uint32_t participant, uint64_t tick,
                       const MoTechMoveCmd *cmd) {
    if (tick - rollback->next >= rollback->history_ticks) {
        return MOTECH_ERR_FULL;
    }
    MoTechRollbackSlot *slot = slot_claim(rollback, tick);
    uint64_t bit = motech_rollback_bit(participant);
    if ((slot->received & bit) != 0) {
        return repeat_result(slot, participant, cmd);
    }
    slot->cmds[participant] = *cmd;
    slot->received |= bit;
    return MOTECH_OK;
}

/** Stores a command for a stepped tick, which only ROLLBACK may still change. */
static int store_past(MoTechRollback *rollback, uint32_t participant, uint64_t tick,
                      const MoTechMoveCmd *cmd) {
    uint64_t bit = motech_rollback_bit(participant);
    MoTechRollbackSlot *slot = stepped_in_ring(rollback, tick) ? slot_at(rollback, tick) : nullptr;
    if (slot != nullptr && (slot->received & bit) != 0) {
        return repeat_result(slot, participant, cmd);
    }
    if (slot == nullptr || rollback->tier != MOTECH_SIM_TIER_ROLLBACK ||
        (slot->active & bit) == 0) {
        rollback->stats.late++;
        return MOTECH_ERR_READONLY;
    }
    if (memcmp(&slot->cmds[participant], cmd, sizeof(*cmd)) != 0) {
        slot->cmds[participant] = *cmd;
        slot->dirty = true;
    }
    slot->received |= bit;
    slot->repeated &= ~bit;
    confirm_ticks(rollback);
    return MOTECH_OK;
}

int motech_rollback_store(MoTechRollback *rollback, MoTechParticipantId participant, uint64_t tick,
                          const MoTechMoveCmd *cmd) {
    bool unset = rollback == nullptr || cmd == nullptr || !rollback->live;
    if (unset || participant >= MOTECH_PARTICIPANT_MAX || cmd->tick != (uint32_t)tick) {
        return MOTECH_ERR_INVALID;
    }
    MoTechMoveCmd copy = *cmd;
    copy.seat = 0;
    if (tick >= rollback->next) {
        return store_ahead(rollback, participant, tick, &copy);
    }
    return store_past(rollback, participant, tick, &copy);
}

/** Puts a stand in wherever a participant of the mask has no command. */
static void fill_repeats(MoTechRollbackSlot *slot, uint64_t mask,
                         const MoTechMoveCmd prior[MOTECH_PARTICIPANT_MAX]) {
    slot->repeated = mask & ~slot->received;
    for (uint32_t p = 0; p < MOTECH_PARTICIPANT_MAX; p++) {
        if ((slot->repeated & motech_rollback_bit(p)) != 0) {
            motech_move_cmd_repeat(&prior[p], slot->tick, &slot->cmds[p]);
        }
    }
}

/** Remembers the commands of a stepped tick as the base of later guesses. */
static void keep_last(MoTechRollback *rollback, const MoTechRollbackSlot *slot) {
    for (uint32_t p = 0; p < MOTECH_PARTICIPANT_MAX; p++) {
        bool live = (slot->active & motech_rollback_bit(p)) != 0;
        rollback->last[p] = live ? slot->cmds[p] : (MoTechMoveCmd){0};
    }
}

/** Copies the canonical bytes of the shared random record. */
static int read_random(const MoTechRollback *rollback, uint8_t bytes[MOTECH_SHARED_RANDOM_BYTES]) {
    const MoTechSharedRandom *shared = rollback->sim.shared_random(rollback->sim.self);
    if (shared == nullptr) {
        return MOTECH_ERR_CONTRACT;
    }
    return motech_shared_random_write(shared, bytes);
}

/** Runs step_move and refuses one that moved the shared random record. */
static int move_guarded(MoTechRollback *rollback, uint32_t participant, const MoTechMoveCmd *cmd,
                        void *state) {
    uint8_t before[MOTECH_SHARED_RANDOM_BYTES];
    uint8_t after[MOTECH_SHARED_RANDOM_BYTES];
    int rc = read_random(rollback, before);
    if (rc != MOTECH_OK) {
        return rc;
    }
    rc = rollback->sim.step_move(rollback->sim.self, (MoTechParticipantId)participant, cmd, state);
    if (rc != MOTECH_OK) {
        return rc;
    }
    rc = read_random(rollback, after);
    if (rc != MOTECH_OK) {
        return rc;
    }
    return memcmp(before, after, sizeof(before)) == 0 ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

/** Predicts one local participant and keeps its state after the step. */
static int predict_one(MoTechRollback *rollback, MoTechRollbackSlot *slot, uint32_t participant) {
    MoTechParticipantId id = (MoTechParticipantId)participant;
    int rc = rollback->sim.participant_save(rollback->sim.self, id, rollback->work);
    if (rc != MOTECH_OK) {
        return rc;
    }
    rc = move_guarded(rollback, participant, &slot->cmds[participant], rollback->work);
    if (rc != MOTECH_OK) {
        return rc;
    }
    rc = rollback->sim.participant_load(rollback->sim.self, id, rollback->work);
    if (rc != MOTECH_OK) {
        return rc;
    }
    memcpy(state_at(rollback, slot->tick, participant), rollback->work,
           rollback->sim.participant_state_bytes);
    slot->saved |= motech_rollback_bit(participant);
    return MOTECH_OK;
}

/** Predicts every local participant of a client tick. */
static int predict_tick(MoTechRollback *rollback, MoTechRollbackSlot *slot) {
    uint64_t mask = slot->active & rollback->local;
    for (uint32_t p = 0; p < MOTECH_PARTICIPANT_MAX; p++) {
        if ((mask & motech_rollback_bit(p)) == 0) {
            continue;
        }
        int rc = predict_one(rollback, slot, p);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return MOTECH_OK;
}

/** Runs step_world once and refuses a rewind that was left open. */
static int run_world(MoTechRollback *rollback, const MoTechRollbackSlot *slot) {
    for (uint32_t p = 0; p < MOTECH_PARTICIPANT_MAX; p++) {
        bool live = (slot->active & motech_rollback_bit(p)) != 0;
        rollback->input[p] = live ? slot->cmds[p] : (MoTechMoveCmd){0};
    }
    MoTechSimInput input = {
        .tick = slot->tick, .participants = slot->active, .cmds = rollback->input};
    rollback->in_step = true;
    int rc = rollback->sim.step_world(rollback->sim.self, &input);
    rollback->in_step = false;
    if (!rollback->rewound) {
        return rc;
    }
    int undo = motech_lag_restore_all(rollback);
    if (rc != MOTECH_OK) {
        return rc;
    }
    return undo != MOTECH_OK ? undo : MOTECH_ERR_CONTRACT;
}

/** Saves the world before a tick, so a wrong guess can go back to it. */
static int save_world(MoTechRollback *rollback, MoTechRollbackSlot *slot) {
    return motech_state_save(&rollback->sim.state, world_at(rollback, slot->tick),
                             rollback->world_stride, &slot->world_bytes);
}

/** Records the digest of the world after a tick. */
static int hash_world(const MoTechRollback *rollback, MoTechRollbackSlot *slot) {
    MoTechStateHash digest;
    int rc = motech_state_hash(&rollback->sim.state, &digest);
    if (rc == MOTECH_OK) {
        slot->hash = digest.total;
    }
    return rc;
}

/** Steps the whole world, then records its hash or its poses. */
static int world_tick(MoTechRollback *rollback, MoTechRollbackSlot *slot) {
    int rc = run_world(rollback, slot);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (rollback->tier != MOTECH_SIM_TIER_PREDICT) {
        return hash_world(rollback, slot);
    }
    return rollback->has_lag ? motech_lag_capture(rollback, slot) : MOTECH_OK;
}

/** Steps one marked or later tick again with the commands now known. */
static int resimulate_tick(MoTechRollback *rollback, uint64_t tick, bool first) {
    MoTechRollbackSlot *slot = slot_at(rollback, tick);
    if (!first) {
        int rc = save_world(rollback, slot);
        if (rc != MOTECH_OK) {
            return rc;
        }
        const MoTechRollbackSlot *prior = slot_at(rollback, tick - 1u);
        keep_last(rollback, prior);
        fill_repeats(slot, slot->active, rollback->last);
    }
    slot->dirty = false;
    rollback->stats.resimulated++;
    return world_tick(rollback, slot);
}

/** Loads the world before the oldest marked tick and steps back to the present. */
static int resimulate(MoTechRollback *rollback) {
    uint64_t from = rollback->open;
    while (from < rollback->next && !slot_at(rollback, from)->dirty) {
        from++;
    }
    if (from == rollback->next) {
        return MOTECH_OK;
    }
    int rc = motech_state_restore(&rollback->sim.state, world_at(rollback, from),
                                  slot_at(rollback, from)->world_bytes);
    for (uint64_t tick = from; rc == MOTECH_OK && tick < rollback->next; tick++) {
        rc = resimulate_tick(rollback, tick, tick == from);
    }
    if (rc != MOTECH_OK) {
        return rc;
    }
    keep_last(rollback, slot_at(rollback, rollback->next - 1u));
    confirm_ticks(rollback);
    return MOTECH_OK;
}

/** Steps the next tick in the way of the tier and side. */
static int step_tick(MoTechRollback *rollback, MoTechRollbackSlot *slot) {
    slot->active = rollback->active;
    if (rollback->tier == MOTECH_SIM_TIER_ROLLBACK) {
        int rc = save_world(rollback, slot);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    uint64_t mask = is_client(rollback) ? slot->active & rollback->local : slot->active;
    fill_repeats(slot, mask, rollback->last);
    for (uint64_t left = slot->repeated; left != 0; left &= left - 1u) {
        rollback->stats.repeated++;
    }
    int rc = is_client(rollback) ? predict_tick(rollback, slot) : world_tick(rollback, slot);
    if (rc != MOTECH_OK) {
        return rc;
    }
    keep_last(rollback, slot);
    rollback->stats.steps++;
    rollback->next++;
    if (rollback->tier == MOTECH_SIM_TIER_ROLLBACK) {
        confirm_ticks(rollback);
    } else if (!is_client(rollback)) {
        rollback->open = rollback->next;
    }
    return MOTECH_OK;
}

/** Ends the ring until the next reset and passes the failure on. */
static int ring_fail(MoTechRollback *rollback, int status) {
    rollback->live = false;
    return status;
}

int motech_rollback_advance(MoTechRollback *rollback) {
    if (rollback == nullptr || !rollback->live || rollback->in_step) {
        return MOTECH_ERR_INVALID;
    }
    if (rollback->tier == MOTECH_SIM_TIER_ROLLBACK) {
        int rc = resimulate(rollback);
        if (rc != MOTECH_OK) {
            return ring_fail(rollback, rc);
        }
        if (rollback->next - rollback->open >= rollback->resim_ticks) {
            rollback->stats.waits++;
            return 0;
        }
    }
    if (rollback->next == UINT64_MAX) {
        return MOTECH_ERR_FULL; /* no tick follows it, and it marks an empty slot */
    }
    MoTechRollbackSlot *slot = slot_claim(rollback, rollback->next);
    if (rollback->tier == MOTECH_SIM_TIER_LOCKSTEP && (rollback->active & ~slot->received) != 0) {
        rollback->stats.waits++;
        return 0;
    }
    int rc = step_tick(rollback, slot);
    return rc != MOTECH_OK ? ring_fail(rollback, rc) : 1;
}

uint64_t motech_rollback_tick(const MoTechRollback *rollback) {
    return rollback != nullptr ? rollback->next : 0;
}

/** Gives the newest tick that the host has settled for every local participant. */
static int client_confirmed(const MoTechRollback *rollback, uint64_t *out) {
    if (rollback->local == 0 || (rollback->local & ~rollback->reconciled) != 0) {
        return MOTECH_ERR_NOT_FOUND;
    }
    uint64_t oldest = UINT64_MAX;
    for (uint32_t p = 0; p < MOTECH_PARTICIPANT_MAX; p++) {
        if ((rollback->local & motech_rollback_bit(p)) != 0 &&
            rollback->reconciled_tick[p] < oldest) {
            oldest = rollback->reconciled_tick[p];
        }
    }
    *out = oldest;
    return MOTECH_OK;
}

int motech_rollback_confirmed_tick(const MoTechRollback *rollback, uint64_t *out) {
    if (rollback == nullptr || out == nullptr || !rollback->live) {
        return MOTECH_ERR_INVALID;
    }
    if (is_client(rollback)) {
        return client_confirmed(rollback, out);
    }
    if (rollback->open == rollback->start) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *out = rollback->open - 1u;
    return MOTECH_OK;
}

int motech_rollback_commands(const MoTechRollback *rollback, uint64_t tick,
                             MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX], uint64_t *received,
                             uint64_t *repeated) {
    bool no_input = rollback == nullptr || cmds == nullptr;
    bool no_counts = received == nullptr || repeated == nullptr;
    if (no_input || no_counts || !rollback->live) {
        return MOTECH_ERR_INVALID;
    }
    bool held = tick >= rollback->next ? tick - rollback->next < rollback->history_ticks
                                       : stepped_in_ring(rollback, tick);
    if (!held) {
        return MOTECH_ERR_NOT_FOUND;
    }
    const MoTechRollbackSlot *slot = slot_at(rollback, tick);
    if (!slot->held || slot->tick != tick) {
        memset(cmds, 0, MOTECH_PARTICIPANT_MAX * sizeof(*cmds));
        *received = 0;
        *repeated = 0;
        return MOTECH_OK;
    }
    memcpy(cmds, slot->cmds, sizeof(slot->cmds));
    *received = slot->received;
    *repeated = slot->repeated;
    return MOTECH_OK;
}

/** Gives the newest tick from `tick` on that holds a prediction of the participant. */
static uint64_t newest_saved(const MoTechRollback *rollback, uint32_t participant, uint64_t tick) {
    uint64_t newest = rollback->next - 1u;
    while (newest > tick &&
           (slot_at(rollback, newest)->saved & motech_rollback_bit(participant)) == 0) {
        newest--;
    }
    return newest;
}

/** Runs the stored commands after a tick over the state in the work buffer. */
static int replay_moves(MoTechRollback *rollback, uint32_t participant, uint64_t tick,
                        uint64_t newest) {
    for (uint64_t t = tick + 1u; t <= newest; t++) {
        const MoTechRollbackSlot *slot = slot_at(rollback, t);
        if ((slot->saved & motech_rollback_bit(participant)) == 0) {
            continue;
        }
        int rc = move_guarded(rollback, participant, &slot->cmds[participant], rollback->work);
        if (rc != MOTECH_OK) {
            return rc;
        }
        memcpy(state_at(rollback, t, participant), rollback->work,
               rollback->sim.participant_state_bytes);
    }
    return MOTECH_OK;
}

/** Takes the host state, replays the later commands and loads the result. */
static int correct(MoTechRollback *rollback, uint32_t participant, uint64_t tick,
                   const void *state) {
    size_t bytes = rollback->sim.participant_state_bytes;
    size_t offset = participant * rollback->state_stride;
    uint64_t newest = newest_saved(rollback, participant, tick);
    memcpy(rollback->before + offset, state_at(rollback, newest, participant), bytes);
    memcpy(state_at(rollback, tick, participant), state, bytes);
    memcpy(rollback->work, state, bytes);
    int rc = replay_moves(rollback, participant, tick, newest);
    if (rc != MOTECH_OK) {
        return rc;
    }
    rc = rollback->sim.participant_load(rollback->sim.self, (MoTechParticipantId)participant,
                                        rollback->work);
    if (rc != MOTECH_OK) {
        return rc;
    }
    memcpy(rollback->after + offset, rollback->work, bytes);
    rollback->fading |= motech_rollback_bit(participant);
    rollback->corrected_at[participant] = rollback->next;
    return MOTECH_OK;
}

/** Checks the arguments of a reconcile against the side and the participant. */
static int reconcile_check(const MoTechRollback *rollback, uint32_t participant, const void *state,
                           size_t size) {
    bool unset = rollback == nullptr || state == nullptr || !rollback->live;
    if (unset || rollback->in_step || participant >= MOTECH_PARTICIPANT_MAX) {
        return MOTECH_ERR_INVALID;
    }
    if (!is_client(rollback)) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    if ((rollback->local & motech_rollback_bit(participant)) == 0) {
        return MOTECH_ERR_INVALID;
    }
    return size == rollback->sim.participant_state_bytes ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

int motech_rollback_reconcile(MoTechRollback *rollback, MoTechParticipantId participant,
                              uint64_t tick, const void *state, size_t size) {
    int rc = reconcile_check(rollback, participant, state, size);
    if (rc != MOTECH_OK) {
        return rc;
    }
    uint64_t bit = motech_rollback_bit(participant);
    if ((rollback->reconciled & bit) != 0 && tick < rollback->reconciled_tick[participant]) {
        return 0;
    }
    if (!stepped_in_ring(rollback, tick) || (slot_at(rollback, tick)->saved & bit) == 0) {
        return MOTECH_ERR_NOT_FOUND;
    }
    int corrected = 0;
    if (memcmp(state_at(rollback, tick, participant), state, size) != 0) {
        rc = correct(rollback, participant, tick, state);
        if (rc != MOTECH_OK) {
            return ring_fail(rollback, rc);
        }
        rollback->stats.corrections++;
        corrected = 1;
    }
    rollback->reconciled |= bit;
    rollback->reconciled_tick[participant] = tick;
    return corrected;
}

int motech_rollback_correction(const MoTechRollback *rollback, MoTechParticipantId participant,
                               float alpha, MoTechCorrection *out) {
    bool blended = alpha >= 0.0f && alpha <= 1.0f;
    bool unset = rollback == nullptr || out == nullptr || !rollback->live;
    if (unset || participant >= MOTECH_PARTICIPANT_MAX || !blended) {
        return MOTECH_ERR_INVALID;
    }
    if ((rollback->fading & motech_rollback_bit(participant)) == 0) {
        return MOTECH_ERR_NOT_FOUND;
    }
    uint64_t ticks = rollback->next - rollback->corrected_at[participant];
    double step_ns = (double)rollback->tick_rate.period_ns / (double)rollback->tick_rate.ticks;
    uint64_t whole_ns = motech_tick_rate_time_ns(rollback->tick_rate, ticks);
    double elapsed = (double)whole_ns + (double)alpha * step_ns;
    double blend = (double)rollback->blend_us * ROLLBACK_NS_PER_US;
    if (!(elapsed < blend)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    size_t offset = participant * rollback->state_stride;
    *out = (MoTechCorrection){.before = rollback->before + offset,
                              .after = rollback->after + offset,
                              .weight = (float)(1.0 - elapsed / blend)};
    return MOTECH_OK;
}

int motech_rollback_hash(const MoTechRollback *rollback, uint64_t tick, uint64_t *out) {
    if (rollback == nullptr || out == nullptr || !rollback->live) {
        return MOTECH_ERR_INVALID;
    }
    if (rollback->tier == MOTECH_SIM_TIER_PREDICT) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    if (tick >= rollback->open || !stepped_in_ring(rollback, tick)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *out = slot_at(rollback, tick)->hash;
    return MOTECH_OK;
}

int motech_rollback_stats(const MoTechRollback *rollback, MoTechRollbackStats *out) {
    if (rollback == nullptr || out == nullptr || !rollback->live) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(&out->table,
                                MOTECH_TABLE_BYTES_THROUGH(MoTechRollbackStats, capped_rewinds));
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechTableHeader table = out->table;
    memcpy(out, &rollback->stats, MOTECH_TABLE_BYTES_THROUGH(MoTechRollbackStats, capped_rewinds));
    out->table = table;
    return MOTECH_OK;
}

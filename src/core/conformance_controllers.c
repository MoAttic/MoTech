#include "conformance_toy.h"
#include "motech/text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/**
 * @module Proves that a simulation cannot tell who drives it. The bot of a title plays a match
 * once. A local human, a remote peer and a recorded demo then give the same commands. Every pass
 * MUST give the state hashes of the first.
 */

/** The link of the remote peers, the seats of each and the match on the toy world. */
enum {
    RATE_TICKS = 64,
    LINK_SEED = 0x7E4E7,
    LATENCY_US = 20000,
    LOSS = 200,
    WAIT_STEPS = 600,
    REMOTE_SEATS = 8, /* of each client, so a match of many ids has several */
    KIND_COUNT = 4,
    REASON_BYTES = 128,
    TOY_SEED = 0x2A7,
    TOY_ACTORS = 0x1F,
    TOY_TICKS = 32
};

/** The size of one row of commands, an entry for every participant id. */
static constexpr size_t ROW_BYTES = MOTECH_PARTICIPANT_MAX * sizeof(MoTechMoveCmd);

/** The kinds in the order in which the mixed pass deals them. */
static const uint32_t KINDS[KIND_COUNT] = {
    MOTECH_CONTROLLER_LOCAL_HUMAN,
    MOTECH_CONTROLLER_REMOTE_NET,
    MOTECH_CONTROLLER_BOT_AI,
    MOTECH_CONTROLLER_REPLAY_DEMO,
};

/** One pass after that of the bot. A kind of 0 deals every kind and swaps each one halfway. */
typedef struct Pass {
    const char *name;
    uint32_t kind;
} Pass;

static const Pass PASSES[] = {
    {"local human", MOTECH_CONTROLLER_LOCAL_HUMAN},
    {"remote peer", MOTECH_CONTROLLER_REMOTE_NET},
    {"recorded demo", MOTECH_CONTROLLER_REPLAY_DEMO},
    {"every kind with a swap", 0},
};

/** What the bot gave and what the running pass needs. */
typedef struct Stage {
    MoTechConformance *report;
    const MoTechConformanceControllers *match;
    MoTechMoveCmd *cmds; /* one row per tick */
    uint8_t *bytes;      /* the recorded demo, one track after the other */
    MoTechReplayTrack tracks[MOTECH_PARTICIPANT_MAX];
    MoTechStateHash *hashes; /* one per tick */
    uint8_t *start;          /* the saved state of the start */
    size_t start_bytes;
    MoTechParticipants *set;
    MoTechToyMatch *network; /* only in a pass with a remote peer */
} Stage;

/** True when the id takes part in the match. */
static bool plays(const Stage *s, uint32_t id) {
    return (s->match->participants & (UINT64_C(1) << id)) != 0u;
}

/** The recorded commands of a tick. */
static MoTechMoveCmd *row_of(const Stage *s, uint64_t tick) {
    return s->cmds + (size_t)tick * MOTECH_PARTICIPANT_MAX;
}

/** Gives the recorded command as a fresh sample of a local seat or a bot. */
static int sampled_fill(void *self, MoTechParticipantId id, uint64_t tick, MoTechMoveCmd *out) {
    const Stage *s = self;
    if (tick >= s->match->ticks) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *out = row_of(s, tick)[id];
    out->seat = (uint8_t)(id % REMOTE_SEATS);
    return MOTECH_OK;
}

/** The record of a participant under a kind of controller. */
static MoTechParticipant record_for(uint32_t kind, uint32_t id) {
    MoTechParticipant record = {.id = (MoTechParticipantId)id, .controller = (uint8_t)kind};
    if (kind == MOTECH_CONTROLLER_REPLAY_DEMO) {
        record.peer = MOTECH_PEER_SLOT_NONE;
    } else if (kind != MOTECH_CONTROLLER_BOT_AI) {
        record.seat = (uint8_t)(id % REMOTE_SEATS);
    }
    if (kind == MOTECH_CONTROLLER_REMOTE_NET) {
        record.peer = (uint8_t)(id / REMOTE_SEATS + 1);
    }
    return record;
}

/** Builds the controller of a kind. The remote and the replay ones are those that a title uses. */
static int controller_for(Stage *s, uint32_t kind, uint32_t id, MoTechController *out) {
    if (kind == MOTECH_CONTROLLER_REMOTE_NET) {
        return s->network ? motech_session_controller(s->network->node[0].session, out)
                          : MOTECH_ERR_NOT_FOUND;
    }
    if (kind == MOTECH_CONTROLLER_REPLAY_DEMO) {
        return motech_replay_controller(&s->tracks[id], out);
    }
    *out = (MoTechController){.table = MOTECH_TABLE_HEADER(MoTechController),
                              .self = s,
                              .kind = kind,
                              .fill = sampled_fill};
    return MOTECH_OK;
}

/** True when every client joined and the host saw all of them. */
static bool all_joined(const MoTechToyMatch *m) {
    bool joined = m->node[0].peers_joined == m->nodes - 1;
    for (uint32_t i = 1; i < m->nodes; i++) {
        joined = joined && m->node[i].joined == 1;
    }
    return joined;
}

/** Joins enough clients with 8 seats each that every id of the match belongs to a remote seat. */
static bool open_network(Stage *s) {
    const MoTechNetLoopbackConfig link = {.table = MOTECH_TABLE_HEADER(MoTechNetLoopbackConfig),
                                          .seed = LINK_SEED,
                                          .latency_us = LATENCY_US,
                                          .loss_per_10000 = LOSS};
    const MoTechTickRate rate = {RATE_TICKS, MOTECH_NS_PER_SECOND};
    uint32_t peers = 1;
    for (uint32_t id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        peers = plays(s, id) ? id / REMOTE_SEATS + 1 : peers;
    }
    s->network = motech_toy_match_create(&link, rate, peers + 1);
    bool ok = s->network != nullptr;
    for (uint32_t i = 0; ok && i <= peers; i++) {
        MoTechSessionConfig config =
            motech_toy_match_config(s->network, i, MOTECH_SIM_TIER_LOCKSTEP);
        if (i == 0) {
            config.max_participants = peers * REMOTE_SEATS;
        } else {
            config.seat_mask = (UINT64_C(1) << REMOTE_SEATS) - 1u;
        }
        ok = motech_toy_match_start(s->network, i, &config) == MOTECH_OK;
    }
    for (uint32_t i = 0; ok && i < WAIT_STEPS && !all_joined(s->network); i++) {
        motech_toy_match_step(s->network);
    }
    return ok && all_joined(s->network);
}

/** Sends the recorded commands of a tick from every seat of one client. */
static bool send_row(const Stage *s, uint32_t node, uint32_t tick) {
    MoTechSession *session = s->network->node[node].session;
    const MoTechTickTime view = {0};
    MoTechMatchInfo info;
    bool ok = motech_toy_match_info(s->network, node, &info);
    for (uint32_t seat = 0; ok && seat < REMOTE_SEATS; seat++) {
        const MoTechParticipantId id = info.seat_participants[seat];
        ok = id < MOTECH_PARTICIPANT_MAX &&
             motech_session_submit(session, seat, tick, &row_of(s, tick)[id], &view) == MOTECH_OK;
    }
    return ok && motech_session_flush(session, tick) == MOTECH_OK;
}

/** Carries the commands of a tick over the network until the host holds every one. */
static bool deliver(const Stage *s, uint32_t tick) {
    for (uint32_t i = 1; i < s->network->nodes; i++) {
        if (!send_row(s, i, tick)) {
            return false;
        }
    }
    for (uint32_t i = 0; i < WAIT_STEPS; i++) {
        motech_toy_match_step(s->network);
        const int rc = motech_session_flush(s->network->node[0].session, tick);
        if (rc != MOTECH_ERR_NOT_FOUND) {
            return rc == MOTECH_OK;
        }
    }
    return false;
}

/** Fills the commands of a tick, steps the world and hashes it. The step sees no controller. */
static int play_tick(const Stage *s, uint32_t tick, MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX],
                     MoTechStateHash *hash) {
    const MoTechSimOps *ops = s->match->ops;
    if (s->network && !deliver(s, tick)) {
        return MOTECH_ERR_IO;
    }
    uint64_t repeated = 0;
    int rc = motech_participants_fill(s->set, tick, cmds, &repeated);
    if (rc != MOTECH_OK) {
        return rc;
    }
    const MoTechSimInput input = {
        .tick = tick, .participants = s->match->participants, .cmds = cmds};
    rc = ops->step_world(ops->self, &input);
    return rc == MOTECH_OK ? motech_state_hash(&ops->state, hash) : rc;
}

/** Plays the match with the bot, keeps every hash and records every command as a demo. */
static bool record_bot(Stage *s) {
    s->set = motech_participants_create();
    bool ok = s->set != nullptr;
    for (uint32_t id = 0; ok && id < MOTECH_PARTICIPANT_MAX; id++) {
        const MoTechParticipant record = record_for(MOTECH_CONTROLLER_BOT_AI, id);
        ok = !plays(s, id) || motech_participants_add(s->set, &record, s->match->bot) == MOTECH_OK;
    }
    for (uint32_t tick = 0; ok && tick < s->match->ticks; tick++) {
        MoTechMoveCmd *row = row_of(s, tick);
        ok = play_tick(s, tick, row, &s->hashes[tick]) == MOTECH_OK;
        for (uint32_t id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
            const size_t at = (size_t)id * s->match->ticks + tick;
            motech_move_cmd_write(&row[id], s->bytes + at * MOTECH_MOVE_CMD_BYTES);
        }
    }
    motech_participants_destroy(s->set);
    s->set = nullptr;
    return ok;
}

/** The kind that drives a participant in the first or the second half of a pass. */
static uint32_t kind_at(const Pass *pass, uint32_t id, uint32_t half) {
    return pass->kind != 0 ? pass->kind : KINDS[(id + half) % KIND_COUNT];
}

/** Adds one participant of a pass and plans its swap at half of the match. */
static bool seat_one(Stage *s, const Pass *pass, uint32_t id) {
    const uint32_t first = kind_at(pass, id, 0);
    const uint32_t second = kind_at(pass, id, 1);
    const MoTechParticipant before = record_for(first, id);
    const MoTechParticipant after = record_for(second, id);
    MoTechController from = {0};
    MoTechController to = {0};
    bool ready = controller_for(s, first, id, &from) == MOTECH_OK &&
                 controller_for(s, second, id, &to) == MOTECH_OK;
    return ready && motech_participants_add(s->set, &before, &from) == MOTECH_OK &&
           motech_participants_swap(s->set, &after, &to, s->match->ticks / 2) == MOTECH_OK;
}

/** Restores the start, opens the network when the pass needs it and seats everyone. */
static bool open_pass(Stage *s, const Pass *pass) {
    const bool remote = pass->kind == 0 || pass->kind == MOTECH_CONTROLLER_REMOTE_NET;
    s->set = motech_participants_create();
    bool ok = s->set != nullptr &&
              motech_state_restore(&s->match->ops->state, s->start, s->start_bytes) == MOTECH_OK;
    if (ok) {
        ok = !remote || open_network(s);
    }
    for (uint32_t id = 0; ok && id < MOTECH_PARTICIPANT_MAX; id++) {
        ok = !plays(s, id) || seat_one(s, pass, id);
    }
    return ok;
}

/** Compares a tick with that of the bot and reports the first difference. */
static bool same_tick(const Stage *s, const Pass *pass, uint32_t tick, const MoTechMoveCmd *cmds,
                      const MoTechStateHash *hash) {
    const MoTechStateSet *state = &s->match->ops->state;
    const MoTechStateHash *want = &s->hashes[tick];
    const char *what = nullptr;
    if (memcmp(cmds, row_of(s, tick), ROW_BYTES) != 0) {
        what = "the commands";
    } else if (hash->total != want->total) {
        const uint32_t part = motech_state_diverged(hash, want);
        what = part < state->count ? state->parts[part].name : "the state";
    }
    if (!what) {
        return true;
    }
    char reason[REASON_BYTES];
    motech_text_message(reason, sizeof(reason), "%s: tick %u differs from the bot, in %s",
                        pass->name, tick, what);
    motech_toy_expect(s->report, false, reason, __LINE__);
    return false;
}

/** Plays the match again under other controllers up to the first tick that differs. */
static void play_pass(Stage *s, const Pass *pass) {
    bool same = open_pass(s, pass);
    for (uint32_t tick = 0; same && tick < s->match->ticks; tick++) {
        MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX];
        MoTechStateHash hash = {0};
        same =
            play_tick(s, tick, cmds, &hash) == MOTECH_OK && same_tick(s, pass, tick, cmds, &hash);
    }
    motech_toy_expect(s->report, same, pass->name, __LINE__);
    motech_toy_match_destroy(s->network);
    motech_participants_destroy(s->set);
    s->network = nullptr;
    s->set = nullptr;
}

/** Allocates the recording and saves the state from which every pass starts. */
static bool prepare(Stage *s) {
    const MoTechStateSet *state = &s->match->ops->state;
    const size_t ticks = s->match->ticks;
    const size_t room = motech_state_bytes(state);
    s->cmds = calloc(ticks, ROW_BYTES);
    s->bytes = calloc(ticks, (size_t)MOTECH_PARTICIPANT_MAX * MOTECH_MOVE_CMD_BYTES);
    s->hashes = calloc(ticks, sizeof(*s->hashes));
    s->start = calloc(1, room);
    bool unallocated = !s->cmds || !s->bytes || !s->hashes;
    if (unallocated || !s->start) {
        return false;
    }
    for (uint32_t id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        const uint8_t *track = s->bytes + (size_t)id * ticks * MOTECH_MOVE_CMD_BYTES;
        s->tracks[id] = (MoTechReplayTrack){.bytes = track, .count = ticks};
    }
    return motech_state_save(state, s->start, room, &s->start_bytes) == MOTECH_OK;
}

/** True when the match names a bot, a simulation with a saved state, participants and a length. */
static bool match_valid(const MoTechConformanceControllers *match) {
    if (!match || !match->ops || !match->bot) {
        return false;
    }
    const size_t need = MOTECH_TABLE_BYTES_THROUGH(MoTechController, fill);
    bool bot = motech_table_check(&match->bot->table, need) == MOTECH_OK &&
               match->bot->kind == MOTECH_CONTROLLER_BOT_AI;
    bool sized = match->participants != 0 && match->ticks > 0 && match->reserved == 0;
    return bot && sized && motech_sim_ops_check(match->ops, MOTECH_SIM_TIER_LOCKSTEP) == MOTECH_OK;
}

/** Records the bot, plays every other pass and puts the start back. */
static void run_stage(Stage *s) {
    const bool saved = prepare(s);
    MOTECH_TOY_EXPECT(s->report, saved);
    if (!saved) {
        return;
    }
    const bool recorded = record_bot(s);
    MOTECH_TOY_EXPECT(s->report, recorded);
    for (size_t i = 0; recorded && i < sizeof(PASSES) / sizeof(PASSES[0]); i++) {
        play_pass(s, &PASSES[i]);
    }
    MOTECH_TOY_EXPECT(s->report, motech_state_restore(&s->match->ops->state, s->start,
                                                      s->start_bytes) == MOTECH_OK);
}

int motech_conformance_controllers(MoTechConformance *report,
                                   const MoTechConformanceControllers *match) {
    if (!report) {
        return MOTECH_ERR_INVALID;
    }
    const bool valid = match_valid(match);
    MOTECH_TOY_EXPECT(report, valid);
    if (!valid) {
        return MOTECH_ERR_CONTRACT;
    }
    Stage stage = {.report = report, .match = match};
    run_stage(&stage);
    free(stage.cmds);
    free(stage.bytes);
    free(stage.hashes);
    free(stage.start);
    return motech_toy_verdict(report);
}

void motech_controllers_run_all(MoTechConformance *report) {
    MoTechToy *toy = calloc(1, sizeof(*toy));
    MOTECH_TOY_EXPECT(report, toy != nullptr);
    if (!toy) {
        return;
    }
    motech_toy_reset(toy, TOY_SEED);
    const MoTechSimOps ops = motech_toy_sim_ops(toy);
    const MoTechController bot = motech_toy_controller(toy);
    const MoTechConformanceControllers match = {
        .ops = &ops, .bot = &bot, .participants = TOY_ACTORS, .ticks = TOY_TICKS};
    (void)motech_conformance_controllers(report, &match);
    free(toy);
}

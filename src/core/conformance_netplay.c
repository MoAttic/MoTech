#include "conformance_toy.h"

#include <stdlib.h>
#include <string.h>

/**
 * @module Plays a whole toy match over the loopback network and compares every machine with the
 * host. The settings MUST describe a match that the toy world can play.
 */

/** The bounds and paces of a netplay run. */
enum {
    SEAT_NODE = 1, /* the seats of the host: they submit commands and own no world */
    FULL_NODE = 2, /* from here on every peer has its own world */
    JOIN_STEPS = 2000,
    STEPS_PER_TICK = 16,
    STEPS_EXTRA = 4000,
    INPUT_LEAD = 16,
    SETTLE_TICKS = 64,
    DRAIN_STEPS = 64,
    CATCH_UP = 4,
    SEAT_LEAD = 2,
    US_PER_SECOND = 1000000,
    TICKS_MAX = 1 << 20
};

/** The shape of the short soak of run_all. */
enum {
    SHORT_RATE = 64,
    SHORT_SEED = 0x50AC,
    SHORT_LATENCY_US = 20000,
    SHORT_JITTER_US = 5000,
    SHORT_LOSS = 200,
    SHORT_TICKS = 48,
    SHORT_PEERS = 3,
    SHORT_SEATS = 2,
    SHORT_BOTS = 2
};

/** The host transport with a count of what leaves it. */
typedef struct Spy {
    MoTechNetApi inner;
    MoTechNetPeerId peers[MOTECH_TOY_NODES];
    uint64_t bytes[MOTECH_TOY_NODES];
    uint64_t largest; /* payload of the largest datagram */
    uint32_t refused; /* datagrams that the transport refused */
} Spy;

/** The state of one run. */
typedef struct Netplay {
    MoTechConformance *report;
    const MoTechConformanceSoak *soak;
    MoTechToyMatch *match;
    Spy spy;
    MoTechNetApi spied;
    MoTechParticipants *bots;
    MoTechController bot;
    uint64_t seed;
    uint64_t all; /* every participant */
    uint64_t bot_mask;
    MoTechRollback *ring[MOTECH_TOY_NODES];
    MoTechMatchInfo info[MOTECH_TOY_NODES];
    uint64_t next_submit[MOTECH_TOY_NODES];
    uint64_t next_hash[MOTECH_TOY_NODES];
    double start[MOTECH_TOY_NODES]; /* the steered time of a predicting client at tick 0 */
    uint64_t *hashes;               /* one row of ticks per node */
    uint64_t next_flush;
    uint64_t next_fill;
    uint64_t lead; /* of a predicting client over the host */
} Netplay;

/** Opens the spied transport. */
static int spy_open(void *self, const MoTechNetConfig *config) {
    Spy *spy = self;
    return spy->inner.open(spy->inner.self, config);
}

/** Closes the spied transport. */
static void spy_close(void *self) {
    Spy *spy = self;
    spy->inner.close(spy->inner.self);
}

/** Forwards a connect. */
static int spy_connect(void *self, const MoTechNetAddress *address, MoTechNetPeerId *out) {
    Spy *spy = self;
    return spy->inner.connect(spy->inner.self, address, out);
}

/** Forwards a disconnect. */
static int spy_disconnect(void *self, MoTechNetPeerId peer, uint32_t code) {
    Spy *spy = self;
    return spy->inner.disconnect(spy->inner.self, peer, code);
}

/** Adds the bytes of one send to its peer. */
static void count_bytes(Spy *spy, MoTechNetPeerId peer, size_t size) {
    for (uint32_t i = 0; i < MOTECH_TOY_NODES; i++) {
        if (spy->peers[i] == peer || spy->peers[i] == 0) {
            spy->peers[i] = peer;
            spy->bytes[i] += size + MOTECH_NET_OVERHEAD_BYTES;
            return;
        }
    }
}

/** Forwards a send and measures it. */
static int spy_send(void *self, MoTechNetPeerId peer, uint32_t channel, const void *data,
                    size_t size) {
    Spy *spy = self;
    int rc = spy->inner.send(spy->inner.self, peer, channel, data, size);
    count_bytes(spy, peer, size);
    if (channel != MOTECH_NET_RELIABLE) {
        spy->largest = size > spy->largest ? size : spy->largest;
        spy->refused += rc == MOTECH_ERR_INVALID ? 1u : 0u;
    }
    return rc;
}

/** Forwards a connectionless send. */
static int spy_send_unconnected(void *self, const MoTechNetAddress *to, const void *data,
                                size_t size) {
    Spy *spy = self;
    return spy->inner.send_unconnected(spy->inner.self, to, data, size);
}

/** Forwards a poll. */
static int spy_poll(void *self, MoTechNetEvent *out) {
    Spy *spy = self;
    return spy->inner.poll(spy->inner.self, out);
}

/** Forwards the counters. */
static int spy_stats(void *self, MoTechNetStats *out) {
    Spy *spy = self;
    return spy->inner.stats(spy->inner.self, out);
}

/** Forwards the peer statistics. */
static int spy_peer_stats(void *self, MoTechNetPeerId peer, MoTechNetPeerStats *out) {
    Spy *spy = self;
    return spy->inner.peer_stats(spy->inner.self, peer, out);
}

/** Forwards the bound address. */
static int spy_local_address(void *self, uint32_t family, MoTechNetAddress *out) {
    Spy *spy = self;
    return spy->inner.local_address(spy->inner.self, family, out);
}

/** Forwards the virtual clock. */
static uint64_t spy_clock_ns(void *self) {
    Spy *spy = self;
    return spy->inner.clock_ns(spy->inner.self);
}

/** The table that measures a transport. */
static MoTechNetApi spy_api(Spy *spy) {
    return (MoTechNetApi){.table = MOTECH_TABLE_HEADER(MoTechNetApi),
                          .self = spy,
                          .capabilities = spy->inner.capabilities,
                          .open = spy_open,
                          .close = spy_close,
                          .connect = spy_connect,
                          .disconnect = spy_disconnect,
                          .send = spy_send,
                          .send_unconnected = spy_send_unconnected,
                          .poll = spy_poll,
                          .stats = spy_stats,
                          .peer_stats = spy_peer_stats,
                          .local_address = spy_local_address,
                          .clock_ns = spy_clock_ns};
}

/** True when the node has its own world. */
static bool is_full(uint32_t node) {
    return node == 0 || node >= FULL_NODE;
}

/** True when the soak runs the tier. */
static bool tier_is(const Netplay *p, uint32_t tier) {
    return p->soak->tier == tier;
}

/** True when the settings describe a match the toy can play. */
static bool soak_valid(const MoTechConformanceSoak *soak) {
    bool tier = soak->tier >= MOTECH_SIM_TIER_LOCKSTEP && soak->tier <= MOTECH_SIM_TIER_ROLLBACK;
    bool peers = soak->peers >= 1 && soak->peers <= MOTECH_TOY_PARTICIPANTS;
    bool seats = soak->seats >= 1 && soak->seats <= MOTECH_PEER_SEATS_MAX;
    bool shape = peers && seats && soak->bots <= MOTECH_TOY_PARTICIPANTS;
    shape = shape && soak->peers * soak->seats + soak->bots <= MOTECH_TOY_PARTICIPANTS;
    bool ticks = soak->ticks >= 1 && soak->ticks <= TICKS_MAX;
    bool planned = tier && shape && ticks;
    return planned && motech_tick_rate_valid(soak->tick_rate);
}

/** Starts the host behind the spy and then every client. */
static bool start_sessions(Netplay *p) {
    MoTechToyMatch *m = p->match;
    p->spy.inner = m->node[0].api;
    p->spied = spy_api(&p->spy);
    const MoTechNetApi *list[] = {&p->spied};
    MoTechSessionConfig config = motech_toy_match_config(m, 0, p->soak->tier);
    config.transports = list;
    bool ok = motech_toy_match_start(m, 0, &config) == MOTECH_OK;
    for (uint32_t i = 1; ok && i < m->nodes; i++) {
        config = motech_toy_match_config(m, i, p->soak->tier);
        config.seat_mask = UINT64_MAX >> (MOTECH_PEER_SEATS_MAX - p->soak->seats);
        ok = motech_toy_match_start(m, i, &config) == MOTECH_OK;
    }
    return ok;
}

/** True when every client joined and the host saw it. */
static bool all_joined(const Netplay *p) {
    bool joined = p->match->node[0].peers_joined == p->soak->peers;
    for (uint32_t i = 1; i < p->match->nodes; i++) {
        joined = joined && p->match->node[i].joined == 1;
    }
    return joined;
}

/** True when every machine holds the whole participant map. */
static bool all_mapped(Netplay *p) {
    bool mapped = true;
    for (uint32_t i = 0; i < p->match->nodes; i++) {
        mapped = motech_toy_match_info(p->match, i, &p->info[i]) &&
                 p->info[i].participants == p->all && mapped;
    }
    return mapped;
}

/** Gives the ids above the humans to bots of the host. */
static bool add_bots(Netplay *p) {
    MoTechToyNode *host = &p->match->node[0];
    uint32_t humans = p->soak->peers * p->soak->seats;
    p->bots = motech_participants_create();
    p->bot = motech_toy_controller(&host->toy);
    bool ok = p->bots != nullptr;
    for (uint32_t i = 0; ok && i < p->soak->bots; i++) {
        MoTechParticipant record = {(MoTechParticipantId)(humans + i), MOTECH_CONTROLLER_BOT_AI, 0,
                                    0};
        p->bot_mask |= UINT64_C(1) << record.id;
        ok = motech_session_assign(host->session, &record, 0) == MOTECH_OK &&
             motech_participants_add(p->bots, &record, &p->bot) == MOTECH_OK;
    }
    p->all = (UINT64_C(1) << (humans + p->soak->bots)) - 1u;
    return ok;
}

/** Runs the joins and the bot assignments until every machine agrees. */
static bool gather_peers(Netplay *p) {
    for (uint32_t i = 0; i < JOIN_STEPS && !all_joined(p); i++) {
        motech_toy_match_step(p->match);
    }
    if (!all_joined(p) || !add_bots(p)) {
        return false;
    }
    for (uint32_t i = 0; i < JOIN_STEPS && !all_mapped(p); i++) {
        motech_toy_match_step(p->match);
    }
    return all_mapped(p);
}

/** The view time of a received action, for the rewind of the host. */
static int host_view(void *user, MoTechParticipantId id, uint64_t tick, MoTechTickTime *out) {
    const Netplay *p = user;
    return motech_session_action_view(p->match->node[0].session, id, tick, out);
}

/** The participants that a machine drives. */
static uint64_t driven_by(const Netplay *p, uint32_t node) {
    if (node == 0) {
        return p->bot_mask;
    }
    return p->info[node].local_participants;
}

/** Creates the tick ring of one machine. */
static bool open_ring(Netplay *p, uint32_t node) {
    MoTechToyNode *n = &p->match->node[node];
    MoTechLagOps lag = motech_toy_lag_ops(&n->toy);
    bool rollback = tier_is(p, MOTECH_SIM_TIER_ROLLBACK);
    bool predict = tier_is(p, MOTECH_SIM_TIER_PREDICT);
    bool rewinds = predict && node == 0;
    MoTechRollbackConfig config = {
        .table = MOTECH_TABLE_HEADER(MoTechRollbackConfig),
        .tier = p->soak->tier,
        .authority = 1u,
        .tick_rate = p->soak->tick_rate,
        .sim = &n->sim,
        .history_ticks = MOTECH_ROLLBACK_HISTORY_USUAL_TICKS,
        .resim_ticks = rollback ? MOTECH_ROLLBACK_RESIM_USUAL_TICKS : 0,
    };
    if (predict && node != 0) {
        config.authority = 0u;
    }
    if (rewinds) {
        config.lag = &lag;
        config.lag_ticks = MOTECH_ROLLBACK_LAG_USUAL_TICKS;
        config.lag_cap_us = MOTECH_ROLLBACK_LAG_CAP_USUAL_US;
    }
    bool ok =
        motech_rollback_create(&config, &p->ring[node]) == MOTECH_OK &&
        motech_rollback_reset(p->ring[node], 0) == MOTECH_OK &&
        motech_rollback_set_participants(p->ring[node], p->all, driven_by(p, node)) == MOTECH_OK;
    if (ok && rewinds) {
        n->toy.lag = p->ring[node];
        n->toy.view = host_view;
        n->toy.view_user = p;
    }
    return ok;
}

/** Sets the lead of predicting clients and creates the rings. */
static bool open_rings(Netplay *p) {
    const MoTechNetLoopbackConfig *link = &p->soak->link;
    double delay = ((double)link->latency_us + (double)link->jitter_us) / (double)US_PER_SECOND;
    p->lead = (uint64_t)(delay * motech_tick_rate_hz(p->soak->tick_rate)) + SEAT_LEAD + 1;
    p->seed = p->info[0].match_seed;
    bool ok = true;
    for (uint32_t i = 0; ok && i < p->match->nodes; i++) {
        ok = !is_full(i) || open_ring(p, i);
        if (i > 0) {
            p->start[i] = motech_session_clock(p->match->node[i].session);
        }
    }
    return ok;
}

/** The command of a human: scripted during the match, neutral while it settles. */
static MoTechMoveCmd human_command(const Netplay *p, MoTechParticipantId id, uint64_t tick) {
    MoTechMoveCmd cmd = {.tick = (uint32_t)tick};
    if (tick < p->soak->ticks) {
        motech_toy_command(p->seed, id, tick, &cmd);
    }
    return cmd;
}

/** Stores a command in a ring. A tick that can no longer change keeps its command. */
static void ring_store(Netplay *p, uint32_t node, MoTechParticipantId id, uint64_t tick,
                       const MoTechMoveCmd *cmd) {
    int rc = motech_rollback_store(p->ring[node], id, tick, cmd);
    MOTECH_TOY_EXPECT(p->report, rc == MOTECH_OK || rc == MOTECH_ERR_READONLY);
}

/** Submits and flushes every seat of a client for its next tick. */
static void send_seats(Netplay *p, uint32_t node) {
    MoTechSession *session = p->match->node[node].session;
    uint64_t tick = p->next_submit[node]++;
    MoTechTickTime view = {0};
    if (tier_is(p, MOTECH_SIM_TIER_PREDICT) &&
        motech_session_view_time(session, 0.0, &view) != MOTECH_OK) {
        view = (MoTechTickTime){0};
    }
    for (uint32_t seat = 0; seat < p->soak->seats; seat++) {
        MoTechParticipantId id = p->info[node].seat_participants[seat];
        MoTechMoveCmd cmd = human_command(p, id, tick);
        if (p->ring[node] && !tier_is(p, MOTECH_SIM_TIER_LOCKSTEP)) {
            ring_store(p, node, id, tick, &cmd);
        }
        MOTECH_TOY_EXPECT(p->report,
                          motech_session_submit(session, seat, tick, &cmd, &view) == MOTECH_OK);
    }
    MOTECH_TOY_EXPECT(p->report, motech_session_flush(session, tick) == MOTECH_OK);
}

/** Fills the bot commands of a tick once and returns them. */
static void fill_bots(Netplay *p, uint64_t tick, MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX]) {
    uint64_t repeated = 0;
    MOTECH_TOY_EXPECT(p->report,
                      motech_participants_fill(p->bots, tick, cmds, &repeated) == MOTECH_OK);
}

/** LOCKSTEP and ROLLBACK host: provides the bots and fixes every tick that is ready. */
static void flush_host(Netplay *p) {
    MoTechSession *session = p->match->node[0].session;
    uint64_t lead = tier_is(p, MOTECH_SIM_TIER_LOCKSTEP) ? INPUT_LEAD : 1;
    while (p->next_flush < motech_rollback_tick(p->ring[0]) + lead) {
        if (p->next_fill == p->next_flush) {
            MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX];
            fill_bots(p, p->next_fill, cmds);
            for (uint32_t id = 0; id < MOTECH_TOY_PARTICIPANTS; id++) {
                if ((p->bot_mask & (UINT64_C(1) << id)) != 0u) {
                    MOTECH_TOY_EXPECT(p->report,
                                      motech_session_provide(session, (MoTechParticipantId)id,
                                                             p->next_fill, &cmds[id]) == MOTECH_OK);
                }
            }
            p->next_fill++;
        }
        int rc = motech_session_flush(session, p->next_flush);
        if (rc == MOTECH_ERR_NOT_FOUND) {
            return;
        }
        MOTECH_TOY_EXPECT(p->report, rc == MOTECH_OK);
        p->next_flush++;
    }
}

/** Moves every received command of the open ticks into the ring of a machine. */
static void feed_ring(Netplay *p, uint32_t node) {
    MoTechSession *session = p->match->node[node].session;
    uint64_t end = motech_rollback_tick(p->ring[node]) + INPUT_LEAD;
    for (uint64_t tick = p->next_hash[node]; tick < end; tick++) {
        for (uint32_t id = 0; id < MOTECH_TOY_PARTICIPANTS; id++) {
            MoTechMoveCmd cmd;
            if (motech_session_command(session, (MoTechParticipantId)id, tick, &cmd) == MOTECH_OK) {
                ring_store(p, node, (MoTechParticipantId)id, tick, &cmd);
            }
        }
    }
}

/** Keeps the hash of every tick that became final. */
static void collect_hashes(Netplay *p, uint32_t node) {
    uint64_t confirmed = 0;
    if (motech_rollback_confirmed_tick(p->ring[node], &confirmed) != MOTECH_OK) {
        return;
    }
    uint64_t *row = p->hashes + (size_t)node * p->soak->ticks;
    while (p->next_hash[node] <= confirmed && p->next_hash[node] < p->soak->ticks) {
        uint64_t tick = p->next_hash[node]++;
        MOTECH_TOY_EXPECT(p->report,
                          motech_rollback_hash(p->ring[node], tick, &row[tick]) == MOTECH_OK);
    }
}

/** Steps a machine of LOCKSTEP or ROLLBACK once, after the commands it must not guess. */
static void advance_machine(Netplay *p, uint32_t node) {
    feed_ring(p, node);
    uint64_t tick = motech_rollback_tick(p->ring[node]);
    bool own_missing = node == 0
                           ? tick >= p->next_flush
                           : tier_is(p, MOTECH_SIM_TIER_ROLLBACK) && tick >= p->next_submit[node];
    if (own_missing) {
        return;
    }
    int rc = motech_rollback_advance(p->ring[node]);
    MOTECH_TOY_EXPECT(p->report, rc >= 0);
    if (rc >= 0) {
        collect_hashes(p, node);
    }
}

/** One frame of a LOCKSTEP or ROLLBACK match. */
static void shared_frame(Netplay *p) {
    motech_toy_match_step(p->match);
    flush_host(p);
    uint64_t lead = tier_is(p, MOTECH_SIM_TIER_LOCKSTEP) ? INPUT_LEAD : 1;
    for (uint32_t i = 1; i < p->match->nodes; i++) {
        uint64_t at = motech_rollback_tick(p->ring[is_full(i) ? i : 0]);
        if (p->next_submit[i] < at + lead) {
            send_seats(p, i);
        }
    }
    for (uint32_t i = 0; i < p->match->nodes; i++) {
        if (is_full(i)) {
            advance_machine(p, i);
        }
    }
}

/** The PREDICT host steps one tick with what arrived and publishes it. */
static void predict_host(Netplay *p) {
    MoTechSession *session = p->match->node[0].session;
    uint64_t tick = motech_rollback_tick(p->ring[0]);
    if (tick >= (uint64_t)p->soak->ticks + SETTLE_TICKS) {
        return;
    }
    MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX] = {0};
    if (tick < p->soak->ticks) {
        fill_bots(p, tick, cmds);
    }
    for (uint32_t id = 0; id < MOTECH_TOY_PARTICIPANTS; id++) {
        bool bot = (p->bot_mask & (UINT64_C(1) << id)) != 0u;
        cmds[id].tick = (uint32_t)tick;
        if (bot || motech_session_command(session, (MoTechParticipantId)id, tick, &cmds[id]) ==
                       MOTECH_OK) {
            if ((p->all & (UINT64_C(1) << id)) != 0u) {
                ring_store(p, 0, (MoTechParticipantId)id, tick, &cmds[id]);
            }
        }
    }
    MOTECH_TOY_EXPECT(p->report, motech_rollback_advance(p->ring[0]) == 1);
    MOTECH_TOY_EXPECT(p->report, motech_session_publish(session, tick) == MOTECH_OK);
}

/** Checks the predicted states of a client against the newest host states. */
static void reconcile_client(Netplay *p, uint32_t node) {
    MoTechToyNode *n = &p->match->node[node];
    for (uint32_t seat = 0; seat < p->soak->seats; seat++) {
        MoTechParticipantId id = p->info[node].seat_participants[seat];
        uint64_t tick = 0;
        uint8_t state[MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES];
        if (motech_session_owner_state(n->session, id, &tick, state) != MOTECH_OK) {
            continue;
        }
        int rc = motech_rollback_reconcile(p->ring[node], id, tick, state,
                                           n->sim.participant_state_bytes);
        MOTECH_TOY_EXPECT(p->report, rc >= 0 || rc == MOTECH_ERR_NOT_FOUND);
    }
}

/** The tick that a predicting client is due to send, by its steered clock. */
static uint64_t client_target(const Netplay *p, uint32_t node) {
    uint64_t host = motech_rollback_tick(p->ring[0]);
    if (!is_full(node)) {
        return host + SEAT_LEAD;
    }
    double passed = motech_session_clock(p->match->node[node].session) - p->start[node];
    uint64_t due = p->lead + (uint64_t)(passed * motech_tick_rate_hz(p->soak->tick_rate));
    uint64_t end = (uint64_t)p->soak->ticks + SETTLE_TICKS + p->lead;
    return due < end ? due : end;
}

/** One frame of a PREDICT match. */
static void predict_frame(Netplay *p) {
    motech_toy_match_step(p->match);
    predict_host(p);
    for (uint32_t i = 1; i < p->match->nodes; i++) {
        uint64_t target = client_target(p, i);
        for (uint32_t n = 0; n < CATCH_UP && p->next_submit[i] < target; n++) {
            send_seats(p, i);
            if (is_full(i)) {
                MOTECH_TOY_EXPECT(p->report, motech_rollback_advance(p->ring[i]) == 1);
            }
        }
        if (is_full(i)) {
            reconcile_client(p, i);
        }
    }
}

/** True when every machine reached the end of the match. */
static bool match_over(const Netplay *p) {
    if (tier_is(p, MOTECH_SIM_TIER_PREDICT)) {
        return motech_rollback_tick(p->ring[0]) >= (uint64_t)p->soak->ticks + SETTLE_TICKS;
    }
    bool over = true;
    for (uint32_t i = 0; i < p->match->nodes; i++) {
        if (over) {
            over = !is_full(i) || p->next_hash[i] >= p->soak->ticks;
        }
    }
    return over;
}

/** Plays frames until the match is over, then drains a predicting match. */
static void play_match(Netplay *p) {
    bool predict = tier_is(p, MOTECH_SIM_TIER_PREDICT);
    uint64_t limit = (uint64_t)p->soak->ticks * STEPS_PER_TICK + STEPS_EXTRA;
    for (uint64_t i = 0; i < limit && !match_over(p); i++) {
        if (predict) {
            predict_frame(p);
        } else {
            shared_frame(p);
        }
    }
    MOTECH_TOY_EXPECT(p->report, match_over(p));
    for (uint32_t i = 0; predict && i < DRAIN_STEPS; i++) {
        predict_frame(p);
    }
}

/** Every participant of a client ended in the state the host holds. */
static void compare_states(Netplay *p, uint32_t node) {
    MoTechToyNode *host = &p->match->node[0];
    MoTechToyNode *n = &p->match->node[node];
    for (uint32_t seat = 0; seat < p->soak->seats; seat++) {
        MoTechParticipantId id = p->info[node].seat_participants[seat];
        uint8_t want[MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES] = {0};
        uint8_t got[MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES] = {0};
        MOTECH_TOY_EXPECT(p->report,
                          host->sim.participant_save(host->sim.self, id, want) == MOTECH_OK);
        MOTECH_TOY_EXPECT(p->report, n->sim.participant_save(n->sim.self, id, got) == MOTECH_OK);
        MOTECH_TOY_EXPECT(p->report, memcmp(want, got, sizeof(want)) == 0);
    }
}

/** Every full machine agrees with the host. */
static void check_agreement(Netplay *p, MoTechNetplayResult *result) {
    size_t row = (size_t)p->soak->ticks * sizeof(*p->hashes);
    bool predict = tier_is(p, MOTECH_SIM_TIER_PREDICT);
    for (uint32_t i = FULL_NODE; i < p->match->nodes; i++) {
        if (predict) {
            compare_states(p, i);
        } else {
            MOTECH_TOY_EXPECT(p->report,
                              memcmp(p->hashes, p->hashes + (size_t)i * p->soak->ticks, row) == 0);
        }
    }
    MoTechToyNode *host = &p->match->node[0];
    if (predict) {
        MoTechStateHash digest = {0};
        MOTECH_TOY_EXPECT(p->report, motech_state_hash(&host->sim.state, &digest) == MOTECH_OK);
        result->hash = digest.total;
    } else {
        result->hash = p->hashes[p->soak->ticks - 1];
    }
    result->ticks = motech_rollback_tick(p->ring[0]);
}

/** No datagram passes one packet and no peer passes its byte limit. */
static void check_traffic(Netplay *p, MoTechNetplayResult *result) {
    uint64_t elapsed = motech_tick_rate_time_ns(p->soak->tick_rate, p->match->frames);
    double seconds = (double)elapsed / (double)MOTECH_NS_PER_SECOND;
    uint64_t most = 0;
    for (uint32_t i = 0; i < MOTECH_TOY_NODES; i++) {
        most = p->spy.bytes[i] > most ? p->spy.bytes[i] : most;
    }
    result->bytes_per_second = seconds > 0.0 ? (uint64_t)((double)most / seconds) : 0;
    result->largest_datagram = p->spy.largest;
    MOTECH_TOY_EXPECT(p->report, p->spy.refused == 0);
    MOTECH_TOY_EXPECT(p->report, p->spy.largest <= MOTECH_NET_MAX_PAYLOAD_BYTES);
    MOTECH_TOY_EXPECT(p->report, result->bytes_per_second <= MOTECH_SESSION_USUAL_BYTES_PER_SECOND);
    for (uint32_t i = 0; i < p->match->nodes; i++) {
        MOTECH_TOY_EXPECT(p->report, p->match->node[i].errors == 0);
        MOTECH_TOY_EXPECT(p->report, p->match->node[i].left == 0);
    }
}

/** Frees everything of a run. */
static void close_run(Netplay *p) {
    for (uint32_t i = 0; i < MOTECH_TOY_NODES; i++) {
        motech_rollback_destroy(p->ring[i]);
    }
    motech_toy_match_destroy(p->match);
    motech_participants_destroy(p->bots);
    free(p->hashes);
    free(p);
}

/** Joins, plays and judges one match. */
static void run_match(Netplay *p, MoTechNetplayResult *result) {
    bool ready = start_sessions(p) && gather_peers(p) && open_rings(p);
    MOTECH_TOY_EXPECT(p->report, ready);
    if (!ready) {
        return;
    }
    play_match(p);
    check_agreement(p, result);
    check_traffic(p, result);
}

int motech_netplay_run(MoTechConformance *report, const MoTechConformanceSoak *soak,
                       MoTechNetplayResult *result) {
    bool absent = !report || !soak || !result;
    if (absent || !soak_valid(soak)) {
        return MOTECH_ERR_INVALID;
    }
    *result = (MoTechNetplayResult){0};
    Netplay *p = calloc(1, sizeof(*p));
    if (!p) {
        return MOTECH_ERR_NOMEM;
    }
    p->report = report;
    p->soak = soak;
    p->match = motech_toy_match_create(&soak->link, soak->tick_rate, soak->peers + 1);
    p->hashes = calloc((size_t)(soak->peers + 1) * soak->ticks, sizeof(*p->hashes));
    MOTECH_TOY_EXPECT(report, p->match != nullptr && p->hashes != nullptr);
    if (p->match && p->hashes) {
        run_match(p, result);
    }
    close_run(p);
    return motech_toy_verdict(report);
}

int motech_conformance_netplay(MoTechConformance *report, const MoTechConformanceSoak *soak) {
    MoTechNetplayResult result;
    return motech_netplay_run(report, soak, &result);
}

void motech_netplay_run_all(MoTechConformance *report, MoTechEngine *engine) {
    MoTechConformanceSoak soak = {
        .tick_rate = {SHORT_RATE, MOTECH_NS_PER_SECOND},
        .link = {.table = MOTECH_TABLE_HEADER(MoTechNetLoopbackConfig),
                 .seed = SHORT_SEED,
                 .latency_us = SHORT_LATENCY_US,
                 .jitter_us = SHORT_JITTER_US,
                 .loss_per_10000 = SHORT_LOSS},
        .tier = MOTECH_SIM_TIER_PREDICT,
        .ticks = SHORT_TICKS,
        .peers = SHORT_PEERS,
        .seats = SHORT_SEATS,
        .bots = SHORT_BOTS,
    };
    (void)motech_conformance_tick_rate(report, engine);
    (void)motech_conformance_participant(report);
    (void)motech_conformance_rollback(report);
    (void)motech_conformance_session(report);
    (void)motech_conformance_netplay(report, &soak);
    motech_controllers_run_all(report);
}

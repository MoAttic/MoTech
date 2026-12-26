#include "conformance_toy.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/**
 * @module Checks the session over the loopback network: joins, commands, snapshots, the world log
 * and refusals. A malformed payload MUST end its peer.
 */

/** The values of the toy match and of the session checks. */
enum {
    HOST_PORT = 47801,
    MATCH_SEED = 0x70F,
    PACK_BYTE = 1,
    TITLE_BYTE = 2,
    SNAPSHOT_TICKS = 3,
    DRAIN_MAX = 64,
    RATE_TICKS = 64,
    RATE_SLOW = 37,
    RATE_FAST = 984,
    LATENCY_US = 20000,
    WAIT_STEPS = 600,
    LEAD = 6,
    PLAY_TICKS = 48,
    TIMED_TICK = 20,
    LOG_EARLY = 3,
    LATE_NODE = 3,
    RAW_NODE = 4,
    SEATS_FIRST = 3
};

static constexpr uint32_t BOT_ID = 3;
static constexpr uint32_t LOW_MASK = 7;

/** The clock of every session, the virtual time of the network. */
static double match_seconds(void *user) {
    const MoTechNetApi *api = user;
    uint64_t now = api->clock_ns(api->self);
    return (double)now / (double)MOTECH_NS_PER_SECOND;
}

MoTechNetAddress motech_toy_match_address(void) {
    return (MoTechNetAddress){.family = MOTECH_NET_FAMILY_LOOPBACK, .port = HOST_PORT};
}

MoTechToyMatch *motech_toy_match_create(const MoTechNetLoopbackConfig *link, MoTechTickRate rate,
                                        uint32_t nodes) {
    if (nodes == 0 || nodes > MOTECH_TOY_NODES) {
        return nullptr;
    }
    MoTechToyMatch *match = calloc(1, sizeof(*match));
    if (!match) {
        return nullptr;
    }
    MoTechNetLoopbackConfig config = *link;
    config.endpoint_count = nodes;
    match->rate = rate;
    match->nodes = nodes;
    bool ok = motech_net_loopback_create(&config, &match->network) == MOTECH_OK;
    for (uint32_t i = 0; ok && i < nodes; i++) {
        MoTechToyNode *node = &match->node[i];
        ok = motech_net_loopback_api(match->network, i, &node->api) == MOTECH_OK;
        node->sim = motech_toy_sim_ops(&node->toy);
        node->replication = motech_toy_replication_ops(&node->toy);
    }
    if (!ok) {
        motech_toy_match_destroy(match);
        return nullptr;
    }
    return match;
}

void motech_toy_match_stop(MoTechToyMatch *match, uint32_t node) {
    MoTechToyNode *n = &match->node[node];
    motech_session_destroy(n->session);
    n->session = nullptr;
    n->api.close(n->api.self);
}

void motech_toy_match_destroy(MoTechToyMatch *match) {
    if (!match) {
        return;
    }
    for (uint32_t i = 0; i < match->nodes; i++) {
        motech_session_destroy(match->node[i].session);
    }
    motech_net_loopback_destroy(match->network);
    free(match);
}

MoTechSessionConfig motech_toy_match_config(MoTechToyMatch *match, uint32_t node, uint32_t tier) {
    MoTechToyNode *n = &match->node[node];
    bool predict = tier == MOTECH_SIM_TIER_PREDICT;
    MoTechSessionConfig config = {
        .table = MOTECH_TABLE_HEADER(MoTechSessionConfig),
        .role = MOTECH_NET_CLIENT,
        .transport_count = 1,
        .sim = &n->sim,
        .replication = predict ? &n->replication : nullptr,
        .clock = match_seconds,
        .clock_user = &match->node[0].api,
        .name = "toy",
        .rules = {.tick_rate = match->rate, .tier = tier},
    };
    memset(config.rules.pack_digest, PACK_BYTE, sizeof(config.rules.pack_digest));
    memset(config.rules.title_digest, TITLE_BYTE, sizeof(config.rules.title_digest));
    if (node != 0) {
        config.seat_mask = 1;
        return config;
    }
    config.role = MOTECH_NET_HOST;
    config.match_seed = MATCH_SEED;
    config.max_peers = match->nodes - 1;
    config.max_participants = MOTECH_TOY_PARTICIPANTS;
    config.snapshot_ticks = predict ? SNAPSHOT_TICKS : 0;
    config.bytes_per_second = MOTECH_SESSION_USUAL_BYTES_PER_SECOND;
    return config;
}

/** Opens the transport of a node in its role. */
static int open_transport(const MoTechToyMatch *match, const MoTechNetApi *api, uint32_t node) {
    MoTechNetConfig config = {
        .table = MOTECH_TABLE_HEADER(MoTechNetConfig),
        .role = MOTECH_NET_CLIENT,
        .options = MOTECH_NET_OPTION_IPV4 | MOTECH_NET_OPTION_OPEN_MATCH,
        .max_peers = 1,
    };
    if (node == 0) {
        config.role = MOTECH_NET_HOST;
        config.max_peers = match->nodes - 1;
        config.port = HOST_PORT;
    }
    return api->open(api->self, &config);
}

int motech_toy_match_start(MoTechToyMatch *match, uint32_t node,
                           const MoTechSessionConfig *config) {
    MoTechToyNode *n = &match->node[node];
    const MoTechNetApi *api = &n->api;
    const MoTechNetApi *list[] = {api};
    MoTechSessionConfig used = *config;
    if (used.transports == nullptr) {
        used.transports = list;
    }
    n->joined = 0;
    n->refused = 0;
    n->left = 0;
    n->reason = MOTECH_SESSION_REASON_NONE;
    motech_toy_reset(&n->toy, MATCH_SEED);
    int rc = open_transport(match, used.transports[0], node);
    rc = rc == MOTECH_OK ? motech_session_create(&used, &n->session) : rc;
    if (rc != MOTECH_OK || node == 0) {
        return rc;
    }
    MoTechNetAddress host = motech_toy_match_address();
    return motech_session_join(n->session, 0, &host);
}

/** Folds one session event into its node. */
static void take_event(MoTechToyNode *node, const MoTechSessionEvent *event) {
    switch (event->kind) {
    case MOTECH_SESSION_EVENT_JOINED:
        node->joined++;
        break;
    case MOTECH_SESSION_EVENT_REFUSED:
        node->refused++;
        node->reason = event->reason;
        break;
    case MOTECH_SESSION_EVENT_PEER_LEFT:
        node->left++;
        node->reason = event->reason;
        break;
    case MOTECH_SESSION_EVENT_PEER_JOINED:
        node->peers_joined++;
        break;
    case MOTECH_SESSION_EVENT_HASH:
        node->hashes++;
        node->hash = event->hash;
        break;
    case MOTECH_SESSION_EVENT_HOST_FOUND:
        node->hosts_found++;
        node->found = event->host;
        break;
    default:
        break;
    }
}

void motech_toy_match_step(MoTechToyMatch *match) {
    uint64_t before = motech_tick_rate_time_ns(match->rate, match->frames);
    match->frames++;
    uint64_t after = motech_tick_rate_time_ns(match->rate, match->frames);
    motech_net_loopback_advance(match->network, after - before);
    for (uint32_t i = 0; i < match->nodes; i++) {
        MoTechToyNode *node = &match->node[i];
        if (!node->session) {
            continue;
        }
        node->errors += motech_session_pump(node->session) != MOTECH_OK ? 1u : 0u;
        MoTechSessionEvent event;
        for (uint32_t n = 0; n < DRAIN_MAX && motech_session_poll(node->session, &event) == 1;
             n++) {
            take_event(node, &event);
        }
    }
}

bool motech_toy_match_info(const MoTechToyMatch *match, uint32_t node, MoTechMatchInfo *out) {
    *out = (MoTechMatchInfo){.table = MOTECH_TABLE_HEADER(MoTechMatchInfo)};
    return match->node[node].session != nullptr &&
           motech_session_match(match->node[node].session, out) == MOTECH_OK;
}

/** Steps until a counter of a node is above 0 or the wait gives up. */
static bool await(MoTechToyMatch *match, const uint32_t *counter) {
    for (uint32_t i = 0; i < WAIT_STEPS && *counter == 0; i++) {
        motech_toy_match_step(match);
    }
    return *counter > 0;
}

/** Steps a number of ticks with nothing to send. */
static void idle(MoTechToyMatch *match, uint32_t steps) {
    for (uint32_t i = 0; i < steps; i++) {
        motech_toy_match_step(match);
    }
}

/** The state of the running PREDICT checks. */
typedef struct Play {
    MoTechConformance *report;
    MoTechToyMatch *match;
    uint64_t tick; /* the next tick of the host */
    double clock;  /* the last steered time of client 1 */
    uint64_t view; /* the last view time of client 1, in 1/256 ticks */
} Play;

/** Starts the nodes 0 to 2 and waits until both clients joined. */
static bool join_two(Play *p, uint32_t tier) {
    MoTechToyMatch *m = p->match;
    for (uint32_t i = 0; i <= 2; i++) {
        MoTechSessionConfig config = motech_toy_match_config(m, i, tier);
        config.seat_mask = i == 1 ? SEATS_FIRST : config.seat_mask;
        MOTECH_TOY_EXPECT(p->report, motech_toy_match_start(m, i, &config) == MOTECH_OK);
    }
    bool joined = await(m, &m->node[1].joined) && await(m, &m->node[2].joined);
    idle(m, LEAD);
    return joined;
}

/** The participant map gives the lowest free ids to the seats and takes a bot. */
static void check_map(Play *p) {
    MoTechToyMatch *m = p->match;
    MoTechConformance *r = p->report;
    MoTechMatchInfo one = {};
    MoTechMatchInfo two = {};
    MoTechMatchInfo host = {};
    bool info = motech_toy_match_info(m, 1, &one) && motech_toy_match_info(m, 2, &two) &&
                motech_toy_match_info(m, 0, &host);
    MOTECH_TOY_EXPECT(r, info);
    MOTECH_TOY_EXPECT(r, host.participants == LOW_MASK && m->node[0].peers_joined == 2);
    MOTECH_TOY_EXPECT(r, (one.local_participants | two.local_participants) == LOW_MASK);
    MOTECH_TOY_EXPECT(r, (one.local_participants & two.local_participants) == 0);
    MOTECH_TOY_EXPECT(r, one.seat_participants[0] < one.seat_participants[1]);
    MOTECH_TOY_EXPECT(r, one.seat_participants[2] == MOTECH_PARTICIPANT_NONE);
    MOTECH_TOY_EXPECT(r, one.match_seed == MATCH_SEED && one.tier == MOTECH_SIM_TIER_PREDICT);
    MoTechParticipant bot = {BOT_ID, MOTECH_CONTROLLER_BOT_AI, 0, 0};
    MOTECH_TOY_EXPECT(r, motech_session_assign(m->node[0].session, &bot, 0) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, motech_session_assign(m->node[1].session, &bot, 0) == MOTECH_ERR_INVALID);
    bot.id = MOTECH_TOY_PARTICIPANTS;
    MOTECH_TOY_EXPECT(r, motech_session_assign(m->node[0].session, &bot, 0) == MOTECH_ERR_FULL);
    MOTECH_TOY_EXPECT(r, motech_session_release(m->node[0].session, BOT_ID + 1, 0) ==
                             MOTECH_ERR_NOT_FOUND);
    idle(m, LEAD * 2);
    MOTECH_TOY_EXPECT(r, motech_toy_match_info(m, 1, &one) &&
                             one.participants == (LOW_MASK | 1u << BOT_ID));
}

/** A LAN query finds the host and a host cannot query. */
static void check_query(Play *p) {
    MoTechToyMatch *m = p->match;
    MoTechConformance *r = p->report;
    MOTECH_TOY_EXPECT(r, motech_session_query_lan(m->node[1].session, HOST_PORT) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, await(m, &m->node[1].hosts_found));
    MOTECH_TOY_EXPECT(r, m->node[1].found.same_rules == 1);
    MOTECH_TOY_EXPECT(r, m->node[1].found.max_participants == MOTECH_TOY_PARTICIPANTS);
    MOTECH_TOY_EXPECT(r, motech_session_query_lan(m->node[0].session, HOST_PORT) ==
                             MOTECH_ERR_UNSUPPORTED);
}

/** The command that a client submits for a seat, with a timed action at one tick. */
static MoTechMoveCmd seat_command(MoTechParticipantId id, uint64_t tick) {
    MoTechMoveCmd cmd;
    motech_toy_command(MATCH_SEED, id, tick, &cmd);
    if (tick == TIMED_TICK) {
        cmd.flags = MOTECH_MOVE_TIMED;
        cmd.action_fraction = 0;
    }
    return cmd;
}

/** Submits and flushes the seats of one client for a tick. */
static void client_send(Play *p, uint32_t node, uint64_t tick) {
    MoTechSession *session = p->match->node[node].session;
    MoTechMatchInfo info;
    bool known = motech_toy_match_info(p->match, node, &info);
    MOTECH_TOY_EXPECT(p->report, known);
    if (!known) {
        return;
    }
    MoTechTickTime view = {.tick = tick > LEAD ? tick - LEAD : 0};
    for (uint32_t seat = 0; seat < MOTECH_PEER_SEATS_MAX; seat++) {
        MoTechParticipantId id = info.seat_participants[seat];
        if (id != MOTECH_PARTICIPANT_NONE) {
            MoTechMoveCmd cmd = seat_command(id, tick);
            MOTECH_TOY_EXPECT(p->report,
                              motech_session_submit(session, seat, tick, &cmd, &view) == MOTECH_OK);
        }
    }
    MOTECH_TOY_EXPECT(p->report, motech_session_flush(session, tick) == MOTECH_OK);
}

/** Steps the host world with what arrived and publishes it. */
static void host_tick(Play *p) {
    MoTechToyNode *host = &p->match->node[0];
    MoTechMatchInfo info;
    bool known = motech_toy_match_info(p->match, 0, &info);
    MOTECH_TOY_EXPECT(p->report, known);
    if (!known) {
        return;
    }
    MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX] = {0};
    for (uint32_t id = 0; id < MOTECH_TOY_PARTICIPANTS; id++) {
        if (motech_session_command(host->session, (MoTechParticipantId)id, p->tick, &cmds[id]) !=
            MOTECH_OK) {
            cmds[id] = (MoTechMoveCmd){.tick = (uint32_t)p->tick};
        }
    }
    MoTechSimInput input = {p->tick, info.participants, cmds};
    MOTECH_TOY_EXPECT(p->report, host->sim.step_world(host->sim.self, &input) == MOTECH_OK);
    MOTECH_TOY_EXPECT(p->report, motech_session_publish(host->session, p->tick) == MOTECH_OK);
}

/** The steered clock and the view time of client 1 never fall. */
static void watch_times(Play *p) {
    MoTechSession *session = p->match->node[1].session;
    double now = motech_session_clock(session);
    MOTECH_TOY_EXPECT(p->report, now >= p->clock);
    p->clock = now;
    MoTechTickTime view = {0};
    if (motech_session_view_time(session, 0.0, &view) == MOTECH_OK) {
        uint64_t at = view.tick * MOTECH_TICK_FRACTIONS + view.fraction;
        MOTECH_TOY_EXPECT(p->report, at >= p->view);
        p->view = at;
    }
}

/** Plays ticks of the match: clients lead the host, the host publishes. */
static void play(Play *p, uint32_t ticks) {
    for (uint32_t i = 0; i < ticks; i++) {
        client_send(p, 1, p->tick + LEAD);
        client_send(p, 2, p->tick + LEAD);
        motech_toy_match_step(p->match);
        host_tick(p);
        watch_times(p);
        p->tick++;
    }
}

/** Appends one wall on the host: applied there first, then sent. */
static void add_wall(Play *p, uint8_t value) {
    MoTechToyNode *host = &p->match->node[0];
    uint8_t data[sizeof(uint32_t)] = {value, 0, 0, 0};
    MOTECH_TOY_EXPECT(p->report,
                      host->replication.log_apply(host->replication.self, MOTECH_TOY_LOG_WALL, data,
                                                  sizeof(data)) == MOTECH_OK);
    MOTECH_TOY_EXPECT(p->report, motech_session_log_append(host->session, MOTECH_TOY_LOG_WALL, data,
                                                           sizeof(data)) == MOTECH_OK);
}

/** A view time needs an alpha from 0 to 1. */
static void check_view_refusals(Play *p) {
    static const double refused[] = {-0.5, 1.5, (double)NAN, HUGE_VAL, -HUGE_VAL};
    MoTechTickTime view = {0};
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        MOTECH_TOY_EXPECT(p->report, motech_session_view_time(p->match->node[1].session, refused[i],
                                                              &view) == MOTECH_ERR_INVALID);
    }
}

/** The host received the commands, the view of the action and refuses wrong submits. */
static void check_commands(Play *p) {
    MoTechToyMatch *m = p->match;
    MoTechConformance *r = p->report;
    MoTechMatchInfo two;
    MOTECH_TOY_EXPECT(r, motech_toy_match_info(m, 2, &two));
    MoTechParticipantId id = two.seat_participants[0];
    MoTechMoveCmd got = {0};
    MoTechMoveCmd want = seat_command(id, TIMED_TICK);
    MOTECH_TOY_EXPECT(r, motech_session_command(m->node[0].session, id, TIMED_TICK, &got) ==
                             MOTECH_OK);
    MOTECH_TOY_EXPECT(r, memcmp(&got, &want, sizeof(got)) == 0);
    MoTechTickTime seen = {0};
    MOTECH_TOY_EXPECT(r, motech_session_action_view(m->node[0].session, id, TIMED_TICK, &seen) ==
                             MOTECH_OK);
    /* the client saw LEAD ticks back and acted at the very start of the step */
    MOTECH_TOY_EXPECT(r, seen.tick == TIMED_TICK - LEAD - 1 && seen.fraction == 0);
    MoTechTickTime view = {0};
    MOTECH_TOY_EXPECT(r, motech_session_submit(m->node[2].session, 1, p->tick, &want, &view) ==
                             MOTECH_ERR_NOT_FOUND);
    MOTECH_TOY_EXPECT(r, motech_session_submit(m->node[2].session, 0, 1, &want, &view) ==
                             MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r,
                      motech_session_send_hash(m->node[0].session, 0, 0) == MOTECH_ERR_UNSUPPORTED);
}

/** A client holds its own state, sees the entities and has every wall. */
static void check_snapshots(Play *p, uint32_t node) {
    MoTechToyNode *n = &p->match->node[node];
    MoTechConformance *r = p->report;
    MoTechMatchInfo info;
    MOTECH_TOY_EXPECT(r, motech_toy_match_info(p->match, node, &info));
    uint64_t tick = 0;
    uint8_t state[MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES] = {0};
    MOTECH_TOY_EXPECT(r, motech_session_owner_state(n->session, info.seat_participants[0], &tick,
                                                    state) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, tick > 0 && tick < p->tick);
    MoTechTickTime view = {0};
    MOTECH_TOY_EXPECT(r, motech_session_view_time(n->session, 0.0, &view) == MOTECH_OK);
    MoTechEntityView *entities = calloc(MOTECH_ENTITY_MAX, sizeof(*entities));
    MOTECH_TOY_EXPECT(r, entities != nullptr);
    if (entities) {
        MOTECH_TOY_EXPECT(
            r, motech_session_entities(n->session, &view, entities, MOTECH_ENTITY_MAX) > 0);
        free(entities);
    }
    MOTECH_TOY_EXPECT(r, n->toy.wall_count == p->match->node[0].toy.wall_count);
    MOTECH_TOY_EXPECT(r,
                      memcmp(n->toy.walls, p->match->node[0].toy.walls, sizeof(n->toy.walls)) == 0);
}

/** A late joiner gets the walls of before its join and the one after. */
static void check_late_join(Play *p) {
    MoTechToyMatch *m = p->match;
    MoTechSessionConfig config = motech_toy_match_config(m, LATE_NODE, MOTECH_SIM_TIER_PREDICT);
    MOTECH_TOY_EXPECT(p->report, motech_toy_match_start(m, LATE_NODE, &config) == MOTECH_OK);
    for (uint32_t i = 0; i < WAIT_STEPS && m->node[LATE_NODE].joined == 0; i++) {
        play(p, 1);
    }
    MOTECH_TOY_EXPECT(p->report, m->node[LATE_NODE].joined == 1);
    add_wall(p, LATE_NODE);
    for (uint32_t i = 0; i < PLAY_TICKS; i++) {
        client_send(p, LATE_NODE, p->tick + (uint64_t)LEAD * 2);
        play(p, 1);
    }
    check_snapshots(p, LATE_NODE);
}

/** A kicked peer learns its reason and its participants are gone. */
static void check_drop(Play *p) {
    MoTechToyMatch *m = p->match;
    MoTechConformance *r = p->report;
    MoTechMatchInfo two;
    MoTechMatchInfo host;
    MOTECH_TOY_EXPECT(r, motech_toy_match_info(m, 2, &two));
    MoTechNetPeerStats stats = {.table = MOTECH_TABLE_HEADER(MoTechNetPeerStats)};
    MOTECH_TOY_EXPECT(r,
                      motech_session_peer_stats(m->node[0].session, two.peer, &stats) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, motech_session_drop(m->node[0].session, two.peer,
                                             MOTECH_SESSION_REASON_KICKED) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, await(m, &m->node[2].left));
    MOTECH_TOY_EXPECT(r, m->node[2].reason == MOTECH_SESSION_REASON_KICKED);
    MOTECH_TOY_EXPECT(r, motech_toy_match_info(m, 0, &host) &&
                             (host.participants & two.local_participants) == 0);
    MOTECH_TOY_EXPECT(r, motech_session_drop(m->node[0].session, two.peer,
                                             MOTECH_SESSION_REASON_KICKED) == MOTECH_ERR_NOT_FOUND);
    motech_toy_match_stop(m, 2);
}

/** Connects a bare endpoint, sends one payload and returns the code the host ends it with. */
static uint32_t raw_code(MoTechToyMatch *match, const uint8_t *payload, size_t size) {
    const MoTechNetApi *api = &match->node[RAW_NODE].api;
    MoTechNetAddress host = motech_toy_match_address();
    MoTechNetPeerId peer = 0;
    if (open_transport(match, api, RAW_NODE) != MOTECH_OK ||
        api->connect(api->self, &host, &peer) != MOTECH_OK) {
        return MOTECH_SESSION_REASON_NONE;
    }
    uint32_t code = MOTECH_SESSION_REASON_NONE;
    for (uint32_t i = 0; i < WAIT_STEPS && code == MOTECH_SESSION_REASON_NONE; i++) {
        motech_toy_match_step(match);
        MoTechNetEvent event = {0};
        while (api->poll(api->self, &event) == 1) {
            if (event.kind == MOTECH_NET_EVENT_CONNECT) {
                (void)api->send(api->self, peer, MOTECH_NET_RELIABLE, payload, size);
            } else if (event.kind == MOTECH_NET_EVENT_DISCONNECT) {
                code = event.code;
            }
        }
    }
    api->close(api->self);
    return code;
}

/** A malformed payload ends with PROTOCOL and a foreign major version with VERSION. */
static void check_raw(Play *p) {
    static const uint8_t garbage[] = {0xFF, 0xFF};
    /* a HELLO kind with the next major version and minor 0 */
    static const uint8_t foreign[] = {1, MOTECH_ABI_MAJOR + 1, 0, 0, 0};
    MOTECH_TOY_EXPECT(p->report, raw_code(p->match, garbage, sizeof(garbage)) ==
                                     MOTECH_SESSION_REASON_PROTOCOL);
    MOTECH_TOY_EXPECT(p->report, raw_code(p->match, foreign, sizeof(foreign)) ==
                                     MOTECH_SESSION_REASON_VERSION);
}

/** The PREDICT match from the first join to the last drop. */
static void check_match(Play *p) {
    if (!join_two(p, MOTECH_SIM_TIER_PREDICT)) {
        MOTECH_TOY_EXPECT(p->report, false);
        return;
    }
    check_map(p);
    check_query(p);
    for (uint32_t i = 0; i < LOG_EARLY; i++) {
        add_wall(p, (uint8_t)i);
    }
    play(p, PLAY_TICKS);
    check_commands(p);
    check_view_refusals(p);
    check_snapshots(p, 1);
    check_late_join(p);
    check_drop(p);
    check_raw(p);
    for (uint32_t i = 0; i <= LATE_NODE; i++) {
        MOTECH_TOY_EXPECT(p->report, p->match->node[i].errors == 0);
    }
}

/** A client config that one rule of the host refuses, or that it takes. */
static uint32_t join_reason(Play *p, const MoTechSessionConfig *config) {
    MoTechToyNode *node = &p->match->node[1];
    MOTECH_TOY_EXPECT(p->report, motech_toy_match_start(p->match, 1, config) == MOTECH_OK);
    for (uint32_t i = 0; i < WAIT_STEPS && node->refused == 0 && node->joined == 0; i++) {
        motech_toy_match_step(p->match);
    }
    uint32_t reason = node->refused ? node->reason : MOTECH_SESSION_REASON_NONE;
    motech_toy_match_stop(p->match, 1);
    idle(p->match, LEAD * 2);
    return reason;
}

/** PACKS, RULES, FULL and STARTED, on a LOCKSTEP host of one participant. */
static void check_refusals(Play *p) {
    MoTechToyMatch *m = p->match;
    MoTechConformance *r = p->report;
    MoTechSessionConfig host = motech_toy_match_config(m, 0, MOTECH_SIM_TIER_LOCKSTEP);
    host.max_participants = 1;
    MOTECH_TOY_EXPECT(r, motech_toy_match_start(m, 0, &host) == MOTECH_OK);
    MoTechSessionConfig base = motech_toy_match_config(m, 1, MOTECH_SIM_TIER_LOCKSTEP);
    MoTechSessionConfig config = base;
    config.rules.pack_digest[0]++;
    MOTECH_TOY_EXPECT(r, join_reason(p, &config) == MOTECH_SESSION_REASON_PACKS);
    config = base;
    config.rules.title_digest[0]++;
    MOTECH_TOY_EXPECT(r, join_reason(p, &config) == MOTECH_SESSION_REASON_RULES);
    config = base;
    config.rules.tick_rate.ticks++;
    MOTECH_TOY_EXPECT(r, join_reason(p, &config) == MOTECH_SESSION_REASON_RULES);
    config = base;
    config.seat_mask = SEATS_FIRST;
    MOTECH_TOY_EXPECT(r, join_reason(p, &config) == MOTECH_SESSION_REASON_FULL);
    MOTECH_TOY_EXPECT(r, join_reason(p, &base) == MOTECH_SESSION_REASON_NONE);
    idle(m, LEAD * 2);
    MOTECH_TOY_EXPECT(r, motech_session_flush(m->node[0].session, 0) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, join_reason(p, &base) == MOTECH_SESSION_REASON_STARTED);
}

/** Runs one scenario over a fresh match at a rate. */
static void run_scenario(MoTechConformance *report, void (*scenario)(Play *p), uint32_t ticks) {
    MoTechNetLoopbackConfig link = {.table = MOTECH_TABLE_HEADER(MoTechNetLoopbackConfig),
                                    .seed = MATCH_SEED,
                                    .latency_us = LATENCY_US};
    MoTechTickRate rate = {ticks, MOTECH_NS_PER_SECOND};
    MoTechToyMatch *match = motech_toy_match_create(&link, rate, RAW_NODE + 1);
    MOTECH_TOY_EXPECT(report, match != nullptr);
    if (!match) {
        return;
    }
    Play p = {.report = report, .match = match};
    scenario(&p);
    motech_toy_match_destroy(match);
}

int motech_conformance_session(MoTechConformance *report) {
    if (!report) {
        return MOTECH_ERR_INVALID;
    }
    run_scenario(report, check_match, RATE_TICKS);
    run_scenario(report, check_refusals, RATE_TICKS);
    run_scenario(report, check_refusals, RATE_SLOW);
    run_scenario(report, check_refusals, RATE_FAST);
    return motech_toy_verdict(report);
}

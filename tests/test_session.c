#include "motech/session.h"

#include "check.h"
#include "fortified_memchr.h"

/* Endpoint 0 hosts, the others join. Every link is the in process network with no faults. */
enum { CLIENTS = 2, ENDPOINTS = CLIENTS + 1, ROUNDS = 30, EVENTS = 128, HOST_PORT = 1 };

/** One side of the match with the events it reported. */
typedef struct Side {
    MoTechNetApi api;
    const MoTechNetApi *transports[1];
    MoTechSession *session;
    MoTechSessionEvent events[EVENTS];
    size_t count;
} Side;

static double g_now;
static MoTechNetLoopback *g_network;
static Side g_sides[ENDPOINTS];

static double now_seconds(void *user) {
    (void)user;
    return g_now;
}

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

static int save_world(void *, void *, size_t, size_t *size) {
    *size = 0;
    return MOTECH_OK;
}

static int restore_world(void *, const void *, size_t) {
    return MOTECH_OK;
}

static const MoTechStatePart WORLD_PART = {.name = "world",
                                           .max_bytes = 1,
                                           .save = save_world,
                                           .restore = restore_world,
                                           .hash = hash_world};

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
    memset(state, participant + 1, sizeof(uint32_t));
    return MOTECH_OK;
}

static int participant_load(void *self, MoTechParticipantId participant, const void *state) {
    (void)self;
    (void)participant;
    (void)state;
    return MOTECH_OK;
}

static MoTechSharedRandom *shared_random(void *self) {
    (void)self;
    return nullptr;
}

static const MoTechSimOps PREDICT_SIM = {
    .table = MOTECH_TABLE_HEADER(MoTechSimOps),
    .capabilities = MOTECH_SIM_CAP_STEP_WORLD | MOTECH_SIM_CAP_STEP_MOVE |
                    MOTECH_SIM_CAP_PARTICIPANT_STATE | MOTECH_SIM_CAP_SHARED_RANDOM,
    .participant_state_bytes = sizeof(uint32_t),
    .step_world = step_world,
    .step_move = step_move,
    .participant_save = participant_save,
    .participant_load = participant_load,
    .shared_random = shared_random,
};

static const MoTechSimOps LOCKSTEP_SIM = {
    .table = MOTECH_TABLE_HEADER(MoTechSimOps),
    .capabilities = MOTECH_SIM_CAP_STEP_WORLD | MOTECH_SIM_CAP_WORLD_STATE,
    .state = {.parts = &WORLD_PART, .count = 1},
    .step_world = step_world,
};

static int gather(void *self, MoTechEntityRef *out, uint32_t capacity) {
    (void)self;
    (void)out;
    (void)capacity;
    return 0;
}

static int read_entity(void *self, const MoTechEntityRef *entity, void *state) {
    (void)self;
    (void)entity;
    (void)state;
    return MOTECH_OK;
}

static uint8_t priority(void *self, const MoTechEntityRef *entity, MoTechParticipantId viewer) {
    (void)self;
    (void)entity;
    (void)viewer;
    return 1;
}

static int log_apply(void *self, uint32_t kind, const void *data, size_t size) {
    (void)self;
    (void)kind;
    (void)data;
    (void)size;
    return MOTECH_OK;
}

static int baseline_save(void *self, void *data, size_t capacity, size_t *size) {
    (void)self;
    (void)data;
    (void)capacity;
    *size = 0;
    return MOTECH_OK;
}

static int baseline_load(void *self, const void *data, size_t size) {
    (void)self;
    (void)data;
    (void)size;
    return MOTECH_OK;
}

static const MoTechFieldDef FIELDS[] = {{0, MOTECH_FIELD_UINT, 32, 0.0f, 0.0f}};
static const MoTechEntityClass CLASSES[] = {{FIELDS, 1, sizeof(uint32_t), 0}};
static const MoTechReplicationOps REPLICATION = {
    .table = MOTECH_TABLE_HEADER(MoTechReplicationOps),
    .classes = CLASSES,
    .class_count = 1,
    .gather = gather,
    .read = read_entity,
    .priority = priority,
    .log_apply = log_apply,
    .baseline_save = baseline_save,
    .baseline_load = baseline_load,
};

/* A valid config of one side. Endpoint 0 is the host, every other one a client with one seat. */
static MoTechSessionConfig config_of(uint32_t endpoint, uint32_t tier) {
    bool predict = tier == MOTECH_SIM_TIER_PREDICT;
    bool host = endpoint == 0;
    MoTechSessionConfig config = {
        .table = MOTECH_TABLE_HEADER(MoTechSessionConfig),
        .role = host ? MOTECH_NET_HOST : MOTECH_NET_CLIENT,
        .transport_count = 1,
        .transports = g_sides[endpoint].transports,
        .sim = predict ? &PREDICT_SIM : &LOCKSTEP_SIM,
        .replication = predict ? &REPLICATION : nullptr,
        .clock = now_seconds,
        .name = host ? "host" : "guest",
        .rules = {.tick_rate = {60, MOTECH_NS_PER_SECOND}, .tier = tier},
    };
    if (host) {
        config.match_seed = 99;
        config.max_peers = CLIENTS;
        config.max_participants = 4;
        config.snapshot_ticks = predict ? 1 : 0;
        config.bytes_per_second = MOTECH_SESSION_USUAL_BYTES_PER_SECOND;
    } else {
        config.seat_mask = 1;
    }
    return config;
}

static void network_up(void) {
    MoTechNetLoopbackConfig link = {.table = MOTECH_TABLE_HEADER(MoTechNetLoopbackConfig),
                                    .seed = 1,
                                    .endpoint_count = ENDPOINTS};
    g_now = 1.0;
    CHECK_EQ(motech_net_loopback_create(&link, &g_network), MOTECH_OK);
    for (uint32_t i = 0; i < ENDPOINTS; i++) {
        g_sides[i] = (Side){0};
        CHECK_EQ(motech_net_loopback_api(g_network, i, &g_sides[i].api), MOTECH_OK);
        g_sides[i].transports[0] = &g_sides[i].api;
        MoTechNetConfig open = {.table = MOTECH_TABLE_HEADER(MoTechNetConfig),
                                .role = i == 0 ? MOTECH_NET_HOST : MOTECH_NET_CLIENT,
                                .max_peers = i == 0 ? CLIENTS : 1,
                                .port = i == 0 ? HOST_PORT : 0};
        CHECK_EQ(g_sides[i].api.open(g_sides[i].api.self, &open), MOTECH_OK);
    }
}

static void network_down(void) {
    for (uint32_t i = 0; i < ENDPOINTS; i++) {
        motech_session_destroy(g_sides[i].session);
        g_sides[i].session = nullptr;
    }
    motech_net_loopback_destroy(g_network);
}

static void start(uint32_t endpoint, const MoTechSessionConfig *config) {
    CHECK_EQ(motech_session_create(config, &g_sides[endpoint].session), MOTECH_OK);
}

static void run(void) {
    for (int round = 0; round < ROUNDS; round++) {
        g_now += 0.001;
        motech_net_loopback_advance(g_network, 1000000);
        for (uint32_t i = 0; i < ENDPOINTS; i++) {
            Side *side = &g_sides[i];
            if (side->session == nullptr) {
                continue;
            }
            CHECK_EQ(motech_session_pump(side->session), MOTECH_OK);
            while (side->count < EVENTS &&
                   motech_session_poll(side->session, &side->events[side->count]) == 1) {
                side->count++;
            }
        }
    }
}

static const MoTechSessionEvent *find_event(uint32_t endpoint, uint32_t kind) {
    for (size_t i = 0; i < g_sides[endpoint].count; i++) {
        if (g_sides[endpoint].events[i].kind == kind) {
            return &g_sides[endpoint].events[i];
        }
    }
    return nullptr;
}

static void join(uint32_t endpoint) {
    MoTechNetAddress address;
    CHECK_EQ(
        g_sides[0].api.local_address(g_sides[0].api.self, MOTECH_NET_FAMILY_LOOPBACK, &address),
        MOTECH_OK);
    CHECK_EQ(motech_session_join(g_sides[endpoint].session, 0, &address), MOTECH_OK);
    run();
}

/* A host and one joined client of a tier. */
static void match_up(uint32_t tier) {
    network_up();
    for (uint32_t i = 0; i < 2; i++) {
        MoTechSessionConfig config = config_of(i, tier);
        start(i, &config);
    }
    join(1);
}

static void configs_are_checked(void) {
    network_up();
    MoTechSession *session = nullptr;
    MoTechSessionConfig config = config_of(0, MOTECH_SIM_TIER_PREDICT);
    config.seat_mask = 1;
    CHECK_EQ(motech_session_create(&config, &session), MOTECH_ERR_INVALID);
    config = config_of(0, MOTECH_SIM_TIER_PREDICT);
    config.replication = nullptr;
    CHECK_EQ(motech_session_create(&config, &session), MOTECH_ERR_INVALID);
    config = config_of(1, MOTECH_SIM_TIER_LOCKSTEP);
    config.max_peers = 1;
    CHECK_EQ(motech_session_create(&config, &session), MOTECH_ERR_INVALID);
    CHECK(session == nullptr);
    network_down();
}

static void predict_join_and_snapshot(void) {
    match_up(MOTECH_SIM_TIER_PREDICT);
    CHECK(find_event(1, MOTECH_SESSION_EVENT_JOINED) != nullptr);
    CHECK(find_event(0, MOTECH_SESSION_EVENT_PEER_JOINED) != nullptr);
    MoTechMatchInfo info = {.table = MOTECH_TABLE_HEADER(MoTechMatchInfo)};
    CHECK_EQ(motech_session_match(g_sides[1].session, &info), MOTECH_OK);
    CHECK_EQ(info.peer, 1u);
    CHECK_EQ(info.match_seed, 99u);
    CHECK_EQ(info.seat_participants[0], 0);
    CHECK_EQ(info.seat_participants[1], MOTECH_PARTICIPANT_NONE);
    CHECK_EQ(motech_session_publish(g_sides[0].session, 5), MOTECH_OK);
    run();
    uint64_t tick = 0;
    uint32_t state = 0;
    CHECK_EQ(motech_session_owner_state(g_sides[1].session, 0, &tick, &state), MOTECH_OK);
    CHECK_EQ(tick, 5u);
    MoTechTickTime view = {0};
    CHECK_EQ(motech_session_view_time(g_sides[1].session, 0.0, &view), MOTECH_OK);
    CHECK(view.tick < 5);
    network_down();
}

static void expect_refusal(const MoTechSessionConfig *guest, uint32_t reason) {
    start(1, guest);
    join(1);
    const MoTechSessionEvent *refused = find_event(1, MOTECH_SESSION_EVENT_REFUSED);
    CHECK(refused != nullptr && refused->reason == reason);
    CHECK(find_event(0, MOTECH_SESSION_EVENT_PARTICIPANT) == nullptr);
}

static void refusals_name_their_cause(void) {
    for (uint32_t reason = MOTECH_SESSION_REASON_PACKS; reason <= MOTECH_SESSION_REASON_FULL;
         reason++) {
        network_up();
        MoTechSessionConfig host = config_of(0, MOTECH_SIM_TIER_LOCKSTEP);
        MoTechSessionConfig guest = config_of(1, MOTECH_SIM_TIER_LOCKSTEP);
        host.max_participants = 1;
        guest.rules.pack_digest[0] = reason == MOTECH_SESSION_REASON_PACKS ? 1 : 0;
        guest.rules.title_digest[0] = reason == MOTECH_SESSION_REASON_RULES ? 1 : 0;
        guest.seat_mask = reason == MOTECH_SESSION_REASON_FULL ? 3 : 1;
        start(0, &host);
        expect_refusal(&guest, reason);
        network_down();
    }
}

static void late_lockstep_join_is_refused(void) {
    network_up();
    MoTechSessionConfig host = config_of(0, MOTECH_SIM_TIER_LOCKSTEP);
    MoTechSessionConfig guest = config_of(1, MOTECH_SIM_TIER_LOCKSTEP);
    start(0, &host);
    CHECK_EQ(motech_session_flush(g_sides[0].session, 0), MOTECH_OK);
    expect_refusal(&guest, MOTECH_SESSION_REASON_STARTED);
    network_down();
}

/* A participant that a bot took over stays when its former peer leaves. */
static void leaving_frees_ids_but_not_bots(void) {
    network_up();
    MoTechSessionConfig host = config_of(0, MOTECH_SIM_TIER_LOCKSTEP);
    MoTechSessionConfig guest = config_of(1, MOTECH_SIM_TIER_LOCKSTEP);
    guest.seat_mask = 3;
    start(0, &host);
    start(1, &guest);
    join(1);
    MoTechParticipant bot = {0, MOTECH_CONTROLLER_BOT_AI, 0, 0};
    CHECK_EQ(motech_session_assign(g_sides[0].session, &bot, 0), MOTECH_OK);
    CHECK_EQ(motech_session_drop(g_sides[1].session, 0, MOTECH_SESSION_REASON_QUIT), MOTECH_OK);
    run();
    const MoTechSessionEvent *left = find_event(0, MOTECH_SESSION_EVENT_PEER_LEFT);
    CHECK(left != nullptr && left->reason == MOTECH_SESSION_REASON_QUIT);
    CHECK_EQ(motech_session_release(g_sides[0].session, 1, 0), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_session_release(g_sides[0].session, 0, 0), MOTECH_OK);
    network_down();
}

static void lockstep_commands_round_trip(void) {
    match_up(MOTECH_SIM_TIER_LOCKSTEP);
    MoTechSession *host = g_sides[0].session;
    MoTechSession *guest = g_sides[1].session;
    CHECK_EQ(motech_session_flush(host, 0), MOTECH_ERR_NOT_FOUND);
    MoTechMoveCmd cmd = {.buttons = 5};
    MoTechTickTime view = {0};
    CHECK_EQ(motech_session_submit(guest, 1, 0, &cmd, &view), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_session_submit(guest, 0, 0, &cmd, &view), MOTECH_OK);
    CHECK_EQ(motech_session_submit(guest, 0, 2, &cmd, &view), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_flush(guest, 0), MOTECH_OK);
    run();
    CHECK_EQ(motech_session_flush(host, 0), MOTECH_OK);
    CHECK_EQ(motech_session_provide(host, 0, 0, &cmd), MOTECH_ERR_INVALID);
    run();
    MoTechController remote;
    MoTechMoveCmd got = {0};
    CHECK_EQ(motech_session_controller(guest, &remote), MOTECH_OK);
    CHECK_EQ(remote.fill(remote.self, 0, 0, &got), MOTECH_OK);
    CHECK_EQ(got.buttons, 5u);
    CHECK_EQ(motech_session_send_hash(guest, 0, 77), MOTECH_OK);
    run();
    const MoTechSessionEvent *hash = find_event(0, MOTECH_SESSION_EVENT_HASH);
    CHECK(hash != nullptr && hash->hash == 77 && hash->peer == 1);
    network_down();
}

/* A transport that counts the datagrams it sends. */
static int (*g_real_send)(void *, MoTechNetPeerId, uint32_t, const void *, size_t);
static uint32_t g_datagrams;

static int counted_send(void *self, MoTechNetPeerId peer, uint32_t channel, const void *data,
                        size_t size) {
    g_datagrams++;
    CHECK(size <= MOTECH_NET_MAX_PAYLOAD_BYTES);
    return g_real_send(self, peer, channel, data, size);
}

/* A command with every member set, so that many seats need several datagrams. */
static MoTechMoveCmd full_cmd(uint32_t seat) {
    return (MoTechMoveCmd){.buttons = seat + 1,
                           .axes = {1, 2, 3, 4},
                           .yaw = 5,
                           .pitch = 6,
                           .impulse = 7,
                           .action_fraction = 8,
                           .flags = MOTECH_MOVE_TIMED,
                           .title = {1, 2, 3, 4}};
}

/* One machine seats `seats` people and every command of a tick reaches the host. */
static void local_seats_reach_the_host(uint32_t tier, uint32_t seats, uint32_t datagrams) {
    network_up();
    g_real_send = g_sides[1].api.send;
    g_sides[1].api.send = counted_send;
    MoTechSessionConfig host_config = config_of(0, tier);
    host_config.max_participants = MOTECH_PARTICIPANT_MAX;
    MoTechSessionConfig guest_config = config_of(1, tier);
    guest_config.seat_mask = UINT64_MAX >> (MOTECH_PEER_SEATS_MAX - seats);
    start(0, &host_config);
    start(1, &guest_config);
    join(1);
    MoTechSession *host = g_sides[0].session;
    MoTechSession *guest = g_sides[1].session;
    MoTechMatchInfo info = {.table = MOTECH_TABLE_HEADER(MoTechMatchInfo)};
    CHECK_EQ(motech_session_match(guest, &info), MOTECH_OK);
    MoTechTickTime view = {0};
    for (uint32_t seat = 0; seat < seats; seat++) {
        CHECK_EQ(info.seat_participants[seat], seat);
        MoTechMoveCmd cmd = full_cmd(seat);
        CHECK_EQ(motech_session_submit(guest, seat, 0, &cmd, &view), MOTECH_OK);
    }
    g_datagrams = 0;
    CHECK_EQ(motech_session_flush(guest, 0), MOTECH_OK);
    CHECK_EQ(g_datagrams, datagrams);
    run();
    /* a LOCKSTEP host sends a tick only when it holds the command of every participant */
    CHECK_EQ(motech_session_flush(host, 0), MOTECH_OK);
    for (uint32_t id = 0; id < seats; id++) {
        MoTechMoveCmd got = {0};
        CHECK_EQ(motech_session_command(host, (MoTechParticipantId)id, 0, &got), MOTECH_OK);
        CHECK_EQ(got.buttons, id + 1);
    }
    if (tier == MOTECH_SIM_TIER_PREDICT) {
        CHECK_EQ(motech_session_publish(host, 5), MOTECH_OK);
        run();
        for (uint32_t id = 0; id < seats; id++) {
            uint64_t tick = 0;
            uint32_t state = 0;
            CHECK_EQ(motech_session_owner_state(guest, (MoTechParticipantId)id, &tick, &state),
                     MOTECH_OK);
            CHECK_EQ(tick, 5u);
        }
    }
    network_down();
}

static void query_finds_the_host(void) {
    network_up();
    for (uint32_t i = 0; i < 2; i++) {
        MoTechSessionConfig config = config_of(i, MOTECH_SIM_TIER_LOCKSTEP);
        start(i, &config);
    }
    CHECK_EQ(motech_session_query_lan(g_sides[0].session, HOST_PORT), MOTECH_ERR_UNSUPPORTED);
    CHECK_EQ(motech_session_query_lan(g_sides[1].session, HOST_PORT), MOTECH_OK);
    run();
    const MoTechSessionEvent *found = find_event(1, MOTECH_SESSION_EVENT_HOST_FOUND);
    CHECK(found != nullptr && found->host.same_rules == 1);
    CHECK(found != nullptr && found->host.max_participants == 4);
    CHECK(found != nullptr && strcmp(found->host.name, "host") == 0);
    network_down();
}

/* Commands that the wire cannot carry are refused before they can stall a flush. */
static void unsendable_commands_are_refused(void) {
    match_up(MOTECH_SIM_TIER_LOCKSTEP);
    MoTechSession *host = g_sides[0].session;
    MoTechSession *guest = g_sides[1].session;
    MoTechMoveCmd bad = {.flags = 0x80u};
    MoTechMoveCmd good = {.buttons = 1};
    MoTechTickTime view = {0};
    MoTechTickTime late = {.fraction = MOTECH_TICK_FRACTIONS};
    CHECK_EQ(motech_session_submit(guest, 0, 0, &bad, &view), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_submit(guest, 0, 0, &good, &late), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_submit(guest, 0, 0, &good, &view), MOTECH_OK);
    CHECK_EQ(motech_session_provide(host, 0, 0, &bad), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_flush(guest, 0), MOTECH_OK);
    run();
    CHECK_EQ(motech_session_flush(host, 0), MOTECH_OK);
    network_down();
}

/* The commands that one driver sent ahead never stand in for those of the next one. */
static void a_new_driver_starts_clean(void) {
    network_up();
    MoTechSessionConfig config = config_of(0, MOTECH_SIM_TIER_LOCKSTEP);
    start(0, &config);
    MoTechSession *host = g_sides[0].session;
    MoTechParticipant bot = {0, MOTECH_CONTROLLER_BOT_AI, 0, 0};
    MoTechMoveCmd first = {.buttons = 1};
    MoTechMoveCmd second = {.buttons = 2};
    MoTechMoveCmd got = {0};
    CHECK_EQ(motech_session_assign(host, &bot, 0), MOTECH_OK);
    CHECK_EQ(motech_session_provide(host, 0, 5, &first), MOTECH_OK);
    CHECK_EQ(motech_session_assign(host, &bot, 0), MOTECH_OK); /* the same driver keeps them */
    CHECK_EQ(motech_session_command(host, 0, 5, &got), MOTECH_OK);
    CHECK_EQ(motech_session_release(host, 0, 0), MOTECH_OK);
    CHECK_EQ(motech_session_command(host, 0, 5, &got), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_session_assign(host, &bot, 0), MOTECH_OK);
    CHECK_EQ(motech_session_provide(host, 0, 5, &second), MOTECH_OK);
    CHECK_EQ(motech_session_command(host, 0, 5, &got), MOTECH_OK);
    CHECK_EQ(got.buttons, 2u);
    network_down();
}

/* A transport that reports whatever the test puts here as its link quality. */
static float g_rtt_ms;
static float g_loss;
static int (*g_real_peer_stats)(void *, MoTechNetPeerId, MoTechNetPeerStats *);

static int stated_peer_stats(void *self, MoTechNetPeerId peer, MoTechNetPeerStats *out) {
    int rc = g_real_peer_stats(self, peer, out);
    out->rtt_ms = g_rtt_ms;
    out->jitter_ms = g_rtt_ms;
    out->packet_loss = g_loss;
    return rc;
}

/*
 * A late joiner starts the round trip and 2 ticks ahead, whatever a transport claims. It draws
 * `intervals` snapshots in the past, 1 to 4 by the claimed jitter.
 */
static void late_join_follows_tick_rate(uint64_t hz, float rtt_ms, uint64_t ahead,
                                        uint64_t intervals, uint64_t published) {
    network_up();
    g_rtt_ms = rtt_ms;
    for (uint32_t i = 0; i < 2; i++) {
        g_real_peer_stats = g_sides[i].api.peer_stats;
        g_sides[i].api.peer_stats = stated_peer_stats;
        MoTechSessionConfig config = config_of(i, MOTECH_SIM_TIER_PREDICT);
        config.rules.tick_rate = (MoTechTickRate){hz, MOTECH_NS_PER_SECOND};
        start(i, &config);
    }
    CHECK_EQ(motech_session_publish(g_sides[0].session, published), MOTECH_OK);
    join(1);
    MoTechMatchInfo info = {.table = MOTECH_TABLE_HEADER(MoTechMatchInfo)};
    CHECK_EQ(motech_session_match(g_sides[1].session, &info), MOTECH_OK);
    CHECK_EQ(info.tick_rate.ticks, hz);
    /* The loading took some rounds of 1 ms each, which the joiner adds on top. */
    uint64_t first = published + 1 + ahead;
    CHECK(info.start_tick >= first && info.start_tick <= first + hz * ROUNDS / 1000 + 1);
    CHECK_EQ(motech_session_publish(g_sides[0].session, published + 1), MOTECH_OK);
    run();
    MoTechTickTime view = {0};
    CHECK_EQ(motech_session_view_time(g_sides[1].session, 0.5, &view), MOTECH_OK);
    CHECK_EQ(view.tick, published + 1 - intervals);
    CHECK_EQ(view.fraction, MOTECH_TICK_FRACTIONS / 2u);
    const double alphas[] = {(double)NAN, (double)INFINITY, -(double)INFINITY, -0.5, 1.5};
    for (size_t i = 0; i < sizeof(alphas) / sizeof(alphas[0]); i++) {
        CHECK_EQ(motech_session_view_time(g_sides[1].session, alphas[i], &view),
                 MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_session_view_time(g_sides[1].session, 0.0, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_view_time(g_sides[0].session, 0.0, &view), MOTECH_ERR_UNSUPPORTED);
    network_down();
}

/* Refuses one hostile config and writes no session. */
static void expect_invalid(const MoTechSessionConfig *config) {
    MoTechSession *session = nullptr;
    CHECK_EQ(motech_session_create(config, &session), MOTECH_ERR_INVALID);
    CHECK(session == nullptr);
}

static void hostile_configs_are_refused(void) {
    network_up();
    MoTechSession *session = nullptr;
    const MoTechSessionConfig host = config_of(0, MOTECH_SIM_TIER_PREDICT);
    CHECK_EQ(motech_session_create(nullptr, &session), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_create(&host, nullptr), MOTECH_ERR_INVALID);
    MoTechSessionConfig config = host;
    char unterminated[MOTECH_SESSION_NAME_BYTES];
    memset(unterminated, 'n', sizeof(unterminated));
    config.name = unterminated;
    expect_invalid(&config);
    config.name = nullptr;
    expect_invalid(&config);
    config = host;
    config.clock = nullptr;
    expect_invalid(&config);
    config = host;
    config.sim = nullptr;
    expect_invalid(&config);
    config = host;
    config.transports = nullptr;
    expect_invalid(&config);
    const uint32_t transports[] = {0, MOTECH_SESSION_TRANSPORTS_MAX + 1u, UINT32_MAX};
    for (size_t i = 0; i < sizeof(transports) / sizeof(transports[0]); i++) {
        config = host;
        config.transport_count = transports[i];
        expect_invalid(&config);
    }
    const uint32_t tiers[] = {0, MOTECH_SIM_TIER_ROLLBACK + 1u, UINT32_MAX};
    for (size_t i = 0; i < sizeof(tiers) / sizeof(tiers[0]); i++) {
        config = host;
        config.rules.tier = tiers[i];
        expect_invalid(&config);
    }
    const MoTechTickRate rates[] = {
        {0, MOTECH_NS_PER_SECOND}, {37, 0}, {1001, MOTECH_NS_PER_SECOND}, {UINT64_MAX, UINT64_MAX}};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        config = host;
        config.rules.tick_rate = rates[i];
        expect_invalid(&config);
    }
    const uint32_t peers[] = {0, MOTECH_SESSION_PEERS_MAX + 1u, UINT32_MAX};
    for (size_t i = 0; i < sizeof(peers) / sizeof(peers[0]); i++) {
        config = host;
        config.max_peers = peers[i];
        expect_invalid(&config);
    }
    const uint32_t participants[] = {0, MOTECH_PARTICIPANT_MAX + 1u, UINT32_MAX};
    for (size_t i = 0; i < sizeof(participants) / sizeof(participants[0]); i++) {
        config = host;
        config.max_participants = participants[i];
        expect_invalid(&config);
    }
    config = host;
    config.snapshot_ticks = UINT8_MAX + 1u;
    expect_invalid(&config);
    config = host;
    config.bytes_per_second = 0;
    expect_invalid(&config);
    config = config_of(1, MOTECH_SIM_TIER_PREDICT);
    config.seat_mask = 0;
    expect_invalid(&config);
    network_down();
}

/* The object ends at the NUL, far below the cap, so a read of the whole cap runs past it. */
static void takes_a_name_in_a_buffer_of_its_own_size(void) {
    network_up();
    const char on_stack[6] = "guest";
    char *on_heap = malloc(sizeof on_stack);
    CHECK(on_heap != nullptr);
    if (on_heap == nullptr) {
        network_down();
        return;
    }
    memcpy(on_heap, on_stack, sizeof on_stack);
    const char *const names[] = {on_stack, on_heap};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        MoTechSessionConfig config = config_of(0, MOTECH_SIM_TIER_PREDICT);
        config.name = names[i];
        test_bound(names[i], sizeof on_stack);
        MoTechSession *session = nullptr;
        CHECK_EQ(motech_session_create(&config, &session), MOTECH_OK);
        motech_session_destroy(session);
        test_unbound();
    }
    free(on_heap);
    network_down();
}

static void null_sessions_are_refused(void) {
    MoTechSessionEvent event = {0};
    MoTechMatchInfo info = {.table = MOTECH_TABLE_HEADER(MoTechMatchInfo)};
    MoTechMoveCmd cmd = {0};
    MoTechTickTime view = {0};
    MoTechParticipant record = {0, MOTECH_CONTROLLER_BOT_AI, 0, 0};
    MoTechController controller;
    MoTechNetAddress address = {0};
    uint64_t tick = 0;
    uint32_t state = 0;
    motech_session_destroy(nullptr);
    CHECK_EQ(motech_session_pump(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_poll(nullptr, &event), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_match(nullptr, &info), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_join(nullptr, 0, &address), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_query_lan(nullptr, HOST_PORT), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_drop(nullptr, 0, MOTECH_SESSION_REASON_QUIT), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_assign(nullptr, &record, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_release(nullptr, 0, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_submit(nullptr, 0, 0, &cmd, &view), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_flush(nullptr, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_command(nullptr, 0, 0, &cmd), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_provide(nullptr, 0, 0, &cmd), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_action_view(nullptr, 0, 0, &view), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_controller(nullptr, &controller), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_send_hash(nullptr, 0, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_publish(nullptr, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_owner_state(nullptr, 0, &tick, &state), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_view_time(nullptr, 0.0, &view), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_entities(nullptr, &view, nullptr, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_log_append(nullptr, 0, nullptr, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_peer_stats(nullptr, 0, nullptr), MOTECH_ERR_INVALID);
}

/* Ids, seats, ticks and reasons far out of range on a running match. */
static void hostile_ids_are_refused(void) {
    match_up(MOTECH_SIM_TIER_LOCKSTEP);
    MoTechSession *host = g_sides[0].session;
    MoTechSession *guest = g_sides[1].session;
    MoTechParticipant record = {MOTECH_PARTICIPANT_MAX, MOTECH_CONTROLLER_BOT_AI, 0, 0};
    CHECK_EQ(motech_session_assign(host, &record, 0), MOTECH_ERR_INVALID);
    record = (MoTechParticipant){0, UINT8_MAX, 0, 0};
    CHECK_EQ(motech_session_assign(host, &record, 0), MOTECH_ERR_INVALID);
    record = (MoTechParticipant){0, MOTECH_CONTROLLER_BOT_AI, 0, MOTECH_PEER_SEATS_MAX};
    CHECK_EQ(motech_session_assign(host, &record, 0), MOTECH_ERR_INVALID);
    record = (MoTechParticipant){0, MOTECH_CONTROLLER_BOT_AI, CLIENTS, 0};
    CHECK_EQ(motech_session_assign(host, &record, 0), MOTECH_ERR_NOT_FOUND);
    record = (MoTechParticipant){4, MOTECH_CONTROLLER_BOT_AI, 0, 0};
    CHECK_EQ(motech_session_assign(host, &record, 0), MOTECH_ERR_FULL);
    CHECK_EQ(motech_session_release(host, UINT8_MAX, 0), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_session_drop(host, 1, MOTECH_SESSION_REASON_NONE), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_drop(host, 1, UINT32_MAX), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_drop(host, UINT32_MAX, MOTECH_SESSION_REASON_QUIT),
             MOTECH_ERR_NOT_FOUND);
    MoTechNetPeerStats stats = {.table = MOTECH_TABLE_HEADER(MoTechNetPeerStats)};
    CHECK_EQ(motech_session_peer_stats(host, UINT32_MAX, &stats), MOTECH_ERR_NOT_FOUND);

    MoTechMoveCmd cmd = {0};
    MoTechTickTime view = {0};
    CHECK_EQ(motech_session_submit(guest, UINT32_MAX, 0, &cmd, &view), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_command(host, MOTECH_PARTICIPANT_MAX, 0, &cmd), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_command(host, 0, UINT64_MAX, &cmd), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_session_provide(host, UINT8_MAX, 0, &cmd), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_session_action_view(host, 0, UINT64_MAX, &view), MOTECH_ERR_NOT_FOUND);
    MoTechNetAddress address = {0};
    CHECK_EQ(motech_session_join(guest, UINT32_MAX, &address), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_join(guest, 0, &address), MOTECH_ERR_EXISTS);
    CHECK_EQ(motech_session_join(host, 0, &address), MOTECH_ERR_INVALID);
    network_down();
}

/* A raw peer that sends a malformed payload is dropped with PROTOCOL and reaches no title. */
static void malformed_packets_drop_their_peer(void) {
    static const uint8_t unknown[] = {UINT8_MAX};
    static const uint8_t zeros[2 * 256] = {0};
    const struct {
        const uint8_t *data;
        size_t size;
    } bad[] = {{unknown, sizeof(unknown)}, {zeros, 1}, {zeros, sizeof(zeros)}};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        network_up();
        MoTechSessionConfig config = config_of(0, MOTECH_SIM_TIER_LOCKSTEP);
        start(0, &config);
        const MoTechNetApi *raw = &g_sides[2].api;
        MoTechNetAddress address;
        CHECK_EQ(
            g_sides[0].api.local_address(g_sides[0].api.self, MOTECH_NET_FAMILY_LOOPBACK, &address),
            MOTECH_OK);
        MoTechNetPeerId peer = 0;
        CHECK_EQ(raw->connect(raw->self, &address, &peer), MOTECH_OK);
        run();
        CHECK_EQ(raw->send(raw->self, peer, MOTECH_NET_RELIABLE, bad[i].data, bad[i].size),
                 MOTECH_OK);
        run();
        MoTechNetEvent event = {0};
        uint32_t code = MOTECH_SESSION_REASON_NONE;
        while (raw->poll(raw->self, &event) == 1) {
            if (event.kind == MOTECH_NET_EVENT_DISCONNECT) {
                code = event.code;
            }
        }
        CHECK_EQ(code, MOTECH_SESSION_REASON_PROTOCOL);
        CHECK_EQ(g_sides[0].count, 0u);
        network_down();
    }
}

/* A host clock that gives no number for a while holds snapshots back and does not end them. */
static void a_bad_clock_reading_does_not_stop_snapshots(double bad, bool while_joining) {
    network_up();
    for (uint32_t i = 0; i < 2; i++) {
        MoTechSessionConfig config = config_of(i, MOTECH_SIM_TIER_PREDICT);
        start(i, &config);
    }
    g_now = while_joining ? bad : g_now;
    join(1);
    g_now = 2.0;
    CHECK_EQ(motech_session_publish(g_sides[0].session, 5), MOTECH_OK);
    run();
    g_now = bad;
    CHECK_EQ(motech_session_publish(g_sides[0].session, 6), MOTECH_OK);
    g_now = 3.0;
    CHECK_EQ(motech_session_publish(g_sides[0].session, 7), MOTECH_OK);
    run();
    uint64_t tick = 0;
    uint32_t state = 0;
    CHECK_EQ(motech_session_owner_state(g_sides[1].session, 0, &tick, &state), MOTECH_OK);
    CHECK_EQ(tick, 7u);
    network_down();
}

/* The last tick has no successor, so a host refuses it and keeps its count. */
static void the_last_tick_is_refused(void) {
    const uint32_t tiers[] = {MOTECH_SIM_TIER_LOCKSTEP, MOTECH_SIM_TIER_PREDICT};
    for (size_t i = 0; i < sizeof(tiers) / sizeof(tiers[0]); i++) {
        network_up();
        MoTechSessionConfig config = config_of(0, tiers[i]);
        start(0, &config);
        MoTechSession *host = g_sides[0].session;
        MoTechMoveCmd cmd = {0};
        CHECK_EQ(motech_session_flush(host, UINT64_MAX), MOTECH_ERR_INVALID);
        if (tiers[i] == MOTECH_SIM_TIER_PREDICT) {
            CHECK_EQ(motech_session_publish(host, UINT64_MAX), MOTECH_ERR_INVALID);
        }
        CHECK_EQ(motech_session_flush(host, 1), MOTECH_OK);
        CHECK_EQ(motech_session_provide(host, 0, 0, &cmd), MOTECH_ERR_INVALID);
        network_down();
    }
}

/* A host far into its tick range still takes the commands that arrive near its next tick. */
static void far_ticks_take_commands(uint64_t published, uint64_t submitted) {
    match_up(MOTECH_SIM_TIER_PREDICT);
    CHECK_EQ(motech_session_publish(g_sides[0].session, published), MOTECH_OK);
    run();
    MoTechMoveCmd cmd = {.buttons = 5};
    MoTechMoveCmd got = {0};
    MoTechTickTime view = {.tick = submitted};
    CHECK_EQ(motech_session_submit(g_sides[1].session, 0, submitted, &cmd, &view), MOTECH_OK);
    CHECK_EQ(motech_session_flush(g_sides[1].session, submitted), MOTECH_OK);
    run();
    CHECK_EQ(motech_session_command(g_sides[0].session, 0, submitted, &got), MOTECH_OK);
    CHECK_EQ(got.buttons, 5u);
    network_down();
}

/* The start tick of a joiner stops at the last tick and does not wrap to the first ones. */
static void a_join_at_the_last_ticks_does_not_wrap(void) {
    network_up();
    for (uint32_t i = 0; i < 2; i++) {
        MoTechSessionConfig config = config_of(i, MOTECH_SIM_TIER_PREDICT);
        start(i, &config);
    }
    CHECK_EQ(motech_session_publish(g_sides[0].session, UINT64_MAX - 2), MOTECH_OK);
    join(1);
    MoTechMatchInfo info = {.table = MOTECH_TABLE_HEADER(MoTechMatchInfo)};
    CHECK_EQ(motech_session_match(g_sides[1].session, &info), MOTECH_OK);
    CHECK_EQ(info.start_tick, UINT64_MAX);
    network_down();
}

/* Any machine can send a LAN answer, so one with counts or flags out of range reports no host. */
static void hostile_answers_report_no_host(void) {
    enum { ANSWER_KIND = 12, ANSWER_BYTES = 1 + MOTECH_SESSION_NAME_BYTES + 4 };
    static const uint8_t tails[][4] = {
        {0, 0, 1, 0}, {0, MOTECH_PARTICIPANT_MAX + 1u, 1, 0},
        {5, 4, 1, 0}, {0, 4, 2, 0},
        {0, 4, 1, 2}, {4, 4, 1, 1}, /* the only one in range */
    };
    network_up();
    MoTechSessionConfig config = config_of(1, MOTECH_SIM_TIER_LOCKSTEP);
    start(1, &config);
    CHECK_EQ(motech_session_query_lan(g_sides[1].session, HOST_PORT), MOTECH_OK);
    motech_net_loopback_advance(g_network, 1000000);
    const MoTechNetApi *raw = &g_sides[0].api;
    MoTechNetEvent query = {0};
    CHECK_EQ(raw->poll(raw->self, &query), 1);
    const MoTechNetAddress guest = query.address;
    for (size_t i = 0; i < sizeof(tails) / sizeof(tails[0]); i++) {
        uint8_t answer[ANSWER_BYTES] = {ANSWER_KIND, 'h'};
        memcpy(answer + ANSWER_BYTES - sizeof(tails[i]), tails[i], sizeof(tails[i]));
        CHECK_EQ(raw->send_unconnected(raw->self, &guest, answer, sizeof(answer)), MOTECH_OK);
    }
    run();
    CHECK_EQ(g_sides[1].count, 1u);
    const MoTechSessionEvent *found = find_event(1, MOTECH_SESSION_EVENT_HOST_FOUND);
    CHECK(found != nullptr && found->host.participants == 4);
    network_down();
}

/* A clock that steps back does not freeze how a link adapts to its loss. */
static void a_clock_that_steps_back_keeps_pacing(void) {
    network_up();
    g_rtt_ms = 0.0f;
    g_real_peer_stats = g_sides[0].api.peer_stats;
    g_sides[0].api.peer_stats = stated_peer_stats;
    for (uint32_t i = 0; i < 2; i++) {
        MoTechSessionConfig config = config_of(i, MOTECH_SIM_TIER_PREDICT);
        start(i, &config);
    }
    join(1);
    g_loss = 0.5f;
    g_now = 2000.0;
    CHECK_EQ(motech_session_publish(g_sides[0].session, 10), MOTECH_OK);
    run();
    g_loss = 0.0f;
    g_now = 10.0;
    CHECK_EQ(motech_session_publish(g_sides[0].session, 12), MOTECH_OK);
    run();
    CHECK_EQ(motech_session_publish(g_sides[0].session, 13), MOTECH_OK);
    run();
    uint64_t tick = 0;
    uint32_t state = 0;
    CHECK_EQ(motech_session_owner_state(g_sides[1].session, 0, &tick, &state), MOTECH_OK);
    CHECK_EQ(tick, 13u);
    network_down();
}

/* The next snapshot of a link stops at the last tick and does not wrap to every tick. */
static void the_snapshot_interval_does_not_wrap(void) {
    network_up();
    for (uint32_t i = 0; i < 2; i++) {
        MoTechSessionConfig config = config_of(i, MOTECH_SIM_TIER_PREDICT);
        config.snapshot_ticks = i == 0 ? 4 : 0;
        start(i, &config);
    }
    CHECK_EQ(motech_session_publish(g_sides[0].session, UINT64_MAX - 20), MOTECH_OK);
    join(1);
    CHECK_EQ(motech_session_publish(g_sides[0].session, UINT64_MAX - 2), MOTECH_OK);
    run();
    CHECK_EQ(motech_session_publish(g_sides[0].session, UINT64_MAX - 1), MOTECH_OK);
    run();
    uint64_t tick = 0;
    uint32_t state = 0;
    CHECK_EQ(motech_session_owner_state(g_sides[1].session, 0, &tick, &state), MOTECH_OK);
    CHECK_EQ(tick, UINT64_MAX - 2);
    network_down();
}

/* Tick 0 does not follow the last tick, so a seat cannot wrap its history. */
static void a_seat_does_not_wrap_its_ticks(void) {
    match_up(MOTECH_SIM_TIER_LOCKSTEP);
    MoTechSession *guest = g_sides[1].session;
    MoTechMoveCmd cmd = {0};
    MoTechTickTime view = {0};
    CHECK_EQ(motech_session_submit(guest, 0, UINT64_MAX, &cmd, &view), MOTECH_OK);
    CHECK_EQ(motech_session_submit(guest, 0, 0, &cmd, &view), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_session_flush(guest, UINT64_MAX), MOTECH_OK);
    network_down();
}

int main(void) {
    test_begin();
    hostile_answers_report_no_host();
    the_last_tick_is_refused();
    a_bad_clock_reading_does_not_stop_snapshots((double)NAN, false);
    a_bad_clock_reading_does_not_stop_snapshots((double)INFINITY, false);
    a_bad_clock_reading_does_not_stop_snapshots((double)NAN, true);
    unsendable_commands_are_refused();
    a_new_driver_starts_clean();
    late_join_follows_tick_rate(984, 100.0f, 101, 4, 100); /* 98.4 ticks, rounded up, and 2 */
    late_join_follows_tick_rate(37, 100.0f, 6, 4, 100);    /* 3.7 ticks, rounded up, and 2 */
    late_join_follows_tick_rate(984, NAN, 2, 1, 100);
    late_join_follows_tick_rate(37, -1e30f, 2, 1, 100);
    late_join_follows_tick_rate(984, INFINITY, (1u << 20) + 2, 4, 100); /* the longest wait */
    /* view times past what 1/256 ticks fit in 64 bits */
    late_join_follows_tick_rate(984, 100.0f, 101, 4, UINT64_MAX - (1u << 21));
    a_join_at_the_last_ticks_does_not_wrap();
    far_ticks_take_commands(UINT64_MAX - 10, UINT64_MAX - 9);
    far_ticks_take_commands(INT64_MAX, INT64_MAX - 1);
    hostile_configs_are_refused();
    takes_a_name_in_a_buffer_of_its_own_size();
    null_sessions_are_refused();
    hostile_ids_are_refused();
    malformed_packets_drop_their_peer();
    configs_are_checked();
    predict_join_and_snapshot();
    const uint32_t tiers[] = {MOTECH_SIM_TIER_LOCKSTEP, MOTECH_SIM_TIER_PREDICT};
    for (size_t i = 0; i < sizeof(tiers) / sizeof(tiers[0]); i++) {
        local_seats_reach_the_host(tiers[i], 9, 1);
        local_seats_reach_the_host(tiers[i], 16, 1);
        local_seats_reach_the_host(tiers[i], MOTECH_PARTICIPANT_MAX, 2);
    }
    refusals_name_their_cause();
    late_lockstep_join_is_refused();
    leaving_frees_ids_but_not_bots();
    lockstep_commands_round_trip();
    query_finds_the_host();
    a_clock_that_steps_back_keeps_pacing();
    the_snapshot_interval_does_not_wrap();
    a_seat_does_not_wrap_its_ticks();
    return test_finish();
}

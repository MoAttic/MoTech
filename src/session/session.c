/* The lifecycle, the pump, the events and the participant map of a session. */
#include <stdlib.h>
#include <string.h>

#include "session_state.h"

/* A link may save up a tenth of a second of its byte limit, and always one full packet. */
static constexpr double CREDIT_WINDOWS_PER_SECOND = 10.0;

/** Tells whether a mask bit of the participant map is set. */
static bool participant_active(const MoTechSession *session, uint32_t id) {
    return id < MOTECH_PARTICIPANT_MAX && (session->active & (UINT64_C(1) << id)) != 0;
}

void motech_session_emit(MoTechSession *session, const MoTechSessionEvent *event) {
    if (session->event_count >= MOTECH_SESSION_EVENT_QUEUE) {
        return; /* unreachable while every source keeps the burst free */
    }
    uint32_t at = (session->event_head + session->event_count) % MOTECH_SESSION_EVENT_QUEUE;
    session->events[at] = *event;
    session->event_count++;
}

/** Tells whether the queue has room for one more packet or call. */
static bool event_room(const MoTechSession *session) {
    return session->event_count <= MOTECH_SESSION_EVENT_QUEUE - MOTECH_SESSION_EVENT_BURST;
}

int motech_session_send(MoTechSession *session, uint32_t slot, uint32_t channel, const void *data,
                        size_t size) {
    MoTechLink *link = &session->links[slot];
    if (link->state == MOTECH_LINK_FREE) {
        return MOTECH_OK;
    }
    const MoTechNetApi *api = session->transports[link->transport];
    int rc = api->send(api->self, link->net_id, channel, data, size);
    if (rc == MOTECH_OK) {
        link->credit -= (double)(size + MOTECH_NET_OVERHEAD_BYTES);
    } else if (channel == MOTECH_NET_RELIABLE && rc != MOTECH_ERR_NOT_FOUND) {
        /* A lost reliable message breaks the peer. A gone peer reports its own end. */
        link->doomed = true;
    }
    return MOTECH_OK;
}

void motech_session_broadcast(MoTechSession *session, uint32_t channel, const void *data,
                              size_t size) {
    for (uint32_t slot = 1; slot < MOTECH_SESSION_SLOTS; slot++) {
        if (session->links[slot].state >= MOTECH_LINK_LOADING) {
            (void)motech_session_send(session, slot, channel, data, size);
        }
    }
}

MoTechParticipantId motech_session_seat_participant(const MoTechSession *session, uint32_t slot,
                                                    uint32_t seat) {
    uint64_t left = session->active;
    for (uint32_t id = 0; left != 0; id++, left >>= 1u) {
        if ((left & 1u) == 0) {
            continue;
        }
        const MoTechParticipant *record = &session->records[id];
        bool human = record->controller == MOTECH_CONTROLLER_REMOTE_NET ||
                     record->controller == MOTECH_CONTROLLER_LOCAL_HUMAN;
        if (human && record->peer == slot && record->seat == seat) {
            return (MoTechParticipantId)id;
        }
    }
    return MOTECH_PARTICIPANT_NONE;
}

uint64_t motech_session_owned(const MoTechSession *session, uint32_t slot) {
    uint64_t owned = 0;
    for (uint32_t id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        if (participant_active(session, id) && session->records[id].peer == slot) {
            owned |= UINT64_C(1) << id;
        }
    }
    return owned;
}

/**
 * Host: drops the commands that an old driver of a participant sent ahead, so that they never stand
 * in for those of the next one. Ticks already sent stay.
 */
static void forget_driver(MoTechSession *session, const MoTechParticipant *record, uint64_t tick,
                          bool removed) {
    if (session->config.role != MOTECH_NET_HOST || !participant_active(session, record->id)) {
        return;
    }
    const MoTechParticipant *old = &session->records[record->id];
    bool same = !removed && old->controller == record->controller && old->peer == record->peer;
    same = same && old->seat == record->seat;
    if (!same) {
        uint64_t from = tick > session->next_tick ? tick : session->next_tick;
        motech_command_store_forget(session->store, record->id, from);
    }
}

void motech_session_apply_record(MoTechSession *session, const MoTechParticipant *record,
                                 uint64_t tick, bool removed) {
    if (record->id >= MOTECH_PARTICIPANT_MAX) {
        return; /* every caller has checked it, and the mask has no bit for it */
    }
    forget_driver(session, record, tick, removed);
    MoTechSessionEvent event = {.kind = MOTECH_SESSION_EVENT_PARTICIPANT, .tick = tick};
    event.participant = *record;
    event.removed = removed ? 1u : 0u;
    if (removed) {
        session->active &= ~(UINT64_C(1) << record->id);
    } else {
        session->records[record->id] = *record;
        session->active |= UINT64_C(1) << record->id;
    }
    if (session->config.role == MOTECH_NET_HOST) {
        motech_session_announce(session, &event.participant, tick, removed);
    }
    motech_session_emit(session, &event);
}

/** Disconnects the transport peer of a link and frees the slot. */
static void close_link(MoTechSession *session, uint32_t slot, uint32_t code) {
    MoTechLink *link = &session->links[slot];
    if (link->state == MOTECH_LINK_FREE) {
        return;
    }
    const MoTechNetApi *api = session->transports[link->transport];
    /* A peer that the transport already dropped is unknown to it, which is the wanted end. */
    (void)api->disconnect(api->self, link->net_id, code);
    *link = (MoTechLink){0};
}

void motech_session_remove_peer(MoTechSession *session, uint32_t slot, uint32_t reason,
                                uint32_t detail) {
    bool announced = session->links[slot].state >= MOTECH_LINK_LOADING;
    close_link(session, slot, reason);
    if (session->sender != nullptr) {
        motech_snapshot_forget(session->sender, slot);
    }
    uint64_t owned = motech_session_owned(session, slot);
    for (uint32_t id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        if ((owned & (UINT64_C(1) << id)) != 0) {
            MoTechParticipant record = session->records[id];
            motech_session_apply_record(session, &record, session->next_tick, true);
        }
    }
    if (announced) {
        MoTechSessionEvent event = {.kind = MOTECH_SESSION_EVENT_PEER_LEFT, .peer = slot};
        event.reason = reason;
        event.detail = detail;
        motech_session_emit(session, &event);
    }
}

void motech_session_end_join(MoTechSession *session, uint32_t reason, uint32_t detail) {
    bool joined = session->links[0].state == MOTECH_LINK_READY;
    close_link(session, 0, reason);
    session->active = 0;
    MoTechSessionEvent event = {.reason = reason, .detail = detail};
    event.kind = joined ? MOTECH_SESSION_EVENT_PEER_LEFT : MOTECH_SESSION_EVENT_REFUSED;
    motech_session_emit(session, &event);
}

void motech_session_joined(MoTechSession *session) {
    MoTechClientState *client = &session->client;
    session->links[0].state = MOTECH_LINK_READY;
    if (client->start_tick > 0) {
        /* The host went on while the baseline loaded. */
        double now = session->config.clock(session->config.clock_user);
        double waited = now - client->welcome_time;
        double ticks = waited * motech_tick_rate_hz(session->config.rules.tick_rate);
        client->start_tick =
            motech_session_tick_after(client->start_tick, motech_session_whole_ticks(ticks));
    }
    const uint8_t ready = MOTECH_WIRE_READY;
    (void)motech_session_send(session, 0, MOTECH_NET_RELIABLE, &ready, sizeof(ready));
    MoTechSessionEvent event = {.kind = MOTECH_SESSION_EVENT_JOINED};
    motech_session_emit(session, &event);
}

/** Checks that a config lists its transports and no more than a session holds. */
static bool transports_valid(const MoTechSessionConfig *config) {
    return config->transports != nullptr && config->transport_count >= 1 &&
           config->transport_count <= MOTECH_SESSION_TRANSPORTS_MAX;
}

/** Checks the members that every role needs. */
static bool common_valid(const MoTechSessionConfig *config) {
    bool role = config->role == MOTECH_NET_HOST || config->role == MOTECH_NET_CLIENT;
    bool named =
        config->name != nullptr && memchr(config->name, 0, MOTECH_SESSION_NAME_BYTES) != nullptr;
    bool tier = config->rules.tier >= MOTECH_SIM_TIER_LOCKSTEP &&
                config->rules.tier <= MOTECH_SIM_TIER_ROLLBACK;
    bool chosen = role && named && transports_valid(config);
    bool wired = chosen && tier && config->clock != nullptr;
    bool clear = config->reserved == 0 && config->rules.reserved == 0;
    bool usable = wired && config->sim != nullptr && clear;
    return usable && motech_tick_rate_valid(config->rules.tick_rate);
}

/** Checks that a client names its seats and leaves every host limit at 0. */
static bool client_limits_valid(const MoTechSessionConfig *config) {
    bool unhosted =
        config->max_peers == 0 && config->max_participants == 0 && config->match_seed == 0;
    bool unpaced = config->bytes_per_second == 0 && config->snapshot_ticks == 0;
    bool idle = unhosted && unpaced && config->seat_mask != 0;
    return idle && config->seat_mask < (1u << MOTECH_PEER_SEATS_MAX);
}

/** Checks the limits that a host sets. A host joins its own seats as a client. */
static bool host_limits_valid(const MoTechSessionConfig *config) {
    bool predict = config->rules.tier == MOTECH_SIM_TIER_PREDICT;
    bool peers = config->max_peers >= 1 && config->max_peers <= MOTECH_SESSION_PEERS_MAX;
    bool participants =
        config->max_participants >= 1 && config->max_participants <= MOTECH_PARTICIPANT_MAX;
    bool interval = predict ? config->snapshot_ticks >= 1 && config->snapshot_ticks <= UINT8_MAX
                            : config->snapshot_ticks == 0;
    bool hosted = peers && participants && interval;
    return hosted && config->bytes_per_second > 0 && config->seat_mask == 0;
}

/** Checks every table that the config points to. */
static int tables_check(const MoTechSessionConfig *config) {
    for (uint32_t i = 0; i < config->transport_count; i++) {
        int rc = motech_net_api_check(config->transports[i]);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    int rc = motech_sim_ops_check(config->sim, config->rules.tier);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (config->rules.tier != MOTECH_SIM_TIER_PREDICT) {
        return config->replication == nullptr ? MOTECH_OK : MOTECH_ERR_INVALID;
    }
    if (config->replication == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    return motech_replication_ops_check(config->replication);
}

/** Checks the whole config before anything is allocated. */
static int config_check(const MoTechSessionConfig *config) {
    int rc = motech_table_check(&config->table,
                                MOTECH_TABLE_BYTES_THROUGH(MoTechSessionConfig, reserved));
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool host = config->role == MOTECH_NET_HOST;
    if (!common_valid(config) ||
        !(host ? host_limits_valid(config) : client_limits_valid(config))) {
        return MOTECH_ERR_INVALID;
    }
    return tables_check(config);
}

/** Frees the store, the log and the snapshot side. */
static void free_parts(MoTechSession *session) {
    motech_command_store_destroy(session->store);
    motech_world_log_destroy(session->log);
    motech_snapshot_sender_destroy(session->sender);
    motech_snapshot_receiver_destroy(session->receiver);
    session->store = nullptr;
    session->log = nullptr;
    session->sender = nullptr;
    session->receiver = nullptr;
}

/** Lends the send path of the session to the world log. */
static int log_send(void *self, uint32_t peer, uint32_t channel, const void *data, size_t size) {
    return motech_session_send(self, peer, channel, data, size);
}

/** Creates the store and, for PREDICT, the log and the snapshot side of the role. */
static int make_parts(MoTechSession *session) {
    const MoTechSessionConfig *config = &session->config;
    bool predict = config->rules.tier == MOTECH_SIM_TIER_PREDICT;
    bool host = config->role == MOTECH_NET_HOST;
    session->store = motech_command_store_create();
    if (session->store == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    if (!predict) {
        return MOTECH_OK;
    }
    MoTechWireSink sink = {session, log_send};
    session->log = motech_world_log_create(config->replication, sink);
    if (host) {
        session->sender =
            motech_snapshot_sender_create(config->replication, config->sim, config->max_peers);
    } else {
        session->receiver = motech_snapshot_receiver_create(config->replication, config->sim);
    }
    bool snapshots = host ? session->sender != nullptr : session->receiver != nullptr;
    return session->log != nullptr && snapshots ? MOTECH_OK : MOTECH_ERR_NOMEM;
}

/** Copies the config into a new session and computes its match digest. */
static void take_config(MoTechSession *session, const MoTechSessionConfig *config) {
    session->config = *config;
    for (uint32_t i = 0; i < config->transport_count; i++) {
        session->transports[i] = config->transports[i];
    }
    session->config.transports = session->transports;
    memcpy(session->name, config->name, strlen(config->name));
    session->config.name = session->name;
    session->max_participants = config->max_participants;
    session->snapshot_ticks = config->snapshot_ticks;
    motech_match_digest(&config->rules, config->replication, session->match_digest);
}

int motech_session_create(const MoTechSessionConfig *config, MoTechSession **out) {
    if (config == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int rc = config_check(config);
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechSession *session = calloc(1, sizeof(*session));
    if (session == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    take_config(session, config);
    if (config->role == MOTECH_NET_HOST) {
        rc = make_parts(session);
    }
    if (rc != MOTECH_OK) {
        motech_session_destroy(session);
        return rc;
    }
    *out = session;
    return MOTECH_OK;
}

void motech_session_destroy(MoTechSession *session) {
    if (session == nullptr) {
        return;
    }
    uint32_t reason = session->config.role == MOTECH_NET_HOST ? MOTECH_SESSION_REASON_CLOSED
                                                              : MOTECH_SESSION_REASON_QUIT;
    for (uint32_t slot = 0; slot < MOTECH_SESSION_SLOTS; slot++) {
        close_link(session, slot, reason);
    }
    free_parts(session);
    free(session);
}

/** Drops everything of an earlier join. The steered clock stays, so its time never falls. */
static int reset_client(MoTechSession *session) {
    MoTechSteeredClock clock = session->client.clock;
    bool queried = session->client.queried;
    free_parts(session);
    session->client = (MoTechClientState){0};
    session->client.clock = clock;
    session->client.clock.rate = 1.0;
    session->client.queried = queried;
    session->client.repeats = MOTECH_SESSION_COMMANDS_USUAL;
    session->active = 0;
    return make_parts(session);
}

int motech_session_join(MoTechSession *session, uint32_t transport,
                        const MoTechNetAddress *address) {
    bool refused =
        session == nullptr || address == nullptr || session->config.role != MOTECH_NET_CLIENT;
    if (refused || transport >= session->config.transport_count) {
        return MOTECH_ERR_INVALID;
    }
    if (session->links[0].state != MOTECH_LINK_FREE) {
        return MOTECH_ERR_EXISTS;
    }
    int rc = reset_client(session);
    if (rc != MOTECH_OK) {
        return rc;
    }
    const MoTechNetApi *api = session->transports[transport];
    MoTechNetPeerId peer = 0;
    rc = api->connect(api->self, address, &peer);
    if (rc != MOTECH_OK) {
        return rc;
    }
    session->links[0] =
        (MoTechLink){.state = MOTECH_LINK_CONNECTING, .transport = transport, .net_id = peer};
    return MOTECH_OK;
}

int motech_session_drop(MoTechSession *session, uint32_t peer, uint32_t reason) {
    if (session == nullptr || reason < MOTECH_SESSION_REASON_QUIT ||
        reason > MOTECH_SESSION_REASON_STARTED) {
        return MOTECH_ERR_INVALID;
    }
    bool host = session->config.role == MOTECH_NET_HOST;
    bool known = host ? peer >= 1 && peer < MOTECH_SESSION_SLOTS : peer == 0;
    if (!known || session->links[peer].state == MOTECH_LINK_FREE) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (!event_room(session)) {
        return MOTECH_ERR_FULL;
    }
    if (host) {
        motech_session_remove_peer(session, peer, reason, 0);
    } else {
        close_link(session, 0, reason);
        session->active = 0;
    }
    return MOTECH_OK;
}

/** Finds the slot of a transport peer, or returns MOTECH_SESSION_SLOTS. */
static uint32_t find_link(const MoTechSession *session, uint32_t transport, MoTechNetPeerId id) {
    for (uint32_t slot = 0; slot < MOTECH_SESSION_SLOTS; slot++) {
        const MoTechLink *link = &session->links[slot];
        if (link->state != MOTECH_LINK_FREE && link->transport == transport && link->net_id == id) {
            return slot;
        }
    }
    return MOTECH_SESSION_SLOTS;
}

/** Host: gives a new transport peer the lowest free slot, or refuses it as FULL. */
static void open_slot(MoTechSession *session, uint32_t transport, MoTechNetPeerId id) {
    for (uint32_t slot = 1; slot <= session->config.max_peers; slot++) {
        MoTechLink *link = &session->links[slot];
        if (link->state != MOTECH_LINK_FREE) {
            continue;
        }
        double now = session->config.clock(session->config.clock_user);
        *link = (MoTechLink){.state = MOTECH_LINK_GREETING, .transport = transport, .net_id = id};
        link->interval_scale = 1;
        link->credit_time = now;
        link->credit = (double)session->config.bytes_per_second / CREDIT_WINDOWS_PER_SECOND;
        return;
    }
    const MoTechNetApi *api = session->transports[transport];
    (void)api->disconnect(api->self, id, MOTECH_SESSION_REASON_FULL);
}

/** Takes a CONNECT event of the transport. */
static void on_connect(MoTechSession *session, uint32_t transport, MoTechNetPeerId id) {
    if (session->config.role == MOTECH_NET_HOST) {
        open_slot(session, transport, id);
    } else if (find_link(session, transport, id) == 0 &&
               session->links[0].state == MOTECH_LINK_CONNECTING) {
        motech_session_send_hello(session);
    }
}

/** Takes a DISCONNECT event: a code of the remote side is the reason, all else is TRANSPORT. */
static void on_disconnect(MoTechSession *session, uint32_t transport, const MoTechNetEvent *event) {
    uint32_t slot = find_link(session, transport, event->peer);
    if (slot == MOTECH_SESSION_SLOTS) {
        return;
    }
    bool coded = event->reason == MOTECH_NET_REASON_REMOTE &&
                 event->code >= MOTECH_SESSION_REASON_QUIT &&
                 event->code <= MOTECH_SESSION_REASON_STARTED;
    uint32_t reason = coded ? event->code : (uint32_t)MOTECH_SESSION_REASON_TRANSPORT;
    uint32_t detail = coded ? 0 : event->reason;
    if (session->config.role == MOTECH_NET_HOST) {
        motech_session_remove_peer(session, slot, reason, detail);
    } else {
        motech_session_end_join(session, reason, detail);
    }
}

/** Routes a payload of a peer to the host side. */
static int host_packet(MoTechSession *session, uint32_t slot, const uint8_t *data, size_t size) {
    MoTechLinkState state = session->links[slot].state;
    bool stepped = session->config.rules.tier != MOTECH_SIM_TIER_PREDICT;
    switch (data[0]) {
    case MOTECH_WIRE_HELLO:
        return motech_session_on_hello(session, slot, data, size);
    case MOTECH_WIRE_READY:
        return motech_session_on_ready(session, slot, size);
    case MOTECH_WIRE_BUNDLE:
        /* An unreliable bundle may pass the reliable READY. */
        return state >= MOTECH_LINK_LOADING ? motech_session_on_bundle(session, slot, data, size)
                                            : MOTECH_ERR_FORMAT;
    case MOTECH_WIRE_HASH:
        return state == MOTECH_LINK_READY && stepped
                   ? motech_session_on_hash(session, slot, data, size)
                   : MOTECH_ERR_FORMAT;
    default:
        return MOTECH_ERR_FORMAT;
    }
}

/** Tells whether a client takes a kind of payload in its tier and state. */
static bool client_accepts(const MoTechSession *session, uint32_t kind) {
    MoTechLinkState state = session->links[0].state;
    bool predict = session->config.rules.tier == MOTECH_SIM_TIER_PREDICT;
    switch (kind) {
    case MOTECH_WIRE_WELCOME:
        return state == MOTECH_LINK_GREETING;
    case MOTECH_WIRE_PARTICIPANT:
        return state >= MOTECH_LINK_LOADING;
    case MOTECH_WIRE_LOG_ENTRY:
    case MOTECH_WIRE_BASELINE:
        return predict && state >= MOTECH_LINK_LOADING;
    case MOTECH_WIRE_SNAPSHOT:
        return predict && state == MOTECH_LINK_READY;
    case MOTECH_WIRE_COMMAND_SET:
    case MOTECH_WIRE_HASH:
        return !predict && state == MOTECH_LINK_READY;
    default:
        return false;
    }
}

/** Routes a payload of the host to the client side. */
static int client_packet(MoTechSession *session, const uint8_t *data, size_t size) {
    if (!client_accepts(session, data[0])) {
        return MOTECH_ERR_FORMAT;
    }
    switch (data[0]) {
    case MOTECH_WIRE_WELCOME:
        return motech_session_on_welcome(session, data, size);
    case MOTECH_WIRE_PARTICIPANT:
        return motech_session_on_participant(session, data, size);
    case MOTECH_WIRE_SNAPSHOT:
        return motech_session_on_snapshot(session, data, size);
    case MOTECH_WIRE_COMMAND_SET:
        return motech_session_on_command_set(session, data, size);
    case MOTECH_WIRE_HASH:
        return motech_session_on_hash(session, 0, data, size);
    default:
        return motech_session_on_log(session, data, size);
    }
}

/** Takes a PACKET event. A malformed payload drops its peer with PROTOCOL. */
static int on_packet(MoTechSession *session, uint32_t transport, const MoTechNetEvent *event) {
    uint32_t slot = find_link(session, transport, event->peer);
    if (slot == MOTECH_SESSION_SLOTS) {
        return MOTECH_OK;
    }
    bool host = session->config.role == MOTECH_NET_HOST;
    int rc = MOTECH_ERR_FORMAT;
    if (event->data != nullptr && event->size > 0) {
        rc = host ? host_packet(session, slot, event->data, event->size)
                  : client_packet(session, event->data, event->size);
    }
    if (rc != MOTECH_ERR_FORMAT) {
        return rc < 0 ? rc : MOTECH_OK;
    }
    if (host) {
        motech_session_remove_peer(session, slot, MOTECH_SESSION_REASON_PROTOCOL, 0);
    } else {
        motech_session_end_join(session, MOTECH_SESSION_REASON_PROTOCOL, 0);
    }
    return MOTECH_OK;
}

/** Handles one event of a transport. */
static int on_event(MoTechSession *session, uint32_t transport, const MoTechNetEvent *event) {
    switch (event->kind) {
    case MOTECH_NET_EVENT_CONNECT:
        on_connect(session, transport, event->peer);
        return MOTECH_OK;
    case MOTECH_NET_EVENT_DISCONNECT:
        on_disconnect(session, transport, event);
        return MOTECH_OK;
    case MOTECH_NET_EVENT_PACKET:
        return on_packet(session, transport, event);
    case MOTECH_NET_EVENT_UNCONNECTED:
        if (session->config.role == MOTECH_NET_HOST) {
            motech_session_on_query(session, transport, event);
        } else {
            motech_session_on_answer(session, event);
        }
        return MOTECH_OK;
    default:
        return MOTECH_ERR_CONTRACT;
    }
}

/** Drops the links that failed a reliable send. */
static void reap_doomed(MoTechSession *session) {
    for (uint32_t slot = 0; slot < MOTECH_SESSION_SLOTS; slot++) {
        if (!session->links[slot].doomed || !event_room(session)) {
            continue;
        }
        if (session->config.role == MOTECH_NET_HOST) {
            motech_session_remove_peer(session, slot, MOTECH_SESSION_REASON_TRANSPORT, 0);
        } else {
            motech_session_end_join(session, MOTECH_SESSION_REASON_TRANSPORT, 0);
        }
    }
}

/** Polls one transport until it is empty or the event queue is nearly full. */
static int pump_transport(MoTechSession *session, uint32_t transport) {
    const MoTechNetApi *api = session->transports[transport];
    while (event_room(session)) {
        MoTechNetEvent event = {0};
        int rc = api->poll(api->self, &event);
        if (rc <= 0) {
            return rc;
        }
        rc = on_event(session, transport, &event);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return MOTECH_OK;
}

int motech_session_pump(MoTechSession *session) {
    if (session == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    reap_doomed(session);
    for (uint32_t i = 0; i < session->config.transport_count; i++) {
        int rc = pump_transport(session, i);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    (void)motech_session_clock(session);
    return MOTECH_OK;
}

int motech_session_poll(MoTechSession *session, MoTechSessionEvent *out) {
    if (session == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (session->event_count == 0) {
        return 0;
    }
    *out = session->events[session->event_head];
    session->event_head = (session->event_head + 1) % MOTECH_SESSION_EVENT_QUEUE;
    session->event_count--;
    return 1;
}

int motech_session_match(const MoTechSession *session, MoTechMatchInfo *out) {
    if (session == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(&out->table,
                                MOTECH_TABLE_BYTES_THROUGH(MoTechMatchInfo, seat_participants));
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool host = session->config.role == MOTECH_NET_HOST;
    if (!host && session->links[0].state != MOTECH_LINK_READY) {
        return MOTECH_ERR_NOT_FOUND;
    }
    uint32_t slot = host ? 0 : session->client.slot;
    out->tick_rate = session->config.rules.tick_rate;
    out->match_seed = host ? session->config.match_seed : session->client.match_seed;
    out->start_tick = host ? 0 : session->client.start_tick;
    out->participants = session->active;
    out->local_participants = motech_session_owned(session, slot);
    out->tier = session->config.rules.tier;
    out->peer = slot;
    for (uint32_t seat = 0; seat < MOTECH_PEER_SEATS_MAX; seat++) {
        out->seat_participants[seat] = motech_session_seat_participant(session, slot, seat);
    }
    return MOTECH_OK;
}

/** Checks a record that a host title assigns. */
static int record_check(const MoTechSession *session, const MoTechParticipant *record) {
    bool controlled = record->controller >= MOTECH_CONTROLLER_LOCAL_HUMAN &&
                      record->controller <= MOTECH_CONTROLLER_REPLAY_DEMO;
    bool shaped =
        record->id < MOTECH_PARTICIPANT_MAX && controlled && record->seat < MOTECH_PEER_SEATS_MAX;
    if (!shaped) {
        return MOTECH_ERR_INVALID;
    }
    if (record->id >= session->max_participants) {
        return MOTECH_ERR_FULL;
    }
    if (record->peer == 0 || record->peer == MOTECH_PEER_SLOT_NONE) {
        return MOTECH_OK;
    }
    bool joined = record->peer < MOTECH_SESSION_SLOTS &&
                  session->links[record->peer].state >= MOTECH_LINK_LOADING;
    return joined ? MOTECH_OK : MOTECH_ERR_NOT_FOUND;
}

int motech_session_assign(MoTechSession *session, const MoTechParticipant *record, uint64_t tick) {
    if (session == nullptr || record == nullptr || session->config.role != MOTECH_NET_HOST) {
        return MOTECH_ERR_INVALID;
    }
    int rc = record_check(session, record);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!event_room(session)) {
        return MOTECH_ERR_FULL;
    }
    motech_session_apply_record(session, record, tick, false);
    return MOTECH_OK;
}

int motech_session_release(MoTechSession *session, MoTechParticipantId participant, uint64_t tick) {
    if (session == nullptr || session->config.role != MOTECH_NET_HOST) {
        return MOTECH_ERR_INVALID;
    }
    if (!participant_active(session, participant)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (!event_room(session)) {
        return MOTECH_ERR_FULL;
    }
    MoTechParticipant record = session->records[participant];
    motech_session_apply_record(session, &record, tick, true);
    return MOTECH_OK;
}

double motech_session_clock(void *session) {
    MoTechSession *self = session;
    double base = self->config.clock(self->config.clock_user);
    if (self->config.role == MOTECH_NET_HOST) {
        return base;
    }
    return motech_steered_clock_at(&self->client.clock, base);
}

int motech_session_peer_stats(const MoTechSession *session, uint32_t peer,
                              MoTechNetPeerStats *out) {
    if (session == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    bool host = session->config.role == MOTECH_NET_HOST;
    bool known = host ? peer >= 1 && peer < MOTECH_SESSION_SLOTS : peer == 0;
    if (!known || session->links[peer].state == MOTECH_LINK_FREE) {
        return MOTECH_ERR_NOT_FOUND;
    }
    const MoTechNetApi *api = session->transports[session->links[peer].transport];
    return api->peer_stats(api->self, session->links[peer].net_id, out);
}

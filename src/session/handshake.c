/* The join handshake, its plain payloads and the LAN query of a session. */
#include <math.h>
#include <string.h>

#include "motech/pack.h"

#include "session_state.h"

/**
 * @module The join of a peer: its checks, its participants and the match digest. Two sides with
 * different match digests MUST NOT play.
 */

/** The widths of the wire integers. */
enum { BYTE_BITS = 8, U8_BYTES = 1, U16_BYTES = 2, U32_BYTES = 4, U64_BYTES = 8 };

/** The sizes of the fixed payloads with their kind byte. */
enum {
    HELLO_HEAD_BYTES = 1 + 2 * U16_BYTES,
    HELLO_BYTES = HELLO_HEAD_BYTES + U8_BYTES + 2 * U64_BYTES + 2 * MOTECH_SESSION_DIGEST_BYTES +
        U64_BYTES + MOTECH_SESSION_NAME_BYTES,
    RECORD_BYTES = 4,
    WELCOME_HEAD_BYTES = 1 + U8_BYTES + MOTECH_PEER_SEATS_MAX + 2 * U64_BYTES + 3 * U8_BYTES,
    WELCOME_MAX_BYTES = WELCOME_HEAD_BYTES + MOTECH_PARTICIPANT_MAX * RECORD_BYTES,
    PARTICIPANT_BYTES = 1 + U64_BYTES + RECORD_BYTES + U8_BYTES,
    HASH_BYTES = 1 + 2 * U64_BYTES,
    ANSWER_BYTES = 1 + MOTECH_SESSION_NAME_BYTES + 4 * U8_BYTES
};

/** The layout of the text that the match digest hashes. */
enum {
    MATCH_TEXT_BYTES = 14,
    MATCH_INPUT_BYTES = MATCH_TEXT_BYTES + U8_BYTES + 2 * U64_BYTES +
        2 * MOTECH_SESSION_DIGEST_BYTES
};

/* The ticks that a late joiner starts ahead of the round trip, the wanted lead of its commands. */
static constexpr uint64_t JOIN_LEAD_TICKS = 2;
static constexpr double MS_PER_SECOND = 1000.0;
static const char MATCH_TEXT[] = "motech.match.2";

static_assert(sizeof(MATCH_TEXT) - 1 == MATCH_TEXT_BYTES, "the digest text is 14 bytes");
static_assert((int)ANSWER_BYTES < (int)MOTECH_QUERY_BYTES, "an answer is shorter than its query");

/** The fields of a HELLO after its version. */
typedef struct Hello {
    uint32_t tier;
    MoTechTickRate rate;
    uint8_t pack_digest[MOTECH_SESSION_DIGEST_BYTES];
    uint8_t match_digest[MOTECH_SESSION_DIGEST_BYTES];
    uint64_t seat_mask;
} Hello;

/** The fields of a WELCOME before its records. */
typedef struct Welcome {
    uint32_t slot;
    uint64_t match_seed;
    uint64_t start_tick;
    uint32_t max_participants;
    uint32_t snapshot_ticks;
    uint32_t count;
} Welcome;

/** Appends a little endian integer and moves the cursor. */
static void put_uint(uint8_t **at, uint64_t value, size_t size) {
    for (size_t i = 0; i < size; i++) {
        (*at)[i] = (uint8_t)(value >> (BYTE_BITS * i));
    }
    *at += size;
}

/** Appends bytes and moves the cursor. */
static void put_bytes(uint8_t **at, const void *data, size_t size) {
    memcpy(*at, data, size);
    *at += size;
}

/** Reads a little endian integer and moves the cursor. The caller checked the size. */
static uint64_t get_uint(const uint8_t **at, size_t size) {
    uint64_t value = 0;
    for (size_t i = 0; i < size; i++) {
        value |= (uint64_t)(*at)[i] << (BYTE_BITS * i);
    }
    *at += size;
    return value;
}

/** Reads bytes and moves the cursor. The caller checked the size. */
static void get_bytes(const uint8_t **at, void *out, size_t size) {
    memcpy(out, *at, size);
    *at += size;
}

/** Appends the four bytes of a participant record. */
static void put_record(uint8_t **at, const MoTechParticipant *record) {
    put_uint(at, record->id, U8_BYTES);
    put_uint(at, record->controller, U8_BYTES);
    put_uint(at, record->peer, U8_BYTES);
    put_uint(at, record->seat, U8_BYTES);
}

/** Reads a participant record and checks its ranges. */
static bool get_record(const uint8_t **at, uint32_t max_participants, MoTechParticipant *out) {
    out->id = (MoTechParticipantId)get_uint(at, U8_BYTES);
    out->controller = (uint8_t)get_uint(at, U8_BYTES);
    out->peer = (uint8_t)get_uint(at, U8_BYTES);
    out->seat = (uint8_t)get_uint(at, U8_BYTES);
    bool peer_ok = out->peer <= MOTECH_SESSION_PEERS_MAX || out->peer == MOTECH_PEER_SLOT_NONE;
    bool controlled = out->controller >= MOTECH_CONTROLLER_LOCAL_HUMAN &&
                      out->controller <= MOTECH_CONTROLLER_REPLAY_DEMO;
    bool known = out->id < max_participants && controlled;
    return known && out->seat < MOTECH_PEER_SEATS_MAX && peer_ok;
}

/** Gives the greatest common divisor of two numbers above 0. */
static uint64_t common_divisor(uint64_t a, uint64_t b) {
    while (b != 0) {
        uint64_t rest = a % b;
        a = b;
        b = rest;
    }
    return a;
}

void motech_match_digest(const MoTechMatchRules *rules, const MoTechReplicationOps *replication,
                         uint8_t out[MOTECH_SESSION_DIGEST_BYTES]) {
    uint8_t input[MATCH_INPUT_BYTES] = {0};
    uint8_t schema[MOTECH_SESSION_DIGEST_BYTES] = {0};
    uint64_t divisor = common_divisor(rules->tick_rate.ticks, rules->tick_rate.period_ns);
    divisor = divisor > 0 ? divisor : 1;
    if (replication != nullptr) {
        motech_replication_digest(replication, schema);
    }
    uint8_t *at = input;
    put_bytes(&at, MATCH_TEXT, MATCH_TEXT_BYTES);
    put_uint(&at, rules->tier, U8_BYTES);
    put_uint(&at, rules->tick_rate.ticks / divisor, U64_BYTES);
    put_uint(&at, rules->tick_rate.period_ns / divisor, U64_BYTES);
    put_bytes(&at, rules->title_digest, MOTECH_SESSION_DIGEST_BYTES);
    put_bytes(&at, schema, MOTECH_SESSION_DIGEST_BYTES);
    MoTechDigest digest;
    motech_pack_sha256(input, sizeof(input), &digest);
    memcpy(out, digest.bytes, MOTECH_SESSION_DIGEST_BYTES);
}

void motech_session_send_hello(MoTechSession *session) {
    uint8_t payload[HELLO_BYTES] = {0};
    uint8_t *at = payload;
    put_uint(&at, MOTECH_WIRE_HELLO, U8_BYTES);
    put_uint(&at, MOTECH_ABI_MAJOR, U16_BYTES);
    put_uint(&at, MOTECH_ABI_MINOR, U16_BYTES);
    put_uint(&at, session->config.rules.tier, U8_BYTES);
    put_uint(&at, session->config.rules.tick_rate.ticks, U64_BYTES);
    put_uint(&at, session->config.rules.tick_rate.period_ns, U64_BYTES);
    put_bytes(&at, session->config.rules.pack_digest, MOTECH_SESSION_DIGEST_BYTES);
    put_bytes(&at, session->match_digest, MOTECH_SESSION_DIGEST_BYTES);
    put_uint(&at, session->config.seat_mask, U64_BYTES);
    put_bytes(&at, session->name, MOTECH_SESSION_NAME_BYTES);
    session->links[0].state = MOTECH_LINK_GREETING;
    (void)motech_session_send(session, 0, MOTECH_NET_RELIABLE, payload, sizeof(payload));
}

/** Reads the fields of a HELLO of this major version. */
static int read_hello(const uint8_t *data, Hello *out) {
    const uint8_t *at = data + HELLO_HEAD_BYTES;
    out->tier = (uint32_t)get_uint(&at, U8_BYTES);
    out->rate.ticks = get_uint(&at, U64_BYTES);
    out->rate.period_ns = get_uint(&at, U64_BYTES);
    get_bytes(&at, out->pack_digest, MOTECH_SESSION_DIGEST_BYTES);
    get_bytes(&at, out->match_digest, MOTECH_SESSION_DIGEST_BYTES);
    out->seat_mask = get_uint(&at, U64_BYTES);
    bool named = memchr(at, 0, MOTECH_SESSION_NAME_BYTES) != nullptr;
    return out->seat_mask != 0 && named ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Counts the set bits of a mask. */
static uint32_t count_bits(uint64_t mask) {
    uint32_t count = 0;
    for (; mask != 0; mask &= mask - 1) {
        count++;
    }
    return count;
}

/** Gives why a HELLO is refused, checked in the order PACKS, RULES, STARTED, FULL. */
static uint32_t refusal_of(const MoTechSession *session, const Hello *hello) {
    const MoTechMatchRules *rules = &session->config.rules;
    if (!motech_net_digest_equal(hello->pack_digest, rules->pack_digest)) {
        return MOTECH_SESSION_REASON_PACKS;
    }
    if (hello->tier != rules->tier || !motech_tick_rate_equal(hello->rate, rules->tick_rate) ||
        !motech_net_digest_equal(hello->match_digest, session->match_digest)) {
        return MOTECH_SESSION_REASON_RULES;
    }
    if (session->started && rules->tier != MOTECH_SIM_TIER_PREDICT) {
        return MOTECH_SESSION_REASON_STARTED;
    }
    uint32_t taken = count_bits(session->active);
    if (count_bits(hello->seat_mask) > session->max_participants - taken) {
        return MOTECH_SESSION_REASON_FULL;
    }
    return MOTECH_SESSION_REASON_NONE;
}

/** Gives each seat of a new peer the lowest free participant id, in rising seat order. */
static void admit_seats(MoTechSession *session, uint32_t slot, uint64_t seat_mask) {
    uint32_t id = 0;
    for (uint32_t seat = 0; seat < MOTECH_PEER_SEATS_MAX; seat++) {
        if ((seat_mask & (UINT64_C(1) << seat)) == 0) {
            continue;
        }
        while ((session->active & (UINT64_C(1) << id)) != 0) {
            id++;
        }
        MoTechParticipant record = {(MoTechParticipantId)id, MOTECH_CONTROLLER_REMOTE_NET,
                                    (uint8_t)slot, (uint8_t)seat};
        motech_session_apply_record(session, &record, session->next_tick, false);
    }
}

/**
 * Picks the first tick of a joiner. A running match adds the round trip and the wanted lead, so the
 * commands of the joiner arrive in time.
 */
static int join_start_tick(const MoTechSession *session, uint32_t slot, uint64_t *out) {
    *out = session->next_tick;
    if (session->next_tick == 0) {
        return MOTECH_OK;
    }
    const MoTechLink *link = &session->links[slot];
    const MoTechNetApi *api = session->transports[link->transport];
    MoTechNetPeerStats stats = {.table = MOTECH_TABLE_HEADER(MoTechNetPeerStats)};
    int rc = api->peer_stats(api->self, link->net_id, &stats);
    if (rc != MOTECH_OK) {
        return rc;
    }
    double hz = motech_tick_rate_hz(session->config.rules.tick_rate);
    double round_trip = ceil((double)stats.rtt_ms * hz / MS_PER_SECOND);
    *out =
        motech_session_tick_after(*out, motech_session_whole_ticks(round_trip) + JOIN_LEAD_TICKS);
    return MOTECH_OK;
}

/** Sends the WELCOME with every live participant record. */
static int send_welcome(MoTechSession *session, uint32_t slot) {
    uint64_t start_tick = 0;
    int rc = join_start_tick(session, slot, &start_tick);
    if (rc != MOTECH_OK) {
        return rc;
    }
    uint8_t payload[WELCOME_MAX_BYTES];
    uint8_t *at = payload;
    put_uint(&at, MOTECH_WIRE_WELCOME, U8_BYTES);
    put_uint(&at, slot, U8_BYTES);
    for (uint32_t seat = 0; seat < MOTECH_PEER_SEATS_MAX; seat++) {
        put_uint(&at, motech_session_seat_participant(session, slot, seat), U8_BYTES);
    }
    put_uint(&at, session->config.match_seed, U64_BYTES);
    put_uint(&at, start_tick, U64_BYTES);
    put_uint(&at, session->max_participants, U8_BYTES);
    put_uint(&at, session->snapshot_ticks, U8_BYTES);
    put_uint(&at, count_bits(session->active), U8_BYTES);
    for (uint32_t id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        if ((session->active & (UINT64_C(1) << id)) != 0) {
            put_record(&at, &session->records[id]);
        }
    }
    size_t size = (size_t)(at - payload);
    return motech_session_send(session, slot, MOTECH_NET_RELIABLE, payload, size);
}

/** Admits a peer that passed every check: participants, WELCOME and then the baseline. */
static int welcome_peer(MoTechSession *session, uint32_t slot, uint64_t seat_mask) {
    admit_seats(session, slot, seat_mask);
    session->links[slot].state = MOTECH_LINK_LOADING;
    int rc = send_welcome(session, slot);
    if (rc != MOTECH_OK || session->log == nullptr) {
        return rc;
    }
    return motech_world_log_welcome(session->log, slot);
}

int motech_session_on_hello(MoTechSession *session, uint32_t slot, const uint8_t *data,
                            size_t size) {
    if (session->links[slot].state != MOTECH_LINK_GREETING || size < HELLO_HEAD_BYTES) {
        return MOTECH_ERR_FORMAT;
    }
    const uint8_t *at = data + 1;
    uint64_t major = get_uint(&at, U16_BYTES);
    if (major != MOTECH_ABI_MAJOR) {
        motech_session_remove_peer(session, slot, MOTECH_SESSION_REASON_VERSION, 0);
        return MOTECH_OK;
    }
    Hello hello;
    if (size != HELLO_BYTES || read_hello(data, &hello) != MOTECH_OK) {
        return MOTECH_ERR_FORMAT;
    }
    uint32_t reason = refusal_of(session, &hello);
    if (reason != MOTECH_SESSION_REASON_NONE) {
        motech_session_remove_peer(session, slot, reason, 0);
        return MOTECH_OK;
    }
    return welcome_peer(session, slot, hello.seat_mask);
}

/** Reads the head of a WELCOME and checks its ranges against the own tier and the size. */
static int read_welcome(const MoTechSession *session, const uint8_t *data, size_t size,
                        Welcome *out) {
    if (size < WELCOME_HEAD_BYTES) {
        return MOTECH_ERR_FORMAT;
    }
    const uint8_t *at = data + 1;
    out->slot = (uint32_t)get_uint(&at, U8_BYTES);
    at += MOTECH_PEER_SEATS_MAX; /* the records below name the same seats */
    out->match_seed = get_uint(&at, U64_BYTES);
    out->start_tick = get_uint(&at, U64_BYTES);
    out->max_participants = (uint32_t)get_uint(&at, U8_BYTES);
    out->snapshot_ticks = (uint32_t)get_uint(&at, U8_BYTES);
    out->count = (uint32_t)get_uint(&at, U8_BYTES);
    bool predict = session->config.rules.tier == MOTECH_SIM_TIER_PREDICT;
    bool slot_ok = out->slot >= 1 && out->slot <= MOTECH_SESSION_PEERS_MAX;
    bool limit_ok = out->max_participants >= 1 && out->max_participants <= MOTECH_PARTICIPANT_MAX &&
                    out->count <= out->max_participants;
    bool shape_ok = (out->snapshot_ticks != 0) == predict &&
                    size == WELCOME_HEAD_BYTES + (size_t)out->count * RECORD_BYTES;
    return slot_ok && limit_ok && shape_ok ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Checks every record of a WELCOME before any of them is taken. */
static int check_records(const uint8_t *at, const Welcome *welcome) {
    uint64_t seen = 0;
    for (uint32_t i = 0; i < welcome->count; i++) {
        MoTechParticipant record;
        if (!get_record(&at, welcome->max_participants, &record) ||
            (seen & (UINT64_C(1) << record.id)) != 0) {
            return MOTECH_ERR_FORMAT;
        }
        seen |= UINT64_C(1) << record.id;
    }
    return MOTECH_OK;
}

/** Takes the facts and the records of a checked WELCOME. */
static void take_welcome(MoTechSession *session, const uint8_t *at, const Welcome *welcome) {
    session->client.slot = welcome->slot;
    session->client.match_seed = welcome->match_seed;
    session->client.start_tick = welcome->start_tick;
    session->client.welcome_time = session->config.clock(session->config.clock_user);
    session->max_participants = welcome->max_participants;
    session->snapshot_ticks = welcome->snapshot_ticks;
    session->links[0].state = MOTECH_LINK_LOADING;
    if (session->receiver != nullptr) {
        motech_snapshot_anchor(session->receiver, welcome->start_tick);
    }
    for (uint32_t i = 0; i < welcome->count; i++) {
        MoTechParticipant record;
        (void)get_record(&at, welcome->max_participants, &record);
        motech_session_apply_record(session, &record, welcome->start_tick, false);
    }
}

int motech_session_on_welcome(MoTechSession *session, const uint8_t *data, size_t size) {
    Welcome welcome;
    if (session->links[0].state != MOTECH_LINK_GREETING ||
        read_welcome(session, data, size, &welcome) != MOTECH_OK ||
        check_records(data + WELCOME_HEAD_BYTES, &welcome) != MOTECH_OK) {
        return MOTECH_ERR_FORMAT;
    }
    take_welcome(session, data + WELCOME_HEAD_BYTES, &welcome);
    if (session->config.rules.tier != MOTECH_SIM_TIER_PREDICT) {
        motech_session_joined(session);
    }
    return MOTECH_OK;
}

void motech_session_announce(MoTechSession *session, const MoTechParticipant *record, uint64_t tick,
                             bool removed) {
    uint8_t payload[PARTICIPANT_BYTES];
    uint8_t *at = payload;
    put_uint(&at, MOTECH_WIRE_PARTICIPANT, U8_BYTES);
    put_uint(&at, tick, U64_BYTES);
    put_record(&at, record);
    put_uint(&at, removed ? 1u : 0u, U8_BYTES);
    motech_session_broadcast(session, MOTECH_NET_RELIABLE, payload, sizeof(payload));
}

int motech_session_on_participant(MoTechSession *session, const uint8_t *data, size_t size) {
    if (size != PARTICIPANT_BYTES) {
        return MOTECH_ERR_FORMAT;
    }
    const uint8_t *at = data + 1;
    uint64_t tick = get_uint(&at, U64_BYTES);
    MoTechParticipant record;
    bool valid = get_record(&at, session->max_participants, &record);
    uint64_t removed = get_uint(&at, U8_BYTES);
    if (!valid || removed > 1) {
        return MOTECH_ERR_FORMAT;
    }
    motech_session_apply_record(session, &record, tick, removed == 1);
    return MOTECH_OK;
}

int motech_session_on_ready(MoTechSession *session, uint32_t slot, size_t size) {
    if (session->links[slot].state != MOTECH_LINK_LOADING || size != 1) {
        return MOTECH_ERR_FORMAT;
    }
    session->links[slot].state = MOTECH_LINK_READY;
    MoTechSessionEvent event = {.kind = MOTECH_SESSION_EVENT_PEER_JOINED, .peer = slot};
    motech_session_emit(session, &event);
    return MOTECH_OK;
}

int motech_session_send_hash(MoTechSession *session, uint64_t tick, uint64_t hash) {
    if (session == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (session->config.rules.tier == MOTECH_SIM_TIER_PREDICT) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    uint8_t payload[HASH_BYTES];
    uint8_t *at = payload;
    put_uint(&at, MOTECH_WIRE_HASH, U8_BYTES);
    put_uint(&at, tick, U64_BYTES);
    put_uint(&at, hash, U64_BYTES);
    if (session->config.role == MOTECH_NET_HOST) {
        motech_session_broadcast(session, MOTECH_NET_RELIABLE, payload, sizeof(payload));
        return MOTECH_OK;
    }
    if (session->links[0].state != MOTECH_LINK_READY) {
        return MOTECH_ERR_NOT_FOUND;
    }
    return motech_session_send(session, 0, MOTECH_NET_RELIABLE, payload, sizeof(payload));
}

int motech_session_on_hash(MoTechSession *session, uint32_t peer, const uint8_t *data,
                           size_t size) {
    if (size != HASH_BYTES) {
        return MOTECH_ERR_FORMAT;
    }
    const uint8_t *at = data + 1;
    MoTechSessionEvent event = {.kind = MOTECH_SESSION_EVENT_HASH, .peer = peer};
    event.tick = get_uint(&at, U64_BYTES);
    event.hash = get_uint(&at, U64_BYTES);
    motech_session_emit(session, &event);
    return MOTECH_OK;
}

/** Sends one LAN query on a transport that can discover. */
static int send_query(const MoTechSession *session, const MoTechNetApi *api, uint16_t port) {
    uint8_t payload[MOTECH_QUERY_BYTES] = {0};
    uint8_t *at = payload;
    put_uint(&at, MOTECH_WIRE_QUERY, U8_BYTES);
    put_bytes(&at, session->match_digest, MOTECH_SESSION_DIGEST_BYTES);
    put_bytes(&at, session->config.rules.pack_digest, MOTECH_SESSION_DIGEST_BYTES);
    MoTechNetAddress everyone = {.family = MOTECH_NET_FAMILY_LAN, .port = port};
    return api->send_unconnected(api->self, &everyone, payload, sizeof(payload));
}

int motech_session_query_lan(MoTechSession *session, uint16_t port) {
    if (session == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (session->config.role == MOTECH_NET_HOST) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    bool sent = false;
    for (uint32_t i = 0; i < session->config.transport_count; i++) {
        const MoTechNetApi *api = session->transports[i];
        if ((api->capabilities & MOTECH_NET_CAP_DISCOVERY) == 0) {
            continue;
        }
        int rc = send_query(session, api, port);
        if (rc != MOTECH_OK) {
            return rc;
        }
        sent = true;
        session->client.queried = true;
    }
    return sent ? MOTECH_OK : MOTECH_ERR_UNSUPPORTED;
}

/** Tests that a query has its full size and only zeros after the digests. */
static bool query_valid(const uint8_t *data, size_t size) {
    if (data == nullptr || size != MOTECH_QUERY_BYTES || data[0] != MOTECH_WIRE_QUERY) {
        return false;
    }
    for (size_t i = 1 + 2 * MOTECH_SESSION_DIGEST_BYTES; i < size; i++) {
        if (data[i] != 0) {
            return false;
        }
    }
    return true;
}

void motech_session_on_query(MoTechSession *session, uint32_t transport,
                             const MoTechNetEvent *event) {
    const uint8_t *data = event->data;
    if (!query_valid(data, event->size)) {
        return;
    }
    bool same = motech_net_digest_equal(data + 1, session->match_digest) &&
                motech_net_digest_equal(data + 1 + MOTECH_SESSION_DIGEST_BYTES,
                                        session->config.rules.pack_digest);
    uint8_t payload[ANSWER_BYTES];
    uint8_t *at = payload;
    put_uint(&at, MOTECH_WIRE_ANSWER, U8_BYTES);
    put_bytes(&at, session->name, MOTECH_SESSION_NAME_BYTES);
    put_uint(&at, count_bits(session->active), U8_BYTES);
    put_uint(&at, session->max_participants, U8_BYTES);
    put_uint(&at, same ? 1u : 0u, U8_BYTES);
    put_uint(&at, 0, U8_BYTES); /* no transport tells a session about its passphrase */
    const MoTechNetApi *api = session->transports[transport];
    /* A lost answer and a refused one look the same to the asking side. */
    (void)api->send_unconnected(api->self, &event->address, payload, sizeof(payload));
}

/** Tests the counts and flags of an answer, which any machine on the LAN can send. */
static bool host_in_range(const MoTechHostInfo *host) {
    bool sized = host->max_participants >= 1 && host->max_participants <= MOTECH_PARTICIPANT_MAX;
    bool flagged = host->same_rules <= 1 && host->needs_passphrase <= 1;
    return sized && host->participants <= host->max_participants && flagged;
}

void motech_session_on_answer(MoTechSession *session, const MoTechNetEvent *event) {
    const uint8_t *data = event->data;
    bool unsolicited = !session->client.queried || data == nullptr || event->size != ANSWER_BYTES;
    if (unsolicited || data[0] != MOTECH_WIRE_ANSWER ||
        memchr(data + 1, 0, MOTECH_SESSION_NAME_BYTES) == nullptr) {
        return;
    }
    MoTechSessionEvent found = {.kind = MOTECH_SESSION_EVENT_HOST_FOUND};
    const uint8_t *at = data + 1;
    found.host.address = event->address;
    get_bytes(&at, found.host.name, MOTECH_SESSION_NAME_BYTES);
    found.host.participants = (uint32_t)get_uint(&at, U8_BYTES);
    found.host.max_participants = (uint32_t)get_uint(&at, U8_BYTES);
    found.host.same_rules = (uint32_t)get_uint(&at, U8_BYTES);
    found.host.needs_passphrase = (uint32_t)get_uint(&at, U8_BYTES);
    if (host_in_range(&found.host)) {
        motech_session_emit(session, &found);
    }
}

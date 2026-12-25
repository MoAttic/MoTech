#include "relay.h"

#include "handshake.h"

#include <stdlib.h>

/* Attacks a host over real sockets and checks the promises that a friendly peer never tests. */

static const char PASSPHRASE[] = "correct horse";
static const char WRONG[] = "wrong horse";
static const char MARKER[] = "a very visible payload";

static constexpr uint64_t STEP_NS = 2 * NETUDP_NS_PER_MS;
static constexpr uint64_t SECOND_NS = 1000 * NETUDP_NS_PER_MS;

enum { STEPS_MAX = 5000, SETTLE_STEPS = 50, END_CODE = 1234 };

/** One endpoint with what it has seen. */
typedef struct Side {
    MoTechNetUdp *transport;
    MoTechNetApi api;
    MoTechNetPeerId peer;
    uint32_t connects;
    uint32_t disconnects;
    uint32_t reason;
    uint32_t code;
    uint32_t packets;
    uint32_t plain;
    MoTechNetEvent last;
} Side;

/** Opens one endpoint. A null passphrase opens a match for anyone. */
static void side_open(Side *side, uint32_t role, uint32_t options, uint16_t port,
                      const char *passphrase) {
    *side = (Side){0};
    CHECK(motech_netudp_create(&side->transport) == MOTECH_OK);
    CHECK(motech_netudp_api(side->transport, &side->api) == MOTECH_OK);
    MoTechNetConfig config = {
        .table = MOTECH_TABLE_HEADER(MoTechNetConfig),
        .role = role,
        .options = options | (passphrase == nullptr ? MOTECH_NET_OPTION_OPEN_MATCH : 0u),
        .max_peers = 2,
        .port = port,
        .passphrase_size = (uint16_t)(passphrase == nullptr ? 0 : strlen(passphrase)),
        .passphrase = passphrase,
    };
    CHECK(side->api.open(side->api.self, &config) == MOTECH_OK);
}

/** Closes one endpoint. */
static void side_close(Side *side) {
    motech_netudp_destroy(side->transport);
}

/** Takes the waiting events of one endpoint. */
static void side_drain(Side *side) {
    MoTechNetEvent event = {0};
    while (side->api.poll(side->api.self, &event) == 1) {
        side->last = event;
        side->connects += event.kind == MOTECH_NET_EVENT_CONNECT ? 1u : 0u;
        side->packets += event.kind == MOTECH_NET_EVENT_PACKET ? 1u : 0u;
        side->plain += event.kind == MOTECH_NET_EVENT_UNCONNECTED ? 1u : 0u;
        if (event.kind == MOTECH_NET_EVENT_CONNECT) {
            side->peer = event.peer;
        }
        if (event.kind == MOTECH_NET_EVENT_DISCONNECT) {
            side->disconnects++;
            side->reason = event.reason;
            side->code = event.code;
        }
        event = (MoTechNetEvent){0};
    }
}

/** Runs one step of both endpoints and of the relay. */
static void step(Side *host, Side *client, Relay *relay) {
    if (relay != nullptr) {
        relay_pump(relay);
    }
    side_drain(host);
    side_drain(client);
    pause_ns(STEP_NS);
}

/** Runs steps so that late datagrams arrive. */
static void settle(Side *host, Side *client, Relay *relay) {
    for (int i = 0; i < SETTLE_STEPS; i++) {
        step(host, client, relay);
    }
}

/** Joins a client and waits until both sides are up or the join ends. */
static void join(Side *host, Side *client, const MoTechNetAddress *address, Relay *relay) {
    uint32_t before = host->connects;
    CHECK(client->api.connect(client->api.self, address, &client->peer) == MOTECH_OK);
    for (int i = 0; i < STEPS_MAX && client->disconnects == 0 &&
                    (client->connects == 0 || host->connects == before);
         i++) {
        step(host, client, relay);
    }
}

/** The refused datagrams of an endpoint. */
static uint64_t refused(const Side *side) {
    MoTechNetStats stats = {.table = MOTECH_TABLE_HEADER(MoTechNetStats)};
    CHECK(side->api.stats(side->api.self, &stats) == MOTECH_OK);
    return stats.packets_refused;
}

/** The live peers of an endpoint. */
static uint32_t peers(const Side *side) {
    MoTechNetStats stats = {.table = MOTECH_TABLE_HEADER(MoTechNetStats)};
    CHECK(side->api.stats(side->api.self, &stats) == MOTECH_OK);
    return stats.peer_count;
}

/** Sends raw bytes to a host and returns the size of its answer, or 0. */
static size_t probe(const NetudpSocket *raw, Side *host, const MoTechNetAddress *to,
                    NetudpSpan data, uint8_t *answer) {
    CHECK(motech_netudp_socket_send(raw, to, data) == MOTECH_OK);
    size_t size = 0;
    MoTechNetAddress from;
    for (int i = 0; i < SETTLE_STEPS / 2; i++) {
        side_drain(host);
        if (motech_netudp_socket_receive(raw, answer, MOTECH_NET_MAX_PACKET_BYTES, &from, &size) ==
            1) {
            return size;
        }
        pause_ns(STEP_NS);
    }
    return 0;
}

/** Checks that an exchange counts as failed when the client never proves it. */
static void check_abandoned(Side *host) {
    uint32_t before = host->transport->limiter.count;
    uint32_t open = 0;
    for (NetudpPending *p = host->transport->pendings; p != nullptr; p = p->next) {
        open += p->refused ? 0u : 1u;
        p->deadline_ns = 0;
    }
    side_drain(host);
    CHECK(open > 0 && host->transport->pendings == nullptr);
    CHECK(host->transport->limiter.count == before + open);
}

/** Checks that another major ABI version and another wire version are named as such. */
static void check_versions(const NetudpSocket *raw, Side *host, const MoTechNetAddress *to) {
    uint8_t packet[MOTECH_NET_MAX_PACKET_BYTES] = {0};
    uint8_t answer[MOTECH_NET_MAX_PACKET_BYTES];
    for (int i = 0; i < 2; i++) {
        motech_netudp_put_prefix(packet, NETUDP_HELLO);
        packet[1] = (uint8_t)(NETUDP_WIRE_VERSION + i);
        uint32_t major = MOTECH_ABI_MAJOR + (i == 0 ? 1u : 0u);
        motech_netudp_put_u32(packet + NETUDP_WORD_AT, major << 16);
        size_t size = probe(raw, host, to, (NetudpSpan){packet, sizeof(packet)}, answer);
        CHECK(size == NETUDP_REFUSE_BYTES);
        CHECK(motech_netudp_get_u32(answer + NETUDP_WORD_AT) == MOTECH_NET_REASON_VERSION);
    }
}

/** Checks that unknown addresses get no slot and never more bytes than they sent. */
static void test_unknown_address(void) {
    uint16_t port = free_port();
    Side host;
    side_open(&host, MOTECH_NET_HOST, MOTECH_NET_OPTION_IPV4, port, PASSPHRASE);
    MoTechNetAddress to = local_host(MOTECH_NET_FAMILY_IPV4, port);
    NetudpSocket raw = {0};
    CHECK(motech_netudp_socket_open(&raw, MOTECH_NET_FAMILY_IPV4, 0) == MOTECH_OK);
    uint8_t packet[MOTECH_NET_MAX_PACKET_BYTES] = {0};
    uint8_t answer[MOTECH_NET_MAX_PACKET_BYTES];
    motech_netudp_put_prefix(packet, NETUDP_HELLO);
    motech_netudp_put_u32(packet + NETUDP_WORD_AT, MOTECH_ABI_VERSION);
    CHECK(probe(&raw, &host, &to, (NetudpSpan){packet, sizeof(packet) - 1}, answer) == 0);
    CHECK(probe(&raw, &host, &to, (NetudpSpan){packet, NETUDP_BODY_AT}, answer) == 0);
    size_t size = probe(&raw, &host, &to, (NetudpSpan){packet, sizeof(packet)}, answer);
    CHECK(size == NETUDP_CHALLENGE_BYTES && answer[0] == NETUDP_CHALLENGE);
    CHECK(host.transport->pendings == nullptr && host.transport->peers == nullptr);

    /* A share with a forged cookie is dropped and starts no exchange. */
    uint8_t share[NETUDP_SHARE_BYTES] = {0};
    motech_netudp_put_prefix(share, NETUDP_SHARE);
    motech_netudp_put_u32(share + NETUDP_WORD_AT, MOTECH_ABI_VERSION);
    memcpy(share + NETUDP_BODY_AT, answer + NETUDP_BODY_AT, MOTECH_NET_COOKIE_BYTES);
    share[NETUDP_BODY_AT] ^= 1;
    share[NETUDP_SHARE_KEY_AT] = 9;
    CHECK(probe(&raw, &host, &to, (NetudpSpan){share, sizeof(share)}, answer) == 0);
    CHECK(host.transport->pendings == nullptr);
    share[NETUDP_BODY_AT] ^= 1;
    CHECK(probe(&raw, &host, &to, (NetudpSpan){share, sizeof(share)}, answer) ==
          NETUDP_ANSWER_BYTES);
    CHECK(host.transport->pendings != nullptr && peers(&host) == 0);

    /* A low order share is a failed exchange. */
    memset(share + NETUDP_SHARE_KEY_AT, 0, NETUDP_KEY_BYTES);
    share[NETUDP_NONCE_AT] ^= 1;
    size = probe(&raw, &host, &to, (NetudpSpan){share, sizeof(share)}, answer);
    CHECK(size == NETUDP_REFUSE_BYTES &&
          motech_netudp_get_u32(answer + NETUDP_WORD_AT) == MOTECH_NET_REASON_PASSPHRASE);
    CHECK(host.transport->limiter.count == 1);
    check_abandoned(&host);

    check_versions(&raw, &host, &to);
    motech_netudp_socket_close(&raw);
    side_close(&host);
}

/** Sends random bytes of every size and checks that the host stays up. */
static void test_noise(void) {
    enum { DATAGRAMS = 3000 };
    uint16_t port = free_port();
    Side host;
    side_open(&host, MOTECH_NET_HOST, MOTECH_NET_OPTION_IPV4, port, PASSPHRASE);
    MoTechNetAddress to = local_host(MOTECH_NET_FAMILY_IPV4, port);
    NetudpSocket raw = {0};
    CHECK(motech_netudp_socket_open(&raw, MOTECH_NET_FAMILY_IPV4, 0) == MOTECH_OK);
    uint32_t random = 7;
    for (int i = 0; i < DATAGRAMS; i++) {
        uint8_t packet[MOTECH_NET_MAX_PACKET_BYTES + 100];
        for (size_t at = 0; at < sizeof(packet); at++) {
            random = random * 1664525u + 1013904223u;
            packet[at] = (uint8_t)(random >> 24);
        }
        random = random * 1664525u + 1013904223u;
        packet[0] = (uint8_t)(NETUDP_HELLO + i % 10);
        packet[1] = NETUDP_WIRE_VERSION;
        (void)motech_netudp_socket_send(&raw, &to,
                                        (NetudpSpan){packet, (random >> 8) % sizeof(packet)});
        side_drain(&host);
    }
    side_drain(&host);
    CHECK(host.connects == 0 && host.packets == 0);
    CHECK(peers(&host) == 0);
    motech_netudp_socket_close(&raw);
    side_close(&host);
}

/** Checks that a host drops a handshake with reserved bytes or padding and names another ABI. */
static void test_strict_handshake(void) {
    uint16_t port = free_port();
    Side host;
    side_open(&host, MOTECH_NET_HOST, MOTECH_NET_OPTION_IPV4, port, PASSPHRASE);
    MoTechNetAddress to = local_host(MOTECH_NET_FAMILY_IPV4, port);
    NetudpSocket raw = {0};
    CHECK(motech_netudp_socket_open(&raw, MOTECH_NET_FAMILY_IPV4, 0) == MOTECH_OK);
    uint8_t hello[NETUDP_HELLO_BYTES] = {0};
    uint8_t answer[MOTECH_NET_MAX_PACKET_BYTES];
    motech_netudp_put_prefix(hello, NETUDP_HELLO);
    motech_netudp_put_u32(hello + NETUDP_WORD_AT, MOTECH_ABI_VERSION);
    static const size_t zero_at[] = {2, 3, NETUDP_BODY_AT, NETUDP_HELLO_BYTES - 1};
    for (size_t i = 0; i < sizeof(zero_at) / sizeof(zero_at[0]); i++) {
        uint64_t before = refused(&host);
        hello[zero_at[i]] = 1;
        CHECK(probe(&raw, &host, &to, (NetudpSpan){hello, sizeof(hello)}, answer) == 0);
        CHECK(refused(&host) == before + 1);
        hello[zero_at[i]] = 0;
    }
    CHECK(probe(&raw, &host, &to, (NetudpSpan){hello, sizeof(hello)}, answer) ==
          NETUDP_CHALLENGE_BYTES);

    uint8_t share[NETUDP_SHARE_BYTES] = {0};
    motech_netudp_put_prefix(share, NETUDP_SHARE);
    motech_netudp_put_u32(share + NETUDP_WORD_AT, (MOTECH_ABI_MAJOR + 1u) << 16);
    memcpy(share + NETUDP_BODY_AT, answer + NETUDP_BODY_AT, MOTECH_NET_COOKIE_BYTES);
    share[NETUDP_SHARE_KEY_AT] = 9;
    size_t size = probe(&raw, &host, &to, (NetudpSpan){share, sizeof(share)}, answer);
    CHECK(size == NETUDP_REFUSE_BYTES &&
          motech_netudp_get_u32(answer + NETUDP_WORD_AT) == MOTECH_NET_REASON_VERSION);
    CHECK(host.transport->pendings == nullptr);
    motech_netudp_socket_close(&raw);
    side_close(&host);
}

/** Checks that a client refuses a malformed cookie packet and a host with another ABI. */
static void test_strict_client(void) {
    NetudpSocket raw = {0};
    uint16_t port = free_port();
    CHECK(motech_netudp_socket_open(&raw, MOTECH_NET_FAMILY_IPV4, port) == MOTECH_OK);
    Side client;
    side_open(&client, MOTECH_NET_CLIENT, MOTECH_NET_OPTION_IPV4, 0, PASSPHRASE);
    MoTechNetAddress to = local_host(MOTECH_NET_FAMILY_IPV4, port);
    CHECK(client.api.connect(client.api.self, &to, &client.peer) == MOTECH_OK);
    uint8_t packet[MOTECH_NET_MAX_PACKET_BYTES];
    size_t size = 0;
    MoTechNetAddress from = {0};
    for (int i = 0; i < SETTLE_STEPS && size == 0; i++) {
        (void)motech_netudp_socket_receive(&raw, packet, sizeof(packet), &from, &size);
        pause_ns(STEP_NS);
    }
    CHECK(size == NETUDP_HELLO_BYTES);
    motech_netudp_put_prefix(packet, NETUDP_CHALLENGE);
    motech_netudp_put_u32(packet + NETUDP_WORD_AT, (MOTECH_ABI_MAJOR + 1u) << 16);
    uint64_t before = refused(&client);
    CHECK(motech_netudp_socket_send(&raw, &from,
                                    (NetudpSpan){packet, NETUDP_CHALLENGE_BYTES - 1}) == MOTECH_OK);
    for (int i = 0; i < SETTLE_STEPS && refused(&client) == before; i++) {
        side_drain(&client);
        pause_ns(STEP_NS);
    }
    CHECK(refused(&client) == before + 1 && client.disconnects == 0);
    CHECK(motech_netudp_socket_send(&raw, &from, (NetudpSpan){packet, NETUDP_CHALLENGE_BYTES}) ==
          MOTECH_OK);
    for (int i = 0; i < SETTLE_STEPS && client.disconnects == 0; i++) {
        side_drain(&client);
        pause_ns(STEP_NS);
    }
    CHECK(client.disconnects == 1 && client.reason == MOTECH_NET_REASON_VERSION);
    side_close(&client);
    motech_netudp_socket_close(&raw);
}

/** Joins a fresh client, sends frames that no correct peer sends and checks that its peer ends. */
static void check_bad_frames(const NetudpFrame *frames, size_t count) {
    uint16_t port = free_port();
    Side host;
    Side client;
    side_open(&host, MOTECH_NET_HOST, MOTECH_NET_OPTION_IPV4, port, PASSPHRASE);
    side_open(&client, MOTECH_NET_CLIENT, MOTECH_NET_OPTION_IPV4, 0, PASSPHRASE);
    MoTechNetAddress to = local_host(MOTECH_NET_FAMILY_IPV4, port);
    join(&host, &client, &to, nullptr);
    CHECK(host.connects == 1 && client.connects == 1);
    for (size_t i = 0; i < count; i++) {
        CHECK(motech_netudp_send_frame(client.transport, client.transport->peers, &frames[i]) ==
              MOTECH_OK);
    }
    for (int i = 0; i < SETTLE_STEPS && host.disconnects == 0; i++) {
        side_drain(&host);
        pause_ns(STEP_NS);
    }
    CHECK(host.disconnects == 1 && host.reason == MOTECH_NET_REASON_VERSION);
    CHECK(host.packets == 0);
    side_close(&client);
    side_close(&host);
}

/** Checks the frames that only a peer with the passphrase can send. */
static void test_bad_frames(void) {
    static const uint8_t body[4] = {1, 2, 3, 4};
    const NetudpSpan four = {body, sizeof(body)};
    const NetudpFrame flagged_ping = {.kind = NETUDP_FRAME_PING, .flags = 1};
    const NetudpFrame filled_ping = {.kind = NETUDP_FRAME_PING, .body = four};
    const NetudpFrame flagged_payload = {.kind = NETUDP_FRAME_UNRELIABLE, .flags = 1, .body = four};
    const NetudpFrame stray_end[] = {
        {.kind = NETUDP_FRAME_RELIABLE, .value = 0, .body = four},
        {.kind = NETUDP_FRAME_RELIABLE,
         .flags = NETUDP_FLAG_LAST | NETUDP_FLAG_END,
         .value = 1,
         .body = four},
    };
    check_bad_frames(&flagged_ping, 1);
    check_bad_frames(&filled_ping, 1);
    check_bad_frames(&flagged_payload, 1);
    check_bad_frames(stray_end, 2);

    static const uint8_t map[NETUDP_ACK_BYTES];
    const NetudpFrame single[] = {
        {.kind = NETUDP_FRAME_ACK, .body = {map, sizeof(map) - 1}},
        {.kind = NETUDP_FRAME_ACK, .value = 1000, .body = {map, sizeof(map)}},
        {.kind = NETUDP_FRAME_PONG, .body = four},
        {.kind = NETUDP_FRAME_PONG + 1},
        {.kind = UINT8_MAX, .body = four},
        {.kind = NETUDP_FRAME_RELIABLE, .flags = 4, .body = four},
        {.kind = NETUDP_FRAME_RELIABLE, .flags = NETUDP_FLAG_END, .body = four},
        {.kind = NETUDP_FRAME_RELIABLE,
         .flags = NETUDP_FLAG_LAST | NETUDP_FLAG_END,
         .body = {body, sizeof(body) - 1}},
    };
    for (size_t i = 0; i < sizeof(single) / sizeof(single[0]); i++) {
        check_bad_frames(&single[i], 1);
    }

    /* A message that never ends, and one whose chunks add up to more than the limit. */
    static const uint8_t full[MOTECH_NET_MAX_PAYLOAD_BYTES];
    static NetudpFrame chunks[NETUDP_MESSAGE_CHUNKS];
    for (uint32_t i = 0; i < NETUDP_MESSAGE_CHUNKS; i++) {
        chunks[i] =
            (NetudpFrame){.kind = NETUDP_FRAME_RELIABLE, .value = i, .body = {full, sizeof(full)}};
    }
    check_bad_frames(chunks, NETUDP_MESSAGE_CHUNKS);
    chunks[NETUDP_MESSAGE_CHUNKS - 1].flags = NETUDP_FLAG_LAST;
    check_bad_frames(chunks, NETUDP_MESSAGE_CHUNKS);
}

/** Checks the sizes around the largest plain payload, down to an empty datagram. */
static void test_plain_bounds(void) {
    uint16_t port = free_port();
    Side host;
    side_open(&host, MOTECH_NET_HOST, MOTECH_NET_OPTION_IPV4, port, PASSPHRASE);
    MoTechNetAddress to = local_host(MOTECH_NET_FAMILY_IPV4, port);
    NetudpSocket raw = {0};
    CHECK(motech_netudp_socket_open(&raw, MOTECH_NET_FAMILY_IPV4, 0) == MOTECH_OK);
    static uint8_t plain[MOTECH_NET_MAX_PACKET_BYTES + 1];
    motech_netudp_put_prefix(plain, NETUDP_PLAIN);
    const size_t largest = NETUDP_PREFIX_BYTES + MOTECH_NET_MAX_PAYLOAD_BYTES;
    const size_t bad[] = {
        0, 1, NETUDP_PREFIX_BYTES - 1, largest + 1, MOTECH_NET_MAX_PACKET_BYTES, sizeof(plain)};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        uint64_t before = refused(&host);
        CHECK(motech_netudp_socket_send(&raw, &to, (NetudpSpan){plain, bad[i]}) == MOTECH_OK);
        for (int step_at = 0; step_at < SETTLE_STEPS && refused(&host) == before; step_at++) {
            side_drain(&host);
            pause_ns(STEP_NS);
        }
        CHECK(refused(&host) == before + 1 && host.plain == 0);
    }
    CHECK(motech_netudp_socket_send(&raw, &to, (NetudpSpan){plain, largest}) == MOTECH_OK);
    for (int i = 0; i < SETTLE_STEPS && host.plain == 0; i++) {
        side_drain(&host);
        pause_ns(STEP_NS);
    }
    CHECK(host.plain == 1 && host.last.size == MOTECH_NET_MAX_PAYLOAD_BYTES);
    motech_netudp_socket_close(&raw);
    side_close(&host);
}

/** Checks that no join and no plain datagram goes to an address that can never answer. */
static void test_unmatched_targets(void) {
    static const MoTechNetAddress bad[] = {
        {.family = MOTECH_NET_FAMILY_IPV4, .port = 9},
        {.family = MOTECH_NET_FAMILY_IPV4, .port = 9, .bytes = {0, 0, 0, 1}},
        {.family = MOTECH_NET_FAMILY_IPV4, .port = 9, .bytes = {224, 0, 0, 1}},
        {.family = MOTECH_NET_FAMILY_IPV4, .port = 9, .bytes = {239, 255, 255, 255}},
        {.family = MOTECH_NET_FAMILY_IPV4, .port = 9, .bytes = {255, 255, 255, 255}},
        {.family = MOTECH_NET_FAMILY_IPV6, .port = 9},
        {.family = MOTECH_NET_FAMILY_IPV6, .port = 9, .bytes = {0xFF, 0x02, [15] = 1}},
        {.family = MOTECH_NET_FAMILY_IPV6,
         .port = 9,
         .bytes = {[10] = 0xFF, [11] = 0xFF, [12] = 127, [15] = 1}},
    };
    Side client;
    side_open(&client, MOTECH_NET_CLIENT, MOTECH_NET_OPTION_IPV4 | MOTECH_NET_OPTION_IPV6, 0,
              PASSPHRASE);
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        MoTechNetPeerId peer = 0;
        CHECK(client.api.connect(client.api.self, &bad[i], &peer) == MOTECH_ERR_INVALID);
        CHECK(client.api.send_unconnected(client.api.self, &bad[i], MARKER, 1) ==
              MOTECH_ERR_INVALID);
    }
    MoTechNetAddress v4 = local_host(MOTECH_NET_FAMILY_IPV4, 9);
    MoTechNetAddress v6 = local_host(MOTECH_NET_FAMILY_IPV6, 9);
    CHECK(client.api.send_unconnected(client.api.self, &v4, MARKER, 1) == MOTECH_OK);
    CHECK(client.api.send_unconnected(client.api.self, &v6, MARKER, 1) == MOTECH_OK);
    side_close(&client);
}

/** Checks that an open that finds its port taken leaves a closed transport that opens later. */
static void test_busy_port(void) {
    uint16_t port = free_port();
    NetudpSocket taken = {0};
    CHECK(motech_netudp_socket_open(&taken, MOTECH_NET_FAMILY_IPV6, port) == MOTECH_OK);
    MoTechNetUdp *transport = nullptr;
    MoTechNetApi api;
    CHECK(motech_netudp_create(&transport) == MOTECH_OK);
    CHECK(motech_netudp_api(transport, &api) == MOTECH_OK);
    const MoTechNetConfig config = {
        .table = MOTECH_TABLE_HEADER(MoTechNetConfig),
        .role = MOTECH_NET_HOST,
        .options = MOTECH_NET_OPTION_IPV4 | MOTECH_NET_OPTION_IPV6 | MOTECH_NET_OPTION_OPEN_MATCH,
        .max_peers = 1,
        .port = port,
    };
    CHECK(api.open(api.self, &config) == MOTECH_ERR_IO);
    MoTechNetAddress bound = {0};
    CHECK(api.local_address(api.self, MOTECH_NET_FAMILY_IPV4, &bound) == MOTECH_ERR_NOT_FOUND);
    motech_netudp_socket_close(&taken);
    CHECK(api.open(api.self, &config) == MOTECH_OK); /* the IPv4 port was given back */
    api.close(api.self);
    api.close(api.self);
    MoTechNetEvent event = {0};
    CHECK(api.poll(api.self, &event) == 0);
    motech_netudp_destroy(transport);
}

/** A live peer without sockets that takes sealed datagrams at chosen times. */
typedef struct Fed {
    MoTechNetUdp *net;
    NetudpPeer *peer;
    uint64_t counter;
} Fed;

/** Seals a frame as the other side would and hands it over at a time. */
static int feed(Fed *fed, const NetudpFrame *frame, uint64_t now_ns) {
    enum { RECEIVER_AT = 4, VALUE_AT = 4 };
    uint8_t packet[MOTECH_NET_MAX_PACKET_BYTES] = {0};
    size_t size = MOTECH_NET_OVERHEAD_BYTES + frame->body.size;
    motech_netudp_put_prefix(packet, NETUDP_SEALED);
    motech_netudp_put_u32(packet + RECEIVER_AT, fed->peer->id);
    motech_netudp_put_u64(packet + NETUDP_COUNTER_AT, fed->counter++);
    uint8_t *text = packet + NETUDP_HEADER_BYTES;
    text[0] = frame->kind;
    motech_netudp_put_u32(text + VALUE_AT, frame->value);
    if (frame->body.size > 0) {
        memcpy(text + NETUDP_FRAME_BYTES, frame->body.data, frame->body.size);
    }
    motech_netudp_seal(fed->peer->receive_key, packet, size);
    NetudpDatagram datagram = {
        .bytes = packet, .size = size, .from = fed->peer->address, .now_ns = now_ns};
    MoTechNetEvent event = {0};
    return motech_netudp_peer_receive(fed->net, &datagram, &event);
}

/** Checks jitter and round trip while the 32 bit microsecond times wrap, hours apart. */
static void test_long_clock(uint64_t hz) {
    static constexpr uint64_t WRAP_NS = (1ull << 32) * 1000;
    static constexpr uint64_t LATENCY_NS = 5 * NETUDP_NS_PER_MS;
    enum { WRAPS = 3, PONG_BYTES = 16 };
    Fed fed = {0};
    CHECK(motech_netudp_create(&fed.net) == MOTECH_OK);
    MoTechNetAddress from = local_host(MOTECH_NET_FAMILY_IPV4, 9);
    fed.peer = motech_netudp_peer_add(fed.net, 1, &from);
    CHECK(fed.peer != nullptr);
    if (fed.peer == nullptr) {
        motech_netudp_destroy(fed.net);
        return;
    }
    fed.peer->state = NETUDP_UP;
    uint32_t lost = 0;
    for (uint64_t wrap = 1; wrap <= WRAPS; wrap++) {
        for (uint64_t tick = 0; tick < 2 * hz; tick++) {
            uint64_t sent = wrap * WRAP_NS - SECOND_NS + tick * SECOND_NS / hz;
            NetudpFrame frame = {.kind = NETUDP_FRAME_SEQUENCED, .value = (uint32_t)(sent / 1000)};
            lost += feed(&fed, &frame, sent + LATENCY_NS) == 1 ? 0u : 1u;
        }
        uint8_t body[PONG_BYTES];
        motech_netudp_put_u64(body, wrap * 100);
        motech_netudp_put_u64(body + sizeof(uint64_t), wrap * 100);
        NetudpFrame pong = {
            .kind = NETUDP_FRAME_PONG,
            .value = (uint32_t)((wrap * WRAP_NS - LATENCY_NS) / 1000),
            .body = {body, sizeof(body)},
        };
        CHECK(feed(&fed, &pong, wrap * WRAP_NS + LATENCY_NS) == 0);
    }
    const NetudpQuality *quality = &fed.peer->quality;
    CHECK(lost == 0 && quality->jitter_us <= 1.0);
    CHECK(quality->has_rtt && quality->rtt_ns > 9999000.0 && quality->rtt_ns < 10001000.0);
    CHECK(quality->loss <= 0.0);

    /* A time before the last datagram is no silence. The far end of the clock is. */
    motech_netudp_peers_service(fed.net, 0, true);
    CHECK(motech_netudp_peers_up(fed.net) == 1);
    motech_netudp_peers_service(fed.net, UINT64_MAX, true);
    CHECK(motech_netudp_peers_up(fed.net) == 0);
    motech_netudp_destroy(fed.net);
}

/** Checks that a flood of plain datagrams can neither hold a poll loop nor stop the timers. */
static void test_plain_flood(void) {
    uint16_t port = free_port();
    Side host;
    side_open(&host, MOTECH_NET_HOST, MOTECH_NET_OPTION_IPV4, port, PASSPHRASE);
    MoTechNetAddress to = local_host(MOTECH_NET_FAMILY_IPV4, port);
    NetudpSocket raw = {0};
    CHECK(motech_netudp_socket_open(&raw, MOTECH_NET_FAMILY_IPV4, 0) == MOTECH_OK);
    uint8_t plain[NETUDP_PREFIX_BYTES];
    motech_netudp_put_prefix(plain, NETUDP_PLAIN);
    uint32_t run = 0;
    uint32_t longest = 0;
    uint32_t pauses = 0;
    for (uint32_t i = 0; i < 3 * NETUDP_DATAGRAMS_PER_DRAIN; i++) {
        CHECK(motech_netudp_socket_send(&raw, &to, (NetudpSpan){plain, sizeof(plain)}) ==
              MOTECH_OK);
        MoTechNetEvent event = {0};
        bool taken = host.api.poll(host.api.self, &event) == 1;
        run = taken ? run + 1 : 0;
        longest = run > longest ? run : longest;
        pauses += taken ? 0u : 1u;
    }
    CHECK(longest <= NETUDP_DATAGRAMS_PER_DRAIN);
    CHECK(pauses >= 2);
    motech_netudp_socket_close(&raw);
    side_close(&host);
}

/** Sends a copy of a packet with each byte changed and checks that the host takes none. */
static void send_changed(const Relay *relay, Side *host, const RelayCopy *original) {
    uint64_t before = refused(host);
    for (size_t i = 0; i < original->size; i++) {
        RelayCopy changed = *original;
        changed.bytes[i] ^= 0x10;
        relay_send(relay, true, &changed);
    }
    for (int i = 0; i < SETTLE_STEPS / 2; i++) {
        side_drain(host);
        pause_ns(STEP_NS);
    }
    CHECK(host->packets == 0 && host->disconnects == 0);
    CHECK(refused(host) > before);
}

/** True when a packet shows the marker text. */
static bool shows_marker(const RelayCopy *copy) {
    for (size_t i = 0; i + sizeof(MARKER) <= copy->size; i++) {
        if (memcmp(copy->bytes + i, MARKER, sizeof(MARKER)) == 0) {
            return true;
        }
    }
    return false;
}

/** Checks that the silence of a client that vanished ends its peer. */
static void check_silence(Side *host) {
    side_drain(host);
    CHECK(host->disconnects == 0);
    host->transport->peers->last_receive_ns -= NETUDP_TIMEOUT_NS;
    side_drain(host);
    CHECK(host->disconnects == 1 && host->reason == MOTECH_NET_REASON_TIMEOUT);
    CHECK(peers(host) == 0);
}

/** Checks replay, changed bytes and secrecy with captured packets of a live peer. */
static void test_captured(void) {
    static Relay relay;
    uint16_t port = free_port();
    Side host;
    Side client;
    side_open(&host, MOTECH_NET_HOST, MOTECH_NET_OPTION_IPV4, port, PASSPHRASE);
    side_open(&client, MOTECH_NET_CLIENT, MOTECH_NET_OPTION_IPV4, 0, PASSPHRASE);
    MoTechNetAddress to = local_host(MOTECH_NET_FAMILY_IPV4, relay_open(&relay, port));
    join(&host, &client, &to, &relay);
    CHECK(host.connects == 1 && client.connects == 1);

    relay_pump(&relay); /* passes on what the client sent before */
    relay.capture = true;
    uint32_t sent = relay.history_count;
    CHECK(client.api.send(client.api.self, client.peer, MOTECH_NET_UNRELIABLE, MARKER,
                          sizeof(MARKER)) == MOTECH_OK);
    relay_pump(&relay);
    CHECK(relay.history_count == sent + 1 && sent < RELAY_HISTORY);
    RelayCopy original = relay.history[sent % RELAY_HISTORY];
    CHECK(original.size == sizeof(MARKER) + MOTECH_NET_OVERHEAD_BYTES);
    CHECK(original.bytes[0] == NETUDP_SEALED);
    CHECK(!shows_marker(&original));
    send_changed(&relay, &host, &original);

    relay_send(&relay, true, &original);
    relay_send(&relay, true, &original);
    relay.capture = false;
    settle(&host, &client, &relay);
    CHECK(host.packets == 1 && host.disconnects == 0);

    /* Every packet that the client ever sent arrives a second time. */
    uint32_t count = relay.history_count < RELAY_HISTORY ? relay.history_count : RELAY_HISTORY;
    for (uint32_t i = 0; i < count; i++) {
        relay_send(&relay, true, &relay.history[i]);
    }
    settle(&host, &client, &relay);
    CHECK(host.packets == 1 && host.connects == 1 && host.disconnects == 0);
    CHECK(peers(&host) == 1);

    side_close(&client);
    check_silence(&host);
    side_close(&host);
    relay_close(&relay);
}

/** Checks that five wrong guesses lock an address, even for the right passphrase. */
static void test_limited(void) {
    uint16_t port = free_port();
    Side host;
    side_open(&host, MOTECH_NET_HOST, MOTECH_NET_OPTION_IPV4, port, PASSPHRASE);
    MoTechNetAddress to = local_host(MOTECH_NET_FAMILY_IPV4, port);
    for (int i = 0; i <= NETUDP_LIMIT_ADDRESS; i++) {
        Side client;
        bool last = i == NETUDP_LIMIT_ADDRESS;
        side_open(&client, MOTECH_NET_CLIENT, MOTECH_NET_OPTION_IPV4, 0, last ? PASSPHRASE : WRONG);
        join(&host, &client, &to, nullptr);
        CHECK(client.connects == 0 && client.disconnects == 1);
        CHECK(client.reason == (last ? (uint32_t)MOTECH_NET_REASON_LIMITED
                                     : (uint32_t)MOTECH_NET_REASON_PASSPHRASE));
        side_close(&client);
    }
    CHECK(host.connects == 0);
    side_close(&host);
}

/** Checks that queued messages arrive before the end of their peer. */
static void check_last_words(Side *host, Side *client, Side *other) {
    enum { MESSAGE_BYTES = 5000, MESSAGES = 40 };
    static uint8_t message[MESSAGE_BYTES];
    for (int i = 0; i < MESSAGES; i++) {
        CHECK(client->api.send(client->api.self, client->peer, MOTECH_NET_RELIABLE, message,
                               sizeof(message)) == MOTECH_OK);
    }
    CHECK(client->api.disconnect(client->api.self, client->peer, END_CODE) == MOTECH_OK);
    for (int i = 0; i < STEPS_MAX && host->disconnects == 0; i++) {
        step(host, client, nullptr);
        side_drain(other);
    }
    CHECK(host->packets == MESSAGES);
    CHECK(host->reason == MOTECH_NET_REASON_REMOTE && host->code == END_CODE);
    CHECK(client->reason == MOTECH_NET_REASON_LOCAL && client->code == END_CODE);
}

/** Checks that both sockets of a host report its port. */
static void check_bound(const Side *host, uint16_t port) {
    MoTechNetAddress bound = {0};
    CHECK(host->api.local_address(host->api.self, MOTECH_NET_FAMILY_IPV4, &bound) == MOTECH_OK);
    CHECK(bound.port == port);
    CHECK(host->api.local_address(host->api.self, MOTECH_NET_FAMILY_IPV6, &bound) == MOTECH_OK);
    CHECK(bound.port == port);
}

/** Checks both families at once on one host, the peer limit and an end with queued messages. */
static void test_dual_and_full(void) {
    uint16_t port = free_port();
    Side host;
    Side first;
    Side second;
    Side third;
    side_open(&host, MOTECH_NET_HOST, MOTECH_NET_OPTION_IPV4 | MOTECH_NET_OPTION_IPV6, port,
              nullptr);
    side_open(&first, MOTECH_NET_CLIENT, MOTECH_NET_OPTION_IPV4, 0, nullptr);
    side_open(&second, MOTECH_NET_CLIENT, MOTECH_NET_OPTION_IPV6, 0, nullptr);
    side_open(&third, MOTECH_NET_CLIENT, MOTECH_NET_OPTION_IPV4, 0, nullptr);
    MoTechNetAddress v4 = local_host(MOTECH_NET_FAMILY_IPV4, port);
    MoTechNetAddress v6 = local_host(MOTECH_NET_FAMILY_IPV6, port);
    check_bound(&host, port);
    MoTechNetPeerId none = 0;
    CHECK(first.api.connect(first.api.self, &v6, &none) == MOTECH_ERR_INVALID);
    join(&host, &first, &v4, nullptr);
    CHECK(first.connects == 1 && host.last.address.family == MOTECH_NET_FAMILY_IPV4);
    join(&host, &second, &v6, nullptr);
    CHECK(second.connects == 1 && host.connects == 2 && peers(&host) == 2);
    CHECK(host.last.address.family == MOTECH_NET_FAMILY_IPV6);
    join(&host, &third, &v4, nullptr);
    CHECK(third.connects == 0 && third.reason == MOTECH_NET_REASON_FULL);
    check_last_words(&host, &second, &first);
    side_close(&third);
    side_close(&second);
    side_close(&first);
    side_close(&host);
}

/** Fills or checks the bytes of one numbered message. */
static bool bulk_bytes(uint8_t *bytes, size_t size, uint32_t number, bool check) {
    uint32_t random = number + 1;
    for (size_t i = 0; i < size; i++) {
        random = random * 1664525u + 1013904223u;
        uint8_t value = (uint8_t)(random >> 24);
        if (check && bytes[i] != value) {
            return false;
        }
        bytes[i] = value;
    }
    return true;
}

/** Moves the largest late join baseline through a link with faults and checks every byte. */
static void test_bulk(void) {
    enum { MESSAGE_BYTES = 60000, MESSAGES = 70 };
    static uint8_t message[MESSAGE_BYTES];
    static Relay relay = {.loss = 2, .repeat = 2, .reorder = 5};
    uint16_t port = free_port();
    Side host;
    Side client;
    side_open(&host, MOTECH_NET_HOST, MOTECH_NET_OPTION_IPV4, port, PASSPHRASE);
    side_open(&client, MOTECH_NET_CLIENT, MOTECH_NET_OPTION_IPV4, 0, PASSPHRASE);
    MoTechNetAddress to = local_host(MOTECH_NET_FAMILY_IPV4, relay_open(&relay, port));
    join(&host, &client, &to, &relay);
    CHECK(host.connects == 1 && client.connects == 1);
    for (uint32_t i = 0; i < MESSAGES; i++) {
        (void)bulk_bytes(message, sizeof(message), i, false);
        CHECK(host.api.send(host.api.self, host.peer, MOTECH_NET_RELIABLE, message,
                            sizeof(message)) == MOTECH_OK);
    }
    uint64_t start = motech_netudp_clock_ns(nullptr);
    uint32_t arrived = 0;
    uint32_t wrong = 0;
    for (int i = 0; i < STEPS_MAX && arrived < MESSAGES && client.disconnects == 0; i++) {
        relay_pump(&relay);
        side_drain(&host);
        relay_pump(&relay);
        MoTechNetEvent event = {0};
        while (client.api.poll(client.api.self, &event) == 1) {
            if (event.kind == MOTECH_NET_EVENT_PACKET) {
                memcpy(message, event.data,
                       event.size < MESSAGE_BYTES ? event.size : MESSAGE_BYTES);
                bool same = event.size == MESSAGE_BYTES &&
                            bulk_bytes(message, sizeof(message), arrived, true);
                wrong += same ? 0u : 1u;
                arrived++;
            }
        }
        pause_ns(STEP_NS);
    }
    CHECK(arrived == MESSAGES && wrong == 0);
    (void)printf(
        "bulk: %u messages in %llu ms\n", arrived,
        (unsigned long long)((motech_netudp_clock_ns(nullptr) - start) / NETUDP_NS_PER_MS));
    side_close(&client);
    side_close(&host);
    relay_close(&relay);
}

/** Checks that an open host refuses a client with a passphrase. */
static void test_open_match(void) {
    uint16_t port = free_port();
    Side host;
    Side client;
    side_open(&host, MOTECH_NET_HOST, MOTECH_NET_OPTION_IPV6, port, nullptr);
    side_open(&client, MOTECH_NET_CLIENT, MOTECH_NET_OPTION_IPV6, 0, PASSPHRASE);
    MoTechNetAddress to = local_host(MOTECH_NET_FAMILY_IPV6, port);
    join(&host, &client, &to, nullptr);
    CHECK(client.connects == 0 && client.reason == MOTECH_NET_REASON_PASSPHRASE);
    side_close(&client);
    side_close(&host);
}

/** Checks a plain datagram to the LAN. A machine without a link reports that as an error. */
static void test_lan(void) {
    uint16_t port = free_port();
    Side host;
    Side client;
    side_open(&host, MOTECH_NET_HOST, MOTECH_NET_OPTION_IPV4 | MOTECH_NET_OPTION_IPV6, port,
              PASSPHRASE);
    side_open(&client, MOTECH_NET_CLIENT, MOTECH_NET_OPTION_IPV4 | MOTECH_NET_OPTION_IPV6, 0,
              PASSPHRASE);
    MoTechNetAddress lan = {.family = MOTECH_NET_FAMILY_LAN, .port = port};
    int rc = client.api.send_unconnected(client.api.self, &lan, MARKER, sizeof(MARKER));
    if (rc == MOTECH_ERR_NOT_FOUND) {
        (void)printf("lan: skipped, this machine has no link\n");
    } else {
        CHECK(rc == MOTECH_OK);
        settle(&host, &client, nullptr);
        CHECK(host.plain > 0);
        (void)printf("lan: %u copies arrived\n", host.plain);
    }
    side_close(&client);
    side_close(&host);
}

/** Checks that a close leaves no secret in the transport. */
static void test_wiped(void) {
    Side side;
    side_open(&side, MOTECH_NET_HOST, MOTECH_NET_OPTION_IPV4, free_port(), PASSPHRASE);
    CHECK(memcmp(side.transport->passphrase, PASSPHRASE, strlen(PASSPHRASE)) == 0);
    side.api.close(side.api.self);
    static const uint8_t zeros[MOTECH_NET_PASSPHRASE_MAX_BYTES];
    CHECK(memcmp(side.transport->passphrase, zeros, sizeof(zeros)) == 0);
    CHECK(memcmp(side.transport->cookie_secret, zeros, MOTECH_NET_COOKIE_SECRET_BYTES) == 0);
    side_close(&side);
}

/** Checks that another ABI, short tables, missing arguments and odd addresses are refused. */
static void test_refusals(void) {
    MoTechNetUdp *transport = nullptr;
    MoTechNetApi api;
    CHECK(motech_netudp_create(nullptr) == MOTECH_ERR_INVALID);
    CHECK(motech_netudp_create(&transport) == MOTECH_OK);
    CHECK(motech_netudp_api(nullptr, &api) == MOTECH_ERR_INVALID);
    CHECK(motech_netudp_api(transport, nullptr) == MOTECH_ERR_INVALID);
    CHECK(motech_netudp_api(transport, &api) == MOTECH_OK);
    MoTechNetConfig config = {
        .table = MOTECH_TABLE_HEADER(MoTechNetConfig),
        .role = MOTECH_NET_CLIENT,
        .options = MOTECH_NET_OPTION_IPV4 | MOTECH_NET_OPTION_OPEN_MATCH,
        .max_peers = 1,
    };
    MoTechNetConfig bad = config;
    bad.table.abi_version = (MOTECH_ABI_MAJOR + 1u) << 16;
    CHECK(api.open(api.self, &bad) == MOTECH_ERR_VERSION);
    bad = config;
    bad.table.struct_size = sizeof(MoTechTableHeader);
    CHECK(api.open(api.self, &bad) == MOTECH_ERR_CONTRACT);
    CHECK(api.open(api.self, nullptr) == MOTECH_ERR_INVALID);
    CHECK(api.open(api.self, &config) == MOTECH_OK);

    MoTechNetStats stats = {.table = {sizeof(MoTechTableHeader), MOTECH_ABI_VERSION}};
    CHECK(api.stats(api.self, &stats) == MOTECH_ERR_CONTRACT);
    CHECK(api.stats(api.self, nullptr) == MOTECH_ERR_INVALID);
    CHECK(api.poll(api.self, nullptr) == MOTECH_ERR_INVALID);
    CHECK(api.local_address(api.self, MOTECH_NET_FAMILY_IPV4, nullptr) == MOTECH_ERR_INVALID);
    CHECK(api.send(api.self, 7, MOTECH_NET_UNRELIABLE, MARKER, 1) == MOTECH_ERR_NOT_FOUND);
    MoTechNetPeerId peer = 0;
    CHECK(api.connect(api.self, nullptr, &peer) == MOTECH_ERR_INVALID);
    MoTechNetAddress odd = local_host(MOTECH_NET_FAMILY_IPV4, 9);
    odd.scope = 1;
    CHECK(api.connect(api.self, &odd, &peer) == MOTECH_ERR_INVALID);
    odd.scope = 0;
    odd.bytes[15] = 1;
    CHECK(api.connect(api.self, &odd, &peer) == MOTECH_ERR_INVALID);
    odd.bytes[15] = 0;
    odd.reserved = 1;
    CHECK(api.connect(api.self, &odd, &peer) == MOTECH_ERR_INVALID);
    CHECK(api.send_unconnected(api.self, &odd, MARKER, 1) == MOTECH_ERR_INVALID);
    motech_netudp_destroy(transport);
}

/** Sends one numbered payload a tick at a rate and checks that each arrives in order. */
static void test_tick_rate(uint64_t ticks_per_second, uint32_t ticks) {
    const MoTechTickRate rate = {ticks_per_second, MOTECH_NS_PER_SECOND};
    uint16_t port = free_port();
    Side host;
    Side client;
    side_open(&host, MOTECH_NET_HOST, MOTECH_NET_OPTION_IPV4, port, PASSPHRASE);
    side_open(&client, MOTECH_NET_CLIENT, MOTECH_NET_OPTION_IPV4, 0, PASSPHRASE);
    MoTechNetAddress to = local_host(MOTECH_NET_FAMILY_IPV4, port);
    join(&host, &client, &to, nullptr);
    CHECK(host.connects == 1 && client.connects == 1);
    uint64_t start = motech_netudp_clock_ns(nullptr);
    uint32_t next = 0;
    uint32_t wrong = 0;
    for (uint32_t tick = 0; tick < ticks || (next < ticks && tick < ticks + STEPS_MAX); tick++) {
        if (tick < ticks) {
            CHECK(client.api.send(client.api.self, client.peer, MOTECH_NET_SEQUENCED, &tick,
                                  sizeof(tick)) == MOTECH_OK);
        }
        uint64_t due = start + motech_tick_rate_time_ns(rate, tick + 1);
        uint64_t now = motech_netudp_clock_ns(nullptr);
        pause_ns(due > now ? due - now : 0);
        MoTechNetEvent event = {0};
        while (host.api.poll(host.api.self, &event) == 1) {
            if (event.kind == MOTECH_NET_EVENT_PACKET) {
                uint32_t number = 0;
                wrong += event.size == sizeof(number) ? 0u : 1u;
                memcpy(&number, event.data, sizeof(number));
                wrong += number == next ? 0u : 1u;
                next = number + 1;
            }
        }
        side_drain(&client);
    }
    CHECK(next == ticks && wrong == 0);
    CHECK(client.disconnects == 0);
    side_close(&client);
    side_close(&host);
}

int main(void) {
    test_refusals();
    test_unmatched_targets();
    test_busy_port();
    test_plain_bounds();
    test_long_clock(37);
    test_long_clock(984);
    test_tick_rate(37, 12);
    test_tick_rate(984, 200);
    test_unknown_address();
    test_noise();
    test_plain_flood();
    test_strict_handshake();
    test_strict_client();
    test_bad_frames();
    test_captured();
    test_limited();
    test_dual_and_full();
    test_bulk();
    test_open_match();
    test_lan();
    test_wiped();
    return finish("test_hostile");
}

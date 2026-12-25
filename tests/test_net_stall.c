#include "check.h"
#include "motech/net.h"
#include "weird.h"

/*
 * A link so bad that some reliable message never passes. No later message may overtake that gap,
 * and later sends must not put off the timeout.
 */

constexpr uint16_t PORT = 4000;
constexpr uint64_t MS = 1000000;
/* One way latency of a second leaves ten tries for a chunk, so 0.6 percent of them never pass. */
constexpr uint32_t LATENCY_US = 1000000;
constexpr uint32_t LOSS_PER_10000 = 6000;
constexpr uint32_t TICK_SENDS = 600;
constexpr uint32_t SLOW_STEPS = 600;
constexpr uint32_t SENDS_PER_STEP = 3;
constexpr uint64_t SLOW_STEP_NS = 100 * MS;
/* The longest quiet from the last delivery to the timeout, whatever is still being sent. */
constexpr uint64_t QUIET_MOST_NS = 40000 * MS;

/* A client that sends numbered messages and a host that reads them. */
typedef struct Link {
    MoTechNetLoopback *network;
    MoTechNetApi host;
    MoTechNetApi client;
    MoTechNetPeerId peer;
    uint32_t sent;
    uint32_t received;
    bool connected;
    bool timed_out;
    uint64_t now_ns;
    uint64_t heard_ns;   /* when the host last got a message */
    uint64_t dropped_ns; /* when the client gave the peer up */
} Link;

static void drain(Link *link) {
    MoTechNetEvent event = {0};
    while (link->host.poll(link->host.self, &event) == 1) {
        if (event.kind == MOTECH_NET_EVENT_PACKET) {
            uint32_t number = 0;
            CHECK_EQ(event.size, sizeof(number));
            memcpy(&number, event.data, sizeof(number));
            CHECK_EQ(number, link->received);
            link->received++;
            link->heard_ns = link->now_ns;
        }
    }
    while (link->client.poll(link->client.self, &event) == 1) {
        link->connected = link->connected || event.kind == MOTECH_NET_EVENT_CONNECT;
        if (!link->timed_out && event.kind == MOTECH_NET_EVENT_DISCONNECT &&
            event.reason == MOTECH_NET_REASON_TIMEOUT) {
            link->timed_out = true;
            link->dropped_ns = link->now_ns;
        }
    }
}

static void step(Link *link, uint64_t elapsed_ns) {
    motech_net_loopback_advance(link->network, elapsed_ns);
    link->now_ns += elapsed_ns;
    drain(link);
}

/* Sends the next number. A peer that already ended takes nothing. */
static void send_next(Link *link) {
    const uint32_t number = link->sent;
    if (link->client.send(link->client.self, link->peer, MOTECH_NET_RELIABLE, &number,
                          sizeof(number)) == MOTECH_OK) {
        link->sent++;
    }
}

static void link_open(Link *link) {
    MoTechNetLoopbackConfig config = {.table = MOTECH_TABLE_HEADER(MoTechNetLoopbackConfig),
                                      .seed = 7,
                                      .latency_us = LATENCY_US,
                                      .loss_per_10000 = LOSS_PER_10000,
                                      .endpoint_count = 2};
    CHECK_EQ(motech_net_loopback_create(&config, &link->network), MOTECH_OK);
    CHECK_EQ(motech_net_loopback_api(link->network, 0, &link->host), MOTECH_OK);
    CHECK_EQ(motech_net_loopback_api(link->network, 1, &link->client), MOTECH_OK);
    MoTechNetConfig open = {.table = MOTECH_TABLE_HEADER(MoTechNetConfig),
                            .role = MOTECH_NET_HOST,
                            .max_peers = 1,
                            .port = PORT};
    CHECK_EQ(link->host.open(link->host.self, &open), MOTECH_OK);
    open.role = MOTECH_NET_CLIENT;
    open.port = 0;
    CHECK_EQ(link->client.open(link->client.self, &open), MOTECH_OK);
    const MoTechNetAddress address = {.family = MOTECH_NET_FAMILY_LOOPBACK, .port = PORT};
    CHECK_EQ(link->client.connect(link->client.self, &address, &link->peer), MOTECH_OK);
    for (uint32_t i = 0; i < SLOW_STEPS && !link->connected; i++) {
        step(link, SLOW_STEP_NS);
    }
    CHECK(link->connected);
}

/* Sends one message each tick, then a few each 100 ms until the peer is given up. */
static void check_gap(uint64_t hz) {
    Link link = {0};
    link_open(&link);
    const MoTechTickRate rate = {hz, MOTECH_NS_PER_SECOND};
    for (uint32_t tick = 0; tick < TICK_SENDS; tick++) {
        send_next(&link);
        step(&link,
             motech_tick_rate_time_ns(rate, tick + 1u) - motech_tick_rate_time_ns(rate, tick));
    }
    for (uint32_t i = 0; i < SLOW_STEPS && !link.timed_out; i++) {
        for (uint32_t n = 0; n < SENDS_PER_STEP; n++) {
            send_next(&link);
        }
        step(&link, SLOW_STEP_NS);
    }
    CHECK(link.timed_out);
    CHECK(link.received > 0u);
    CHECK(link.received < link.sent);
    CHECK(link.dropped_ns - link.heard_ns <= QUIET_MOST_NS);
    /* nothing overtakes the gap afterwards either */
    const uint32_t received = link.received;
    for (uint32_t i = 0; i < SLOW_STEPS; i++) {
        send_next(&link);
        step(&link, SLOW_STEP_NS);
    }
    CHECK_EQ(link.received, received);
    motech_net_loopback_destroy(link.network);
}

int main(void) {
    test_begin();
    check_gap(1);
    check_gap((uint64_t)WEIRD_HZ_LOW);
    check_gap((uint64_t)WEIRD_HZ_HIGH);
    return test_finish();
}

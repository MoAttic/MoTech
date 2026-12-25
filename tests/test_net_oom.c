#include "check.h"
#include "motech/net.h"
#include "weird.h"

#include <stdlib.h>

/*
 * A receiver without memory for one reliable message. Nothing sent after that message, not even a
 * goodbye, may reach the application, and the peer ends by timeout. The loopback in this test is
 * built with calloc renamed to test_net_calloc, so one chosen allocation can fail.
 */

constexpr uint16_t PORT = 4000;
constexpr uint32_t LATENCY_US = 1000;
constexpr uint32_t MESSAGES = 3;
constexpr uint32_t STEPS_MOST = 100;

void *test_net_calloc(size_t count, size_t size);

static bool g_armed;
static uint32_t g_allow; /* allocations that still pass before the one that fails */

void *test_net_calloc(size_t count, size_t size) {
    if (g_armed) {
        if (g_allow == 0) {
            g_armed = false;
            return nullptr;
        }
        g_allow--;
    }
    return calloc(count, size);
}

/* A client that sends numbered messages and a host that reads them. */
typedef struct Link {
    MoTechNetLoopback *network;
    MoTechNetApi host;
    MoTechNetApi client;
    MoTechNetPeerId peer;
    uint32_t received;
    bool connected;
    bool timed_out;
    bool left; /* the host saw a clean goodbye */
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
        } else if (event.kind == MOTECH_NET_EVENT_DISCONNECT) {
            link->timed_out = event.reason == MOTECH_NET_REASON_TIMEOUT;
            link->left = event.reason == MOTECH_NET_REASON_REMOTE;
        }
    }
    while (link->client.poll(link->client.self, &event) == 1) {
        link->connected = link->connected || event.kind == MOTECH_NET_EVENT_CONNECT;
    }
}

/* Moves the clock by one tick of the rate and reads what arrived. */
static void step(Link *link, uint64_t hz, uint32_t tick) {
    const MoTechTickRate rate = {hz, MOTECH_NS_PER_SECOND};
    motech_net_loopback_advance(link->network, motech_tick_rate_time_ns(rate, tick + 1u) -
                                                   motech_tick_rate_time_ns(rate, tick));
    drain(link);
}

static void link_open(Link *link, uint32_t latency_us) {
    MoTechNetLoopbackConfig config = {.table = MOTECH_TABLE_HEADER(MoTechNetLoopbackConfig),
                                      .seed = 7,
                                      .latency_us = latency_us,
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
}

static void send_number(Link *link, uint32_t number) {
    CHECK_EQ(link->client.send(link->client.self, link->peer, MOTECH_NET_RELIABLE, &number,
                               sizeof(number)),
             MOTECH_OK);
}

/* Fails the receive of message `lost` while the later ones, and maybe a goodbye, are on the way. */
static void check_lost(uint64_t hz, uint32_t lost, bool goodbye) {
    Link link = {0};
    link_open(&link, LATENCY_US);
    uint32_t tick = 0;
    for (; tick < STEPS_MOST && !link.connected; tick++) {
        step(&link, hz, tick);
    }
    CHECK(link.connected);
    for (uint32_t i = 0; i < MESSAGES; i++) {
        send_number(&link, i);
    }
    if (goodbye) {
        CHECK_EQ(link.client.disconnect(link.client.self, link.peer, 0), MOTECH_OK);
    }
    g_allow = lost;
    g_armed = true;
    for (uint32_t i = 0; i < STEPS_MOST && !link.timed_out; i++, tick++) {
        step(&link, hz, tick);
    }
    CHECK(!g_armed);
    CHECK(link.timed_out);
    CHECK(!link.left);
    CHECK_EQ(link.received, lost);
    motech_net_loopback_destroy(link.network);
}

/* The same loss while the virtual clock still reads 0 ends the peer as well. */
static void check_lost_at_start(uint64_t hz) {
    Link link = {0};
    link_open(&link, 0);
    drain(&link);
    drain(&link);
    CHECK(link.connected);
    send_number(&link, 0);
    g_allow = 0;
    g_armed = true;
    drain(&link);
    CHECK(!g_armed);
    send_number(&link, 1);
    drain(&link);
    for (uint32_t tick = 0; tick < STEPS_MOST && !link.timed_out; tick++) {
        step(&link, hz, tick);
    }
    CHECK(link.timed_out);
    CHECK_EQ(link.received, 0u);
    motech_net_loopback_destroy(link.network);
}

static void check_rate(uint64_t hz) {
    for (uint32_t lost = 0; lost < MESSAGES; lost++) {
        check_lost(hz, lost, false);
        check_lost(hz, lost, true);
    }
    check_lost_at_start(hz);
}

int main(void) {
    test_begin();
    check_rate(1);
    check_rate((uint64_t)WEIRD_HZ_LOW);
    check_rate((uint64_t)WEIRD_HZ_HIGH);
    return test_finish();
}

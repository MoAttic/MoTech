#include "relay.h"

#include "handshake.h"

/* Loses chosen datagrams on the fake network and checks that the other side still hears the end. */

static constexpr uint64_t STEP_NS = 2 * NETUDP_NS_PER_MS;

enum { STEPS_MAX = 3000, END_CODE = 4321, LOST_ANSWERS = 3 };

/** One endpoint with what it has seen. */
typedef struct Side {
    MoTechNetUdp *transport;
    MoTechNetApi api;
    MoTechNetPeerId peer;
    uint32_t connects;
    uint32_t disconnects;
    uint32_t packets;
    uint32_t reason;
    uint32_t code;
} Side;

/** Opens one endpoint of an open match. */
static void side_open(Side *side, uint32_t role, uint16_t port) {
    *side = (Side){0};
    CHECK(motech_netudp_create(&side->transport) == MOTECH_OK);
    CHECK(motech_netudp_api(side->transport, &side->api) == MOTECH_OK);
    MoTechNetConfig config = {
        .table = MOTECH_TABLE_HEADER(MoTechNetConfig),
        .role = role,
        .options = MOTECH_NET_OPTION_IPV4 | MOTECH_NET_OPTION_OPEN_MATCH,
        .max_peers = 2,
        .port = port,
    };
    CHECK(side->api.open(side->api.self, &config) == MOTECH_OK);
}

/** Takes the waiting events of one endpoint. */
static void side_drain(Side *side) {
    MoTechNetEvent event = {0};
    while (side->api.poll(side->api.self, &event) == 1) {
        if (event.kind == MOTECH_NET_EVENT_CONNECT) {
            side->peer = event.peer;
            side->connects++;
        }
        if (event.kind == MOTECH_NET_EVENT_DISCONNECT) {
            side->disconnects++;
            side->reason = event.reason;
            side->code = event.code;
        }
        side->packets += event.kind == MOTECH_NET_EVENT_PACKET ? 1u : 0u;
        event = (MoTechNetEvent){0};
    }
}

/** Runs one step of both endpoints. */
static void step(Side *host, Side *client) {
    side_drain(host);
    side_drain(client);
    pause_ns(STEP_NS);
}

/** Starts a host and a client that begins to join it. */
static void start_pair(Side *host, Side *client) {
    uint16_t port = free_port();
    side_open(host, MOTECH_NET_HOST, port);
    side_open(client, MOTECH_NET_CLIENT, 0);
    MoTechNetAddress to = local_host(MOTECH_NET_FAMILY_IPV4, port);
    CHECK(client->api.connect(client->api.self, &to, &client->peer) == MOTECH_OK);
}

/** A host refuses a client as it connects, and the first answers to the client are lost. */
static void test_lost_refusal(void) {
    Side host;
    Side client;
    start_pair(&host, &client);
    fake_net_drop(NETUDP_ACCEPT, LOST_ANSWERS);
    for (int i = 0; i < STEPS_MAX && host.connects == 0; i++) {
        step(&host, &client);
    }
    CHECK(host.connects == 1 && client.connects == 0);
    CHECK(host.api.disconnect(host.api.self, host.peer, END_CODE) == MOTECH_OK);
    for (int i = 0; i < STEPS_MAX && client.disconnects == 0; i++) {
        step(&host, &client);
    }
    CHECK(fake_net_drops_left() == 0);
    CHECK(client.connects == 1 && client.disconnects == 1);
    CHECK(client.reason == MOTECH_NET_REASON_REMOTE && client.code == END_CODE);
    motech_netudp_destroy(client.transport);
    motech_netudp_destroy(host.transport);
}

/**
 * A client sends a message, disconnects and closes at once, and the first sends are lost. Only the
 * copies of the close are left to deliver.
 */
static void test_lost_goodbye(uint32_t messages, uint32_t lost) {
    Side host;
    Side client;
    start_pair(&host, &client);
    for (int i = 0; i < STEPS_MAX && (host.connects == 0 || client.connects == 0); i++) {
        step(&host, &client);
    }
    CHECK(host.connects == 1 && client.connects == 1);
    fake_net_drop(NETUDP_SEALED, lost);
    for (uint32_t i = 0; i < messages; i++) {
        CHECK(client.api.send(client.api.self, client.peer, MOTECH_NET_RELIABLE, &i, sizeof(i)) ==
              MOTECH_OK);
    }
    CHECK(client.api.disconnect(client.api.self, client.peer, END_CODE) == MOTECH_OK);
    motech_netudp_destroy(client.transport);
    CHECK(fake_net_drops_left() == 0);
    for (int i = 0; i < STEPS_MAX && host.disconnects == 0; i++) {
        side_drain(&host);
        pause_ns(STEP_NS);
    }
    CHECK(host.packets == messages);
    CHECK(host.reason == MOTECH_NET_REASON_REMOTE && host.code == END_CODE);
    motech_netudp_destroy(host.transport);
}

int main(int argc, char **argv) {
    const char *mode = argc == 2 ? argv[1] : "";
    if (strcmp(mode, "refusal") == 0) {
        test_lost_refusal();
    } else if (strcmp(mode, "goodbye") == 0) {
        /* The first send of the goodbye and all copies but the last are lost. */
        test_lost_goodbye(0, NETUDP_CLOSE_COPIES);
        /* A queued message must arrive before the end, so its first sends are lost too. */
        test_lost_goodbye(1, 4);
    } else {
        (void)fprintf(stderr, "usage: motech_netudp_test_loss refusal|goodbye\n");
        return 2;
    }
    return finish("test_loss");
}

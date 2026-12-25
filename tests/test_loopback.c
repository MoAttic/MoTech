#include "check.h"
#include "motech/conformance.h"
#include "motech/net.h"

constexpr uint16_t PORT = 4000;
constexpr uint64_t MS = 1000000;
constexpr uint32_t ENDPOINTS = 3;
constexpr size_t TRACE_MAX = 64;

/* A network with one host endpoint and two client endpoints. */
typedef struct Net {
    MoTechNetLoopback *network;
    MoTechNetApi api[ENDPOINTS];
    MoTechNetAddress host;
} Net;

/* What one event looked like, for the comparison of two runs. */
typedef struct Trace {
    uint32_t kind;
    uint32_t channel;
    uint64_t receive_ns;
    uint8_t first;
} Trace;

static MoTechNetLoopbackConfig link_config(uint32_t loss) {
    return (MoTechNetLoopbackConfig){
        .table = MOTECH_TABLE_HEADER(MoTechNetLoopbackConfig),
        .seed = 7,
        .latency_us = 20000,
        .jitter_us = 10000,
        .loss_per_10000 = loss,
        .duplicate_per_10000 = loss / 2,
        .reorder_per_10000 = loss / 2,
        .endpoint_count = ENDPOINTS,
    };
}

static MoTechNetConfig open_config(MoTechNetRole role, uint32_t max_peers) {
    return (MoTechNetConfig){
        .table = MOTECH_TABLE_HEADER(MoTechNetConfig),
        .role = role,
        .max_peers = max_peers,
        .port = role == MOTECH_NET_HOST ? PORT : 0,
    };
}

static Net net_create(const MoTechNetLoopbackConfig *config) {
    Net net = {.host = {.family = MOTECH_NET_FAMILY_LOOPBACK, .port = PORT}};
    CHECK_EQ(motech_net_loopback_create(config, &net.network), MOTECH_OK);
    for (uint32_t i = 0; i < ENDPOINTS; i++) {
        CHECK_EQ(motech_net_loopback_api(net.network, i, &net.api[i]), MOTECH_OK);
    }
    return net;
}

static void net_open(Net *net, uint32_t endpoint, MoTechNetRole role, uint32_t max_peers) {
    MoTechNetConfig config = open_config(role, max_peers);
    CHECK_EQ(net->api[endpoint].open(net->api[endpoint].self, &config), MOTECH_OK);
}

/* Advances in steps until the endpoint has an event of the kind, at most 30 s. */
static bool await(Net *net, uint32_t endpoint, uint32_t kind, MoTechNetEvent *out) {
    const MoTechNetApi *api = &net->api[endpoint];
    for (int i = 0; i < 1500; i++) {
        while (api->poll(api->self, out) == 1) {
            if (out->kind == kind) {
                return true;
            }
        }
        motech_net_loopback_advance(net->network, 20 * MS);
    }
    return false;
}

static MoTechNetPeerId net_join(Net *net, uint32_t client) {
    MoTechNetPeerId peer = 0;
    const MoTechNetApi *api = &net->api[client];
    CHECK_EQ(api->connect(api->self, &net->host, &peer), MOTECH_OK);
    MoTechNetEvent event = {0};
    CHECK(await(net, client, MOTECH_NET_EVENT_CONNECT, &event));
    return peer;
}

static void elapse(void *user, uint64_t elapsed_ns) {
    motech_net_loopback_advance(user, elapsed_ns);
}

static void check_link(uint32_t loss) {
    MoTechNetLoopbackConfig config = link_config(loss);
    Net net = net_create(&config);
    MoTechNetConfig host = open_config(MOTECH_NET_HOST, 4);
    MoTechNetConfig client = open_config(MOTECH_NET_CLIENT, 1);
    MoTechConformanceLink link = {
        .host = &net.api[0],
        .client = &net.api[1],
        .host_config = &host,
        .client_config = &client,
        .address = net.host,
        .elapse = elapse,
        .user = net.network,
    };
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_net_link(&report, &link), MOTECH_OK);
    CHECK_STR(report.first_failure, "");
    CHECK(report.passed > 0u);
    motech_net_loopback_destroy(net.network);
}

/* Records the events of a fixed script on a faulty link. */
static size_t record_run(Trace *trace) {
    MoTechNetLoopbackConfig config = link_config(2000);
    Net net = net_create(&config);
    net_open(&net, 0, MOTECH_NET_HOST, 4);
    net_open(&net, 1, MOTECH_NET_CLIENT, 1);
    MoTechNetPeerId peer = net_join(&net, 1);
    for (uint8_t i = 0; i < 32; i++) {
        CHECK_EQ(net.api[1].send(net.api[1].self, peer, MOTECH_NET_UNRELIABLE, &i, 1), MOTECH_OK);
    }
    size_t count = 0;
    for (int step = 0; step < 20; step++) {
        motech_net_loopback_advance(net.network, 10 * MS);
        MoTechNetEvent event = {0};
        while (count < TRACE_MAX && net.api[0].poll(net.api[0].self, &event) == 1) {
            const uint8_t *data = event.data;
            trace[count++] = (Trace){event.kind, event.channel, event.receive_ns,
                                     event.size > 0 ? data[0] : (uint8_t)0};
        }
    }
    motech_net_loopback_destroy(net.network);
    return count;
}

static void test_equal_runs(void) {
    Trace first[TRACE_MAX];
    Trace second[TRACE_MAX];
    size_t count = record_run(first);
    CHECK(count > 1u);
    CHECK_EQ(record_run(second), count);
    for (size_t i = 0; i < count; i++) {
        CHECK_EQ(first[i].kind, second[i].kind);
        CHECK_EQ(first[i].channel, second[i].channel);
        CHECK_EQ(first[i].receive_ns, second[i].receive_ns);
        CHECK_EQ(first[i].first, second[i].first);
    }
}

static void test_create_refusals(void) {
    MoTechNetLoopback *network = nullptr;
    MoTechNetLoopbackConfig config = link_config(0);
    config.loss_per_10000 = 10001;
    CHECK_EQ(motech_net_loopback_create(&config, &network), MOTECH_ERR_INVALID);
    config = link_config(0);
    config.endpoint_count = 0;
    CHECK_EQ(motech_net_loopback_create(&config, &network), MOTECH_ERR_INVALID);
    config.endpoint_count = 257;
    CHECK_EQ(motech_net_loopback_create(&config, &network), MOTECH_ERR_INVALID);
    config = link_config(0);
    config.table.struct_size = 8;
    CHECK_EQ(motech_net_loopback_create(&config, &network), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_net_loopback_create(nullptr, &network), MOTECH_ERR_INVALID);
    CHECK(network == nullptr);
    motech_net_loopback_destroy(nullptr);
}

static void test_open_refusals(void) {
    MoTechNetLoopbackConfig config = link_config(0);
    Net net = net_create(&config);
    MoTechNetApi api = net.api[0];
    CHECK_EQ(motech_net_loopback_api(net.network, ENDPOINTS, &api), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_net_loopback_api(nullptr, 0, &api), MOTECH_ERR_INVALID);
    MoTechNetConfig open = open_config(MOTECH_NET_HOST, 1);
    open.passphrase = "secret";
    open.passphrase_size = 6;
    CHECK_EQ(api.open(api.self, &open), MOTECH_ERR_INVALID);
    open = open_config(MOTECH_NET_HOST, 1);
    open.port = 0;
    CHECK_EQ(api.open(api.self, &open), MOTECH_ERR_INVALID);
    net_open(&net, 0, MOTECH_NET_HOST, 1);
    open = open_config(MOTECH_NET_HOST, 1);
    CHECK_EQ(api.open(api.self, &open), MOTECH_ERR_EXISTS);
    motech_net_loopback_destroy(net.network);
}

static void test_virtual_clock(void) {
    MoTechNetLoopbackConfig config = link_config(0);
    Net net = net_create(&config);
    CHECK_EQ(net.api[0].clock_ns(net.api[0].self), 0u);
    motech_net_loopback_advance(net.network, 3 * MS);
    CHECK_EQ(net.api[0].clock_ns(net.api[0].self), 3 * MS);
    motech_net_loopback_destroy(net.network);
}

static void test_full_host(void) {
    MoTechNetLoopbackConfig config = link_config(0);
    Net net = net_create(&config);
    net_open(&net, 0, MOTECH_NET_HOST, 1);
    net_open(&net, 1, MOTECH_NET_CLIENT, 1);
    net_open(&net, 2, MOTECH_NET_CLIENT, 1);
    (void)net_join(&net, 1);
    MoTechNetPeerId late = 0;
    CHECK_EQ(net.api[2].connect(net.api[2].self, &net.host, &late), MOTECH_OK);
    CHECK_EQ(net.api[2].connect(net.api[2].self, &net.host, &late), MOTECH_ERR_FULL);
    MoTechNetEvent event = {0};
    CHECK(await(&net, 2, MOTECH_NET_EVENT_DISCONNECT, &event));
    CHECK_EQ(event.reason, MOTECH_NET_REASON_FULL);
    motech_net_loopback_destroy(net.network);
}

static void test_bounded_queues(void) {
    MoTechNetLoopbackConfig config = link_config(0);
    Net net = net_create(&config);
    net_open(&net, 0, MOTECH_NET_HOST, 1);
    net_open(&net, 1, MOTECH_NET_CLIENT, 1);
    MoTechNetPeerId peer = net_join(&net, 1);
    const MoTechNetApi *api = &net.api[1];
    uint8_t byte = 1;
    int rc = MOTECH_OK;
    for (int i = 0; i < 9000 && rc == MOTECH_OK; i++) {
        rc = api->send(api->self, peer, MOTECH_NET_RELIABLE, &byte, 1);
    }
    CHECK_EQ(rc, MOTECH_ERR_FULL);
    rc = MOTECH_OK;
    for (int i = 0; i < 9000 && rc == MOTECH_OK; i++) {
        rc = api->send(api->self, peer, MOTECH_NET_UNRELIABLE, &byte, 1);
    }
    CHECK_EQ(rc, MOTECH_ERR_FULL);
    motech_net_loopback_destroy(net.network);
}

static void test_lan_discovery(void) {
    MoTechNetLoopbackConfig config = link_config(0);
    Net net = net_create(&config);
    net_open(&net, 0, MOTECH_NET_HOST, 1);
    net_open(&net, 1, MOTECH_NET_CLIENT, 1);
    MoTechNetAddress lan = {.family = MOTECH_NET_FAMILY_LAN, .port = PORT};
    CHECK_EQ(net.api[1].send_unconnected(net.api[1].self, &lan, "q", 1), MOTECH_OK);
    MoTechNetEvent event = {0};
    CHECK(await(&net, 0, MOTECH_NET_EVENT_UNCONNECTED, &event));
    CHECK_EQ(event.peer, 0u);
    CHECK_EQ(event.address.family, MOTECH_NET_FAMILY_LOOPBACK);
    CHECK_EQ(event.address.bytes[0], 1);
    motech_net_loopback_destroy(net.network);
}

static void test_dead_link(void) {
    MoTechNetLoopbackConfig config = link_config(0);
    config.loss_per_10000 = 10000;
    Net net = net_create(&config);
    net_open(&net, 0, MOTECH_NET_HOST, 1);
    net_open(&net, 1, MOTECH_NET_CLIENT, 1);
    MoTechNetPeerId peer = 0;
    CHECK_EQ(net.api[1].connect(net.api[1].self, &net.host, &peer), MOTECH_OK);
    MoTechNetEvent event = {0};
    CHECK(await(&net, 1, MOTECH_NET_EVENT_DISCONNECT, &event));
    CHECK_EQ(event.reason, MOTECH_NET_REASON_TIMEOUT);
    CHECK_EQ(event.peer, peer);
    motech_net_loopback_destroy(net.network);
}

/* At the last time of the clock every delay saturates, and a join still arrives. */
static void test_clock_end(void) {
    MoTechNetLoopbackConfig config = link_config(0);
    Net net = net_create(&config);
    motech_net_loopback_advance(net.network, UINT64_MAX);
    net_open(&net, 0, MOTECH_NET_HOST, 1);
    net_open(&net, 1, MOTECH_NET_CLIENT, 1);
    MoTechNetPeerId peer = 0;
    CHECK_EQ(net.api[1].connect(net.api[1].self, &net.host, &peer), MOTECH_OK);
    MoTechNetEvent event = {0};
    CHECK_EQ(net.api[1].poll(net.api[1].self, &event), 1);
    CHECK_EQ(event.kind, MOTECH_NET_EVENT_CONNECT);
    CHECK_EQ(event.receive_ns, UINT64_MAX);
    motech_net_loopback_destroy(net.network);
}

/* A closed endpoint takes no call, and open takes no config it cannot honor. */
static void test_closed_and_open_refusals(Net *net) {
    const MoTechNetApi *api = &net->api[1];
    MoTechNetEvent event = {0};
    MoTechNetAddress at = {0};
    MoTechNetPeerId peer = 0;
    MoTechNetStats stats = {.table = MOTECH_TABLE_HEADER(MoTechNetStats)};
    CHECK_EQ(api->poll(api->self, &event), 0);
    CHECK_EQ(api->connect(api->self, &net->host, &peer), MOTECH_ERR_INVALID);
    CHECK_EQ(api->send_unconnected(api->self, &net->host, "q", 1), MOTECH_ERR_INVALID);
    CHECK_EQ(api->local_address(api->self, MOTECH_NET_FAMILY_LOOPBACK, &at), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(api->stats(api->self, &stats), MOTECH_ERR_INVALID);

    CHECK_EQ(api->open(api->self, nullptr), MOTECH_ERR_INVALID);
    MoTechNetConfig open = open_config(MOTECH_NET_CLIENT, 0);
    CHECK_EQ(api->open(api->self, &open), MOTECH_ERR_INVALID);
    open = open_config(MOTECH_NET_CLIENT, 257);
    CHECK_EQ(api->open(api->self, &open), MOTECH_ERR_INVALID);
    open = open_config(MOTECH_NET_CLIENT, 1);
    open.options = 1u << 31;
    CHECK_EQ(api->open(api->self, &open), MOTECH_ERR_INVALID);
    open = open_config(MOTECH_NET_CLIENT, 1);
    open.table.struct_size = 8;
    CHECK_EQ(api->open(api->self, &open), MOTECH_ERR_CONTRACT);
}

/* Hostile addresses, sizes and ids reach no queue. */
static void test_hostile_calls(void) {
    MoTechNetLoopbackConfig config = link_config(0);
    Net net = net_create(&config);
    test_closed_and_open_refusals(&net);
    net_open(&net, 0, MOTECH_NET_HOST, 1);
    net_open(&net, 1, MOTECH_NET_CLIENT, 1);
    const MoTechNetApi *api = &net.api[1];
    MoTechNetPeerId peer = 0;
    MoTechNetAddress to = net.host;
    CHECK_EQ(net.api[0].connect(net.api[0].self, &to, &peer), MOTECH_ERR_INVALID);
    CHECK_EQ(api->connect(api->self, nullptr, &peer), MOTECH_ERR_INVALID);
    CHECK_EQ(api->connect(api->self, &to, nullptr), MOTECH_ERR_INVALID);
    to.family = MOTECH_NET_FAMILY_IPV4;
    CHECK_EQ(api->connect(api->self, &to, &peer), MOTECH_ERR_INVALID);
    CHECK_EQ(api->send_unconnected(api->self, &to, "q", 1), MOTECH_ERR_INVALID);
    to = net.host;
    to.bytes[0] = ENDPOINTS;
    CHECK_EQ(api->connect(api->self, &to, &peer), MOTECH_ERR_INVALID);
    CHECK_EQ(api->send_unconnected(api->self, &to, "q", 1), MOTECH_ERR_INVALID);
    static const uint8_t big[MOTECH_NET_MAX_PAYLOAD_BYTES + 1];
    CHECK_EQ(api->send_unconnected(api->self, nullptr, big, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(api->send_unconnected(api->self, &net.host, big, sizeof(big)), MOTECH_ERR_INVALID);
    CHECK_EQ(api->send_unconnected(api->self, &net.host, nullptr, 1), MOTECH_ERR_INVALID);

    CHECK_EQ(api->send(api->self, 0, MOTECH_NET_RELIABLE, big, 1), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(api->disconnect(api->self, UINT32_MAX, 0), MOTECH_ERR_NOT_FOUND);
    MoTechNetPeerStats stats = {.table = MOTECH_TABLE_HEADER(MoTechNetPeerStats)};
    CHECK_EQ(api->peer_stats(api->self, UINT32_MAX, &stats), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(api->poll(api->self, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(api->stats(api->self, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(api->local_address(api->self, MOTECH_NET_FAMILY_LOOPBACK, nullptr),
             MOTECH_ERR_INVALID);
    CHECK_EQ(api->local_address(api->self, MOTECH_NET_FAMILY_IPV4, &to), MOTECH_ERR_UNSUPPORTED);
    CHECK_EQ(api->local_address(api->self, MOTECH_NET_FAMILY_LOOPBACK, &to), MOTECH_OK);
    CHECK_EQ(to.bytes[0], 1);
    CHECK_EQ(to.port, 49153);

    MoTechNetApi table = net.api[0];
    CHECK_EQ(motech_net_loopback_api(net.network, UINT32_MAX, &table), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_net_loopback_api(net.network, 0, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_net_loopback_create(&config, nullptr), MOTECH_ERR_INVALID);
    motech_net_loopback_advance(nullptr, UINT64_MAX);
    motech_net_loopback_destroy(net.network);
}

/* Every channel takes its largest size and no more, and reliable bytes arrive whole and in order.
 */
static void test_payload_limits(void) {
    static uint8_t big[MOTECH_NET_MAX_MESSAGE_BYTES + 1];
    for (size_t i = 0; i < sizeof(big); i++) {
        big[i] = (uint8_t)(i % 251);
    }
    static const size_t sizes[] = {0, MOTECH_NET_MAX_PAYLOAD_BYTES,
                                   MOTECH_NET_MAX_PAYLOAD_BYTES + 1, MOTECH_NET_MAX_MESSAGE_BYTES};
    constexpr size_t count = sizeof(sizes) / sizeof(sizes[0]);
    MoTechNetLoopbackConfig config = link_config(0);
    Net net = net_create(&config);
    net_open(&net, 0, MOTECH_NET_HOST, 1);
    net_open(&net, 1, MOTECH_NET_CLIENT, 1);
    const MoTechNetApi *api = &net.api[1];
    MoTechNetPeerId peer = net_join(&net, 1);
    for (size_t i = 0; i < count; i++) {
        CHECK_EQ(api->send(api->self, peer, MOTECH_NET_RELIABLE, big, sizes[i]), MOTECH_OK);
    }
    CHECK_EQ(api->send(api->self, peer, MOTECH_NET_RELIABLE, big, sizeof(big)), MOTECH_ERR_INVALID);
    static const uint32_t lossy[] = {MOTECH_NET_UNRELIABLE, MOTECH_NET_SEQUENCED};
    for (size_t i = 0; i < 2; i++) {
        CHECK_EQ(api->send(api->self, peer, lossy[i], big, MOTECH_NET_MAX_PAYLOAD_BYTES),
                 MOTECH_OK);
        CHECK_EQ(api->send(api->self, peer, lossy[i], big, MOTECH_NET_MAX_PAYLOAD_BYTES + 1),
                 MOTECH_ERR_INVALID);
        CHECK_EQ(api->send(api->self, peer, lossy[i], nullptr, 0), MOTECH_OK);
        CHECK_EQ(api->send(api->self, peer, lossy[i], nullptr, 1), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(api->send(api->self, peer, MOTECH_NET_RELIABLE + 1, big, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(api->send(api->self, peer, UINT32_MAX, big, 1), MOTECH_ERR_INVALID);

    MoTechNetEvent event = {0};
    MoTechNetPeerId remote = 0;
    size_t got = 0;
    while (got < count && await(&net, 0, MOTECH_NET_EVENT_PACKET, &event)) {
        remote = event.peer;
        if (event.channel == MOTECH_NET_RELIABLE) {
            CHECK_EQ(event.size, sizes[got]);
            CHECK(event.size == 0 || memcmp(event.data, big, event.size) == 0);
            got++;
        }
    }
    CHECK_EQ(got, count);

    MoTechNetPeerStats small = {.table = MOTECH_TABLE_HEADER(MoTechNetPeerStats)};
    small.table.struct_size = 8;
    CHECK_EQ(api->peer_stats(api->self, peer, &small), MOTECH_ERR_CONTRACT);
    CHECK_EQ(api->peer_stats(api->self, peer, nullptr), MOTECH_ERR_INVALID);

    CHECK_EQ(api->disconnect(api->self, peer, UINT32_MAX), MOTECH_OK);
    CHECK_EQ(api->send(api->self, peer, MOTECH_NET_RELIABLE, big, 1), MOTECH_ERR_NOT_FOUND);
    CHECK(await(&net, 1, MOTECH_NET_EVENT_DISCONNECT, &event));
    CHECK_EQ(event.reason, MOTECH_NET_REASON_LOCAL);
    CHECK(await(&net, 0, MOTECH_NET_EVENT_DISCONNECT, &event));
    CHECK_EQ(event.reason, MOTECH_NET_REASON_REMOTE);
    CHECK_EQ(event.code, UINT32_MAX);
    CHECK_EQ(event.peer, remote);
    motech_net_loopback_destroy(net.network);
}

int main(void) {
    test_begin();
    test_hostile_calls();
    test_payload_limits();
    test_clock_end();
    check_link(0);
    check_link(1000);
    test_equal_runs();
    test_create_refusals();
    test_open_refusals();
    test_virtual_clock();
    test_full_host();
    test_bounded_queues();
    test_lan_discovery();
    test_dead_link();
    return test_finish();
}

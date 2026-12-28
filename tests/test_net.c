#include "check.h"
#include "motech/conformance.h"
#include "motech/net.h"

static void test_sequence_order(void) {
    CHECK(!motech_net_sequence_newer(0, 0));
    CHECK(motech_net_sequence_newer(1, 0));
    CHECK(!motech_net_sequence_newer(0, 1));
    CHECK(motech_net_sequence_newer(0, 65535));
    CHECK(!motech_net_sequence_newer(65535, 0));
    CHECK(motech_net_sequence_newer(10, 65530));
    CHECK(!motech_net_sequence_newer(65530, 10));
}

static void test_digest_equal(void) {
    uint8_t a[32] = {1, 2, 3};
    uint8_t b[32] = {1, 2, 3};
    CHECK(motech_net_digest_equal(a, b));
    b[31] = 1;
    CHECK(!motech_net_digest_equal(a, b));
    CHECK(!motech_net_digest_equal(nullptr, b));
    CHECK(!motech_net_digest_equal(a, nullptr));
}

static void test_stats_write(void) {
    const MoTechNetStats counters = {.bytes_sent = 7, .packets_refused = 3, .peer_count = 99};
    MoTechNetStats out = {.table = MOTECH_TABLE_HEADER(MoTechNetStats)};
    const MoTechTableHeader table = out.table;
    CHECK_EQ(motech_net_stats_write(&counters, 2, &out), MOTECH_OK);
    CHECK_EQ(out.bytes_sent, 7u);
    CHECK_EQ(out.packets_refused, 3u);
    CHECK_EQ(out.peer_count, 2u);
    CHECK_EQ(memcmp(&out.table, &table, sizeof(table)), 0);
    CHECK_EQ(motech_net_stats_write(nullptr, 2, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_net_stats_write(&counters, 2, nullptr), MOTECH_ERR_INVALID);
    MoTechNetStats blank = {0};
    CHECK(motech_net_stats_write(&counters, 2, &blank) != MOTECH_OK);
    CHECK_EQ(blank.bytes_sent, 0u);
}

/* Parses `text`, formats it and expects `canonical`, which reads back to the same record. */
static void check_round_trip(const char *text, const char *canonical) {
    MoTechNetAddress first;
    MoTechNetAddress second;
    char out[64];
    CHECK_EQ(motech_net_address_parse(text, 5000, &first), MOTECH_OK);
    CHECK_EQ(motech_net_address_format(&first, out, sizeof(out)), MOTECH_OK);
    CHECK_STR(out, canonical);
    CHECK_EQ(motech_net_address_parse(out, 1, &second), MOTECH_OK);
    CHECK(motech_net_address_equal(&first, &second));
}

static void test_address_text(void) {
    check_round_trip("192.0.2.1:27960", "192.0.2.1:27960");
    check_round_trip("0.0.0.0", "0.0.0.0:5000");
    check_round_trip("255.255.255.255:0", "255.255.255.255:0");
    check_round_trip("[2001:db8::1]:27960", "[2001:db8::1]:27960");
    check_round_trip("2001:DB8:0:0:0:0:0:1", "[2001:db8::1]:5000");
    check_round_trip("::", "[::]:5000");
    check_round_trip("::1", "[::1]:5000");
    check_round_trip("1::", "[1::]:5000");
    check_round_trip("fe80::1%3", "[fe80::1%3]:5000");
    check_round_trip("[fe80::1%4294967295]:65535", "[fe80::1%4294967295]:65535");
    check_round_trip("1:0:0:2:0:0:0:3", "[1:0:0:2::3]:5000");
    check_round_trip("1:0:2:3:4:5:6:7", "[1:0:2:3:4:5:6:7]:5000");
    check_round_trip("::ffff:192.0.2.1", "[::ffff:c000:201]:5000");
}

static void test_address_records(void) {
    MoTechNetAddress v4;
    CHECK_EQ(motech_net_address_parse("192.0.2.1:80", 1, &v4), MOTECH_OK);
    CHECK_EQ(v4.family, MOTECH_NET_FAMILY_IPV4);
    CHECK_EQ(v4.port, 80);
    CHECK_EQ(v4.bytes[0], 192);
    CHECK_EQ(v4.bytes[3], 1);
    MoTechNetAddress other = v4;
    CHECK(motech_net_address_equal(&v4, &other));
    other.port = 81;
    CHECK(!motech_net_address_equal(&v4, &other));
    CHECK(!motech_net_address_equal(&v4, nullptr));
}

static void test_address_refusals(void) {
    static const char *const bad[] = {
        "",
        "localhost",
        "example.org:80",
        "1.2.3",
        "1.2.3.4.5",
        "256.0.0.1",
        "01.2.3.4",
        "1.2.3.4:",
        "1.2.3.4:65536",
        "1.2.3.4 ",
        "1.2.3.4%1",
        "[1.2.3.4]:80",
        "[::1",
        "[::1]80",
        ":1",
        "1:2:3",
        "1::2::3",
        "12345::",
        "::%",
        "1:2:3:4:5:6:7:8:9",
        "1:2:3:4:5:6:7::8",
        "::1:",
        "1:2:3:4:5:6:7:1.2.3.4",
    };
    MoTechNetAddress out = {.port = 7};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_EQ(motech_net_address_parse(bad[i], 1, &out), MOTECH_ERR_FORMAT);
    }
    CHECK_EQ(out.port, 7);
    CHECK_EQ(motech_net_address_parse(nullptr, 1, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_net_address_parse("::1", 1, nullptr), MOTECH_ERR_INVALID);
}

static void test_format_refusals(void) {
    MoTechNetAddress v4;
    CHECK_EQ(motech_net_address_parse("192.0.2.1:2", 1, &v4), MOTECH_OK);
    char text[12] = "unchanged";
    CHECK_EQ(motech_net_address_format(&v4, text, 11), MOTECH_ERR_FULL);
    CHECK_STR(text, "unchanged");
    CHECK_EQ(motech_net_address_format(&v4, text, sizeof(text)), MOTECH_OK);
    CHECK_STR(text, "192.0.2.1:2");
    MoTechNetAddress loop = {.family = MOTECH_NET_FAMILY_LOOPBACK};
    CHECK_EQ(motech_net_address_format(&loop, text, sizeof(text)), MOTECH_ERR_INVALID);
    v4.scope = 1;
    CHECK_EQ(motech_net_address_format(&v4, text, sizeof(text)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_net_address_format(nullptr, text, sizeof(text)), MOTECH_ERR_INVALID);

    /* the longest address there is fits its exact size and not one byte less */
    static const char longest[] = "[ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff%4294967295]:65535";
    MoTechNetAddress wide;
    CHECK_EQ(motech_net_address_parse(longest, 1, &wide), MOTECH_OK);
    char room[sizeof(longest)] = "";
    CHECK_EQ(motech_net_address_format(&wide, room, sizeof(room) - 1u), MOTECH_ERR_FULL);
    CHECK_EQ(motech_net_address_format(&wide, room, sizeof(room)), MOTECH_OK);
    CHECK_STR(room, longest);
}

static void test_api_check(MoTechNetApi api) {
    CHECK_EQ(motech_net_api_check(&api), MOTECH_OK);
    CHECK_EQ(motech_net_api_check(nullptr), MOTECH_ERR_INVALID);

    MoTechNetApi broken = api;
    broken.clock_ns = nullptr;
    CHECK_EQ(motech_net_api_check(&broken), MOTECH_ERR_CONTRACT);
    broken = api;
    broken.table.struct_size = (uint32_t)MOTECH_TABLE_BYTES_THROUGH(MoTechNetApi, poll);
    CHECK_EQ(motech_net_api_check(&broken), MOTECH_ERR_CONTRACT);
    broken = api;
    broken.table.abi_version = 0;
    CHECK_EQ(motech_net_api_check(&broken), MOTECH_ERR_VERSION);
    broken = api;
    broken.capabilities = MOTECH_NET_CAP_DISCOVERY;
    CHECK_EQ(motech_net_api_check(&broken), MOTECH_ERR_CONTRACT);
    broken.capabilities = MOTECH_NET_CAP_ENCRYPTED;
    CHECK_EQ(motech_net_api_check(&broken), MOTECH_OK);
    broken.capabilities = MOTECH_NET_CAP_IN_PROCESS | 8u;
    CHECK_EQ(motech_net_api_check(&broken), MOTECH_ERR_CONTRACT);
}

static void test_transport_table(void) {
    MoTechNetLoopbackConfig config = {
        .table = MOTECH_TABLE_HEADER(MoTechNetLoopbackConfig),
        .endpoint_count = 1,
    };
    MoTechNetLoopback *network = nullptr;
    CHECK_EQ(motech_net_loopback_create(&config, &network), MOTECH_OK);
    MoTechNetApi api;
    CHECK_EQ(motech_net_loopback_api(network, 0, &api), MOTECH_OK);
    test_api_check(api);
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_net(&report, &api), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    CHECK(report.passed > 0u);
    CHECK_EQ(motech_conformance_net(nullptr, &api), MOTECH_ERR_INVALID);
    motech_net_loopback_destroy(network);
}

/* Two joined endpoints of a network without faults. */
typedef struct Pair {
    MoTechNetLoopback *network;
    MoTechNetApi host;
    MoTechNetApi client;
    MoTechNetPeerId peer;
} Pair;

/* Takes the next event of an endpoint and returns its kind, or 0 when none waits. */
static uint32_t next_kind(const MoTechNetApi *api) {
    MoTechNetEvent event = {0};
    return api->poll(api->self, &event) == 1 ? event.kind : 0u;
}

static void pair_open(Pair *pair, uint32_t latency_us) {
    MoTechNetLoopbackConfig config = {.table = MOTECH_TABLE_HEADER(MoTechNetLoopbackConfig),
                                      .latency_us = latency_us,
                                      .endpoint_count = 2};
    CHECK_EQ(motech_net_loopback_create(&config, &pair->network), MOTECH_OK);
    CHECK_EQ(motech_net_loopback_api(pair->network, 0, &pair->host), MOTECH_OK);
    CHECK_EQ(motech_net_loopback_api(pair->network, 1, &pair->client), MOTECH_OK);
    MoTechNetConfig open = {.table = MOTECH_TABLE_HEADER(MoTechNetConfig),
                            .role = MOTECH_NET_HOST,
                            .max_peers = 1,
                            .port = 7};
    CHECK_EQ(pair->host.open(pair->host.self, &open), MOTECH_OK);
    open.role = MOTECH_NET_CLIENT;
    open.port = 0;
    CHECK_EQ(pair->client.open(pair->client.self, &open), MOTECH_OK);
    MoTechNetAddress address;
    CHECK_EQ(pair->host.local_address(pair->host.self, MOTECH_NET_FAMILY_LOOPBACK, &address),
             MOTECH_OK);
    CHECK_EQ(pair->client.connect(pair->client.self, &address, &pair->peer), MOTECH_OK);
    motech_net_loopback_advance(pair->network, MOTECH_NS_PER_SECOND);
    CHECK_EQ(next_kind(&pair->host), MOTECH_NET_EVENT_CONNECT);
    CHECK_EQ(next_kind(&pair->client), MOTECH_NET_EVENT_CONNECT);
}

/* A second of uneven tick periods adds up to a second, and every datagram arrives. */
static void test_clock_follows_tick_rate(uint64_t hz) {
    Pair pair = {0};
    pair_open(&pair, 0);
    uint64_t start = pair.host.clock_ns(pair.host.self);
    MoTechTickRate rate = {hz, MOTECH_NS_PER_SECOND};
    uint64_t received = 0;
    for (uint64_t tick = 0; tick < hz; tick++) {
        uint8_t byte = (uint8_t)tick;
        CHECK_EQ(pair.client.send(pair.client.self, pair.peer, MOTECH_NET_SEQUENCED, &byte, 1),
                 MOTECH_OK);
        motech_net_loopback_advance(pair.network, motech_tick_rate_time_ns(rate, tick + 1) -
                                                      motech_tick_rate_time_ns(rate, tick));
        received += next_kind(&pair.host) == MOTECH_NET_EVENT_PACKET ? 1u : 0u;
    }
    CHECK_EQ(received, hz);
    CHECK_EQ(pair.host.clock_ns(pair.host.self) - start, MOTECH_NS_PER_SECOND);
    motech_net_loopback_destroy(pair.network);
}

/* The virtual clock stops at its last value, and quiet peers cost no timer runs on the way. */
static void test_clock_saturates(void) {
    Pair pair = {0};
    pair_open(&pair, 0);
    motech_net_loopback_advance(pair.network, UINT64_MAX);
    CHECK_EQ(pair.host.clock_ns(pair.host.self), UINT64_MAX);
    motech_net_loopback_advance(pair.network, 5);
    CHECK_EQ(pair.host.clock_ns(pair.host.self), UINT64_MAX);
    CHECK_EQ(next_kind(&pair.host), 0u);
    motech_net_loopback_destroy(pair.network);
}

/* A peer that closes without a word is still given up after a jump of the clock. */
static void test_silent_close_times_out(void) {
    Pair pair = {0};
    pair_open(&pair, 100000);
    pair.client.close(pair.client.self);
    motech_net_loopback_advance(pair.network, UINT64_MAX);
    CHECK_EQ(next_kind(&pair.host), MOTECH_NET_EVENT_DISCONNECT);
    motech_net_loopback_destroy(pair.network);
}

/* Sizes at and past the bound of each channel, and configs past their ranges. */
static void test_size_bounds(void) {
    Pair pair = {0};
    pair_open(&pair, 0);
    static const uint8_t payload[MOTECH_NET_MAX_MESSAGE_BYTES + 1];
    const MoTechNetApi *api = &pair.client;
    CHECK_EQ(api->send(api->self, pair.peer, MOTECH_NET_UNRELIABLE, payload,
                       MOTECH_NET_MAX_PAYLOAD_BYTES),
             MOTECH_OK);
    CHECK_EQ(api->send(api->self, pair.peer, MOTECH_NET_UNRELIABLE, payload,
                       MOTECH_NET_MAX_PAYLOAD_BYTES + 1),
             MOTECH_ERR_INVALID);
    CHECK_EQ(api->send(api->self, pair.peer, MOTECH_NET_RELIABLE, payload,
                       MOTECH_NET_MAX_MESSAGE_BYTES + 1),
             MOTECH_ERR_INVALID);
    CHECK_EQ(api->send(api->self, pair.peer, MOTECH_NET_RELIABLE + 1, payload, 1),
             MOTECH_ERR_INVALID);
    CHECK_EQ(api->send(api->self, pair.peer, MOTECH_NET_RELIABLE, nullptr, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(api->send(api->self, 0, MOTECH_NET_RELIABLE, payload, 1), MOTECH_ERR_NOT_FOUND);
    motech_net_loopback_destroy(pair.network);

    MoTechNetLoopbackConfig config = {.table = MOTECH_TABLE_HEADER(MoTechNetLoopbackConfig),
                                      .endpoint_count = 257};
    MoTechNetLoopback *network = nullptr;
    CHECK_EQ(motech_net_loopback_create(&config, &network), MOTECH_ERR_INVALID);
    config.endpoint_count = 1;
    config.loss_per_10000 = 10001;
    CHECK_EQ(motech_net_loopback_create(&config, &network), MOTECH_ERR_INVALID);
    CHECK(network == nullptr);
}

/* The half range of a sequence number counts as older, on both sides of the wrap. */
static void test_sequence_half_range(void) {
    CHECK(motech_net_sequence_newer(32767, 0));
    CHECK(!motech_net_sequence_newer(32768, 0));
    CHECK(!motech_net_sequence_newer(0, 32768));
    CHECK(motech_net_sequence_newer(32766, 65535));
}

int main(void) {
    test_begin();
    test_sequence_half_range();
    test_clock_follows_tick_rate(984);
    test_clock_follows_tick_rate(37);
    test_clock_saturates();
    test_silent_close_times_out();
    test_size_bounds();
    test_sequence_order();
    test_digest_equal();
    test_stats_write();
    test_address_text();
    test_address_records();
    test_address_refusals();
    test_format_refusals();
    test_transport_table();
    return test_finish();
}

#include "check.h"
#include "internal.h"

static constexpr uint64_t SECOND_NS = 1000 * NETUDP_NS_PER_MS;

/** An IPv4 address with one changing byte. */
static MoTechNetAddress ipv4(uint8_t last, uint16_t port) {
    return (MoTechNetAddress){
        .family = MOTECH_NET_FAMILY_IPV4, .port = port, .bytes = {192, 0, 2, last}};
}

/** An IPv6 address with a changing network and host part. */
static MoTechNetAddress ipv6(uint8_t network, uint8_t host) {
    MoTechNetAddress address = {.family = MOTECH_NET_FAMILY_IPV6, .port = 1};
    address.bytes[0] = 0x20;
    address.bytes[7] = network;
    address.bytes[15] = host;
    return address;
}

/** Checks the limit of one address across ports and time. */
static void test_address(void) {
    NetudpLimiter limiter = {0};
    MoTechNetAddress other = ipv4(2, 1);
    for (uint32_t i = 0; i < NETUDP_LIMIT_ADDRESS; i++) {
        MoTechNetAddress address = ipv4(1, (uint16_t)(1000 + i));
        CHECK(!motech_netudp_limit_reached(&limiter, &address, i * SECOND_NS));
        motech_netudp_limit_fail(&limiter, &address, i * SECOND_NS);
    }
    MoTechNetAddress address = ipv4(1, 9);
    CHECK(motech_netudp_limit_reached(&limiter, &address, 5 * SECOND_NS));
    CHECK(!motech_netudp_limit_reached(&limiter, &other, 5 * SECOND_NS));
    CHECK(motech_netudp_limit_reached(&limiter, &address, 60 * SECOND_NS - 1));
    CHECK(!motech_netudp_limit_reached(&limiter, &address, 60 * SECOND_NS));
}

/** Checks that one IPv6 network counts as one address. */
static void test_network(void) {
    NetudpLimiter limiter = {0};
    for (uint32_t i = 0; i < NETUDP_LIMIT_ADDRESS; i++) {
        MoTechNetAddress address = ipv6(1, (uint8_t)i);
        motech_netudp_limit_fail(&limiter, &address, 0);
    }
    MoTechNetAddress same = ipv6(1, 99);
    MoTechNetAddress other = ipv6(2, 0);
    CHECK(motech_netudp_limit_reached(&limiter, &same, SECOND_NS));
    CHECK(!motech_netudp_limit_reached(&limiter, &other, SECOND_NS));
}

/** Checks the limit of all addresses together. */
static void test_total(void) {
    NetudpLimiter limiter = {0};
    MoTechNetAddress fresh = ipv4(200, 1);
    for (uint32_t i = 0; i < NETUDP_LIMIT_TOTAL; i++) {
        MoTechNetAddress address = ipv4((uint8_t)i, 1);
        CHECK(!motech_netudp_limit_reached(&limiter, &fresh, i * SECOND_NS));
        motech_netudp_limit_fail(&limiter, &address, i * SECOND_NS);
    }
    CHECK(motech_netudp_limit_reached(&limiter, &fresh, 30 * SECOND_NS));
    CHECK(!motech_netudp_limit_reached(&limiter, &fresh, 61 * SECOND_NS));
    for (uint32_t i = 0; i < NETUDP_LIMIT_TOTAL; i++) {
        motech_netudp_limit_fail(&limiter, &fresh, 61 * SECOND_NS);
    }
    CHECK(limiter.count == NETUDP_LIMIT_TOTAL);
    CHECK(motech_netudp_limit_reached(&limiter, &fresh, 62 * SECOND_NS));
}

/** Checks a clock that steps back and the two ends of its range. */
static void test_clock_edges(void) {
    const uint64_t times[] = {0, 100 * SECOND_NS, UINT64_MAX};
    MoTechNetAddress address = ipv4(1, 1);
    for (size_t t = 0; t < sizeof(times) / sizeof(times[0]); t++) {
        NetudpLimiter limiter = {0};
        for (uint32_t i = 0; i < NETUDP_LIMIT_ADDRESS; i++) {
            motech_netudp_limit_fail(&limiter, &address, times[t]);
        }
        CHECK(motech_netudp_limit_reached(&limiter, &address, times[t]));
        CHECK(motech_netudp_limit_reached(&limiter, &address, 0));
        CHECK(motech_netudp_limit_reached(&limiter, &address, times[t] / 2));
    }
    NetudpLimiter limiter = {0};
    for (uint32_t i = 0; i < NETUDP_LIMIT_ADDRESS; i++) {
        motech_netudp_limit_fail(&limiter, &address, 0);
    }
    CHECK(!motech_netudp_limit_reached(&limiter, &address, UINT64_MAX));
}

int main(void) {
    test_clock_edges();
    test_address();
    test_network();
    test_total();
    return finish("test_limit");
}

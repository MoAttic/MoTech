#include <string.h>

#include "net/siphash.h"

#include "check.h"
#include "weird.h"

/** One published SipHash 2-4 128 bit result for the message 0, 1, 2 up to its length. */
typedef struct SipVector {
    size_t size;
    uint8_t out[16];
} SipVector;

static const SipVector VECTORS[] = {
    {0,
     {0xa3, 0x81, 0x7f, 0x04, 0xba, 0x25, 0xa8, 0xe6, 0x6d, 0xf6, 0x72, 0x14, 0xc7, 0x55, 0x02,
      0x93}},
    {1,
     {0xda, 0x87, 0xc1, 0xd8, 0x6b, 0x99, 0xaf, 0x44, 0x34, 0x76, 0x59, 0x11, 0x9b, 0x22, 0xfc,
      0x45}},
    {7,
     {0xa1, 0xf1, 0xeb, 0xbe, 0xd8, 0xdb, 0xc1, 0x53, 0xc0, 0xb8, 0x4a, 0xa6, 0x1f, 0xf0, 0x82,
      0x39}},
    {8,
     {0x3b, 0x62, 0xa9, 0xba, 0x62, 0x58, 0xf5, 0x61, 0x0f, 0x83, 0xe2, 0x64, 0xf3, 0x14, 0x97,
      0xb4}},
    {15,
     {0x54, 0x93, 0xe9, 0x99, 0x33, 0xb0, 0xa8, 0x11, 0x7e, 0x08, 0xec, 0x0f, 0x97, 0xcf, 0xc3,
      0xd9}},
    {32,
     {0x7c, 0x39, 0x56, 0xca, 0x5e, 0xea, 0xfc, 0x3e, 0x36, 0x3e, 0x9d, 0x55, 0x65, 0x46, 0xeb,
      0x68}},
    {63,
     {0x51, 0x50, 0xd1, 0x77, 0x2f, 0x50, 0x83, 0x4a, 0x50, 0x3e, 0x06, 0x9a, 0x97, 0x3f, 0xbd,
      0x7c}},
};

static void published_vectors(void) {
    uint8_t key[16];
    uint8_t message[64];
    for (size_t i = 0; i < sizeof(key); i++) {
        key[i] = (uint8_t)i;
    }
    for (size_t i = 0; i < sizeof(message); i++) {
        message[i] = (uint8_t)i;
    }
    for (size_t i = 0; i < sizeof(VECTORS) / sizeof(VECTORS[0]); i++) {
        uint8_t out[16];
        motech_siphash128(key, message, VECTORS[i].size, out);
        CHECK(memcmp(out, VECTORS[i].out, sizeof(out)) == 0);
    }
}

/* The cookie hashes 24 canonical address bytes and then the epoch, all little endian. */
static void canonical_message(void) {
    const uint8_t secret[16] = {1, 2, 3};
    MoTechNetAddress address = {.family = MOTECH_NET_FAMILY_IPV6, .port = 0x1234, .scope = 7};
    address.bytes[15] = 9;
    uint8_t message[32] = {MOTECH_NET_FAMILY_IPV6, 0, 0x34, 0x12, 7};
    message[23] = 9;
    message[24] = 5;
    uint8_t expected[16];
    uint8_t cookie[16];
    motech_siphash128(secret, message, sizeof(message), expected);
    motech_net_cookie_make(secret, &address, 5 * MOTECH_NET_COOKIE_EPOCH_NS, cookie);
    CHECK(memcmp(cookie, expected, sizeof(cookie)) == 0);
}

static void verify_window(void) {
    const uint8_t secret[16] = {4};
    MoTechNetAddress address = {.family = MOTECH_NET_FAMILY_IPV4, .port = 1000};
    MoTechNetAddress other = address;
    other.port = 1001;
    uint8_t cookie[16];
    uint64_t made = 3 * MOTECH_NET_COOKIE_EPOCH_NS;
    motech_net_cookie_make(secret, &address, made, cookie);
    CHECK(motech_net_cookie_verify(secret, &address, made, cookie));
    CHECK(motech_net_cookie_verify(secret, &address, made + MOTECH_NET_COOKIE_EPOCH_NS, cookie));
    CHECK(
        !motech_net_cookie_verify(secret, &address, made + 2 * MOTECH_NET_COOKIE_EPOCH_NS, cookie));
    CHECK(!motech_net_cookie_verify(secret, &other, made, cookie));
    cookie[0] ^= 1u;
    CHECK(!motech_net_cookie_verify(secret, &address, made, cookie));
}

/* Every byte of the secret, the address and the cookie counts. */
static void every_byte_counts(void) {
    uint8_t secret[MOTECH_NET_COOKIE_SECRET_BYTES] = {0};
    MoTechNetAddress address = {.family = MOTECH_NET_FAMILY_IPV6, .port = 1, .scope = 2};
    uint8_t cookie[MOTECH_NET_COOKIE_BYTES];
    motech_net_cookie_make(secret, &address, 0, cookie);
    CHECK(motech_net_cookie_verify(secret, &address, 0, cookie));
    for (size_t i = 0; i < sizeof(cookie); i++) {
        cookie[i] ^= 0x80u;
        CHECK(!motech_net_cookie_verify(secret, &address, 0, cookie));
        cookie[i] ^= 0x80u;
        secret[i] ^= 1u;
        CHECK(!motech_net_cookie_verify(secret, &address, 0, cookie));
        secret[i] ^= 1u;
        address.bytes[i] ^= 1u;
        CHECK(!motech_net_cookie_verify(secret, &address, 0, cookie));
        address.bytes[i] ^= 1u;
    }
    MoTechNetAddress other = address;
    other.family = MOTECH_NET_FAMILY_IPV4;
    CHECK(!motech_net_cookie_verify(secret, &other, 0, cookie));
    other = address;
    other.reserved = UINT8_MAX;
    CHECK(!motech_net_cookie_verify(secret, &other, 0, cookie));
    other = address;
    other.port = UINT16_MAX;
    CHECK(!motech_net_cookie_verify(secret, &other, 0, cookie));
    other = address;
    other.scope = UINT32_MAX;
    CHECK(!motech_net_cookie_verify(secret, &other, 0, cookie));
}

/* A cookie of a later epoch is refused, and the ends of the clock do not wrap. */
static void clock_ends(void) {
    const uint8_t secret[MOTECH_NET_COOKIE_SECRET_BYTES] = {7};
    const MoTechNetAddress address = {.family = MOTECH_NET_FAMILY_IPV4, .port = UINT16_MAX};
    uint8_t cookie[MOTECH_NET_COOKIE_BYTES];
    motech_net_cookie_make(secret, &address, MOTECH_NET_COOKIE_EPOCH_NS, cookie);
    CHECK(!motech_net_cookie_verify(secret, &address, MOTECH_NET_COOKIE_EPOCH_NS - 1u, cookie));
    motech_net_cookie_make(secret, &address, UINT64_MAX, cookie);
    CHECK(motech_net_cookie_verify(secret, &address, UINT64_MAX, cookie));
    CHECK(!motech_net_cookie_verify(secret, &address, 0, cookie));
}

/* A host that reads its clock once per tick sees the window turn on the tick past the epoch. */
static void weird_tick_clocks(void) {
    const uint8_t secret[MOTECH_NET_COOKIE_SECRET_BYTES] = {9};
    const MoTechNetAddress address = {.family = MOTECH_NET_FAMILY_IPV4, .port = 2};
    static const double rates[] = {WEIRD_HZ_LOW, WEIRD_HZ_HIGH};
    constexpr uint64_t second_ns = 1000000000ull;
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        uint64_t hz = (uint64_t)rates[i];
        uint64_t first_past = (MOTECH_NET_COOKIE_EPOCH_NS * hz + second_ns - 1u) / second_ns;
        uint64_t before_ns = (first_past - 1u) * second_ns / hz;
        uint64_t past_ns = first_past * second_ns / hz;
        uint8_t early[MOTECH_NET_COOKIE_BYTES];
        uint8_t late[MOTECH_NET_COOKIE_BYTES];
        motech_net_cookie_make(secret, &address, before_ns, early);
        motech_net_cookie_make(secret, &address, past_ns, late);
        CHECK(memcmp(early, late, sizeof(early)) != 0);
        CHECK(motech_net_cookie_verify(secret, &address, past_ns, early));
        CHECK(!motech_net_cookie_verify(secret, &address, before_ns, late));
        CHECK(!motech_net_cookie_verify(secret, &address, past_ns + MOTECH_NET_COOKIE_EPOCH_NS,
                                        early));
    }
}

/* The window turns on the first nanosecond of an epoch, also in the last epoch of the clock. */
static void epoch_edges(void) {
    const uint8_t secret[MOTECH_NET_COOKIE_SECRET_BYTES] = {11};
    const MoTechNetAddress address = {.family = MOTECH_NET_FAMILY_IPV4, .port = 3};
    constexpr uint64_t epoch_ns = MOTECH_NET_COOKIE_EPOCH_NS;
    uint8_t cookie[MOTECH_NET_COOKIE_BYTES];
    motech_net_cookie_make(secret, &address, epoch_ns - 1u, cookie);
    CHECK(motech_net_cookie_verify(secret, &address, 0, cookie));
    CHECK(motech_net_cookie_verify(secret, &address, 2 * epoch_ns - 1u, cookie));
    CHECK(!motech_net_cookie_verify(secret, &address, 2 * epoch_ns, cookie));
    const uint64_t last = UINT64_MAX / epoch_ns * epoch_ns;
    motech_net_cookie_make(secret, &address, last - 1u, cookie);
    CHECK(motech_net_cookie_verify(secret, &address, UINT64_MAX, cookie));
    motech_net_cookie_make(secret, &address, last - epoch_ns - 1u, cookie);
    CHECK(!motech_net_cookie_verify(secret, &address, UINT64_MAX, cookie));
}

/* The hash reads at any alignment, and the length counts even when every byte is 0. */
static void alignment_and_lengths(void) {
    uint8_t key[16];
    uint8_t buffer[72];
    for (size_t i = 0; i < sizeof(key); i++) {
        key[i] = (uint8_t)i;
    }
    const SipVector *longest = &VECTORS[sizeof(VECTORS) / sizeof(VECTORS[0]) - 1];
    for (size_t offset = 1; offset < 8; offset++) {
        for (size_t i = 0; i < longest->size; i++) {
            buffer[offset + i] = (uint8_t)i;
        }
        uint8_t out[16];
        motech_siphash128(key, buffer + offset, longest->size, out);
        CHECK(memcmp(out, longest->out, sizeof(out)) == 0);
    }
    memset(buffer, 0, sizeof(buffer));
    uint8_t outs[18][16];
    for (size_t size = 0; size < 18; size++) {
        motech_siphash128(key, buffer, size, outs[size]);
        for (size_t other = 0; other < size; other++) {
            CHECK(memcmp(outs[size], outs[other], sizeof(outs[0])) != 0);
        }
    }
}

int main(void) {
    test_begin();
    epoch_edges();
    alignment_and_lengths();
    published_vectors();
    canonical_message();
    verify_window();
    every_byte_counts();
    clock_ends();
    weird_tick_clocks();
    return test_finish();
}

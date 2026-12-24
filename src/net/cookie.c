#include "siphash.h"

#include <string.h>

/**
 * @module The address cookie of a join: a keyed SipHash over the address and a time epoch. The time
 * to compare two cookies MUST NOT depend on their bytes.
 */

/** The canonical message: family, reserved, port, scope, address bytes and the epoch. */
enum {
    COOKIE_PORT_AT = 2,
    COOKIE_SCOPE_AT = 4,
    COOKIE_ADDRESS_AT = 8,
    COOKIE_EPOCH_AT = 24,
    COOKIE_MESSAGE_BYTES = 32
};

/** SipHash 2-4 with 128 bit output, as published by its authors. */
enum {
    SIP_WORD_BYTES = 8,
    SIP_BYTE_BITS = 8,
    SIP_COMPRESS_ROUNDS = 2,
    SIP_FINAL_ROUNDS = 4,
    SIP_ROT_A = 13,
    SIP_ROT_B = 16,
    SIP_ROT_C = 17,
    SIP_ROT_D = 21,
    SIP_ROT_HALF = 32
};

static constexpr uint32_t SIP_LENGTH_SHIFT = 56;
static constexpr uint32_t SIP_WORD_BITS = 64;

static constexpr uint64_t SIP_INIT_0 = 0x736f6d6570736575ull;
static constexpr uint64_t SIP_INIT_1 = 0x646f72616e646f6dull;
static constexpr uint64_t SIP_INIT_2 = 0x6c7967656e657261ull;
static constexpr uint64_t SIP_INIT_3 = 0x7465646279746573ull;
static constexpr uint64_t SIP_WIDE_MARK = 0xeeull;
static constexpr uint64_t SIP_SECOND_MARK = 0xddull;

/** The four words of the hash state. */
typedef struct SipState {
    uint64_t v0;
    uint64_t v1;
    uint64_t v2;
    uint64_t v3;
} SipState;

/** Rotates a word to the left by 1 to 63 bits. */
static uint64_t rotate_left(uint64_t value, uint32_t bits) {
    return (value << bits) | (value >> (SIP_WORD_BITS - bits));
}

/** Reads up to eight little endian bytes into a word. */
static uint64_t load_le(const uint8_t *bytes, size_t count) {
    uint64_t value = 0;
    for (size_t i = 0; i < count; i++) {
        value |= (uint64_t)bytes[i] << (SIP_BYTE_BITS * i);
    }
    return value;
}

/** Writes the low bytes of a word in little endian order. */
static void store_le(uint8_t *bytes, uint64_t value, size_t count) {
    for (size_t i = 0; i < count; i++) {
        bytes[i] = (uint8_t)(value >> (SIP_BYTE_BITS * i));
    }
}

/** Runs the given number of SipRounds on the state. */
static void sip_rounds(SipState *s, int rounds) {
    for (int i = 0; i < rounds; i++) {
        s->v0 += s->v1;
        s->v1 = rotate_left(s->v1, SIP_ROT_A) ^ s->v0;
        s->v0 = rotate_left(s->v0, SIP_ROT_HALF);
        s->v2 += s->v3;
        s->v3 = rotate_left(s->v3, SIP_ROT_B) ^ s->v2;
        s->v0 += s->v3;
        s->v3 = rotate_left(s->v3, SIP_ROT_D) ^ s->v0;
        s->v2 += s->v1;
        s->v1 = rotate_left(s->v1, SIP_ROT_C) ^ s->v2;
        s->v2 = rotate_left(s->v2, SIP_ROT_HALF);
    }
}

/** Mixes one message word into the state. */
static void sip_compress(SipState *s, uint64_t word) {
    s->v3 ^= word;
    sip_rounds(s, SIP_COMPRESS_ROUNDS);
    s->v0 ^= word;
}

void motech_siphash128(const uint8_t key[MOTECH_NET_COOKIE_SECRET_BYTES], const uint8_t *data,
                       size_t size, uint8_t out[MOTECH_NET_COOKIE_BYTES]) {
    uint64_t k0 = load_le(key, SIP_WORD_BYTES);
    uint64_t k1 = load_le(key + SIP_WORD_BYTES, SIP_WORD_BYTES);
    SipState s = {SIP_INIT_0 ^ k0, SIP_INIT_1 ^ k1 ^ SIP_WIDE_MARK, SIP_INIT_2 ^ k0,
                  SIP_INIT_3 ^ k1};
    size_t whole = size - size % SIP_WORD_BYTES;
    for (size_t at = 0; at < whole; at += SIP_WORD_BYTES) {
        sip_compress(&s, load_le(data + at, SIP_WORD_BYTES));
    }
    uint64_t last = (uint64_t)size << SIP_LENGTH_SHIFT;
    sip_compress(&s, last | load_le(data + whole, size - whole));
    s.v2 ^= SIP_WIDE_MARK;
    sip_rounds(&s, SIP_FINAL_ROUNDS);
    store_le(out, s.v0 ^ s.v1 ^ s.v2 ^ s.v3, SIP_WORD_BYTES);
    s.v1 ^= SIP_SECOND_MARK;
    sip_rounds(&s, SIP_FINAL_ROUNDS);
    store_le(out + SIP_WORD_BYTES, s.v0 ^ s.v1 ^ s.v2 ^ s.v3, SIP_WORD_BYTES);
}

/** Hashes the canonical form of an address and an epoch number. */
static void cookie_for_epoch(const uint8_t secret[MOTECH_NET_COOKIE_SECRET_BYTES],
                             const MoTechNetAddress *address, uint64_t epoch,
                             uint8_t cookie[MOTECH_NET_COOKIE_BYTES]) {
    uint8_t message[COOKIE_MESSAGE_BYTES];
    message[0] = address->family;
    message[1] = address->reserved;
    store_le(message + COOKIE_PORT_AT, address->port, sizeof(address->port));
    store_le(message + COOKIE_SCOPE_AT, address->scope, sizeof(address->scope));
    memcpy(message + COOKIE_ADDRESS_AT, address->bytes, sizeof(address->bytes));
    store_le(message + COOKIE_EPOCH_AT, epoch, sizeof(epoch));
    motech_siphash128(secret, message, sizeof(message), cookie);
}

void motech_net_cookie_make(const uint8_t secret[MOTECH_NET_COOKIE_SECRET_BYTES],
                            const MoTechNetAddress *address, uint64_t now_ns,
                            uint8_t cookie[MOTECH_NET_COOKIE_BYTES]) {
    cookie_for_epoch(secret, address, now_ns / MOTECH_NET_COOKIE_EPOCH_NS, cookie);
}

/** Compares two cookies in a time that does not depend on the bytes. */
static bool cookie_equal(const uint8_t a[MOTECH_NET_COOKIE_BYTES],
                         const uint8_t b[MOTECH_NET_COOKIE_BYTES]) {
    uint32_t difference = 0;
    for (size_t i = 0; i < MOTECH_NET_COOKIE_BYTES; i++) {
        difference |= (uint32_t)(a[i] ^ b[i]);
    }
    return difference == 0;
}

bool motech_net_cookie_verify(const uint8_t secret[MOTECH_NET_COOKIE_SECRET_BYTES],
                              const MoTechNetAddress *address, uint64_t now_ns,
                              const uint8_t cookie[MOTECH_NET_COOKIE_BYTES]) {
    uint64_t epoch = now_ns / MOTECH_NET_COOKIE_EPOCH_NS;
    uint8_t current[MOTECH_NET_COOKIE_BYTES];
    uint8_t previous[MOTECH_NET_COOKIE_BYTES];
    cookie_for_epoch(secret, address, epoch, current);
    cookie_for_epoch(secret, address, epoch > 0 ? epoch - 1 : 0, previous);
    bool is_current = cookie_equal(current, cookie);
    bool is_previous = cookie_equal(previous, cookie);
    return is_current || is_previous;
}

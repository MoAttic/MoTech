#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "motech/pack.h"

/**
 * @module The SHA-256 digest and the content manifest of the visible files. The digest MUST NOT
 * depend on the names or the order of the layers.
 */

/* SHA-256 as in FIPS 180-4, with a streaming context for the manifest. */

constexpr size_t SHA_STATE_WORDS = 8;
constexpr size_t SHA_BLOCK_BYTES = 64;
constexpr size_t SHA_BLOCK_WORDS = 16;
constexpr size_t SHA_ROUNDS = 64;
constexpr size_t SHA_WORD_BYTES = 4;
constexpr size_t SHA_LENGTH_BYTES = 8;
constexpr size_t SHA_LENGTH_OFFSET = SHA_BLOCK_BYTES - SHA_LENGTH_BYTES;
constexpr uint8_t SHA_PAD_BYTE = 0x80;
constexpr unsigned BYTE_BITS = 8;
constexpr unsigned WORD_BITS = 32;
constexpr unsigned NIBBLE_BITS = 4;
constexpr unsigned NIBBLE_MASK = 0x0f;
constexpr size_t DIGEST_HEX_BYTES = 65; /* two characters for each byte and the ending NUL */

/* How far back the message schedule looks for each of its terms. */
constexpr size_t SCHEDULE_BACK_SIGMA0 = 15;
constexpr size_t SCHEDULE_BACK_SIGMA1 = 2;
constexpr size_t SCHEDULE_BACK_WORD = 16;
constexpr size_t SCHEDULE_BACK_ADD = 7;

/* The rotations and shifts of the four mixing functions, two rotations and one more step. */
constexpr unsigned SCHEDULE0_ROTATE_A = 7;
constexpr unsigned SCHEDULE0_ROTATE_B = 18;
constexpr unsigned SCHEDULE0_SHIFT = 3;
constexpr unsigned SCHEDULE1_ROTATE_A = 17;
constexpr unsigned SCHEDULE1_ROTATE_B = 19;
constexpr unsigned SCHEDULE1_SHIFT = 10;
constexpr unsigned ROUND0_ROTATE_A = 2;
constexpr unsigned ROUND0_ROTATE_B = 13;
constexpr unsigned ROUND0_ROTATE_C = 22;
constexpr unsigned ROUND1_ROTATE_A = 6;
constexpr unsigned ROUND1_ROTATE_B = 11;
constexpr unsigned ROUND1_ROTATE_C = 25;

/** The places of the eight working words of a block, in the order of the standard. */
enum { WORK_A, WORK_B, WORK_C, WORK_D, WORK_E, WORK_F, WORK_G, WORK_H };

/** A SHA-256 stream: the state, the part block and the bytes taken so far. */
typedef struct Sha {
    uint32_t h[SHA_STATE_WORDS];
    uint8_t block[SHA_BLOCK_BYTES];
    size_t used;
    uint64_t total;
} Sha;

static const uint32_t kRound[SHA_ROUNDS] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

/** Rotates a 32 bit word right by n bits. */
static uint32_t rotr(uint32_t x, unsigned n) {
    return (x >> n) | (x << (WORD_BITS - n));
}

/** Sets the stream to the start values of the standard. */
static void sha_init(Sha *s) {
    static const uint32_t start[SHA_STATE_WORDS] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                                    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, start, sizeof(start));
    s->used = 0;
    s->total = 0;
}

/** Expands one block into the message schedule, reading its words big endian. */
static void sha_schedule(uint32_t w[SHA_ROUNDS], const uint8_t *p) {
    for (size_t i = 0; i < SHA_BLOCK_WORDS; i++) {
        w[i] = 0;
        for (size_t k = 0; k < SHA_WORD_BYTES; k++) {
            w[i] = (w[i] << BYTE_BITS) | (uint32_t)p[i * SHA_WORD_BYTES + k];
        }
    }
    for (size_t i = SHA_BLOCK_WORDS; i < SHA_ROUNDS; i++) {
        uint32_t x = w[i - SCHEDULE_BACK_SIGMA0];
        uint32_t y = w[i - SCHEDULE_BACK_SIGMA1];
        uint32_t s0 =
            rotr(x, SCHEDULE0_ROTATE_A) ^ rotr(x, SCHEDULE0_ROTATE_B) ^ (x >> SCHEDULE0_SHIFT);
        uint32_t s1 =
            rotr(y, SCHEDULE1_ROTATE_A) ^ rotr(y, SCHEDULE1_ROTATE_B) ^ (y >> SCHEDULE1_SHIFT);
        w[i] = w[i - SCHEDULE_BACK_WORD] + s0 + w[i - SCHEDULE_BACK_ADD] + s1;
    }
}

/** One compression round: every word moves down one place, and two take new values. */
static void sha_round(uint32_t v[SHA_STATE_WORDS], uint32_t key_and_word) {
    uint32_t a = v[WORK_A];
    uint32_t e = v[WORK_E];
    uint32_t sum1 = rotr(e, ROUND1_ROTATE_A) ^ rotr(e, ROUND1_ROTATE_B) ^ rotr(e, ROUND1_ROTATE_C);
    uint32_t choose = (e & v[WORK_F]) ^ (~e & v[WORK_G]);
    uint32_t sum0 = rotr(a, ROUND0_ROTATE_A) ^ rotr(a, ROUND0_ROTATE_B) ^ rotr(a, ROUND0_ROTATE_C);
    uint32_t majority = (a & v[WORK_B]) ^ (a & v[WORK_C]) ^ (v[WORK_B] & v[WORK_C]);
    uint32_t t1 = v[WORK_H] + sum1 + choose + key_and_word;
    memmove(&v[WORK_B], &v[WORK_A], (SHA_STATE_WORDS - 1) * sizeof(v[0]));
    v[WORK_E] += t1;
    v[WORK_A] = t1 + sum0 + majority;
}

/** Folds one full block into the state. */
static void sha_block(Sha *s, const uint8_t *p) {
    uint32_t w[SHA_ROUNDS];
    sha_schedule(w, p);
    uint32_t v[SHA_STATE_WORDS];
    memcpy(v, s->h, sizeof(v));
    for (size_t i = 0; i < SHA_ROUNDS; i++) {
        sha_round(v, kRound[i] + w[i]);
    }
    for (size_t i = 0; i < SHA_STATE_WORDS; i++) {
        s->h[i] += v[i];
    }
}

/** Adds bytes to the stream and compresses every block that fills. */
static void sha_update(Sha *s, const void *data, size_t size) {
    const uint8_t *p = (const uint8_t *)data;
    s->total += size;
    while (size > 0) {
        size_t take = SHA_BLOCK_BYTES - s->used;
        take = take < size ? take : size;
        memcpy(s->block + s->used, p, take);
        s->used += take;
        p += take;
        size -= take;
        if (s->used == SHA_BLOCK_BYTES) {
            sha_block(s, s->block);
            s->used = 0;
        }
    }
}

/** Pads the stream with its bit length and writes the digest. */
static void sha_final(Sha *s, MoTechDigest *out) {
    uint64_t bits = s->total * BYTE_BITS;
    static const uint8_t pad = SHA_PAD_BYTE;
    static const uint8_t zero = 0;
    sha_update(s, &pad, 1);
    while (s->used != SHA_LENGTH_OFFSET) {
        sha_update(s, &zero, 1);
    }
    uint8_t len[SHA_LENGTH_BYTES];
    for (size_t i = 0; i < SHA_LENGTH_BYTES; i++) {
        len[i] = (uint8_t)(bits >> (BYTE_BITS * (SHA_LENGTH_BYTES - 1 - i)));
    }
    sha_update(s, len, sizeof(len));
    for (size_t i = 0; i < sizeof(out->bytes); i++) {
        size_t shift = BYTE_BITS * (SHA_WORD_BYTES - 1 - i % SHA_WORD_BYTES);
        out->bytes[i] = (uint8_t)(s->h[i / SHA_WORD_BYTES] >> shift);
    }
}

void motech_pack_sha256(const void *data, size_t size, MoTechDigest *out) {
    if (!out) {
        return;
    }
    Sha s;
    sha_init(&s);
    if (data && size > 0) {
        sha_update(&s, data, size);
    }
    sha_final(&s, out);
}

void motech_pack_digest_hex(const MoTechDigest *digest, char out[DIGEST_HEX_BYTES]) {
    static const char hex[] = "0123456789abcdef";
    if (!digest || !out) {
        return;
    }
    for (size_t i = 0; i < sizeof(digest->bytes); i++) {
        out[i * 2] = hex[digest->bytes[i] >> NIBBLE_BITS];
        out[i * 2 + 1] = hex[digest->bytes[i] & NIBBLE_MASK];
    }
    out[DIGEST_HEX_BYTES - 1] = 0;
}

bool motech_pack_digest_equal(const MoTechDigest *a, const MoTechDigest *b) {
    if (!a || !b) {
        return false;
    }
    uint32_t diff = 0;
    for (size_t i = 0; i < sizeof(a->bytes); i++) {
        diff |= (uint32_t)a->bytes[i] ^ (uint32_t)b->bytes[i];
    }
    return diff == 0;
}

/** The running digest of a VFS and the first error it met. */
typedef struct Manifest {
    const MoTechVfs *vfs;
    Sha sha;
    int status;
} Manifest;

/** Adds the path and content digest of one visible file to the manifest. */
static void manifest_entry(void *user, const char *path, size_t layer) {
    Manifest *m = (Manifest *)user;
    (void)layer;
    if (m->status != MOTECH_OK) {
        return;
    }
    void *data = nullptr;
    size_t size = 0;
    m->status = motech_vfs_read(m->vfs, path, &data, &size);
    if (m->status != MOTECH_OK) {
        return;
    }
    MoTechDigest file;
    motech_pack_sha256(data, size, &file);
    motech_vfs_free(data);
    static const uint8_t zero = 0;
    sha_update(&m->sha, path, strlen(path));
    sha_update(&m->sha, &zero, 1);
    sha_update(&m->sha, file.bytes, sizeof(file.bytes));
}

int motech_vfs_manifest(const MoTechVfs *vfs, MoTechDigest *out) {
    if (!vfs || !out) {
        return MOTECH_ERR_INVALID;
    }
    Manifest m = {.vfs = vfs, .status = MOTECH_OK};
    sha_init(&m.sha);
    int rc = motech_vfs_list(vfs, nullptr, manifest_entry, &m);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (m.status != MOTECH_OK) {
        return m.status;
    }
    sha_final(&m.sha, out);
    return MOTECH_OK;
}

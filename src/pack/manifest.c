#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "motech/pack.h"

/**
 * @module The SHA-256 digest and the content manifest of the visible files. The digest MUST NOT
 * depend on the names or the order of the layers.
 */

/* SHA-256 as in FIPS 180-4, with a streaming context for the manifest. */

typedef struct Sha {
    uint32_t h[8];
    uint8_t block[64];
    size_t used;
    uint64_t total;
} Sha;

static const uint32_t kRound[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

static uint32_t rotr(uint32_t x, unsigned n) {
    return (x >> n) | (x << (32u - n));
}

static void sha_init(Sha *s) {
    static const uint32_t start[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, start, sizeof(start));
    s->used = 0;
    s->total = 0;
}

static void sha_block(Sha *s, const uint8_t *p) {
    uint32_t w[64];
    for (size_t i = 0; i < 16; i++) {
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
               ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
    }
    for (size_t i = 16; i < 64; i++) {
        uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = s->h[0];
    uint32_t b = s->h[1];
    uint32_t c = s->h[2];
    uint32_t d = s->h[3];
    uint32_t e = s->h[4];
    uint32_t f = s->h[5];
    uint32_t g = s->h[6];
    uint32_t h = s->h[7];
    for (size_t i = 0; i < 64; i++) {
        uint32_t t1 =
            h + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + kRound[i] + w[i];
        uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    s->h[0] += a;
    s->h[1] += b;
    s->h[2] += c;
    s->h[3] += d;
    s->h[4] += e;
    s->h[5] += f;
    s->h[6] += g;
    s->h[7] += h;
}

static void sha_update(Sha *s, const void *data, size_t size) {
    const uint8_t *p = (const uint8_t *)data;
    s->total += size;
    while (size > 0) {
        size_t take = 64 - s->used;
        take = take < size ? take : size;
        memcpy(s->block + s->used, p, take);
        s->used += take;
        p += take;
        size -= take;
        if (s->used == 64) {
            sha_block(s, s->block);
            s->used = 0;
        }
    }
}

static void sha_final(Sha *s, MoTechDigest *out) {
    uint64_t bits = s->total * 8u;
    static const uint8_t pad = 0x80;
    static const uint8_t zero = 0;
    sha_update(s, &pad, 1);
    while (s->used != 56) {
        sha_update(s, &zero, 1);
    }
    uint8_t len[8];
    for (size_t i = 0; i < 8; i++) {
        len[i] = (uint8_t)(bits >> (56u - 8u * i));
    }
    sha_update(s, len, 8);
    for (size_t i = 0; i < 8; i++) {
        out->bytes[i * 4] = (uint8_t)(s->h[i] >> 24);
        out->bytes[i * 4 + 1] = (uint8_t)(s->h[i] >> 16);
        out->bytes[i * 4 + 2] = (uint8_t)(s->h[i] >> 8);
        out->bytes[i * 4 + 3] = (uint8_t)s->h[i];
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

void motech_pack_digest_hex(const MoTechDigest *digest, char out[65]) {
    static const char hex[] = "0123456789abcdef";
    if (!digest || !out) {
        return;
    }
    for (size_t i = 0; i < 32; i++) {
        out[i * 2] = hex[digest->bytes[i] >> 4];
        out[i * 2 + 1] = hex[digest->bytes[i] & 15u];
    }
    out[64] = 0;
}

bool motech_pack_digest_equal(const MoTechDigest *a, const MoTechDigest *b) {
    if (!a || !b) {
        return false;
    }
    uint32_t diff = 0;
    for (size_t i = 0; i < 32; i++) {
        diff |= (uint32_t)a->bytes[i] ^ (uint32_t)b->bytes[i];
    }
    return diff == 0;
}

typedef struct Manifest {
    const MoTechVfs *vfs;
    Sha sha;
    int status;
} Manifest;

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

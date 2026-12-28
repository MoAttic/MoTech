/* The cursor of the light files: little endian binary and one strict form of JSON. */
#include "codec.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "motech/text.h"

/** The version, widths and bases of both forms. */
enum : uint32_t {
    MAGIC_BYTES = 4,
    BYTE_BITS = 8,
    WORD_BYTES = 4,
    LONG_BYTES = 8,
    HEX_DIGITS = 16,
    HEX_BITS = 4,
    DECIMAL = 10,
    TOKEN_CAP = 64,
    B64_GROUP = 3,
    B64_CHARS = 4,
    B64_BITS = 6
};

static const char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static const char kHex[] = "0123456789abcdef";
static const char kNumberChars[] = "0123456789+-.eE";
static const char kFormatKey[] = "format";

/** Tells whether nothing has failed yet. */
static bool ok(const MoTechLightCodec *c) {
    return c->status == MOTECH_OK;
}

/** Keeps the first failure. */
static void fail(MoTechLightCodec *c, int status) {
    if (ok(c)) {
        c->status = status;
    }
}

/** Appends bytes, or only counts them without an output buffer. */
static void put(MoTechLightCodec *c, const void *bytes, size_t n) {
    if (!ok(c)) {
        return;
    }
    if (c->out != nullptr && n <= c->size - c->pos) {
        memcpy(c->out + c->pos, bytes, n);
    } else if (c->out != nullptr) {
        fail(c, MOTECH_ERR_FULL);
    }
    c->pos += n;
}

/** Appends a terminated string without its NUL. */
static void put_text(MoTechLightCodec *c, const char *text) {
    put(c, text, strlen(text));
}

/** Passes n bytes of the input and returns them, or nullptr when fewer are left. */
static const uint8_t *take(MoTechLightCodec *c, size_t n) {
    if (!ok(c) || n > c->size - c->pos) {
        fail(c, MOTECH_ERR_FORMAT);
        return nullptr;
    }
    const uint8_t *at = c->in + c->pos;
    c->pos += n;
    return at;
}

/** Tells whether the next byte of the input is one of the set. */
static bool next_is(const MoTechLightCodec *c, const char *set) {
    if (c->pos >= c->size || c->in[c->pos] == 0) {
        return false;
    }
    return strchr(set, c->in[c->pos]) != nullptr;
}

/** Passes the white space of JSON. */
static void skip_space(MoTechLightCodec *c) {
    while (next_is(c, " \t\r\n")) {
        c->pos++;
    }
}

/** Passes one mark of JSON, which must be there. */
static void expect(MoTechLightCodec *c, char mark) {
    skip_space(c);
    const uint8_t *at = take(c, 1);
    if (at != nullptr && *at != (uint8_t)mark) {
        fail(c, MOTECH_ERR_FORMAT);
    }
}

void motech_light_codec_mark(MoTechLightCodec *c, char mark) {
    if (!c->json) {
        return;
    }
    bool opens = mark == '{' || mark == '[';
    if (c->in != nullptr) {
        expect(c, mark);
    } else {
        put(c, &mark, 1);
    }
    c->comma = !opens;
}

/** Reads a JSON string without escapes, at most cap - 1 characters. */
static void read_text(MoTechLightCodec *c, char *text, size_t cap) {
    size_t used = 0;
    text[0] = 0;
    expect(c, '"');
    for (const uint8_t *at = take(c, 1); at != nullptr && *at != '"'; at = take(c, 1)) {
        if (*at == '\\' || used + 1 >= cap) {
            fail(c, MOTECH_ERR_FORMAT);
            return;
        }
        text[used++] = (char)*at;
        text[used] = 0;
    }
}

/** Writes a string that needs no escape. */
static void write_text(MoTechLightCodec *c, const char *text) {
    put_text(c, "\"");
    put_text(c, text);
    put_text(c, "\"");
}

void motech_light_codec_item(MoTechLightCodec *c, uint32_t index) {
    if (!c->json || index == 0) {
        return;
    }
    if (c->in != nullptr) {
        expect(c, ',');
    } else {
        put_text(c, ",");
    }
}

void motech_light_codec_key(MoTechLightCodec *c, const char *key) {
    if (!c->json) {
        return;
    }
    motech_light_codec_item(c, c->comma ? 1 : 0);
    if (c->in != nullptr) {
        char found[TOKEN_CAP];
        read_text(c, found, sizeof found);
        if (ok(c) && strcmp(found, key) != 0) {
            fail(c, MOTECH_ERR_FORMAT);
        }
        expect(c, ':');
    } else {
        write_text(c, key);
        put_text(c, ":");
    }
    c->comma = true;
}

/** Passes a little endian integer of the binary form. */
static void binary_int(MoTechLightCodec *c, uint64_t *value, uint32_t bytes) {
    uint8_t raw[LONG_BYTES] = {0};
    if (c->in == nullptr) {
        for (uint32_t i = 0; i < bytes; i++) {
            raw[i] = (uint8_t)(*value >> (i * BYTE_BITS));
        }
        put(c, raw, bytes);
        return;
    }
    const uint8_t *at = take(c, bytes);
    *value = 0;
    for (uint32_t i = 0; at != nullptr && i < bytes; i++) {
        *value |= (uint64_t)at[i] << (i * BYTE_BITS);
    }
}

/** Gathers the characters of a JSON number, which starts with a sign or a digit. */
static void read_number(MoTechLightCodec *c, char *token, size_t cap) {
    size_t used = 0;
    skip_space(c);
    while (used + 1 < cap && next_is(c, kNumberChars)) {
        token[used++] = (char)c->in[c->pos++];
    }
    token[used] = 0;
    bool digit = token[0] >= '0' && token[0] <= '9';
    if (!digit && token[0] != '-') {
        fail(c, MOTECH_ERR_FORMAT);
    }
}

/** Reads an unsigned integer of decimal digits alone. */
static uint32_t read_u32(MoTechLightCodec *c) {
    char token[TOKEN_CAP];
    read_number(c, token, sizeof token);
    uint64_t value = 0;
    for (const char *p = token; ok(c) && *p != 0; p++) {
        bool digit = *p >= '0' && *p <= '9';
        value = value * DECIMAL + (digit ? (uint64_t)(*p - '0') : 0);
        if (!digit || value > UINT32_MAX) {
            fail(c, MOTECH_ERR_FORMAT);
        }
    }
    return ok(c) ? (uint32_t)value : 0;
}

/** Writes an unsigned integer in decimal digits. */
static void write_u32(MoTechLightCodec *c, uint32_t value) {
    char token[TOKEN_CAP];
    if (motech_text_format(token, sizeof token, "%u", (unsigned)value) != MOTECH_OK) {
        fail(c, MOTECH_ERR_FORMAT);
        return;
    }
    put_text(c, token);
}

void motech_light_codec_element(MoTechLightCodec *c, uint32_t *value) {
    if (c->json && c->in != nullptr) {
        *value = read_u32(c);
        return;
    }
    if (c->json) {
        write_u32(c, *value);
        return;
    }
    uint64_t wide = *value;
    binary_int(c, &wide, WORD_BYTES);
    *value = (uint32_t)wide;
}

void motech_light_codec_u32(MoTechLightCodec *c, const char *key, uint32_t *value) {
    motech_light_codec_key(c, key);
    motech_light_codec_element(c, value);
}

void motech_light_codec_count(MoTechLightCodec *c, const char *key, uint32_t *value, uint32_t max) {
    motech_light_codec_u32(c, key, value);
    if (*value > max) {
        fail(c, MOTECH_ERR_FORMAT);
    }
    if (!ok(c)) {
        *value = 0;
    }
}

/** Writes or reads the 16 lowercase hex digits of a 64 bit value. */
static void json_u64(MoTechLightCodec *c, uint64_t *value) {
    char text[HEX_DIGITS + 2] = {0};
    if (c->in == nullptr) {
        for (uint32_t i = 0; i < HEX_DIGITS; i++) {
            text[i] = kHex[*value >> ((HEX_DIGITS - 1 - i) * HEX_BITS) & (HEX_DIGITS - 1)];
        }
        write_text(c, text);
        return;
    }
    read_text(c, text, sizeof text);
    *value = 0;
    for (uint32_t i = 0; ok(c) && i < HEX_DIGITS; i++) {
        const char *digit = text[i] != 0 ? strchr(kHex, text[i]) : nullptr;
        if (digit == nullptr) {
            fail(c, MOTECH_ERR_FORMAT);
            return;
        }
        *value = *value << HEX_BITS | (uint64_t)(digit - kHex);
    }
}

void motech_light_codec_u64(MoTechLightCodec *c, const char *key, uint64_t *value) {
    motech_light_codec_key(c, key);
    if (c->json) {
        json_u64(c, value);
    } else {
        binary_int(c, value, LONG_BYTES);
    }
}

/** Writes nine digits, which give every float back bit for bit, or reads a finite float. */
static void json_float(MoTechLightCodec *c, float *value) {
    char token[TOKEN_CAP];
    if (c->in == nullptr) {
        if (motech_text_format(token, sizeof token, "%.9g", (double)*value) != MOTECH_OK) {
            fail(c, MOTECH_ERR_FORMAT);
            return;
        }
        put_text(c, token);
        return;
    }
    read_number(c, token, sizeof token);
    char *end = token;
    float read = ok(c) ? strtof(token, &end) : 0.0f;
    if (*end != 0 || !isfinite(read)) {
        fail(c, MOTECH_ERR_FORMAT);
    }
    *value = read;
}

/** Passes one float, as its bits in the binary form. */
static void value_float(MoTechLightCodec *c, float *value) {
    if (c->json) {
        json_float(c, value);
        return;
    }
    uint32_t bits;
    static_assert(sizeof bits == sizeof *value);
    memcpy(&bits, value, sizeof bits);
    motech_light_codec_element(c, &bits);
    memcpy(value, &bits, sizeof bits);
}

void motech_light_codec_floats(MoTechLightCodec *c, const char *key, float *values,
                               uint32_t count) {
    motech_light_codec_key(c, key);
    if (count > 1) {
        motech_light_codec_mark(c, '[');
    }
    for (uint32_t i = 0; i < count; i++) {
        motech_light_codec_item(c, i);
        value_float(c, &values[i]);
    }
    if (count > 1) {
        motech_light_codec_mark(c, ']');
    }
}

void motech_light_codec_u32s(MoTechLightCodec *c, const char *key, uint32_t *values,
                             uint32_t count) {
    motech_light_codec_key(c, key);
    motech_light_codec_mark(c, '[');
    for (uint32_t i = 0; i < count && ok(c); i++) {
        motech_light_codec_item(c, i);
        motech_light_codec_element(c, &values[i]);
    }
    motech_light_codec_mark(c, ']');
}

void motech_light_codec_named(MoTechLightCodec *c, const char *key, uint32_t *value,
                              const char *const *names, uint32_t name_count) {
    motech_light_codec_key(c, key);
    if (!c->json) {
        motech_light_codec_element(c, value);
    } else if (c->in == nullptr) {
        write_text(c, *value < name_count ? names[*value] : "");
    } else {
        char found[TOKEN_CAP];
        read_text(c, found, sizeof found);
        uint32_t at = 0;
        while (at < name_count && strcmp(names[at], found) != 0) {
            at++;
        }
        *value = at;
    }
    if (ok(c) && *value >= name_count) {
        fail(c, MOTECH_ERR_FORMAT);
    }
}

/** Writes bytes as a padded base64 string. */
static void write_base64(MoTechLightCodec *c, const uint8_t *in, uint32_t count) {
    put_text(c, "\"");
    for (uint32_t i = 0; i < count && ok(c); i += B64_GROUP) {
        uint32_t left = count - i < B64_GROUP ? count - i : B64_GROUP;
        uint32_t group = 0;
        for (uint32_t b = 0; b < B64_GROUP; b++) {
            group = group << BYTE_BITS | (b < left ? (uint32_t)in[i + b] : 0U);
        }
        char text[B64_CHARS];
        for (uint32_t k = 0; k < B64_CHARS; k++) {
            uint32_t shift = (B64_CHARS - 1 - k) * B64_BITS;
            text[k] = k <= left ? kBase64[group >> shift & (sizeof kBase64 - 2)] : '=';
        }
        put(c, text, sizeof text);
    }
    put_text(c, "\"");
}

/** Decodes four characters into left bytes. Padding and spare bits must be exact. */
static uint32_t read_group(MoTechLightCodec *c, uint32_t left) {
    const uint8_t *at = take(c, B64_CHARS);
    uint32_t group = 0;
    for (uint32_t k = 0; at != nullptr && k < B64_CHARS; k++) {
        const char *digit = at[k] != 0 ? strchr(kBase64, at[k]) : nullptr;
        bool padded = k > left;
        if (padded ? at[k] != '=' : digit == nullptr) {
            fail(c, MOTECH_ERR_FORMAT);
            return 0;
        }
        group = group << B64_BITS | (padded ? 0 : (uint32_t)(digit - kBase64));
    }
    uint32_t spare = (B64_GROUP - left) * BYTE_BITS;
    if ((group & ((1u << spare) - 1)) != 0) {
        fail(c, MOTECH_ERR_FORMAT);
    }
    return group;
}

/** Reads a base64 string that holds exactly count bytes. */
static void read_base64(MoTechLightCodec *c, uint8_t *out, uint32_t count) {
    expect(c, '"');
    for (uint32_t i = 0; i < count && ok(c); i += B64_GROUP) {
        uint32_t left = count - i < B64_GROUP ? count - i : B64_GROUP;
        uint32_t group = read_group(c, left);
        for (uint32_t b = 0; out != nullptr && b < left; b++) {
            out[i + b] = (uint8_t)(group >> ((B64_GROUP - 1 - b) * BYTE_BITS));
        }
    }
    const uint8_t *close = take(c, 1);
    if (close != nullptr && *close != '"') {
        fail(c, MOTECH_ERR_FORMAT);
    }
}

void motech_light_codec_bytes(MoTechLightCodec *c, const char *key, const uint8_t *in, uint8_t *out,
                              uint32_t count) {
    motech_light_codec_key(c, key);
    if (c->json) {
        if (c->in == nullptr) {
            write_base64(c, in, count);
        } else {
            read_base64(c, out, count);
        }
        return;
    }
    if (c->in == nullptr) {
        put(c, in, count);
        return;
    }
    const uint8_t *at = take(c, count);
    if (at != nullptr && out != nullptr) {
        memcpy(out, at, count);
    }
}

void *motech_light_codec_alloc(MoTechLightCodec *c, uint32_t count, size_t size) {
    constexpr size_t align = alignof(max_align_t);
    if (!ok(c)) {
        return nullptr;
    }
    size_t at = c->used;
    c->used += ((size_t)count * size + align - 1) / align * align;
    return c->arena != nullptr ? c->arena + at : nullptr;
}

/** Passes the "format" member of JSON, which is the family, a slash and the version. */
static void json_format(MoTechLightCodec *c, const char *family, uint32_t version) {
    char wanted[TOKEN_CAP];
    char found[TOKEN_CAP];
    if (motech_text_format(wanted, sizeof wanted, "%s/%u", family, (unsigned)version) !=
        MOTECH_OK) {
        fail(c, MOTECH_ERR_FORMAT);
        return;
    }
    motech_light_codec_mark(c, '{');
    motech_light_codec_key(c, kFormatKey);
    if (c->in == nullptr) {
        write_text(c, wanted);
        return;
    }
    read_text(c, found, sizeof found);
    if (!ok(c) || strcmp(found, wanted) == 0) {
        return;
    }
    size_t stem = strlen(family);
    bool same_family = strncmp(found, family, stem) == 0 && found[stem] == '/';
    fail(c, same_family ? MOTECH_ERR_VERSION : MOTECH_ERR_FORMAT);
}

void motech_light_codec_begin(MoTechLightCodec *c, const char magic[4], const char *family,
                              uint32_t version) {
    if (c->json) {
        json_format(c, family, version);
        return;
    }
    uint32_t stored = version;
    if (c->in == nullptr) {
        put(c, magic, MAGIC_BYTES);
        motech_light_codec_element(c, &stored);
        return;
    }
    const uint8_t *found = take(c, MAGIC_BYTES);
    if (found != nullptr && memcmp(found, magic, MAGIC_BYTES) != 0) {
        fail(c, MOTECH_ERR_FORMAT);
    }
    motech_light_codec_element(c, &stored);
    if (ok(c) && stored != version) {
        fail(c, MOTECH_ERR_VERSION);
    }
}

void motech_light_codec_finish(MoTechLightCodec *c) {
    motech_light_codec_mark(c, '}');
    if (c->in == nullptr) {
        return;
    }
    if (c->json) {
        skip_space(c);
    }
    if (ok(c) && c->pos != c->size) {
        fail(c, MOTECH_ERR_FORMAT);
    }
}

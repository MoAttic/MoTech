#include "motech/utf8.h"

#include <string.h>

/** The range of a byte that follows the first byte of a character. */
enum : unsigned char { NEXT_LOW = 0x80, NEXT_HIGH = 0xBF };

/**
 * One row of the table of RFC 3629: the first bytes it covers, the length of their character and
 * the range of its second byte, which shuts out overlong forms, surrogates and too high values.
 */
typedef struct Lead {
    unsigned char first, last;
    unsigned char size;
    unsigned char low, high;
} Lead;

static const Lead LEADS[] = {
    {0x01, 0x7F, 1, NEXT_LOW, NEXT_HIGH}, {0xC2, 0xDF, 2, NEXT_LOW, NEXT_HIGH},
    {0xE0, 0xE0, 3, 0xA0, NEXT_HIGH},     {0xE1, 0xEC, 3, NEXT_LOW, NEXT_HIGH},
    {0xED, 0xED, 3, NEXT_LOW, 0x9F},      {0xEE, 0xEF, 3, NEXT_LOW, NEXT_HIGH},
    {0xF0, 0xF0, 4, 0x90, NEXT_HIGH},     {0xF1, 0xF3, 4, NEXT_LOW, NEXT_HIGH},
    {0xF4, 0xF4, 4, NEXT_LOW, 0x8F},
};

/** Finds the row of a first byte, or null for a byte that starts no character. */
static const Lead *lead_of(unsigned char byte) {
    for (size_t i = 0; i < sizeof(LEADS) / sizeof(LEADS[0]); i++) {
        if (byte >= LEADS[i].first && byte <= LEADS[i].last) {
            return &LEADS[i];
        }
    }
    return nullptr;
}

/** Tells whether a byte lies in a range. */
static bool within(unsigned char byte, unsigned char low, unsigned char high) {
    return byte >= low && byte <= high;
}

/** Returns the length of the whole character at the start of the bytes, or 0 when there is none. */
static size_t character_size(const unsigned char *bytes, size_t size) {
    const Lead *lead = lead_of(bytes[0]);
    if (!lead || lead->size > size) {
        return 0;
    }
    if (lead->size > 1 && !within(bytes[1], lead->low, lead->high)) {
        return 0;
    }
    for (size_t i = 2; i < lead->size; i++) {
        if (!within(bytes[i], NEXT_LOW, NEXT_HIGH)) {
            return 0;
        }
    }
    return lead->size;
}

/** The bits of a code point in a byte behind the first, and those of a first byte before its mark.
 */
constexpr unsigned NEXT_BITS = 6;
constexpr uint32_t NEXT_MASK = 0x3F;
constexpr uint32_t LEAD_MASK = 0x7F;

uint32_t motech_utf8_next(const char *bytes, size_t size, size_t *at) {
    const unsigned char *text = (const unsigned char *)bytes + *at;
    const size_t step = character_size(text, size - *at);
    if (step == 0) {
        ++*at;
        return MOTECH_UTF8_BROKEN;
    }
    *at += step;
    uint32_t code = step == 1 ? text[0] : text[0] & (LEAD_MASK >> step);
    for (size_t i = 1; i < step; i++) {
        code = code << NEXT_BITS | (text[i] & NEXT_MASK);
    }
    return code;
}

bool motech_utf8_valid(const char *bytes, size_t size) {
    if (!bytes) {
        return size == 0;
    }
    size_t at = 0;
    while (at < size) {
        const size_t step = character_size((const unsigned char *)bytes + at, size - at);
        if (step == 0) {
            return false;
        }
        at += step;
    }
    return true;
}

int motech_utf8_view(const char *bytes, size_t size, MoTechUtf8 *out) {
    if (!bytes || !out) {
        return MOTECH_ERR_INVALID;
    }
    if (!motech_utf8_valid(bytes, size)) {
        return MOTECH_ERR_FORMAT;
    }
    *out = (MoTechUtf8){.utf8_bytes = bytes, .utf8_size = size};
    return MOTECH_OK;
}

int motech_utf8_copy(MoTechUtf8 text, char *out, size_t cap) {
    if (!out) {
        return MOTECH_ERR_INVALID;
    }
    if (text.utf8_size >= cap) {
        return MOTECH_ERR_FULL;
    }
    if (text.utf8_size > 0) {
        memcpy(out, text.utf8_bytes, text.utf8_size);
    }
    out[text.utf8_size] = 0;
    return MOTECH_OK;
}

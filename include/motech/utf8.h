#ifndef MOTECH_UTF8_H
#define MOTECH_UTF8_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The stored form of a logical string, such as a name or a label. Its bytes are UTF-8 and
 * pass through unchanged. How a title draws or saves them is code of that title. motech_guard holds
 * this boundary with its rule boundary.utf8-passthrough.
 */

/**
 * A view of one logical string.
 * @behavior Names utf8_size bytes of UTF-8 that belong to the caller. It needs no terminator.
 * @invariant motech_utf8_view alone builds one that holds text, and {} is the empty one. Nothing
 * writes its members. The bytes outlive the view and stay unchanged.
 */
typedef struct MoTechUtf8 {
    const char *utf8_bytes MOTECH_COUNTED_BY(utf8_size);
    size_t utf8_size;
} MoTechUtf8;

/**
 * Tells whether bytes are UTF-8 text.
 * @behavior Returns true for whole characters as RFC 3629 encodes them, and for no bytes at all.
 * @invariant An overlong form, a surrogate, a value above U+10FFFF, a cut character and a NUL byte
 * give false, as does a null pointer with a size.
 */
[[nodiscard]] bool motech_utf8_valid(const char *bytes, size_t size);

/** What a byte that belongs to no character reads as. No character has this number. */
#define MOTECH_UTF8_BROKEN UINT32_MAX

/**
 * Reads the next code point of text that may be broken, such as a file name.
 * @behavior Returns the code point at *at and moves *at behind it. A byte that starts no whole
 * character gives MOTECH_UTF8_BROKEN and moves it by one, so the text behind it still reads.
 * @invariant *at is less than size. A NUL byte is broken, as in motech_utf8_valid.
 */
[[nodiscard]] uint32_t motech_utf8_next(MOTECH_NONNULL(const char *) bytes, size_t size,
                                        MOTECH_NONNULL(size_t *) at);

/**
 * Takes bytes as a logical string.
 * @behavior Writes a view of the same bytes. Nothing is converted, trimmed or normalized.
 * @invariant Returns MOTECH_ERR_FORMAT for bytes that motech_utf8_valid refuses and
 * MOTECH_ERR_INVALID for a null argument. A refused call leaves the view as it was.
 */
[[nodiscard]] int motech_utf8_view(const char *bytes, size_t size, MoTechUtf8 *out);

/**
 * Keeps a logical string in a buffer of the caller.
 * @behavior Writes every byte of the text and one NUL byte.
 * @invariant Returns MOTECH_ERR_FULL when cap does not hold both and MOTECH_ERR_INVALID without a
 * buffer. A refused call writes nothing, so a character is never cut.
 */
[[nodiscard]] int motech_utf8_copy(MoTechUtf8 text, char *out, size_t cap);

#endif

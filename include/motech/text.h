#ifndef MOTECH_TEXT_H
#define MOTECH_TEXT_H

#include <stddef.h>

#include "motech/status.h"

/**
 * @module Bounded text formatting that never loses a cut in silence. A value goes through the
 * checked call. A line that a person reads goes through the message call, which marks its cut.
 */

/**
 * Writes a value that must be whole.
 * @behavior Formats as printf does into cap bytes and returns MOTECH_OK, MOTECH_ERR_FULL when the
 * text does not fit, MOTECH_ERR_FORMAT when it cannot be formatted, or MOTECH_ERR_INVALID without
 * a buffer.
 * @invariant A written buffer is terminated. The caller MUST NOT use it unless the call succeeds.
 */
[[nodiscard]] [[gnu::format(gnu_printf, 3, 4)]] int motech_text_format(char *out, size_t cap,
                                                                       const char *fmt, ...);

/**
 * Writes a line for a log, a console or a screen.
 * @behavior Formats as printf does into cap bytes. A line that does not fit ends in three dots and
 * a line that cannot be formatted becomes a question mark.
 * @invariant The buffer is terminated. With no buffer or no room nothing is written.
 */
[[gnu::format(gnu_printf, 3, 4)]] void motech_text_message(char *out, size_t cap, const char *fmt,
                                                           ...);

#endif

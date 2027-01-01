#include "motech/text.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/** Ends a line that was cut, so its reader knows that text is missing. */
static const char CUT_MARK[] = "...";

/** Stands for a line that the format could not produce. */
static const char BROKEN_MARK[] = "?";

/** Formats into a buffer that has room for its terminator and names what went wrong. */
[[gnu::format(MOTECH_PRINTF_RULES, 3, 0)]] static int format_into(char *out, size_t cap,
                                                                  const char *fmt, va_list args) {
    const int need = vsnprintf(out, cap, fmt, args);
    if (need < 0) {
        out[0] = 0;
        return MOTECH_ERR_FORMAT;
    }
    return (size_t)need < cap ? MOTECH_OK : MOTECH_ERR_FULL;
}

int motech_text_format(char *out, size_t cap, const char *fmt, ...) {
    if (!out || cap == 0) {
        return MOTECH_ERR_INVALID;
    }
    va_list args;
    va_start(args, fmt);
    const int status = format_into(out, cap, fmt, args);
    va_end(args);
    return status;
}

void motech_text_message(char *out, size_t cap, const char *fmt, ...) {
    if (!out || cap == 0) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    const int status = format_into(out, cap, fmt, args);
    va_end(args);
    if (status == MOTECH_ERR_FULL && cap >= sizeof(CUT_MARK)) {
        memcpy(out + cap - sizeof(CUT_MARK), CUT_MARK, sizeof(CUT_MARK));
    } else if (status == MOTECH_ERR_FORMAT && cap >= sizeof(BROKEN_MARK)) {
        memcpy(out, BROKEN_MARK, sizeof(BROKEN_MARK));
    }
}

bool motech_text_ends(const char *text, size_t cap) {
    if (text == nullptr) {
        return false;
    }
    for (size_t i = 0; i < cap; i++) {
        if (text[i] == '\0') {
            return true;
        }
    }
    return false;
}

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include "test_host.h"

void test_format(char *dst, size_t cap, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    const int need = vsnprintf(dst, cap, fmt, args);
    va_end(args);
    if (need < 0 || (size_t)need >= cap) {
        (void)fprintf(stderr, "test text of \"%s\" does not fit %zu bytes\n", fmt, cap);
        exit(1);
    }
}

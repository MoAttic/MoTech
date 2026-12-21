#ifndef MOTECH_CORE_INTERNAL_H
#define MOTECH_CORE_INTERNAL_H

#include <stdlib.h>
#include <string.h>

static inline char *motech_strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) {
        memcpy(p, s, n);
    }
    return p;
}

#endif

#ifndef MOTECH_CORE_INTERNAL_H
#define MOTECH_CORE_INTERNAL_H

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/** Returns a heap copy of a string for the caller to free, or nullptr without memory. */
static inline char *motech_strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) {
        memcpy(p, s, n);
    }
    return p;
}

/** Orders two strings like strcmp does, ignoring case. */
static inline int motech_strcasecmp(const char *a, const char *b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) {
            return ca - cb;
        }
        a++;
        b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

#endif

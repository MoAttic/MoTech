#include "fortified_memchr.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum { OBJECTS = 2 };

static struct {
    uintptr_t start;
    size_t size;
} g_objects[OBJECTS];
static size_t g_count;

void test_bound(const void *object, size_t size) {
    if (g_count >= OBJECTS) {
        abort();
    }
    g_objects[g_count].start = (uintptr_t)object;
    g_objects[g_count].size = size;
    g_count++;
}

void test_unbound(void) {
    g_count = 0;
}

void *test_fortified_memchr(const void *s, int c, size_t n) {
    const uintptr_t at = (uintptr_t)s;
    for (size_t i = 0; i < g_count; i++) {
        const uintptr_t start = g_objects[i].start;
        const size_t size = g_objects[i].size;
        if (at >= start && at - start < size && n > size - (at - start)) {
            (void)fprintf(stderr, "FORTIFY memchr: %zu byte read from %zu byte buffer\n", n,
                          size - (at - start));
            abort();
        }
    }
    const unsigned char *bytes = s;
    for (size_t i = 0; i < n; i++) {
        if (bytes[i] == (unsigned char)c) {
            return (void *)(at + i);
        }
    }
    return nullptr;
}

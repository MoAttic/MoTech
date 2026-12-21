#ifndef MOTECH_TEST_ASSETS_H
#define MOTECH_TEST_ASSETS_H

#include "check.h"

/* Smallest files that pass the canonical header checks. */
static inline void test_write_png(const char *root, const char *rel) {
    static const unsigned char png[33] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0,
                                          13,   'I', 'H', 'D', 'R',  0,    0,    0,    1, 0, 0,
                                          0,    1,   8,   6,   0,    0,    0,    0,    0, 0, 0};
    test_write(root, rel, png, sizeof(png));
}

static inline void test_write_wav(const char *root, const char *rel) {
    static const unsigned char wav[36] = {
        'R', 'I', 'F', 'F', 28, 0, 0,    0,    'W', 'A', 'V',  'E',  'f', 'm', 't', ' ', 16, 0,
        0,   0,   1,   0,   1,  0, 0x44, 0xac, 0,   0,   0x88, 0x58, 1,   0,   2,   0,   16, 0};
    test_write(root, rel, wav, sizeof(wav));
}

static inline void test_write_mid(const char *root, const char *rel) {
    static const unsigned char mid[14] = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96};
    test_write(root, rel, mid, sizeof(mid));
}

#endif

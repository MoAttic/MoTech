#ifndef MOTECH_TEST_WEIRD_H
#define MOTECH_TEST_WEIRD_H

#include <stdint.h>

#include "check.h"

/*
 * Weird arbitrary sizes and rates. Every value a test checks is derived from these by formula,
 * never read from a table of answers, so the math is proven dynamic and free of overflow.
 */
constexpr float WEIRD_MAX_W = 20000.0f;
constexpr float WEIRD_MAX_H = 10984.0f;
constexpr float WEIRD_MID_W = 1337.0f;
constexpr float WEIRD_MID_H = 777.0f;
constexpr float WEIRD_TALL_W = 419.0f;
constexpr float WEIRD_TALL_H = 1999.0f;
constexpr double WEIRD_HZ_HIGH = 984.0;
constexpr double WEIRD_HZ_LOW = 37.0;
constexpr unsigned WEIRD_SURFACES = 3;

/* Relative check: the allowed error grows with the size of the value, as float precision does. */
#define CHECK_REL(a, b, rel)                                                                       \
    CHECK(fabs((double)(a) - (double)(b)) <= (double)(rel) * fmax(1.0, fabs((double)(b))))

/* A float widened on purpose, so strict double promotion warnings stay quiet and honest. */
static inline double wd(float v) {
    return (double)v;
}

static inline uint64_t weird_mix(uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

/* Surface number i: the named weird sizes first, then sizes mixed from i inside the maximum. */
static inline void weird_surface(unsigned i, float *w, float *h) {
    if (i == 0) {
        *w = WEIRD_MAX_W;
        *h = WEIRD_MAX_H;
    } else if (i == 1) {
        *w = WEIRD_MID_W;
        *h = WEIRD_MID_H;
    } else if (i == 2) {
        *w = WEIRD_TALL_W;
        *h = WEIRD_TALL_H;
    } else {
        uint64_t m = weird_mix(i);
        *w = (float)(1 + m % 20000U);
        *h = (float)(1 + (m >> 32) % 10984U);
    }
}

/* A fraction in (0, 1) mixed from n, for alphas and normalized coordinates. */
static inline double weird_fraction(unsigned n) {
    return ((double)(weird_mix(n) >> 11) + 0.5) / 9007199254740992.0;
}

#endif

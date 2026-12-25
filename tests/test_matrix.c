#include "check.h"
#include "matrix.h"

/* The fixture itself: every size is positive, no two entries repeat, and the odd cases are in. */
static int has_size(int width, int height) {
    for (size_t i = 0; i < MATRIX_SIZE_COUNT; i++) {
        if (MATRIX_SIZES[i].width == width && MATRIX_SIZES[i].height == height) {
            return 1;
        }
    }
    return 0;
}

static int has_rate(int rate) {
    for (size_t i = 0; i < MATRIX_RATE_COUNT; i++) {
        if (MATRIX_RATES[i] == rate) {
            return 1;
        }
    }
    return 0;
}

static void test_sizes(void) {
    for (size_t i = 0; i < MATRIX_SIZE_COUNT; i++) {
        CHECK(MATRIX_SIZES[i].width > 0);
        CHECK(MATRIX_SIZES[i].height > 0);
        for (size_t j = i + 1; j < MATRIX_SIZE_COUNT; j++) {
            CHECK(MATRIX_SIZES[i].width != MATRIX_SIZES[j].width ||
                  MATRIX_SIZES[i].height != MATRIX_SIZES[j].height);
        }
    }
    for (unsigned s = 0; s < WEIRD_SURFACES; s++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(s, &w, &h);
        CHECK(has_size((int)w, (int)h));
    }
    CHECK(has_size(7680, 4320));
    CHECK(has_size(320, 240));
}

/* The odd sizes are written out, so a change of the shared numbers never drops them unseen. */
static void test_odd_sizes(void) {
    CHECK(has_size(20000, 10984));
    CHECK(has_size(1337, 777));
    CHECK(has_size(419, 1999));
    CHECK(has_rate(37));
    CHECK(has_rate(984));
    CHECK(!has_size(0, 0));
    CHECK(!has_rate(0));
}

static void test_rates(void) {
    for (size_t i = 0; i < MATRIX_RATE_COUNT; i++) {
        CHECK(MATRIX_RATES[i] > 0);
        for (size_t j = i + 1; j < MATRIX_RATE_COUNT; j++) {
            CHECK(MATRIX_RATES[i] != MATRIX_RATES[j]);
        }
    }
    CHECK(has_rate((int)WEIRD_HZ_LOW));
    CHECK(has_rate((int)WEIRD_HZ_HIGH));
    CHECK(has_rate(30));
    CHECK(has_rate(240));
}

/* A sweep may allocate four bytes a pixel and boot an engine at every entry. */
static void test_entries_are_usable(void) {
    for (size_t i = 0; i < MATRIX_SIZE_COUNT; i++) {
        uint64_t bytes = (uint64_t)MATRIX_SIZES[i].width * (uint64_t)MATRIX_SIZES[i].height * 4u;
        CHECK(bytes <= (uint64_t)INT32_MAX);
    }
    for (size_t i = 0; i < MATRIX_RATE_COUNT; i++) {
        CHECK(MATRIX_RATES[i] <= 1000); /* the most ticks a second that a valid rate has */
    }
}

int main(void) {
    test_begin();
    test_sizes();
    test_rates();
    test_odd_sizes();
    test_entries_are_usable();
    return test_finish();
}

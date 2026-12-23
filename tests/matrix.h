#ifndef MOTECH_TEST_MATRIX_H
#define MOTECH_TEST_MATRIX_H

#include <stddef.h>

#include "weird.h"

/*
 * The shared dynamic stress matrix. Every test that touches a window size or a clock rate sweeps
 * these tables. A test derives its expectation from the width and the height through the viewport
 * functions, and from the rate through the fixed dt, and never stores an expected result per entry.
 * The weird sizes and rates come from weird.h and are never repeated here, so each odd number is
 * written once in the tree.
 */

typedef struct MatrixSize {
    int width;
    int height;
} MatrixSize;

static const MatrixSize MATRIX_SIZES[] = {
    {(int)WEIRD_MAX_W, (int)WEIRD_MAX_H},
    {(int)WEIRD_MID_W, (int)WEIRD_MID_H},
    {(int)WEIRD_TALL_W, (int)WEIRD_TALL_H},
    {320, 240},
    {1000, 1000},
    {800, 1280},
    {1024, 768},
    {1920, 1080},
    {2560, 1080},
    {2560, 1440},
    {3840, 2160},
    {5120, 1440},
    {7680, 4320},
};

static const int MATRIX_RATES[] = {(int)WEIRD_HZ_LOW, (int)WEIRD_HZ_HIGH, 30, 60, 120, 240};

#define MATRIX_SIZE_COUNT (sizeof(MATRIX_SIZES) / sizeof(MATRIX_SIZES[0]))
#define MATRIX_RATE_COUNT (sizeof(MATRIX_RATES) / sizeof(MATRIX_RATES[0]))

#endif

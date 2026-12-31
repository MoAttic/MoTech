#ifndef MOTECH_CRT_H
#define MOTECH_CRT_H

#include <stdint.h>

#include "motech/plugin.h"

/**
 * @module The settings of the CRT filter, an optional decorator of a GPU device. It draws the lines
 * of an old television over the finished picture: each line is bright in its middle and dark at
 * both ends. It works through the overlay of a show only: no shader and no pass of its own.
 */

/**
 * Whether the filter acts.
 * @behavior Off hands every show through untouched. On draws the lines.
 */
typedef enum MoTechCrtMode : uint32_t { MOTECH_CRT_OFF = 0, MOTECH_CRT_ON } MoTechCrtMode;

/* The fewest lines a picture may have. */
constexpr uint32_t MOTECH_CRT_MIN_LINES = 100;
/* The most lines a picture may have. */
constexpr uint32_t MOTECH_CRT_MAX_LINES = 720;
/* The least light in percent that the darkest place of a line may lose. */
constexpr uint32_t MOTECH_CRT_MIN_DEPTH = 1;
/* The most light in percent that the darkest place of a line may lose. */
constexpr uint32_t MOTECH_CRT_MAX_DEPTH = 80;
/* The fewest output rows of one line: a dark one, a bright one and a dark one. */
constexpr uint32_t MOTECH_CRT_MIN_ROWS = 3;

/**
 * The settings of the filter.
 * @behavior lines is the number of lines that the picture is meant to have. Each line gets the same
 * whole number of output rows, at least MOTECH_CRT_MIN_ROWS, so the real number of lines is near
 * it. depth is the share of its light in percent that the darkest place of a line loses.
 * @invariant lines is from MOTECH_CRT_MIN_LINES to MOTECH_CRT_MAX_LINES and depth from
 * MOTECH_CRT_MIN_DEPTH to MOTECH_CRT_MAX_DEPTH. Off reads neither, but they stay in range.
 */
typedef struct MoTechCrtConfig {
    MoTechTableHeader table;
    uint32_t mode; /* MoTechCrtMode */
    uint32_t lines;
    uint32_t depth;
} MoTechCrtConfig;

#endif

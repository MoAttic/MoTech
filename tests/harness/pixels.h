#ifndef MOTECH_TEST_PIXELS_H
#define MOTECH_TEST_PIXELS_H

#include <stddef.h>
#include <stdint.h>

/*
 * What a test of a software rasterizer reads of a headless picture. A pixel holds its bytes in the
 * order red, green, blue, alpha from the lowest one. A project that fetches MoTech links the
 * motech_testing target to use it.
 */

constexpr uint32_t MOTECH_PIXEL_RED = 0xFF0000FFu;
constexpr uint32_t MOTECH_PIXEL_GREEN = 0xFF00FF00u;
constexpr uint32_t MOTECH_PIXEL_BLUE = 0xFFFF0000u;
constexpr uint32_t MOTECH_PIXEL_BLACK = 0xFF000000u;
constexpr uint32_t MOTECH_PIXEL_WHITE = 0xFFFFFFFFu;

/* The start of the hash of pictures. */
constexpr uint64_t MOTECH_PIXELS_HASH = 14695981039346656037ull;

/* The channel of a pixel: 0 red, 1 green, 2 blue, 3 alpha. */
uint32_t motech_pixel_channel(uint32_t pixel, uint32_t channel);

/* True when no channel of two pixels differs by more than the tolerance. */
bool motech_pixel_near(uint32_t pixel, uint32_t other, uint32_t tolerance);

/* Takes whole pixels into a hash, one step a pixel. */
uint64_t motech_pixels_hash(uint64_t hash, const uint32_t *pixels, size_t count);

/* How many of the pixels have exactly this color. */
size_t motech_pixels_count(const uint32_t *pixels, size_t count, uint32_t color);

#endif

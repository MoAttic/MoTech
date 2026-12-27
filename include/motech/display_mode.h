#ifndef MOTECH_DISPLAY_MODE_H
#define MOTECH_DISPLAY_MODE_H

#include <stddef.h>
#include <stdint.h>

#include "motech/frame_limit.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The menu choices that follow the display: the unique sizes of the Resolution option and
 * the caps of the Frame Limit option. A host passes the modes that it detected on the active
 * monitor, so no game holds a table of sizes or rates.
 */

/* The most that a current rate is divided or multiplied by. */
constexpr uint32_t MOTECH_DISPLAY_MODE_FACTOR_MAX = 4;
/* The Frame Limit choices that can exist beyond one for each detected mode: Auto, Unlimited, the
 * current rate, the console rate and each divisor and multiple of the current rate. */
constexpr size_t MOTECH_DISPLAY_MODE_LIMITS_EXTRA =
    4 + 2 * (size_t)(MOTECH_DISPLAY_MODE_FACTOR_MAX - 1);

/**
 * One mode that the host detected on the active monitor.
 * @behavior Holds a size in the units of the host and a refresh rate in millihertz.
 * @invariant The size is never 0. A rate of 0 means the host does not know it.
 */
typedef struct MoTechDisplayMode {
    uint32_t width;
    uint32_t height;
    uint32_t refresh_mhz;
} MoTechDisplayMode;

/**
 * One size of the Resolution option.
 * @behavior Holds a width and a height in the units of the host.
 * @invariant Neither is 0.
 */
typedef struct MoTechDisplaySize {
    uint32_t width;
    uint32_t height;
} MoTechDisplaySize;

/**
 * Lists the unique sizes of the detected modes.
 * @behavior Writes each size once, rising by width and then by height.
 * @invariant `capacity` MUST be `mode_count` or more, else MOTECH_ERR_FULL. A null pointer or a
 * mode with a size of 0 returns MOTECH_ERR_INVALID. A refused call writes nothing.
 */
[[nodiscard]] int motech_display_mode_sizes(const MoTechDisplayMode *modes, size_t mode_count,
                                            MoTechDisplaySize *sizes, size_t capacity,
                                            size_t *count);
/**
 * Lists the Frame Limit choices of the active monitor.
 * @behavior Writes Auto, then rising numeric caps, then Unlimited. The caps are each detected rate,
 * the current rate, its whole divisors and multiples up to the factor and the console rate, each
 * once and in whole hertz. Auto follows the current rate, or stays under it with VRR.
 * @invariant `capacity` MUST be `mode_count` plus MOTECH_DISPLAY_MODE_LIMITS_EXTRA or more, else
 * MOTECH_ERR_FULL. A `current_mhz` of 0 means unknown and adds no cap of its own. A `console_hz`
 * of 0 or above the numeric range, or a null pointer, returns MOTECH_ERR_INVALID. `modes` may be
 * null when `mode_count` is 0. A refused call writes nothing.
 */
[[nodiscard]] int motech_display_mode_frame_limits(const MoTechDisplayMode *modes,
                                                   size_t mode_count, uint32_t current_mhz,
                                                   uint32_t console_hz, MoTechFrameLimit *choices,
                                                   size_t capacity, size_t *count);

#endif

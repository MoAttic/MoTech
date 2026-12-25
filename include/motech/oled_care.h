#ifndef MOTECH_OLED_CARE_H
#define MOTECH_OLED_CARE_H

#include <stdint.h>

#include "motech/plugin.h"

/**
 * @module The settings of the OLED health filter, an optional decorator of a GPU device. It moves
 * the picture and its overlay by a few pixels over time and lowers their brightness a little, so
 * that no static element holds the same pixels at full drive. It works through the fields of a show
 * only: no shader and no pass of its own.
 */

/**
 * How strongly the filter acts.
 * @behavior Off hands every show through untouched. Gentle is hard to see. Strong protects more
 * and can be seen.
 */
typedef enum MoTechOledCareMode : uint32_t {
    MOTECH_OLED_CARE_OFF = 0,
    MOTECH_OLED_CARE_GENTLE,
    MOTECH_OLED_CARE_STRONG
} MoTechOledCareMode;

/* The largest radius of the orbit in output pixels. */
constexpr uint32_t MOTECH_OLED_CARE_MAX_SHIFT_PX = 16;
/* The radius never passes the short side of dest divided by this, so a small picture stays put. */
constexpr int32_t MOTECH_OLED_CARE_SHIFT_DIVISOR = 64;
/* The lowest factor a brightness may be multiplied by. */
constexpr float MOTECH_OLED_CARE_MIN_SCALE = 0.5f;
/* The shortest time one step of the orbit may take. */
constexpr uint64_t MOTECH_OLED_CARE_MIN_STEP_NS = 1000000ull;
/* The longest time one step of the orbit may take. */
constexpr uint64_t MOTECH_OLED_CARE_MAX_STEP_NS = 3600000000000ull;

/**
 * The settings of the filter.
 * @behavior shift_px is the radius of the square orbit that dest walks, one pixel in every step_ns.
 * picture_scale multiplies the brightness of the show. overlay_scale multiplies the rgb of every
 * overlay quad and leaves its alpha.
 * @invariant shift_px is at most MOTECH_OLED_CARE_MAX_SHIFT_PX, each scale is from
 * MOTECH_OLED_CARE_MIN_SCALE to 1, and step_ns is from MOTECH_OLED_CARE_MIN_STEP_NS to
 * MOTECH_OLED_CARE_MAX_STEP_NS. Off reads none of the four, but they stay in range.
 */
typedef struct MoTechOledCareConfig {
    MoTechTableHeader table;
    uint32_t mode; /* MoTechOledCareMode */
    uint32_t shift_px;
    float picture_scale;
    float overlay_scale;
    uint64_t step_ns;
} MoTechOledCareConfig;

#endif

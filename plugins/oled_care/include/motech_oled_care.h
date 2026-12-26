#ifndef MOTECH_PLUGIN_OLED_CARE_H
#define MOTECH_PLUGIN_OLED_CARE_H

#include <stdint.h>

#include "motech/gpu.h"
#include "motech/oled_care.h"
#include "motech/safety.h"

/**
 * @module The OLED health filter plugin. It wraps the table of any GPU device and changes only what
 * a show holds. Every call MUST come from the thread of the device.
 */

/* The most overlay runs a filter can be made for. */
constexpr uint32_t MOTECH_OLED_CARE_MAX_RUNS = 4096;
/* The most overlay quads a filter can be made for. */
constexpr uint32_t MOTECH_OLED_CARE_MAX_QUADS = 1048576;

/**
 * The filter.
 * @behavior Holds the wrapped table, the settings, the clock and the copy of the overlay.
 */
typedef struct MoTechOledHealthFilter MoTechOledHealthFilter;

/**
 * The settings of a mode.
 * @behavior Writes the settings that the filter ships for the mode.
 * @invariant Returns MOTECH_ERR_INVALID for a null output or an unknown mode and writes nothing.
 */
[[nodiscard]] int motech_oled_care_preset(uint32_t mode, MoTechOledCareConfig *out);
/**
 * Creates a filter around a device.
 * @behavior Writes a filter in mode Off at time 0, with room for the overlay of one show. It
 * allocates here and never in a later call. For each quad there is also room for four vertices of
 * overlay triangles.
 * @invariant The device outlives the filter. Each capacity is from 1 to its maximum. Returns
 * MOTECH_ERR_INVALID on a bad argument, MOTECH_ERR_NOMEM without memory and the refusals of
 * motech_gpu_api_check, and writes no filter.
 */
[[nodiscard]] int motech_oled_care_create(const MoTechGpuApi *inner, uint32_t run_capacity,
                                          uint32_t quad_capacity, MoTechOledHealthFilter **out);
/**
 * Destroys a filter.
 * @behavior Frees the filter and its table. The wrapped device stays. A null filter is ignored.
 */
void motech_oled_care_destroy(MoTechOledHealthFilter *filter);
/**
 * Changes the settings.
 * @behavior The next show uses them.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument, an unknown mode or a value out of
 * range, and the refusals of motech_table_check. A refusal keeps the old settings.
 */
[[nodiscard]] int motech_oled_care_set_config(MoTechOledHealthFilter *filter,
                                              const MoTechOledCareConfig *config);
/**
 * Sets the clock that the orbit follows.
 * @behavior Stores a time from any fixed origin. The same show at the same time gives the same
 * pixels, at every frame rate.
 * @invariant Returns MOTECH_ERR_INVALID for a null filter.
 */
[[nodiscard]] int motech_oled_care_set_time(MoTechOledHealthFilter *filter, uint64_t now_ns);
/**
 * The table of a filter.
 * @behavior Returns a device table that drives the wrapped device through the filter, valid until
 * the filter is destroyed, or nullptr for a null filter.
 * @invariant Every callback but show hands through. A show with a brightness outside 0 to 1, a
 * missing overlay, quads or vertices, or an overlay color that is not finite returns
 * MOTECH_ERR_INVALID. An overlay past a capacity returns MOTECH_ERR_FULL. A refused show reaches no
 * device, and the done of its capture runs with the refusal.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechGpuApi *)
    motech_oled_care_api(const MoTechOledHealthFilter *filter MOTECH_BORROWED);

#endif

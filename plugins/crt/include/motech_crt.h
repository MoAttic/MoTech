#ifndef MOTECH_PLUGIN_CRT_H
#define MOTECH_PLUGIN_CRT_H

#include <stdint.h>

#include "motech/crt.h"
#include "motech/gpu.h"
#include "motech/safety.h"

/**
 * @module The CRT filter plugin. It wraps the table of any GPU device and adds one overlay run to a
 * show. Every call MUST come from the thread of the device.
 */

/* The most overlay runs of a title that a filter can be made for. */
constexpr uint32_t MOTECH_CRT_MAX_RUNS = 4096;
/* The most output rows that one line may take. */
constexpr uint32_t MOTECH_CRT_MAX_ROWS = 1024;
/* The overlay texture keys of the filter have these upper 40 bits. A title MUST NOT use them. */
constexpr uint64_t MOTECH_CRT_KEY = 0x4D4F435254000000ull;

/**
 * The filter.
 * @behavior Holds the wrapped table, the settings, the texture of one line and the list of runs.
 */
typedef struct MoTechCrtFilter MoTechCrtFilter;

/**
 * The rows of one line.
 * @behavior Returns height / lines rounded to the nearest whole number, a half up, and at least
 * MOTECH_CRT_MIN_ROWS.
 * @invariant Returns 0 for a height or a number of lines below 1.
 */
[[nodiscard]] uint32_t motech_crt_rows(int32_t height, uint32_t lines);
/**
 * The share of its linear light that a row keeps.
 * @behavior Follows one cosine over each line, from 1 - depth / 100 at its ends to 1 in its middle.
 * `row` counts from the top of dest. The color of a pixel has a gamma of 2.2, so the filter
 * multiplies it by this share to the power of 1 / 2.2.
 * @invariant `rows` is what motech_crt_rows returns and depth is at most 100. Returns 1 for 0 rows.
 */
[[nodiscard]] double motech_crt_row_light(uint32_t row, uint32_t rows, uint32_t depth);
/**
 * The settings of a mode.
 * @behavior Writes the settings that the filter ships for the mode: 240 lines and a depth of 35.
 * @invariant Returns MOTECH_ERR_INVALID for a null output or an unknown mode and writes nothing.
 */
[[nodiscard]] int motech_crt_preset(uint32_t mode, MoTechCrtConfig *out);
/**
 * Creates a filter around a device.
 * @behavior Writes a filter in mode Off with room for the overlay runs of one show of the title. It
 * allocates here and never in a later call.
 * @invariant The device outlives the filter. run_capacity is at most MOTECH_CRT_MAX_RUNS and may be
 * 0 for a title without an overlay. Returns MOTECH_ERR_INVALID on a bad argument, MOTECH_ERR_NOMEM
 * without memory and the refusals of motech_gpu_api_check, and writes no filter.
 */
[[nodiscard]] int motech_crt_create(const MoTechGpuApi *inner, uint32_t run_capacity,
                                    MoTechCrtFilter **out);
/**
 * Destroys a filter.
 * @behavior Frees the filter and its table. The wrapped device stays. A null filter is ignored.
 */
void motech_crt_destroy(MoTechCrtFilter *filter);
/**
 * Changes the settings.
 * @behavior The next show uses them.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument, an unknown mode or a value out of
 * range, and the refusals of motech_table_check. A refusal keeps the old settings.
 */
[[nodiscard]] int motech_crt_set_config(MoTechCrtFilter *filter, const MoTechCrtConfig *config);
/**
 * The table of a filter.
 * @behavior Returns a device table that drives the wrapped device through the filter, valid until
 * the filter is destroyed, or nullptr for a null filter. The lines start at the top of dest and
 * cover the picture and the overlay. A capture holds them too.
 * @invariant Every callback but show hands through. A show with a missing overlay returns
 * MOTECH_ERR_INVALID. More runs than the capacity, or a dest so high that a line takes more than
 * MOTECH_CRT_MAX_ROWS rows, returns MOTECH_ERR_FULL. A refused show reaches no device, and the done
 * of its capture runs with the refusal. A filter below this one gets one run with one quad more.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechGpuApi *)
    motech_crt_api(const MoTechCrtFilter *filter MOTECH_BORROWED);

#endif

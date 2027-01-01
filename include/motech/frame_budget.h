#ifndef MOTECH_FRAME_BUDGET_H
#define MOTECH_FRAME_BUDGET_H

#include <stddef.h>
#include <stdint.h>

#include "motech/plugin.h"
#include "motech/profiler.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The frame budgets of a regression test. A meter is bound in place of the profiler. It
 * adds up what each frame of play sends to the driver, takes its time and holds it to a budget. The
 * marks that feed it exist only in a build with MOTECH_PROFILE at 1, and a test that heard no frame
 * never passes. A result MUST NOT reach a simulation.
 */

/**
 * What a frame costs beside the counters of MoTechProfileCounter.
 * @behavior Goes on where the counters end, so a counter and a time are both a place in
 * MoTechFrameCost.
 * @invariant A new measure goes before MOTECH_FRAME_MEASURE_COUNT.
 */
typedef enum MoTechFrameMeasure : uint32_t {
    MOTECH_FRAME_WALL_NS = MOTECH_PROFILE_COUNTER_COUNT, /* from one frame end to the next */
    MOTECH_FRAME_CPU_NS,                                 /* of the thread that ends the frames */
    MOTECH_FRAME_MEASURE_COUNT
} MoTechFrameMeasure;

/* The limit of a measure that the budget leaves free. */
#define MOTECH_FRAME_NO_LIMIT UINT64_MAX

/**
 * One amount for each measure.
 * @behavior Holds what a frame cost, or as a budget the most that a frame may cost.
 * @invariant A place is a MoTechProfileCounter or a MoTechFrameMeasure. A limit of 0 allows none,
 * such as no pipeline that is created in play. MOTECH_PROFILE_COLD_COMPILES and
 * MOTECH_PROFILE_COLD_COMPILE_NS hold the compiles that no cache answered and their time.
 */
typedef struct MoTechFrameCost {
    uint64_t of[MOTECH_FRAME_MEASURE_COUNT];
} MoTechFrameCost;

/**
 * The budget, and the clocks that time a frame.
 * @behavior Names the limit of every measure and two clocks in nanoseconds.
 * @invariant Every field is required. cpu_ns reads the CPU time of the calling thread.
 */
typedef struct MoTechFrameMeterConfig {
    MoTechTableHeader table;
    MoTechFrameCost budget;
    uint64_t (*wall_ns)(void);
    uint64_t (*cpu_ns)(void);
} MoTechFrameMeterConfig;

/**
 * What the frames of play cost.
 * @behavior Holds the frames that were judged, those over the budget, the first of them, the most
 * that one frame took of each measure and the budget itself.
 * @invariant over has one bit for each measure that any frame was over, such as
 * 1u << MOTECH_PROFILE_DRAWS. first_over counts the judged frames from 0 and says something only
 * when frames_over is not 0.
 */
typedef struct MoTechFrameReport {
    uint64_t frames;
    uint64_t frames_over;
    uint64_t first_over;
    MoTechFrameCost peak;
    MoTechFrameCost budget;
    uint32_t over;
    uint32_t reserved;
} MoTechFrameReport;

/**
 * The meter.
 * @behavior Holds the running sums of the open frame and the report of the closed ones.
 * @invariant Only the functions of this header and the profiler seam change it.
 */
typedef struct MoTechFrameMeter MoTechFrameMeter;

/**
 * A budget without a limit.
 * @behavior Returns MOTECH_FRAME_NO_LIMIT for every measure, so a test sets the ones it holds.
 */
[[nodiscard]] MoTechFrameCost motech_frame_budget_unlimited(void);
/**
 * Compares one frame with a budget.
 * @behavior Returns one bit for each measure above its limit and 0 for a frame in the budget.
 * @invariant A measure at its limit is in the budget.
 */
[[nodiscard]] uint32_t motech_frame_budget_over(MOTECH_NONNULL(const MoTechFrameCost *) budget,
                                                MOTECH_NONNULL(const MoTechFrameCost *) cost);
/**
 * Names a measure.
 * @behavior Returns the printable name of a counter or a time, and "unknown" for any other number.
 */
[[nodiscard]] const char *motech_frame_measure_name(uint32_t measure);

/**
 * Makes a meter that is not in play.
 * @behavior Copies the budget and the clocks.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument or clock, the refusals of
 * motech_table_check for the config and MOTECH_ERR_NOMEM. A refused call leaves out unchanged.
 */
[[nodiscard]] int motech_frame_meter_create(const MoTechFrameMeterConfig *config,
                                            MoTechFrameMeter **out);
/**
 * Frees a meter. Null is fine.
 * @behavior Releases the memory of the meter.
 * @invariant Runs after motech_profile_unbind, once no thread can still mark.
 */
void motech_frame_meter_destroy(MoTechFrameMeter *meter);
/**
 * The table of a meter.
 * @behavior Returns the table for motech_profile_bind.
 * @invariant The table lives as long as the meter.
 */
[[nodiscard]] const MoTechProfilerApi *
    motech_frame_meter_api(MOTECH_NONNULL(const MoTechFrameMeter *) meter);
/**
 * Enters or leaves play.
 * @behavior A frame begins at the call that enters. What came before it, such as the draws and the
 * pipelines of a loading screen, counts for no frame. Leaving drops the open frame and keeps the
 * report.
 * @invariant Runs on the thread that ends the frames.
 */
void motech_frame_meter_play(MOTECH_NONNULL(MoTechFrameMeter *) meter, bool playing);
/**
 * Judges the frames so far.
 * @behavior Writes the report and returns MOTECH_OK when every frame was in the budget.
 * @invariant Returns MOTECH_ERR_FULL when a frame was over the budget and MOTECH_ERR_NOT_FOUND when
 * no frame was judged, both with the report written. Returns MOTECH_ERR_INVALID for a null
 * argument. Runs on the thread that ends the frames.
 */
[[nodiscard]] int motech_frame_meter_result(const MoTechFrameMeter *meter, MoTechFrameReport *out);
/**
 * Writes a report as one line for a log or a failed check.
 * @behavior Names the frames over the budget, the first of them and the peak and the limit of each
 * measure that was over.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument or no room and MOTECH_ERR_FULL for a
 * line that does not fit, and then the text MUST NOT be used.
 */
[[nodiscard]] int motech_frame_report_text(const MoTechFrameReport *report, char *text, size_t cap);

#endif

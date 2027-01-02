/**
 * @module The Pareto report of one target: it reads the lines that the guest script printed for a
 * measured window and writes one line of JSON with the rate, the frame times, the processor time, the
 * memory and the parts of the frame with their share of the gap to the budget. It reads and writes
 * what it is given alone, so a test needs no guest.
 *
 * The sample lines are:
 *   version TEXT          the version of the program that ran
 *   hz N                  clock ticks a second of the guest
 *   gpu PERCENT           how busy the GPU was, once a reading, or no line without a reading
 *   ticks_start MAIN ALL  processor ticks of the frame thread and of the process at the start
 *   ticks_end MAIN ALL    the same at the end
 *   perf: ...             the performance lines of the program, one for each second of the window
 *
 * A performance line holds pictures=, fps=, ms_avg=, ms_p99=, ms_max=, passes= and peak_mib=.
 */
#ifndef MOTECH_PARETO_H
#define MOTECH_PARETO_H

#include <stddef.h>
#include <stdio.h>

/** What a target asks for. */
typedef struct ParetoTarget {
    const char *name;     /**< The name of the target in the report. */
    const char *guest;    /**< The machine that ran it. */
    unsigned width;       /**< Width of the display of the session in pixels. */
    unsigned height;      /**< Height of the display of the session in pixels. */
    double fps;           /**< The rate to reach, above 0. */
    double cpu_budget_ms; /**< Processor time a picture may take, or 0 for a target without one. */
    double min_passes;    /**< A second with fewer passes a picture was not in the level. */
} ParetoTarget;

/** What the samples of a window add up to. */
typedef struct ParetoWindow {
    char version[96];
    size_t seconds;                /**< Performance lines. */
    unsigned long long pictures;   /**< Pictures over all of them. */
    double frame_ms;               /**< Mean time of a picture. */
    double p99_ms;                 /**< The largest 99th percentile of any one second. */
    double max_ms;                 /**< The longest picture. */
    double peak_mib;               /**< Peak resident memory. */
    double main_cpu_ms;            /**< Processor time of the frame thread for each picture. */
    double cpu_ms;                 /**< Processor time of all threads for each picture. */
    double gpu_percent;            /**< Mean reading, when gpu_readings is above 0. */
    size_t gpu_readings;
} ParetoWindow;

/**
 * Adds up the samples of a window.
 * @param samples The lines, ended with a zero.
 * @param min_passes A performance line with fewer passes a picture refuses the window.
 * @param out Takes the sums.
 * @return nullptr, or why the samples are refused. Nothing is guessed for a missing line.
 */
[[nodiscard]] const char *Pareto_Sum(const char *samples, double min_passes, ParetoWindow *out);

/**
 * Writes the report line of a measured target. The parts of the frame add up to its time, their over
 * times add up to the gap, and they stand in the order of their size.
 * @param stream Where to.
 * @param target What was asked for.
 * @param window What was measured.
 * @return False when the stream refused it.
 */
[[nodiscard]] bool Pareto_Measured(FILE *stream, const ParetoTarget *target,
                                   const ParetoWindow *window);

/**
 * Writes the report line of a target that gave no numbers.
 * @param stream Where to.
 * @param name The name of the target.
 * @param guest The machine it was asked of.
 * @param reason What was measured about why.
 * @return False when the stream refused it.
 */
[[nodiscard]] bool Pareto_Blocked(FILE *stream, const char *name, const char *guest,
                                  const char *reason);

#endif

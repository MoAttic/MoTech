#ifndef MOTECH_PROFILER_PLUGIN_H
#define MOTECH_PROFILER_PLUGIN_H

#include <stdint.h>

#include "motech/profiler.h"
#include "motech/safety.h"

/**
 * @module The default profiler plugin. It needs Linux on x86_64 or arm64, or Android. It times
 * every function of the targets that motech_profiler_time names and every zone, as one tree for
 * each thread. It writes that tree as text, JSON lines, OpenMetrics text and a Chrome trace that
 * Perfetto opens.
 */

/**
 * How much reaches the JSON lines.
 * @behavior BASIC writes one line for each frame. NORMAL adds the spans of each frame over the
 * budget. DETAILED adds every span. The sums of every call are written at each of them.
 * @invariant There is no default. 0 is refused.
 */
typedef enum MoTechProfilerVerbosity : uint32_t {
    MOTECH_PROFILER_BASIC = 1,
    MOTECH_PROFILER_NORMAL,
    MOTECH_PROFILER_DETAILED
} MoTechProfilerVerbosity;

/* The most threads that a run can follow. */
#define MOTECH_PROFILER_THREADS_MAX 64u

/**
 * The settings of one run.
 * @behavior Names the product, the output folder and every bound.
 * @invariant Every field is required and none has a silent default. Strings are copied.
 */
typedef struct MoTechProfilerConfig {
    MoTechTableHeader table;
    const char *product;  /* the game, on every line */
    const char *commit;   /* the commit of the build, on the first line */
    const char *out_dir;  /* an existing folder without files of an earlier run, with or without a
                             slash at its end */
    uint64_t budget_ns;   /* the frame budget */
    uint32_t verbosity;   /* MoTechProfilerVerbosity */
    uint32_t threads;     /* the most threads that mark at once */
    uint32_t spans;       /* the spans each thread can hold before the writer takes them */
    uint32_t allocations; /* the live heap blocks the audit can hold */
    uint32_t calls;       /* the rows of the call tree of each thread, one for each way to a call */
    uint64_t call_min_ns; /* a function call this long gets a span, and a shorter one only counts */
    uint64_t trace_first; /* the first frame of the Chrome trace */
    uint64_t trace_frames; /* the frames in the Chrome trace, 0 for none */
} MoTechProfilerConfig;

/**
 * The plugin.
 * @behavior Holds the rings, the tables, the writer thread and the open files.
 * @invariant One exists in a process.
 */
typedef struct MoTechProfiler MoTechProfiler;

/**
 * Starts a run.
 * @behavior Reserves all memory, opens spans.jsonl, metrics.txt, calls.txt and, with trace_frames,
 * trace.json and writes the first line. From then on every timed function counts.
 * @invariant Returns MOTECH_ERR_INVALID for a null out or a missing or out of range field,
 * MOTECH_ERR_IO for the folder, MOTECH_ERR_EXISTS for a second plugin or old files and
 * MOTECH_ERR_NOMEM when memory or the writer thread cannot be had. A config with a wrong table
 * header gets the refusal of motech_table_check. A refused call leaves out unchanged, no file and
 * no thread.
 */
[[nodiscard]] int motech_profiler_create(const MoTechProfilerConfig *config, MoTechProfiler **out);
/**
 * The table of the plugin.
 * @behavior Returns the table for motech_profile_bind.
 * @invariant The table stays readable after the close, and its callbacks then do nothing.
 */
[[nodiscard]] const MoTechProfilerApi *motech_profiler_api(const MoTechProfiler *profiler);
/**
 * Ends a run.
 * @behavior Closes the calls that still run, drains every ring, writes the call, memory and metric
 * totals, closes the files and frees the plugin.
 * @invariant Runs after motech_profile_unbind. Other threads may still run, and their later marks
 * are dropped. Returns the first failure of the whole run, such as a failed write or
 * MOTECH_ERR_FULL when a sample was dropped. The plugin is gone in every case.
 */
[[nodiscard]] int motech_profiler_close(MoTechProfiler *profiler);

#if MOTECH_PROFILE

/**
 * Starts a run from a debug key or menu.
 * @behavior Makes a new folder run-<process>-<number> below the given one, starts a run there with
 * the sizes of the switch and binds it. MOTECH_PROFILE_DIR and debug.motech.profile do the same
 * without a call.
 * @invariant Returns MOTECH_ERR_INVALID for a missing or too long folder, MOTECH_ERR_IO when the
 * folder cannot be made, MOTECH_ERR_EXISTS while a run is open or the program exits and the
 * refusals of motech_profiler_create and motech_profile_bind.
 */
[[nodiscard]] int motech_profiler_start(const char *folder);
/**
 * Ends the run that the switch started.
 * @behavior Unbinds the run and closes it. The exit of the program does the same.
 * @invariant Returns MOTECH_ERR_NOT_FOUND without such a run, or what motech_profiler_close
 * returns.
 */
[[nodiscard]] int motech_profiler_stop(void);

#endif

#endif

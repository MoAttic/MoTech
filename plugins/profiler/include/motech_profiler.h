#ifndef MOTECH_PROFILER_PLUGIN_H
#define MOTECH_PROFILER_PLUGIN_H

#include <stdint.h>

#include "motech/profiler.h"
#include "motech/safety.h"

/**
 * @module The default profiler plugin. It needs Linux on x86_64 or arm64, or Android. The
 * function times need Clang 23 and Linux. It writes JSON lines, OpenMetrics text and a Chrome trace
 * that Perfetto opens.
 */

/**
 * How much reaches the JSON lines.
 * @behavior BASIC writes one line for each frame. NORMAL adds the spans of each frame over the
 * budget. DETAILED adds every span.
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
 * @behavior Names the product, the output folder, the function names and every bound.
 * @invariant Every field is required but function_map, which is nullptr for a build without XRay.
 * No field has a silent default. Strings are copied.
 */
typedef struct MoTechProfilerConfig {
    MoTechTableHeader table;
    const char *product; /* the game, on every line */
    const char *commit;  /* the commit of the build, on the first line */
    const char *out_dir; /* an existing folder without files of an earlier run, with or without a
                            slash at its end */
    MOTECH_NULLABLE(const char *) function_map; /* the output of llvm-xray extract --symbolize */
    uint64_t budget_ns;                         /* the frame budget */
    uint32_t verbosity;                         /* MoTechProfilerVerbosity */
    uint32_t threads;                           /* the most threads that mark at once */
    uint32_t spans;        /* the spans each thread can hold before the writer takes them */
    uint32_t allocations;  /* the live heap blocks the audit can hold */
    uint64_t trace_first;  /* the first frame of the Chrome trace */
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
 * @behavior Reserves all memory, opens spans.jsonl, metrics.txt and, with trace_frames, trace.json,
 * writes the first line, reads the function names and patches the XRay sleds.
 * @invariant Returns MOTECH_ERR_INVALID for a null out or a missing or out of range field,
 * MOTECH_ERR_IO for the folder or an unreadable function map, MOTECH_ERR_FORMAT for a bad function
 * map, MOTECH_ERR_EXISTS for a second plugin or old files, MOTECH_ERR_NOMEM when memory or the
 * writer thread cannot be had and MOTECH_ERR_UNSUPPORTED when function_map is set and the program
 * has no sled. A config with a wrong table header gets the refusal of motech_table_check. A refused
 * call leaves out unchanged, no file and no thread.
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
 * @behavior Removes the XRay handler and the patches, drains every ring, writes the function,
 * memory and metric totals, closes the files and frees the plugin.
 * @invariant Runs after motech_profile_unbind. Other threads may still run, and their later marks
 * are dropped. Returns the first failure of the whole run, such as a failed write or
 * MOTECH_ERR_FULL when a sample was dropped. The plugin is gone in every case.
 */
[[nodiscard]] int motech_profiler_close(MoTechProfiler *profiler);

#endif

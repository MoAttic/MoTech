#ifndef MOTECH_PROFILER_INTERNAL_H
#define MOTECH_PROFILER_INTERNAL_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>

#include "motech_profiler.h"

/* Private seams between the files of the plugin. */

/** The fixed sizes of a run. */
enum {
    MP_DEPTH = 1024,  /* open zones and functions of one stack */
    MP_STACKS = 256,  /* stacks beside the own ones of the threads */
    MP_SITES = 512,   /* zones and arenas of the program, a power of 2 */
    MP_FRAMES = 1024, /* closed frames that wait for the writer */
    MP_BUCKETS = 10   /* bounds of a duration histogram */
};

/** The first bound of a duration histogram. Each later bound is twice the one before. */
constexpr uint64_t MP_FIRST_BOUND_NS = 125000;

/** One finished zone. */
typedef struct MpSpan {
    const MoTechProfileSite *site;
    uint64_t frame, id, parent, start_ns, wall_ns, cpu_ns;
    uint32_t thread;
    uint32_t has_cpu;
} MpSpan;

/** The spans of one thread. The thread moves the head and the writer the tail. */
typedef struct MpRing {
    MpSpan *spans;
    uint32_t capacity;
    _Atomic uint64_t head, tail;
} MpRing;

/** One closed frame. */
typedef struct MpFrame {
    uint64_t frame, start_ns, wall_ns, cpu_ns, wait_ns, overhead_ns, gpu_ns;
    uint64_t allocations, allocated_bytes;
    uint64_t counters[MOTECH_PROFILE_COUNTER_COUNT];
} MpFrame;

/** The totals of one XRay function on one thread. */
typedef struct MpFunction {
    uint64_t calls, wall_ns, self_ns, max_ns, allocations, allocated_bytes;
} MpFunction;

/** The heap of one owner. */
typedef struct MpHeapTag {
    _Atomic uint64_t live_bytes, peak_bytes, allocations, allocated_bytes, frees;
} MpHeapTag;

/** The heap of the whole process, as the audit sees it. */
typedef struct MpHeapTotals {
    MpHeapTag tags[MOTECH_PROFILE_TAG_COUNT];
    _Atomic uint64_t foreign_frees; /* a free of a block the audit never saw */
    _Atomic uint64_t reused;        /* an address that came back without a free */
    _Atomic uint64_t lost;          /* a block that found no room in the table */
} MpHeapTotals;

/** The totals of one zone or one arena. */
typedef struct MpSiteTotals {
    _Atomic(const MoTechProfileSite *) site;
    _Atomic uint64_t count, wall_ns, self_ns, cpu_ns, max_ns;
    _Atomic uint64_t buckets[MP_BUCKETS + 1];
    _Atomic uint64_t reports, used, peak, capacity;
} MpSiteTotals;

/* ---- plugin.c ---- */

/** Monotonic wall time. */
uint64_t mp_now_ns(void);
/** CPU time of the calling thread. */
uint64_t mp_thread_cpu_ns(void);
/** Replaces both clocks for a test. Null brings the system clocks back. */
void mp_set_clocks(uint64_t (*wall)(void), uint64_t (*cpu)(void));
/** Keeps the first failure of the run. */
void mp_fail(int status);
/** Counts a sample that found no room and keeps the failure. */
void mp_lose(void);
/** The samples that found no room. */
uint64_t mp_lost(void);
/** The table of every zone and arena, MP_SITES rows with null sites in between. */
MpSiteTotals *mp_sites(void);
/** The running sum of a counter. */
uint64_t mp_counter(uint32_t counter);
/** The frames closed so far. */
uint64_t mp_frame_count(void);

/**
 * Marks the plugin as working on this thread, so its own work is never counted. False when no run
 * is open or the plugin works here already. A true answer needs mp_leave.
 */
bool mp_enter(void);
/** Ends the work that mp_enter began. */
void mp_leave(void);
/** Keeps the work of this thread out of the run for good, or lets it back in. */
void mp_exclude_thread(bool excluded);
/** The owner of the innermost open zone. Runs between mp_enter and mp_leave. */
uint32_t mp_current_tag(void);
/** Books an allocation to the frame and the innermost function. Runs as mp_current_tag. */
void mp_book_allocation(size_t bytes);
/** Opens and closes a function on the stack of the calling thread. */
void mp_function_begin(int32_t function);
void mp_function_end(int32_t function);

/* ---- writer.c ---- */

/** Opens the files, writes the first line and starts the writer thread. */
[[nodiscard]] int mp_writer_start(const MoTechProfilerConfig *config, MpRing *rings);
/** Hands a closed frame to the writer. */
void mp_writer_frame(const MpFrame *frame);
/** Drains every ring, joins the thread, writes the totals and closes the files. */
void mp_writer_stop(void);
/** Joins the thread, closes the files and removes them. */
void mp_writer_abort(void);
/** The byte that mp_write_text writes for a byte of a text, before any escape. */
char mp_printed(char byte);
/** Writes text with its JSON and OpenMetrics escapes. */
void mp_write_text(FILE *out, const char *text);
/** The file name of a path without its folders. */
const char *mp_base_name(const char *path);
/** The printable name of an owner. */
const char *mp_tag_name(uint32_t tag);

/* ---- metrics.c ---- */

/** Writes every total as OpenMetrics text. */
void mp_write_metrics(FILE *out, const char *product);

/* ---- xray.c ---- */

/** Reserves the function rows, reads the names, sets the handler and patches every sled. */
[[nodiscard]] int mp_xray_start(const char *function_map, uint32_t threads);
/** Unpatches and removes the handler. */
void mp_xray_stop(void);
/** The row of a function on a thread, or null. */
MpFunction *mp_xray_row(uint32_t thread, int32_t function);
/** Writes one line for each function that ran, longest self time first. */
void mp_xray_write(FILE *out, const char *product);
/** Frees the rows and the names. */
void mp_xray_free(void);

/* ---- heap.c ---- */

/** Reserves the block table outside the heap that it audits. */
[[nodiscard]] int mp_heap_start(uint32_t blocks);
/** The running totals. */
MpHeapTotals *mp_heap_totals(void);
/** Stops the audit. Later calls go straight to the C library. */
void mp_heap_stop(void);
/** Frees the table once no thread can be inside it. */
void mp_heap_free(void);
/** Books a block that the C library gave out. */
void mp_heap_take(const void *block, size_t bytes);
/** Forgets a block before the C library takes it back. */
void mp_heap_give(const void *block);

#endif

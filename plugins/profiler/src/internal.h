#ifndef MOTECH_PROFILER_INTERNAL_H
#define MOTECH_PROFILER_INTERNAL_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>

#include "motech_profiler.h"

/* Private seams between the files of the plugin. */

/** The fixed sizes of a run. */
enum {
    MP_DEPTH = 1024,    /* open zones and functions of one stack */
    MP_STACKS = 256,    /* stacks beside the own ones of the threads */
    MP_SITES = 512,     /* zones and arenas of the program, a power of 2 */
    MP_LOCKS = 1024,    /* locks that a thread waited for, and keys of handoffs */
    MP_FRAMES = 1024,   /* closed frames that wait for the writer */
    MP_BUCKETS = 10,    /* bounds of a duration histogram */
    MP_THREAD_NAME = 16 /* the bytes of a thread name in Linux, with its end */
};

/** The first bound of a duration histogram. Each later bound is twice the one before. */
constexpr uint64_t MP_FIRST_BOUND_NS = 125000;

/** The track of the GPU in the trace, past every thread and every stack. */
constexpr uint32_t MP_GPU_TRACK = MOTECH_PROFILER_THREADS_MAX + MP_STACKS;

/** What a span tells. */
typedef enum MpSpanKind : uint32_t {
    MP_FUNCTION = 0,
    MP_ZONE,
    MP_HANDOFF, /* from the thread that gave something to the one that got it */
    MP_GPU_PASS
} MpSpanKind;

/** One finished zone, function call, handoff or pass of the GPU. */
typedef struct MpSpan {
    const void *what; /* the site of a zone or the code address of a function */
    uint64_t frame, id, parent, start_ns, end_ns, wall_ns, cpu_ns;
    uint32_t thread;
    uint32_t track; /* the thread, or a number past every thread for a stack of its own */
    uint32_t tag;   /* the owner of the zone, or of the zone around the function */
    uint32_t from;  /* the thread that a handoff came from */
    MpSpanKind kind;
    bool has_cpu;
} MpSpan;

/** The spans of one thread. The thread moves the head and the writer the tail. */
typedef struct MpRing {
    MpSpan *spans;
    uint32_t capacity;
    _Atomic uint64_t head, tail;
} MpRing;

/** Where a function runs: its stack frame, the one of its caller and the code that called it. */
typedef struct MpPlace {
    uintptr_t frame, outer_frame;
    const void *caller;
} MpPlace;

/** One closed frame. */
typedef struct MpFrame {
    uint64_t frame, start_ns, wall_ns, cpu_ns, wait_ns, overhead_ns, gpu_ns;
    uint64_t allocations, allocated_bytes;
    uint64_t counters[MOTECH_PROFILE_COUNTER_COUNT];
} MpFrame;

/** What a call did in the whole run. */
typedef struct MpCallTotals {
    uint64_t calls, wall_ns, self_ns, max_ns, allocations, allocated_bytes;
} MpCallTotals;

/** One row of a call tree: a function or a zone below the call around it. */
typedef struct MpCall {
    const void *what; /* the site of a zone or the code address of a function */
    struct MpCall *parent;
    struct MpCall *child, *next; /* set by the report, longest first */
    MpCallTotals total;
    uint32_t number; /* set by the report, from 1, and 0 for a root */
    bool zone;
} MpCall;

/** The calls of one thread. The first row is the root, which is no call itself. */
typedef struct MpTree {
    MpCall *calls;
    uint32_t *places; /* rows by their key, 0 for an empty place */
    size_t count, room, mask;
    char name[MP_THREAD_NAME];
} MpTree;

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
    _Atomic uint64_t passes, gpu_ns, gpu_max_ns; /* of a pass on the GPU */
} MpSiteTotals;

/** One lock that a thread waited for, or the key of a handoff. */
typedef struct MpLock {
    _Atomic(const void *) at; /* null for an empty row */
    _Atomic(const MoTechProfileSite *) site;
    _Atomic uint32_t waiting; /* threads, now */
    _Atomic uint64_t sent;    /* the stamp of the last thread that gave it back */
    _Atomic uint64_t waits, wait_ns, max_ns, handoffs, handoff_ns;
} MpLock;

/* ---- plugin.c ---- */

/** Monotonic wall time. */
uint64_t mp_now_ns(void);
/** CPU time of the calling thread. */
uint64_t mp_thread_cpu_ns(void);
/** Replaces both clocks for a test. Null brings the system clocks back. */
void mp_set_clocks(uint64_t (*wall)(void), uint64_t (*cpu)(void));
/** True while a run is open. */
bool mp_running(void);
/** The number of the run. */
uint32_t mp_epoch(void);
/** Raises a total to a value. */
void mp_raise_to(_Atomic uint64_t *total, uint64_t value);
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
/** Keeps the work of this thread out of every run for good. */
void mp_exclude_thread(void);
/** The owner of the innermost open zone. Runs between mp_enter and mp_leave. */
uint32_t mp_current_tag(void);
/** Books an allocation to the frame and the innermost call. Runs as mp_current_tag. */
void mp_book_allocation(size_t bytes);
/** Counts a lock that was free. */
void mp_count_lock(void);
/** The locks that were free, over every thread. */
uint64_t mp_free_locks(void);
/** The time and the number of the calling thread in one value, or 0 when nothing listens. */
uint64_t mp_stamp(void);
/** The time of a stamp. */
uint64_t mp_stamp_ns(uint64_t stamp);
/** Writes the span from a stamp to now and gives its length. */
uint64_t mp_handoff(const MoTechProfileSite *site, uint64_t stamp);
/** Opens a function on the stack of the calling thread. Where it runs tells the calls that an
 * exception or a long jump left. */
void mp_function_begin(const void *function, MpPlace place);
/** Closes a function and everything that is still open inside it. */
void mp_function_end(const void *function);

/* ---- calls.c ---- */

/** Reserves the call tree of every thread. */
[[nodiscard]] int mp_calls_start(uint32_t threads, uint32_t calls);
/** Frees the trees. */
void mp_calls_free(void);
/** The root of a thread. */
MpCall *mp_call_root(uint32_t thread);
/** True for the root of a thread, which holds no time. */
bool mp_call_is_root(const MpCall *call);
/** The row of a call below another one. A full tree gives the outer one, which keeps the time. */
MpCall *mp_call_below(uint32_t thread, MpCall *outer, const void *what, bool zone);
/** Every tree of the run. */
MpTree *mp_trees(uint32_t *count);

/* ---- locks.c ---- */

/** Empties the table of the locks. */
void mp_locks_start(void);
/** The table of the locks, MP_LOCKS rows with null addresses in between. */
MpLock *mp_locks(void);
/** The row of an address, or null. A claim takes a free row for an address without one. */
MpLock *mp_lock_row(const void *at, bool claim);
/** Ends a handoff at the calling thread and books it to its row. */
void mp_book_handoff(MpLock *row, const MoTechProfileSite *site, uint64_t stamp);
/** The threads that wait for a lock now. */
uint32_t mp_lock_waiting(const void *at);

/* ---- report.c ---- */

/** Writes the trees for a reader, and below them the calls with the most time of their own. */
void mp_write_report(FILE *out, const char *product, uint64_t run_ns);
/** Writes each call of each tree as a line, each function and zone once with its sums, and each
 * lock and pass of the GPU once. */
void mp_write_calls(FILE *out, const char *product);

/* ---- names.c ---- */

/** The name of a function. One without a symbol is the file, a plus and the offset, which
 * llvm-symbolizer reads. It stays readable until the next call. One thread at a time may ask. */
const char *mp_function_name(const void *function);
/** The name of a variable, with an offset for a place inside it. One without a symbol, such as a
 * block of the heap, is its address. It stays readable as the name of a function does. */
const char *mp_object_name(const void *object);
/** The name of a zone or of a function. */
const char *mp_call_name(const void *what, bool zone);
/** Frees the symbols. */
void mp_names_free(void);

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

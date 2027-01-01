#include "internal.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

/*
 * The calls for a reader. The trees go from the outermost call inward, the longest first, and the
 * list below them goes by the time that a function or zone took itself, whoever called it.
 */

constexpr double NS_PER_MS = 1e6;
constexpr double PERCENT = 100.0;
/** A call below this part of the time of its thread stays out of the tree for a reader. */
constexpr uint64_t SHOWN_PARTS = 1000;

/** The sizes of the text. */
enum {
    LISTED = 40, /* calls in the list by their own time */
    INDENT = 2   /* columns for each level */
};

/** The title of the column with the time of all calls. */
static const char TOTAL_TITLE[] = "total ms";

/** One function or zone over every tree. */
typedef struct Sum {
    const void *what;
    MpCallTotals total;
    bool zone;
} Sum;

/** Every call of the run, in one order or another. */
typedef struct Rows {
    MpCall **calls;
    size_t count;
} Rows;

/** Collects the calls of every tree. The roots are none. */
static Rows collect(void) {
    uint32_t threads = 0;
    const MpTree *trees = mp_trees(&threads);
    size_t count = 0;
    for (uint32_t t = 0; t < threads; t++) {
        count += trees[t].count - 1;
    }
    MpCall **calls = (MpCall **)calloc(count + 1, sizeof(MpCall *));
    if (!calls) {
        mp_fail(MOTECH_ERR_NOMEM);
        return (Rows){0};
    }
    Rows rows = {.calls = calls};
    for (uint32_t t = 0; t < threads; t++) {
        for (size_t i = 1; i < trees[t].count; i++) {
            rows.calls[rows.count++] = &trees[t].calls[i];
        }
    }
    return rows;
}

/** Orders two values for qsort, the smaller one first. */
static int order(uint64_t a, uint64_t b) {
    return (a > b) - (a < b);
}

/** Orders calls by their time, shortest first. Of two alike the one met last is first. */
static int by_time(const void *left, const void *right) {
    const MpCall *a = *(MpCall *const *)left;
    const MpCall *b = *(MpCall *const *)right;
    const int time = order(a->total.wall_ns, b->total.wall_ns);
    return time != 0 ? time : order((uintptr_t)b, (uintptr_t)a);
}

/** Orders calls by what was called. */
static int by_what(const void *left, const void *right) {
    const MpCall *a = *(MpCall *const *)left;
    const MpCall *b = *(MpCall *const *)right;
    return order((uintptr_t)a->what, (uintptr_t)b->what);
}

/** Orders sums by their own time, longest first. */
static int by_self_time(const void *left, const void *right) {
    const Sum *a = (const Sum *)left;
    const Sum *b = (const Sum *)right;
    return order(b->total.self_ns, a->total.self_ns);
}

/** Hangs every call below its outer one, the longest first. */
static void link_trees(const Rows *rows) {
    uint32_t threads = 0;
    const MpTree *trees = mp_trees(&threads);
    for (uint32_t t = 0; t < threads; t++) {
        trees[t].calls[0].child = nullptr;
    }
    for (size_t i = 0; i < rows->count; i++) {
        rows->calls[i]->child = nullptr;
    }
    qsort((void *)rows->calls, rows->count, sizeof(MpCall *), by_time);
    for (size_t i = 0; i < rows->count; i++) {
        MpCall *call = rows->calls[i];
        call->next = call->parent->child;
        call->parent->child = call;
    }
}

/** The call after this one and all below it, or null at the end. The depth follows. */
static MpCall *step_over(MpCall *call, int *depth) {
    while (call && !call->next) {
        call = call->parent;
        (*depth)--;
    }
    return call ? call->next : nullptr;
}

/** The next call from the outermost inward, or null at the end. The depth follows. */
static MpCall *step_into(MpCall *call, int *depth) {
    if (call->child) {
        (*depth)++;
        return call->child;
    }
    return step_over(call, depth);
}

/** The time of the outermost calls of a thread. */
static uint64_t thread_time(const MpTree *tree) {
    uint64_t total = 0;
    for (const MpCall *call = tree->calls[0].child; call; call = call->next) {
        total += call->total.wall_ns;
    }
    return total;
}

/** Writes one row of the tree or of the list. */
static void write_row(FILE *out, const MpCallTotals *total, uint64_t whole_ns, int indent) {
    const double part = whole_ns > 0 ? (double)total->wall_ns / (double)whole_ns : 0;
    (void)fprintf(out, "%12.3f %12.3f %6.1f %12" PRIu64 "  %*s", (double)total->wall_ns / NS_PER_MS,
                  (double)total->self_ns / NS_PER_MS, part * PERCENT, total->calls, indent, "");
}

/** Writes a name as it is, with a space for every byte that would break the line. */
static void write_name(FILE *out, const void *what, bool zone) {
    for (const char *c = mp_call_name(what, zone); *c; c++) {
        (void)fputc(mp_printed(*c), out);
    }
    if (zone) {
        (void)fprintf(out, " [%s]", mp_tag_name(((const MoTechProfileSite *)what)->tag));
    }
    (void)fputc('\n', out);
}

/** Writes the tree of one thread. */
static void write_tree(FILE *out, uint32_t thread, const MpTree *tree) {
    const uint64_t whole = thread_time(tree);
    (void)fprintf(out, "\nThread %" PRIu32 " %s\n%12s %12s %6s %12s  call\n", thread, tree->name,
                  TOTAL_TITLE, "self ms", "%", "calls");
    size_t hidden = 0;
    int depth = 0;
    MpCall *call = tree->calls[0].child;
    while (call) {
        if (call->total.wall_ns < whole / SHOWN_PARTS) {
            hidden++;
            call = step_over(call, &depth);
            continue;
        }
        write_row(out, &call->total, whole, depth * INDENT);
        write_name(out, call->what, call->zone);
        call = step_into(call, &depth);
    }
    if (hidden > 0) {
        (void)fprintf(out, "%zu branches below 0.1%% are in spans.jsonl alone.\n", hidden);
    }
}

/** True when a call runs inside another one of the same function, whose time holds it already. */
static bool runs_in_itself(const MpCall *call) {
    for (const MpCall *outer = call->parent; outer; outer = outer->parent) {
        if (outer->what == call->what) {
            return true;
        }
    }
    return false;
}

/** Adds one call to the sum of its function. */
static void add_call(MpCallTotals *sum, const MpCall *call) {
    sum->calls += call->total.calls;
    sum->wall_ns += runs_in_itself(call) ? 0 : call->total.wall_ns;
    sum->self_ns += call->total.self_ns;
    sum->max_ns = call->total.max_ns > sum->max_ns ? call->total.max_ns : sum->max_ns;
    sum->allocations += call->total.allocations;
    sum->allocated_bytes += call->total.allocated_bytes;
}

/** Sums every function and zone over all trees, longest own time first. Null without memory. */
static Sum *sum_calls(const Rows *rows, size_t *count) {
    Sum *sums = (Sum *)calloc(rows->count + 1, sizeof(Sum));
    *count = 0;
    if (!sums) {
        mp_fail(MOTECH_ERR_NOMEM);
        return nullptr;
    }
    qsort((void *)rows->calls, rows->count, sizeof(MpCall *), by_what);
    for (size_t i = 0; i < rows->count; i++) {
        const MpCall *call = rows->calls[i];
        if (*count == 0 || sums[*count - 1].what != call->what) {
            sums[(*count)++] = (Sum){.what = call->what, .zone = call->zone};
        }
        add_call(&sums[*count - 1].total, call);
    }
    qsort(sums, *count, sizeof *sums, by_self_time);
    return sums;
}

/** Writes the calls with the most time of their own. */
static void write_list(FILE *out, const Rows *rows, uint64_t whole_ns) {
    size_t count = 0;
    Sum *sums = sum_calls(rows, &count);
    (void)fprintf(out, "\nMost time of their own, all threads\n%12s %12s %6s %12s  call\n",
                  TOTAL_TITLE, "self ms", "%", "calls");
    for (size_t i = 0; sums && i < count && i < LISTED; i++) {
        write_row(out, &sums[i].total, whole_ns, 0);
        write_name(out, sums[i].what, sums[i].zone);
    }
    free(sums);
}

/** Orders locks by the time that the threads waited, longest first. */
static int by_wait(const void *left, const void *right) {
    const MpLock *a = (const MpLock *)left;
    const MpLock *b = (const MpLock *)right;
    const int waits = order(atomic_load(&b->wait_ns), atomic_load(&a->wait_ns));
    return waits != 0 ? waits : order(atomic_load(&b->handoff_ns), atomic_load(&a->handoff_ns));
}

/** True for a lock that was waited for and for a key that was taken. */
static bool is_used(const MpLock *lock) {
    return atomic_load(&lock->waits) + atomic_load(&lock->handoffs) > 0;
}

/** Moves the used rows to the front, the longest waits first, and counts them. The run is over, so
 * no thread looks for a row any more. */
static size_t gather_locks(MpLock *locks) {
    size_t count = 0;
    for (size_t i = 0; i < MP_LOCKS; i++) {
        const MpLock lock = locks[i];
        memset(&locks[i], 0, sizeof locks[i]);
        if (is_used(&lock)) {
            locks[count++] = lock;
        }
    }
    qsort(locks, count, sizeof *locks, by_wait);
    return count;
}

/** Writes the locks that the threads waited for. */
static void write_locks(FILE *out) {
    MpLock *locks = mp_locks();
    const size_t count = gather_locks(locks);
    (void)fprintf(out, "\nWaits for another thread, %" PRIu64 " locks were free\n",
                  mp_free_locks());
    (void)fprintf(out, "%12s %12s %12s %12s %12s  what\n", "wait ms", "longest ms", "waits",
                  "handoffs", "handoff ms");
    for (size_t i = 0; i < count; i++) {
        const MpLock *lock = &locks[i];
        (void)fprintf(out, "%12.3f %12.3f %12" PRIu64 " %12" PRIu64 " %12.3f  %s ",
                      (double)atomic_load(&lock->wait_ns) / NS_PER_MS,
                      (double)atomic_load(&lock->max_ns) / NS_PER_MS, atomic_load(&lock->waits),
                      atomic_load(&lock->handoffs),
                      (double)atomic_load(&lock->handoff_ns) / NS_PER_MS,
                      atomic_load(&lock->site)->name);
        (void)fprintf(out, "%s\n", mp_object_name(atomic_load(&lock->at)));
    }
}

/** Writes the shaders and pipelines that were made, and what the cold ones cost. */
static void write_compiles(FILE *out) {
    const uint64_t cold_ns = mp_counter(MOTECH_PROFILE_COLD_COMPILE_NS);
    const uint64_t warm_ns = mp_counter(MOTECH_PROFILE_WARM_COMPILE_NS);
    (void)fprintf(out,
                  "\nCompiles of %" PRIu64 " pipelines and %" PRIu64 " shaders\n"
                  "%12s %12s\n%12.3f %12" PRIu64 "  cold\n%12.3f %12" PRIu64 "  warm\n",
                  mp_counter(MOTECH_PROFILE_PIPELINE_CREATES),
                  mp_counter(MOTECH_PROFILE_SHADER_CREATES), TOTAL_TITLE, "compiles",
                  (double)cold_ns / NS_PER_MS, mp_counter(MOTECH_PROFILE_COLD_COMPILES),
                  (double)warm_ns / NS_PER_MS, mp_counter(MOTECH_PROFILE_WARM_COMPILES));
}

/** Writes the passes that the GPU timed. */
static void write_passes(FILE *out) {
    const MpSiteTotals *rows = mp_sites();
    (void)fprintf(out, "\nPasses of the GPU\n%12s %12s %12s  pass\n", TOTAL_TITLE, "longest ms",
                  "passes");
    for (size_t i = 0; i < MP_SITES; i++) {
        if (atomic_load(&rows[i].passes) > 0) {
            (void)fprintf(out, "%12.3f %12.3f %12" PRIu64 "  ",
                          (double)atomic_load(&rows[i].gpu_ns) / NS_PER_MS,
                          (double)atomic_load(&rows[i].gpu_max_ns) / NS_PER_MS,
                          atomic_load(&rows[i].passes));
            write_name(out, atomic_load(&rows[i].site), true);
        }
    }
}

void mp_write_report(FILE *out, const char *product, uint64_t run_ns) {
    Rows rows = collect();
    if (!rows.calls) {
        return;
    }
    link_trees(&rows);
    (void)fprintf(out, "Calls of %s, %.3f ms, %" PRIu64 " frames, %" PRIu64 " samples lost\n",
                  product, (double)run_ns / NS_PER_MS, mp_frame_count(), mp_lost());
    uint32_t threads = 0;
    const MpTree *trees = mp_trees(&threads);
    uint64_t whole = 0;
    for (uint32_t t = 0; t < threads; t++) {
        whole += thread_time(&trees[t]);
        if (trees[t].calls[0].child) {
            write_tree(out, t, &trees[t]);
        }
    }
    write_list(out, &rows, whole);
    write_locks(out);
    write_compiles(out);
    write_passes(out);
    free((void *)rows.calls);
}

/** Opens a line of a call with its kind, its name and where the name comes from. */
static void begin_call(FILE *out, const char *kind, const char *product, const Sum *sum) {
    (void)fprintf(out, "{\"Kind\":\"%s\",\"Product\":\"", kind);
    mp_write_text(out, product);
    (void)fprintf(out, "\",\"Source\":\"%s\",\"Action\":\"", sum->zone ? "Zone" : "Function");
    mp_write_text(out, mp_call_name(sum->what, sum->zone));
    (void)fputc('"', out);
}

/** Writes the time of all calls and the longest one. */
static void write_times(FILE *out, uint64_t total_ns, uint64_t longest_ns) {
    (void)fprintf(out, ",\"DurationNanoseconds\":%" PRIu64 ",\"LongestNanoseconds\":%" PRIu64,
                  total_ns, longest_ns);
}

/** Ends a line of a call with its totals. */
static void end_call(FILE *out, const MpCallTotals *total) {
    (void)fprintf(out, ",\"Calls\":%" PRIu64 ",\"SelfNanoseconds\":%" PRIu64, total->calls,
                  total->self_ns);
    write_times(out, total->wall_ns, total->max_ns);
    (void)fprintf(out, ",\"Allocations\":%" PRIu64 ",\"AllocatedBytes\":%" PRIu64 "}\n",
                  total->allocations, total->allocated_bytes);
}

/** Writes the calls of one thread and numbers them from the last number on. */
static void write_thread_calls(FILE *out, const char *product, uint32_t thread, uint32_t *number) {
    uint32_t threads = 0;
    const MpTree *tree = &mp_trees(&threads)[thread];
    int depth = 0;
    for (MpCall *call = tree->calls[0].child; call; call = step_into(call, &depth)) {
        call->number = ++*number;
        begin_call(out, "Call", product, &(Sum){.what = call->what, .zone = call->zone});
        (void)fprintf(out,
                      ",\"Call\":%" PRIu32 ",\"ParentCall\":%" PRIu32 ",\"Depth\":%d"
                      ",\"Thread\":%" PRIu32 ",\"ThreadName\":\"",
                      call->number, call->parent->number, depth, thread);
        mp_write_text(out, tree->name);
        (void)fputc('"', out);
        end_call(out, &call->total);
    }
}

/** Opens a line with its kind, the product and the name of a site. */
static void begin_total(FILE *out, const char *kind, const char *product,
                        const MoTechProfileSite *site) {
    (void)fprintf(out, "{\"Kind\":\"%s\",\"Product\":\"", kind);
    mp_write_text(out, product);
    (void)fputs("\",\"Action\":\"", out);
    mp_write_text(out, site->name);
    (void)fputc('"', out);
}

/** Writes each lock that was waited for as a line. */
static void write_lock_lines(FILE *out, const char *product) {
    const MpLock *locks = mp_locks();
    for (size_t i = 0; i < MP_LOCKS && is_used(&locks[i]); i++) {
        begin_total(out, "Wait", product, atomic_load(&locks[i].site));
        (void)fputs(",\"Object\":\"", out);
        mp_write_text(out, mp_object_name(atomic_load(&locks[i].at)));
        (void)fprintf(out, "\",\"Waits\":%" PRIu64, atomic_load(&locks[i].waits));
        write_times(out, atomic_load(&locks[i].wait_ns), atomic_load(&locks[i].max_ns));
        (void)fprintf(out, ",\"Handoffs\":%" PRIu64 ",\"HandoffNanoseconds\":%" PRIu64 "}\n",
                      atomic_load(&locks[i].handoffs), atomic_load(&locks[i].handoff_ns));
    }
}

/** Writes each pass of the GPU as a line. */
static void write_pass_lines(FILE *out, const char *product) {
    const MpSiteTotals *sites = mp_sites();
    for (size_t i = 0; i < MP_SITES; i++) {
        if (atomic_load(&sites[i].passes) > 0) {
            begin_total(out, "GpuPass", product, atomic_load(&sites[i].site));
            (void)fprintf(out, ",\"Passes\":%" PRIu64, atomic_load(&sites[i].passes));
            write_times(out, atomic_load(&sites[i].gpu_ns), atomic_load(&sites[i].gpu_max_ns));
            (void)fputs("}\n", out);
        }
    }
}

void mp_write_calls(FILE *out, const char *product) {
    Rows rows = collect();
    if (!rows.calls) {
        return;
    }
    link_trees(&rows);
    uint32_t threads = 0;
    (void)mp_trees(&threads);
    uint32_t number = 0;
    for (uint32_t t = 0; t < threads; t++) {
        write_thread_calls(out, product, t, &number);
    }
    size_t count = 0;
    Sum *sums = sum_calls(&rows, &count);
    for (size_t i = 0; sums && i < count; i++) {
        begin_call(out, "Function", product, &sums[i]);
        end_call(out, &sums[i].total);
    }
    free(sums);
    free((void *)rows.calls);
    write_lock_lines(out, product);
    write_pass_lines(out, product);
}

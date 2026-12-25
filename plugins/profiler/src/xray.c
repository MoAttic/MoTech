#include "internal.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

/*
 * The function times. Clang puts a sled at the start and the end of every function that is large
 * enough. The sleds call the handler of this file, which reads the monotonic clock and never the
 * cycle counter, since that one jumps between the cores of some arm64 boards.
 */

/** The names, by function number. */
static char **g_names;
/** The rows of every thread, one thread after the other. */
static MpFunction *g_rows;
/** One past the last function number. */
static size_t g_count;
static uint32_t g_threads;

#if MOTECH_PROFILER_XRAY

/* The C ABI of the XRay runtime. Its own header is C++. */
extern int __xray_set_handler(void (*handler)(int32_t function, int type));
extern int __xray_remove_handler(void);
extern int __xray_patch(void);
extern int __xray_unpatch(void);
extern size_t __xray_max_function_id(void);

/** The kinds of sled that the runtime reports. */
enum { SLED_ENTRY = 0, SLED_EXIT = 1, SLED_TAIL = 2, SLED_ENTRY_WITH_ARGUMENTS = 3 };
/** The answer of the runtime to a patch that worked. */
constexpr int PATCHED = 1;

/** Sends an entry or an exit to the stack of the calling thread. */
static void on_sled(int32_t function, int type) {
    if (type == SLED_ENTRY || type == SLED_ENTRY_WITH_ARGUMENTS) {
        mp_function_begin(function);
    } else if (type == SLED_EXIT || type == SLED_TAIL) {
        mp_function_end(function);
    }
}

/** Reads a name: in single quotes, where a doubled quote is one quote, or plain up to a comma. */
static char *read_name(const char *text) {
    const char end = *text == '\'' ? '\'' : ',';
    text += end == '\'';
    char *name = (char *)malloc(strlen(text) + 1);
    size_t length = 0;
    for (const char *c = text; name && *c; c++) {
        if (*c == end) {
            if (end == ',' || c[1] != end) {
                break;
            }
            c++;
        }
        name[length++] = *c;
    }
    if (name) {
        name[length] = 0;
    }
    return name;
}

/** Reads one sled of the map. A line without a sled is fine, a sled without a name is not. */
static int read_line(const char *line) {
    static const char ID[] = "id: ";
    static const char NAME[] = "function-name: ";
    const char *id = strstr(line, ID);
    if (!id) {
        return MOTECH_OK;
    }
    const char *name = strstr(line, NAME);
    char *end = nullptr;
    unsigned long number = strtoul(id + sizeof ID - 1, &end, 10);
    if (!name || end == id + sizeof ID - 1 || number == 0 || number >= g_count) {
        return MOTECH_ERR_FORMAT;
    }
    name += sizeof NAME - 1;
    if (!g_names[number]) {
        g_names[number] = read_name(name);
    }
    return g_names[number] ? MOTECH_OK : MOTECH_ERR_NOMEM;
}

/** Reads the output of llvm-xray extract --symbolize. */
static int read_map(const char *path) {
    FILE *file = fopen(path, "r");
    if (!file) {
        return MOTECH_ERR_IO;
    }
    char *line = nullptr;
    size_t room = 0;
    int rc = MOTECH_OK;
    while (rc == MOTECH_OK && getline(&line, &room, file) >= 0) {
        rc = read_line(line);
    }
    free(line);
    if (rc == MOTECH_OK && ferror(file)) {
        rc = MOTECH_ERR_IO;
    }
    if (fclose(file) != 0 && rc == MOTECH_OK) {
        rc = MOTECH_ERR_IO;
    }
    for (size_t i = 1; i < g_count && rc == MOTECH_OK; i++) {
        rc = g_names[i] ? MOTECH_OK : MOTECH_ERR_FORMAT; /* the map is of another build */
    }
    return rc;
}

int mp_xray_start(const char *function_map, uint32_t threads) {
    if (!function_map) {
        return MOTECH_OK;
    }
    size_t last = __xray_max_function_id();
    if (last == 0) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    g_count = last + 1;
    g_threads = threads;
    g_names = (char **)calloc(g_count, sizeof(char *));
    g_rows = (MpFunction *)calloc(g_count * threads, sizeof(MpFunction));
    int rc = g_names && g_rows ? read_map(function_map) : MOTECH_ERR_NOMEM;
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (__xray_set_handler(on_sled) != 1 || __xray_patch() != PATCHED) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    return MOTECH_OK;
}

void mp_xray_stop(void) {
    if (g_rows) {
        (void)__xray_unpatch();
        (void)__xray_remove_handler();
    }
}

#else

int mp_xray_start(const char *function_map, [[maybe_unused]] uint32_t threads) {
    return function_map ? MOTECH_ERR_UNSUPPORTED : MOTECH_OK;
}

void mp_xray_stop(void) {
}

#endif

MpFunction *mp_xray_row(uint32_t thread, int32_t function) {
    if (!g_rows || function <= 0 || (size_t)function >= g_count) {
        return nullptr;
    }
    return &g_rows[(size_t)thread * g_count + (size_t)function];
}

/** One function that ran, for the order of the lines. */
typedef struct Ranked {
    MpFunction total;
    const char *name;
} Ranked;

/** Orders by self time, longest first. */
static int by_self_time(const void *left, const void *right) {
    const Ranked *a = (const Ranked *)left;
    const Ranked *b = (const Ranked *)right;
    return (a->total.self_ns < b->total.self_ns) - (a->total.self_ns > b->total.self_ns);
}

/** Adds up a function over every thread. */
static MpFunction sum_threads(size_t function) {
    MpFunction total = {0};
    for (uint32_t t = 0; t < g_threads; t++) {
        const MpFunction *row = &g_rows[t * g_count + function];
        total.calls += row->calls;
        total.wall_ns += row->wall_ns;
        total.self_ns += row->self_ns;
        total.max_ns = row->max_ns > total.max_ns ? row->max_ns : total.max_ns;
        total.allocations += row->allocations;
        total.allocated_bytes += row->allocated_bytes;
    }
    return total;
}

void mp_xray_write(FILE *out, const char *product) {
    if (!g_rows) {
        return;
    }
    Ranked *ranked = (Ranked *)calloc(g_count, sizeof(Ranked));
    if (!ranked) {
        mp_fail(MOTECH_ERR_NOMEM);
        return;
    }
    size_t ran = 0;
    for (size_t i = 1; i < g_count; i++) {
        MpFunction total = sum_threads(i);
        if (total.calls > 0 || total.allocations > 0) {
            ranked[ran++] = (Ranked){total, g_names[i]};
        }
    }
    qsort(ranked, ran, sizeof *ranked, by_self_time);
    for (size_t i = 0; i < ran; i++) {
        const MpFunction *f = &ranked[i].total;
        (void)fputs("{\"Kind\":\"Function\",\"Product\":\"", out);
        mp_write_text(out, product);
        (void)fputs("\",\"Function\":\"", out);
        mp_write_text(out, ranked[i].name);
        (void)fprintf(out,
                      "\",\"Calls\":%" PRIu64 ",\"SelfNanoseconds\":%" PRIu64
                      ",\"DurationNanoseconds\":%" PRIu64 ",\"LongestNanoseconds\":%" PRIu64
                      ",\"Allocations\":%" PRIu64 ",\"AllocatedBytes\":%" PRIu64 "}\n",
                      f->calls, f->self_ns, f->wall_ns, f->max_ns, f->allocations,
                      f->allocated_bytes);
    }
    free(ranked);
}

void mp_xray_free(void) {
    for (size_t i = 0; g_names && i < g_count; i++) {
        free(g_names[i]);
    }
    free((void *)g_names);
    free(g_rows);
    g_names = nullptr;
    g_rows = nullptr;
    g_count = 0;
}

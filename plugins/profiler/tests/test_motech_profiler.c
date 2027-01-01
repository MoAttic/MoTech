#include "heap_wrap.h"
#include "internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <threads.h>
#include <unistd.h>

/*
 * The profiler plugin against clocks that move only when the test says so. Every duration, byte
 * and count of the files is therefore exact. The first argument is a folder to work in, the second
 * one the function map of this program in a build with XRay.
 */

static int g_failures;
static uint64_t g_wall = 1000;
static uint64_t g_cpu = 500;
static const char *g_folder;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            (void)fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                  \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

/** Formats into a test buffer and ends the run when the text fails or does not fit. */
[[gnu::format(printf, 3, 4)]] static void test_format(char *dst, size_t cap, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    const int need = vsnprintf(dst, cap, fmt, args);
    va_end(args);
    if (need < 0 || (size_t)need >= cap) {
        (void)fprintf(stderr, "test text of \"%s\" does not fit %zu bytes\n", fmt, cap);
        exit(1);
    }
}

static uint64_t test_wall(void) {
    return g_wall;
}

static uint64_t test_cpu(void) {
    return g_cpu;
}

/** Lets time pass, of which the thread works only a part. */
static void pass(uint64_t wall, uint64_t cpu) {
    g_wall += wall;
    g_cpu += cpu;
}

static const MoTechProfileSite TICK = {"Tick Run",         "src/a.c", 1, MOTECH_PROFILE_TAG_GAME,
                                       MOTECH_PROFILE_CPU, 0};
static const MoTechProfileSite STEP = {
    "World Step", "src/a.c", 2, MOTECH_PROFILE_TAG_PHYSICS, MOTECH_PROFILE_WALL, 0};
static const MoTechProfileSite IDLE = {"Field Wait",        "src/a.c", 3, MOTECH_PROFILE_TAG_ENGINE,
                                       MOTECH_PROFILE_WAIT, 0};
static const MoTechProfileSite POOL = {"Vertex Pool",       "src/a.c", 4, MOTECH_PROFILE_TAG_RENDER,
                                       MOTECH_PROFILE_WALL, 0};

/** Makes a new folder and a configuration that writes into it. */
static MoTechProfilerConfig config_in(char *folder, size_t room) {
    test_format(folder, room, "%s/run-XXXXXX", g_folder);
    CHECK(mkdtemp(folder) != nullptr);
    return (MoTechProfilerConfig){.table = MOTECH_TABLE_HEADER(MoTechProfilerConfig),
                                  .product = "test",
                                  .commit = "0123abc",
                                  .out_dir = folder,
                                  .budget_ns = 1000000,
                                  .verbosity = MOTECH_PROFILER_DETAILED,
                                  .threads = 4,
                                  .spans = 256,
                                  .allocations = 4096};
}

/** Reads a whole file of a run. */
static char *read_file(const char *folder, const char *name) {
    char path[4096];
    test_format(path, sizeof path, "%s/%s", folder, name);
    struct stat info;
    FILE *file = fopen(path, "r");
    CHECK(file != nullptr && stat(path, &info) == 0);
    if (!file) {
        exit(1);
    }
    char *text = (char *)calloc((size_t)info.st_size + 1, 1);
    CHECK(text && fread(text, 1, (size_t)info.st_size, file) == (size_t)info.st_size);
    CHECK(fclose(file) == 0);
    return text;
}

/** Counts how often a text holds another one. */
static size_t count_of(const char *text, const char *wanted) {
    size_t count = 0;
    for (const char *at = strstr(text, wanted); at; at = strstr(at + 1, wanted)) {
        count++;
    }
    return count;
}

/** Fails and prints the wanted text when a file does not hold it once. */
static void check_once(const char *text, const char *wanted, int line) {
    if (count_of(text, wanted) != 1) {
        (void)fprintf(stderr, "line %d: found %zu times: %s\n", line, count_of(text, wanted),
                      wanted);
        g_failures++;
    }
}
#define CHECK_ONCE(text, wanted) check_once(text, wanted, __LINE__)

static bool file_exists(const char *folder, const char *name) {
    char path[4096];
    test_format(path, sizeof path, "%s/%s", folder, name);
    return access(path, F_OK) == 0;
}

static void test_refusals(void) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig good = config_in(folder, sizeof folder);
    MoTechProfilerConfig bad = good;
    CHECK(motech_profiler_create(nullptr, &run) == MOTECH_ERR_INVALID);
    CHECK(motech_profiler_create(&good, nullptr) == MOTECH_ERR_INVALID);
    bad.table.abi_version = 0;
    CHECK(motech_profiler_create(&bad, &run) == MOTECH_ERR_VERSION);
    bad = good;
    bad.product = nullptr;
    CHECK(motech_profiler_create(&bad, &run) == MOTECH_ERR_INVALID);
    bad = good;
    bad.verbosity = 0;
    CHECK(motech_profiler_create(&bad, &run) == MOTECH_ERR_INVALID);
    bad = good;
    bad.threads = MOTECH_PROFILER_THREADS_MAX + 1;
    CHECK(motech_profiler_create(&bad, &run) == MOTECH_ERR_INVALID);
    bad = good;
    bad.out_dir = "/nowhere/at/all";
    CHECK(motech_profiler_create(&bad, &run) == MOTECH_ERR_IO);
    bad = good;
    bad.function_map = "/nowhere/at/all";
    const int no_map = MOTECH_PROFILER_XRAY ? MOTECH_ERR_IO : MOTECH_ERR_UNSUPPORTED;
    CHECK(motech_profiler_create(&bad, &run) == no_map);
    CHECK(!file_exists(folder, "spans.jsonl") && !file_exists(folder, "metrics.txt"));

    CHECK(motech_profiler_create(&good, &run) == MOTECH_OK);
    CHECK(motech_profiler_create(&good, &run) == MOTECH_ERR_EXISTS);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    CHECK(motech_profiler_close(run) == MOTECH_ERR_INVALID);
    CHECK(motech_profiler_create(&good, &run) == MOTECH_ERR_EXISTS); /* the files of the first */
}

/** A folder that ends in a slash, as an app gets its storage folder, gives the same files. */
static void test_folder_with_slash(void) {
    char folder[2048];
    char slashed[2050];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    test_format(slashed, sizeof slashed, "%s/", folder);
    config.out_dir = slashed;
    config.trace_frames = 1;
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    CHECK(file_exists(folder, "spans.jsonl") && file_exists(folder, "metrics.txt"));
    CHECK(file_exists(folder, "trace.json"));
}

/** A block table that a 32 bit size cannot hold is refused and leaves no file. */
static void test_too_many_blocks(void) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    config.allocations = UINT32_MAX;
    if (sizeof(size_t) < sizeof(uint64_t)) { /* a 64 bit system may lend memory it does not have */
        CHECK(motech_profiler_create(&config, &run) == MOTECH_ERR_NOMEM);
        CHECK(!file_exists(folder, "spans.jsonl") && !file_exists(folder, "metrics.txt"));
    }
}

/** One frame: 700 us of work, of which 300 us are the world step, and 200 us of waiting. */
static void one_frame(const MoTechProfilerApi *api) {
    api->zone_begin(api->self, &TICK);
    pass(250000, 200000);
    api->zone_begin(api->self, &STEP);
    void *kept = malloc(1000);
    void *dropped = malloc(24);
    pass(300000, 300000);
    free(dropped);
    api->zone_end(api->self, &STEP);
    void *shrunk = realloc(kept, 500);
    free(shrunk);
    pass(150000, 100000);
    api->count(api->self, MOTECH_PROFILE_DRAWS, 3);
    api->count(api->self, MOTECH_PROFILE_VERTICES, 36);
    api->arena(api->self, &POOL, 768, 1024);
    api->arena(api->self, &POOL, 256, 1024);
    api->zone_end(api->self, &TICK);
    api->zone_begin(api->self, &IDLE);
    pass(200000, 0);
    api->zone_end(api->self, &IDLE);
    api->gpu_time(api->self, 40000);
    api->frame_end(api->self);
}

static void test_exact_totals(void) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    config.trace_first = 1;
    config.trace_frames = 1;
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    const MoTechProfilerApi *api = motech_profiler_api(run);
    one_frame(api);
    one_frame(api);
    CHECK(motech_profiler_close(run) == MOTECH_OK);

    char *lines = read_file(folder, "spans.jsonl");
    CHECK_ONCE(lines, "{\"Kind\":\"Started\",\"Product\":\"test\",\"Commit\":\"0123abc\","
                      "\"BudgetNanoseconds\":1000000}\n");
    CHECK_ONCE(lines, "{\"Kind\":\"Span\",\"Product\":\"test\",\"Action\":\"World Step\","
                      "\"Owner\":\"physics\",\"Frame\":0,\"SpanID\":\"0000000000000002\","
                      "\"ParentSpanID\":\"0000000000000001\",\"Thread\":0,"
                      "\"StartedNanoseconds\":250000,\"DurationNanoseconds\":300000}\n");
    CHECK_ONCE(lines, "\"Action\":\"Tick Run\",\"Owner\":\"game\",\"Frame\":1,\"SpanID\":"
                      "\"0000000000000004\",\"ParentSpanID\":\"\",\"Thread\":0,"
                      "\"StartedNanoseconds\":900000,\"DurationNanoseconds\":700000,"
                      "\"CpuNanoseconds\":600000}\n");
    CHECK_ONCE(lines, "{\"Kind\":\"Frame\",\"Product\":\"test\",\"Frame\":1,"
                      "\"StartedNanoseconds\":900000,\"DurationNanoseconds\":900000,"
                      "\"WorkNanoseconds\":700000,\"CpuNanoseconds\":600000,"
                      "\"WaitNanoseconds\":200000,"
                      "\"OverheadNanoseconds\":0,\"GpuNanoseconds\":40000,\"OverBudget\":false,"
                      "\"Allocations\":3,\"AllocatedBytes\":1524,\"Draws\":3,\"Vertices\":36,");
    CHECK_ONCE(lines,
               "{\"Kind\":\"Completed\",\"Product\":\"test\",\"DurationNanoseconds\":1800000,"
               "\"Frames\":2,\"Lost\":0}\n");

    char *metrics = read_file(folder, "metrics.txt");
    CHECK_ONCE(metrics, "target_info{service_name=\"test\"} 1\n");
    CHECK_ONCE(metrics, "motech_frames_total 2\n");
    CHECK_ONCE(metrics, "motech_gpu_draws_total 6\n");
    CHECK_ONCE(metrics, "motech_gpu_vertices_total 72\n");
    CHECK_ONCE(metrics, "motech_zone_seconds_sum{zone=\"Tick Run\",owner=\"game\",site=\"a.c:1\"} "
                        "0.001400000\n");
    CHECK_ONCE(metrics, "motech_zone_self_seconds_total{zone=\"Tick Run\",owner=\"game\","
                        "site=\"a.c:1\"} 0.000800000\n");
    CHECK_ONCE(metrics, "motech_zone_cpu_seconds_total{zone=\"Tick Run\",owner=\"game\","
                        "site=\"a.c:1\"} 0.001200000\n");
    CHECK_ONCE(metrics, "motech_zone_seconds_bucket{zone=\"World Step\",owner=\"physics\","
                        "site=\"a.c:2\",le=\"0.000250\"} 0\n");
    CHECK_ONCE(metrics, "motech_zone_seconds_bucket{zone=\"World Step\",owner=\"physics\","
                        "site=\"a.c:2\",le=\"0.000500\"} 2\n");
    CHECK_ONCE(metrics, "motech_arena_used_bytes{zone=\"Vertex Pool\",owner=\"render\","
                        "site=\"a.c:4\"} 256\n");
    CHECK_ONCE(metrics, "motech_arena_peak_bytes{zone=\"Vertex Pool\",owner=\"render\","
                        "site=\"a.c:4\"} 768\n");
    CHECK_ONCE(metrics, "motech_heap_allocations_total{owner=\"physics\"} 4\n");
    CHECK_ONCE(metrics, "motech_heap_allocated_bytes_total{owner=\"physics\"} 2048\n");
    CHECK_ONCE(metrics, "motech_heap_peak_bytes{owner=\"physics\"} 1024\n");
    CHECK_ONCE(metrics, "motech_heap_live_bytes{owner=\"physics\"} 0\n");
    CHECK_ONCE(metrics, "motech_heap_allocated_bytes_total{owner=\"game\"} 1000\n");
    CHECK_ONCE(metrics, "motech_heap_frees_total{owner=\"game\"} 2\n");
    CHECK_ONCE(metrics, "motech_heap_foreign_frees_total 0\n");
    CHECK_ONCE(metrics, "# EOF\n");
    CHECK(strcmp(metrics + strlen(metrics) - 6, "# EOF\n") == 0);

    char *trace = read_file(folder, "trace.json");
    CHECK(count_of(trace, "\"ph\":\"X\"") == 3);
    CHECK_ONCE(trace, "{\"name\":\"World Step\",\"cat\":\"physics\",\"ph\":\"X\",\"ts\":1150.000,"
                      "\"dur\":300.000,\"pid\":1,\"tid\":0}");
    free(lines);
    free(metrics);
    free(trace);
}

/** A stack that the thread left counts no time until the thread is back on it. */
static void test_stacks(void) {
    static const int fiber = 0;
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    const MoTechProfilerApi *api = motech_profiler_api(run);
    api->zone_begin(api->self, &TICK);
    pass(100000, 100000);
    api->stack(api->self, &fiber);
    api->zone_begin(api->self, &STEP);
    pass(5000, 5000);
    api->stack(api->self, nullptr);
    pass(20000, 20000);
    api->zone_end(api->self, &TICK); /* the open zone of the other stack does not hide it */
    pass(1000, 1000);
    api->stack(api->self, &fiber);
    pass(7000, 7000);
    api->zone_end(api->self, &STEP);
    api->stack(api->self, nullptr);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    char *metrics = read_file(folder, "metrics.txt");
    CHECK_ONCE(metrics, "motech_zone_seconds_sum{zone=\"Tick Run\",owner=\"game\",site=\"a.c:1\"} "
                        "0.000120000\n");
    CHECK_ONCE(metrics, "motech_zone_cpu_seconds_total{zone=\"Tick Run\",owner=\"game\","
                        "site=\"a.c:1\"} 0.000120000\n");
    CHECK_ONCE(metrics, "motech_zone_seconds_sum{zone=\"World Step\",owner=\"physics\","
                        "site=\"a.c:2\"} 0.000012000\n");
    free(metrics);
}

/** NORMAL writes the spans of a frame only when its work is over the budget. */
static void test_budget(void) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    config.verbosity = MOTECH_PROFILER_NORMAL;
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    const MoTechProfilerApi *api = motech_profiler_api(run);
    one_frame(api);
    pass(300001, 0);
    one_frame(api);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    char *lines = read_file(folder, "spans.jsonl");
    CHECK(count_of(lines, "\"Kind\":\"Frame\"") == 2);
    CHECK(count_of(lines, "\"Kind\":\"Span\"") == 3);
    CHECK_ONCE(lines, "\"WorkNanoseconds\":1000001,");
    CHECK_ONCE(lines, "\"OverBudget\":true");
    free(lines);
}

/** A clock on which the system stops the thread at every look. */
static uint64_t stopped_wall(void) {
    return g_wall += 5000;
}

/** The CPU time never turns negative when the system stops the thread inside the plugin. */
static void test_stopped_thread(void) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    const MoTechProfilerApi *api = motech_profiler_api(run);
    mp_set_clocks(stopped_wall, test_cpu);
    api->zone_begin(api->self, &TICK);
    api->zone_begin(api->self, &STEP);
    api->zone_end(api->self, &STEP);
    pass(0, 70);
    api->zone_end(api->self, &TICK);
    mp_set_clocks(test_wall, test_cpu);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    char *metrics = read_file(folder, "metrics.txt");
    CHECK_ONCE(metrics, "motech_zone_cpu_seconds_total{zone=\"Tick Run\",owner=\"game\","
                        "site=\"a.c:1\"} 0.000000070\n");
    free(metrics);
}

static int many_zones(void *table) {
    const MoTechProfilerApi *api = (const MoTechProfilerApi *)table;
    for (int i = 0; i < 100; i++) {
        api->zone_begin(api->self, &STEP);
        free(malloc(16));
        api->zone_end(api->self, &STEP);
    }
    return 0;
}

/** Threads mark at once, and the slot of a finished thread serves the next one. */
static void test_threads(void) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    config.verbosity = MOTECH_PROFILER_BASIC;
    config.spans = 4096;
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    const MoTechProfilerApi *table = motech_profiler_api(run);
    void *api = (void *)(uintptr_t)table;
    for (int round = 0; round < 5; round++) {
        thrd_t threads[3];
        for (int i = 0; i < 3; i++) {
            CHECK(thrd_create(&threads[i], many_zones, api) == thrd_success);
        }
        for (int i = 0; i < 3; i++) {
            CHECK(thrd_join(threads[i], nullptr) == thrd_success);
        }
    }
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    CHECK(many_zones(api) == 0); /* late marks are dropped */
    char *metrics = read_file(folder, "metrics.txt");
    CHECK_ONCE(metrics, "motech_zone_seconds_count{zone=\"World Step\",owner=\"physics\","
                        "site=\"a.c:2\"} 1500\n");
    CHECK_ONCE(metrics, "motech_heap_allocated_bytes_total{owner=\"physics\"} 24000\n");
    CHECK_ONCE(metrics, "motech_heap_live_bytes{owner=\"physics\"} 0\n");
    free(metrics);
}

/** A sample without room is counted and comes back from the close. */
static void test_lost(void) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    config.spans = 1;
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    const MoTechProfilerApi *table = motech_profiler_api(run);
    void *api = (void *)(uintptr_t)table;
    CHECK(many_zones(api) == 0);
    CHECK(motech_profiler_close(run) == MOTECH_ERR_FULL);
    char *metrics = read_file(folder, "metrics.txt");
    CHECK(strstr(metrics, "motech_profiler_lost_total 0\n") == nullptr);
    CHECK_ONCE(metrics, "motech_zone_seconds_count{zone=\"World Step\",owner=\"physics\","
                        "site=\"a.c:2\"} 100\n");
    free(metrics);
}

/** A mark without a site is dropped and never breaks the zones around it. */
static void test_null_marks(void) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    CHECK(motech_profiler_close(nullptr) == MOTECH_ERR_INVALID);
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    const MoTechProfilerApi *api = motech_profiler_api(run);
    api->zone_begin(api->self, &TICK);
    api->zone_begin(api->self, nullptr);
    api->arena(api->self, nullptr, 1, 2);
    /* a site without its texts could not be written at the close */
    static const MoTechProfileSite nameless = {
        nullptr, "src/a.c", 7, MOTECH_PROFILE_TAG_UI, MOTECH_PROFILE_WALL, 0};
    static const MoTechProfileSite fileless = {
        "No File", nullptr, 8, MOTECH_PROFILE_TAG_UI, MOTECH_PROFILE_WALL, 0};
    api->zone_begin(api->self, &nameless);
    api->zone_begin(api->self, &fileless);
    api->arena(api->self, &nameless, 1, 2);
    api->zone_end(api->self, &fileless);
    api->zone_end(api->self, &nameless);
    free(malloc(8));
    pass(10, 10);
    api->zone_end(api->self, nullptr);
    api->zone_end(api->self, &TICK);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    char *metrics = read_file(folder, "metrics.txt");
    CHECK_ONCE(metrics, "motech_zone_seconds_sum{zone=\"Tick Run\",owner=\"game\",site=\"a.c:1\"} "
                        "0.000000010\n");
    CHECK_ONCE(metrics, "motech_heap_allocated_bytes_total{owner=\"game\"} 8\n");
    free(metrics);
}

/** reallocarray is an allocator call, so the audit follows it and a refused size changes nothing.
 */
static void test_reallocarray(void) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    const MoTechProfilerApi *api = motech_profiler_api(run);
    /* a call that the compiler cannot see through, so it may not judge what a refusal keeps */
#if defined(__ANDROID__) && __ANDROID_API__ < 29
    void *(*volatile resize)(void *, size_t, size_t) = __wrap_reallocarray; /* libc has none */
#else
    void *(*volatile resize)(void *, size_t, size_t) = reallocarray;
#endif
    api->zone_begin(api->self, &STEP);
    void *block = resize(nullptr, 4, 8);
    block = resize(block, 8, 8);
    CHECK(block != nullptr);
    CHECK(resize(block, SIZE_MAX, 2) == nullptr);
    free(block);
    api->zone_end(api->self, &STEP);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    char *metrics = read_file(folder, "metrics.txt");
    CHECK_ONCE(metrics, "motech_heap_allocated_bytes_total{owner=\"physics\"} 96\n");
    CHECK_ONCE(metrics, "motech_heap_live_bytes{owner=\"physics\"} 0\n");
    CHECK_ONCE(metrics, "motech_heap_foreign_frees_total 0\n");
    CHECK_ONCE(metrics, "motech_heap_reused_total 0\n");
    free(metrics);
}

/** One frame of a length, for the cadence test. */
static void frame_of(const MoTechProfilerApi *api, uint64_t ns) {
    pass(ns, 0);
    api->frame_end(api->self);
}

/** Frames of no time, of 37 Hz, of 984 Hz and of the longest time stay exact. */
static void test_cadences(void) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    config.verbosity = MOTECH_PROFILER_BASIC;
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    const MoTechProfilerApi *api = motech_profiler_api(run);
    frame_of(api, 0);
    frame_of(api, 27027027);
    frame_of(api, 1016260);
    api->gpu_time(api->self, UINT64_MAX);
    frame_of(api, UINT64_MAX);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    char *lines = read_file(folder, "spans.jsonl");
    CHECK_ONCE(lines, "\"DurationNanoseconds\":0,\"WorkNanoseconds\":0,");
    CHECK_ONCE(lines, "\"DurationNanoseconds\":27027027,\"WorkNanoseconds\":27027027,");
    CHECK_ONCE(lines, "\"DurationNanoseconds\":1016260,\"WorkNanoseconds\":1016260,");
    CHECK_ONCE(lines, "\"DurationNanoseconds\":18446744073709551615,");
    CHECK_ONCE(lines, "\"GpuNanoseconds\":18446744073709551615,");
    free(lines);
}

/* One zone and one arena of an inline header function, as two units hold them. */
static const MoTechProfileSite TWIN_A = {"Twin Run",          "src/a.h", 5, MOTECH_PROFILE_TAG_UI,
                                         MOTECH_PROFILE_WALL, 0};
static const MoTechProfileSite TWIN_B = {"Twin Run",          "src/a.h", 5, MOTECH_PROFILE_TAG_UI,
                                         MOTECH_PROFILE_WALL, 0};

/** Sites with the same labels make one series, since a metrics file may not hold one twice. */
static void test_twin_sites(void) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    const MoTechProfilerApi *api = motech_profiler_api(run);
    api->zone_begin(api->self, &TWIN_A);
    pass(10, 10);
    api->zone_end(api->self, &TWIN_A);
    api->zone_begin(api->self, &TWIN_B);
    pass(30, 30);
    api->zone_end(api->self, &TWIN_B);
    api->arena(api->self, &TWIN_A, 100, 512);
    api->arena(api->self, &TWIN_B, 200, 256);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    char *metrics = read_file(folder, "metrics.txt");
    CHECK_ONCE(metrics,
               "motech_zone_seconds_count{zone=\"Twin Run\",owner=\"ui\",site=\"a.h:5\"} ");
    CHECK_ONCE(metrics, "motech_zone_seconds_sum{zone=\"Twin Run\",owner=\"ui\",site=\"a.h:5\"} "
                        "0.000000040\n");
    CHECK_ONCE(metrics, "motech_zone_max_seconds{zone=\"Twin Run\",owner=\"ui\",site=\"a.h:5\"} "
                        "0.000000030\n");
    CHECK_ONCE(metrics, "motech_arena_used_bytes{zone=\"Twin Run\",owner=\"ui\",site=\"a.h:5\"} ");
    CHECK_ONCE(metrics, "motech_arena_peak_bytes{zone=\"Twin Run\",owner=\"ui\",site=\"a.h:5\"} "
                        "200\n");
    CHECK_ONCE(metrics, "motech_arena_capacity_bytes{zone=\"Twin Run\",owner=\"ui\","
                        "site=\"a.h:5\"} 512\n");
    free(metrics);
}

/* Names that differ only in bytes that the files write as a space. */
static const MoTechProfileSite TABBED = {
    "Odd\tRun", "src/a\nb.c", 6, MOTECH_PROFILE_TAG_UI, MOTECH_PROFILE_WALL, 0};
static const MoTechProfileSite SPACED = {
    "Odd Run", "src/a b.c", 6, MOTECH_PROFILE_TAG_UI, MOTECH_PROFILE_WALL, 0};
/* A name that such a byte ends is still not the shorter name. */
static const MoTechProfileSite LONGER = {"Odd Run\t",           "src/a b.c",         6,
                                         MOTECH_PROFILE_TAG_UI, MOTECH_PROFILE_WALL, 0};

/** Labels that are written alike make one series. */
static void test_written_twins(void) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    const MoTechProfilerApi *api = motech_profiler_api(run);
    const MoTechProfileSite *const sites[] = {&TABBED, &SPACED, &LONGER};
    for (size_t i = 0; i < sizeof sites / sizeof sites[0]; i++) {
        api->zone_begin(api->self, sites[i]);
        pass(10, 10);
        api->zone_end(api->self, sites[i]);
    }
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    char *metrics = read_file(folder, "metrics.txt");
    CHECK_ONCE(metrics,
               "motech_zone_seconds_count{zone=\"Odd Run\",owner=\"ui\",site=\"a b.c:6\"} 2\n");
    CHECK_ONCE(metrics,
               "motech_zone_seconds_count{zone=\"Odd Run \",owner=\"ui\",site=\"a b.c:6\"} 1\n");
    free(metrics);
}

/* The bounds of the plugin, so each table overflows by a known count. */
static MoTechProfileSite g_many_sites[MP_SITES + 1];
static const char g_many_stacks[MP_STACKS + 1];

/** Zones past the depth of a stack are counted as lost and their ends stay paired. */
static void test_full_depth(void) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    config.verbosity = MOTECH_PROFILER_BASIC;
    config.spans = 2 * MP_DEPTH;
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    const MoTechProfilerApi *api = motech_profiler_api(run);
    for (int i = 0; i < MP_DEPTH + 3; i++) {
        api->zone_begin(api->self, &STEP);
    }
    for (int i = 0; i < MP_DEPTH + 3; i++) {
        api->zone_end(api->self, &STEP);
    }
    CHECK(motech_profiler_close(run) == MOTECH_ERR_FULL);
    char *metrics = read_file(folder, "metrics.txt");
    CHECK_ONCE(metrics, "motech_zone_seconds_count{zone=\"World Step\",owner=\"physics\","
                        "site=\"a.c:2\"} 1024\n");
    CHECK_ONCE(metrics, "motech_profiler_lost_total 3\n");
    free(metrics);
}

/** A zone and a stack without room are counted as lost. */
static void test_full_tables(void) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    config.verbosity = MOTECH_PROFILER_BASIC;
    config.spans = 2 * MP_SITES;
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    const MoTechProfilerApi *api = motech_profiler_api(run);
    for (int i = 0; i <= MP_SITES; i++) {
        g_many_sites[i] = (MoTechProfileSite){"Many Zones",        "src/a.c", (uint32_t)i + 1, 0,
                                              MOTECH_PROFILE_WALL, 0};
        api->zone_begin(api->self, &g_many_sites[i]);
        api->zone_end(api->self, &g_many_sites[i]);
    }
    for (int i = 0; i <= MP_STACKS; i++) {
        api->stack(api->self, &g_many_stacks[i]);
    }
    api->stack(api->self, nullptr);
    CHECK(motech_profiler_close(run) == MOTECH_ERR_FULL);
    char *metrics = read_file(folder, "metrics.txt");
    CHECK_ONCE(metrics, "motech_profiler_lost_total 2\n");
    free(metrics);
}

#if MOTECH_PROFILE

/** The macros of the engine reach the plugin through the seam, also while functions are timed. */
static void test_seam(const char *map) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    config.function_map = map;
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    CHECK(motech_profile_bind(motech_profiler_api(run)) == MOTECH_OK);
    CHECK(motech_profile_bind(motech_profiler_api(run)) == MOTECH_ERR_EXISTS);
    {
        MOTECH_PROFILE_BEGIN(zone, "Seam Check", MOTECH_PROFILE_TAG_UI, MOTECH_PROFILE_CPU);
        pass(1234, 1000);
        MOTECH_PROFILE_COUNT(MOTECH_PROFILE_PASSES, 5);
        MOTECH_PROFILE_END(zone);
    }
    MOTECH_PROFILE_FRAME_END();
    CHECK(motech_profile_unbind(motech_profiler_api(run)) == MOTECH_OK);
    CHECK(motech_profile_unbind(motech_profiler_api(run)) == MOTECH_ERR_NOT_FOUND);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    char *lines = read_file(folder, "spans.jsonl");
    CHECK_ONCE(lines, "\"Action\":\"Seam Check\",\"Owner\":\"ui\"");
    CHECK_ONCE(lines, "\"DurationNanoseconds\":1234,\"CpuNanoseconds\":1000}");
    CHECK_ONCE(lines, "\"Passes\":5,");
    free(lines);
}

#endif

#if MOTECH_PROFILER_XRAY

static void timed_inner(void) {
    g_wall += 30;
    free(malloc(64));
}

static void timed_outer(void) {
    void (*volatile inner)(void) = timed_inner; /* a call that no optimizer folds */
    g_wall += 100;
    inner();
    inner();
    g_wall += 5;
}

/** A function that still runs when the profile ends, as the loop of a thread does. */
static int timed_to_the_end(MoTechProfiler *run) {
    void (*volatile inner)(void) = timed_inner;
    g_wall += 40;
    inner();
    return motech_profiler_close(run);
}

static void test_running_function(const char *map) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    config.function_map = map;
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    int (*volatile last)(MoTechProfiler *) = timed_to_the_end;
    CHECK(last(run) == MOTECH_OK);
    char *lines = read_file(folder, "spans.jsonl");
    CHECK_ONCE(lines, "\"Function\":\"timed_to_the_end\",\"Calls\":1,\"SelfNanoseconds\":40,"
                      "\"DurationNanoseconds\":70,");
    free(lines);
}

/** A function map that is cut, has no name or names no function of this build is refused. */
static void test_bad_maps(void) {
    static const char *const MAPS[] = {"", "- { id: 0, function-name: a }\n",
                                       "- { id: x, function-name: a }\n", "- { id: 1 }\n",
                                       "- { id: 999999999999999999999, function-name: a }\n"};
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    char path[4096];
    test_format(path, sizeof path, "%s/bad.map", folder);
    config.function_map = path;
    for (size_t i = 0; i < sizeof MAPS / sizeof MAPS[0]; i++) {
        FILE *file = fopen(path, "w");
        CHECK(file != nullptr && fputs(MAPS[i], file) >= 0 && fclose(file) == 0);
        CHECK(motech_profiler_create(&config, &run) == MOTECH_ERR_FORMAT);
    }
    config.function_map = folder;
    CHECK(motech_profiler_create(&config, &run) == MOTECH_ERR_IO);
    CHECK(!file_exists(folder, "spans.jsonl") && !file_exists(folder, "metrics.txt"));
}

static void test_functions(const char *map) {
    char folder[2048];
    MoTechProfiler *run = nullptr;
    MoTechProfilerConfig config = config_in(folder, sizeof folder);
    config.function_map = map;
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    void (*volatile outer)(void) = timed_outer;
    outer();
    outer();
    outer();
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    char *lines = read_file(folder, "spans.jsonl");
    CHECK_ONCE(lines, "\"Function\":\"timed_outer\",\"Calls\":3,\"SelfNanoseconds\":315,"
                      "\"DurationNanoseconds\":495,\"LongestNanoseconds\":165,"
                      "\"Allocations\":0,\"AllocatedBytes\":0}");
    CHECK_ONCE(lines, "\"Function\":\"timed_inner\",\"Calls\":6,\"SelfNanoseconds\":180,"
                      "\"DurationNanoseconds\":180,\"LongestNanoseconds\":30,"
                      "\"Allocations\":6,\"AllocatedBytes\":384}");
    free(lines);
}

#endif

int main(int argc, char **argv) {
    const int wanted = MOTECH_PROFILER_XRAY ? 3 : 2;
    if (argc != wanted) {
        (void)fprintf(stderr, "usage: %s folder%s\n", argv[0], wanted == 3 ? " map" : "");
        return 2;
    }
    g_folder = argv[1];
    mp_set_clocks(test_wall, test_cpu);
    test_refusals();
    test_folder_with_slash();
    test_too_many_blocks();
    test_exact_totals();
    test_stacks();
    test_budget();
    test_stopped_thread();
    test_threads();
    test_lost();
    test_reallocarray();
    test_cadences();
    test_full_depth();
    test_full_tables();
    test_twin_sites();
    test_written_twins();
#if MOTECH_PROFILE
    test_seam(argv[2]); /* null without XRay, where argv ends here */
#endif
    test_null_marks(); /* last of the plain tests, since a broken mark stops the program */
#if MOTECH_PROFILER_XRAY
    test_bad_maps();
    test_functions(argv[2]);
    test_running_function(argv[2]);
#endif
    if (g_failures != 0) {
        (void)fprintf(stderr, "%d check(s) failed\n", g_failures);
    }
    return g_failures != 0;
}

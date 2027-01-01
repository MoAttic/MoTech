#include "internal.h"

#include <dirent.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
 * The call trees of timed functions. The compiler puts the hooks into every function of this file,
 * but for those marked UNTIMED, and the clock moves only when a function works. Every total is
 * therefore exact. The argument is a folder to work in.
 */

#define UNTIMED [[gnu::no_instrument_function]]
/* A function that stays one, so Clang times it too. */
#define TIMED [[gnu::noinline]]

static int g_failures;
static _Atomic uint64_t g_wall = 1000;
static const char *g_folder;
static char g_run_folder[2048];
static jmp_buf g_back;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            (void)fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                  \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

UNTIMED static uint64_t test_wall(void) {
    return atomic_load(&g_wall);
}

UNTIMED static uint64_t test_cpu(void) {
    return 0;
}

/** Lets a function work for some milliseconds. */
UNTIMED static void work(uint64_t ms) {
    atomic_fetch_add(&g_wall, ms * 1000000);
}

/** Starts a run in a new folder. */
UNTIMED static MoTechProfiler *begin(uint32_t calls, uint64_t call_min_ns) {
    const int need = snprintf(g_run_folder, sizeof g_run_folder, "%s/calls-XXXXXX", g_folder);
    CHECK(need > 0 && (size_t)need < sizeof g_run_folder);
    CHECK(mkdtemp(g_run_folder) != nullptr);
    const MoTechProfilerConfig config = {.table = MOTECH_TABLE_HEADER(MoTechProfilerConfig),
                                         .product = "test",
                                         .commit = "0123abc",
                                         .out_dir = g_run_folder,
                                         .budget_ns = 1000000,
                                         .verbosity = MOTECH_PROFILER_DETAILED,
                                         .threads = 4,
                                         .spans = 4096,
                                         .allocations = 4096,
                                         .calls = calls,
                                         .call_min_ns = call_min_ns,
                                         .trace_frames = 1};
    MoTechProfiler *run = nullptr;
    const int rc = motech_profiler_create(&config, &run);
    CHECK(rc == MOTECH_OK);
    if (rc != MOTECH_OK) {
        exit(1);
    }
    CHECK(mp_enter()); /* keeps the seam, which is timed too, out of the tree */
    CHECK(motech_profile_bind(motech_profiler_api(run)) == MOTECH_OK);
    mp_leave();
    return run;
}

/** Ends a run and gives one of its files. */
UNTIMED static char *end(MoTechProfiler *run, int wanted, const char *name) {
    CHECK(mp_enter());
    CHECK(motech_profile_unbind(motech_profiler_api(run)) == MOTECH_OK);
    mp_leave();
    CHECK(motech_profiler_close(run) == wanted);
    char path[4096];
    const int need = snprintf(path, sizeof path, "%s/%s", g_run_folder, name);
    FILE *file = need > 0 && (size_t)need < sizeof path ? fopen(path, "r") : nullptr;
    char *text = (char *)calloc(1 << 20, 1);
    if (!file || !text) {
        (void)fprintf(stderr, "no %s\n", path);
        exit(1);
    }
    CHECK(fread(text, 1, (1 << 20) - 1, file) > 0);
    CHECK(fclose(file) == 0);
    return text;
}

/** Fails and prints the file when it does not hold a text once. */
UNTIMED static void check_once(const char *text, const char *wanted, int line) {
    const char *first = strstr(text, wanted);
    if (!first || strstr(first + 1, wanted)) {
        (void)fprintf(stderr, "line %d: not once: %s\n%s\n", line, wanted, text);
        g_failures++;
    }
}
#define CHECK_ONCE(text, wanted) check_once(text, wanted, __LINE__)

TIMED static void leaf(void) {
    work(1);
    free(malloc(64));
}

TIMED static void middle(void) {
    work(2);
    MOTECH_PROFILE_BEGIN(zone, "Leaf Run", MOTECH_PROFILE_TAG_PHYSICS, MOTECH_PROFILE_WALL);
    work(3);
    leaf();
    leaf();
    MOTECH_PROFILE_END(zone);
}

TIMED static void outer(void) {
    work(10);
    middle();
    middle();
    leaf();
}

/** Functions and zones nest in one tree, with exact totals, own times and counts. */
UNTIMED static void test_tree(void) {
    MoTechProfiler *run = begin(64, 1);
    outer();
    char *calls = end(run, MOTECH_OK, "calls.txt");
    CHECK_ONCE(calls, "Calls of test, 25.000 ms, 0 frames, 0 samples lost\n");
    CHECK_ONCE(calls, "    total ms      self ms      %        calls  call\n"
                      "      25.000       10.000  100.0            1  outer\n"
                      "      14.000        4.000   56.0            2    middle\n"
                      "      10.000        6.000   40.0            2      Leaf Run [physics]\n"
                      "       4.000        4.000   16.0            4        leaf\n"
                      "       1.000        1.000    4.0            1    leaf\n");
    CHECK_ONCE(calls, "Most time of their own, all threads\n"
                      "    total ms      self ms      %        calls  call\n"
                      "      25.000       10.000  100.0            1  outer\n"
                      "      10.000        6.000   40.0            2  Leaf Run [physics]\n"
                      "       5.000        5.000   20.0            5  leaf\n"
                      "      14.000        4.000   56.0            2  middle\n");
    free(calls);
}

/** The lines hold the same tree, and every span names the call around it. */
UNTIMED static void test_lines(void) {
    MoTechProfiler *run = begin(64, 1);
    middle();
    char *lines = end(run, MOTECH_OK, "spans.jsonl");
    CHECK_ONCE(lines, "{\"Kind\":\"Call\",\"Product\":\"test\",\"Source\":\"Function\","
                      "\"Action\":\"middle\",\"Call\":1,\"ParentCall\":0,\"Depth\":0,\"Thread\":0,"
                      "\"ThreadName\":\"Main\",\"Calls\":1,\"SelfNanoseconds\":2000000,"
                      "\"DurationNanoseconds\":7000000,\"LongestNanoseconds\":7000000,"
                      "\"Allocations\":0,\"AllocatedBytes\":0}\n");
    CHECK_ONCE(lines, "\"Source\":\"Zone\",\"Action\":\"Leaf Run\",\"Call\":2,\"ParentCall\":1,"
                      "\"Depth\":1,");
    CHECK_ONCE(lines, "\"Action\":\"leaf\",\"Call\":3,\"ParentCall\":2,\"Depth\":2,\"Thread\":0,"
                      "\"ThreadName\":\"Main\",\"Calls\":2,\"SelfNanoseconds\":2000000,"
                      "\"DurationNanoseconds\":2000000,\"LongestNanoseconds\":1000000,"
                      "\"Allocations\":2,\"AllocatedBytes\":128}\n");
    /* the zone opened first, then the first leaf asked for a number, and middle closed last */
    CHECK_ONCE(lines, "\"Action\":\"Leaf Run\",\"Owner\":\"physics\",\"Frame\":0,"
                      "\"SpanID\":\"0000000000000001\",\"ParentSpanID\":\"0000000000000004\"");
    CHECK_ONCE(lines, "\"Action\":\"leaf\",\"Owner\":\"physics\",\"Frame\":0,"
                      "\"SpanID\":\"0000000000000002\",\"ParentSpanID\":\"0000000000000001\"");
    CHECK_ONCE(lines, "\"Action\":\"middle\",\"Owner\":\"none\",\"Frame\":0,"
                      "\"SpanID\":\"0000000000000004\",\"ParentSpanID\":\"\"");
    free(lines);
}

/** A short call has no span of its own unless a span inside it names it, and still counts. */
UNTIMED static void test_short_calls(void) {
    MoTechProfiler *run = begin(64, 8000000);
    middle();
    char *lines = end(run, MOTECH_OK, "spans.jsonl");
    CHECK_ONCE(lines, "\"Kind\":\"Span\",\"Product\":\"test\",\"Source\":\"Zone\"");
    CHECK_ONCE(lines, "\"Kind\":\"Span\",\"Product\":\"test\",\"Source\":\"Function\","
                      "\"Action\":\"middle\"");
    CHECK_ONCE(lines, "\"Action\":\"leaf\",\"Call\":3,");
    free(lines);
}

/** The trace is one list of events that nest by their times. */
UNTIMED static void test_trace(void) {
    MoTechProfiler *run = begin(64, 1);
    middle();
    char *trace = end(run, MOTECH_OK, "trace.json");
    CHECK_ONCE(trace, "{\"name\":\"middle\",\"cat\":\"none\",\"ph\":\"X\",\"ts\":0.000,"
                      "\"dur\":7000.000,\"pid\":1,\"tid\":0,\"args\":{\"us\":7000.000}}");
    CHECK_ONCE(trace, "{\"name\":\"Leaf Run\",\"cat\":\"physics\",\"ph\":\"X\",\"ts\":2000.000,"
                      "\"dur\":5000.000,");
    free(trace);
}

/** Calls itself and works a millisecond at each level. */
TIMED static void recurse(int levels) {
    work(1);
    void (*volatile again)(int) = recurse; /* a call that no optimizer turns into a loop */
    if (levels > 1) {
        again(levels - 1);
    }
}

/** A call inside itself has a row of its own, and the sum counts its time once. */
UNTIMED static void test_recursion(void) {
    MoTechProfiler *run = begin(64, 1);
    recurse(3);
    char *calls = end(run, MOTECH_OK, "calls.txt");
    CHECK_ONCE(calls, "       3.000        1.000  100.0            1  recurse\n"
                      "       2.000        1.000   66.7            1    recurse\n"
                      "       1.000        1.000   33.3            1      recurse\n");
    CHECK_ONCE(calls, "       3.000        3.000  100.0            3  recurse\n");
    free(calls);
}

TIMED static void leave(void) {
    work(4);
    longjmp(g_back, 1);
}

TIMED static void leave_deeper(void) {
    work(1);
    leave();
}

TIMED static void catch_and_go_on(void) {
    if (setjmp(g_back) == 0) {
        leave_deeper();
    }
    leaf();
}

/** What runs after a long jump or an exception hangs below the function that caught it. */
UNTIMED static void test_left_calls(void) {
    MoTechProfiler *run = begin(64, 1);
    catch_and_go_on();
    char *calls = end(run, MOTECH_OK, "calls.txt");
    CHECK_ONCE(calls, "       6.000        0.000  100.0            1  catch_and_go_on\n"
                      "       5.000        1.000   83.3            1    leave_deeper\n"
                      "       4.000        4.000   66.7            1      leave\n"
                      "       1.000        1.000   16.7            1    leaf\n");
    free(calls);
}

/** A full tree keeps the time in the outer call and says that it lost the rows. */
UNTIMED static void test_full_tree(void) {
    MoTechProfiler *run = begin(2, 1);
    outer();
    char *calls = end(run, MOTECH_ERR_FULL, "calls.txt");
    CHECK_ONCE(calls, "      25.000       11.000  100.0            1  outer\n"
                      "      14.000       14.000   56.0            2    middle\n");
    free(calls);
}

/** A function that still runs at the end, as the loop of a thread does, is in the tree. */
TIMED static char *end_inside(MoTechProfiler *run) {
    work(5);
    leaf();
    return end(run, MOTECH_OK, "calls.txt");
}

UNTIMED static void test_running(void) {
    char *calls = end_inside(begin(64, 1));
    CHECK_ONCE(calls, "       6.000        5.000  100.0            1  end_inside\n"
                      "       1.000        1.000   16.7            1    leaf\n");
    free(calls);
}

/** Names its thread as a game does, after the thread was seen first. */
TIMED static void *timed_thread([[maybe_unused]] void *unused) {
    CHECK(pthread_setname_np(pthread_self(), "Mixer") == 0);
    leaf();
    return nullptr;
}

/** Each thread has a tree of its own, under its name. */
UNTIMED static void test_thread_trees(void) {
    MoTechProfiler *run = begin(64, 1);
    leaf();
    pthread_t thread; /* thrd_create is a timed function of its header on Android before API 30 */
    CHECK(pthread_create(&thread, nullptr, timed_thread, nullptr) == 0);
    CHECK(pthread_join(thread, nullptr) == 0);
    char *calls = end(run, MOTECH_OK, "calls.txt");
    CHECK_ONCE(calls, "\nThread 0 Main\n");
    CHECK_ONCE(calls, "\nThread 1 Mixer\n"
                      "    total ms      self ms      %        calls  call\n"
                      "       1.000        0.000  100.0            1  timed_thread\n"
                      "       1.000        1.000  100.0            1    leaf\n");
    free(calls);
}

/** Code without a symbol is named by its file and offset, which a symbolizer reads. */
UNTIMED static void test_names(void) {
    CHECK(strcmp(mp_function_name((const void *)(uintptr_t)leaf), "leaf") == 0);
    const char *inside = mp_function_name((const void *)((uintptr_t)leaf + 2));
    CHECK(strncmp(inside, "test_calls+0x", strlen("test_calls+0x")) == 0);
    CHECK(strcmp(mp_function_name((const void *)2), "unknown+0x2") == 0);
    mp_names_free();
}

/** The switch makes a folder for each run, and refuses what it cannot do. */
UNTIMED static void test_switch(void) {
    const int need = snprintf(g_run_folder, sizeof g_run_folder, "%s/switch-XXXXXX", g_folder);
    CHECK(need > 0 && (size_t)need < sizeof g_run_folder);
    CHECK(mkdtemp(g_run_folder) != nullptr);
    CHECK(motech_profiler_stop() == MOTECH_ERR_NOT_FOUND);
    CHECK(motech_profiler_start(nullptr) == MOTECH_ERR_INVALID);
    CHECK(motech_profiler_start("/nowhere/at/all") == MOTECH_ERR_IO);
    for (int i = 0; i < 2; i++) {
        CHECK(motech_profiler_start(g_run_folder) == MOTECH_OK);
        CHECK(motech_profiler_start(g_run_folder) == MOTECH_ERR_EXISTS);
        outer();
        CHECK(motech_profiler_stop() == MOTECH_OK);
    }
    DIR *folder = opendir(g_run_folder);
    CHECK(folder != nullptr);
    int runs = 0;
    for (const struct dirent *entry; folder && (entry = readdir(folder));) {
        runs += strncmp(entry->d_name, "run-", strlen("run-")) == 0;
    }
    CHECK(runs == 2);
    CHECK(folder && closedir(folder) == 0);
}

UNTIMED int main(int argc, char **argv) {
    if (argc != 2) {
        (void)fprintf(stderr, "usage: %s folder\n", argv[0]);
        return 2;
    }
    g_folder = argv[1];
    mp_set_clocks(test_wall, test_cpu);
    CHECK(pthread_setname_np(pthread_self(), "Main") == 0); /* an emulator gives its own name */
    test_tree();
    test_lines();
    test_short_calls();
    test_trace();
    test_recursion();
    test_left_calls();
    test_full_tree();
    test_running();
    test_thread_trees();
    test_names();
    test_switch();
    if (g_failures != 0) {
        (void)fprintf(stderr, "%d check(s) failed\n", g_failures);
    }
    return g_failures != 0;
}

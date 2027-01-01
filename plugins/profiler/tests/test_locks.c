#include "internal.h"

#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>
#include <time.h>
#include <unistd.h>

/*
 * Threads that wait for each other. The clock moves only when a thread works, and a thread gives a
 * lock back only when it sees the other one wait, so the contention is real and every time is
 * exact. The argument is a folder to work in.
 */

constexpr uint64_t MS = 1000000;

static int g_failures;
static _Atomic uint64_t g_wall = 1000;
static const char *g_folder;
static char g_run_folder[2048];

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            (void)fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                  \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

static uint64_t test_wall(void) {
    return atomic_load(&g_wall);
}

static uint64_t test_cpu(void) {
    return 0;
}

/** Lets a thread work for some milliseconds. */
static void work(uint64_t ms) {
    atomic_fetch_add(&g_wall, ms * MS);
}

/** Starts a run in a new folder. */
static MoTechProfiler *begin(void) {
    const int need = snprintf(g_run_folder, sizeof g_run_folder, "%s/locks-XXXXXX", g_folder);
    CHECK(need > 0 && (size_t)need < sizeof g_run_folder);
    CHECK(mkdtemp(g_run_folder) != nullptr);
    const MoTechProfilerConfig config = {.table = MOTECH_TABLE_HEADER(MoTechProfilerConfig),
                                         .product = "test",
                                         .commit = "0123abc",
                                         .out_dir = g_run_folder,
                                         .budget_ns = MS,
                                         .verbosity = MOTECH_PROFILER_DETAILED,
                                         .threads = 4,
                                         .spans = 4096,
                                         .allocations = 4096,
                                         .calls = 256,
                                         .call_min_ns = 1,
                                         .trace_frames = 1};
    MoTechProfiler *run = nullptr;
    if (motech_profiler_create(&config, &run) != MOTECH_OK) {
        (void)fprintf(stderr, "no run in %s\n", g_run_folder);
        exit(1);
    }
    return run;
}

/** Reads a file of the last run. */
static char *read_file(const char *name) {
    enum { ROOM = 1 << 20 };
    char path[4096];
    const int need = snprintf(path, sizeof path, "%s/%s", g_run_folder, name);
    FILE *file = need > 0 && (size_t)need < sizeof path ? fopen(path, "r") : nullptr;
    char *text = (char *)calloc(ROOM, 1);
    if (!file || !text) {
        (void)fprintf(stderr, "no %s\n", path);
        exit(1);
    }
    CHECK(fread(text, 1, ROOM - 1, file) > 0);
    CHECK(fclose(file) == 0);
    return text;
}

/** Fails and prints the file when it does not hold a text once. */
static void check_once(const char *text, const char *wanted, int line) {
    const char *first = strstr(text, wanted);
    if (!first || strstr(first + 1, wanted)) {
        (void)fprintf(stderr, "line %d: not once: %s\n%s\n", line, wanted, text);
        g_failures++;
    }
}
#define CHECK_ONCE(text, wanted) check_once(text, wanted, __LINE__)

/** Returns when a thread waits for a lock. */
static void await_waiter(const void *at) {
    while (mp_lock_waiting(at) == 0) {
        thrd_yield();
    }
}

/** Starts a thread. */
static pthread_t start(void *(*body)(void *)) {
    pthread_t thread;
    if (pthread_create(&thread, nullptr, body, nullptr) != 0) {
        (void)fprintf(stderr, "no thread\n");
        exit(1);
    }
    return thread;
}

static pthread_mutex_t g_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static pthread_rwlock_t g_rwlock = PTHREAD_RWLOCK_INITIALIZER;
static sem_t g_semaphore;
static bool g_ready;

/** Takes the mutex that main holds. */
static void *take_mutex([[maybe_unused]] void *unused) {
    CHECK(pthread_setname_np(pthread_self(), "Waiter") == 0);
    CHECK(pthread_mutex_lock(&g_mutex) == 0);
    CHECK(pthread_mutex_unlock(&g_mutex) == 0);
    return nullptr;
}

/** A held mutex gives a wait with its exact time, its name, and an arrow from the thread that held
 * it. A free one counts and gives no wait. */
static void test_mutex(void) {
    MoTechProfiler *run = begin();
    CHECK(pthread_mutex_lock(&g_mutex) == 0);
    const pthread_t waiter = start(take_mutex);
    await_waiter(&g_mutex);
    work(5);
    CHECK(pthread_mutex_unlock(&g_mutex) == 0);
    CHECK(pthread_join(waiter, nullptr) == 0);
    CHECK(motech_profiler_close(run) == MOTECH_OK);

    char *calls = read_file("calls.txt");
    CHECK_ONCE(calls, "\nThread 1 Waiter\n"
                      "    total ms      self ms      %        calls  call\n"
                      "       5.000        5.000  100.0            1  Mutex Wait [sync]\n");
    CHECK_ONCE(calls, "\nWaits for another thread, 1 locks were free\n"
                      "     wait ms   longest ms        waits     handoffs   handoff ms  what\n"
                      "       5.000        5.000            1            1        0.000  "
                      "Mutex Wait g_mutex\n");
    free(calls);
    char *lines = read_file("spans.jsonl");
    CHECK_ONCE(lines,
               "\"Source\":\"Zone\",\"Action\":\"Mutex Wait\",\"Owner\":\"sync\",\"Frame\":0,");
    CHECK_ONCE(lines, "\"Source\":\"Handoff\",\"Action\":\"Mutex Wait\",\"Owner\":\"sync\",");
    CHECK_ONCE(lines, "\"Thread\":1,\"FromThread\":0,\"StartedNanoseconds\":5000000,"
                      "\"DurationNanoseconds\":0}\n");
    CHECK_ONCE(lines, "{\"Kind\":\"Wait\",\"Product\":\"test\",\"Action\":\"Mutex Wait\","
                      "\"Object\":\"g_mutex\",\"Waits\":1,\"DurationNanoseconds\":5000000,"
                      "\"LongestNanoseconds\":5000000,\"Handoffs\":1,\"HandoffNanoseconds\":0}\n");
    free(lines);
    char *trace = read_file("trace.json");
    CHECK_ONCE(trace, "{\"name\":\"Mutex Wait\",\"cat\":\"sync\",\"ph\":\"X\",\"ts\":0.000,"
                      "\"dur\":5000.000,\"pid\":1,\"tid\":1,");
    CHECK_ONCE(trace, "{\"name\":\"Mutex Wait\",\"cat\":\"handoff\",\"ph\":\"s\",");
    CHECK_ONCE(trace, "\"ts\":5000.000,\"pid\":1,\"tid\":0}");
    CHECK_ONCE(trace, "{\"name\":\"Mutex Wait\",\"cat\":\"handoff\",\"ph\":\"f\",\"bp\":\"e\",");
    CHECK_ONCE(trace, "{\"name\":\"thread_name\",\"ph\":\"M\",\"pid\":1,\"tid\":1,"
                      "\"args\":{\"name\":\"Waiter\"}}");
    free(trace);
    char *metrics = read_file("metrics.txt");
    CHECK_ONCE(metrics, "motech_lock_waits_total 1\n");
    CHECK_ONCE(metrics, "motech_handoffs_total 1\n");
    free(metrics);
}

/** Waits until main says that it is ready. */
static void *take_condition([[maybe_unused]] void *unused) {
    CHECK(pthread_mutex_lock(&g_mutex) == 0);
    while (!g_ready) {
        CHECK(pthread_cond_wait(&g_cond, &g_mutex) == 0);
    }
    CHECK(pthread_mutex_unlock(&g_mutex) == 0);
    return nullptr;
}

/** A thread that was signaled and still waits for the mutex shows the time of the handoff. */
static void test_condition(void) {
    MoTechProfiler *run = begin();
    g_ready = false;
    const pthread_t waiter = start(take_condition);
    await_waiter(&g_cond);
    CHECK(pthread_mutex_lock(&g_mutex) == 0); /* the waiter gives it back once it really waits */
    work(4);
    g_ready = true;
    CHECK(pthread_cond_signal(&g_cond) == 0);
    work(3);
    CHECK(pthread_mutex_unlock(&g_mutex) == 0);
    CHECK(pthread_join(waiter, nullptr) == 0);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    char *calls = read_file("calls.txt");
    CHECK_ONCE(calls, "       7.000        7.000            1            1        3.000  "
                      "Condition Wait g_cond\n");
    free(calls);
}

static void *take_others([[maybe_unused]] void *unused) {
    CHECK(pthread_rwlock_rdlock(&g_rwlock) == 0);
    CHECK(pthread_rwlock_unlock(&g_rwlock) == 0);
    CHECK(sem_wait(&g_semaphore) == 0);
    return nullptr;
}

/** A read write lock, a semaphore and a join each give a wait under their own name. */
static void test_other_waits(void) {
    MoTechProfiler *run = begin();
    CHECK(sem_init(&g_semaphore, 0, 1) == 0);
    CHECK(sem_wait(&g_semaphore) == 0); /* free */
    CHECK(pthread_rwlock_wrlock(&g_rwlock) == 0);
    const pthread_t waiter = start(take_others);
    await_waiter(&g_rwlock);
    work(2);
    CHECK(pthread_rwlock_unlock(&g_rwlock) == 0);
    await_waiter(&g_semaphore);
    work(1);
    CHECK(sem_post(&g_semaphore) == 0);
    CHECK(pthread_join(waiter, nullptr) == 0);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    CHECK(sem_destroy(&g_semaphore) == 0);
    char *calls = read_file("calls.txt");
    CHECK_ONCE(calls, "       2.000        2.000            1            1        0.000  "
                      "Read Lock Wait g_rwlock\n");
    CHECK_ONCE(calls, "       1.000        1.000            1            1        0.000  "
                      "Semaphore Wait g_semaphore\n");
    free(calls);
    char *metrics = read_file("metrics.txt");
    CHECK_ONCE(metrics, "motech_lock_free_total 2\n");
    free(metrics);
    char *lines = read_file("spans.jsonl");
    CHECK_ONCE(lines, "\"Kind\":\"Span\",\"Product\":\"test\",\"Source\":\"Zone\","
                      "\"Action\":\"Thread Join\"");
    free(lines);
}

static mtx_t g_c_mutex;
static cnd_t g_c_cond;

static int take_c_mutex([[maybe_unused]] void *unused) {
    CHECK(mtx_lock(&g_c_mutex) == thrd_success);
    while (!g_ready) {
        CHECK(cnd_wait(&g_c_cond, &g_c_mutex) == thrd_success);
    }
    CHECK(mtx_unlock(&g_c_mutex) == thrd_success);
    return 0;
}

/** The threads of C are timed as the ones of POSIX are. */
static void test_c_threads(void) {
    MoTechProfiler *run = begin();
    g_ready = false;
    CHECK(mtx_init(&g_c_mutex, mtx_plain) == thrd_success);
    CHECK(cnd_init(&g_c_cond) == thrd_success);
    CHECK(mtx_lock(&g_c_mutex) == thrd_success);
    thrd_t waiter;
    CHECK(thrd_create(&waiter, take_c_mutex, nullptr) == thrd_success);
    await_waiter(&g_c_mutex);
    work(6);
    CHECK(mtx_unlock(&g_c_mutex) == thrd_success);
    await_waiter(&g_c_cond);
    while (mtx_trylock(&g_c_mutex) == thrd_busy) { /* a try is no wait, so the row stays exact */
        thrd_yield();
    }
    work(1);
    g_ready = true;
    CHECK(cnd_broadcast(&g_c_cond) == thrd_success);
    CHECK(mtx_unlock(&g_c_mutex) == thrd_success);
    CHECK(thrd_join(waiter, nullptr) == thrd_success);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    mtx_destroy(&g_c_mutex);
    cnd_destroy(&g_c_cond);
    char *calls = read_file("calls.txt");
    CHECK_ONCE(calls, "       6.000        6.000            1            1        0.000  "
                      "Mutex Wait g_c_mutex\n");
    CHECK_ONCE(calls, "       1.000        1.000            1            1        0.000  "
                      "Condition Wait g_c_cond\n");
    free(calls);
}

/** A wait that ends by its time, and a mutex that refuses, give the program what the C library
 * gives. */
static void test_results(void) {
    MoTechProfiler *run = begin();
    static const struct timespec PAST = {.tv_sec = 1};
    pthread_mutexattr_t checks;
    pthread_mutex_t mutex;
    CHECK(pthread_mutexattr_init(&checks) == 0);
    CHECK(pthread_mutexattr_settype(&checks, PTHREAD_MUTEX_ERRORCHECK) == 0);
    CHECK(pthread_mutex_init(&mutex, &checks) == 0);
    CHECK(pthread_mutex_unlock(&mutex) == EPERM);
    CHECK(pthread_mutex_lock(&mutex) == 0);
    CHECK(pthread_mutex_lock(&mutex) == EDEADLK);
    CHECK(pthread_cond_timedwait(&g_cond, &mutex, &PAST) == ETIMEDOUT);
    CHECK(pthread_mutex_unlock(&mutex) == 0);
    CHECK(pthread_mutex_destroy(&mutex) == 0);
    CHECK(pthread_mutexattr_destroy(&checks) == 0);
    CHECK(sem_init(&g_semaphore, 0, 0) == 0);
    errno = 0;
    CHECK(sem_timedwait(&g_semaphore, &PAST) == -1 && errno == ETIMEDOUT);
    CHECK(sem_destroy(&g_semaphore) == 0);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    char *lines = read_file("spans.jsonl");
    CHECK_ONCE(lines, "\"Action\":\"Mutex Wait\",\"Object\":\"0x"); /* on the stack, so no name */
    CHECK(strstr(lines, "\"Source\":\"Handoff\"") == nullptr);      /* nobody gave any of them */
    free(lines);
}

static const MoTechProfileSite JOB = {
    "Job Take", __FILE__, __LINE__, MOTECH_PROFILE_TAG_GAME, MOTECH_PROFILE_WALL, 0};
static int g_job;

/** Takes the job that main sent. */
static void *take_job([[maybe_unused]] void *unused) {
    const MoTechProfilerApi *api = motech_profiler_api(nullptr);
    api->take(api->self, &JOB, &g_job);
    api->take(api->self, &JOB, &g_job); /* it is taken already */
    return nullptr;
}

/** A queue without a lock marks its handoffs, and the time in the queue is exact. */
static void test_marked_handoff(void) {
    MoTechProfiler *run = begin();
    const MoTechProfilerApi *api = motech_profiler_api(run);
    CHECK(api->now(api->self) == atomic_load(&g_wall));
    api->take(api->self, &JOB, &g_job); /* nobody sent it */
    api->send(api->self, nullptr);
    api->take(api->self, nullptr, &g_job);
    api->send(api->self, &g_job);
    work(8);
    CHECK(pthread_join(start(take_job), nullptr) == 0);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    char *calls = read_file("calls.txt");
    CHECK_ONCE(calls, "       0.000        0.000            0            1        8.000  "
                      "Job Take g_job\n");
    free(calls);
    char *lines = read_file("spans.jsonl");
    CHECK_ONCE(lines, "\"Source\":\"Handoff\",\"Action\":\"Job Take\",\"Owner\":\"game\",");
    CHECK_ONCE(lines, "\"Thread\":1,\"FromThread\":0,\"StartedNanoseconds\":0,"
                      "\"DurationNanoseconds\":8000000}\n");
    free(lines);
}

static const MoTechProfileSite SHADOWS = {
    "Shadow Draw", __FILE__, __LINE__, MOTECH_PROFILE_TAG_GPU, MOTECH_PROFILE_WALL, 0};

/** The passes of the GPU have a track, a line each and their sums. One that the clock of the CPU
 * does not know is in the lines and the sums alone. */
static void test_gpu_passes(void) {
    MoTechProfiler *run = begin();
    const MoTechProfilerApi *api = motech_profiler_api(run);
    const uint64_t start_ns = atomic_load(&g_wall) + 2 * MS;
    api->gpu_pass(api->self, &SHADOWS, start_ns, 3 * MS);
    api->gpu_pass(api->self, &SHADOWS, 0, MS);
    api->gpu_pass(api->self, nullptr, 0, MS);
    api->count(api->self, MOTECH_PROFILE_PIPELINE_CREATES, 1);
    api->count(api->self, MOTECH_PROFILE_COLD_COMPILES, 1);
    api->count(api->self, MOTECH_PROFILE_COLD_COMPILE_NS, 31000 * MS);
    api->frame_end(api->self);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    char *calls = read_file("calls.txt");
    CHECK_ONCE(calls, "\nPasses of the GPU\n"
                      "    total ms   longest ms       passes  pass\n"
                      "       4.000        3.000            2  Shadow Draw [gpu]\n");
    CHECK_ONCE(calls, "\nCompiles of 1 pipelines and 0 shaders\n"
                      "    total ms     compiles\n"
                      "   31000.000            1  cold\n"
                      "       0.000            0  warm\n");
    free(calls);
    char *lines = read_file("spans.jsonl");
    CHECK_ONCE(lines,
               "\"Thread\":0,\"StartedNanoseconds\":2000000,\"DurationNanoseconds\":3000000}\n");
    CHECK_ONCE(lines, "\"Thread\":0,\"DurationNanoseconds\":1000000}\n");
    CHECK_ONCE(lines,
               "{\"Kind\":\"GpuPass\",\"Product\":\"test\",\"Action\":\"Shadow Draw\","
               "\"Passes\":2,\"DurationNanoseconds\":4000000,\"LongestNanoseconds\":3000000}\n");
    CHECK_ONCE(lines, "\"PipelineCreates\":1,\"ShaderCreates\":0,\"ColdCompiles\":1,"
                      "\"WarmCompiles\":0,\"ColdCompileNanoseconds\":31000000000,"
                      "\"WarmCompileNanoseconds\":0}\n");
    free(lines);
    char *trace = read_file("trace.json");
    CHECK_ONCE(trace, "{\"name\":\"Shadow Draw\",\"cat\":\"gpu\",\"ph\":\"X\",\"ts\":2000.000,"
                      "\"dur\":3000.000,\"pid\":1,\"tid\":320,");
    CHECK_ONCE(trace, "\"tid\":320,\"args\":{\"name\":\"GPU\"}}");
    free(trace);
    char *metrics = read_file("metrics.txt");
    CHECK_ONCE(metrics, "motech_gpu_pass_seconds_total{zone=\"Shadow Draw\",owner=\"gpu\",");
    CHECK_ONCE(metrics, "motech_gpu_cold_compile_nanoseconds_total 31000000000\n");
    free(metrics);
}

static _Atomic bool g_park, g_parked;
static thread_local bool g_is_parker;

/** A clock that keeps one thread inside the hook that reads it. */
static uint64_t parking_wall(void) {
    if (g_is_parker && atomic_load(&g_park)) {
        atomic_store(&g_parked, true);
        while (atomic_load(&g_park)) {
            thrd_yield();
        }
    }
    return test_wall();
}

/** Enters a hook and stays in it until main lets it go. */
static void *park_in_hook([[maybe_unused]] void *unused) {
    g_is_parker = true;
    mp_function_begin((const void *)(uintptr_t)park_in_hook,
                      (MpPlace){.frame = 1, .outer_frame = 2});
    mp_function_end((const void *)(uintptr_t)park_in_hook);
    return nullptr;
}

/** A thread that stands still in the middle of a hook stops no hook of another thread, so no hook
 * holds a lock. With one this test would hang, and CTest would end it. */
static void test_no_lock_in_hooks(void) {
    enum { ROUNDS = 1000 };
    const MoTechProfilerApi *api = motech_profiler_api(nullptr);
    mp_set_clocks(parking_wall, test_cpu);
    MoTechProfiler *run = begin();
    atomic_store(&g_park, true);
    const pthread_t parked = start(park_in_hook);
    while (!atomic_load(&g_parked)) {
        thrd_yield();
    }
    for (int i = 0; i < ROUNDS; i++) {
        mp_function_begin((const void *)&g_job, (MpPlace){.frame = 1, .outer_frame = 2});
        api->zone_begin(api->self, &JOB);
        api->count(api->self, MOTECH_PROFILE_DRAWS, 1);
        api->send(api->self, &g_job);
        api->take(api->self, &JOB, &g_job);
        CHECK(pthread_mutex_lock(&g_mutex) == 0);
        CHECK(pthread_mutex_unlock(&g_mutex) == 0);
        api->zone_end(api->self, &JOB);
        mp_function_end((const void *)&g_job);
    }
    atomic_store(&g_park, false);
    CHECK(pthread_join(parked, nullptr) == 0);
    CHECK(motech_profiler_close(run) == MOTECH_OK);
    mp_set_clocks(test_wall, test_cpu);
    char *metrics = read_file("metrics.txt");
    CHECK_ONCE(metrics, "motech_lock_free_total 1000\n");
    CHECK_ONCE(metrics, "motech_handoffs_total 1000\n");
    CHECK_ONCE(metrics, "motech_gpu_draws_total 1000\n");
    free(metrics);
}

int main(int argc, char **argv) {
    if (argc != 2) {
        (void)fprintf(stderr, "usage: %s folder\n", argv[0]);
        return 2;
    }
    g_folder = argv[1];
    mp_set_clocks(test_wall, test_cpu);
    test_mutex();
    test_condition();
    test_other_waits();
    test_c_threads();
    test_results();
    test_marked_handoff();
    test_gpu_passes();
    test_no_lock_in_hooks();
    if (g_failures != 0) {
        (void)fprintf(stderr, "%d check(s) failed\n", g_failures);
    }
    return g_failures != 0;
}

#include "test_host.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

constexpr int64_t US_PER_SECOND = 1000000;

#ifdef __EMSCRIPTEN__
#include <emscripten/em_js.h>

/*
 * Emscripten answers the CPU clocks of clock_gettime with wall time, so a busy machine would spend
 * the budget of a test that waits for a core. Node knows the CPU time of the thread the test runs
 * on.
 */
EM_JS(double, test_node_cpu_us, (void), {
    const used = process.threadCpuUsage();
    return used.user + used.system;
})

int64_t test_host_cpu_us(void) {
    const double used = test_node_cpu_us();
    return (int64_t)used;
}
#else
constexpr int64_t NS_PER_US = 1000;

int64_t test_host_cpu_us(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) {
        return 0;
    }
    return (int64_t)ts.tv_sec * US_PER_SECOND + ts.tv_nsec / NS_PER_US;
}
#endif

static void on_limit([[maybe_unused]] int sig) {
    static const char msg[] = "test budget of CPU time exceeded\n";
    ssize_t written = write(STDERR_FILENO, msg, sizeof(msg) - 1);
    (void)written;
    _exit(3);
}

void test_host_limit_cpu(int64_t microseconds) {
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = on_limit;
    if (sigemptyset(&action.sa_mask) != 0 || sigaction(SIGPROF, &action, nullptr) != 0) {
        (void)fprintf(stderr, "cannot install the test budget handler\n");
        exit(1);
    }
    /* the system refuses a timer whose microseconds make up a second or more */
    struct itimerval timer = {
        {0, 0},
        {(time_t)(microseconds / US_PER_SECOND), (suseconds_t)(microseconds % US_PER_SECOND)}};
    if (setitimer(ITIMER_PROF, &timer, nullptr) != 0) {
        (void)fprintf(stderr, "cannot arm the test timer\n");
        exit(1);
    }
}

bool test_host_scratch_dir(char *name, size_t cap) {
    int n = snprintf(name, cap, "motech_test_XXXXXX");
    return n > 0 && (size_t)n < cap && mkdtemp(name) != nullptr;
}

bool test_host_symlink(const char *target, const char *path, [[maybe_unused]] bool folder) {
    return symlink(target, path) == 0;
}

bool test_host_private(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 &&
           ((unsigned)st.st_mode & ((unsigned)S_IRWXG | (unsigned)S_IRWXO)) == 0;
}

void *test_host_hold(const char *path) {
    return fopen(path, "rb");
}

bool test_host_held(void *file, const char *text) {
    FILE *f = file;
    bool same = true;
    for (const char *c = text; *c != '\0'; c++) {
        same = same && fgetc(f) == (unsigned char)*c;
    }
    return fclose(f) == 0 && same;
}

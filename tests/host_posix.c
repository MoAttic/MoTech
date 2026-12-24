#include "test_host.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

long test_host_cpu_us(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) {
        return 0;
    }
    return (long)ts.tv_sec * 1000000L + ts.tv_nsec / 1000L;
}

static void on_limit([[maybe_unused]] int sig) {
    static const char msg[] = "test budget of CPU time exceeded\n";
    ssize_t written = write(STDERR_FILENO, msg, sizeof(msg) - 1);
    (void)written;
    _exit(3);
}

void test_host_limit_cpu(long microseconds) {
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = on_limit;
    if (sigemptyset(&action.sa_mask) != 0 || sigaction(SIGPROF, &action, nullptr) != 0) {
        (void)fprintf(stderr, "cannot install the test budget handler\n");
        exit(1);
    }
    struct itimerval timer = {{0, 0}, {0, (suseconds_t)microseconds}};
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

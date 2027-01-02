#include "tiny_host.h"

#include <stdlib.h>
#include <sys/resource.h>
#include <time.h>

/* Reads a clock of the system. */
static uint64_t read_clock(clockid_t clock) {
    struct timespec now = {0};
    if (clock_gettime(clock, &now) != 0) {
        abort();
    }
    return (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
}

static uint64_t steady_ns(void) {
    return read_clock(CLOCK_MONOTONIC);
}

static uint64_t process_ns(void) {
    return read_clock(CLOCK_PROCESS_CPUTIME_ID);
}

static uint64_t process_peak(void) {
    struct rusage used = {0};
    if (getrusage(RUSAGE_SELF, &used) != 0) {
        abort();
    }
    return (uint64_t)used.ru_maxrss * 1024u; /* Linux counts it in KiB */
}

static double machine_load(void) {
    double load = 0.0;
    if (getloadavg(&load, 1) != 1) {
        abort();
    }
    return load;
}

MoTechTinyHost motech_tiny_host_real(void) {
    return (MoTechTinyHost){steady_ns, process_ns, process_peak, machine_load};
}

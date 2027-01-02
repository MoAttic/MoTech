#include "tiny_clock.h"

#include <stdatomic.h>

static MoTechTinyClock g_clock;
static _Atomic uint64_t g_reads, g_now, g_cpu;

static uint64_t fake_now(void) {
    const uint64_t read = atomic_fetch_add(&g_reads, 1) + 1u;
    const uint64_t step = g_clock.now_step_ns + g_clock.now_grow_ns * read;
    return atomic_fetch_add(&g_now, step) + step;
}

static uint64_t fake_cpu(void) {
    return atomic_fetch_add(&g_cpu, g_clock.cpu_step_ns) + g_clock.cpu_step_ns;
}

static uint64_t fake_peak(void) {
    return g_clock.peak_bytes;
}

static double fake_load(void) {
    return g_clock.load;
}

MoTechTinyHost motech_tiny_clock_host(const MoTechTinyClock *clock) {
    g_clock = *clock;
    atomic_store(&g_reads, 0);
    atomic_store(&g_now, 0);
    atomic_store(&g_cpu, 0);
    return (MoTechTinyHost){fake_now, fake_cpu, fake_peak, fake_load};
}

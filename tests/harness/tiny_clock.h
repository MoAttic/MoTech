#ifndef MOTECH_TEST_TINY_CLOCK_H
#define MOTECH_TEST_TINY_CLOCK_H

#include <stdint.h>

#include "tiny.h"

/*
 * A deterministic host for the Tiny benchmark: every number is made up, so a test reads no clock of
 * the machine. Time starts at 0 and moves only when a clock is read.
 */

typedef struct MoTechTinyClock {
    uint64_t now_step_ns; /* each read of the steady clock is this much later than the last one */
    uint64_t now_grow_ns; /* and the n-th read n times this much on top, so reads get slower */
    uint64_t cpu_step_ns; /* each read of the processor time is this much later */
    uint64_t peak_bytes;
    double load;
} MoTechTinyClock;

/*
 * Starts the made up clocks anew and returns the host that reads them. A process has one such host
 * at a time, and a later call replaces the numbers of an earlier one. The clocks may be read from
 * any thread.
 */
MoTechTinyHost motech_tiny_clock_host(const MoTechTinyClock *clock);

#endif

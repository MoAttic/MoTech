#ifndef MOTECH_RETROACHIEVEMENTS_THREAD_H
#define MOTECH_RETROACHIEVEMENTS_THREAD_H

#include <stdint.h>

/** A lock with a condition to wait for, implemented once for each system. */
typedef struct MoTechRaMonitor MoTechRaMonitor;

/** One running thread that its owner joins. */
typedef struct MoTechRaThread MoTechRaThread;

/** Makes a free monitor, or returns nullptr. */
MoTechRaMonitor *motech_ra_monitor_create(void);

/** Frees a monitor that no thread uses. Safe on nullptr. */
void motech_ra_monitor_destroy(MoTechRaMonitor *monitor);

/** Takes the lock of a monitor. */
void motech_ra_enter(MoTechRaMonitor *monitor);

/** Releases the lock of a monitor. */
void motech_ra_leave(MoTechRaMonitor *monitor);

/** Wakes every thread that waits on a monitor. */
void motech_ra_wake(MoTechRaMonitor *monitor);

/** Waits with the lock held for a wake or for this many milliseconds, or for ever when negative. */
void motech_ra_wait(MoTechRaMonitor *monitor, int64_t milliseconds);

/** Starts a joinable thread, or returns nullptr. */
MoTechRaThread *motech_ra_thread_start(void (*run)(void *context), void *context);

/** Waits for the end of a thread and frees it. */
void motech_ra_thread_join(MoTechRaThread *thread);

/** Reads a clock in milliseconds that never goes back. */
uint64_t motech_ra_clock_ms(void);

/** Names the operating system for the service. */
const char *motech_ra_system_name(void);

#endif

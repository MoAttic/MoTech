#include "thread.h"

#include <pthread.h>
#include <stdlib.h>
#include <time.h>

/** Units of the clocks of the system. */
enum { MS_PER_SECOND = 1000, NS_PER_MS = 1000000, NS_PER_SECOND = 1000000000 };

/** A POSIX lock and its condition. */
struct MoTechRaMonitor {
    pthread_mutex_t lock;
    pthread_cond_t changed;
};

/** A POSIX thread and what it runs. */
struct MoTechRaThread {
    pthread_t id;
    void (*run)(void *context);
    void *context;
};

MoTechRaMonitor *motech_ra_monitor_create(void) {
    MoTechRaMonitor *monitor = calloc(1, sizeof *monitor);
    if (monitor == nullptr) {
        return nullptr;
    }
    if (pthread_mutex_init(&monitor->lock, nullptr) != 0) {
        free(monitor);
        return nullptr;
    }
    if (pthread_cond_init(&monitor->changed, nullptr) != 0) {
        (void)pthread_mutex_destroy(&monitor->lock);
        free(monitor);
        return nullptr;
    }
    return monitor;
}

void motech_ra_monitor_destroy(MoTechRaMonitor *monitor) {
    if (monitor != nullptr) {
        (void)pthread_cond_destroy(&monitor->changed);
        (void)pthread_mutex_destroy(&monitor->lock);
        free(monitor);
    }
}

void motech_ra_enter(MoTechRaMonitor *monitor) {
    (void)pthread_mutex_lock(&monitor->lock);
}

void motech_ra_leave(MoTechRaMonitor *monitor) {
    (void)pthread_mutex_unlock(&monitor->lock);
}

void motech_ra_wake(MoTechRaMonitor *monitor) {
    (void)pthread_cond_broadcast(&monitor->changed);
}

void motech_ra_wait(MoTechRaMonitor *monitor, int64_t milliseconds) {
    if (milliseconds < 0) {
        (void)pthread_cond_wait(&monitor->changed, &monitor->lock);
        return;
    }
    /* A change of the wall clock only moves one retry, since the caller asks its own clock again.
     */
    struct timespec until = {0};
    (void)clock_gettime(CLOCK_REALTIME, &until);
    const int64_t ns = until.tv_nsec + milliseconds % MS_PER_SECOND * NS_PER_MS;
    until.tv_sec += (time_t)(milliseconds / MS_PER_SECOND + ns / NS_PER_SECOND);
    until.tv_nsec = ns % NS_PER_SECOND;
    (void)pthread_cond_timedwait(&monitor->changed, &monitor->lock, &until);
}

/** Runs the function of a thread. */
static void *thread_main(void *context) {
    const MoTechRaThread *thread = context;
    thread->run(thread->context);
    return nullptr;
}

MoTechRaThread *motech_ra_thread_start(void (*run)(void *context), void *context) {
    MoTechRaThread *thread = calloc(1, sizeof *thread);
    if (thread == nullptr) {
        return nullptr;
    }
    thread->run = run;
    thread->context = context;
    if (pthread_create(&thread->id, nullptr, thread_main, thread) != 0) {
        free(thread);
        return nullptr;
    }
    return thread;
}

void motech_ra_thread_join(MoTechRaThread *thread) {
    (void)pthread_join(thread->id, nullptr);
    free(thread);
}

uint64_t motech_ra_clock_ms(void) {
    struct timespec now = {0};
    (void)clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * MS_PER_SECOND + (uint64_t)now.tv_nsec / NS_PER_MS;
}

const char *motech_ra_system_name(void) {
#if defined(__ANDROID__)
    return "Android";
#elif defined(__APPLE__)
    return "macOS";
#elif defined(__linux__)
    return "Linux";
#else
    return "POSIX";
#endif
}

#include "thread.h"

#include <process.h>
#include <stdlib.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/** A Windows lock and its condition. */
struct MoTechRaMonitor {
    SRWLOCK lock;
    CONDITION_VARIABLE changed;
};

/** A Windows thread and what it runs. */
struct MoTechRaThread {
    HANDLE handle;
    void (*run)(void *context);
    void *context;
};

MoTechRaMonitor *motech_ra_monitor_create(void) {
    MoTechRaMonitor *monitor = calloc(1, sizeof *monitor);
    if (monitor != nullptr) {
        InitializeSRWLock(&monitor->lock);
        InitializeConditionVariable(&monitor->changed);
    }
    return monitor;
}

void motech_ra_monitor_destroy(MoTechRaMonitor *monitor) {
    free(monitor);
}

void motech_ra_enter(MoTechRaMonitor *monitor) {
    AcquireSRWLockExclusive(&monitor->lock);
}

void motech_ra_leave(MoTechRaMonitor *monitor) {
    ReleaseSRWLockExclusive(&monitor->lock);
}

void motech_ra_wake(MoTechRaMonitor *monitor) {
    WakeAllConditionVariable(&monitor->changed);
}

void motech_ra_wait(MoTechRaMonitor *monitor, int64_t milliseconds) {
    const DWORD most = INFINITE - 1;
    DWORD span = INFINITE;
    if (milliseconds >= 0) {
        span = milliseconds < (int64_t)most ? (DWORD)milliseconds : most;
    }
    (void)SleepConditionVariableSRW(&monitor->changed, &monitor->lock, span, 0);
}

/** Runs the function of a thread. */
static unsigned __stdcall thread_main(void *context) {
    const MoTechRaThread *thread = context;
    thread->run(thread->context);
    return 0;
}

MoTechRaThread *motech_ra_thread_start(void (*run)(void *context), void *context) {
    MoTechRaThread *thread = calloc(1, sizeof *thread);
    if (thread == nullptr) {
        return nullptr;
    }
    thread->run = run;
    thread->context = context;
    const uintptr_t handle = _beginthreadex(nullptr, 0, thread_main, thread, 0, nullptr);
    if (handle == 0) {
        free(thread);
        return nullptr;
    }
    thread->handle = (HANDLE)handle;
    return thread;
}

void motech_ra_thread_join(MoTechRaThread *thread) {
    (void)WaitForSingleObject(thread->handle, INFINITE);
    (void)CloseHandle(thread->handle);
    free(thread);
}

uint64_t motech_ra_clock_ms(void) {
    return GetTickCount64();
}

const char *motech_ra_system_name(void) {
    return "Windows";
}

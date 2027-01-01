#include "locks_wrap.h"
#include "internal.h"

#include <errno.h>
#include <string.h>

/*
 * The waits for another thread. The linker sends every lock, condition, semaphore and join of the
 * program here. A lock that is free costs one try and no row. One that is held opens a zone for the
 * time of the wait, and the thread that gives it back leaves the time and its number in the row of
 * the lock, so the wait knows who kept it and how long the wake took.
 *
 * The table is an array of atomics whose rows are claimed and never given back, so nothing here
 * takes a lock but the one that the program asked for.
 */

/** Spreads the address of a lock over the rows. */
constexpr uint64_t HASH = 0x9e3779b97f4a7c15u;
constexpr unsigned HASH_SHIFT = 40;
/** The rows that are looked at for one lock. */
constexpr uint32_t PROBES = MP_LOCKS / 16;

static MpLock g_locks[MP_LOCKS];

#define WAIT_SITE(id, label)                                                                       \
    static const MoTechProfileSite id = {                                                          \
        label, __FILE__, __LINE__, MOTECH_PROFILE_TAG_SYNC, MOTECH_PROFILE_WAIT, 0}
WAIT_SITE(MUTEX_WAIT, "Mutex Wait");
WAIT_SITE(CONDITION_WAIT, "Condition Wait");
WAIT_SITE(READ_WAIT, "Read Lock Wait");
WAIT_SITE(WRITE_WAIT, "Write Lock Wait");
WAIT_SITE(SEMAPHORE_WAIT, "Semaphore Wait");
WAIT_SITE(THREAD_JOIN, "Thread Join");

MpLock *mp_locks(void) {
    return g_locks;
}

void mp_locks_start(void) {
    memset(g_locks, 0, sizeof g_locks);
}

MpLock *mp_lock_row(const void *at, bool claim) {
    size_t place = (size_t)(((uint64_t)(uintptr_t)at * HASH) >> HASH_SHIFT) % MP_LOCKS;
    for (uint32_t tried = 0; tried < PROBES; tried++, place = (place + 1) % MP_LOCKS) {
        const void *found = atomic_load_explicit(&g_locks[place].at, memory_order_acquire);
        if (!found && !claim) {
            return nullptr;
        }
        if (!found && atomic_compare_exchange_strong(&g_locks[place].at, &found, at)) {
            return &g_locks[place];
        }
        if (found == at) { /* another thread may have claimed the row for it just now */
            return &g_locks[place];
        }
    }
    if (claim) {
        mp_lose();
    }
    return nullptr;
}

uint32_t mp_lock_waiting(const void *at) {
    MpLock *row = mp_lock_row(at, false);
    return row ? atomic_load(&row->waiting) : 0;
}

/** One wait that is under way. */
typedef struct Wait {
    MpLock *row; /* null without a run, without room and for a join */
    const MoTechProfileSite *site;
    uint64_t began_ns;
    uint32_t epoch;
} Wait;

/** Opens the zone of a wait, and then says at the lock that somebody waits. */
static Wait wait_begin(const void *at, const MoTechProfileSite *site) {
    Wait wait = {.site = site, .epoch = mp_epoch()};
    const MoTechProfilerApi *marks = motech_profiler_api(nullptr);
    marks->zone_begin(marks->self, site);
    if (at && mp_enter()) {
        wait.row = mp_lock_row(at, true);
        mp_leave();
    }
    if (wait.row) {
        wait.began_ns = mp_now_ns();
        atomic_store_explicit(&wait.row->site, site, memory_order_relaxed);
        atomic_fetch_add(&wait.row->waiting, 1);
    }
    return wait;
}

void mp_book_handoff(MpLock *row, const MoTechProfileSite *site, uint64_t stamp) {
    const uint64_t ns = mp_handoff(site, stamp);
    atomic_fetch_add_explicit(&row->handoffs, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&row->handoff_ns, ns, memory_order_relaxed);
}

/** Books a wait and closes its zone. */
static void wait_end(const Wait *wait) {
    MpLock *row = wait->row;
    if (row && mp_running() && mp_epoch() == wait->epoch) { /* a new run emptied the table */
        const uint64_t ns = mp_now_ns() - wait->began_ns;
        atomic_fetch_sub(&row->waiting, 1);
        atomic_fetch_add_explicit(&row->waits, 1, memory_order_relaxed);
        atomic_fetch_add_explicit(&row->wait_ns, ns, memory_order_relaxed);
        mp_raise_to(&row->max_ns, ns);
        const uint64_t stamp = atomic_load(&row->sent);
        if (stamp != 0 && mp_stamp_ns(stamp) >= wait->began_ns) {
            mp_book_handoff(row, wait->site, stamp);
        }
    }
    const MoTechProfilerApi *marks = motech_profiler_api(nullptr);
    marks->zone_end(marks->self, wait->site);
}

/** Leaves the time and the thread at a lock that somebody waits for, before it is given back. */
static void give(const void *at) {
    if (!mp_running()) {
        return;
    }
    MpLock *row = mp_lock_row(at, false);
    if (!row || atomic_load(&row->waiting) == 0) {
        return;
    }
    const uint64_t stamp = mp_stamp();
    if (stamp != 0) {
        atomic_store(&row->sent, stamp);
    }
}

/*
 * Returns from a wrapper of a lock. Without a run the program gets its own call alone. Otherwise a
 * try finds out whether the lock is held, and only then the call waits.
 */
#define RETURN_LOCKED(at, site, attempt, busy, call)                                               \
    do {                                                                                           \
        if (!mp_running()) {                                                                       \
            return call;                                                                           \
        }                                                                                          \
        const int tried = attempt;                                                                 \
        if (tried != (busy)) {                                                                     \
            mp_count_lock();                                                                       \
            return tried;                                                                          \
        }                                                                                          \
        RETURN_WAITED(at, site, call);                                                             \
    } while (0)

/* Returns from a wrapper of a call that waits in any case. */
#define RETURN_WAITED(at, site, call)                                                              \
    do {                                                                                           \
        const Wait wait = wait_begin(at, &(site));                                                 \
        const int status = call;                                                                   \
        wait_end(&wait);                                                                           \
        return status;                                                                             \
    } while (0)

/** Locks a mutex. */
int __wrap_pthread_mutex_lock(pthread_mutex_t *mutex) {
    RETURN_LOCKED(mutex, MUTEX_WAIT, pthread_mutex_trylock(mutex), EBUSY,
                  __real_pthread_mutex_lock(mutex));
}

/** Locks a mutex before a time. */
int __wrap_pthread_mutex_timedlock(pthread_mutex_t *mutex, const struct timespec *until) {
    RETURN_LOCKED(mutex, MUTEX_WAIT, pthread_mutex_trylock(mutex), EBUSY,
                  __real_pthread_mutex_timedlock(mutex, until));
}

/** Gives a mutex back. */
int __wrap_pthread_mutex_unlock(pthread_mutex_t *mutex) {
    give(mutex);
    return __real_pthread_mutex_unlock(mutex);
}

/** Waits for a condition, which gives the mutex back meanwhile. */
int __wrap_pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex) {
    give(mutex);
    RETURN_WAITED(cond, CONDITION_WAIT, __real_pthread_cond_wait(cond, mutex));
}

/** Waits for a condition until a time. */
int __wrap_pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
                                  const struct timespec *until) {
    give(mutex);
    RETURN_WAITED(cond, CONDITION_WAIT, __real_pthread_cond_timedwait(cond, mutex, until));
}

/** Wakes one thread. */
int __wrap_pthread_cond_signal(pthread_cond_t *cond) {
    give(cond);
    return __real_pthread_cond_signal(cond);
}

/** Wakes every thread. */
int __wrap_pthread_cond_broadcast(pthread_cond_t *cond) {
    give(cond);
    return __real_pthread_cond_broadcast(cond);
}

/** Locks for a reader. */
int __wrap_pthread_rwlock_rdlock(pthread_rwlock_t *lock) {
    RETURN_LOCKED(lock, READ_WAIT, pthread_rwlock_tryrdlock(lock), EBUSY,
                  __real_pthread_rwlock_rdlock(lock));
}

/** Locks for a writer. */
int __wrap_pthread_rwlock_wrlock(pthread_rwlock_t *lock) {
    RETURN_LOCKED(lock, WRITE_WAIT, pthread_rwlock_trywrlock(lock), EBUSY,
                  __real_pthread_rwlock_wrlock(lock));
}

/** Gives the lock of a reader or a writer back. */
int __wrap_pthread_rwlock_unlock(pthread_rwlock_t *lock) {
    give(lock);
    return __real_pthread_rwlock_unlock(lock);
}

/** Waits for the end of a thread. */
int __wrap_pthread_join(pthread_t thread, void **result) {
    RETURN_WAITED(nullptr, THREAD_JOIN, __real_pthread_join(thread, result));
}

/** Takes one of a semaphore that has some. EAGAIN says that it has none. */
static int try_semaphore(sem_t *semaphore) {
    if (sem_trywait(semaphore) == 0) {
        return 0;
    }
    return errno == EAGAIN ? EAGAIN : -1;
}

/** Takes one of a semaphore. */
int __wrap_sem_wait(sem_t *semaphore) {
    RETURN_LOCKED(semaphore, SEMAPHORE_WAIT, try_semaphore(semaphore), EAGAIN,
                  __real_sem_wait(semaphore));
}

/** Takes one of a semaphore before a time. */
int __wrap_sem_timedwait(sem_t *semaphore, const struct timespec *until) {
    RETURN_LOCKED(semaphore, SEMAPHORE_WAIT, try_semaphore(semaphore), EAGAIN,
                  __real_sem_timedwait(semaphore, until));
}

/** Adds one to a semaphore. */
int __wrap_sem_post(sem_t *semaphore) {
    give(semaphore);
    return __real_sem_post(semaphore);
}

#if MP_NEW_WAITS

/** Locks a mutex before a time of a clock. */
int __wrap_pthread_mutex_clocklock(pthread_mutex_t *mutex, clockid_t clock,
                                   const struct timespec *until) {
    RETURN_LOCKED(mutex, MUTEX_WAIT, pthread_mutex_trylock(mutex), EBUSY,
                  __real_pthread_mutex_clocklock(mutex, clock, until));
}

/** Waits for a condition until a time of a clock, as the header of std::condition_variable does. */
int __wrap_pthread_cond_clockwait(pthread_cond_t *cond, pthread_mutex_t *mutex, clockid_t clock,
                                  const struct timespec *until) {
    give(mutex);
    RETURN_WAITED(cond, CONDITION_WAIT, __real_pthread_cond_clockwait(cond, mutex, clock, until));
}

/** Locks a mutex of C. */
int __wrap_mtx_lock(mtx_t *mutex) {
    RETURN_LOCKED(mutex, MUTEX_WAIT, mtx_trylock(mutex), thrd_busy, __real_mtx_lock(mutex));
}

/** Locks a mutex of C before a time. */
int __wrap_mtx_timedlock(mtx_t *mutex, const struct timespec *until) {
    RETURN_LOCKED(mutex, MUTEX_WAIT, mtx_trylock(mutex), thrd_busy,
                  __real_mtx_timedlock(mutex, until));
}

/** Gives a mutex of C back. */
int __wrap_mtx_unlock(mtx_t *mutex) {
    give(mutex);
    return __real_mtx_unlock(mutex);
}

/** Waits for a condition of C. */
int __wrap_cnd_wait(cnd_t *cond, mtx_t *mutex) {
    give(mutex);
    RETURN_WAITED(cond, CONDITION_WAIT, __real_cnd_wait(cond, mutex));
}

/** Waits for a condition of C until a time. */
int __wrap_cnd_timedwait(cnd_t *cond, mtx_t *mutex, const struct timespec *until) {
    give(mutex);
    RETURN_WAITED(cond, CONDITION_WAIT, __real_cnd_timedwait(cond, mutex, until));
}

/** Wakes one thread of C. */
int __wrap_cnd_signal(cnd_t *cond) {
    give(cond);
    return __real_cnd_signal(cond);
}

/** Wakes every thread of C. */
int __wrap_cnd_broadcast(cnd_t *cond) {
    give(cond);
    return __real_cnd_broadcast(cond);
}

/** Waits for the end of a thread of C. */
int __wrap_thrd_join(thrd_t thread, int *result) {
    RETURN_WAITED(nullptr, THREAD_JOIN, __real_thrd_join(thread, result));
}

#endif

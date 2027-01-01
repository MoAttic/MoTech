#ifndef MOTECH_PROFILER_LOCKS_WRAP_H
#define MOTECH_PROFILER_LOCKS_WRAP_H

#include <pthread.h>
#include <semaphore.h>
#include <threads.h>
#include <time.h>

/*
 * The names that the linker makes under --wrap for the calls that wait for another thread. Android
 * has the threads of C and the waits with a clock of their own since API 30. An older one makes the
 * threads of C in its header out of the POSIX calls, which are wrapped.
 */
#if defined(__ANDROID__) && __ANDROID_API__ < 30
#define MP_NEW_WAITS 0
#else
#define MP_NEW_WAITS 1
#endif

/* What it leaves of the C library. */
int __real_pthread_mutex_lock(pthread_mutex_t *mutex);
int __real_pthread_mutex_timedlock(pthread_mutex_t *mutex, const struct timespec *until);
int __real_pthread_mutex_unlock(pthread_mutex_t *mutex);
int __real_pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex);
int __real_pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
                                  const struct timespec *until);
int __real_pthread_cond_signal(pthread_cond_t *cond);
int __real_pthread_cond_broadcast(pthread_cond_t *cond);
int __real_pthread_rwlock_rdlock(pthread_rwlock_t *lock);
int __real_pthread_rwlock_wrlock(pthread_rwlock_t *lock);
int __real_pthread_rwlock_unlock(pthread_rwlock_t *lock);
int __real_pthread_join(pthread_t thread, void **result);
int __real_sem_wait(sem_t *semaphore);
int __real_sem_timedwait(sem_t *semaphore, const struct timespec *until);
int __real_sem_post(sem_t *semaphore);
#if MP_NEW_WAITS
int __real_pthread_mutex_clocklock(pthread_mutex_t *mutex, clockid_t clock,
                                   const struct timespec *until);
int __real_pthread_cond_clockwait(pthread_cond_t *cond, pthread_mutex_t *mutex, clockid_t clock,
                                  const struct timespec *until);
int __real_mtx_lock(mtx_t *mutex);
int __real_mtx_timedlock(mtx_t *mutex, const struct timespec *until);
int __real_mtx_unlock(mtx_t *mutex);
int __real_cnd_wait(cnd_t *cond, mtx_t *mutex);
int __real_cnd_timedwait(cnd_t *cond, mtx_t *mutex, const struct timespec *until);
int __real_cnd_signal(cnd_t *cond);
int __real_cnd_broadcast(cnd_t *cond);
int __real_thrd_join(thrd_t thread, int *result);
#endif

/* What it sends every call of the program to. */
int __wrap_pthread_mutex_lock(pthread_mutex_t *mutex);
int __wrap_pthread_mutex_timedlock(pthread_mutex_t *mutex, const struct timespec *until);
int __wrap_pthread_mutex_unlock(pthread_mutex_t *mutex);
int __wrap_pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex);
int __wrap_pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
                                  const struct timespec *until);
int __wrap_pthread_cond_signal(pthread_cond_t *cond);
int __wrap_pthread_cond_broadcast(pthread_cond_t *cond);
int __wrap_pthread_rwlock_rdlock(pthread_rwlock_t *lock);
int __wrap_pthread_rwlock_wrlock(pthread_rwlock_t *lock);
int __wrap_pthread_rwlock_unlock(pthread_rwlock_t *lock);
int __wrap_pthread_join(pthread_t thread, void **result);
int __wrap_sem_wait(sem_t *semaphore);
int __wrap_sem_timedwait(sem_t *semaphore, const struct timespec *until);
int __wrap_sem_post(sem_t *semaphore);
#if MP_NEW_WAITS
int __wrap_pthread_mutex_clocklock(pthread_mutex_t *mutex, clockid_t clock,
                                   const struct timespec *until);
int __wrap_pthread_cond_clockwait(pthread_cond_t *cond, pthread_mutex_t *mutex, clockid_t clock,
                                  const struct timespec *until);
int __wrap_mtx_lock(mtx_t *mutex);
int __wrap_mtx_timedlock(mtx_t *mutex, const struct timespec *until);
int __wrap_mtx_unlock(mtx_t *mutex);
int __wrap_cnd_wait(cnd_t *cond, mtx_t *mutex);
int __wrap_cnd_timedwait(cnd_t *cond, mtx_t *mutex, const struct timespec *until);
int __wrap_cnd_signal(cnd_t *cond);
int __wrap_cnd_broadcast(cnd_t *cond);
int __wrap_thrd_join(thrd_t thread, int *result);
#endif

#endif

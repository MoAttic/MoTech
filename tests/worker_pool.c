#include "worker_pool.h"

#include <pthread.h>
#include <stdlib.h>

/*
 * One lock guards everything. A part is claimed and counted under it, so a thread that wakes late
 * finds no part left and never touches work that is over.
 */
struct WorkerPool {
    pthread_mutex_t lock;
    pthread_cond_t wake; /* a part is free, or the pool stops */
    pthread_cond_t done; /* the last part has ended */
    MoTechWork work;
    void *context;
    uint32_t parts, claimed, ended;
    bool stops;
    uint32_t started; /* threads */
    pthread_t threads[MOTECH_WORKERS_MOST];
};

static void must(int rc) {
    if (rc != 0) {
        abort(); /* a lock of a live pool never fails */
    }
}

/* Does parts until none is left. The caller holds the lock. */
static void take_parts(WorkerPool *pool) {
    while (pool->claimed < pool->parts) {
        const uint32_t part = pool->claimed++;
        const MoTechWork work = pool->work;
        void *context = pool->context;
        must(pthread_mutex_unlock(&pool->lock));
        work(context, part);
        must(pthread_mutex_lock(&pool->lock));
        if (++pool->ended == pool->parts) {
            must(pthread_cond_signal(&pool->done));
        }
    }
}

static void *serve(void *user) {
    WorkerPool *pool = user;
    must(pthread_mutex_lock(&pool->lock));
    while (!pool->stops) {
        take_parts(pool);
        if (!pool->stops) {
            must(pthread_cond_wait(&pool->wake, &pool->lock));
        }
    }
    must(pthread_mutex_unlock(&pool->lock));
    return nullptr;
}

static void run(void *self, MoTechWork work, void *context, uint32_t parts) {
    WorkerPool *pool = self;
    must(pthread_mutex_lock(&pool->lock));
    pool->work = work;
    pool->context = context;
    pool->claimed = 0;
    pool->ended = 0;
    pool->parts = parts;
    must(pthread_cond_broadcast(&pool->wake));
    take_parts(pool);
    while (pool->ended < pool->parts) {
        must(pthread_cond_wait(&pool->done, &pool->lock));
    }
    must(pthread_mutex_unlock(&pool->lock));
}

WorkerPool *worker_pool_create(uint32_t threads) {
    WorkerPool *pool =
        threads >= 1 && threads <= MOTECH_WORKERS_MOST ? calloc(1, sizeof *pool) : nullptr;
    if (!pool) {
        return nullptr;
    }
    must(pthread_mutex_init(&pool->lock, nullptr));
    must(pthread_cond_init(&pool->wake, nullptr));
    must(pthread_cond_init(&pool->done, nullptr));
    while (pool->started + 1 < threads) {
        if (pthread_create(&pool->threads[pool->started], nullptr, serve, pool) != 0) {
            worker_pool_destroy(pool);
            return nullptr;
        }
        pool->started++;
    }
    return pool;
}

void worker_pool_destroy(WorkerPool *pool) {
    if (!pool) {
        return;
    }
    must(pthread_mutex_lock(&pool->lock));
    pool->stops = true;
    must(pthread_cond_broadcast(&pool->wake));
    must(pthread_mutex_unlock(&pool->lock));
    for (uint32_t i = 0; i < pool->started; i++) {
        must(pthread_join(pool->threads[i], nullptr));
    }
    must(pthread_cond_destroy(&pool->done));
    must(pthread_cond_destroy(&pool->wake));
    must(pthread_mutex_destroy(&pool->lock));
    free(pool);
}

MoTechWorkers worker_pool_table(WorkerPool *pool) {
    return (MoTechWorkers){MOTECH_TABLE_HEADER(MoTechWorkers), pool, pool->started + 1, run};
}

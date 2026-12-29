#ifndef MOTECH_TEST_WORKER_POOL_H
#define MOTECH_TEST_WORKER_POOL_H

#include "motech/workers.h"

/* POSIX threads behind the worker contract, for the tests and the bench. */

typedef struct WorkerPool WorkerPool;

/* Starts threads - 1 threads, since the caller of run takes parts too. Gives nullptr on failure. */
WorkerPool *worker_pool_create(uint32_t threads);
void worker_pool_destroy(WorkerPool *pool);
/* The table of the pool, valid until the pool is destroyed. */
MoTechWorkers worker_pool_table(WorkerPool *pool);

#endif

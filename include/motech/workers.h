#ifndef MOTECH_WORKERS_H
#define MOTECH_WORKERS_H

#include <stdint.h>

#include "motech/plugin.h"

/**
 * @module The worker contract: threads that a host lends to the engine. The engine starts no thread
 * itself. A module that takes workers MUST give the same result on every number of them.
 */

/* The most threads a table may offer. */
#define MOTECH_WORKERS_MOST 256u

/**
 * One piece of work that is split into parts.
 * @behavior Does the part with this number.
 * @invariant Two parts write no common byte, so they may run at once and in any order.
 */
typedef void (*MoTechWork)(void *context, uint32_t part);

/**
 * Threads that share a piece of work.
 * @behavior run calls work with context once for each part from 0 to parts - 1 and returns after
 * the last call has ended. threads tells how many calls may run at once.
 * @invariant threads is from 1 to MOTECH_WORKERS_MOST and counts the caller of run when it takes
 * parts too. What a part wrote is visible to the caller after run. work never calls run. `self`
 * outlives every module that holds the table.
 */
typedef struct MoTechWorkers {
    MoTechTableHeader table;
    void *self;
    uint32_t threads;
    void (*run)(void *self, MoTechWork work, void *context, uint32_t parts);
} MoTechWorkers;

#endif

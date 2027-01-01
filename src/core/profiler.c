#include "motech/profiler.h"

#include <stdatomic.h>

/* This unit is part of the library only in a build with MOTECH_PROFILE at 1. */

/*
 * A seam function is never timed itself. The end of one that opens a zone would come after the zone
 * that it opens and would close that zone with it.
 */
#if defined(__GNUC__)
#define UNTIMED [[gnu::no_instrument_function]]
#else
#define UNTIMED
#endif

/** The table of the bound profiler, or null. */
static _Atomic(const MoTechProfilerApi *) bound;

/** The table that takes a mark now, or null. */
UNTIMED static const MoTechProfilerApi *receiver(void) {
    return atomic_load_explicit(&bound, memory_order_acquire);
}

int motech_profile_api_check(const MoTechProfilerApi *api) {
    if (!api) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(&api->table, MOTECH_TABLE_BYTES_THROUGH(MoTechProfilerApi, stack));
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool zones = api->zone_begin && api->zone_end && api->stack;
    bool sums = api->count && api->arena && api->gpu_time;
    return zones && sums && api->frame_end ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

int motech_profile_bind(const MoTechProfilerApi *api) {
    int rc = motech_profile_api_check(api);
    if (rc != MOTECH_OK) {
        return rc;
    }
    const MoTechProfilerApi *none = nullptr;
    return atomic_compare_exchange_strong(&bound, &none, api) ? MOTECH_OK : MOTECH_ERR_EXISTS;
}

int motech_profile_unbind(const MoTechProfilerApi *api) {
    const MoTechProfilerApi *mine = api;
    if (!api || !atomic_compare_exchange_strong(&bound, &mine, nullptr)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    return MOTECH_OK;
}

UNTIMED void motech_profile_zone_begin(const MoTechProfileSite *site) {
    const MoTechProfilerApi *api = receiver();
    if (api) {
        api->zone_begin(api->self, site);
    }
}

UNTIMED void motech_profile_zone_end(const MoTechProfileSite *site) {
    const MoTechProfilerApi *api = receiver();
    if (api) {
        api->zone_end(api->self, site);
    }
}

UNTIMED void motech_profile_count(uint32_t counter, uint64_t amount) {
    const MoTechProfilerApi *api = receiver();
    if (api) {
        api->count(api->self, counter, amount);
    }
}

UNTIMED void motech_profile_arena(const MoTechProfileSite *site, uint64_t used, uint64_t capacity) {
    const MoTechProfilerApi *api = receiver();
    if (api) {
        api->arena(api->self, site, used, capacity);
    }
}

UNTIMED void motech_profile_gpu_time(uint64_t ns) {
    const MoTechProfilerApi *api = receiver();
    if (api) {
        api->gpu_time(api->self, ns);
    }
}

UNTIMED void motech_profile_frame_end(void) {
    const MoTechProfilerApi *api = receiver();
    if (api) {
        api->frame_end(api->self);
    }
}

UNTIMED void motech_profile_stack(const void *stack) {
    const MoTechProfilerApi *api = receiver();
    if (api) {
        api->stack(api->self, stack);
    }
}

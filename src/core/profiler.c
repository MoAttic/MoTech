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

/** The breaks of the GPU clock that any timer has seen. */
static _Atomic uint32_t gpu_breaks;

/** The table that takes a mark now, or null. */
UNTIMED static const MoTechProfilerApi *receiver(void) {
    return atomic_load_explicit(&bound, memory_order_acquire);
}

/** True when a table has every callback that takes a mark of the calling thread. */
static bool marks_given(const MoTechProfilerApi *api) {
    const bool zones = api->zone_begin && api->zone_end && api->stack;
    const bool sums = api->count && api->arena && api->frame_end;
    return zones && sums;
}

/** True when a table has the callbacks of the clock, the other threads and the GPU. */
static bool others_given(const MoTechProfilerApi *api) {
    const bool handoffs = api->now && api->send && api->take;
    const bool gpu = api->gpu_time && api->gpu_pass;
    return handoffs && gpu;
}

int motech_profile_api_check(const MoTechProfilerApi *api) {
    if (!api) {
        return MOTECH_ERR_INVALID;
    }
    int rc =
        motech_table_check(&api->table, MOTECH_TABLE_BYTES_THROUGH(MoTechProfilerApi, gpu_pass));
    if (rc != MOTECH_OK) {
        return rc;
    }
    return marks_given(api) && others_given(api) ? MOTECH_OK : MOTECH_ERR_CONTRACT;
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

UNTIMED uint64_t motech_profile_compile_begin(const MoTechProfileSite *site) {
    const MoTechProfilerApi *api = receiver();
    if (!api) {
        return 0;
    }
    api->zone_begin(api->self, site);
    return api->now(api->self);
}

UNTIMED void motech_profile_compile_end(const MoTechProfileSite *site, uint64_t began_ns,
                                        uint32_t bits) {
    const MoTechProfilerApi *api = receiver();
    if (!api || began_ns == 0) {
        return;
    }
    const uint64_t ns = api->now(api->self) - began_ns;
    const bool pipeline = (bits & MOTECH_PROFILE_PIPELINE) != 0;
    const bool warm = (bits & MOTECH_PROFILE_WARM) != 0;
    api->count(api->self,
               pipeline ? MOTECH_PROFILE_PIPELINE_CREATES : MOTECH_PROFILE_SHADER_CREATES, 1);
    api->count(api->self, warm ? MOTECH_PROFILE_WARM_COMPILES : MOTECH_PROFILE_COLD_COMPILES, 1);
    api->count(api->self, warm ? MOTECH_PROFILE_WARM_COMPILE_NS : MOTECH_PROFILE_COLD_COMPILE_NS,
               ns);
    api->zone_end(api->self, site);
}

UNTIMED void motech_profile_send(const void *key) {
    const MoTechProfilerApi *api = receiver();
    if (api) {
        api->send(api->self, key);
    }
}

UNTIMED void motech_profile_take(const MoTechProfileSite *site, const void *key) {
    const MoTechProfilerApi *api = receiver();
    if (api) {
        api->take(api->self, site, key);
    }
}

UNTIMED void motech_profile_gpu_pass(const MoTechProfileSite *site, uint64_t start_ns,
                                     uint64_t ns) {
    const MoTechProfilerApi *api = receiver();
    if (api) {
        api->gpu_pass(api->self, site, start_ns, ns);
    }
}

UNTIMED uint64_t motech_profile_now(void) {
    const MoTechProfilerApi *api = receiver();
    return api ? api->now(api->self) : 0;
}

UNTIMED uint32_t motech_profile_gpu_breaks(bool broke) {
    return broke ? atomic_fetch_add(&gpu_breaks, 1u) + 1u : atomic_load(&gpu_breaks);
}

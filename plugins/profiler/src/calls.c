#include "internal.h"

#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>

/*
 * The call trees, one for each thread. A call is a function or a zone below the call around it, so
 * the same function has one row for each way that leads to it. Every row is reserved before the
 * run, and only the own thread touches a tree, so a hook takes no lock and no memory.
 */

/** Spreads the two addresses of a key over the places. */
constexpr uint64_t HASH = 0x9e3779b97f4a7c15u;
constexpr unsigned HASH_SHIFT = 32;

static MpTree g_trees[MOTECH_PROFILER_THREADS_MAX];
static uint32_t g_count;

MpTree *mp_trees(uint32_t *count) {
    *count = g_count;
    return g_trees;
}

int mp_calls_start(uint32_t threads, uint32_t calls) {
    g_count = threads;
    size_t places = 2;
    while (places < (size_t)calls * 2) {
        places *= 2;
    }
    for (uint32_t i = 0; i < threads; i++) {
        MpTree *tree = &g_trees[i];
        /* calloc refuses a product that a 32 bit size cannot hold */
        tree->calls = (MpCall *)calloc((size_t)calls + 1, sizeof(MpCall));
        tree->places = (uint32_t *)calloc(places, sizeof(uint32_t));
        tree->count = 1; /* the root */
        tree->room = (size_t)calls + 1;
        tree->mask = places - 1;
        if (!tree->calls || !tree->places) {
            return MOTECH_ERR_NOMEM;
        }
    }
    return MOTECH_OK;
}

void mp_calls_free(void) {
    for (uint32_t i = 0; i < g_count; i++) {
        free(g_trees[i].calls);
        free(g_trees[i].places);
    }
    memset(g_trees, 0, sizeof g_trees);
    g_count = 0;
}

MpCall *mp_call_root(uint32_t thread) {
    return &g_trees[thread].calls[0];
}

bool mp_call_is_root(const MpCall *call) {
    return call->parent == nullptr;
}

/** Keeps the name of the calling thread, which most threads set after their first call. */
static void name_tree(MpTree *tree) {
    (void)prctl(PR_GET_NAME, tree->name); /* a thread without a name keeps an empty one */
}

MpCall *mp_call_below(uint32_t thread, MpCall *outer, const void *what, bool zone) {
    MpTree *tree = &g_trees[thread];
    const uint64_t key = (uint64_t)(uintptr_t)what ^ ((uint64_t)(uintptr_t)outer << 1U);
    size_t place = (size_t)((key * HASH) >> HASH_SHIFT) & tree->mask;
    for (; tree->places[place] != 0; place = (place + 1) & tree->mask) {
        MpCall *found = &tree->calls[tree->places[place]];
        if (found->what == what && found->parent == outer) {
            return found;
        }
    }
    if (tree->count == tree->room) {
        mp_lose();
        return outer;
    }
    name_tree(tree);
    MpCall *call = &tree->calls[tree->count];
    call->what = what;
    call->parent = outer;
    call->zone = zone;
    tree->places[place] = (uint32_t)tree->count;
    tree->count++;
    return call;
}

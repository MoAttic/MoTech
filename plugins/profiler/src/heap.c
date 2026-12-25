#include "internal.h"

#include <errno.h>
#include <stdckdint.h>
#include <stdlib.h>
#include <string.h>

/*
 * The heap audit. The linker sends every call of the C allocator in the program to the wrappers of
 * this file. A table beside the heap holds the size and the owner of each live block, so a block
 * that a shared library frees or allocates on its own never breaks the program.
 */

/* What the linker leaves of the C library under --wrap. */
extern void *__real_malloc(size_t bytes);
extern void *__real_calloc(size_t count, size_t bytes);
extern void *__real_realloc(void *block, size_t bytes);
extern void *__real_aligned_alloc(size_t alignment, size_t bytes);
extern int __real_posix_memalign(void **out, size_t alignment, size_t bytes);
extern void __real_free(void *block);

extern void *__wrap_malloc(size_t bytes);
extern void *__wrap_calloc(size_t count, size_t bytes);
extern void *__wrap_realloc(void *block, size_t bytes);
extern void *__wrap_aligned_alloc(size_t alignment, size_t bytes);
extern int __wrap_posix_memalign(void **out, size_t alignment, size_t bytes);
extern void __wrap_free(void *block);
extern void *__wrap_reallocarray(void *block, size_t count, size_t bytes);

enum { SHARDS = 64 };
constexpr uint64_t HASH = 0x9e3779b97f4a7c15u;
constexpr unsigned SHARD_SHIFT = 58; /* leaves the 6 bits that name a shard */
constexpr unsigned PLACE_SHIFT = 20;

/** One live block. */
typedef struct Block {
    uintptr_t address; /* 0 for an empty place */
    uint64_t bytes;
    uint32_t tag;
} Block;

/** One part of the table with a lock of its own. */
typedef struct Shard {
    atomic_flag lock;
    size_t count;
    Block *blocks;
} Shard;

static Shard g_shards[SHARDS];
static Block *g_blocks;
static size_t g_places; /* of one shard, a power of 2 */
static _Atomic bool g_auditing;
static MpHeapTotals g_totals;

MpHeapTotals *mp_heap_totals(void) {
    return &g_totals;
}

int mp_heap_start(uint32_t blocks) {
    g_places = 2;
    while (g_places < (size_t)blocks / SHARDS * 2 + 2) {
        g_places *= 2;
    }
    g_blocks = (Block *)__real_calloc(g_places * SHARDS, sizeof(Block));
    if (!g_blocks) {
        return MOTECH_ERR_NOMEM;
    }
    for (size_t i = 0; i < SHARDS; i++) {
        atomic_flag_clear(&g_shards[i].lock);
        g_shards[i].count = 0;
        g_shards[i].blocks = g_blocks + i * g_places;
    }
    memset(&g_totals, 0, sizeof g_totals);
    atomic_store(&g_auditing, true);
    return MOTECH_OK;
}

void mp_heap_stop(void) {
    atomic_store(&g_auditing, false);
}

void mp_heap_free(void) {
    __real_free(g_blocks);
    g_blocks = nullptr;
}

/** Spreads an address over 64 bits. */
static uint64_t spread(uintptr_t address) {
    return (uint64_t)address * HASH;
}

/** The place where the search for an address begins. */
static size_t home(uintptr_t address) {
    return (size_t)(spread(address) >> PLACE_SHIFT) & (g_places - 1);
}

/** Locks the shard of an address. */
static Shard *lock_shard(uintptr_t address) {
    Shard *shard = &g_shards[spread(address) >> SHARD_SHIFT];
    while (atomic_flag_test_and_set_explicit(&shard->lock, memory_order_acquire)) {
    }
    return shard;
}

/** Unlocks a shard. */
static void unlock_shard(Shard *shard) {
    atomic_flag_clear_explicit(&shard->lock, memory_order_release);
}

/** The place of an address, or the empty place where the search ends. */
static size_t find(const Shard *shard, uintptr_t address) {
    size_t at = home(address);
    while (shard->blocks[at].address != 0 && shard->blocks[at].address != address) {
        at = (at + 1) & (g_places - 1);
    }
    return at;
}

/** Empties a place and moves later blocks up, so no search ends early. */
static void empty(Shard *shard, size_t hole) {
    for (size_t at = (hole + 1) & (g_places - 1); shard->blocks[at].address != 0;
         at = (at + 1) & (g_places - 1)) {
        size_t from_home = (at - home(shard->blocks[at].address)) & (g_places - 1);
        if (from_home >= ((at - hole) & (g_places - 1))) {
            shard->blocks[hole] = shard->blocks[at];
            hole = at;
        }
    }
    shard->blocks[hole] = (Block){0};
    shard->count--;
}

/** Files a block and corrects the owner whose block had the address before. */
static bool insert(const Block *block) {
    Shard *shard = lock_shard(block->address);
    size_t at = find(shard, block->address);
    Block old = shard->blocks[at];
    bool fits = old.address != 0 || shard->count + 1 < g_places;
    if (fits) {
        shard->blocks[at] = *block;
        shard->count += old.address == 0;
    }
    unlock_shard(shard);
    if (old.address != 0) { /* a shared library freed it, which the wrappers never saw */
        atomic_fetch_add(&g_totals.reused, 1);
        atomic_fetch_sub(&g_totals.tags[old.tag].live_bytes, old.bytes);
    }
    return fits;
}

/** Takes a block out of the table. False when it is not there. */
static bool take_out(uintptr_t address, Block *out) {
    Shard *shard = lock_shard(address);
    size_t at = find(shard, address);
    *out = shard->blocks[at];
    if (out->address != 0) {
        empty(shard, at);
    }
    unlock_shard(shard);
    return out->address != 0;
}

/** Adds the bytes of a filed block to its owner and keeps the peak. */
static void add_live(const Block *block) {
    MpHeapTag *owner = &g_totals.tags[block->tag];
    uint64_t live = atomic_fetch_add(&owner->live_bytes, block->bytes) + block->bytes;
    uint64_t peak = atomic_load(&owner->peak_bytes);
    while (peak < live && !atomic_compare_exchange_weak(&owner->peak_bytes, &peak, live)) {
    }
}

void mp_heap_take(const void *address, size_t bytes) {
    if (!address || !atomic_load_explicit(&g_auditing, memory_order_relaxed) || !mp_enter()) {
        return;
    }
    Block block = {(uintptr_t)address, bytes, mp_current_tag()};
    if (insert(&block)) {
        MpHeapTag *owner = &g_totals.tags[block.tag];
        atomic_fetch_add(&owner->allocations, 1);
        atomic_fetch_add(&owner->allocated_bytes, bytes);
        add_live(&block);
        mp_book_allocation(bytes);
    } else {
        atomic_fetch_add(&g_totals.lost, 1);
        mp_lose();
    }
    mp_leave();
}

void mp_heap_give(const void *address) {
    if (!address || !atomic_load_explicit(&g_auditing, memory_order_relaxed) || !mp_enter()) {
        return;
    }
    Block block;
    if (take_out((uintptr_t)address, &block)) {
        atomic_fetch_sub(&g_totals.tags[block.tag].live_bytes, block.bytes);
        atomic_fetch_add(&g_totals.tags[block.tag].frees, 1);
    } else {
        atomic_fetch_add(&g_totals.foreign_frees, 1);
    }
    mp_leave();
}

/** Puts a block back that the C library did not take. */
static void restore(const Block *block) {
    if (block->address == 0 || !mp_enter()) {
        return;
    }
    if (insert(block)) {
        add_live(block);
        atomic_fetch_sub(&g_totals.tags[block->tag].frees, 1);
    }
    mp_leave();
}

void *__wrap_malloc(size_t bytes) {
    void *block = __real_malloc(bytes);
    mp_heap_take(block, bytes);
    return block;
}

void *__wrap_calloc(size_t count, size_t bytes) {
    void *block = __real_calloc(count, bytes);
    mp_heap_take(block, count * bytes); /* the library refused a product that overflows */
    return block;
}

void *__wrap_realloc(void *old, size_t bytes) {
    /* The old address is free for another thread inside the call, so its row goes first. */
    Block row = {0};
    if (old && atomic_load_explicit(&g_auditing, memory_order_relaxed) && mp_enter()) {
        if (take_out((uintptr_t)old, &row)) {
            atomic_fetch_sub(&g_totals.tags[row.tag].live_bytes, row.bytes);
            atomic_fetch_add(&g_totals.tags[row.tag].frees, 1);
        } else {
            atomic_fetch_add(&g_totals.foreign_frees, 1);
        }
        mp_leave();
    }
    void *block = __real_realloc(old, bytes);
    if (block) {
        mp_heap_take(block, bytes);
    } else if (bytes > 0) {
        restore(&row);
    }
    return block;
}

/* The C library resizes inside itself, past the wrapper of realloc, so this one goes through it. */
void *__wrap_reallocarray(void *block, size_t count, size_t bytes) {
    size_t total = 0;
    if (ckd_mul(&total, count, bytes)) {
        errno = ENOMEM;
        return nullptr;
    }
    return __wrap_realloc(block, total);
}

void *__wrap_aligned_alloc(size_t alignment, size_t bytes) {
    void *block = __real_aligned_alloc(alignment, bytes);
    mp_heap_take(block, bytes);
    return block;
}

int __wrap_posix_memalign(void **out, size_t alignment, size_t bytes) {
    int rc = __real_posix_memalign(out, alignment, bytes);
    if (rc == 0) {
        mp_heap_take(*out, bytes);
    }
    return rc;
}

void __wrap_free(void *block) {
    mp_heap_give(block);
    __real_free(block);
}

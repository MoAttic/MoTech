#include "motech/text_run.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

/** The odd number nearest to 2^64 over the golden ratio, which spreads the bits of a product. */
constexpr uint64_t HASH_MIX = 0x9E3779B97F4A7C15;
constexpr unsigned HASH_FOLD = 32;

/** Grows a buffer to hold `need` bytes, at least twofold. False leaves it as it was. */
static bool grow(void **buffer, size_t *room, size_t need) {
    if (need <= *room) {
        return true;
    }
    size_t next = *room > SIZE_MAX / 2 ? need : *room * 2;
    if (next < need) {
        next = need;
    }
    void *grown = realloc(*buffer, next);
    if (!grown) {
        return false;
    }
    *buffer = grown;
    *room = next;
    return true;
}

int motech_text_run_push(MoTechTextRun *run, const void *item, size_t item_size) {
    const size_t at = run->count * item_size;
    if (!grow(&run->items, &run->items_room, at + item_size)) {
        return MOTECH_ERR_NOMEM;
    }
    memcpy((char *)run->items + at, item, item_size);
    run->count++;
    return MOTECH_OK;
}

/** Hashes a text with its tag, eight bytes at a time. */
static uint64_t hash_of(const MoTechTextKey *key) {
    uint64_t hash = (key->tag ^ (uint64_t)key->size * HASH_MIX) * HASH_MIX;
    for (size_t at = 0; at < key->size;) {
        uint64_t word = 0;
        const size_t left = key->size - at;
        const size_t step = left < sizeof word ? left : sizeof word;
        memcpy(&word, key->text + at, step);
        hash = (hash ^ hash >> HASH_FOLD ^ word) * HASH_MIX;
        at += step;
    }
    /* A product carries a bit only upwards, so the last letters of a word, such as the digits of a
     * counter, stand in its top bits alone. The second product brings them down to the buckets. */
    hash = (hash ^ hash >> HASH_FOLD) * HASH_MIX;
    return hash ^ hash >> HASH_FOLD;
}

/** Gives the bucket of a hash. The cache has one or more. */
static MoTechTextRun **bucket_of(const MoTechTextCache *cache, uint64_t hash) {
    return &cache->buckets[hash & (cache->bucket_count - 1)];
}

/** Takes a run out of the order of the last reads. */
static void unlink_run(MoTechTextCache *cache, MoTechTextRun *run) {
    *(run->newer ? &run->newer->older : &cache->newest) = run->older;
    *(run->older ? &run->older->newer : &cache->oldest) = run->newer;
}

/** Puts a run first in the order of the last reads. */
static void link_run(MoTechTextCache *cache, MoTechTextRun *run) {
    run->newer = nullptr;
    run->older = cache->newest;
    *(cache->newest ? &cache->newest->newer : &cache->oldest) = run;
    cache->newest = run;
    run->second = cache->second;
}

/** True when a run is that of a text. */
static bool run_is(const MoTechTextRun *run, const MoTechTextKey *key, uint64_t hash) {
    if (run->hash != hash || run->tag != key->tag || run->text_size != key->size) {
        return false;
    }
    return key->size == 0 || memcmp(run->text, key->text, key->size) == 0;
}

/** Finds the run of a text, or null for one that is not held. */
static MoTechTextRun *find(const MoTechTextCache *cache, const MoTechTextKey *key, uint64_t hash) {
    if (cache->bucket_count == 0) {
        return nullptr;
    }
    MoTechTextRun *run = *bucket_of(cache, hash);
    while (run && !run_is(run, key, hash)) {
        run = run->chained;
    }
    return run;
}

/** Frees one run with its memory. */
static void free_run(MoTechTextRun *run) {
    free(run->text);
    free(run->items);
    free(run);
}

/** Frees the runs that no read wanted for a whole second, those read longest ago first. */
static void forget_unread(MoTechTextCache *cache) {
    const int64_t now = (int64_t)time(nullptr);
    if (now != cache->clock) {
        cache->clock = now;
        cache->second++;
    }
    /* A run of the second before may be one of the last frame, so an older one alone is unread. */
    while (cache->oldest && cache->second - cache->oldest->second > 1) {
        MoTechTextRun *old = cache->oldest;
        MoTechTextRun **link = bucket_of(cache, old->hash);
        while (*link != old) {
            link = &(*link)->chained;
        }
        *link = old->chained;
        unlink_run(cache, old);
        cache->held--;
        free_run(old);
    }
}

/** Doubles the buckets once there is a run for each. Without memory for more the old ones stay. */
static void spread(MoTechTextCache *cache) {
    if (cache->held < cache->bucket_count) {
        return;
    }
    const size_t count = cache->bucket_count ? cache->bucket_count * 2 : 1;
    MoTechTextRun **buckets = calloc(count, sizeof *buckets);
    if (!buckets) {
        return;
    }
    free((void *)cache->buckets);
    cache->buckets = buckets;
    cache->bucket_count = count;
    for (MoTechTextRun *run = cache->newest; run; run = run->older) {
        MoTechTextRun **bucket = bucket_of(cache, run->hash);
        run->chained = *bucket;
        *bucket = run;
    }
}

/** Holds the fresh run under its text. Without memory for it the run stays the fresh one. */
static const MoTechTextRun *hold(MoTechTextCache *cache, const MoTechTextKey *key) {
    MoTechTextRun *fresh = &cache->fresh;
    spread(cache);
    if (cache->bucket_count == 0 || !grow(&fresh->text, &fresh->text_room, key->size)) {
        return fresh;
    }
    MoTechTextRun *run = malloc(sizeof *run);
    if (!run) {
        return fresh;
    }
    if (key->size > 0) {
        memcpy(fresh->text, key->text, key->size);
    }
    fresh->text_size = key->size;
    *run = *fresh;
    *fresh = (MoTechTextRun){};
    MoTechTextRun **bucket = bucket_of(cache, run->hash);
    run->chained = *bucket;
    *bucket = run;
    link_run(cache, run);
    cache->held++;
    return run;
}

const MoTechTextRun *motech_text_cache_read(MoTechTextCache *cache, const MoTechTextKey *key,
                                            MoTechTextMakeFn make, void *context) {
    const uint64_t hash = hash_of(key);
    MoTechTextRun *run = find(cache, key, hash);
    cache->reads++;
    if (run) {
        unlink_run(cache, run);
        link_run(cache, run);
        return run;
    }
    cache->made++;
    forget_unread(cache);
    MoTechTextRun *fresh = &cache->fresh;
    fresh->hash = hash;
    fresh->tag = key->tag;
    fresh->count = 0;
    fresh->status = make(context, fresh, key);
    return fresh->status == MOTECH_OK ? hold(cache, key) : fresh;
}

void motech_text_cache_clear(MoTechTextCache *cache) {
    MoTechTextRun *run = cache->newest;
    while (run) {
        MoTechTextRun *older = run->older;
        free_run(run);
        run = older;
    }
    free(cache->fresh.text);
    free(cache->fresh.items);
    free((void *)cache->buckets);
    *cache = (MoTechTextCache){};
}

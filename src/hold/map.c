#include "map.h"

#include <stdlib.h>

/** The smallest table. A table holds at most one link a bucket on average. */
static constexpr size_t SMALLEST = 8;

/** A table this many times as wide as its links is halved. */
static constexpr size_t SPARSE = 8;

/** The shifts and multipliers of the SplitMix64 finalizer, which spreads a number over 64 bits. */
static constexpr unsigned FIRST_SHIFT_BITS = 30;
static constexpr unsigned SECOND_SHIFT_BITS = 27;
static constexpr unsigned LAST_SHIFT_BITS = 31;
static constexpr uint64_t FIRST_MULTIPLIER = UINT64_C(0xbf58476d1ce4e5b9);
static constexpr uint64_t SECOND_MULTIPLIER = UINT64_C(0x94d049bb133111eb);

uint64_t motech_hold_hash_number(uint64_t number) {
    uint64_t hash = (number ^ (number >> FIRST_SHIFT_BITS)) * FIRST_MULTIPLIER;
    hash = (hash ^ (hash >> SECOND_SHIFT_BITS)) * SECOND_MULTIPLIER;
    return hash ^ (hash >> LAST_SHIFT_BITS);
}

/** Puts a link at the head of its bucket in a table of the size. */
static void push(HoldLink **buckets, size_t size, HoldLink *link) {
    HoldLink **bucket = &buckets[(size_t)link->hash & (size - 1U)];
    link->next = *bucket;
    *bucket = link;
}

/** Moves every link into a table of the size. False without memory, with the map as it was. */
static bool resize(HoldMap *map, size_t size) {
    HoldLink **buckets = (HoldLink **)calloc(size, sizeof(HoldLink *));
    if (buckets == nullptr) {
        return false;
    }
    for (size_t i = 0; i < map->size; i++) {
        HoldLink *link = map->buckets[i];
        while (link != nullptr) {
            HoldLink *next = link->next;
            push(buckets, size, link);
            link = next;
        }
    }
    free((void *)map->buckets);
    map->buckets = buckets;
    map->size = size;
    return true;
}

int motech_hold_map_add(HoldMap *map, HoldLink *link) {
    if (map->count == map->size && !resize(map, map->size == 0 ? SMALLEST : map->size * 2U)) {
        return MOTECH_ERR_NOMEM;
    }
    push(map->buckets, map->size, link);
    map->count++;
    return MOTECH_OK;
}

HoldLink *motech_hold_map_chain(const HoldMap *map, uint64_t hash) {
    return map->size == 0 ? nullptr : map->buckets[(size_t)hash & (map->size - 1U)];
}

void motech_hold_map_remove(HoldMap *map, const HoldLink *link) {
    HoldLink **at = &map->buckets[(size_t)link->hash & (map->size - 1U)];
    while (*at != link) {
        at = &(*at)->next;
    }
    *at = link->next;
    map->count--;
    if (map->count == 0) {
        motech_hold_map_clear(map);
    } else if (map->size > SMALLEST && map->count < map->size / SPARSE) {
        /* Without memory the wide table stays, which costs room and nothing else. */
        (void)resize(map, map->size / 2U);
    }
}

void motech_hold_map_clear(HoldMap *map) {
    free((void *)map->buckets);
    *map = (HoldMap){};
}

int motech_hold_alloc(const MoTechHoldHost *host, size_t size, void **out) {
    if (host == nullptr || host->release == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechHoldHost *made = calloc(1, size);
    if (made == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    *made = *host;
    *out = made;
    return MOTECH_OK;
}

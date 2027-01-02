#include "map.h"

#include <stdlib.h>

#include "motech/status.h"

/** The smallest table. A table holds at most one link a bucket on average. */
static constexpr size_t SMALLEST = 8;

/** A table this many times as wide as its links is halved. */
static constexpr size_t SPARSE = 8;

uint64_t hold_hash_number(uint64_t number) {
    uint64_t hash = (number ^ (number >> 30U)) * UINT64_C(0xbf58476d1ce4e5b9);
    hash = (hash ^ (hash >> 27U)) * UINT64_C(0x94d049bb133111eb);
    return hash ^ (hash >> 31U);
}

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

int hold_map_add(HoldMap *map, HoldLink *link) {
    if (map->count == map->size && !resize(map, map->size == 0 ? SMALLEST : map->size * 2U)) {
        return MOTECH_ERR_NOMEM;
    }
    push(map->buckets, map->size, link);
    map->count++;
    return MOTECH_OK;
}

HoldLink *hold_map_chain(const HoldMap *map, uint64_t hash) {
    return map->size == 0 ? nullptr : map->buckets[(size_t)hash & (map->size - 1U)];
}

void hold_map_remove(HoldMap *map, const HoldLink *link) {
    HoldLink **at = &map->buckets[(size_t)link->hash & (map->size - 1U)];
    while (*at != link) {
        at = &(*at)->next;
    }
    *at = link->next;
    map->count--;
    if (map->count == 0) {
        hold_map_clear(map);
    } else if (map->size > SMALLEST && map->count < map->size / SPARSE) {
        /* Without memory the wide table stays, which costs room and nothing else. */
        (void)resize(map, map->size / 2U);
    }
}

void hold_map_clear(HoldMap *map) {
    free((void *)map->buckets);
    *map = (HoldMap){};
}

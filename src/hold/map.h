#ifndef MOTECH_HOLD_MAP_H
#define MOTECH_HOLD_MAP_H

#include <stddef.h>
#include <stdint.h>

#include "motech/hold.h"

/**
 * @module What both holders are made of: their zeroed storage, and a hash map of links that live
 * inside their entries, whose table doubles as it fills, halves as it empties and is freed with the
 * last link.
 */

/**
 * The place of an entry in one map.
 * @behavior Chains the entries of one bucket.
 * @invariant An entry stands in a map through one link of its own.
 */
typedef struct HoldLink {
    struct HoldLink *next;
    uint64_t hash;
} HoldLink;

/**
 * The map of links that a holder finds its entries in.
 * @behavior Holds the buckets and the count of links.
 * @invariant Start it zeroed. size is 0 or a power of two.
 */
typedef struct HoldMap {
    HoldLink **buckets;
    size_t size;
    size_t count;
} HoldMap;

/**
 * Spreads an integer over all the bits.
 * @behavior Returns the hash of a number.
 * @invariant Equal numbers hash alike.
 */
[[nodiscard]] uint64_t motech_hold_hash_number(uint64_t number);
/**
 * Adds a link under its hash.
 * @behavior Grows the table when it is full.
 * @invariant Returns MOTECH_ERR_NOMEM and leaves the map as it was.
 */
[[nodiscard]] int motech_hold_map_add(HoldMap *map, HoldLink *link);
/**
 * The first link that may hold a hash.
 * @behavior Returns the head of its bucket, or null.
 * @invariant The caller compares the hash and the entry of each link of the chain.
 */
[[nodiscard]] HoldLink *motech_hold_map_chain(const HoldMap *map, uint64_t hash);
/**
 * Takes a link out.
 * @behavior Shrinks the table when few links are left.
 * @invariant The link is in the map.
 */
void motech_hold_map_remove(HoldMap *map, const HoldLink *link);
/**
 * Empties the map.
 * @behavior Frees the table and forgets every link.
 * @invariant The entries are the caller's to free.
 */
void motech_hold_map_clear(HoldMap *map);
/**
 * Makes the zeroed storage of a holder, whose first member is its host.
 * @behavior Copies the host into the storage.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument or release and MOTECH_ERR_NOMEM, and
 * then writes nothing.
 */
[[nodiscard]] int motech_hold_alloc(const MoTechHoldHost *host, size_t size, void **out);

#endif

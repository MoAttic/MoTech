#ifndef MOTECH_STATE_H
#define MOTECH_STATE_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The tick state: named parts behind one save, one restore and one hash. The engine, the
 * GameMod and the rollback ring all use these functions. Everything that a tick reads or writes
 * MUST belong to a part, or a rollback gives another result.
 */

/* The most parts of one set, that of the engine included. */
#define MOTECH_STATE_PARTS_MAX 16u
/* The largest name of a part in bytes, with its end. */
#define MOTECH_STATE_NAME_BYTES 24u
/* The largest saved form of one part. */
#define MOTECH_STATE_PART_MAX_BYTES 67108864u
/* The value that a hash starts from. */
#define MOTECH_STATE_HASH_START 14695981039346656037ull

/**
 * One part of the tick state, such as the physics or the random numbers.
 * @behavior save writes the part and its size. restore brings the part back to those bytes. hash
 * digests everything that a later tick reads.
 * @invariant The saved bytes hold no pointer and no unset padding. After a restore the hash is that
 * of the save. A save above the capacity returns MOTECH_ERR_FULL. The name and `self` outlive every
 * set that lists the part.
 */
typedef struct MoTechStatePart {
    const char *name;
    void *self;
    size_t max_bytes; /* the largest save, 1 to MOTECH_STATE_PART_MAX_BYTES */
    int (*save)(void *self, void *bytes, size_t capacity, size_t *size);
    int (*restore)(void *self, const void *bytes, size_t size);
    int (*hash)(void *self, uint64_t *out);
} MoTechStatePart;

/**
 * The whole state of one simulation.
 * @behavior Lists the parts in the order in which they are saved, restored and hashed.
 * @invariant The names are unique. The parts outlive the set.
 */
typedef struct MoTechStateSet {
    const MoTechStatePart *parts MOTECH_COUNTED_BY(count);
    uint32_t count; /* 0 to MOTECH_STATE_PARTS_MAX */
    uint32_t reserved;
} MoTechStateSet;

/**
 * The digest of a set after one tick.
 * @behavior Holds the digest of each part in the order of the set, and one over all of them.
 * @invariant An entry past the count is 0.
 */
typedef struct MoTechStateHash {
    uint64_t total;
    uint32_t count;
    uint32_t reserved;
    uint64_t parts[MOTECH_STATE_PARTS_MAX];
} MoTechStateHash;

/**
 * Checks a set before its first use.
 * @behavior Returns MOTECH_OK when every part has a unique name, a size and all callbacks.
 * @invariant Returns MOTECH_ERR_INVALID for a null set and MOTECH_ERR_CONTRACT for a bad part. No
 * callback runs.
 */
[[nodiscard]] int motech_state_check(const MoTechStateSet *set);
/**
 * The room that a save of the set needs at most.
 * @behavior Returns the size of the header, of the table and of the largest save of every part.
 * @invariant The set must pass motech_state_check.
 */
[[nodiscard]] size_t motech_state_bytes(const MoTechStateSet *set);
/**
 * Saves every part into one block.
 * @behavior Writes a table with the name and the size of each part, then the parts, and the size
 * of the whole block.
 * @invariant Each part starts at a multiple of 16 bytes from the start of the block. A block that
 * is too small returns MOTECH_ERR_FULL and a refusal of a part is returned as is. A part that
 * reports more than its max_bytes and a set that fails motech_state_check return
 * MOTECH_ERR_CONTRACT, and so do restore and hash for such a set.
 */
[[nodiscard]] int motech_state_save(const MoTechStateSet *set, void *bytes, size_t capacity,
                                    size_t *size);
/**
 * Restores every part from one block.
 * @behavior Checks the whole table against the set, then restores the parts in order.
 * @invariant A block of another format, size or list of parts returns MOTECH_ERR_FORMAT before any
 * part changes. A part that refuses its bytes ends the restore and leaves the simulation unusable.
 */
[[nodiscard]] int motech_state_restore(const MoTechStateSet *set, const void *bytes, size_t size);
/**
 * Digests every part.
 * @behavior Writes the digest of each part and the digest of all.
 * @invariant Equal states give equal digests on every platform that gives equal bits.
 */
[[nodiscard]] int motech_state_hash(const MoTechStateSet *set, MoTechStateHash *out);
/**
 * Names the part in which two states differ.
 * @behavior Returns the index of the first part whose digests differ.
 * @invariant Returns the lower of the two counts, at most MOTECH_STATE_PARTS_MAX, when no part
 * below it differs. Neither argument may be null.
 */
[[nodiscard]] uint32_t motech_state_diverged(const MoTechStateHash *a, const MoTechStateHash *b);

/**
 * Mixes bytes into a hash.
 * @behavior Returns the FNV-1a hash that continues `hash` over the bytes.
 * @invariant The bytes must hold no unset padding. A size of 0 returns `hash`.
 */
[[nodiscard]] uint64_t motech_state_mix(uint64_t hash, const void *bytes, size_t size);
/**
 * Writes a 32 bit word of a saved form.
 * @behavior Writes 4 bytes with the lowest byte first.
 * @invariant The bytes are equal on every platform. `bytes` must not be null.
 */
void motech_state_put_u32(MOTECH_NONNULL(uint8_t *) bytes, uint32_t value);
/**
 * Reads a 32 bit word of a saved form.
 * @behavior Reverses motech_state_put_u32.
 * @invariant `bytes` must not be null.
 */
[[nodiscard]] uint32_t motech_state_get_u32(MOTECH_NONNULL(const uint8_t *) bytes);
/**
 * Writes a 64 bit word of a saved form.
 * @behavior Writes 8 bytes with the lowest byte first.
 * @invariant The bytes are equal on every platform. `bytes` must not be null.
 */
void motech_state_put_u64(MOTECH_NONNULL(uint8_t *) bytes, uint64_t value);
/**
 * Reads a 64 bit word of a saved form.
 * @behavior Reverses motech_state_put_u64.
 * @invariant `bytes` must not be null.
 */
[[nodiscard]] uint64_t motech_state_get_u64(MOTECH_NONNULL(const uint8_t *) bytes);

#endif

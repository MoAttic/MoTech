#ifndef MOTECH_HOLD_H
#define MOTECH_HOLD_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module Who holds the registrations of a registry that counts them, such as one of textures, and
 * so when each entry is let go. Both holders keep exactly one registration for each thing they know
 * and give it back through the release of the host. No holder locks, so a host that shares one
 * between threads serialises the calls.
 */

/**
 * Gives one registration back to the registry of the host.
 * @behavior Ends one registration of the entry the id names.
 * @invariant It MUST NOT call the holder that calls it.
 */
typedef void (*MoTechHoldRelease)(void *user, uint32_t id);

/**
 * The registry a holder gives back to.
 * @behavior Names the release and the value it is handed.
 * @invariant release is required.
 */
typedef struct MoTechHoldHost {
    MoTechHoldRelease release;
    void *user;
} MoTechHoldHost;

/**
 * Entries named by a key, such as the path of a file, and counted by their users.
 * @behavior Finds an entry by its key and by its id in constant time, whatever it holds.
 * @invariant Its tables grow with the keys and shrink as they leave.
 */
typedef struct MoTechHoldKeys MoTechHoldKeys;

/**
 * What the keys hold now.
 * @behavior Counts the keys and the places of both tables.
 * @invariant places is 0 while nothing is held.
 */
typedef struct MoTechHoldKeysStats {
    size_t entries;
    size_t places;
} MoTechHoldKeysStats;

/**
 * Makes empty keys.
 * @behavior Copies the host.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument or release and MOTECH_ERR_NOMEM. A
 * refused call leaves out unchanged.
 */
[[nodiscard]] int motech_hold_keys_create(const MoTechHoldHost *host, MoTechHoldKeys **out);
/**
 * Gives every registration back and frees the keys. Null is fine.
 * @behavior Releases each held entry once.
 * @invariant A host whose registry is gone calls motech_hold_keys_forfeit first.
 */
void motech_hold_keys_destroy(MoTechHoldKeys *keys);
/**
 * One more use of the entry a key names.
 * @behavior Writes the id and counts the use.
 * @invariant Returns MOTECH_ERR_NOT_FOUND when the key names none and MOTECH_ERR_INVALID for a null
 * argument, and then writes nothing.
 */
[[nodiscard]] int motech_hold_keys_use(MoTechHoldKeys *keys, const char *key, uint32_t *id);
/**
 * Takes over one registration of an id under a key, with one use.
 * @behavior Writes the id of the key: the one it names already when it is known, and then the
 * registration is given back.
 * @invariant A refused call gives the registration back too, so the caller never holds it after.
 * Returns MOTECH_ERR_INVALID for a null argument and MOTECH_ERR_NOMEM.
 */
[[nodiscard]] int motech_hold_keys_add(MoTechHoldKeys *keys, const char *key, uint32_t id,
                                       uint32_t *held);
/**
 * Ends one use of an id.
 * @behavior After the last use of a key its registration is given back and the key is forgotten.
 * @invariant Keys that hold one id keep a registration while one of them has a use. An id that no
 * key holds does nothing.
 */
void motech_hold_keys_done(MoTechHoldKeys *keys, uint32_t id);
/**
 * Lets no key name an entry from now on, as when the source of the keys is another one.
 * @behavior Forgets every name.
 * @invariant The uses and their registrations stay until they are done.
 */
void motech_hold_keys_forget(MoTechHoldKeys *keys);
/**
 * Drops every entry and gives nothing back.
 * @behavior Empties the keys.
 * @invariant For a registry that was cleared, whose ids are dead.
 */
void motech_hold_keys_forfeit(MoTechHoldKeys *keys);
/**
 * Reports what the keys hold.
 * @behavior Returns the counts.
 * @invariant Changes nothing.
 */
[[nodiscard]] MoTechHoldKeysStats motech_hold_keys_stats(MOTECH_NONNULL(const MoTechHoldKeys *)
                                                             keys);

/**
 * Entries drawn frame by frame with no owner to give them back, such as a picture an interface
 * shows.
 * @behavior Keeps one registration for each and lets the least recently drawn go first, once those
 * that the last frame did not draw take more bytes than the budget.
 * @invariant Drawing, finding and letting one entry go each take constant time, and no call walks
 * the entries that stay.
 */
typedef struct MoTechHoldCache MoTechHoldCache;

/**
 * What the cache holds now.
 * @behavior Counts the entries, their bytes, the bytes the open frame drew and the places of the
 * table of ids.
 * @invariant drawn is at most bytes.
 */
typedef struct MoTechHoldCacheStats {
    size_t entries;
    size_t bytes;
    size_t drawn;
    size_t places;
} MoTechHoldCacheStats;

/**
 * Makes an empty cache.
 * @behavior Copies the host.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument or release and MOTECH_ERR_NOMEM. A
 * refused call leaves out unchanged.
 */
[[nodiscard]] int motech_hold_cache_create(const MoTechHoldHost *host, MoTechHoldCache **out);
/**
 * Gives every registration back and frees the cache. Null is fine.
 * @behavior Releases each held entry once.
 * @invariant A host whose registry is gone calls motech_hold_cache_forfeit first.
 */
void motech_hold_cache_destroy(MoTechHoldCache *cache);
/**
 * Takes over one registration of an id the open frame draws.
 * @behavior Keeps one registration for the id and gives any further one back.
 * @invariant bytes is what the entry takes, above 0. Returns MOTECH_ERR_INVALID and
 * MOTECH_ERR_NOMEM, and then the registration is the caller's still.
 */
[[nodiscard]] int motech_hold_cache_draw(MoTechHoldCache *cache, uint32_t id, size_t bytes);
/**
 * Remembers for the open frame which id a source was drawn as.
 * @behavior A later find of the same source and shape answers the id.
 * @invariant The id was drawn in this frame. Returns MOTECH_ERR_INVALID and MOTECH_ERR_NOMEM.
 */
[[nodiscard]] int motech_hold_cache_note(MoTechHoldCache *cache, const void *source, uint64_t shape,
                                         uint32_t id);
/**
 * Answers the id the open frame drew a source as.
 * @behavior Writes the id noted for the source and shape.
 * @invariant Returns MOTECH_ERR_NOT_FOUND when none was noted and MOTECH_ERR_INVALID for a null
 * argument, and then writes nothing.
 */
[[nodiscard]] int motech_hold_cache_find(const MoTechHoldCache *cache, const void *source,
                                         uint64_t shape, uint32_t *id);
/**
 * Forgets every noted source, since memory at one address may hold something else by now.
 * @behavior Later finds answer MOTECH_ERR_NOT_FOUND.
 * @invariant The entries stay as they were.
 */
void motech_hold_cache_unnote(MoTechHoldCache *cache);
/**
 * Closes the frame and opens the next.
 * @behavior Forgets the noted sources and gives back the least recently drawn entries that the
 * closed frame did not draw, until those that stay of them take at most budget bytes.
 * @invariant Call it where no recorded work holds an id of the cache. A budget of 0 keeps what the
 * closed frame drew and nothing else.
 */
void motech_hold_cache_next(MoTechHoldCache *cache, size_t budget);
/**
 * Drops every entry and gives nothing back.
 * @behavior Empties the cache.
 * @invariant For a registry that was cleared, whose ids are dead.
 */
void motech_hold_cache_forfeit(MoTechHoldCache *cache);
/**
 * Reports what the cache holds.
 * @behavior Returns the counts.
 * @invariant Changes nothing.
 */
[[nodiscard]] MoTechHoldCacheStats motech_hold_cache_stats(MOTECH_NONNULL(const MoTechHoldCache *)
                                                               cache);

#endif

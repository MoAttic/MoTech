#ifndef MOTECH_TEXT_RUN_H
#define MOTECH_TEXT_RUN_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The texts that were read before. A screen draws the same few texts in every frame. This
 * cache keeps the run of items that each of them was read into, so a text is checked, decoded and
 * looked up in its font once, and again only when it changes. The caller says what an item is: a
 * glyph with its metrics, a cell of an atlas or a byte of another text. An item SHOULD hold no
 * place and no scale, so a text that moves or grows is still the same run. A run is found by the
 * hash of its text in a table that grows, so a read costs the same with ten texts and with a
 * million, and nothing bounds the texts or their length. A new text frees the runs that no read
 * wanted for a whole second. A cache has no lock: a caller with several threads MUST hold its own
 * until it is done with a run.
 */

/**
 * One text and the items it was read into.
 * @behavior Holds count items one after another, and MOTECH_OK or why the text was read no further.
 * @invariant A caller reads items, count and status alone. Only the functions of this header change
 * a run.
 */
typedef struct MoTechTextRun {
    void *items;
    size_t count;
    int status;
    size_t items_room;             /* bytes */
    struct MoTechTextRun *chained; /* the next run of the same bucket */
    struct MoTechTextRun *newer;   /* the run read next after this one */
    struct MoTechTextRun *older;   /* the run read last before this one */
    uint64_t hash;
    uint64_t tag;
    uint64_t second; /* of the cache, when the run was read last */
    void *text;      /* its bytes, with no end mark */
    size_t text_size;
    size_t text_room;
} MoTechTextRun;

/**
 * The texts read before.
 * @behavior Counts every read and those that had to make their run, which a caller may read.
 * @invariant All zero is an empty cache. A cache is not copied, and motech_text_cache_clear frees
 * it.
 */
typedef struct MoTechTextCache {
    uint64_t reads;
    uint64_t made;
    size_t held;             /* runs */
    MoTechTextRun **buckets; /* a power of two of them, or none before the first text */
    size_t bucket_count;
    MoTechTextRun *newest;
    MoTechTextRun *oldest;
    MoTechTextRun fresh; /* the text that is read, and the last one that could not be held */
    int64_t clock;       /* of the last text that was made, in seconds */
    uint64_t second;     /* how often that clock was seen to move */
} MoTechTextCache;

/**
 * What a run depends on.
 * @behavior Names size bytes of text, which need no end mark, and a tag for everything else that
 * the items depend on, such as the font and the language.
 * @invariant Two tags never share a run. The text is no part of a run of the same cache. It may be
 * null when the size is 0.
 */
typedef struct MoTechTextKey {
    uint64_t tag;
    const char *text;
    size_t size;
} MoTechTextKey;

/**
 * Reads a text into items.
 * @behavior Adds each item with motech_text_run_push and returns MOTECH_OK, or a negative status
 * for a text that cannot be read.
 * @invariant It reads nothing from the same cache.
 */
typedef int (*MoTechTextMakeFn)(void *context, MoTechTextRun *run, const MoTechTextKey *key);

/**
 * Adds an item to the run that is made.
 * @behavior Copies item_size bytes behind the items there. The room at least doubles when it grows.
 * @invariant Returns MOTECH_ERR_NOMEM and adds nothing when memory ran out. Every item of a cache
 * has the same size.
 */
[[nodiscard]] int motech_text_run_push(MOTECH_NONNULL(MoTechTextRun *) run,
                                       MOTECH_NONNULL(const void *) item, size_t item_size);

/**
 * Gives the run of a text.
 * @behavior Returns the run that is held, or calls make for a text that is new or changed. A text
 * that failed has the items before the failure and its status, and the next read makes it again,
 * since a font can still get the glyph that it lacked.
 * @invariant The run is valid until the next read or clear of this cache. With no memory to hold
 * it, the run is right all the same and the next read makes it again.
 */
[[nodiscard]] const MoTechTextRun *motech_text_cache_read(MOTECH_NONNULL(MoTechTextCache *)
                                                              cache MOTECH_BORROWED,
                                                          MOTECH_NONNULL(const MoTechTextKey *) key,
                                                          MoTechTextMakeFn make, void *context);

/**
 * Forgets every text.
 * @behavior Frees all memory of the cache and zeroes it, so it can be used on.
 * @invariant Every run that a read gave is gone.
 */
void motech_text_cache_clear(MOTECH_NONNULL(MoTechTextCache *) cache);

#endif

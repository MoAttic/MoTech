#include "motech/hold.h"

#include <stdlib.h>

#include "map.h"

/** One held entry, in the table of ids and in the list from the newest draw to the oldest. */
typedef struct Entry {
    HoldLink by_id; /* first, so a link of that table is its entry */
    struct Entry *newer;
    struct Entry *older;
    size_t bytes;
    uint64_t frame; /* that drew it last */
    uint32_t id;
} Entry;

/** One source noted in the open frame with the id it was drawn as. */
typedef struct Note {
    HoldLink by_source; /* first, so a link of that table is its note */
    struct Note *next;  /* of the notes of the frame */
    const void *source;
    uint64_t shape;
    uint32_t id;
} Note;

/** The host, which comes first, the tables, the list by age, the notes and the byte counts. */
struct MoTechHoldCache {
    MoTechHoldHost host;
    HoldMap ids;
    HoldMap sources;
    Entry *newest;
    Entry *oldest;
    Note *notes;
    size_t bytes;
    size_t drawn; /* of the entries the open frame drew */
    uint64_t frame;
};

int motech_hold_cache_create(const MoTechHoldHost *host, MoTechHoldCache **out) {
    void *made = nullptr;
    const int status =
        motech_hold_alloc(host, sizeof(MoTechHoldCache), out != nullptr ? &made : nullptr);
    if (status == MOTECH_OK) {
        *out = made;
    }
    return status;
}

/** Takes an entry out of the list by age. */
static void unlink_entry(MoTechHoldCache *cache, Entry *entry) {
    Entry **from_newer = entry->newer != nullptr ? &entry->newer->older : &cache->newest;
    Entry **from_older = entry->older != nullptr ? &entry->older->newer : &cache->oldest;
    *from_newer = entry->older;
    *from_older = entry->newer;
}

/** Puts an entry at the new end of the list by age. */
static void link_newest(MoTechHoldCache *cache, Entry *entry) {
    entry->newer = nullptr;
    entry->older = cache->newest;
    Entry **from_older = cache->newest != nullptr ? &cache->newest->newer : &cache->oldest;
    *from_older = entry;
    cache->newest = entry;
}

/** The entry of an id, or null. */
static Entry *entry_of(const MoTechHoldCache *cache, uint32_t id) {
    HoldLink *link = motech_hold_map_chain(&cache->ids, motech_hold_hash_number(id));
    while (link != nullptr && ((Entry *)(void *)link)->id != id) {
        link = link->next;
    }
    return (Entry *)(void *)link;
}

/** A new entry for the id, not yet drawn, or null without memory. */
static Entry *entry_make(MoTechHoldCache *cache, uint32_t id, size_t bytes) {
    Entry *entry = calloc(1, sizeof(Entry));
    if (entry == nullptr) {
        return nullptr;
    }
    entry->by_id.hash = motech_hold_hash_number(id);
    entry->id = id;
    entry->bytes = bytes;
    entry->frame = UINT64_MAX;
    if (motech_hold_map_add(&cache->ids, &entry->by_id) != MOTECH_OK) {
        free(entry);
        return nullptr;
    }
    cache->bytes += bytes;
    link_newest(cache, entry);
    return entry;
}

int motech_hold_cache_draw(MoTechHoldCache *cache, uint32_t id, size_t bytes) {
    if (cache == nullptr || bytes == 0) {
        return MOTECH_ERR_INVALID;
    }
    Entry *entry = entry_of(cache, id);
    if (entry != nullptr) {
        cache->host.release(cache->host.user, id);
        unlink_entry(cache, entry);
        link_newest(cache, entry);
    } else {
        entry = entry_make(cache, id, bytes);
    }
    if (entry == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    if (entry->frame != cache->frame) {
        entry->frame = cache->frame;
        cache->drawn += entry->bytes;
    }
    return MOTECH_OK;
}

/** Hashes a source with its shape. */
static uint64_t source_hash(const void *source, uint64_t shape) {
    return motech_hold_hash_number((uint64_t)(uintptr_t)source ^ motech_hold_hash_number(shape));
}

/** The note of a source and shape in the open frame, or null. */
static Note *note_of(const MoTechHoldCache *cache, const void *source, uint64_t shape) {
    HoldLink *link = motech_hold_map_chain(&cache->sources, source_hash(source, shape));
    for (; link != nullptr; link = link->next) {
        Note *note = (Note *)(void *)link;
        if (note->source == source && note->shape == shape) {
            return note;
        }
    }
    return nullptr;
}

int motech_hold_cache_note(MoTechHoldCache *cache, const void *source, uint64_t shape,
                           uint32_t id) {
    if (cache == nullptr || source == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    Note *note = note_of(cache, source, shape);
    if (note != nullptr) {
        note->id = id;
        return MOTECH_OK;
    }
    note = calloc(1, sizeof(Note));
    if (note == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    *note = (Note){.by_source.hash = source_hash(source, shape),
                   .next = cache->notes,
                   .source = source,
                   .shape = shape,
                   .id = id};
    if (motech_hold_map_add(&cache->sources, &note->by_source) != MOTECH_OK) {
        free(note);
        return MOTECH_ERR_NOMEM;
    }
    cache->notes = note;
    return MOTECH_OK;
}

int motech_hold_cache_find(const MoTechHoldCache *cache, const void *source, uint64_t shape,
                           uint32_t *id) {
    if (cache == nullptr || source == nullptr || id == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const Note *note = note_of(cache, source, shape);
    if (note == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *id = note->id;
    return MOTECH_OK;
}

void motech_hold_cache_unnote(MoTechHoldCache *cache) {
    if (cache == nullptr) {
        return;
    }
    while (cache->notes != nullptr) {
        Note *note = cache->notes;
        cache->notes = note->next;
        free(note);
    }
    motech_hold_map_clear(&cache->sources);
}

/** Takes the oldest entry out, giving its registration back when asked to. */
static void drop_oldest(MoTechHoldCache *cache, bool give_back) {
    Entry *entry = cache->oldest;
    unlink_entry(cache, entry);
    motech_hold_map_remove(&cache->ids, &entry->by_id);
    cache->bytes -= entry->bytes;
    if (give_back) {
        cache->host.release(cache->host.user, entry->id);
    }
    free(entry);
}

void motech_hold_cache_next(MoTechHoldCache *cache, size_t budget) {
    if (cache == nullptr) {
        return;
    }
    motech_hold_cache_unnote(cache);
    /* The entries the closed frame drew are the newest, so every byte past them is at the old end.
     */
    while (cache->bytes - cache->drawn > budget) {
        drop_oldest(cache, true);
    }
    cache->frame++;
    cache->drawn = 0;
}

/** Drops every entry and note, giving the registrations back when asked to. */
static void empty(MoTechHoldCache *cache, bool give_back) {
    motech_hold_cache_unnote(cache);
    while (cache->oldest != nullptr) {
        drop_oldest(cache, give_back);
    }
    cache->drawn = 0;
}

void motech_hold_cache_forfeit(MoTechHoldCache *cache) {
    if (cache != nullptr) {
        empty(cache, false);
    }
}

void motech_hold_cache_destroy(MoTechHoldCache *cache) {
    if (cache != nullptr) {
        empty(cache, true);
        free(cache);
    }
}

MoTechHoldCacheStats motech_hold_cache_stats(const MoTechHoldCache *cache) {
    return (MoTechHoldCacheStats){.entries = cache->ids.count,
                                  .bytes = cache->bytes,
                                  .drawn = cache->drawn,
                                  .places = cache->ids.size};
}

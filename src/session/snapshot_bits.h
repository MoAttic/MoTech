#ifndef MOTECH_SNAPSHOT_BITS_H
#define MOTECH_SNAPSHOT_BITS_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "motech/sim.h"

/*
 * What the two sides of a snapshot share: a bit cursor that fills each byte from its lowest bit, so
 * a whole number at a byte boundary reads as little endian, and the list of entities of one
 * snapshot.
 */

/** The bits of one state word, unsigned because it sizes shifts. */
static constexpr uint32_t SNAP_WORD_BITS = 32;

/** The widths and codes of the snapshot wire form. */
enum {
    SNAP_BYTE_BITS = 8,
    SNAP_WORD_BYTES = 4,
    SNAP_MARGIN_BITS = 16,
    SNAP_OP_BITS = 2,
    SNAP_ID_BITS = 10,
    SNAP_GENERATION_BITS = 8,
    SNAP_CLASS_BITS = 6,
    SNAP_RUN_MAX = 255,
    SNAP_OP_END = 0,
    SNAP_OP_UPDATE = 1,
    SNAP_OP_SPAWN = 2,
    SNAP_OP_REMOVE = 3,
    SNAP_ITEMS_FIRST = 16,
    SNAP_WORDS_FIRST = 256
};

/** Writes bits into a payload and notes when they do not fit. */
typedef struct SnapWriter {
    uint8_t *data;
    size_t capacity; /* in bits */
    size_t at;
    bool overflow;
} SnapWriter;

/** Reads bits from a payload and notes when it ends too soon. */
typedef struct SnapReader {
    const uint8_t *data;
    size_t size; /* in bits */
    size_t at;
    bool truncated;
} SnapReader;

/** One entity of a snapshot and the place of its words. */
typedef struct SnapItem {
    MoTechEntityRef ref;
    uint32_t first;
} SnapItem;

/** The entities of one snapshot. Each side decides what the words of an entity hold. */
typedef struct SnapView {
    SnapItem *items;
    uint32_t *words;
    uint32_t count;
    uint32_t item_capacity;
    uint32_t word_count;
    uint32_t word_capacity;
} SnapView;

/** The mask of the lowest `bits` bits, for 1 to 32. */
static inline uint32_t snap_mask(uint32_t bits) {
    return bits >= SNAP_WORD_BITS ? UINT32_MAX : (1U << bits) - 1U;
}

/** Appends the lowest `bits` bits of a value, or only marks the overflow. */
static inline void snap_put(SnapWriter *writer, uint32_t value, uint32_t bits) {
    if (writer->overflow || bits > writer->capacity - writer->at) {
        writer->overflow = true;
        return;
    }
    for (uint32_t i = 0; i < bits; i++) {
        size_t byte = writer->at / SNAP_BYTE_BITS;
        uint32_t shift = (uint32_t)(writer->at % SNAP_BYTE_BITS);
        if (shift == 0) {
            writer->data[byte] = 0;
        }
        writer->data[byte] |= (uint8_t)(((value >> i) & 1U) << shift);
        writer->at++;
    }
}

/** Takes the next `bits` bits, or returns 0 and marks the payload as cut short. */
static inline uint32_t snap_get(SnapReader *reader, uint32_t bits) {
    if (reader->truncated || bits > reader->size - reader->at) {
        reader->truncated = true;
        return 0;
    }
    uint32_t value = 0;
    for (uint32_t i = 0; i < bits; i++) {
        uint32_t byte = reader->data[reader->at / SNAP_BYTE_BITS];
        value |= ((byte >> (reader->at % SNAP_BYTE_BITS)) & 1U) << i;
        reader->at++;
    }
    return value;
}

/** Makes room for one more entity with `words` words. */
static inline bool snap_view_reserve(SnapView *view, uint32_t words) {
    if (view->count == view->item_capacity) {
        uint32_t capacity = view->item_capacity ? view->item_capacity * 2 : SNAP_ITEMS_FIRST;
        SnapItem *items = realloc(view->items, capacity * sizeof(*items));
        if (items == nullptr) {
            return false;
        }
        view->items = items;
        view->item_capacity = capacity;
    }
    uint32_t capacity = view->word_capacity ? view->word_capacity : SNAP_WORDS_FIRST;
    while (capacity - view->word_count < words) {
        capacity *= 2;
    }
    if (capacity != view->word_capacity) {
        uint32_t *grown = realloc(view->words, capacity * sizeof(*grown));
        if (grown == nullptr) {
            return false;
        }
        view->words = grown;
        view->word_capacity = capacity;
    }
    return true;
}

/** Appends an entity and returns its zeroed words, valid until the next append, or nullptr. */
static inline uint32_t *snap_view_add(SnapView *view, MoTechEntityRef ref, uint32_t words) {
    if (!snap_view_reserve(view, words)) {
        return nullptr;
    }
    uint32_t *out = view->words + view->word_count;
    memset(out, 0, words * sizeof(*out));
    view->items[view->count] = (SnapItem){ref, view->word_count};
    view->count++;
    view->word_count += words;
    return out;
}

/** Empties a view and keeps its memory. */
static inline void snap_view_clear(SnapView *view) {
    view->count = 0;
    view->word_count = 0;
}

/** Frees the memory of a view. */
static inline void snap_view_free(SnapView *view) {
    free(view->items);
    free(view->words);
    *view = (SnapView){0};
}

/** Walks a view that rises by id: returns the entity `id` at the cursor and passes it. */
static inline const SnapItem *snap_view_take(const SnapView *view, uint32_t *cursor, uint32_t id) {
    if (view == nullptr || *cursor >= view->count || view->items[*cursor].ref.id != id) {
        return nullptr;
    }
    return &view->items[(*cursor)++];
}

#endif

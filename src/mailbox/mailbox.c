#include "motech/mailbox.h"

#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static_assert(ATOMIC_LLONG_LOCK_FREE == 2, "the mailbox needs lock free 64 bit atomics");

/**
 * Copies kept by one mailbox. A reader retries only when the writer laps all the others while it
 * copies one.
 */
static constexpr size_t SLOTS = 4;

/** Words of the largest value. */
static constexpr size_t WORDS_MAX = MOTECH_MAILBOX_MAX_BYTES / sizeof(uint64_t);

/** One copy with the sequence that is odd while it is written. */
typedef struct Slot {
    _Atomic uint64_t sequence;
    _Atomic uint64_t words[WORDS_MAX];
} Slot;

/** One writer and any number of readers. latest counts the publications. */
struct MoTechMailbox {
    _Atomic uint64_t latest;
    size_t words;
    Slot slots[SLOTS];
};

/** True when a value of the size is that of the mailbox. */
static bool sized(const MoTechMailbox *box, size_t bytes) {
    return bytes == box->words * sizeof(uint64_t);
}

/** Publishes one copy. Every word is stored with release, so no fence is needed. */
static void write_slot(MoTechMailbox *box, const void *value) {
    uint64_t words[WORDS_MAX];
    memcpy(words, value, box->words * sizeof(uint64_t));
    const uint64_t count = atomic_load_explicit(&box->latest, memory_order_relaxed) + 1U;
    Slot *slot = &box->slots[count % SLOTS];
    atomic_store_explicit(&slot->sequence, count * 2U - 1U, memory_order_relaxed);
    for (size_t i = 0; i < box->words; i++) {
        atomic_store_explicit(&slot->words[i], words[i], memory_order_release);
    }
    atomic_store_explicit(&slot->sequence, count * 2U, memory_order_release);
    atomic_store_explicit(&box->latest, count, memory_order_release);
}

MoTechMailbox *motech_mailbox_create(const void *initial, size_t bytes) {
    const bool fits = bytes > 0 && bytes <= MOTECH_MAILBOX_MAX_BYTES;
    if (initial == nullptr || !fits || bytes % sizeof(uint64_t) != 0) {
        return nullptr;
    }
    MoTechMailbox *box = calloc(1, sizeof(MoTechMailbox));
    if (box != nullptr) {
        box->words = bytes / sizeof(uint64_t);
        write_slot(box, initial);
    }
    return box;
}

void motech_mailbox_destroy(MoTechMailbox *box) {
    free(box);
}

int motech_mailbox_publish(MoTechMailbox *box, const void *value, size_t bytes) {
    if (box == nullptr || value == nullptr || !sized(box, bytes)) {
        return MOTECH_ERR_INVALID;
    }
    write_slot(box, value);
    return MOTECH_OK;
}

int motech_mailbox_read(const MoTechMailbox *box, void *out, size_t bytes) {
    if (box == nullptr || out == nullptr || !sized(box, bytes)) {
        return MOTECH_ERR_INVALID;
    }
    uint64_t words[WORDS_MAX] = {0};
    bool whole = false;
    while (!whole) {
        const uint64_t count = atomic_load_explicit(&box->latest, memory_order_acquire);
        const Slot *slot = &box->slots[count % SLOTS];
        const uint64_t before = atomic_load_explicit(&slot->sequence, memory_order_acquire);
        for (size_t i = 0; i < box->words; i++) {
            words[i] = atomic_load_explicit(&slot->words[i], memory_order_acquire);
        }
        const uint64_t after = atomic_load_explicit(&slot->sequence, memory_order_relaxed);
        whole = before == count * 2U && after == before;
    }
    memcpy(out, words, bytes);
    return MOTECH_OK;
}

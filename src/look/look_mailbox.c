#include "motech/look_mailbox.h"

#include <stdatomic.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

static_assert(ATOMIC_LLONG_LOCK_FREE == 2, "the mailbox needs lock free 64 bit atomics");
static_assert(sizeof(MoTechLook) % sizeof(uint64_t) == 0, "a look is whole 64 bit words");

/**
 * Snapshots kept by one channel. A reader retries only when the writer laps all the others while
 * it copies one.
 */
static constexpr size_t SLOTS = 4;

/** Words of one snapshot. */
static constexpr size_t WORDS = sizeof(MoTechLook) / sizeof(uint64_t);

/** One snapshot with the sequence that is odd while it is written. */
typedef struct Slot {
    _Atomic uint64_t sequence;
    _Atomic uint64_t words[WORDS];
} Slot;

/** One writer and any number of readers. latest counts the publications. */
typedef struct Channel {
    _Atomic uint64_t latest;
    Slot slots[SLOTS];
} Channel;

/** The two directions: the look to the readers and the resets to the input thread. */
struct MoTechLookMailbox {
    Channel live;
    Channel resets;
    uint64_t accepted; /* input thread only */
    uint64_t posted;   /* simulation thread only */
};

/** Publishes one snapshot. Every word is stored with release, so no fence is needed. */
static void channel_write(Channel *channel, const MoTechLook *look) {
    uint64_t words[WORDS];
    memcpy(words, look, sizeof words);
    const uint64_t count = atomic_load_explicit(&channel->latest, memory_order_relaxed) + 1U;
    Slot *slot = &channel->slots[count % SLOTS];
    atomic_store_explicit(&slot->sequence, count * 2U - 1U, memory_order_relaxed);
    for (size_t i = 0; i < WORDS; i++) {
        atomic_store_explicit(&slot->words[i], words[i], memory_order_release);
    }
    atomic_store_explicit(&slot->sequence, count * 2U, memory_order_release);
    atomic_store_explicit(&channel->latest, count, memory_order_release);
}

/** Copies the newest whole snapshot of a channel. */
static MoTechLook channel_read(const Channel *channel) {
    uint64_t words[WORDS];
    bool whole = false;
    while (!whole) {
        const uint64_t count = atomic_load_explicit(&channel->latest, memory_order_acquire);
        const Slot *slot = &channel->slots[count % SLOTS];
        const uint64_t before = atomic_load_explicit(&slot->sequence, memory_order_acquire);
        for (size_t i = 0; i < WORDS; i++) {
            words[i] = atomic_load_explicit(&slot->words[i], memory_order_acquire);
        }
        const uint64_t after = atomic_load_explicit(&slot->sequence, memory_order_relaxed);
        whole = before == count * 2U && after == before;
    }
    MoTechLook look;
    memcpy(&look, words, sizeof look);
    return look;
}

MoTechLookMailbox *motech_look_mailbox_create(void) {
    return calloc(1, sizeof(MoTechLookMailbox));
}

void motech_look_mailbox_destroy(MoTechLookMailbox *box) {
    free(box);
}

int motech_look_mailbox_accept(MoTechLookMailbox *box, MoTechLook *look, bool *reset) {
    if (!box || !look || !reset) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechLook posted = channel_read(&box->resets);
    *reset = posted.generation != box->accepted;
    if (*reset) {
        box->accepted = posted.generation;
        *look = posted;
    }
    return MOTECH_OK;
}

int motech_look_mailbox_publish(MoTechLookMailbox *box, const MoTechLook *look) {
    if (!box || !look || look->generation != box->accepted) {
        return MOTECH_ERR_INVALID;
    }
    channel_write(&box->live, look);
    return MOTECH_OK;
}

int motech_look_mailbox_reset(MoTechLookMailbox *box, const MoTechLookTune *tune,
                              MoTechLookAngles angles) {
    if (!box) {
        return MOTECH_ERR_INVALID;
    }
    MoTechLook look = {.generation = box->posted};
    const int status = motech_look_reset(&look, tune, angles);
    if (status != MOTECH_OK) {
        return status;
    }
    box->posted = look.generation;
    channel_write(&box->resets, &look);
    return MOTECH_OK;
}

int motech_look_mailbox_read(const MoTechLookMailbox *box, MoTechLook *out) {
    if (!box || !out) {
        return MOTECH_ERR_INVALID;
    }
    /* live first: a reset posted before the live snapshot is then seen too */
    const MoTechLook live = channel_read(&box->live);
    const MoTechLook posted = channel_read(&box->resets);
    *out = posted.generation > live.generation ? posted : live;
    return MOTECH_OK;
}

#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "snapshot_bits.h"

/**
 * @module The client side of snapshots: decoding, history and the entities at a view time. A
 * snapshot with an unknown baseline MUST NOT be acknowledged.
 */

/**
 * One decoded snapshot. The words of an entity are its field codes, which later deltas build on,
 * followed by its state record, which the title reads.
 */
typedef struct Received {
    uint32_t sequence; /* 0 for none */
    uint64_t tick;
    uint64_t owners;
    SnapView view;
    unsigned char *owner_states; /* one state per participant id */
} Received;

/** The fixed part of a payload. */
typedef struct WireHead {
    uint32_t kind;
    uint32_t sequence;
    uint32_t baseline;
    uint32_t tick;
    uint32_t log_newest;
    int32_t command_margin;
    uint32_t owner_count;
} WireHead;

/** The history of decoded snapshots and the work space of one decode. */
struct MoTechSnapshotReceiver {
    const MoTechReplicationOps *ops;
    uint32_t state_bytes;
    uint32_t newest;
    uint32_t ack_bits;
    uint64_t newest_tick;
    uint64_t anchor; /* a tick near the first snapshot */
    Received slots[MOTECH_SESSION_SNAPSHOT_HISTORY];
    Received scratch; /* built here, so a refused payload changes nothing */
    SnapView changes; /* field codes of the changed entities, in arrival order */
    uint8_t change[MOTECH_ENTITY_MAX];
    uint16_t change_at[MOTECH_ENTITY_MAX];
    unsigned char *owner_block;
};

MoTechSnapshotReceiver *motech_snapshot_receiver_create(const MoTechReplicationOps *ops,
                                                        const MoTechSimOps *sim) {
    bool absent = ops == nullptr || sim == nullptr || sim->participant_state_bytes < 1;
    if (absent || sim->participant_state_bytes > MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES) {
        return nullptr;
    }
    MoTechSnapshotReceiver *receiver = calloc(1, sizeof(*receiver));
    if (receiver == nullptr) {
        return nullptr;
    }
    receiver->ops = ops;
    receiver->state_bytes = sim->participant_state_bytes;
    size_t stride = (size_t)MOTECH_PARTICIPANT_MAX * receiver->state_bytes;
    receiver->owner_block = calloc(MOTECH_SESSION_SNAPSHOT_HISTORY + 1, stride);
    if (receiver->owner_block == nullptr) {
        free(receiver);
        return nullptr;
    }
    for (uint32_t i = 0; i < MOTECH_SESSION_SNAPSHOT_HISTORY; i++) {
        receiver->slots[i].owner_states = receiver->owner_block + i * stride;
    }
    receiver->scratch.owner_states =
        receiver->owner_block + MOTECH_SESSION_SNAPSHOT_HISTORY * stride;
    return receiver;
}

void motech_snapshot_receiver_destroy(MoTechSnapshotReceiver *receiver) {
    if (receiver == nullptr) {
        return;
    }
    for (uint32_t i = 0; i < MOTECH_SESSION_SNAPSHOT_HISTORY; i++) {
        snap_view_free(&receiver->slots[i].view);
    }
    snap_view_free(&receiver->scratch.view);
    snap_view_free(&receiver->changes);
    free(receiver->owner_block);
    free(receiver);
}

/** Reads the fixed part and checks every value against its range. */
static int read_header(const MoTechSnapshotReceiver *receiver, SnapReader *reader, WireHead *head) {
    head->kind = snap_get(reader, SNAP_BYTE_BITS);
    head->sequence = snap_get(reader, SNAP_WORD_BITS);
    head->baseline = snap_get(reader, SNAP_WORD_BITS);
    head->tick = snap_get(reader, SNAP_WORD_BITS);
    head->log_newest = snap_get(reader, SNAP_WORD_BITS);
    head->command_margin = (int16_t)snap_get(reader, SNAP_MARGIN_BITS);
    head->owner_count = snap_get(reader, SNAP_BYTE_BITS);
    bool stale = head->sequence == 0;
    if (!stale) {
        stale = receiver->newest != 0 && !motech_sequence_newer(head->sequence, receiver->newest);
    }
    bool unreadable = reader->truncated || head->kind != MOTECH_WIRE_SNAPSHOT || stale;
    if (unreadable || head->owner_count > MOTECH_PARTICIPANT_MAX) {
        return MOTECH_ERR_FORMAT;
    }
    bool out_of_window = head->baseline >= head->sequence ||
                         head->sequence - head->baseline >= MOTECH_SESSION_SNAPSHOT_HISTORY;
    if (head->baseline != 0 && out_of_window) {
        return MOTECH_ERR_FORMAT;
    }
    return MOTECH_OK;
}

/** Reads the runs of one XORed state into `out`, which the caller zeroed. */
static int read_runs(SnapReader *reader, unsigned char *out, uint32_t size) {
    uint32_t at = 0;
    while (at < size) {
        uint32_t zeros = snap_get(reader, SNAP_BYTE_BITS);
        uint32_t literals = snap_get(reader, SNAP_BYTE_BITS);
        if (reader->truncated || zeros + literals == 0 || zeros + literals > size - at) {
            return MOTECH_ERR_FORMAT;
        }
        at += zeros;
        for (uint32_t i = 0; i < literals; i++) {
            out[at + i] = (unsigned char)snap_get(reader, SNAP_BYTE_BITS);
        }
        at += literals;
    }
    return reader->truncated ? MOTECH_ERR_FORMAT : MOTECH_OK;
}

/** Reads the owner states, in rising id order, and undoes the XOR with the baseline. */
static int read_owners(MoTechSnapshotReceiver *receiver, SnapReader *reader, uint32_t count,
                       const Received *baseline) {
    uint32_t size = receiver->state_bytes;
    uint32_t lowest = 0;
    receiver->scratch.owners = 0;
    for (uint32_t k = 0; k < count; k++) {
        uint32_t id = snap_get(reader, SNAP_BYTE_BITS);
        if (reader->truncated || id < lowest || id >= MOTECH_PARTICIPANT_MAX) {
            return MOTECH_ERR_FORMAT;
        }
        lowest = id + 1;
        unsigned char *state = receiver->scratch.owner_states + (size_t)id * size;
        memset(state, 0, size);
        int status = read_runs(reader, state, size);
        if (status != MOTECH_OK) {
            return status;
        }
        if (baseline != nullptr && ((baseline->owners >> id) & 1U) != 0) {
            for (uint32_t i = 0; i < size; i++) {
                state[i] ^= baseline->owner_states[(size_t)id * size + i];
            }
        }
        receiver->scratch.owners |= (uint64_t)1 << id;
    }
    return MOTECH_OK;
}

/** Keeps the field codes of a spawned or updated entity until the merge. */
static int read_fields(MoTechSnapshotReceiver *receiver, SnapReader *reader, MoTechEntityRef ref,
                       const uint32_t *previous) {
    const MoTechEntityClass *entry = &receiver->ops->classes[ref.entity_class];
    uint32_t at = receiver->changes.count;
    uint32_t *codes = snap_view_add(&receiver->changes, ref, entry->field_count);
    if (codes == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    for (uint32_t f = 0; f < entry->field_count; f++) {
        if (previous != nullptr && snap_get(reader, 1) == 0) {
            codes[f] = previous[f];
            continue;
        }
        codes[f] = snap_get(reader, entry->fields[f].bits);
    }
    receiver->change_at[ref.id] = (uint16_t)at;
    return MOTECH_OK;
}

/** Finds an entity of a view by its id. */
static const SnapItem *find_item(const SnapView *view, uint32_t id) {
    if (view == nullptr) {
        return nullptr;
    }
    uint32_t low = 0;
    uint32_t high = view->count;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        if (view->items[middle].ref.id < id) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low < view->count && view->items[low].ref.id == id ? &view->items[low] : nullptr;
}

/** Reads one change after its operation bits. */
static int read_change(MoTechSnapshotReceiver *receiver, SnapReader *reader, uint32_t op,
                       const SnapView *baseline) {
    uint32_t id = snap_get(reader, SNAP_ID_BITS);
    if (reader->truncated || receiver->change[id] != SNAP_OP_END) {
        return MOTECH_ERR_FORMAT;
    }
    receiver->change[id] = (uint8_t)op;
    if (op == SNAP_OP_SPAWN) {
        MoTechEntityRef ref = {.id = (uint16_t)id};
        ref.generation = (uint8_t)snap_get(reader, SNAP_GENERATION_BITS);
        ref.entity_class = (uint8_t)snap_get(reader, SNAP_CLASS_BITS);
        if (ref.entity_class >= receiver->ops->class_count) {
            return MOTECH_ERR_FORMAT;
        }
        return read_fields(receiver, reader, ref, nullptr);
    }
    const SnapItem *known = find_item(baseline, id);
    if (baseline == nullptr || known == nullptr) {
        return MOTECH_ERR_FORMAT;
    }
    if (op == SNAP_OP_REMOVE) {
        return MOTECH_OK;
    }
    return read_fields(receiver, reader, known->ref, baseline->words + known->first);
}

/** Reads the entity stream and refuses anything after its end. */
static int read_stream(MoTechSnapshotReceiver *receiver, SnapReader *reader,
                       const SnapView *baseline) {
    snap_view_clear(&receiver->changes);
    memset(receiver->change, SNAP_OP_END, sizeof(receiver->change));
    uint32_t op = snap_get(reader, SNAP_OP_BITS);
    while (!reader->truncated && op != SNAP_OP_END) {
        int status = read_change(receiver, reader, op, baseline);
        if (status != MOTECH_OK) {
            return status;
        }
        op = snap_get(reader, SNAP_OP_BITS);
    }
    if (reader->truncated || reader->size - reader->at >= SNAP_BYTE_BITS) {
        return MOTECH_ERR_FORMAT;
    }
    uint32_t padding = (uint32_t)(reader->size - reader->at);
    return padding != 0 && snap_get(reader, padding) != 0 ? MOTECH_ERR_FORMAT : MOTECH_OK;
}

/** Turns a wire code back into the 4 byte value of a state record. */
static uint32_t field_value(const MoTechFieldDef *field, uint32_t code) {
    uint32_t mask = snap_mask(field->bits);
    if (field->kind == MOTECH_FIELD_SINT && code > (mask >> 1)) {
        return code | ~mask;
    }
    if (field->kind == MOTECH_FIELD_TURN) {
        return code << (SNAP_WORD_BITS - field->bits);
    }
    if (field->kind != MOTECH_FIELD_RANGE) {
        return code;
    }
    double span = (double)field->max - (double)field->min;
    float value = (float)((double)field->min + span * code / mask);
    uint32_t raw = 0;
    memcpy(&raw, &value, sizeof(raw));
    return raw;
}

/** The words of one entity of a class: its field codes and its state record. */
static uint32_t entity_words(const MoTechEntityClass *entry) {
    return (uint32_t)(entry->field_count + entry->state_bytes / SNAP_WORD_BYTES);
}

/** Appends a changed entity with its codes and its rebuilt state record. */
static int add_changed(MoTechSnapshotReceiver *receiver, uint32_t id) {
    const SnapItem *item = &receiver->changes.items[receiver->change_at[id]];
    const MoTechEntityClass *entry = &receiver->ops->classes[item->ref.entity_class];
    uint32_t *out = snap_view_add(&receiver->scratch.view, item->ref, entity_words(entry));
    if (out == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    const uint32_t *codes = receiver->changes.words + item->first;
    memcpy(out, codes, entry->field_count * sizeof(*out));
    uint32_t *state = out + entry->field_count;
    for (uint32_t f = 0; f < entry->field_count; f++) {
        const MoTechFieldDef *field = &entry->fields[f];
        state[field->offset / SNAP_WORD_BYTES] = field_value(field, codes[f]);
    }
    return MOTECH_OK;
}

/** Appends an entity that the payload left out, with the value of the baseline. */
static int add_unchanged(MoTechSnapshotReceiver *receiver, const SnapView *baseline,
                         const SnapItem *item) {
    uint32_t words = entity_words(&receiver->ops->classes[item->ref.entity_class]);
    uint32_t *out = snap_view_add(&receiver->scratch.view, item->ref, words);
    if (out == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    memcpy(out, baseline->words + item->first, words * sizeof(*out));
    return MOTECH_OK;
}

/** Builds the entities of the new snapshot in rising id order. */
static int merge(MoTechSnapshotReceiver *receiver, const SnapView *baseline) {
    uint32_t old = 0;
    snap_view_clear(&receiver->scratch.view);
    for (uint32_t id = 0; id < MOTECH_ENTITY_MAX; id++) {
        const SnapItem *previous = snap_view_take(baseline, &old, id);
        uint32_t op = receiver->change[id];
        int status = MOTECH_OK;
        if (op == SNAP_OP_SPAWN || op == SNAP_OP_UPDATE) {
            status = add_changed(receiver, id);
        } else if (op == SNAP_OP_END && previous != nullptr) {
            status = add_unchanged(receiver, baseline, previous);
        }
        if (status != MOTECH_OK) {
            return status;
        }
    }
    return MOTECH_OK;
}

/** Moves the built snapshot into the history and notes its arrival. */
static void commit(MoTechSnapshotReceiver *receiver, uint32_t sequence, uint64_t tick) {
    uint32_t step = sequence - receiver->newest;
    if (receiver->newest == 0 || step > SNAP_WORD_BITS) {
        receiver->ack_bits = 0;
    } else {
        uint64_t seen = ((uint64_t)receiver->ack_bits << 1) | 1U;
        receiver->ack_bits = (uint32_t)(seen << (step - 1));
    }
    Received *slot = &receiver->slots[sequence % MOTECH_SESSION_SNAPSHOT_HISTORY];
    Received evicted = *slot;
    receiver->scratch.sequence = sequence;
    receiver->scratch.tick = tick;
    *slot = receiver->scratch;
    receiver->scratch = evicted;
    receiver->newest = sequence;
    receiver->newest_tick = tick;
}

void motech_snapshot_anchor(MoTechSnapshotReceiver *receiver, uint64_t tick) {
    if (receiver != nullptr) {
        receiver->anchor = tick;
    }
}

/** Finds the snapshot that a payload builds on, or null for one that stands alone. */
static int find_baseline(const MoTechSnapshotReceiver *receiver, uint32_t sequence,
                         const Received **out) {
    *out = nullptr;
    if (sequence == 0) {
        return MOTECH_OK;
    }
    const Received *slot = &receiver->slots[sequence % MOTECH_SESSION_SNAPSHOT_HISTORY];
    if (slot->sequence != sequence) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *out = slot;
    return MOTECH_OK;
}

/** Builds the new snapshot in the work space from the owners and entities of a payload. */
static int build_scratch(MoTechSnapshotReceiver *receiver, SnapReader *reader, uint32_t owner_count,
                         const Received *baseline) {
    const SnapView *base_view = baseline ? &baseline->view : nullptr;
    int status = read_owners(receiver, reader, owner_count, baseline);
    if (status == MOTECH_OK) {
        status = read_stream(receiver, reader, base_view);
    }
    if (status == MOTECH_OK) {
        status = merge(receiver, base_view);
    }
    return status;
}

int motech_snapshot_decode(MoTechSnapshotReceiver *receiver, const void *data, size_t size,
                           MoTechSnapshotHead *out) {
    if (receiver == nullptr || data == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    SnapReader reader = {.data = data, .size = size * SNAP_BYTE_BITS};
    WireHead wire = {0};
    int status = read_header(receiver, &reader, &wire);
    if (status != MOTECH_OK) {
        return status;
    }
    const Received *baseline = nullptr;
    status = find_baseline(receiver, wire.baseline, &baseline);
    if (status != MOTECH_OK) {
        return status;
    }
    bool first = receiver->newest == 0;
    uint64_t tick = motech_tick_expand(first ? receiver->anchor : receiver->newest_tick, wire.tick);
    if (!first && tick < receiver->newest_tick) {
        return MOTECH_ERR_FORMAT;
    }
    status = build_scratch(receiver, &reader, wire.owner_count, baseline);
    if (status != MOTECH_OK) {
        return status;
    }
    commit(receiver, wire.sequence, tick);
    *out = (MoTechSnapshotHead){.tick = tick,
                                .sequence = wire.sequence,
                                .log_newest = wire.log_newest,
                                .command_margin = wire.command_margin,
                                .ack_bits = receiver->ack_bits};
    return MOTECH_OK;
}

int motech_snapshot_owner(const MoTechSnapshotReceiver *receiver, MoTechParticipantId participant,
                          uint64_t *tick, void *state) {
    if (receiver == nullptr || tick == nullptr || state == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const Received *newest = &receiver->slots[receiver->newest % MOTECH_SESSION_SNAPSHOT_HISTORY];
    if (receiver->newest == 0 || participant >= MOTECH_PARTICIPANT_MAX ||
        ((newest->owners >> participant) & 1U) == 0) {
        return MOTECH_ERR_NOT_FOUND;
    }
    memcpy(state, newest->owner_states + (size_t)participant * receiver->state_bytes,
           receiver->state_bytes);
    *tick = newest->tick;
    return MOTECH_OK;
}

/** Finds the snapshots on both sides of a tick. Without an earlier one both are the oldest. */
static void bracket(const MoTechSnapshotReceiver *receiver, uint64_t tick, const Received **older,
                    const Received **newer) {
    const Received *before = nullptr;
    const Received *after = nullptr;
    for (uint32_t i = 0; i < MOTECH_SESSION_SNAPSHOT_HISTORY; i++) {
        const Received *slot = &receiver->slots[i];
        if (slot->sequence == 0) {
            continue;
        }
        if (slot->tick <= tick) {
            if (before == nullptr || motech_sequence_newer(slot->sequence, before->sequence)) {
                before = slot;
            }
        } else if (after == nullptr || motech_sequence_newer(after->sequence, slot->sequence)) {
            after = slot;
        }
    }
    *older = before ? before : after;
    *newer = before && after ? after : *older;
}

/** The part of the way from one snapshot to the next at a time between them. */
static float blend_of(const Received *older, const Received *newer, const MoTechTickTime *time) {
    if (older == newer) {
        return 0.0F;
    }
    double into =
        (double)(time->tick - older->tick) + (double)time->fraction / (double)MOTECH_TICK_FRACTIONS;
    return (float)(into / (double)(newer->tick - older->tick));
}

/** Returns the state record of an entity of a snapshot. */
static const void *state_of(const MoTechSnapshotReceiver *receiver, const Received *snapshot,
                            const SnapItem *item) {
    uint32_t fields = receiver->ops->classes[item->ref.entity_class].field_count;
    return snapshot->view.words + item->first + fields;
}

int motech_snapshot_entities(const MoTechSnapshotReceiver *receiver, const MoTechTickTime *time,
                             MoTechEntityView *out, uint32_t capacity) {
    bool out_missing = out == nullptr && capacity > 0;
    bool untimed = receiver == nullptr || time == nullptr;
    if (untimed || time->fraction >= MOTECH_TICK_FRACTIONS || out_missing) {
        return MOTECH_ERR_INVALID;
    }
    if (receiver->newest == 0) {
        return 0;
    }
    const Received *older = nullptr;
    const Received *newer = nullptr;
    bracket(receiver, time->tick, &older, &newer);
    if (older->view.count > capacity) {
        return MOTECH_ERR_FULL;
    }
    float blend = blend_of(older, newer, time);
    for (uint32_t i = 0; i < older->view.count; i++) {
        const SnapItem *item = &older->view.items[i];
        const SnapItem *later = find_item(&newer->view, item->ref.id);
        bool same = later != nullptr && later->ref.generation == item->ref.generation &&
                    later->ref.entity_class == item->ref.entity_class;
        out[i] = (MoTechEntityView){
            .entity = item->ref, .blend = blend, .older = state_of(receiver, older, item)};
        out[i].newer = same ? state_of(receiver, newer, later) : out[i].older;
    }
    return (int)older->view.count;
}

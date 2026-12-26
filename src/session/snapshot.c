#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "snapshot_bits.h"

/**
 * @module The host side of snapshots: field codes, deltas against a received baseline and
 * priorities. The entity ids of a tick MUST rise.
 */

/** One snapshot as its peer rebuilds it. The words of an entity are its field codes. */
typedef struct SentSnapshot {
    uint32_t sequence; /* 0 for none */
    bool received;
    uint64_t owners;
    SnapView view;
    unsigned char *owner_states; /* one state per participant id */
} SentSnapshot;

/** What the sender remembers about one peer. */
typedef struct PeerRecord {
    uint32_t next_sequence;
    uint64_t priority[MOTECH_ENTITY_MAX];
    SentSnapshot sent[MOTECH_SESSION_SNAPSHOT_HISTORY];
    unsigned char *owner_block;
} PeerRecord;

/** One change that a snapshot could carry. */
typedef struct Candidate {
    uint64_t weight;
    uint16_t id;
    uint8_t op;
    const SnapItem *current;
    const SnapItem *baseline;
} Candidate;

/** The entity codes of the tick, the work lists of one encode and the record of each peer. */
struct MoTechSnapshotSender {
    const MoTechReplicationOps *ops;
    const MoTechSimOps *sim;
    uint32_t max_peers;
    uint64_t tick;
    SnapView current;
    MoTechEntityRef refs[MOTECH_ENTITY_MAX];
    Candidate candidates[MOTECH_ENTITY_MAX];
    uint8_t chosen[MOTECH_ENTITY_MAX];
    PeerRecord *peers;
};

/* Added before the cut to a whole step, so a value lands on the nearest one. */
static const double HALF_STEP = 0.5;

/** Allocates the owner states of one peer and splits them over its history. */
static bool peer_init(PeerRecord *peer, uint32_t state_bytes) {
    size_t stride = (size_t)MOTECH_PARTICIPANT_MAX * state_bytes;
    peer->owner_block = calloc(MOTECH_SESSION_SNAPSHOT_HISTORY, stride);
    if (peer->owner_block == nullptr) {
        return false;
    }
    for (uint32_t i = 0; i < MOTECH_SESSION_SNAPSHOT_HISTORY; i++) {
        peer->sent[i].owner_states = peer->owner_block + i * stride;
    }
    peer->next_sequence = 1;
    return true;
}

MoTechSnapshotSender *motech_snapshot_sender_create(const MoTechReplicationOps *ops,
                                                    const MoTechSimOps *sim, uint32_t max_peers) {
    bool absent = ops == nullptr || sim == nullptr || max_peers < 1;
    bool refused =
        absent || max_peers > MOTECH_SESSION_PEERS_MAX || sim->participant_state_bytes < 1;
    if (refused || sim->participant_state_bytes > MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES) {
        return nullptr;
    }
    MoTechSnapshotSender *sender = calloc(1, sizeof(*sender));
    if (sender == nullptr) {
        return nullptr;
    }
    sender->ops = ops;
    sender->sim = sim;
    sender->peers = calloc(max_peers, sizeof(*sender->peers));
    if (sender->peers == nullptr) {
        motech_snapshot_sender_destroy(sender);
        return nullptr;
    }
    sender->max_peers = max_peers;
    for (uint32_t i = 0; i < max_peers; i++) {
        if (!peer_init(&sender->peers[i], sim->participant_state_bytes)) {
            motech_snapshot_sender_destroy(sender);
            return nullptr;
        }
    }
    return sender;
}

void motech_snapshot_sender_destroy(MoTechSnapshotSender *sender) {
    if (sender == nullptr) {
        return;
    }
    for (uint32_t p = 0; p < sender->max_peers; p++) {
        for (uint32_t i = 0; i < MOTECH_SESSION_SNAPSHOT_HISTORY; i++) {
            snap_view_free(&sender->peers[p].sent[i].view);
        }
        free(sender->peers[p].owner_block);
    }
    free(sender->peers);
    snap_view_free(&sender->current);
    free(sender);
}

/** Turns a float inside its range into the nearest of the equal steps. */
static int range_code(const MoTechFieldDef *field, uint32_t raw, uint32_t *code) {
    float value = 0.0F;
    memcpy(&value, &raw, sizeof(value));
    if (!(value >= field->min && value <= field->max)) {
        return MOTECH_ERR_CONTRACT;
    }
    double part = ((double)value - (double)field->min) / ((double)field->max - (double)field->min);
    *code = (uint32_t)(part * snap_mask(field->bits) + HALF_STEP);
    return MOTECH_OK;
}

/** Turns one value of a state into its wire code and refuses one that the bits cannot hold. */
static int field_code(const MoTechFieldDef *field, uint32_t raw, uint32_t *code) {
    uint32_t mask = snap_mask(field->bits);
    if (field->kind == MOTECH_FIELD_RANGE) {
        return range_code(field, raw, code);
    }
    if (field->kind == MOTECH_FIELD_TURN) {
        *code = raw >> (SNAP_WORD_BITS - field->bits);
        return MOTECH_OK;
    }
    if (field->kind == MOTECH_FIELD_UINT && raw > mask) {
        return MOTECH_ERR_CONTRACT;
    }
    /* A signed value fits when adding half the span lands inside the span. */
    if (field->kind == MOTECH_FIELD_SINT && (uint32_t)(raw + (mask >> 1) + 1U) > mask) {
        return MOTECH_ERR_CONTRACT;
    }
    *code = raw & mask;
    return MOTECH_OK;
}

/** Reads one live entity and appends its field codes to the current view. */
static int read_entity(MoTechSnapshotSender *sender, const MoTechEntityRef *ref) {
    uint32_t state[MOTECH_ENTITY_STATE_MAX_BYTES / SNAP_WORD_BYTES] = {0};
    const MoTechEntityClass *entry = &sender->ops->classes[ref->entity_class];
    int status = sender->ops->read(sender->ops->self, ref, state);
    if (status < 0) {
        return status;
    }
    uint32_t *codes = snap_view_add(&sender->current, *ref, entry->field_count);
    if (codes == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    for (uint32_t f = 0; f < entry->field_count; f++) {
        const MoTechFieldDef *field = &entry->fields[f];
        status = field_code(field, state[field->offset / SNAP_WORD_BYTES], &codes[f]);
        if (status != MOTECH_OK) {
            return status;
        }
    }
    return MOTECH_OK;
}

/** Appends every gathered entity after checking that ids rise and classes exist. */
static int read_entities(MoTechSnapshotSender *sender, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        const MoTechEntityRef *ref = &sender->refs[i];
        bool unordered = i > 0 && ref->id <= sender->refs[i - 1].id;
        if (ref->id >= MOTECH_ENTITY_MAX || ref->entity_class >= sender->ops->class_count ||
            unordered) {
            return MOTECH_ERR_CONTRACT;
        }
        int status = read_entity(sender, ref);
        if (status != MOTECH_OK) {
            return status;
        }
    }
    return MOTECH_OK;
}

int motech_snapshot_begin(MoTechSnapshotSender *sender, uint64_t tick) {
    if (sender == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    sender->tick = tick;
    snap_view_clear(&sender->current);
    int count = sender->ops->gather(sender->ops->self, sender->refs, MOTECH_ENTITY_MAX);
    if (count < 0) {
        return count;
    }
    int status = (uint32_t)count > MOTECH_ENTITY_MAX ? MOTECH_ERR_CONTRACT
                                                     : read_entities(sender, (uint32_t)count);
    if (status != MOTECH_OK) {
        snap_view_clear(&sender->current);
    }
    return status;
}

/** Returns the record of a peer slot, or nullptr when the slot is out of range. */
static PeerRecord *peer_record(const MoTechSnapshotSender *sender, uint32_t peer) {
    if (sender == nullptr || peer < 1 || peer > sender->max_peers) {
        return nullptr;
    }
    return &sender->peers[peer - 1];
}

/** Marks one sequence as received when the history still holds it. */
static void mark_received(PeerRecord *peer, uint32_t sequence) {
    SentSnapshot *slot = &peer->sent[sequence % MOTECH_SESSION_SNAPSHOT_HISTORY];
    if (sequence != 0 && slot->sequence == sequence) {
        slot->received = true;
    }
}

void motech_snapshot_ack(MoTechSnapshotSender *sender, uint32_t peer, uint32_t ack,
                         uint32_t ack_bits) {
    PeerRecord *record = peer_record(sender, peer);
    if (record == nullptr || ack == 0) {
        return;
    }
    mark_received(record, ack);
    for (uint32_t n = 0; n < SNAP_WORD_BITS && n + 1 < ack; n++) {
        if ((ack_bits >> n) & 1U) {
            mark_received(record, ack - 1 - n);
        }
    }
}

void motech_snapshot_forget(MoTechSnapshotSender *sender, uint32_t peer) {
    PeerRecord *record = peer_record(sender, peer);
    if (record == nullptr) {
        return;
    }
    for (uint32_t i = 0; i < MOTECH_SESSION_SNAPSHOT_HISTORY; i++) {
        record->sent[i].sequence = 0;
        record->sent[i].received = false;
    }
    memset(record->priority, 0, sizeof(record->priority));
    record->next_sequence = 1;
}

/** Finds the newest received snapshot that the client still holds when `sequence` arrives. */
static const SentSnapshot *pick_baseline(const PeerRecord *peer, uint32_t sequence) {
    for (uint32_t back = 1; back < MOTECH_SESSION_SNAPSHOT_HISTORY && back < sequence; back++) {
        uint32_t wanted = sequence - back;
        const SentSnapshot *slot = &peer->sent[wanted % MOTECH_SESSION_SNAPSHOT_HISTORY];
        if (slot->sequence == wanted && slot->received) {
            return slot;
        }
    }
    return nullptr;
}

/** Counts the participants of a mask. */
static uint32_t mask_count(uint64_t mask) {
    uint32_t count = 0;
    for (; mask != 0; mask &= mask - 1) {
        count++;
    }
    return count;
}

/** Writes the fixed part before the owners. */
static void write_header(SnapWriter *writer, const MoTechSnapshotTarget *target, uint32_t sequence,
                         uint32_t baseline, uint64_t tick) {
    int32_t margin = target->command_margin;
    margin = margin < INT16_MIN ? INT16_MIN : margin;
    margin = margin > INT16_MAX ? INT16_MAX : margin;
    snap_put(writer, MOTECH_WIRE_SNAPSHOT, SNAP_BYTE_BITS);
    snap_put(writer, sequence, SNAP_WORD_BITS);
    snap_put(writer, baseline, SNAP_WORD_BITS);
    snap_put(writer, (uint32_t)tick, SNAP_WORD_BITS);
    snap_put(writer, target->log_newest, SNAP_WORD_BITS);
    snap_put(writer, (uint32_t)margin, SNAP_MARGIN_BITS);
    snap_put(writer, mask_count(target->owners), SNAP_BYTE_BITS);
}

/** Writes a state XORed with its baseline as runs of zero bytes and literal bytes. */
static void write_runs(SnapWriter *writer, const unsigned char *delta, uint32_t size) {
    uint32_t at = 0;
    while (at < size) {
        uint32_t zeros = 0;
        while (at + zeros < size && zeros < SNAP_RUN_MAX && delta[at + zeros] == 0) {
            zeros++;
        }
        at += zeros;
        uint32_t literals = 0;
        while (at + literals < size && literals < SNAP_RUN_MAX && delta[at + literals] != 0) {
            literals++;
        }
        snap_put(writer, zeros, SNAP_BYTE_BITS);
        snap_put(writer, literals, SNAP_BYTE_BITS);
        for (uint32_t i = 0; i < literals; i++) {
            snap_put(writer, delta[at + i], SNAP_BYTE_BITS);
        }
        at += literals;
    }
}

/** Saves and writes the state of every participant of the peer, in rising id order. */
static int write_owners(const MoTechSnapshotSender *sender, uint64_t owners,
                        const SentSnapshot *baseline, SentSnapshot *slot, SnapWriter *writer) {
    uint32_t size = sender->sim->participant_state_bytes;
    for (uint32_t id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        if (((owners >> id) & 1U) == 0) {
            continue;
        }
        unsigned char *state = slot->owner_states + (size_t)id * size;
        memset(state, 0, size);
        int status =
            sender->sim->participant_save(sender->sim->self, (MoTechParticipantId)id, state);
        if (status < 0) {
            return status;
        }
        unsigned char delta[MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES];
        memcpy(delta, state, size);
        if (baseline != nullptr && ((baseline->owners >> id) & 1U) != 0) {
            for (uint32_t i = 0; i < size; i++) {
                delta[i] ^= baseline->owner_states[(size_t)id * size + i];
            }
        }
        snap_put(writer, id, SNAP_BYTE_BITS);
        write_runs(writer, delta, size);
    }
    return MOTECH_OK;
}

/** Rates an entity for every viewing participant and returns the highest result. */
static uint8_t rate_entity(const MoTechSnapshotSender *sender, const MoTechEntityRef *ref,
                           uint64_t viewers) {
    uint8_t best = 0;
    for (uint32_t id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        if ((viewers >> id) & 1U) {
            uint8_t rated = sender->ops->priority(sender->ops->self, ref, (MoTechParticipantId)id);
            best = rated > best ? rated : best;
        }
    }
    return best;
}

/** Decides which change, if any, brings the peer up to date for one entity id. */
static uint8_t change_of(const MoTechSnapshotSender *sender, const Candidate *entry,
                         const SnapView *baseline) {
    if (entry->current == nullptr) {
        return entry->baseline != nullptr ? SNAP_OP_REMOVE : SNAP_OP_END;
    }
    const MoTechEntityRef *now = &entry->current->ref;
    if (entry->baseline == nullptr || entry->baseline->ref.generation != now->generation ||
        entry->baseline->ref.entity_class != now->entity_class) {
        return SNAP_OP_SPAWN;
    }
    size_t bytes = sender->ops->classes[now->entity_class].field_count * sizeof(uint32_t);
    int differs = memcmp(sender->current.words + entry->current->first,
                         baseline->words + entry->baseline->first, bytes);
    return differs != 0 ? SNAP_OP_UPDATE : SNAP_OP_END;
}

/** Grows the priorities of one peer and lists the changes that it lacks. */
static uint32_t collect(MoTechSnapshotSender *sender, PeerRecord *peer, uint64_t viewers,
                        const SnapView *baseline) {
    uint32_t count = 0;
    uint32_t now = 0;
    uint32_t old = 0;
    for (uint32_t id = 0; id < MOTECH_ENTITY_MAX; id++) {
        Candidate entry = {.id = (uint16_t)id};
        entry.current = snap_view_take(&sender->current, &now, id);
        entry.baseline = snap_view_take(baseline, &old, id);
        uint8_t rated =
            entry.current ? rate_entity(sender, &entry.current->ref, viewers) : (uint8_t)0;
        if (rated == 0) {
            peer->priority[id] = 0;
            entry.current = nullptr;
        }
        peer->priority[id] += rated;
        entry.op = change_of(sender, &entry, baseline);
        if (entry.op != SNAP_OP_END) {
            entry.weight = entry.op == SNAP_OP_REMOVE ? UINT64_MAX : peer->priority[id];
            sender->candidates[count++] = entry;
        }
    }
    return count;
}

/** Orders changes by falling weight and then by rising id. */
static int by_weight(const void *a, const void *b) {
    const Candidate *left = a;
    const Candidate *right = b;
    if (left->weight != right->weight) {
        return left->weight > right->weight ? -1 : 1;
    }
    return left->id < right->id ? -1 : 1;
}

/** Writes the field codes of a change: all of them for a spawn, the changed ones for an update. */
static void write_fields(SnapWriter *writer, const MoTechEntityClass *entry, const uint32_t *codes,
                         const uint32_t *previous) {
    for (uint32_t f = 0; f < entry->field_count; f++) {
        if (previous != nullptr) {
            bool changed = codes[f] != previous[f];
            snap_put(writer, changed, 1);
            if (!changed) {
                continue;
            }
        }
        snap_put(writer, codes[f], entry->fields[f].bits);
    }
}

/** Writes one change of the entity stream. */
static void write_change(const MoTechSnapshotSender *sender, const Candidate *change,
                         const SnapView *baseline, SnapWriter *writer) {
    snap_put(writer, change->op, SNAP_OP_BITS);
    snap_put(writer, change->id, SNAP_ID_BITS);
    if (change->op == SNAP_OP_REMOVE) {
        return;
    }
    const MoTechEntityRef *ref = &change->current->ref;
    const uint32_t *previous = nullptr;
    if (change->op == SNAP_OP_SPAWN) {
        snap_put(writer, ref->generation, SNAP_GENERATION_BITS);
        snap_put(writer, ref->entity_class, SNAP_CLASS_BITS);
    } else {
        previous = baseline->words + change->baseline->first;
    }
    write_fields(writer, &sender->ops->classes[ref->entity_class],
                 sender->current.words + change->current->first, previous);
}

/** Writes changes by weight while they fit and notes which ones went out. */
static void write_entities(MoTechSnapshotSender *sender, PeerRecord *peer, const SnapView *baseline,
                           SnapWriter *writer, uint32_t count) {
    qsort(sender->candidates, count, sizeof(sender->candidates[0]), by_weight);
    memset(sender->chosen, SNAP_OP_END, sizeof(sender->chosen));
    size_t end = writer->capacity - SNAP_OP_BITS;
    for (uint32_t i = 0; i < count; i++) {
        const Candidate *change = &sender->candidates[i];
        SnapWriter trial = *writer;
        trial.capacity = end;
        write_change(sender, change, baseline, &trial);
        if (trial.overflow) {
            /* The next write starts inside the last kept byte, so clear what the trial set. */
            if (writer->at % SNAP_BYTE_BITS != 0) {
                writer->data[writer->at / SNAP_BYTE_BITS] &=
                    (uint8_t)snap_mask((uint32_t)(writer->at % SNAP_BYTE_BITS));
            }
            continue;
        }
        writer->at = trial.at;
        sender->chosen[change->id] = change->op;
        peer->priority[change->id] = 0;
    }
}

/** Copies one entity of a view into the snapshot that the peer will rebuild. */
static bool keep_item(const MoTechSnapshotSender *sender, SnapView *out, const SnapView *from,
                      const SnapItem *item) {
    uint32_t words = sender->ops->classes[item->ref.entity_class].field_count;
    uint32_t *codes = snap_view_add(out, item->ref, words);
    if (codes == nullptr) {
        return false;
    }
    memcpy(codes, from->words + item->first, words * sizeof(*codes));
    return true;
}

/** Stores the baseline with the written changes applied. An entity left out keeps its old value. */
static int store_view(const MoTechSnapshotSender *sender, const SnapView *baseline, SnapView *out) {
    uint32_t now = 0;
    uint32_t old = 0;
    snap_view_clear(out);
    for (uint32_t id = 0; id < MOTECH_ENTITY_MAX; id++) {
        const SnapItem *current = snap_view_take(&sender->current, &now, id);
        const SnapItem *previous = snap_view_take(baseline, &old, id);
        bool kept = true;
        if (sender->chosen[id] == SNAP_OP_END) {
            kept = previous == nullptr || keep_item(sender, out, baseline, previous);
        } else if (sender->chosen[id] != SNAP_OP_REMOVE) {
            kept = keep_item(sender, out, &sender->current, current);
        }
        if (!kept) {
            return MOTECH_ERR_NOMEM;
        }
    }
    return MOTECH_OK;
}

int motech_snapshot_encode(MoTechSnapshotSender *sender, const MoTechSnapshotTarget *target,
                           uint8_t *out, size_t capacity, size_t *size) {
    if (target == nullptr || out == nullptr || size == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    PeerRecord *peer = peer_record(sender, target->peer);
    if (peer == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    uint32_t sequence = peer->next_sequence;
    const SentSnapshot *baseline = pick_baseline(peer, sequence);
    const SnapView *base_view = baseline ? &baseline->view : nullptr;
    SentSnapshot *slot = &peer->sent[sequence % MOTECH_SESSION_SNAPSHOT_HISTORY];
    slot->sequence = 0;
    SnapWriter writer = {.data = out, .capacity = capacity * SNAP_BYTE_BITS};
    write_header(&writer, target, sequence, baseline ? baseline->sequence : 0, sender->tick);
    int status = write_owners(sender, target->owners, baseline, slot, &writer);
    if (status != MOTECH_OK) {
        return status;
    }
    if (writer.overflow || writer.capacity - writer.at < SNAP_OP_BITS) {
        return MOTECH_ERR_FULL;
    }
    uint32_t count = collect(sender, peer, target->owners, base_view);
    write_entities(sender, peer, base_view, &writer, count);
    snap_put(&writer, SNAP_OP_END, SNAP_OP_BITS);
    status = store_view(sender, base_view, &slot->view);
    if (status != MOTECH_OK) {
        return status;
    }
    slot->sequence = sequence;
    slot->received = false;
    slot->owners = target->owners;
    peer->next_sequence = sequence == UINT32_MAX ? 1 : sequence + 1;
    *size = (writer.at + SNAP_BYTE_BITS - 1) / SNAP_BYTE_BITS;
    return MOTECH_OK;
}

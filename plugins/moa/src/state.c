#include "internal.h"

#include <stdlib.h>
#include <string.h>

/*
 * A saved form is a header, one record for each instance in the order of the slots and one for each
 * repeating cue in the order of the list. The fields of an instance follow its record and fill up
 * to 8 bytes. MoA runs on little endian machines alone, so the numbers stand in memory order.
 */

constexpr uint32_t STATE_MAGIC = 0x4d54414du; /* "MATM" */
constexpr uint32_t STATE_FORMAT = 2;
constexpr size_t FIELD_ALIGN = 8;

/** The first bytes of a saved form. */
typedef struct StateHeader {
    uint32_t magic;
    uint32_t format;
    uint64_t next_serial;
    uint32_t count;
    uint32_t loop_count;
} StateHeader;

/** One instance, before its fields. */
typedef struct StateRecord {
    uint64_t entity;
    uint64_t serial;
    uint64_t unit; /* the digest of the module */
    uint32_t stopped;
    uint32_t field_bytes;
    char behavior[MOTECH_MOA_NAME_BYTES];
} StateRecord;

/** One repeating cue. */
typedef struct StateLoop {
    uint64_t entity;
    uint32_t value;
    uint32_t zero;
} StateLoop;

/** The bytes of the numbers of each, without the name. */
enum { HEADER_NUMBER_BYTES = 24, RECORD_NUMBER_BYTES = 32, LOOP_NUMBER_BYTES = 16 };

/* None has unset padding, or it would reach the saved bytes. */
static_assert(sizeof(StateHeader) == HEADER_NUMBER_BYTES);
static_assert(sizeof(StateRecord) == RECORD_NUMBER_BYTES + MOTECH_MOA_NAME_BYTES);
static_assert(sizeof(StateLoop) == LOOP_NUMBER_BYTES);

/** Takes the saved form piece by piece: a save copies it and a hash digests it. */
typedef struct StateWriter {
    uint8_t *out; /* null for a hash */
    size_t room;
    size_t used;
    uint64_t hash;
} StateWriter;

/** The bytes that fields take with their filling. */
static size_t filled(size_t size) {
    return (size + FIELD_ALIGN - 1) / FIELD_ALIGN * FIELD_ALIGN;
}

/** Writes one piece and its filling of zeros. False when the room ends. */
static bool put(StateWriter *writer, const void *bytes, size_t size) {
    static const uint8_t ZERO[FIELD_ALIGN] = {};
    const size_t whole = filled(size);
    if (writer->out == nullptr) {
        writer->hash = motech_state_mix(writer->hash, bytes, size);
        writer->hash = motech_state_mix(writer->hash, ZERO, whole - size);
        return true;
    }
    if (whole > writer->room - writer->used) {
        return false;
    }
    if (size > 0) {
        memcpy(writer->out + writer->used, bytes, size);
    }
    memset(writer->out + writer->used + size, 0, whole - size);
    writer->used += whole;
    return true;
}

/** Writes every instance and every repeating cue. */
static int write_all(const MoTechMoa *moa, StateWriter *writer) {
    if (moa->active) {
        return MOTECH_ERR_CONTRACT;
    }
    const StateHeader header = {.magic = STATE_MAGIC,
                                .format = STATE_FORMAT,
                                .next_serial = moa->next_serial,
                                .count = moa->count,
                                .loop_count = moa->loop_count};
    bool fits = put(writer, &header, sizeof header);
    for (uint32_t i = 0; fits && i < moa->count; i++) {
        const MoaSlot *slot = &moa->slots[i];
        size_t size = 0;
        const void *fields = moa_state(slot->instance, &size);
        StateRecord record = {.entity = slot->entity,
                              .serial = slot->serial,
                              .unit = slot->unit->digest,
                              .stopped = moa_instance_stopped(slot->instance) ? 1 : 0,
                              .field_bytes = (uint32_t)size};
        memcpy(record.behavior, slot->behavior, sizeof record.behavior);
        fits = put(writer, &record, sizeof record) && put(writer, fields, size);
    }
    for (uint32_t i = 0; fits && i < moa->loop_count; i++) {
        const StateLoop loop = {.entity = moa->loops[i].entity, .value = moa->loops[i].value};
        fits = put(writer, &loop, sizeof loop);
    }
    return fits ? MOTECH_OK : MOTECH_ERR_FULL;
}

/** Saves the whole state. */
static int save(void *self, void *bytes, size_t capacity, size_t *size) {
    StateWriter writer = {.out = bytes, .room = capacity};
    const int rc = write_all(self, &writer);
    if (rc == MOTECH_OK) {
        *size = writer.used;
    }
    return rc;
}

/** Digests the bytes that a save would write. */
static int hash(void *self, uint64_t *out) {
    StateWriter writer = {.hash = MOTECH_STATE_HASH_START};
    const int rc = write_all(self, &writer);
    if (rc == MOTECH_OK) {
        *out = writer.hash;
    }
    return rc;
}

/** A saved form that is read. */
typedef struct StateReader {
    const uint8_t *bytes;
    size_t size;
    size_t at;
} StateReader;

/** Copies the next piece. False past the end. */
static bool take(StateReader *reader, void *out, size_t size) {
    if (size > reader->size - reader->at) {
        return false;
    }
    memcpy(out, reader->bytes + reader->at, size);
    reader->at += size;
    return true;
}

/** Reads the next record and says where its fields stand. */
static bool take_record(StateReader *reader, StateRecord *record, const uint8_t **fields) {
    if (!take(reader, record, sizeof *record)) {
        return false;
    }
    const size_t whole = filled(record->field_bytes);
    if (whole > reader->size - reader->at) {
        return false;
    }
    *fields = reader->bytes + reader->at;
    reader->at += whole;
    return true;
}

/** Finds the loaded module with the digest. */
static const MoaUnit *unit_of(const MoTechMoa *moa, uint64_t digest) {
    const MoaUnit *unit = moa->units;
    while (unit != nullptr && unit->digest != digest) {
        unit = unit->next;
    }
    return unit;
}

/** Finds the living instance that a slot of a saved form names. */
static MoaInstance *living(const MoTechMoa *moa, const MoaSlot *want) {
    const uint32_t at = motech_moa_slot_after(moa, want->entity, want->serial - 1);
    if (at == moa->count) {
        return nullptr;
    }
    const MoaSlot *slot = &moa->slots[at];
    const bool place = slot->entity == want->entity && slot->serial == want->serial;
    const bool kind = slot->unit == want->unit && strcmp(slot->behavior, want->behavior) == 0;
    return place && kind ? slot->instance : nullptr;
}

/** True when a record comes after the last slot and names what can be attached. */
static bool record_fits(const StateHeader *header, const StateRecord *record, const MoaSlot *last) {
    const bool later = record->entity == last->entity && record->serial > last->serial;
    const bool ordered = record->entity > last->entity || later;
    const bool numbered = record->serial > 0 && record->serial < header->next_serial;
    const bool ended = memchr(record->behavior, 0, sizeof record->behavior) != nullptr;
    return ordered && numbered && ended;
}

/** Fills a slot from a record, with the living instance or a new one. */
static bool fill_slot(const MoTechMoa *moa, const StateRecord *record, MoaSlot *slot) {
    *slot = (MoaSlot){.entity = record->entity,
                      .serial = record->serial,
                      .started = true,
                      .unit = unit_of(moa, record->unit)};
    memcpy(slot->behavior, record->behavior, sizeof slot->behavior);
    if (slot->unit == nullptr || record->stopped > 1) {
        return false;
    }
    slot->instance = living(moa, slot);
    if (slot->instance == nullptr) {
        slot->instance = moa_attach(slot->unit->module, slot->behavior, slot->entity, nullptr);
    }
    return slot->instance != nullptr;
}

/** True when the fields of a record have the size of its behavior. */
static bool fields_fit(const StateRecord *record, const MoaSlot *slot) {
    size_t size = 0;
    (void)moa_state(slot->instance, &size);
    return size == record->field_bytes;
}

/** True when the rest of a saved form is its repeating cues, each once and in their order. */
static bool loops_fit(StateReader reader, uint32_t count) {
    StateLoop last = {};
    bool fits = reader.size - reader.at == (size_t)count * sizeof(StateLoop);
    for (uint32_t i = 0; fits && i < count; i++) {
        StateLoop loop = {};
        fits = take(&reader, &loop, sizeof loop) && loop.zero == 0 && loop.entity != 0;
        const bool later = loop.entity == last.entity && loop.value > last.value;
        const bool ordered = loop.entity > last.entity || later;
        fits = fits && ordered; /* the entity of a cue is never 0, so the first one passes */
        last = loop;
    }
    return fits;
}

/** Takes the repeating cues of a saved form that loops_fit passed. */
static void take_loops(MoTechMoa *moa, StateReader reader, uint32_t count) {
    moa->loop_count = 0;
    StateLoop loop = {};
    while (moa->loop_count < count && take(&reader, &loop, sizeof loop)) {
        moa->loops[moa->loop_count++] = (MoTechMoaLoop){.entity = loop.entity, .value = loop.value};
    }
}

/** Builds the slots of a saved form in the spare list and moves the reader past their records.
 * Returns how many have an instance. */
static uint32_t build(MoTechMoa *moa, StateReader *reader, const StateHeader *header, bool *whole) {
    MoaSlot last = {};
    uint32_t built = 0;
    bool fits = true;
    while (fits && built < header->count) {
        StateRecord record;
        const uint8_t *fields = nullptr;
        MoaSlot *slot = &moa->spare[built];
        fits = take_record(reader, &record, &fields) && record_fits(header, &record, &last);
        if (!fits || !fill_slot(moa, &record, slot)) {
            fits = false;
            break;
        }
        built++;
        fits = fields_fit(&record, slot);
        last = *slot;
    }
    *whole = fits && loops_fit(*reader, header->loop_count);
    return built;
}

/** Ends the instances of one list that the other list does not hold. */
static void drop_others(MoTechMoa *moa, const MoaSlot *list, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        if (living(moa, &list[i]) != list[i].instance) {
            moa_detach(list[i].instance);
        }
    }
}

/** Makes the spare list the list of the plugin. */
static void swap_lists(MoTechMoa *moa, uint32_t count) {
    MoaSlot *old = moa->slots;
    const uint32_t old_count = moa->count;
    moa->slots = moa->spare;
    moa->count = count;
    moa->spare = old;
    drop_others(moa, old, old_count);
}

/** Restores the whole state. */
static int restore(void *self, const void *bytes, size_t size) {
    MoTechMoa *moa = self;
    StateReader reader = {.bytes = bytes, .size = size};
    StateHeader header;
    if (moa->active) {
        return MOTECH_ERR_CONTRACT;
    }
    const bool headed = take(&reader, &header, sizeof header) && header.magic == STATE_MAGIC;
    const bool counted = headed && header.count <= moa->config.max_instances &&
                         header.loop_count <= moa->config.max_loops;
    if (!counted || header.format != STATE_FORMAT) {
        return MOTECH_ERR_FORMAT;
    }
    bool whole = false;
    StateReader ahead = reader;
    const uint32_t built = build(moa, &ahead, &header, &whole);
    if (!whole) {
        drop_others(moa, moa->spare, built);
        return MOTECH_ERR_FORMAT;
    }
    swap_lists(moa, built);
    take_loops(moa, ahead, header.loop_count);
    for (uint32_t i = 0; i < built; i++) {
        StateRecord record;
        const uint8_t *fields = nullptr;
        if (!take_record(&reader, &record, &fields) ||
            !moa_state_restore(moa->slots[i].instance, fields, record.field_bytes,
                               record.stopped == 1)) {
            return MOTECH_ERR_CONTRACT;
        }
    }
    moa->next_serial = header.next_serial;
    moa->unstarted = 0;
    moa->cue_tick = UINT64_MAX; /* the same tick may run again and names its cues anew */
    return MOTECH_OK;
}

int motech_moa_state_part(MoTechMoa *moa, MoTechStatePart *out) {
    if (moa == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const uint64_t fields =
        ((uint64_t)moa->config.limits.state_bytes + FIELD_ALIGN - 1) / FIELD_ALIGN * FIELD_ALIGN;
    const uint64_t most = sizeof(StateHeader) +
                          moa->config.max_instances * (sizeof(StateRecord) + fields) +
                          (uint64_t)moa->config.max_loops * sizeof(StateLoop);
    if (most > MOTECH_STATE_PART_MAX_BYTES) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechStatePart){.name = "moa",
                             .self = moa,
                             .max_bytes = (size_t)most,
                             .save = save,
                             .restore = restore,
                             .hash = hash};
    return MOTECH_OK;
}

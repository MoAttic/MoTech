/* The bundle and command set codecs of a session and the store of received commands. */
#include <stdlib.h>
#include <string.h>

#include "internal.h"

/**
 * @module The wire form of command bundles and sets, and the store of recent commands. A decoder
 * MUST refuse a short payload, trailing bytes and any value outside its range.
 */

/** The widths of the wire integers and the depth of the command store. */
enum {
    BYTE_BITS = 8,
    U8_BYTES = 1,
    U16_BYTES = 2,
    U32_BYTES = 4,
    U64_BYTES = 8,
    STORE_TICKS = 256
};

static const float LOSS_RAISES_REPEATS = 0.02f;
static const float LOSS_LOWERS_REPEATS = 0.005f;

/** The place of one change mask member in the canonical bytes of a move command. */
typedef struct CmdField {
    size_t offset;
    size_t size;
} CmdField;

/* The members in mask bit order. tick and seat are implied, so neither has a bit. */
static const CmdField CMD_FIELDS[] = {
    {offsetof(MoTechMoveCmd, buttons), U32_BYTES},
    {offsetof(MoTechMoveCmd, axes[0]), U16_BYTES},
    {offsetof(MoTechMoveCmd, axes[1]), U16_BYTES},
    {offsetof(MoTechMoveCmd, axes[2]), U16_BYTES},
    {offsetof(MoTechMoveCmd, axes[3]), U16_BYTES},
    {offsetof(MoTechMoveCmd, yaw), U32_BYTES},
    {offsetof(MoTechMoveCmd, pitch), U32_BYTES},
    {offsetof(MoTechMoveCmd, impulse), U8_BYTES},
    {offsetof(MoTechMoveCmd, action_fraction), U8_BYTES},
    {offsetof(MoTechMoveCmd, flags), U8_BYTES},
    {offsetof(MoTechMoveCmd, title[0]), U8_BYTES},
    {offsetof(MoTechMoveCmd, title[1]), U8_BYTES},
    {offsetof(MoTechMoveCmd, title[2]), U8_BYTES},
    {offsetof(MoTechMoveCmd, title[3]), U8_BYTES},
};

static const size_t CMD_FIELD_COUNT = sizeof(CMD_FIELDS) / sizeof(CMD_FIELDS[0]);

/** A bounded output buffer that remembers that something did not fit. */
typedef struct Writer {
    uint8_t *data;
    size_t capacity;
    size_t used;
    bool full;
} Writer;

/** A bounded input buffer that remembers that it ran short. */
typedef struct Reader {
    const uint8_t *data;
    size_t size;
    size_t used;
    bool short_read;
} Reader;

/** Stores the low bytes of a value in little endian order. */
static void store_le(uint8_t *out, uint64_t value, size_t size) {
    for (size_t i = 0; i < size; i++) {
        out[i] = (uint8_t)(value >> (BYTE_BITS * i));
    }
}

/** Appends bytes, or marks the writer full. */
static void put_bytes(Writer *writer, const void *data, size_t size) {
    if (writer->full || size > writer->capacity - writer->used) {
        writer->full = true;
        return;
    }
    memcpy(writer->data + writer->used, data, size);
    writer->used += size;
}

/** Appends a little endian integer of 1 to 8 bytes. */
static void put_uint(Writer *writer, uint64_t value, size_t size) {
    uint8_t bytes[U64_BYTES];
    store_le(bytes, value, size);
    put_bytes(writer, bytes, size);
}

/** Returns the next bytes, or nullptr when the payload is too short. */
static const uint8_t *take_bytes(Reader *reader, size_t size) {
    if (reader->short_read || size > reader->size - reader->used) {
        reader->short_read = true;
        return nullptr;
    }
    const uint8_t *bytes = reader->data + reader->used;
    reader->used += size;
    return bytes;
}

/** Reads a little endian integer, or 0 when the payload is too short. */
static uint64_t get_uint(Reader *reader, size_t size) {
    const uint8_t *bytes = take_bytes(reader, size);
    uint64_t value = 0;
    for (size_t i = 0; bytes != nullptr && i < size; i++) {
        value |= (uint64_t)bytes[i] << (BYTE_BITS * i);
    }
    return value;
}

/** Writes the canonical bytes of a command and tests that a decoder accepts them. */
static bool command_image(const MoTechMoveCmd *cmd, uint8_t image[MOTECH_MOVE_CMD_BYTES]) {
    MoTechMoveCmd checked;
    motech_move_cmd_write(cmd, image);
    image[offsetof(MoTechMoveCmd, seat)] = 0;
    return motech_move_cmd_read(image, MOTECH_MOVE_CMD_BYTES, &checked) == MOTECH_OK;
}

/** True when a member has other bytes in the two images. */
static bool member_differs(const uint8_t *a, const uint8_t *b, const CmdField *field) {
    uint32_t change = 0;
    for (size_t i = field->offset; i < field->offset + field->size; i++) {
        change |= (uint32_t)a[i] ^ b[i];
    }
    return change != 0;
}

/** Appends the change mask of a command and each member that differs from the previous one. */
static void put_changes(Writer *writer, const uint8_t *image, const uint8_t *previous) {
    uint32_t mask = 0;
    for (size_t i = 0; i < CMD_FIELD_COUNT; i++) {
        if (member_differs(image, previous, &CMD_FIELDS[i])) {
            mask |= 1u << i;
        }
    }
    put_uint(writer, mask, U16_BYTES);
    for (size_t i = 0; i < CMD_FIELD_COUNT; i++) {
        if ((mask & (1u << i)) != 0) {
            put_bytes(writer, image + CMD_FIELDS[i].offset, CMD_FIELDS[i].size);
        }
    }
}

/** Applies one change mask command to an image that holds the previous command. */
static int get_changes(Reader *reader, uint8_t *image) {
    uint32_t mask = (uint32_t)get_uint(reader, U16_BYTES);
    if ((mask >> CMD_FIELD_COUNT) != 0) {
        return MOTECH_ERR_FORMAT;
    }
    for (size_t i = 0; i < CMD_FIELD_COUNT; i++) {
        if ((mask & (1u << i)) == 0) {
            continue;
        }
        const uint8_t *bytes = take_bytes(reader, CMD_FIELDS[i].size);
        if (bytes == nullptr) {
            return MOTECH_ERR_FORMAT;
        }
        memcpy(image + CMD_FIELDS[i].offset, bytes, CMD_FIELDS[i].size);
    }
    return reader->short_read ? MOTECH_ERR_FORMAT : MOTECH_OK;
}

/** Reads one command and fills in its implied tick and seat. */
static int get_command(Reader *reader, uint8_t *image, uint64_t tick, uint32_t seat,
                       MoTechMoveCmd *out) {
    int rc = get_changes(reader, image);
    if (rc != MOTECH_OK) {
        return rc;
    }
    store_le(image + offsetof(MoTechMoveCmd, tick), tick, U32_BYTES);
    image[offsetof(MoTechMoveCmd, seat)] = (uint8_t)seat;
    return motech_move_cmd_read(image, MOTECH_MOVE_CMD_BYTES, out);
}

/** Tests the ranges of the bundle header, with no tick before tick 0. */
static bool bundle_in_range(const MoTechBundle *bundle) {
    bool counted = bundle->count >= 1 && bundle->count <= MOTECH_SESSION_COMMANDS_MAX;
    return counted && bundle->newest >= bundle->count - 1u;
}

/** Appends the view time and the commands of one seat. */
static int put_seat(Writer *writer, const MoTechSeatCommands *seat, uint32_t count) {
    if (seat->view.fraction >= MOTECH_TICK_FRACTIONS) {
        return MOTECH_ERR_INVALID;
    }
    put_uint(writer, seat->view.tick, U32_BYTES);
    put_uint(writer, seat->view.fraction, U8_BYTES);
    uint8_t previous[MOTECH_MOVE_CMD_BYTES] = {0};
    for (uint32_t i = 0; i < count; i++) {
        uint8_t image[MOTECH_MOVE_CMD_BYTES];
        if (!command_image(&seat->cmds[i], image)) {
            return MOTECH_ERR_INVALID;
        }
        put_changes(writer, image, previous);
        memcpy(previous, image, sizeof(previous));
    }
    return MOTECH_OK;
}

/** Writes a whole bundle that repeats `count` commands per seat. */
static int put_bundle(Writer *writer, const MoTechBundle *bundle, uint32_t count) {
    put_uint(writer, MOTECH_WIRE_BUNDLE, U8_BYTES);
    put_uint(writer, bundle->seat_mask, U64_BYTES);
    put_uint(writer, count, U8_BYTES);
    put_uint(writer, bundle->newest, U32_BYTES);
    put_uint(writer, bundle->ack, U32_BYTES);
    put_uint(writer, bundle->ack_bits, U32_BYTES);
    for (uint32_t seat = 0; seat < MOTECH_PEER_SEATS_MAX; seat++) {
        if ((bundle->seat_mask & (UINT64_C(1) << seat)) == 0) {
            continue;
        }
        int rc = put_seat(writer, &bundle->seats[seat], count);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return writer->full ? MOTECH_ERR_FULL : MOTECH_OK;
}

int motech_bundle_encode(const MoTechBundle *bundle, uint8_t *out, size_t capacity, size_t *size) {
    bool absent = bundle == nullptr || out == nullptr || size == nullptr;
    if (absent || !bundle_in_range(bundle)) {
        return MOTECH_ERR_INVALID;
    }
    uint32_t least =
        bundle->count < MOTECH_SESSION_COMMANDS_MIN ? bundle->count : MOTECH_SESSION_COMMANDS_MIN;
    for (uint32_t count = bundle->count; count >= least; count--) {
        Writer writer = {.data = out, .capacity = capacity};
        int rc = put_bundle(&writer, bundle, count);
        if (rc == MOTECH_OK) {
            *size = writer.used;
        }
        if (rc != MOTECH_ERR_FULL) {
            return rc;
        }
    }
    return MOTECH_ERR_FULL;
}

/** Gives the lower half of the seats of a mask, rounded up. */
static uint64_t first_half(uint64_t seats) {
    uint64_t upper = seats;
    bool keep = true;
    for (uint64_t rest = seats; rest != 0; rest &= rest - 1) {
        upper &= keep ? upper - 1 : upper;
        keep = !keep;
    }
    return seats & ~upper;
}

int motech_bundle_seats(MoTechBundle *bundle, uint64_t seats, uint8_t *out, size_t capacity,
                        size_t *size) {
    for (;;) {
        bundle->seat_mask = seats;
        const int rc = motech_bundle_encode(bundle, out, capacity, size);
        const uint64_t fewer = first_half(seats);
        if (rc != MOTECH_ERR_FULL || fewer == seats) {
            return rc;
        }
        seats = fewer;
    }
}

/** Reads the fixed part of a bundle and checks its ranges. */
static int get_bundle_header(Reader *reader, uint64_t reference, MoTechBundle *out) {
    if (get_uint(reader, U8_BYTES) != MOTECH_WIRE_BUNDLE) {
        return MOTECH_ERR_FORMAT;
    }
    out->seat_mask = get_uint(reader, U64_BYTES);
    out->count = (uint32_t)get_uint(reader, U8_BYTES);
    out->newest = motech_tick_expand(reference, (uint32_t)get_uint(reader, U32_BYTES));
    out->ack = (uint32_t)get_uint(reader, U32_BYTES);
    out->ack_bits = (uint32_t)get_uint(reader, U32_BYTES);
    return !reader->short_read && bundle_in_range(out) ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Reads the view time and the commands of one seat of the mask. */
static int get_seat(Reader *reader, uint64_t reference, uint32_t seat, MoTechBundle *out) {
    MoTechSeatCommands *commands = &out->seats[seat];
    commands->view.tick = motech_tick_expand(reference, (uint32_t)get_uint(reader, U32_BYTES));
    commands->view.fraction = (uint32_t)get_uint(reader, U8_BYTES);
    uint8_t image[MOTECH_MOVE_CMD_BYTES] = {0};
    for (uint32_t i = 0; i < out->count; i++) {
        int rc = get_command(reader, image, out->newest - i, seat, &commands->cmds[i]);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return MOTECH_OK;
}

int motech_bundle_decode(const void *data, size_t size, uint64_t reference, MoTechBundle *out) {
    if (data == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    Reader reader = {.data = data, .size = size};
    MoTechBundle bundle = {0};
    int rc = get_bundle_header(&reader, reference, &bundle);
    for (uint32_t seat = 0; rc == MOTECH_OK && seat < MOTECH_PEER_SEATS_MAX; seat++) {
        if ((bundle.seat_mask & (UINT64_C(1) << seat)) != 0) {
            rc = get_seat(&reader, reference, seat, &bundle);
        }
    }
    if (rc != MOTECH_OK || reader.used != reader.size) {
        return MOTECH_ERR_FORMAT;
    }
    *out = bundle;
    return MOTECH_OK;
}

uint32_t motech_bundle_repeats(uint32_t current, float loss) {
    uint32_t next = current;
    if (loss > LOSS_RAISES_REPEATS && next < MOTECH_SESSION_COMMANDS_MAX) {
        next++;
    } else if (loss < LOSS_LOWERS_REPEATS && next > MOTECH_SESSION_COMMANDS_MIN) {
        next--;
    }
    if (next < MOTECH_SESSION_COMMANDS_MIN) {
        return MOTECH_SESSION_COMMANDS_MIN;
    }
    return next > MOTECH_SESSION_COMMANDS_MAX ? MOTECH_SESSION_COMMANDS_MAX : next;
}

int motech_command_set_encode(const MoTechCommandSet *set, uint8_t *out, size_t capacity,
                              size_t *size) {
    if (set == nullptr || out == nullptr || size == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    Writer writer = {.data = out, .capacity = capacity};
    put_uint(&writer, MOTECH_WIRE_COMMAND_SET, U8_BYTES);
    put_uint(&writer, set->tick, U64_BYTES);
    put_uint(&writer, set->mask, U64_BYTES);
    const uint8_t zeros[MOTECH_MOVE_CMD_BYTES] = {0};
    for (uint32_t id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        uint8_t image[MOTECH_MOVE_CMD_BYTES];
        if ((set->mask & (UINT64_C(1) << id)) == 0) {
            continue;
        }
        if (!command_image(&set->cmds[id], image)) {
            return MOTECH_ERR_INVALID;
        }
        put_changes(&writer, image, zeros);
    }
    if (writer.full) {
        return MOTECH_ERR_FULL;
    }
    *size = writer.used;
    return MOTECH_OK;
}

int motech_command_set_decode(const void *data, size_t size, MoTechCommandSet *out) {
    if (data == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    Reader reader = {.data = data, .size = size};
    if (get_uint(&reader, U8_BYTES) != MOTECH_WIRE_COMMAND_SET) {
        return MOTECH_ERR_FORMAT;
    }
    MoTechCommandSet set = {0};
    set.tick = get_uint(&reader, U64_BYTES);
    set.mask = get_uint(&reader, U64_BYTES);
    for (uint32_t id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        uint8_t image[MOTECH_MOVE_CMD_BYTES] = {0};
        if ((set.mask & (UINT64_C(1) << id)) == 0) {
            continue;
        }
        if (get_command(&reader, image, set.tick, 0, &set.cmds[id]) != MOTECH_OK) {
            return MOTECH_ERR_FORMAT;
        }
    }
    if (reader.short_read || reader.used != reader.size) {
        return MOTECH_ERR_FORMAT;
    }
    *out = set;
    return MOTECH_OK;
}

/** One place of the ring of a participant. */
typedef struct StoreSlot {
    uint64_t tick;
    bool used;
    MoTechStoredCommand command;
} StoreSlot;

/** A ring of commands per participant, each with its own newest tick. */
struct MoTechCommandStore {
    uint64_t newest[MOTECH_PARTICIPANT_MAX];
    StoreSlot slots[MOTECH_PARTICIPANT_MAX][STORE_TICKS];
};

/** Tests whether a tick is older than everything the ring of a participant covers. */
static bool tick_left_store(uint64_t newest, uint64_t tick) {
    return newest >= STORE_TICKS && tick <= newest - STORE_TICKS;
}

MoTechCommandStore *motech_command_store_create(void) {
    return calloc(1, sizeof(MoTechCommandStore));
}

void motech_command_store_destroy(MoTechCommandStore *store) {
    free(store);
}

int motech_command_store_put(MoTechCommandStore *store, MoTechParticipantId participant,
                             uint64_t tick, const MoTechStoredCommand *command) {
    if (store == nullptr || command == nullptr || participant >= MOTECH_PARTICIPANT_MAX) {
        return MOTECH_ERR_INVALID;
    }
    if (tick_left_store(store->newest[participant], tick)) {
        return MOTECH_ERR_READONLY;
    }
    MoTechStoredCommand stored = *command;
    stored.cmd.seat = 0;
    StoreSlot *slot = &store->slots[participant][tick % STORE_TICKS];
    if (slot->used && slot->tick == tick) {
        /* The view time may differ between two copies of a bundle, so only the command counts. */
        bool same = memcmp(&slot->command.cmd, &stored.cmd, sizeof(stored.cmd)) == 0;
        return same ? MOTECH_OK : MOTECH_ERR_EXISTS;
    }
    *slot = (StoreSlot){.tick = tick, .used = true, .command = stored};
    if (tick > store->newest[participant]) {
        store->newest[participant] = tick;
    }
    return MOTECH_OK;
}

void motech_command_store_forget(MoTechCommandStore *store, MoTechParticipantId participant,
                                 uint64_t from) {
    if (store == nullptr || participant >= MOTECH_PARTICIPANT_MAX) {
        return;
    }
    /* The window moves back with the drop, so a far command that left cannot block near ones. */
    uint64_t newest = 0;
    for (size_t i = 0; i < STORE_TICKS; i++) {
        StoreSlot *slot = &store->slots[participant][i];
        if (slot->used && slot->tick >= from) {
            slot->used = false;
        }
        if (slot->used && slot->tick > newest) {
            newest = slot->tick;
        }
    }
    store->newest[participant] = newest;
}

const MoTechStoredCommand *motech_command_store_find(const MoTechCommandStore *store,
                                                     MoTechParticipantId participant,
                                                     uint64_t tick) {
    if (store == nullptr || participant >= MOTECH_PARTICIPANT_MAX ||
        tick_left_store(store->newest[participant], tick)) {
        return nullptr;
    }
    const StoreSlot *slot = &store->slots[participant][tick % STORE_TICKS];
    return slot->used && slot->tick == tick ? &slot->command : nullptr;
}

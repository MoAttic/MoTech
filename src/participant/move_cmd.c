#include "motech/participant.h"

#include <string.h>

/**
 * @module The canonical 32 byte form of a move command, its repeat and the view time of an action.
 * Equal commands MUST give equal bytes on every platform.
 */

/** Byte offsets of the canonical form: the members in declaration order. */
enum {
    AT_TICK = 0,
    AT_BUTTONS = 4,
    AT_AXES = 8,
    AT_YAW = 16,
    AT_PITCH = 20,
    AT_IMPULSE = 24,
    AT_ACTION_FRACTION = 25,
    AT_FLAGS = 26,
    AT_SEAT = 27,
    AT_TITLE = 28
};

constexpr unsigned BYTE_BITS = 8;
constexpr uint64_t WIRE_TICKS = 1ull << 32;
constexpr uint32_t WIRE_HALF = 1u << 31;

/** Stores the low bytes of a value, least significant first. */
static void put_le(uint8_t *to, uint32_t value, size_t bytes) {
    for (size_t i = 0; i < bytes; i++) {
        to[i] = (uint8_t)(value >> (BYTE_BITS * i));
    }
}

/** Loads a little endian value of up to four bytes. */
static uint32_t get_le(const uint8_t *from, size_t bytes) {
    uint32_t value = 0;
    for (size_t i = 0; i < bytes; i++) {
        value |= (uint32_t)from[i] << (BYTE_BITS * i);
    }
    return value;
}

/** Loads a two's complement 16 bit value without an implementation defined conversion. */
static int16_t get_axis(const uint8_t *from) {
    uint16_t raw = (uint16_t)get_le(from, sizeof(uint16_t));
    int16_t value = 0;
    memcpy(&value, &raw, sizeof(value));
    return value;
}

void motech_move_cmd_write(const MoTechMoveCmd *cmd, uint8_t bytes[MOTECH_MOVE_CMD_BYTES]) {
    if (!cmd || !bytes) {
        return;
    }
    put_le(bytes + AT_TICK, cmd->tick, sizeof(cmd->tick));
    put_le(bytes + AT_BUTTONS, cmd->buttons, sizeof(cmd->buttons));
    for (size_t i = 0; i < MOTECH_MOVE_CMD_AXES; i++) {
        put_le(bytes + AT_AXES + i * sizeof(int16_t), (uint16_t)cmd->axes[i], sizeof(int16_t));
    }
    put_le(bytes + AT_YAW, cmd->yaw, sizeof(cmd->yaw));
    put_le(bytes + AT_PITCH, cmd->pitch, sizeof(cmd->pitch));
    bytes[AT_IMPULSE] = cmd->impulse;
    bytes[AT_ACTION_FRACTION] = cmd->action_fraction;
    bytes[AT_FLAGS] = cmd->flags;
    bytes[AT_SEAT] = cmd->seat;
    memcpy(bytes + AT_TITLE, cmd->title, MOTECH_MOVE_CMD_TITLE_BYTES);
}

/** True when the flag, seat and action fraction bytes obey the rules of ABI 5.0. */
static bool bytes_well_formed(const uint8_t *from) {
    bool timed = (from[AT_FLAGS] & MOTECH_MOVE_TIMED) != 0;
    bool fraction_allowed = timed || from[AT_ACTION_FRACTION] == 0;
    return (from[AT_FLAGS] & ~(unsigned)MOTECH_MOVE_TIMED) == 0 &&
           from[AT_SEAT] < MOTECH_PEER_SEATS_MAX && fraction_allowed;
}

int motech_move_cmd_read(const void *bytes, size_t size, MoTechMoveCmd *out) {
    if (!bytes || !out) {
        return MOTECH_ERR_INVALID;
    }
    const uint8_t *from = (const uint8_t *)bytes;
    if (size != MOTECH_MOVE_CMD_BYTES || !bytes_well_formed(from)) {
        return MOTECH_ERR_FORMAT;
    }
    out->tick = get_le(from + AT_TICK, sizeof(out->tick));
    out->buttons = get_le(from + AT_BUTTONS, sizeof(out->buttons));
    for (size_t i = 0; i < MOTECH_MOVE_CMD_AXES; i++) {
        out->axes[i] = get_axis(from + AT_AXES + i * sizeof(int16_t));
    }
    out->yaw = get_le(from + AT_YAW, sizeof(out->yaw));
    out->pitch = get_le(from + AT_PITCH, sizeof(out->pitch));
    out->impulse = from[AT_IMPULSE];
    out->action_fraction = from[AT_ACTION_FRACTION];
    out->flags = from[AT_FLAGS];
    out->seat = from[AT_SEAT];
    memcpy(out->title, from + AT_TITLE, MOTECH_MOVE_CMD_TITLE_BYTES);
    return MOTECH_OK;
}

void motech_move_cmd_repeat(const MoTechMoveCmd *last, uint64_t tick, MoTechMoveCmd *out) {
    if (!out) {
        return;
    }
    MoTechMoveCmd next = {0};
    if (last) {
        next.buttons = last->buttons;
        memcpy(next.axes, last->axes, sizeof(next.axes));
        next.yaw = last->yaw;
        next.pitch = last->pitch;
        memcpy(next.title, last->title, sizeof(next.title));
    }
    next.tick = (uint32_t)tick;
    *out = next;
}

uint64_t motech_tick_expand(uint64_t reference, uint32_t wire) {
    uint32_t ahead = wire - (uint32_t)reference;
    if (ahead < WIRE_HALF && reference <= UINT64_MAX - ahead) {
        return reference + ahead;
    }
    uint64_t behind = WIRE_TICKS - ahead;
    /* Near tick 0 the nearest match would be negative, so the next one up is taken. Near the last
     * tick the one up does not exist, so the one down is taken. */
    return reference >= behind ? reference - behind : reference + ahead;
}

int motech_action_view_time(const MoTechMoveCmd *cmd, const MoTechTickTime *view,
                            uint64_t newest_tick, MoTechTickTime *out) {
    /* TIMED is the only known bit, so equality also refuses a command with an unknown one */
    bool unset = !cmd || !view || !out;
    if (unset || cmd->flags != MOTECH_MOVE_TIMED || view->fraction >= MOTECH_TICK_FRACTIONS) {
        return MOTECH_ERR_INVALID;
    }
    uint64_t cmd_tick = motech_tick_expand(newest_tick, cmd->tick);
    if (cmd_tick > newest_tick) {
        return MOTECH_ERR_INVALID;
    }
    /* view - (newest - cmd) ticks - (1 - action fraction) of one step */
    uint32_t sum = view->fraction + cmd->action_fraction;
    /* the carry of the fractions comes off the way back, so no tick is ever added to */
    uint64_t back = newest_tick - cmd_tick + 1 - sum / MOTECH_TICK_FRACTIONS;
    MoTechTickTime result = {0, 0, 0};
    if (view->tick >= back) {
        result.tick = view->tick - back;
        result.fraction = sum % MOTECH_TICK_FRACTIONS;
    }
    *out = result;
    return MOTECH_OK;
}

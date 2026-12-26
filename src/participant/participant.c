#include "motech/participant.h"

#include <stdlib.h>

/** One id of the set: its record, controller, last command and pending swap. */
typedef struct Entry {
    bool used;
    bool have_last;
    bool swap_pending;
    MoTechParticipant record;
    MoTechController controller;
    MoTechMoveCmd last;
    uint64_t swap_tick;
    MoTechParticipant next_record;
    MoTechController next_controller;
} Entry;

/** The set of one match, with the newest tick its controllers were asked for. */
struct MoTechParticipants {
    Entry entries[MOTECH_PARTICIPANT_MAX];
    bool filled;
    uint64_t last_tick;
};

MoTechParticipants *motech_participants_create(void) {
    return (MoTechParticipants *)calloc(1, sizeof(MoTechParticipants));
}

void motech_participants_destroy(MoTechParticipants *participants) {
    free(participants);
}

/** True when the id is in range and in use. */
static bool in_use(const MoTechParticipants *participants, MoTechParticipantId id) {
    return id < MOTECH_PARTICIPANT_MAX && participants->entries[id].used;
}

/** The refusals that add and swap share. */
static int check_member(const MoTechParticipant *record, const MoTechController *controller) {
    int rc =
        motech_table_check(&controller->table, MOTECH_TABLE_BYTES_THROUGH(MoTechController, fill));
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool misfiled = record->id >= MOTECH_PARTICIPANT_MAX || record->seat >= MOTECH_PEER_SEATS_MAX ||
                    record->controller != controller->kind;
    bool unknown = controller->kind < MOTECH_CONTROLLER_LOCAL_HUMAN ||
                   controller->kind > MOTECH_CONTROLLER_REPLAY_DEMO;
    if (misfiled || !controller->fill || unknown) {
        return MOTECH_ERR_INVALID;
    }
    return MOTECH_OK;
}

int motech_participants_add(MoTechParticipants *participants, const MoTechParticipant *record,
                            const MoTechController *controller) {
    if (!participants || !record || !controller) {
        return MOTECH_ERR_INVALID;
    }
    int rc = check_member(record, controller);
    if (rc != MOTECH_OK) {
        return rc;
    }
    Entry *entry = &participants->entries[record->id];
    if (entry->used) {
        return MOTECH_ERR_EXISTS;
    }
    *entry = (Entry){.used = true, .record = *record, .controller = *controller};
    return MOTECH_OK;
}

int motech_participants_remove(MoTechParticipants *participants, MoTechParticipantId id) {
    if (!participants) {
        return MOTECH_ERR_INVALID;
    }
    if (!in_use(participants, id)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    participants->entries[id] = (Entry){0};
    return MOTECH_OK;
}

int motech_participants_swap(MoTechParticipants *participants, const MoTechParticipant *record,
                             const MoTechController *controller, uint64_t tick) {
    if (!participants || !record || !controller) {
        return MOTECH_ERR_INVALID;
    }
    int rc = check_member(record, controller);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!in_use(participants, record->id)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (participants->filled && tick <= participants->last_tick) {
        return MOTECH_ERR_INVALID;
    }
    Entry *entry = &participants->entries[record->id];
    entry->swap_pending = true;
    entry->swap_tick = tick;
    entry->next_record = *record;
    entry->next_controller = *controller;
    return MOTECH_OK;
}

const MoTechParticipant *motech_participants_find(const MoTechParticipants *participants,
                                                  MoTechParticipantId id) {
    if (!participants || !in_use(participants, id)) {
        return nullptr;
    }
    return &participants->entries[id].record;
}

uint64_t motech_participants_mask(const MoTechParticipants *participants) {
    uint64_t mask = 0;
    if (participants) {
        for (unsigned id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
            mask |= participants->entries[id].used ? 1ull << id : 0;
        }
    }
    return mask;
}

/** Makes every swap that is due at the tick the current record and controller. */
static void apply_swaps(MoTechParticipants *participants, uint64_t tick) {
    for (unsigned id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        Entry *entry = &participants->entries[id];
        if (entry->used && entry->swap_pending && entry->swap_tick <= tick) {
            entry->record = entry->next_record;
            entry->controller = entry->next_controller;
            entry->swap_pending = false;
        }
    }
}

/** Passes a command through its canonical bytes, so a fill refuses exactly what a reader does. */
static int admit(const MoTechMoveCmd *cmd, MoTechMoveCmd *out) {
    uint8_t bytes[MOTECH_MOVE_CMD_BYTES];
    motech_move_cmd_write(cmd, bytes);
    return motech_move_cmd_read(bytes, sizeof(bytes), out);
}

/** Asks one controller for its command, repeating the last one when it has none. */
static int fill_one(Entry *entry, uint64_t tick, MoTechMoveCmd *out, bool *repeated) {
    MoTechMoveCmd cmd = {0};
    int rc = entry->controller.fill(entry->controller.self, entry->record.id, tick, &cmd);
    *repeated = rc == MOTECH_ERR_NOT_FOUND;
    if (*repeated) {
        motech_move_cmd_repeat(entry->have_last ? &entry->last : nullptr, tick, &cmd);
    } else if (rc != MOTECH_OK) {
        return rc;
    }
    cmd.tick = (uint32_t)tick;
    cmd.seat = 0;
    rc = admit(&cmd, out);
    if (rc != MOTECH_OK) {
        return rc; /* a refused command never becomes the one a later tick repeats */
    }
    entry->last = *out;
    entry->have_last = true;
    return MOTECH_OK;
}

int motech_participants_fill(MoTechParticipants *participants, uint64_t tick,
                             MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX], uint64_t *repeated) {
    if (!participants || !cmds || !repeated) {
        return MOTECH_ERR_INVALID;
    }
    if (participants->filled && tick <= participants->last_tick) {
        return MOTECH_ERR_INVALID;
    }
    participants->filled = true;
    participants->last_tick = tick;
    apply_swaps(participants, tick);
    *repeated = 0;
    for (unsigned id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        cmds[id] = (MoTechMoveCmd){0};
    }
    for (unsigned id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        Entry *entry = &participants->entries[id];
        if (!entry->used) {
            continue;
        }
        bool was_repeated = false;
        int rc = fill_one(entry, tick, &cmds[id], &was_repeated);
        if (rc != MOTECH_OK) {
            return rc;
        }
        *repeated |= was_repeated ? 1ull << id : 0;
    }
    return MOTECH_OK;
}

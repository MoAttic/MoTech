#include "motech/look_mailbox.h"

#include <stdint.h>
#include <stdlib.h>

#include "motech/mailbox.h"

static_assert(sizeof(MoTechLook) % sizeof(uint64_t) == 0, "a look is whole 64 bit words");
static_assert(sizeof(MoTechLook) <= MOTECH_MAILBOX_MAX_BYTES, "a look fits one mailbox");

/** The two directions: the look to the readers and the resets to the input thread. */
struct MoTechLookMailbox {
    MoTechMailbox *live;
    MoTechMailbox *resets;
    uint64_t accepted; /* input thread only */
    uint64_t posted;   /* simulation thread only */
};

/** Copies the newest whole look of one direction. Creation fixed the size, so no read fails. */
static MoTechLook read_look(const MoTechMailbox *direction) {
    MoTechLook look = {0};
    (void)motech_mailbox_read(direction, &look, sizeof look);
    return look;
}

MoTechLookMailbox *motech_look_mailbox_create(void) {
    const MoTechLook zeroed = {0};
    MoTechLookMailbox *box = calloc(1, sizeof(MoTechLookMailbox));
    if (box == nullptr) {
        return nullptr;
    }
    box->live = motech_mailbox_create(&zeroed, sizeof zeroed);
    box->resets = motech_mailbox_create(&zeroed, sizeof zeroed);
    if (box->live == nullptr || box->resets == nullptr) {
        motech_look_mailbox_destroy(box);
        return nullptr;
    }
    return box;
}

void motech_look_mailbox_destroy(MoTechLookMailbox *box) {
    if (box != nullptr) {
        motech_mailbox_destroy(box->live);
        motech_mailbox_destroy(box->resets);
    }
    free(box);
}

int motech_look_mailbox_accept(MoTechLookMailbox *box, MoTechLook *look, bool *reset) {
    if (!box || !look || !reset) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechLook posted = read_look(box->resets);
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
    (void)motech_mailbox_publish(box->live, look, sizeof *look);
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
    (void)motech_mailbox_publish(box->resets, &look, sizeof look);
    return MOTECH_OK;
}

int motech_look_mailbox_read(const MoTechLookMailbox *box, MoTechLook *out) {
    if (!box || !out) {
        return MOTECH_ERR_INVALID;
    }
    /* live first: a reset posted before the live snapshot is then seen too */
    const MoTechLook live = read_look(box->live);
    const MoTechLook posted = read_look(box->resets);
    *out = posted.generation > live.generation ? posted : live;
    return MOTECH_OK;
}

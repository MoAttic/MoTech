#include "motech/participant.h"

/**
 * @module A controller that feeds a recorded command track by tick. A tick outside the track MUST
 * give MOTECH_ERR_NOT_FOUND.
 */

/** Feeds the recorded command of a tick. self is the MoTechReplayTrack, which is only read. */
static int replay_fill(void *self, MoTechParticipantId participant, uint64_t tick,
                       MoTechMoveCmd *out) {
    (void)participant;
    const MoTechReplayTrack *track = (const MoTechReplayTrack *)self;
    if (!track || !out) {
        return MOTECH_ERR_INVALID;
    }
    if (tick < track->first_tick || tick - track->first_tick >= track->count) {
        return MOTECH_ERR_NOT_FOUND;
    }
    size_t index = (size_t)(tick - track->first_tick);
    MoTechMoveCmd cmd;
    int rc = motech_move_cmd_read(track->bytes + index * MOTECH_MOVE_CMD_BYTES,
                                  MOTECH_MOVE_CMD_BYTES, &cmd);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (cmd.tick != (uint32_t)tick) {
        return MOTECH_ERR_FORMAT;
    }
    *out = cmd;
    return MOTECH_OK;
}

int motech_replay_controller(const MoTechReplayTrack *track, MoTechController *out) {
    if (!track || !out) {
        return MOTECH_ERR_INVALID;
    }
    bool missing = !track->bytes && track->count != 0;
    if (missing || track->count > SIZE_MAX / MOTECH_MOVE_CMD_BYTES) {
        return MOTECH_ERR_INVALID;
    }
    /* The controller table lends a plain pointer, so the const view travels through a union. */
    union {
        const MoTechReplayTrack *track;
        void *self;
    } lent = {.track = track};
    *out = (MoTechController){.table = MOTECH_TABLE_HEADER(MoTechController),
                              .self = lent.self,
                              .kind = MOTECH_CONTROLLER_REPLAY_DEMO,
                              .fill = replay_fill};
    return MOTECH_OK;
}

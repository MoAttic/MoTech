/* The commands, snapshots, view time and log forwards of a running match. */
#include <float.h>
#include <math.h>
#include <string.h>

#include "session_state.h"

/**
 * @module The running match: commands, snapshots, pacing and view times. A Lockstep host MUST hold
 * every command of a tick before it sends them.
 */

/* A command this far past the next tick is refused, so no peer can push out stored ones. */
static constexpr uint64_t COMMAND_AHEAD_MAX = 128;
static constexpr int64_t MARGIN_TICKS_MAX = 127;
static constexpr int32_t MARGIN_SMOOTHING = 8;
static constexpr double LOSS_THINS_SNAPSHOTS = 0.05;
static constexpr uint32_t INTERVAL_SCALE_MAX = 4;
static constexpr double LOSS_PERIOD_SECONDS = 1.0;
static constexpr double CREDIT_WINDOWS_PER_SECOND = 10.0;
static constexpr double MS_PER_SECOND = 1000.0;
static constexpr uint32_t VIEW_INTERVALS_MAX = 4;

/** Room for a command of every participant, each with every member changed. */
enum { COMMAND_SET_MAX_BYTES = 8192 };

/** Tells whether a client has finished its join. */
static bool client_joined(const MoTechSession *session) {
    return session->config.role == MOTECH_NET_CLIENT &&
           session->links[0].state == MOTECH_LINK_READY;
}

/** Tells whether the match runs the PREDICT tier. */
static bool tier_predicts(const MoTechSession *session) {
    return session->config.rules.tier == MOTECH_SIM_TIER_PREDICT;
}

/** Reads the transport statistics of a link. */
static int link_stats(const MoTechSession *session, uint32_t slot, MoTechNetPeerStats *out) {
    const MoTechLink *link = &session->links[slot];
    const MoTechNetApi *api = session->transports[link->transport];
    *out = (MoTechNetPeerStats){.table = MOTECH_TABLE_HEADER(MoTechNetPeerStats)};
    return api->peer_stats(api->self, link->net_id, out);
}

/**
 * Tests that the wire can carry a command. One that it cannot would fail every later flush that
 * holds it.
 */
static bool command_sendable(const MoTechMoveCmd *cmd) {
    MoTechMoveCmd copy = *cmd;
    MoTechMoveCmd checked;
    uint8_t image[MOTECH_MOVE_CMD_BYTES];
    copy.seat = 0; /* the session sets the seat itself */
    motech_move_cmd_write(&copy, image);
    return motech_move_cmd_read(image, sizeof(image), &checked) == MOTECH_OK;
}

/** True when a tick is the first of a seat or follows its newest one. */
static bool tick_follows(const MoTechSeatHistory *history, uint64_t tick) {
    /* the last tick has no successor, so tick 0 never follows it */
    bool gap = history->newest == UINT64_MAX || tick != history->newest + 1;
    return history->count == 0 || !gap;
}

int motech_session_submit(MoTechSession *session, uint32_t seat, uint64_t tick,
                          const MoTechMoveCmd *cmd, const MoTechTickTime *view) {
    bool absent = session == nullptr || cmd == nullptr || view == nullptr;
    bool refused = absent || seat >= MOTECH_PEER_SEATS_MAX;
    if (refused || view->fraction >= MOTECH_TICK_FRACTIONS || !command_sendable(cmd)) {
        return MOTECH_ERR_INVALID;
    }
    if (!client_joined(session) ||
        motech_session_seat_participant(session, session->client.slot, seat) ==
            MOTECH_PARTICIPANT_NONE) {
        return MOTECH_ERR_NOT_FOUND;
    }
    MoTechSeatHistory *history = &session->client.seats[seat];
    if (!tick_follows(history, tick)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechSeatCommands *recent = &history->recent;
    memmove(&recent->cmds[1], &recent->cmds[0],
            (MOTECH_SESSION_COMMANDS_MAX - 1) * sizeof(recent->cmds[0]));
    recent->cmds[0] = *cmd;
    recent->cmds[0].tick = (uint32_t)tick;
    recent->cmds[0].seat = (uint8_t)seat;
    recent->view = *view;
    history->newest = tick;
    if (history->count < MOTECH_SESSION_COMMANDS_MAX) {
        history->count++;
    }
    return MOTECH_OK;
}

/** Moves the repeat count one step by the measured loss of the link. */
static int update_repeats(MoTechSession *session) {
    MoTechNetPeerStats stats;
    int rc = link_stats(session, 0, &stats);
    if (rc != MOTECH_OK) {
        return rc;
    }
    session->client.repeats = motech_bundle_repeats(session->client.repeats, stats.packet_loss);
    return MOTECH_OK;
}

/** Gathers the seats that submitted a tick, with the count that all of them can repeat. */
static void gather_bundle(const MoTechSession *session, uint64_t tick, MoTechBundle *bundle) {
    const MoTechClientState *client = &session->client;
    bundle->newest = tick;
    bundle->ack = client->ack;
    bundle->ack_bits = client->ack_bits;
    bundle->count = tier_predicts(session) ? client->repeats : 1;
    for (uint32_t seat = 0; seat < MOTECH_PEER_SEATS_MAX; seat++) {
        const MoTechSeatHistory *history = &client->seats[seat];
        if (history->count == 0 || history->newest != tick ||
            motech_session_seat_participant(session, client->slot, seat) ==
                MOTECH_PARTICIPANT_NONE) {
            continue;
        }
        bundle->seat_mask |= UINT64_C(1) << seat;
        bundle->seats[seat] = history->recent;
        if (history->count < bundle->count) {
            bundle->count = history->count;
        }
    }
}

/** Sends the commands of the local seats for a tick. */
static int client_flush(MoTechSession *session, uint64_t tick) {
    if (!client_joined(session)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    int rc = tier_predicts(session) ? update_repeats(session) : MOTECH_OK;
    if (rc != MOTECH_OK) {
        return rc;
    }
    session->client.flushed = tick;
    MoTechBundle bundle = {0};
    gather_bundle(session, tick, &bundle);
    const uint32_t channel = tier_predicts(session) ? MOTECH_NET_UNRELIABLE : MOTECH_NET_RELIABLE;
    uint64_t left = bundle.seat_mask;
    while (rc == MOTECH_OK && left != 0) {
        uint8_t payload[MOTECH_NET_MAX_PAYLOAD_BYTES];
        size_t size = 0;
        rc = motech_bundle_seats(&bundle, left, payload, sizeof(payload), &size);
        if (rc == MOTECH_OK) {
            left &= ~bundle.seat_mask;
            rc = motech_session_send(session, 0, channel, payload, size);
        }
    }
    return rc;
}

/** Sends a set of commands to every welcomed peer. */
static int send_set(MoTechSession *session, const MoTechCommandSet *set) {
    uint8_t payload[COMMAND_SET_MAX_BYTES];
    size_t size = 0;
    int rc = motech_command_set_encode(set, payload, sizeof(payload), &size);
    if (rc != MOTECH_OK) {
        return rc;
    }
    motech_session_broadcast(session, MOTECH_NET_RELIABLE, payload, size);
    return MOTECH_OK;
}

/** Records that a host fixed a tick. */
static void mark_sent(MoTechSession *session, uint64_t tick) {
    if (tick >= session->next_tick) {
        session->next_tick = tick + 1;
        session->step_time = session->config.clock(session->config.clock_user);
    }
}

/**
 * Sends the commands of all participants for a tick. LOCKSTEP needs every one. ROLLBACK sends the
 * ones it has and relays the others when they arrive, so no machine gets an invented command.
 */
static int host_flush(MoTechSession *session, uint64_t tick) {
    if (tick == UINT64_MAX) {
        return MOTECH_ERR_INVALID; /* no next tick could follow it */
    }
    session->started = true;
    if (tier_predicts(session)) {
        mark_sent(session, tick);
        return MOTECH_OK;
    }
    if (tick < session->next_tick) {
        return MOTECH_ERR_INVALID;
    }
    MoTechCommandSet set = {.tick = tick};
    for (uint32_t id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        if ((session->active & (UINT64_C(1) << id)) == 0) {
            continue;
        }
        const MoTechStoredCommand *stored =
            motech_command_store_find(session->store, (MoTechParticipantId)id, tick);
        if (stored != nullptr) {
            set.cmds[id] = stored->cmd;
            set.mask |= UINT64_C(1) << id;
        } else if (session->config.rules.tier == MOTECH_SIM_TIER_LOCKSTEP) {
            return MOTECH_ERR_NOT_FOUND;
        }
    }
    int rc = send_set(session, &set);
    if (rc == MOTECH_OK) {
        mark_sent(session, tick);
    }
    return rc;
}

int motech_session_flush(MoTechSession *session, uint64_t tick) {
    if (session == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    return session->config.role == MOTECH_NET_HOST ? host_flush(session, tick)
                                                   : client_flush(session, tick);
}

/** Stores one received command. Returns 1 when it is new, else 0 or a failure of the store. */
static int store_received(MoTechSession *session, MoTechParticipantId participant,
                          const MoTechStoredCommand *command, uint64_t tick) {
    bool known = motech_command_store_find(session->store, participant, tick) != nullptr;
    int rc = motech_command_store_put(session->store, participant, tick, command);
    if (rc == MOTECH_ERR_EXISTS || rc == MOTECH_ERR_READONLY) {
        return 0; /* the first command of a tick stays, and an old tick is over */
    }
    if (rc != MOTECH_OK) {
        return rc;
    }
    return known ? 0 : 1;
}

/** Builds the stored form of a bundle command with the view time of its action. */
static MoTechStoredCommand stored_command(const MoTechBundle *bundle, uint32_t seat,
                                          uint32_t index) {
    MoTechStoredCommand stored = {.cmd = bundle->seats[seat].cmds[index]};
    stored.cmd.seat = 0;
    if ((stored.cmd.flags & MOTECH_MOVE_TIMED) != 0) {
        stored.has_view = motech_action_view_time(&stored.cmd, &bundle->seats[seat].view,
                                                  bundle->newest, &stored.view) == MOTECH_OK;
    }
    return stored;
}

/** Stores the commands of one tick of a bundle and collects the new ones into a set. */
static int take_bundle_tick(MoTechSession *session, uint32_t slot, const MoTechBundle *bundle,
                            uint32_t index) {
    MoTechCommandSet set = {.tick = bundle->newest - index};
    if (set.tick > session->next_tick && set.tick - session->next_tick > COMMAND_AHEAD_MAX) {
        return MOTECH_OK;
    }
    for (uint32_t seat = 0; seat < MOTECH_PEER_SEATS_MAX; seat++) {
        MoTechParticipantId id = motech_session_seat_participant(session, slot, seat);
        if ((bundle->seat_mask & (UINT64_C(1) << seat)) == 0 || id == MOTECH_PARTICIPANT_NONE) {
            continue; /* a bot may have taken the participant while the bundle flew */
        }
        MoTechStoredCommand stored = stored_command(bundle, seat, index);
        int rc = store_received(session, id, &stored, set.tick);
        if (rc < 0) {
            return rc;
        }
        if (rc == 1) {
            set.cmds[id] = stored.cmd;
            set.mask |= UINT64_C(1) << id;
        }
    }
    bool late = session->config.rules.tier == MOTECH_SIM_TIER_ROLLBACK &&
                set.tick < session->next_tick && set.mask != 0;
    return late ? send_set(session, &set) : MOTECH_OK;
}

/** Smooths how early the commands of a peer arrive, in 1/256 ticks. */
static void measure_margin(MoTechSession *session, uint32_t slot, uint64_t newest) {
    double now = session->config.clock(session->config.clock_user);
    double part = (now - session->step_time) * motech_tick_rate_hz(session->config.rules.tick_rate);
    part = part > 0.0 ? part : 0.0; /* also a clock that gave no number */
    part = part > 1.0 ? 1.0 : part;
    /* the ticks may lie on both sides of INT64_MAX, so only their difference turns signed */
    int64_t ahead = (int64_t)(newest - session->next_tick);
    ahead = ahead > MARGIN_TICKS_MAX ? MARGIN_TICKS_MAX : ahead;
    ahead = ahead < -MARGIN_TICKS_MAX ? -MARGIN_TICKS_MAX : ahead;
    double left = (1.0 - part) * (double)MOTECH_TICK_FRACTIONS;
    int32_t whole = (int32_t)ahead * (int32_t)MOTECH_TICK_FRACTIONS;
    int32_t sample = whole + (int32_t)left;
    MoTechLink *link = &session->links[slot];
    link->margin =
        link->has_margin ? link->margin + (sample - link->margin) / MARGIN_SMOOTHING : sample;
    link->has_margin = true;
}

int motech_session_on_bundle(MoTechSession *session, uint32_t slot, const uint8_t *data,
                             size_t size) {
    MoTechBundle bundle;
    int rc = motech_bundle_decode(data, size, session->next_tick, &bundle);
    if (rc != MOTECH_OK) {
        return rc;
    }
    for (uint32_t i = 0; i < bundle.count; i++) {
        rc = take_bundle_tick(session, slot, &bundle, i);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    if (session->sender != nullptr) {
        measure_margin(session, slot, bundle.newest);
        motech_snapshot_ack(session->sender, slot, bundle.ack, bundle.ack_bits);
    }
    return MOTECH_OK;
}

int motech_session_on_command_set(MoTechSession *session, const uint8_t *data, size_t size) {
    MoTechCommandSet set;
    int rc = motech_command_set_decode(data, size, &set);
    if (rc != MOTECH_OK) {
        return rc;
    }
    for (uint32_t id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        if ((set.mask & (UINT64_C(1) << id)) == 0) {
            continue;
        }
        MoTechStoredCommand stored = {.cmd = set.cmds[id]};
        rc = store_received(session, (MoTechParticipantId)id, &stored, set.tick);
        if (rc < 0) {
            return rc;
        }
    }
    return MOTECH_OK;
}

int motech_session_command(const MoTechSession *session, MoTechParticipantId participant,
                           uint64_t tick, MoTechMoveCmd *out) {
    if (session == nullptr || out == nullptr || participant >= MOTECH_PARTICIPANT_MAX) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechStoredCommand *stored =
        session->store != nullptr ? motech_command_store_find(session->store, participant, tick)
                                  : nullptr;
    if (stored == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *out = stored->cmd;
    out->seat = 0;
    return MOTECH_OK;
}

int motech_session_provide(MoTechSession *session, MoTechParticipantId participant, uint64_t tick,
                           const MoTechMoveCmd *cmd) {
    bool refused = session == nullptr || cmd == nullptr || session->config.role != MOTECH_NET_HOST;
    if (refused || tick < session->next_tick || !command_sendable(cmd)) {
        return MOTECH_ERR_INVALID;
    }
    if (participant >= MOTECH_PARTICIPANT_MAX ||
        (session->active & (UINT64_C(1) << participant)) == 0) {
        return MOTECH_ERR_NOT_FOUND;
    }
    MoTechStoredCommand stored = {.cmd = *cmd};
    stored.cmd.tick = (uint32_t)tick;
    stored.cmd.seat = 0;
    return motech_command_store_put(session->store, participant, tick, &stored);
}

int motech_session_action_view(const MoTechSession *session, MoTechParticipantId participant,
                               uint64_t tick, MoTechTickTime *out) {
    if (session == nullptr || out == nullptr || participant >= MOTECH_PARTICIPANT_MAX) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechStoredCommand *stored =
        session->store != nullptr ? motech_command_store_find(session->store, participant, tick)
                                  : nullptr;
    if (stored == nullptr || !stored->has_view) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *out = stored->view;
    return MOTECH_OK;
}

/** Reads a command for the REMOTE_NET controller. */
static int fill_remote(void *self, MoTechParticipantId participant, uint64_t tick,
                       MoTechMoveCmd *out) {
    return motech_session_command(self, participant, tick, out);
}

int motech_session_controller(MoTechSession *session, MoTechController *out) {
    if (session == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechController){.table = MOTECH_TABLE_HEADER(MoTechController),
                              .self = session,
                              .kind = MOTECH_CONTROLLER_REMOTE_NET,
                              .fill = fill_remote};
    return MOTECH_OK;
}

/** Refills the byte credit of a link and, once a second, scales its interval by the loss. */
static int pace_link(MoTechSession *session, uint32_t slot, double now) {
    MoTechLink *link = &session->links[slot];
    double rate = (double)session->config.bytes_per_second;
    double window = rate / CREDIT_WINDOWS_PER_SECOND;
    double most = window > MOTECH_NET_MAX_PACKET_BYTES ? window : MOTECH_NET_MAX_PACKET_BYTES;
    /* A large reliable message delays snapshots by one window at most. */
    link->credit = link->credit < -most ? -most : link->credit;
    double elapsed = now - link->credit_time;
    elapsed = elapsed > 0.0 ? elapsed : 0.0; /* also a link opened while the clock gave no number */
    link->credit += elapsed * rate;
    link->credit = link->credit > most ? most : link->credit;
    link->credit_time = now;
    /* a wait far above one period means that the clock stepped back, so the loss is read anew */
    if (now < link->loss_time && link->loss_time - now < 2.0 * LOSS_PERIOD_SECONDS) {
        return MOTECH_OK;
    }
    MoTechNetPeerStats stats;
    int rc = link_stats(session, slot, &stats);
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool lossy = (double)stats.packet_loss > LOSS_THINS_SNAPSHOTS;
    link->interval_scale = lossy ? link->interval_scale * 2 : 1;
    if (link->interval_scale > INTERVAL_SCALE_MAX) {
        link->interval_scale = INTERVAL_SCALE_MAX;
    }
    link->loss_time = now + LOSS_PERIOD_SECONDS;
    return MOTECH_OK;
}

/** Encodes and sends the snapshot of one peer. */
static int send_snapshot(MoTechSession *session, uint32_t slot, uint64_t tick) {
    MoTechLink *link = &session->links[slot];
    MoTechSnapshotTarget target = {.peer = slot,
                                   .log_newest = motech_world_log_newest(session->log),
                                   .owners = motech_session_owned(session, slot),
                                   .command_margin = link->margin};
    uint8_t payload[MOTECH_NET_MAX_PAYLOAD_BYTES];
    size_t size = 0;
    int rc = motech_snapshot_encode(session->sender, &target, payload, sizeof(payload), &size);
    if (rc != MOTECH_OK) {
        return rc;
    }
    link->next_snapshot =
        motech_session_tick_after(tick, (uint64_t)session->snapshot_ticks * link->interval_scale);
    return motech_session_send(session, slot, MOTECH_NET_SEQUENCED, payload, size);
}

/** Paces every ready peer and gives the mask of those that are due. */
static int due_peers(MoTechSession *session, uint64_t tick, uint32_t *due) {
    double now = session->config.clock(session->config.clock_user);
    if (!(fabs(now) <= DBL_MAX)) {
        return MOTECH_OK; /* it would poison the credit of every link for good */
    }
    for (uint32_t slot = 1; slot < MOTECH_SESSION_SLOTS; slot++) {
        const MoTechLink *link = &session->links[slot];
        if (link->state != MOTECH_LINK_READY || link->doomed) {
            continue;
        }
        int rc = pace_link(session, slot, now);
        if (rc != MOTECH_OK) {
            return rc;
        }
        if (tick >= link->next_snapshot && link->credit > 0.0) {
            *due |= 1u << slot;
        }
    }
    return MOTECH_OK;
}

int motech_session_publish(MoTechSession *session, uint64_t tick) {
    if (session == nullptr || session->config.role != MOTECH_NET_HOST || tick == UINT64_MAX) {
        return MOTECH_ERR_INVALID;
    }
    if (!tier_predicts(session)) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    mark_sent(session, tick);
    uint32_t due = 0;
    int rc = due_peers(session, tick, &due);
    if (rc != MOTECH_OK || due == 0) {
        return rc;
    }
    rc = motech_snapshot_begin(session->sender, tick);
    for (uint32_t slot = 1; rc == MOTECH_OK && slot < MOTECH_SESSION_SLOTS; slot++) {
        if ((due & (1u << slot)) != 0) {
            rc = send_snapshot(session, slot, tick);
        }
    }
    return rc;
}

int motech_session_on_snapshot(MoTechSession *session, const uint8_t *data, size_t size) {
    MoTechSnapshotHead head;
    int rc = motech_snapshot_decode(session->receiver, data, size, &head);
    if (rc == MOTECH_ERR_NOT_FOUND) {
        return MOTECH_OK; /* the baseline is gone, so the host gets no ack for this one */
    }
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechClientState *client = &session->client;
    client->ack = head.sequence;
    client->ack_bits = head.ack_bits;
    client->has_snapshot = true;
    client->snapshot_tick = head.tick;
    client->flushed_at_snapshot = client->flushed;
    motech_steered_clock_steer(&client->clock, head.command_margin);
    return MOTECH_OK;
}

int motech_session_owner_state(const MoTechSession *session, MoTechParticipantId participant,
                               uint64_t *tick, void *state) {
    if (session == nullptr || tick == nullptr || state == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (session->config.role != MOTECH_NET_CLIENT || !tier_predicts(session)) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    if (!client_joined(session)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    return motech_snapshot_owner(session->receiver, participant, tick, state);
}

/** Gives how many snapshot intervals in the past to draw, by the jitter of the link. */
static int view_intervals(const MoTechSession *session, uint32_t *out) {
    MoTechNetPeerStats stats;
    int rc = link_stats(session, 0, &stats);
    if (rc != MOTECH_OK) {
        return rc;
    }
    double hz = motech_tick_rate_hz(session->config.rules.tick_rate);
    double jitter_ticks = (double)stats.jitter_ms * hz / MS_PER_SECOND;
    double extra = 2.0 * jitter_ticks / (double)session->snapshot_ticks;
    double limit = (double)(VIEW_INTERVALS_MAX - 1);
    extra = extra > 0.0 ? extra : 0.0; /* also a jitter that is no number */
    extra = extra > limit ? limit : extra;
    uint32_t whole = (uint32_t)extra;
    *out = 1 + whole;
    return MOTECH_OK;
}

/** Raises the floor of the view to a time that lies after it, so the view never runs back. */
static void raise_floor(MoTechTickTime *low, const MoTechTickTime *time) {
    bool same_tick_later = time->tick == low->tick && time->fraction > low->fraction;
    if (time->tick > low->tick || same_tick_later) {
        *low = *time;
    }
}

int motech_session_view_time(MoTechSession *session, double alpha, MoTechTickTime *out) {
    bool in_range = alpha >= 0.0 && alpha <= 1.0;
    if (session == nullptr || out == nullptr || !in_range) {
        return MOTECH_ERR_INVALID;
    }
    if (session->config.role != MOTECH_NET_CLIENT || !tier_predicts(session)) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    MoTechClientState *client = &session->client;
    if (!client_joined(session) || !client->has_snapshot) {
        return MOTECH_ERR_NOT_FOUND;
    }
    uint32_t intervals = 0;
    int rc = view_intervals(session, &intervals);
    if (rc != MOTECH_OK) {
        return rc;
    }
    /* The own ticks since the newest snapshot carry the time forward by one interval at most. */
    double since = (double)(client->flushed - client->flushed_at_snapshot) + alpha;
    double interval = (double)session->snapshot_ticks;
    since = since > interval ? interval : since;
    double forward = since * (double)MOTECH_TICK_FRACTIONS;
    uint64_t back = (uint64_t)intervals * session->snapshot_ticks;
    uint64_t base = client->snapshot_tick > back ? client->snapshot_tick - back : 0;
    uint64_t ahead = (uint64_t)forward;
    /* Ticks and fractions stay apart, since 1/256 ticks of a far tick do not fit in 64 bits. */
    MoTechTickTime time = {.tick = motech_session_tick_after(base, ahead / MOTECH_TICK_FRACTIONS),
                           .fraction = (uint32_t)(ahead % MOTECH_TICK_FRACTIONS)};
    raise_floor(&client->view_floor, &time);
    *out = client->view_floor;
    return MOTECH_OK;
}

int motech_session_entities(const MoTechSession *session, const MoTechTickTime *time,
                            MoTechEntityView *out, uint32_t capacity) {
    bool out_missing = out == nullptr && capacity > 0;
    if (session == nullptr || time == nullptr || out_missing) {
        return MOTECH_ERR_INVALID;
    }
    if (session->config.role != MOTECH_NET_CLIENT || !tier_predicts(session)) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    if (!client_joined(session) || !session->client.has_snapshot) {
        return 0;
    }
    return motech_snapshot_entities(session->receiver, time, out, capacity);
}

int motech_session_log_append(MoTechSession *session, uint32_t kind, const void *data,
                              size_t size) {
    if (session == nullptr || session->config.role != MOTECH_NET_HOST) {
        return MOTECH_ERR_INVALID;
    }
    if (!tier_predicts(session)) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    uint32_t mask = 0;
    for (uint32_t slot = 1; slot < MOTECH_SESSION_SLOTS; slot++) {
        if (session->links[slot].state >= MOTECH_LINK_LOADING) {
            mask |= 1u << slot;
        }
    }
    return motech_world_log_append(session->log, mask, kind, data, size);
}

int motech_session_on_log(MoTechSession *session, const uint8_t *data, size_t size) {
    int rc = motech_world_log_receive(session->log, data, size);
    if (rc == 1 && session->links[0].state == MOTECH_LINK_LOADING) {
        motech_session_joined(session);
    }
    return rc < 0 ? rc : MOTECH_OK;
}

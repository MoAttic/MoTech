#ifndef MOTECH_SESSION_H
#define MOTECH_SESSION_H

#include <stddef.h>
#include <stdint.h>

#include "motech/net.h"
#include "motech/participant.h"
#include "motech/plugin.h"
#include "motech/safety.h"
#include "motech/sim.h"
#include "motech/status.h"

/**
 * @module Layer 2 of netplay: one match over a set of peers. It owns the handshake, the participant
 * map, the steered clock, the command bundles, one delta snapshot per peer and the world log. A
 * listen host joins its own seats through the loopback transport, so it runs no special path. The
 * transports MUST outlive the session.
 */

#define MOTECH_SESSION_PEERS_MAX 16u
#define MOTECH_SESSION_TRANSPORTS_MAX 4u
#define MOTECH_SESSION_SNAPSHOT_HISTORY 32u
#define MOTECH_SESSION_COMMANDS_MIN 2u
#define MOTECH_SESSION_COMMANDS_USUAL 3u
#define MOTECH_SESSION_COMMANDS_MAX 8u
#define MOTECH_SESSION_NAME_BYTES 32u
#define MOTECH_SESSION_DIGEST_BYTES 32u
#define MOTECH_SESSION_USUAL_BYTES_PER_SECOND 65536u
#define MOTECH_SESSION_STEER_MAX_PER_1000 20u

/**
 * What both sides of a match must agree on.
 * @behavior Holds the tier, the exact rate, the pack manifest digest and the digest of the title
 * rules, such as edition and custom arena.
 * @invariant Both sides fill it before the handshake. The session joins it with the move command
 * version and the replication digest into one match digest, and two different digests never play.
 */
typedef struct MoTechMatchRules {
    MoTechTickRate tick_rate;
    uint32_t tier; /* MoTechSimTier */
    uint32_t reserved;
    uint8_t pack_digest[MOTECH_SESSION_DIGEST_BYTES];
    uint8_t title_digest[MOTECH_SESSION_DIGEST_BYTES];
} MoTechMatchRules;

/**
 * The settings of a session.
 * @behavior Sets the role, the rules, the transports, the callbacks and the limits. match_seed
 * seeds the shared random record of every machine. snapshot_ticks is the number of ticks from one
 * snapshot to the next. seat_mask names the local seats that join.
 * @invariant The transports are open and outlive the session. `sim` is mandatory. `replication` is
 * mandatory for PREDICT and nullptr for the other tiers. snapshot_ticks is 1 to 255 for a PREDICT
 * host and 0 otherwise. A host sets max_peers, max_participants, match_seed and bytes_per_second
 * and a seat_mask of 0. Slot 0 is the host itself and joined peers take slots from 1 to max_peers.
 * A client sets those to 0, learns them from the host and sets its seat_mask. `clock` is mandatory
 * and gives monotonic seconds.
 */
typedef struct MoTechSessionConfig {
    MoTechTableHeader table;
    uint32_t role; /* MoTechNetRole */
    uint32_t transport_count;
    const MoTechNetApi *const *transports MOTECH_COUNTED_BY(transport_count);
    const MoTechSimOps *sim;
    const MoTechReplicationOps *replication;
    double (*clock)(void *user);
    void *clock_user;
    const char *name; /* shown to other peers, below MOTECH_SESSION_NAME_BYTES */
    MoTechMatchRules rules;
    uint64_t match_seed;
    uint32_t seat_mask;
    uint32_t max_peers;
    uint32_t max_participants;
    uint32_t snapshot_ticks;
    uint32_t bytes_per_second; /* limit per peer */
    uint32_t reserved;
} MoTechSessionConfig;

/**
 * Why a join was refused or a peer left.
 * @behavior Gives the menu one cause to show. `TRANSPORT` points to the MoTechNetReason in the
 * detail of the event. `STARTED` refuses a late join in `LOCKSTEP` and `ROLLBACK`, whose worlds no
 * peer can send. Such a match starts with the first flush of the host.
 * @invariant The numbers are wire values and never change.
 */
typedef enum MoTechSessionReason {
    MOTECH_SESSION_REASON_NONE = 0,
    MOTECH_SESSION_REASON_QUIT = 1,
    MOTECH_SESSION_REASON_KICKED = 2,
    MOTECH_SESSION_REASON_CLOSED = 3,
    MOTECH_SESSION_REASON_TRANSPORT = 4,
    MOTECH_SESSION_REASON_VERSION = 5,
    MOTECH_SESSION_REASON_PACKS = 6,
    MOTECH_SESSION_REASON_RULES = 7,
    MOTECH_SESSION_REASON_FULL = 8,
    MOTECH_SESSION_REASON_PROTOCOL = 9,
    MOTECH_SESSION_REASON_DESYNC = 10,
    MOTECH_SESSION_REASON_STARTED = 11
} MoTechSessionReason;

/**
 * The kinds of session event.
 * @behavior `HOST_FOUND` answers a LAN query with a MoTechHostInfo. `JOINED` starts the match on a
 * client and `REFUSED` ends its join. `PEER_JOINED` and `PEER_LEFT` name a peer. `PARTICIPANT`
 * reports a changed record at a tick. `HASH` carries the state hash of a peer for a tick.
 * @invariant JOINED comes after the participant map and the log baseline arrived in full.
 */
typedef enum MoTechSessionEventKind {
    MOTECH_SESSION_EVENT_HOST_FOUND = 1,
    MOTECH_SESSION_EVENT_JOINED,
    MOTECH_SESSION_EVENT_REFUSED,
    MOTECH_SESSION_EVENT_PEER_JOINED,
    MOTECH_SESSION_EVENT_PEER_LEFT,
    MOTECH_SESSION_EVENT_PARTICIPANT,
    MOTECH_SESSION_EVENT_HASH
} MoTechSessionEventKind;

/**
 * One host that answered a LAN query.
 * @behavior Holds the address to join, the name, the player counts and whether the match digest and
 * the pack digest equal the local ones.
 * @invariant The record comes from an unproven sender, so a title shows it and trusts none of it.
 */
typedef struct MoTechHostInfo {
    MoTechNetAddress address;
    char name[MOTECH_SESSION_NAME_BYTES];
    uint32_t participants;
    uint32_t max_participants;
    uint32_t same_rules;
    uint32_t needs_passphrase;
} MoTechHostInfo;

/**
 * One session event.
 * @behavior Carries the kind, the peer slot, the reason with its detail, the tick and the value
 * that the kind names.
 * @invariant Members that a kind does not name are 0.
 */
typedef struct MoTechSessionEvent {
    uint32_t kind; /* MoTechSessionEventKind */
    uint32_t peer;
    uint32_t reason; /* MoTechSessionReason */
    uint32_t detail;
    uint64_t tick;
    uint64_t hash;
    MoTechParticipant participant;
    uint32_t removed; /* 1 when PARTICIPANT reports a removal */
    MoTechHostInfo host;
} MoTechSessionEvent;

typedef struct MoTechSession MoTechSession;

/**
 * Creates a session.
 * @behavior Checks the config and every table and writes a session that is idle on a client and
 * open for joins on a host.
 * @invariant Returns the refusals of the table checks, MOTECH_ERR_INVALID on a value outside the
 * rules of the config or MOTECH_ERR_NOMEM. A refusal writes nothing.
 */
[[nodiscard]] int motech_session_create(const MoTechSessionConfig *config, MoTechSession **out);
/**
 * Destroys a session.
 * @behavior Tells every peer `CLOSED` or `QUIT` and frees the session. A null session is ignored.
 * @invariant The transports stay open and stay with their owner.
 */
void motech_session_destroy(MoTechSession *session);
/**
 * Asks the local links for hosts.
 * @behavior Sends one LAN query on every transport with `DISCOVERY`. Answers arrive as
 * `HOST_FOUND`.
 * @invariant Returns MOTECH_ERR_UNSUPPORTED when no transport can discover, or on a host.
 */
[[nodiscard]] int motech_session_query_lan(MoTechSession *session, uint16_t port);
/**
 * Joins a host.
 * @behavior Connects through one transport and runs the handshake. `JOINED` or `REFUSED` reports
 * the end.
 * @invariant Returns MOTECH_ERR_EXISTS while a join or a match runs and MOTECH_ERR_INVALID on a
 * host, a null argument or an unknown transport. A failure of the transport is returned as is.
 */
[[nodiscard]] int motech_session_join(MoTechSession *session, uint32_t transport,
                                      const MoTechNetAddress *address);
/**
 * Ends one peer, or the own match on a client.
 * @behavior Sends the reason and drops the peer. A client passes peer 0, the slot of the host.
 * @invariant An unknown peer returns MOTECH_ERR_NOT_FOUND. A reason outside `QUIT` to `STARTED`
 * returns MOTECH_ERR_INVALID and a full event queue MOTECH_ERR_FULL.
 */
[[nodiscard]] int motech_session_drop(MoTechSession *session, uint32_t peer, uint32_t reason);
/**
 * Reads the transports.
 * @behavior Polls every transport until it is empty, decodes each packet and moves the clock. The
 * caller runs it once per rendered frame, before the engine advances.
 * @invariant It never blocks. A malformed packet drops its peer with PROTOCOL and never reaches the
 * title.
 */
[[nodiscard]] int motech_session_pump(MoTechSession *session);
/**
 * Takes the next event.
 * @behavior Writes one event and returns 1, or returns 0 when none waits.
 * @invariant Events come in the order they happened.
 */
[[nodiscard]] int motech_session_poll(MoTechSession *session, MoTechSessionEvent *out);

/**
 * The facts of a running match.
 * @behavior Holds the exact rate, the seed, the tier, the own peer slot, the own participants, the
 * live participants and the first tick to step.
 * @invariant The caller sets the size prefix. seat_participants holds MOTECH_PARTICIPANT_NONE for a
 * seat that did not join.
 */
typedef struct MoTechMatchInfo {
    MoTechTableHeader table;
    MoTechTickRate tick_rate;
    uint64_t match_seed;
    uint64_t start_tick;
    uint64_t participants;
    uint64_t local_participants;
    uint32_t tier;
    uint32_t peer;
    MoTechParticipantId seat_participants[MOTECH_PEER_SEATS_MAX];
} MoTechMatchInfo;

/**
 * Reads the facts of the match.
 * @behavior Writes the current facts.
 * @invariant Returns MOTECH_ERR_NOT_FOUND before JOINED on a client.
 */
[[nodiscard]] int motech_session_match(const MoTechSession *session, MoTechMatchInfo *out);
/**
 * Adds or changes a participant on the host, as for a bot or a change of controller.
 * @behavior Announces the record to every peer and makes it valid from `tick` on.
 * @invariant Returns MOTECH_ERR_FULL above max_participants or on a full event queue,
 * MOTECH_ERR_INVALID on a client or a bad record and MOTECH_ERR_NOT_FOUND for a peer slot that
 * has not joined.
 */
[[nodiscard]] int motech_session_assign(MoTechSession *session, const MoTechParticipant *record,
                                        uint64_t tick);
/**
 * Removes a participant on the host.
 * @behavior Announces the removal to every peer from `tick` on.
 * @invariant An unknown id returns MOTECH_ERR_NOT_FOUND, a client MOTECH_ERR_INVALID and a full
 * event queue MOTECH_ERR_FULL.
 */
[[nodiscard]] int motech_session_release(MoTechSession *session, MoTechParticipantId participant,
                                         uint64_t tick);
/**
 * The steered clock, in the shape of the clock callback of the engine config.
 * @behavior Returns seconds that run up to 2 percent faster or slower than the base clock. The
 * commands of a client then reach the host one to two ticks early. On a host it is the base clock.
 * @invariant The result never falls. `session` is a MoTechSession and must not be null. The length
 * of a tick never changes.
 */
[[nodiscard]] double motech_session_clock(MOTECH_NONNULL(void *) session);

/**
 * Queues the command of a local seat.
 * @behavior Takes the command of the tick it names and a view time. The seat saw remote
 * participants at that time, at the end of the sampling interval of the tick.
 * @invariant Ticks of a seat rise by one. A seat that did not join returns MOTECH_ERR_NOT_FOUND.
 * Another tick, a command that the wire cannot carry or a bad argument returns
 * MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_session_submit(MoTechSession *session, uint32_t seat, uint64_t tick,
                                        const MoTechMoveCmd *cmd, const MoTechTickTime *view);
/**
 * Sends what is due for a tick.
 * @behavior A `PREDICT` client sends one datagram with the last 2 to 8 commands of every seat, the
 * more the higher the loss. In `LOCKSTEP` and `ROLLBACK` a client sends its commands of the tick
 * and the host sends those of all participants. Both use the reliable channel, so none stays lost.
 * @invariant The caller runs it once per tick after its submits. A LOCKSTEP host that lacks a
 * command of the tick returns MOTECH_ERR_NOT_FOUND, sends nothing and is asked again later. A host
 * that flushes the tick UINT64_MAX returns MOTECH_ERR_INVALID, since no tick could follow it, and
 * so does a LOCKSTEP or ROLLBACK host that flushes a tick again. A client returns
 * MOTECH_ERR_NOT_FOUND before JOINED. A datagram holds fewer commands while a seat has submitted
 * fewer.
 */
[[nodiscard]] int motech_session_flush(MoTechSession *session, uint64_t tick);
/**
 * Reads a received command.
 * @behavior Writes the command of a participant for a tick.
 * @invariant Returns MOTECH_ERR_NOT_FOUND when it did not arrive or is too old. The seat reads 0.
 */
[[nodiscard]] int motech_session_command(const MoTechSession *session,
                                         MoTechParticipantId participant, uint64_t tick,
                                         MoTechMoveCmd *out);
/**
 * Hands a host the commands it collected itself, such as those of its bots.
 * @behavior Stores the command for the broadcast of its tick.
 * @invariant A client, or a tick that was already sent, returns MOTECH_ERR_INVALID. An inactive
 * participant returns MOTECH_ERR_NOT_FOUND and another command for a stored tick
 * MOTECH_ERR_EXISTS.
 */
[[nodiscard]] int motech_session_provide(MoTechSession *session, MoTechParticipantId participant,
                                         uint64_t tick, const MoTechMoveCmd *cmd);
/**
 * The time a participant was viewing when it acted, for a rewind on the host.
 * @behavior Applies motech_action_view_time to a received timed command and the view time of its
 * bundle.
 * @invariant Returns MOTECH_ERR_NOT_FOUND when the command is unknown or not timed. The value comes
 * from the peer, so the rewind still limits it.
 */
[[nodiscard]] int motech_session_action_view(const MoTechSession *session,
                                             MoTechParticipantId participant, uint64_t tick,
                                             MoTechTickTime *out);
/**
 * Builds the REMOTE_NET controller of a session.
 * @behavior Writes a controller whose fill reads motech_session_command.
 * @invariant The controller is valid as long as the session.
 */
[[nodiscard]] int motech_session_controller(MoTechSession *session, MoTechController *out);
/**
 * Sends the state hash of a tick, in LOCKSTEP and ROLLBACK.
 * @behavior Sends the hash to every peer, which receives it as a `HASH` event.
 * @invariant PREDICT returns MOTECH_ERR_UNSUPPORTED. A client returns MOTECH_ERR_NOT_FOUND before
 * JOINED.
 */
[[nodiscard]] int motech_session_send_hash(MoTechSession *session, uint64_t tick, uint64_t hash);

/**
 * Publishes the world after a tick, on a PREDICT host.
 * @behavior Reads the live entities once and sends each due peer one snapshot as a delta against
 * the last one that it acknowledged. The snapshot also carries the full state of the participants
 * of that peer. An entity that does not fit gains priority until it does.
 * @invariant A snapshot fits one datagram. A peer above its byte limit, or with more than 5 percent
 * loss, gets fewer snapshots and never coarser ones. The tick UINT64_MAX returns
 * MOTECH_ERR_INVALID, since no tick could follow it, and so does a client. Another tier returns
 * MOTECH_ERR_UNSUPPORTED.
 */
[[nodiscard]] int motech_session_publish(MoTechSession *session, uint64_t tick);
/**
 * Reads the host state of a local participant, on a PREDICT client.
 * @behavior Writes the newest state with its tick, for motech_rollback_reconcile.
 * @invariant `state` holds participant_state_bytes. Returns MOTECH_ERR_NOT_FOUND before the first
 * one and MOTECH_ERR_UNSUPPORTED on a host or another tier.
 */
[[nodiscard]] int motech_session_owner_state(const MoTechSession *session,
                                             MoTechParticipantId participant, uint64_t *tick,
                                             void *state);
/**
 * The time at which to draw remote entities, on a PREDICT client.
 * @behavior Writes a time one to four snapshot intervals in the past, by the measured jitter.
 * `alpha` is the part of a step since the last tick.
 * @invariant The time never falls. It is the value a seat reports in its next submit. An `alpha`
 * outside 0 to 1 returns MOTECH_ERR_INVALID, a host or another tier MOTECH_ERR_UNSUPPORTED and a
 * client without a snapshot MOTECH_ERR_NOT_FOUND.
 */
[[nodiscard]] int motech_session_view_time(MoTechSession *session, double alpha,
                                           MoTechTickTime *out);

/**
 * One remote entity around a view time.
 * @behavior Gives its identity, the states before and after the time and the blend from 0 to 1.
 * @invariant The views stay valid until the next pump. `newer` equals `older` for an entity that
 * ends or that has no later state.
 */
typedef struct MoTechEntityView {
    MoTechEntityRef entity;
    float blend;
    const void *older;
    const void *newer;
} MoTechEntityView;

/**
 * Reads the remote entities at a time.
 * @behavior Writes up to `capacity` views in rising id order and returns their count.
 * @invariant A capacity below the count returns MOTECH_ERR_FULL and MOTECH_ENTITY_MAX always fits.
 * Returns 0 before the first snapshot. A host or another tier returns MOTECH_ERR_UNSUPPORTED.
 */
[[nodiscard]] int motech_session_entities(const MoTechSession *session, const MoTechTickTime *time,
                                          MoTechEntityView *out, uint32_t capacity);
/**
 * Appends a lasting world change, on a PREDICT host.
 * @behavior Sends the entry to every peer in order, and a late joiner gets it inside the baseline.
 * @invariant A size above MOTECH_LOG_ENTRY_MAX_BYTES returns MOTECH_ERR_INVALID, and so does a
 * client. Another tier returns MOTECH_ERR_UNSUPPORTED. The host applies the change itself. Each
 * client applies it through log_apply once.
 */
[[nodiscard]] int motech_session_log_append(MoTechSession *session, uint32_t kind, const void *data,
                                            size_t size);
/**
 * Reads the link of a peer.
 * @behavior Writes the transport statistics of the peer.
 * @invariant An unknown peer returns MOTECH_ERR_NOT_FOUND.
 */
[[nodiscard]] int motech_session_peer_stats(const MoTechSession *session, uint32_t peer,
                                            MoTechNetPeerStats *out);

#endif

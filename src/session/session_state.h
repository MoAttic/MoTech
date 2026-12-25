#ifndef MOTECH_SESSION_STATE_H
#define MOTECH_SESSION_STATE_H

#include "internal.h"

/*
 * The state of one session, shared by session.c, session_play.c and handshake.c only.
 */

/** The sizes of the event queue and of the peer links. */
enum {
    MOTECH_SESSION_EVENT_QUEUE = 512,
    /* The most events that one packet or one call can cause. A new packet waits for this room. */
    MOTECH_SESSION_EVENT_BURST = 80,
    /* Peer slot 0 is the link of a client to its host. A host uses slots 1 to max_peers. */
    MOTECH_SESSION_SLOTS = MOTECH_SESSION_PEERS_MAX + 1
};

/** How far a link has come through the handshake. */
typedef enum MoTechLinkState {
    MOTECH_LINK_FREE = 0,
    MOTECH_LINK_CONNECTING, /* a client waits for CONNECT */
    MOTECH_LINK_GREETING,   /* HELLO is on its way */
    MOTECH_LINK_LOADING,    /* welcomed, READY is still missing */
    MOTECH_LINK_READY
} MoTechLinkState;

/** One connection with its pacing. */
typedef struct MoTechLink {
    MoTechLinkState state;
    uint32_t transport;
    MoTechNetPeerId net_id;
    bool doomed; /* a reliable send failed, the next pump drops it */
    double credit;
    double credit_time;
    double loss_time;
    uint32_t interval_scale;
    uint64_t next_snapshot;
    int32_t margin;
    bool has_margin;
} MoTechLink;

/** The commands that one local seat of a client submitted. */
typedef struct MoTechSeatHistory {
    MoTechSeatCommands recent;
    uint64_t newest;
    uint32_t count;
} MoTechSeatHistory;

/** What only a client keeps. */
typedef struct MoTechClientState {
    uint32_t slot;
    uint64_t match_seed;
    uint64_t start_tick;
    double welcome_time;
    bool queried;
    MoTechSeatHistory seats[MOTECH_PEER_SEATS_MAX];
    uint32_t repeats;
    uint32_t ack;
    uint32_t ack_bits;
    bool has_snapshot;
    uint64_t snapshot_tick;
    uint64_t flushed_at_snapshot;
    uint64_t flushed;
    MoTechTickTime view_floor; /* the latest view time given out */
    MoTechSteeredClock clock;
} MoTechClientState;

/** One session: a host with up to 16 peers, or a client with its link to a host. */
struct MoTechSession {
    MoTechSessionConfig config;
    const MoTechNetApi *transports[MOTECH_SESSION_TRANSPORTS_MAX];
    char name[MOTECH_SESSION_NAME_BYTES];
    uint8_t match_digest[MOTECH_SESSION_DIGEST_BYTES];
    MoTechSessionEvent events[MOTECH_SESSION_EVENT_QUEUE];
    uint32_t event_head;
    uint32_t event_count;
    MoTechParticipant records[MOTECH_PARTICIPANT_MAX];
    uint64_t active;
    uint32_t max_participants;
    uint32_t snapshot_ticks;
    MoTechLink links[MOTECH_SESSION_SLOTS];
    MoTechCommandStore *store;
    MoTechWorldLog *log;              /* PREDICT only */
    MoTechSnapshotSender *sender;     /* PREDICT host only */
    MoTechSnapshotReceiver *receiver; /* PREDICT client only */
    uint64_t next_tick;               /* host: the first tick that was not sent */
    double step_time;                 /* host: when next_tick last moved */
    bool started;                     /* host: the first flush happened */
    MoTechClientState client;
};

/*
 * The longest wait in ticks that a join believes, 17 minutes at 1000 Hz. It stays far inside half
 * of the 32 bit tick range of the wire.
 */
static constexpr uint64_t MOTECH_SESSION_WAIT_TICKS_MAX = 1u << 20;

/**
 * Turns a count of ticks that came from a transport or a clock into a whole number. Not a number
 * and values below 0 give 0, and longer waits give MOTECH_SESSION_WAIT_TICKS_MAX.
 */
static inline uint64_t motech_session_whole_ticks(double ticks) {
    if (!(ticks > 0.0)) {
        return 0;
    }
    return ticks < (double)MOTECH_SESSION_WAIT_TICKS_MAX ? (uint64_t)ticks
                                                         : MOTECH_SESSION_WAIT_TICKS_MAX;
}

/** The tick `more` ticks after a tick, stopping at the last one instead of wrapping. */
static inline uint64_t motech_session_tick_after(uint64_t tick, uint64_t more) {
    return tick > UINT64_MAX - more ? UINT64_MAX : tick + more;
}

/* ---- session.c ---- */

/** Appends an event. The callers keep MOTECH_SESSION_EVENT_BURST places free. */
void motech_session_emit(MoTechSession *session, const MoTechSessionEvent *event);
/** Sends one payload to a link. A failed reliable send dooms the link. */
int motech_session_send(MoTechSession *session, uint32_t slot, uint32_t channel, const void *data,
                        size_t size);
/** Sends one payload to every welcomed peer of a host. */
void motech_session_broadcast(MoTechSession *session, uint32_t channel, const void *data,
                              size_t size);
/** Host: disconnects a peer with a code, frees its participants and reports PEER_LEFT. */
void motech_session_remove_peer(MoTechSession *session, uint32_t slot, uint32_t reason,
                                uint32_t detail);
/** Client: ends the join or the match and reports REFUSED or PEER_LEFT. */
void motech_session_end_join(MoTechSession *session, uint32_t reason, uint32_t detail);
/** Stores or removes a record and reports PARTICIPANT. A host also announces it. */
void motech_session_apply_record(MoTechSession *session, const MoTechParticipant *record,
                                 uint64_t tick, bool removed);
/** The participant of a seat of a peer, or MOTECH_PARTICIPANT_NONE. */
MoTechParticipantId motech_session_seat_participant(const MoTechSession *session, uint32_t slot,
                                                    uint32_t seat);
/** The mask of the participants of a peer. */
uint64_t motech_session_owned(const MoTechSession *session, uint32_t slot);
/** Client: completes the join once the map and the baseline are here. */
void motech_session_joined(MoTechSession *session);

/* ---- handshake.c: each handler returns MOTECH_ERR_FORMAT for a bad payload ---- */

/** Client: sends HELLO on a new connection. */
void motech_session_send_hello(MoTechSession *session);
/** Host: checks a HELLO, then refuses the peer or welcomes it. */
int motech_session_on_hello(MoTechSession *session, uint32_t slot, const uint8_t *data,
                            size_t size);
/** Client: takes the seats, the seed and the participant map. */
int motech_session_on_welcome(MoTechSession *session, const uint8_t *data, size_t size);
/** Client: takes a changed participant record. */
int motech_session_on_participant(MoTechSession *session, const uint8_t *data, size_t size);
/** Host: marks a peer ready for snapshots. */
int motech_session_on_ready(MoTechSession *session, uint32_t slot, size_t size);
/** Announces a changed record to every welcomed peer. */
void motech_session_announce(MoTechSession *session, const MoTechParticipant *record, uint64_t tick,
                             bool removed);
/** Reads a HASH payload of a peer and reports it. */
int motech_session_on_hash(MoTechSession *session, uint32_t peer, const uint8_t *data, size_t size);
/** Host: answers a LAN query. A malformed query gets no answer. */
void motech_session_on_query(MoTechSession *session, uint32_t transport,
                             const MoTechNetEvent *event);
/** Client: reports the answer of a host. */
void motech_session_on_answer(MoTechSession *session, const MoTechNetEvent *event);

/* ---- session_play.c ---- */

/** Host: stores the commands of a peer and takes its acknowledgements. */
int motech_session_on_bundle(MoTechSession *session, uint32_t slot, const uint8_t *data,
                             size_t size);
/** Client: stores the commands of all participants for one tick. */
int motech_session_on_command_set(MoTechSession *session, const uint8_t *data, size_t size);
/** Client: decodes a snapshot and steers the clock. */
int motech_session_on_snapshot(MoTechSession *session, const uint8_t *data, size_t size);
/** Client: feeds the world log and joins once the baseline is complete. */
int motech_session_on_log(MoTechSession *session, const uint8_t *data, size_t size);

#endif

#ifndef MOTECH_SESSION_INTERNAL_H
#define MOTECH_SESSION_INTERNAL_H

#include "motech/session.h"

/*
 * Private seams of the session module. No game includes this file.
 *
 * Every number on the wire is little endian. The first byte of each payload is a MoTechWireKind.
 * A decoder refuses a short payload, trailing bytes and any value outside its range with
 * MOTECH_ERR_FORMAT, and the session then drops the peer with PROTOCOL.
 */

/** The payload kinds. The comment names the channel and the layout after the kind byte. */
typedef enum MoTechWireKind {
    /* RELIABLE, client: u16 abi major, u16 abi minor, u8 tier, u64 ticks, u64 period_ns,
     * pack digest 32, match digest 32, u64 seat mask, name 32. */
    MOTECH_WIRE_HELLO = 1,
    /* RELIABLE, host: u8 peer slot, 64 bytes seat participants, u64 match seed, u64 start tick,
     * u8 max participants, u8 snapshot ticks, u8 count, count records of 4 bytes. */
    MOTECH_WIRE_WELCOME = 2,
    /* RELIABLE, host: u64 tick, record of 4 bytes, u8 removed. */
    MOTECH_WIRE_PARTICIPANT = 3,
    /* RELIABLE, client: no body. The baseline is loaded, so the host may send snapshots. */
    MOTECH_WIRE_READY = 4,
    /* PREDICT on UNRELIABLE, other tiers on RELIABLE with count 1. See motech_bundle_encode. */
    MOTECH_WIRE_BUNDLE = 5,
    /* RELIABLE, host of LOCKSTEP and ROLLBACK. See motech_command_set_encode. */
    MOTECH_WIRE_COMMAND_SET = 6,
    /* SEQUENCED, host of PREDICT. See motech_snapshot_encode. */
    MOTECH_WIRE_SNAPSHOT = 7,
    /* RELIABLE, both: u64 tick, u64 hash. */
    MOTECH_WIRE_HASH = 8,
    /* RELIABLE, host: u32 entry number from 1, u32 kind, the data. */
    MOTECH_WIRE_LOG_ENTRY = 9,
    /* RELIABLE, host: u32 newest entry covered, u32 total size, u32 offset, the bytes. Every client
     * gets at least one chunk, with total size 0 for an empty log. */
    MOTECH_WIRE_BASELINE = 10,
    /* Connectionless, client: match digest 32, pack digest 32, zeros up to MOTECH_QUERY_BYTES. */
    MOTECH_WIRE_QUERY = 11,
    /* Connectionless, host: name 32, u8 participants, u8 max participants, u8 same rules, u8 needs
     * passphrase. It is shorter than the query. */
    MOTECH_WIRE_ANSWER = 12
} MoTechWireKind;

/** The padded size of a query and the largest piece of a baseline in one message. */
enum { MOTECH_QUERY_BYTES = 128, MOTECH_BASELINE_CHUNK_BYTES = 60000 };

/** Sends one payload to a peer slot on a channel. The session lends it to the world log. */
typedef struct MoTechWireSink {
    void *self;
    int (*send)(void *self, uint32_t peer, uint32_t channel, const void *data, size_t size);
} MoTechWireSink;

/* ---- commands.c, slice 3 ---- */

/** The recent commands of one seat, the newest first. */
typedef struct MoTechSeatCommands {
    MoTechTickTime view; /* at the end of the sampling interval of the newest tick */
    MoTechMoveCmd cmds[MOTECH_SESSION_COMMANDS_MAX];
} MoTechSeatCommands;

/** One datagram of a client: `count` consecutive ticks down from `newest` for each seat. */
typedef struct MoTechBundle {
    uint64_t newest;
    uint32_t ack;      /* newest snapshot sequence received, 0 for none */
    uint32_t ack_bits; /* bit n set when snapshot ack - 1 - n arrived */
    uint64_t seat_mask;
    uint32_t count;
    MoTechSeatCommands seats[MOTECH_PEER_SEATS_MAX];
} MoTechBundle;

/**
 * Encodes a bundle: kind, u64 seat mask, u8 count, u32 newest tick, u32 ack, u32 ack bits. Each seat
 * in the mask adds u32 view tick, u8 view fraction and its commands. A command is a u16 change mask
 * and then each changed member in declaration order. Bit 0 is buttons, 1 to 4 the axes, 5 yaw, 6
 * pitch, 7 impulse, 8 action_fraction, 9 flags and 10 to 13 the title bytes. The first command
 * differs from zeros and each later one from the command before it. tick and seat are implied. When
 * the bundle does not fit it lowers `count`, down to MOTECH_SESSION_COMMANDS_MIN or the given
 * count. Seats that do not fit even so give MOTECH_ERR_FULL, and motech_bundle_seats picks fewer.
 */
int motech_bundle_encode(const MoTechBundle *bundle, uint8_t *out, size_t capacity, size_t *size);
/**
 * Encodes the first seats of `seats` that fit one payload and leaves their mask in
 * bundle->seat_mask. The caller sends the payload and asks again for the seats that are left. The
 * result is that of motech_bundle_encode.
 */
int motech_bundle_seats(MoTechBundle *bundle, uint64_t seats, uint8_t *out, size_t capacity,
                        size_t *size);
/** Decodes a bundle and widens its ticks around `reference`. Each command passes the checks of
 * motech_move_cmd_read. */
int motech_bundle_decode(const void *data, size_t size, uint64_t reference, MoTechBundle *out);
/** Picks how many commands to repeat from the measured loss, one step per call. */
uint32_t motech_bundle_repeats(uint32_t current, float loss);

/** The commands of all participants for one tick, as the host fixed them. */
typedef struct MoTechCommandSet {
    uint64_t tick;
    uint64_t mask;
    MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX];
} MoTechCommandSet;

/** Encodes a set: kind, u64 tick, u64 mask, then one change mask command per bit against zeros. */
int motech_command_set_encode(const MoTechCommandSet *set, uint8_t *out, size_t capacity,
                              size_t *size);
/** Decodes a set. */
int motech_command_set_decode(const void *data, size_t size, MoTechCommandSet *out);

/** One stored command with the view time of its action. */
typedef struct MoTechStoredCommand {
    MoTechMoveCmd cmd;   /* seat 0 */
    MoTechTickTime view; /* result of motech_action_view_time */
    bool has_view;
} MoTechStoredCommand;

/** The commands of the last 256 ticks for every participant. */
typedef struct MoTechCommandStore MoTechCommandStore;

/** Creates an empty store, or returns nullptr. */
MoTechCommandStore *motech_command_store_create(void);
/** Frees a store. */
void motech_command_store_destroy(MoTechCommandStore *store);
/** Stores a command. The first one for a tick stays, and a later different one gives
 * MOTECH_ERR_EXISTS. A tick that left the store gives MOTECH_ERR_READONLY. */
int motech_command_store_put(MoTechCommandStore *store, MoTechParticipantId participant,
                             uint64_t tick, const MoTechStoredCommand *command);
/** Drops the commands of a participant from tick `from` on. */
void motech_command_store_forget(MoTechCommandStore *store, MoTechParticipantId participant,
                                 uint64_t from);
/** Finds a command, or returns nullptr. */
const MoTechStoredCommand *motech_command_store_find(const MoTechCommandStore *store,
                                                     MoTechParticipantId participant,
                                                     uint64_t tick);

/* ---- snapshot.c and snapshot_receive.c, slice 4 ---- */

/**
 * Tells whether a snapshot sequence comes after another. The numbers wrap, so they compare by their
 * distance. 0 is never sent, it stands for none.
 */
static inline bool motech_sequence_newer(uint32_t sequence, uint32_t than) {
    return (int32_t)(sequence - than) > 0;
}

/** The host side of all snapshots: the entity states of the tick and what each peer confirmed. */
typedef struct MoTechSnapshotSender MoTechSnapshotSender;

/** What one snapshot is for. */
typedef struct MoTechSnapshotTarget {
    uint32_t peer;
    uint32_t log_newest;
    uint64_t owners;        /* participants driven by the peer: viewers and full states */
    int32_t command_margin; /* how early its commands arrive, in 1/256 ticks */
    uint32_t reserved;
} MoTechSnapshotTarget;

/** Creates a sender for peer slots 1 to `max_peers`, or returns nullptr. */
MoTechSnapshotSender *motech_snapshot_sender_create(const MoTechReplicationOps *ops,
                                                    const MoTechSimOps *sim, uint32_t max_peers);
/** Frees a sender. */
void motech_snapshot_sender_destroy(MoTechSnapshotSender *sender);
/** Reads every live entity once for `tick`. Returns a negative status of the title. */
int motech_snapshot_begin(MoTechSnapshotSender *sender, uint64_t tick);
/**
 * Encodes the snapshot of one peer: kind, u32 sequence from 1 that skips 0 when it wraps, u32
 * baseline sequence or 0, u32
 * tick, u32 newest log entry, i16 command margin, u8 owner count. An owner is u8 participant and
 * its state XORed with the baseline as runs: u8 zero bytes, u8 literal bytes, the literals. A bit
 * stream of entities follows, lowest bit first: 2 bit operation, 0 end, 1 update, 2 spawn, 3
 * remove, then a 10 bit id. A spawn adds 8 bit generation, 6 bit class and every field. An update
 * adds one bit per field and each changed field. Entities go by accumulated priority until the
 * payload is full.
 */
int motech_snapshot_encode(MoTechSnapshotSender *sender, const MoTechSnapshotTarget *target,
                           uint8_t *out, size_t capacity, size_t *size);
/** Marks the snapshots that a peer received. */
void motech_snapshot_ack(MoTechSnapshotSender *sender, uint32_t peer, uint32_t ack,
                         uint32_t ack_bits);
/** Forgets a peer, so its next snapshot has no baseline. */
void motech_snapshot_forget(MoTechSnapshotSender *sender, uint32_t peer);

/** The client side: the last snapshots, decoded. */
typedef struct MoTechSnapshotReceiver MoTechSnapshotReceiver;

/** The header of a decoded snapshot. */
typedef struct MoTechSnapshotHead {
    uint64_t tick;
    uint32_t sequence;
    uint32_t log_newest;
    int32_t command_margin;
    uint32_t ack_bits; /* for the next bundle, with sequence as its ack */
} MoTechSnapshotHead;

/** Creates a receiver, or returns nullptr. */
MoTechSnapshotReceiver *motech_snapshot_receiver_create(const MoTechReplicationOps *ops,
                                                        const MoTechSimOps *sim);
/** Frees a receiver. */
void motech_snapshot_receiver_destroy(MoTechSnapshotReceiver *receiver);
/** Names a tick near the first snapshot, so that its 32 bit tick widens past a wrap. */
void motech_snapshot_anchor(MoTechSnapshotReceiver *receiver, uint64_t tick);
/** Decodes a snapshot. An unknown baseline gives MOTECH_ERR_NOT_FOUND, and the packet is skipped
 * without an ack. */
int motech_snapshot_decode(MoTechSnapshotReceiver *receiver, const void *data, size_t size,
                           MoTechSnapshotHead *out);
/** Implements motech_session_owner_state. */
int motech_snapshot_owner(const MoTechSnapshotReceiver *receiver, MoTechParticipantId participant,
                          uint64_t *tick, void *state);
/** Implements motech_session_entities. */
int motech_snapshot_entities(const MoTechSnapshotReceiver *receiver, const MoTechTickTime *time,
                             MoTechEntityView *out, uint32_t capacity);

/* ---- world_log.c, slice 5 ---- */

/** The world log of one side. */
typedef struct MoTechWorldLog MoTechWorldLog;

/** Creates a log, or returns nullptr. */
MoTechWorldLog *motech_world_log_create(const MoTechReplicationOps *ops, MoTechWireSink sink);
/** Frees a log. */
void motech_world_log_destroy(MoTechWorldLog *log);
/** Host: numbers an entry and sends it to each peer of `peer_mask`, bit n for slot n. */
int motech_world_log_append(MoTechWorldLog *log, uint32_t peer_mask, uint32_t kind,
                            const void *data, size_t size);
/** Host: sends the baseline of all entries so far to one new peer. */
int motech_world_log_welcome(MoTechWorldLog *log, uint32_t peer);
/** Client: takes a LOG_ENTRY or BASELINE payload. Returns 1 when the baseline just became complete,
 * else 0. A gap in the numbers gives MOTECH_ERR_FORMAT. */
int motech_world_log_receive(MoTechWorldLog *log, const void *data, size_t size);
/** The number of the newest entry sent or applied. */
uint32_t motech_world_log_newest(const MoTechWorldLog *log);

/* ---- clock.c, slice 2 ---- */

/** The steered clock of a client. A zeroed clock runs at the base rate from its first update. */
typedef struct MoTechSteeredClock {
    double base;
    double value;
    double rate;
    bool started;
} MoTechSteeredClock;

/** Moves the clock to a base time and returns its value, which never falls. */
double motech_steered_clock_at(MoTechSteeredClock *clock, double base);
/** Sets the rate from the command margin in 1/256 ticks, aimed at 1 to 2 ticks and limited by
 * MOTECH_SESSION_STEER_MAX_PER_1000. */
void motech_steered_clock_steer(MoTechSteeredClock *clock, int32_t margin);

/* ---- handshake.c, slice 2 ---- */

/** The match digest: SHA-256 of the text "motech.match.2", u8 tier, u64 reduced ticks, u64 reduced
 * period, the title digest and the replication digest or 32 zeros. */
void motech_match_digest(const MoTechMatchRules *rules, const MoTechReplicationOps *replication,
                         uint8_t out[MOTECH_SESSION_DIGEST_BYTES]);

#endif

#ifndef MOTECH_CONFORMANCE_TOY_H
#define MOTECH_CONFORMANCE_TOY_H

#include "motech/conformance.h"
#include "motech/shared_random.h"

/*
 * Private seams of the conformance library: the toy world that the netplay checks step, the shared
 * check recorder and the measured netplay run. No game includes this file.
 */

#define MOTECH_TOY_PARTICIPANTS 16u
#define MOTECH_TOY_BALLS 8u
#define MOTECH_TOY_LOG_MAX 64u
/* The kind of a world log entry that adds one wall. Its data is one u32, little endian. */
#define MOTECH_TOY_LOG_WALL 1u

/** The buttons of the toy. */
typedef enum MoTechToyButton : uint32_t {
    MOTECH_TOY_REACH = 1,
    MOTECH_TOY_THROW = 2
} MoTechToyButton;

/** One toy participant. Its canonical state is these six members, little endian. */
typedef struct MoTechToyPlayer {
    int32_t x;
    int32_t y;
    uint32_t yaw;
    int32_t stamina;
    uint32_t score;
    uint32_t cooldown;
} MoTechToyPlayer;

/** One thrown ball, live while life is above 0. */
typedef struct MoTechToyBall {
    int32_t x;
    int32_t y;
    int32_t vx;
    int32_t vy;
    uint32_t owner;
    uint32_t life;
    uint32_t generation;
} MoTechToyBall;

/**
 * The toy world, a game of tag: integer movement, one instant reach, one thrown ball, keyed spread
 * and one authority draw per tick. The members after `walls` are seams of a check and never saved.
 */
typedef struct MoTechToy {
    MoTechSharedRandom shared;
    uint64_t active; /* the participants of the last step */
    uint32_t pickup; /* the authority draw of the last step */
    MoTechToyPlayer players[MOTECH_TOY_PARTICIPANTS];
    MoTechToyBall balls[MOTECH_TOY_BALLS];
    int32_t hit_x[MOTECH_TOY_PARTICIPANTS]; /* the hit volumes, which a rewind moves */
    int32_t hit_y[MOTECH_TOY_PARTICIPANTS];
    uint32_t wall_count;
    uint32_t walls[MOTECH_TOY_LOG_MAX];
    MoTechRollback *lag; /* rewinds the reach when set, with `view` */
    int (*view)(void *user, MoTechParticipantId id, uint64_t tick, MoTechTickTime *out);
    void *view_user;
    int (*probe)(void *user); /* runs inside each step, after the moves */
    void *probe_user;
    bool rogue_move; /* makes step_move draw from the authority stream */
    int fault;       /* the first refusal of a restore */
    MoTechStatePart part;
} MoTechToy;

/** Spawns a fresh world from a seed. The seams stay. */
void motech_toy_reset(MoTechToy *toy, uint64_t seed);
/** The simulation table of the toy, with the callbacks of all three tiers. */
MoTechSimOps motech_toy_sim_ops(MoTechToy *toy);
/** The lag compensation table of the toy. */
MoTechLagOps motech_toy_lag_ops(MoTechToy *toy);
/** The replication table of the toy. */
MoTechReplicationOps motech_toy_replication_ops(MoTechToy *toy);
/** A BOT_AI controller that fills the scripted command of the toy. */
MoTechController motech_toy_controller(MoTechToy *toy);
/** The scripted command of a participant for a tick. Equal inputs give equal commands. */
void motech_toy_command(uint64_t seed, MoTechParticipantId id, uint64_t tick, MoTechMoveCmd *out);

/** Counts one check and keeps the first failure text. */
void motech_toy_expect(MoTechConformance *report, bool ok, const char *expr, int line);
/** MOTECH_OK for a report without a failure, else MOTECH_ERR_CONTRACT. */
int motech_toy_verdict(const MoTechConformance *report);

/** The part of motech_conformance_physics for joints between bodies, contacts and compounds. */
void motech_conformance_bodies(MoTechConformance *report, const MoTechPhysicsApi *api);

/** Runs one tick, so the changes that wait for it apply. The pause stays as it was. */
void motech_toy_settle(MoTechConformance *report, MoTechEngine *engine);

#define MOTECH_TOY_EXPECT(report, cond) motech_toy_expect((report), (cond), #cond, __LINE__)

/* A host and one peer for every toy participant. */
#define MOTECH_TOY_NODES (MOTECH_TOY_PARTICIPANTS + 1u)

/** One machine of a toy match: its endpoint, its world, its session and what its events said. */
typedef struct MoTechToyNode {
    MoTechNetApi api;
    MoTechToy toy;
    MoTechSimOps sim;
    MoTechReplicationOps replication;
    MoTechSession *session;
    uint32_t joined;
    uint32_t refused;
    uint32_t left;         /* PEER_LEFT events */
    uint32_t peers_joined; /* PEER_JOINED events */
    uint32_t hosts_found;
    uint32_t reason; /* of the last REFUSED or PEER_LEFT */
    uint32_t hashes; /* HASH events */
    uint32_t errors; /* pumps that failed */
    uint64_t hash;   /* of the last HASH event */
    MoTechHostInfo found;
} MoTechToyNode;

/** A match over one loopback network. Node 0 is the host. */
typedef struct MoTechToyMatch {
    MoTechNetLoopback *network;
    MoTechTickRate rate;
    uint64_t frames;
    uint32_t nodes;
    MoTechToyNode node[MOTECH_TOY_NODES];
} MoTechToyMatch;

/** Creates a match of `nodes` endpoints over a link, or returns nullptr. */
MoTechToyMatch *motech_toy_match_create(const MoTechNetLoopbackConfig *link, MoTechTickRate rate,
                                        uint32_t nodes);
/** Destroys every session and the network. A null match is ignored. */
void motech_toy_match_destroy(MoTechToyMatch *match);
/** The config of a node: a host for node 0, else a client with one seat. */
MoTechSessionConfig motech_toy_match_config(MoTechToyMatch *match, uint32_t node, uint32_t tier);
/** Opens the first transport of the config, creates the session and, on a client, joins node 0. */
int motech_toy_match_start(MoTechToyMatch *match, uint32_t node, const MoTechSessionConfig *config);
/** Destroys the session of a node and closes its endpoint. */
void motech_toy_match_stop(MoTechToyMatch *match, uint32_t node);
/** Lets one tick of time pass, pumps every session and takes its events. */
void motech_toy_match_step(MoTechToyMatch *match);
/** The facts of the match of a node, or false before it joined. */
bool motech_toy_match_info(const MoTechToyMatch *match, uint32_t node, MoTechMatchInfo *out);
/** The address of the host. */
MoTechNetAddress motech_toy_match_address(void);

/** What a netplay run measured. */
typedef struct MoTechNetplayResult {
    uint64_t hash;             /* of the last compared tick, the host state digest in PREDICT */
    uint64_t bytes_per_second; /* the busiest peer, payload and overhead sent by the host */
    uint64_t largest_datagram; /* payload bytes of the largest datagram of the host */
    uint64_t ticks;            /* host ticks stepped */
} MoTechNetplayResult;

/** motech_conformance_netplay with its measurements. */
int motech_netplay_run(MoTechConformance *report, const MoTechConformanceSoak *soak,
                       MoTechNetplayResult *result);
/** The first part of motech_conformance_run_all: every check of the engine and its plugins. */
void motech_modules_run_all(MoTechConformance *report, MoTechEngine *engine,
                            const char *scratch_dir);
/** The other part of motech_conformance_run_all: every netplay check and one short soak. */
void motech_netplay_run_all(MoTechConformance *report, MoTechEngine *engine);
/** motech_conformance_controllers on the toy world and its scripted bot. */
void motech_controllers_run_all(MoTechConformance *report);

#endif

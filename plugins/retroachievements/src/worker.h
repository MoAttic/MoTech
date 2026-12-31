#ifndef MOTECH_RETROACHIEVEMENTS_WORKER_H
#define MOTECH_RETROACHIEVEMENTS_WORKER_H

#include <rc_client.h>

#include "motech_retroachievements.h"
#include "store.h"

/** The worker: one thread that does every request and every write, so the game does neither. */
typedef struct MoTechRaWorker MoTechRaWorker;

/** What a message asks of the worker, or what the worker tells the game thread. */
typedef enum MoTechRaKind {
    MOTECH_RA_CALL,         /* a request of rcheevos, and its answer on the way back */
    MOTECH_RA_UNLOCK,       /* an earned unlock, and the unlock again when the service refused it */
    MOTECH_RA_ACCOUNT,      /* the player who is signed in from now on, or nobody */
    MOTECH_RA_SESSION_LOST, /* the service refused the token of the account */
    MOTECH_RA_DISK_FAILED   /* a file could not be written */
} MoTechRaKind;

/** One message between the two threads. The same memory carries a call and its answer. */
typedef struct MoTechRaMessage {
    struct MoTechRaMessage *next;
    MoTechRaKind kind;
    char *url;
    char *body;
    char *content_type;
    rc_client_server_callback_t callback;
    void *callback_data;
    MoTechRetroAchievementsResponse response;
    MoTechRaUnlock unlock;
    MoTechRaAccount account;
    bool keep; /* the account goes to the disk */
    char reason[MOTECH_OBSERVER_TEXT_BYTES];
} MoTechRaMessage;

/** What a worker starts with. It takes the unlocks of the ledger and copies the rest. */
typedef struct MoTechRaWorkerSetup {
    MoTechRaStore store;
    MoTechRetroAchievementsHttp http;
    MoTechRaLedger ledger;
    char content[MOTECH_RA_HASH_BYTES];
    char agent[MOTECH_OBSERVER_TEXT_BYTES];
} MoTechRaWorkerSetup;

/** Starts the thread. Returns nullptr when that fails, and then the ledger stays with the caller.
 */
MoTechRaWorker *motech_ra_worker_start(const MoTechRaWorkerSetup *setup);

/** Ends the running request, writes what waits for the disk and joins the thread. Every call that
 * is left comes back as failed. */
void motech_ra_worker_stop(MoTechRaWorker *worker);

/** Frees a stopped worker. */
void motech_ra_worker_free(MoTechRaWorker *worker);

/** Makes an empty message of a kind, or returns nullptr. */
MoTechRaMessage *motech_ra_message(MoTechRaKind kind);

/** Wipes and frees a message with all it holds. */
void motech_ra_message_free(MoTechRaMessage *message);

/** Hands a message to the worker, which owns it from then on. Returns at once. */
void motech_ra_worker_give(MoTechRaWorker *worker, MoTechRaMessage *message);

/** Takes the oldest message of the worker, or returns nullptr. The caller frees it. */
MoTechRaMessage *motech_ra_worker_take(MoTechRaWorker *worker);

/** Counts the unlocks that the service lacks, and tells whether the last request reached it. */
void motech_ra_worker_status(MoTechRaWorker *worker, uint32_t *unsent, bool *online);

/** Tells whether an HTTP status means that the service was not reached and may be asked again. */
bool motech_ra_unreached(int status);

#endif

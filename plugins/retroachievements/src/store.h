#ifndef MOTECH_RETROACHIEVEMENTS_STORE_H
#define MOTECH_RETROACHIEVEMENTS_STORE_H

#include <stddef.h>

#include "ledger.h"

/** The bytes of a sign in token with its end. */
constexpr size_t MOTECH_RA_TOKEN_BYTES = 256;

/** The bytes of a path of the plugin with its end. */
constexpr size_t MOTECH_RA_PATH_BYTES = 1024;

/** A stored sign in. It has a token and never a password. An empty player is signed out. */
typedef struct MoTechRaAccount {
    char player[MOTECH_OBSERVER_NAME_BYTES];
    char token[MOTECH_RA_TOKEN_BYTES];
} MoTechRaAccount;

/** The three files of the plugin: the sign in, the unlocks and the last set of the content. */
typedef struct MoTechRaStore {
    const MoTechFs *fs;
    char account[MOTECH_RA_PATH_BYTES];
    char ledger[MOTECH_RA_PATH_BYTES];
    char set[MOTECH_RA_PATH_BYTES];
} MoTechRaStore;

/** Overwrites a secret so that no copy of it stays in memory. */
void motech_ra_wipe(void *bytes, size_t size);

/** Names the files in a folder and makes the folder. */
int motech_ra_store_open(MoTechRaStore *store, const MoTechFs *fs, const char *folder,
                         const char *content);

/** Reads the stored sign in. Without one the account is empty. */
int motech_ra_store_read_account(const MoTechRaStore *store, MoTechRaAccount *account);

/** Keeps a sign in, or deletes the stored one when the account is empty. */
int motech_ra_store_write_account(const MoTechRaStore *store, const MoTechRaAccount *account);

/** Reads the unlocks into an empty ledger. Without a file it stays empty. */
int motech_ra_store_read_ledger(const MoTechRaStore *store, MoTechRaLedger *ledger);

/** Writes the unlocks in one step. */
int motech_ra_store_write_ledger(const MoTechRaStore *store, const MoTechRaLedger *ledger);

/** Reads the last set as the service sent it. The caller frees it. */
int motech_ra_store_read_set(const MoTechRaStore *store, char **text, size_t *size);

/** Keeps a set as the service sent it. */
int motech_ra_store_write_set(const MoTechRaStore *store, const char *text, size_t size);

#endif

#ifndef MOTECH_RETROACHIEVEMENTS_LEDGER_H
#define MOTECH_RETROACHIEVEMENTS_LEDGER_H

#include <stddef.h>
#include <stdint.h>

#include "motech/achievement_observer.h"

/** The bytes of a content hash with its end. */
constexpr size_t MOTECH_RA_HASH_BYTES = 33;

/** The most bytes of a file of the plugin. */
constexpr size_t MOTECH_RA_FILE_MAX = (size_t)16 * 1024 * 1024;

/** One unlock of one player. sent is true once the service has it. */
typedef struct MoTechRaUnlock {
    char player[MOTECH_OBSERVER_NAME_BYTES];
    char content[MOTECH_RA_HASH_BYTES];
    uint32_t id;
    bool sent;
    int64_t when;
} MoTechRaUnlock;

/** Every unlock this machine knows, and when the next unsent one is due. Plain data: the caller
 * brings the clock and the disk. */
typedef struct MoTechRaLedger {
    MoTechRaUnlock *items;
    size_t count;
    size_t room;
    uint32_t failures;
    uint64_t due_ms;
} MoTechRaLedger;

/** Tells whether a text is short and has only printable ASCII without a quote or a backslash. */
bool motech_ra_plain(const char *text, size_t cap);

/** Copies a text that fits, or returns false and leaves an empty one. */
bool motech_ra_copy(char *out, size_t cap, const char *text);

/** Gives the wait before the next try: a second, doubled with each failure, two minutes at most. */
uint64_t motech_ra_backoff_ms(uint32_t failures);

/** Reads the text of a ledger file into an empty ledger. A refused one stays empty. */
int motech_ra_ledger_read(MoTechRaLedger *ledger, const char *text, size_t size);

/** Writes the text of a ledger file, which the caller frees. Returns nullptr without memory. */
char *motech_ra_ledger_text(const MoTechRaLedger *ledger);

/** Writes the answer that the service would give to the start of a session. The caller frees it. */
char *motech_ra_ledger_session(const MoTechRaLedger *ledger, const char *player,
                               const char *content, int64_t now);

/** Frees the unlocks of a ledger. */
void motech_ra_ledger_free(MoTechRaLedger *ledger);

/** Adds an unlock. Returns MOTECH_ERR_EXISTS when that player has it. */
int motech_ra_ledger_add(MoTechRaLedger *ledger, const MoTechRaUnlock *unlock);

/** Removes one unlock by its place. */
void motech_ra_ledger_drop(MoTechRaLedger *ledger, const MoTechRaUnlock *unlock);

/** Removes the sent unlocks of a player for one content, before the service names them anew. */
void motech_ra_ledger_forget_sent(MoTechRaLedger *ledger, const char *player, const char *content);

/** Finds the oldest unsent unlock of a player, or nullptr. */
MoTechRaUnlock *motech_ra_ledger_next(const MoTechRaLedger *ledger, const char *player);

/** Counts the unsent unlocks of a player. */
uint32_t motech_ra_ledger_unsent(const MoTechRaLedger *ledger, const char *player);

/** Gives the milliseconds until the next send, 0 when it is due and -1 when nothing waits. */
int64_t motech_ra_ledger_wait_ms(const MoTechRaLedger *ledger, const char *player, uint64_t now_ms);

/** Notes that the service was not reached. */
void motech_ra_ledger_failed(MoTechRaLedger *ledger, uint64_t now_ms);

/** Notes that the service answered, so the next unlock is due at once. */
void motech_ra_ledger_reached(MoTechRaLedger *ledger);

#endif

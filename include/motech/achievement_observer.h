#ifndef MOTECH_ACHIEVEMENT_OBSERVER_H
#define MOTECH_ACHIEVEMENT_OBSERVER_H

#include <stddef.h>
#include <stdint.h>

#include "motech/fs.h"
#include "motech/plugin.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The contract of an achievement service that judges a game by itself. The service reads
 * the memory of the game and decides every unlock, so the game reports nothing and holds no rule.
 * It is the counterpart of the sink in motech/achievement.h, which takes the unlocks that a game
 * decided. Both run side by side. An observer is no sink, so it never hides a notice of the own
 * achievements of a game. A plugin fills the table, and the engine knows no service. A game MUST
 * call the table from one thread.
 */

/* The bytes of a player name, a title and a longer text of this contract, each with its end. */
constexpr size_t MOTECH_OBSERVER_NAME_BYTES = 64;
constexpr size_t MOTECH_OBSERVER_TITLE_BYTES = 128;
constexpr size_t MOTECH_OBSERVER_TEXT_BYTES = 256;

/**
 * Read only access to the memory that a service judges.
 * @behavior read copies bytes from an address of the original machine and returns how many it
 * copied. It returns 0 for an address that the game does not serve, and then every achievement that
 * needs the address is off.
 * @invariant read changes nothing in the game. It runs only inside frame, idle and close, on the
 * thread that calls them. The addresses and the byte order are those of the definitions of the
 * service. self outlives the observer.
 */
typedef struct MoTechMemoryPeek {
    MoTechTableHeader table;
    void *self;
    uint32_t (*read)(void *self, uint32_t address, uint8_t *out, uint32_t bytes);
} MoTechMemoryPeek;

/**
 * What a game gives to the plugin that opens an observer.
 * @behavior client and version name the program to the service. content_hash is the fingerprint of
 * the original file that the player installed from, as the service defines it. The plugin keeps its
 * files in folder.
 * @invariant The texts and the tables are copied, apart from fs, which outlives the observer. The
 * plugin calls fs from a thread of its own, so its functions take calls from two threads at once.
 */
typedef struct MoTechObserverSetup {
    MoTechTableHeader table;
    const char *client;
    const char *version;
    const char *content_hash;
    const char *folder;
    const MoTechFs *fs;
    const MoTechMemoryPeek *memory;
} MoTechObserverSetup;

/**
 * What an observer does right now.
 * @behavior Names the step between a signed out player and a judged game.
 * @invariant Only MOTECH_OBSERVER_WATCHING can unlock. MOTECH_OBSERVER_WAITING tries again by
 * itself.
 */
typedef enum MoTechObserverState {
    MOTECH_OBSERVER_SIGNED_OUT = 0,
    MOTECH_OBSERVER_SIGNING_IN,
    MOTECH_OBSERVER_LOADING,
    MOTECH_OBSERVER_WATCHING,
    MOTECH_OBSERVER_NO_SET, /* the service knows no achievements for the content */
    MOTECH_OBSERVER_WAITING /* the service did not answer and nothing is stored from before */
} MoTechObserverState;

/**
 * The state of an observer for a menu.
 * @behavior Holds the player, the counts of the set and the unlocks that the service lacks yet.
 * reason is a text for the player after a failure and empty otherwise.
 * @invariant unsupported counts the achievements that are off because the game does not serve an
 * address of theirs. A game covers the whole set when it is 0 while the state is
 * MOTECH_OBSERVER_WATCHING. online tells whether the last request reached the service.
 */
typedef struct MoTechObserverStatus {
    MoTechObserverState state;
    char player[MOTECH_OBSERVER_NAME_BYTES];
    char reason[MOTECH_OBSERVER_TEXT_BYTES];
    uint32_t total;
    uint32_t unlocked;
    uint32_t unsupported;
    uint32_t unsent;
    bool cheats;
    bool online;
} MoTechObserverStatus;

/**
 * What a notice tells the player.
 * @behavior Names the event behind the texts of a notice.
 * @invariant MOTECH_OBSERVER_NOTICE_NONE is 0 and no notice has it.
 */
typedef enum MoTechObserverNoticeKind {
    MOTECH_OBSERVER_NOTICE_NONE = 0,
    MOTECH_OBSERVER_NOTICE_READY,          /* the set is loaded, title names the player */
    MOTECH_OBSERVER_NOTICE_UNLOCK,         /* an achievement was earned */
    MOTECH_OBSERVER_NOTICE_REFUSED,        /* the service refused an unlock, text says why */
    MOTECH_OBSERVER_NOTICE_SIGN_IN_FAILED, /* the player has to sign in, text says why */
    MOTECH_OBSERVER_NOTICE_MESSAGE         /* any other message of the service or the plugin */
} MoTechObserverNoticeKind;

/**
 * One message for the player, which the game draws in its own style.
 * @behavior Holds texts of its own. picture is the web address of a picture, or empty.
 * @invariant id and points are 0 for a notice about no achievement.
 */
typedef struct MoTechObserverNotice {
    MoTechObserverNoticeKind kind;
    uint32_t id;
    uint32_t points;
    char title[MOTECH_OBSERVER_TITLE_BYTES];
    char text[MOTECH_OBSERVER_TEXT_BYTES];
    char picture[MOTECH_OBSERVER_TEXT_BYTES];
} MoTechObserverNotice;

/**
 * One achievement of the loaded set.
 * @behavior Holds its texts, its points and how the player stands.
 * @invariant supported is false when the game does not serve an address it needs. when is in
 * seconds since 1970 UTC and 0 while it is locked.
 */
typedef struct MoTechObserverEntry {
    uint32_t id;
    uint32_t points;
    bool unlocked;
    bool supported;
    int64_t when;
    char title[MOTECH_OBSERVER_TITLE_BYTES];
    char goal[MOTECH_OBSERVER_TEXT_BYTES];
    char picture[MOTECH_OBSERVER_TEXT_BYTES];
} MoTechObserverEntry;

/**
 * An open observer, filled by a plugin.
 * @behavior name is the display name of the service.
 * - sign_in starts a sign in and returns at once. status tells how it went. It returns
 *   MOTECH_ERR_INVALID for a bad name or password, MOTECH_ERR_EXISTS while a player is signed in
 * and MOTECH_ERR_FULL while an earlier sign in waits for its answer.
 * - sign_out forgets the sign in. Unlocks that were not sent wait for that player.
 * - frame judges the game once. Call it after each simulation tick.
 * - idle keeps the service alive without judging. Call it in menus and while the game is paused.
 * - cheats tells whether a cheat is active. While one is, frame judges nothing. After the last one
 *   ends every condition starts over, so what a cheat left in memory unlocks nothing. Nothing else
 *   pauses the achievements, and a mod is no cheat.
 * - status fills the state.
 * - take_notice gives each notice once, the oldest first, and returns false when none waits.
 * - entry_at reads one achievement of the set and returns false past the last one.
 * - missing_at reads one address that the set asked for and the game does not serve. It returns
 * false past the last one. An address behind a pointer shows up once a frame read it.
 * - close ends the observer and every thread it started.
 * @invariant Every member is set. No call waits for the network or the disk, apart from close,
 * which waits until the unlocks are on the disk. Nothing is called after close.
 */
typedef struct MoTechAchievementObserver {
    MoTechTableHeader table;
    void *self;
    const char *name;
    int (*sign_in)(void *self, const char *player, const char *password);
    void (*sign_out)(void *self);
    void (*frame)(void *self);
    void (*idle)(void *self);
    void (*cheats)(void *self, bool active);
    void (*status)(void *self, MoTechObserverStatus *out);
    bool (*take_notice)(void *self, MoTechObserverNotice *out);
    bool (*entry_at)(void *self, size_t index, MoTechObserverEntry *out);
    bool (*missing_at)(void *self, size_t index, uint32_t *address);
    void (*close)(void *self);
} MoTechAchievementObserver;

/**
 * Opens an observer. Each plugin has one function of this type.
 * @behavior Fills the table and starts to sign in a player who signed in before.
 * @invariant Returns MOTECH_ERR_UNSUPPORTED on a system without what the plugin needs. A refused
 * call leaves the table as it was and no thread behind.
 */
typedef int (*MoTechObserverOpen)(const MoTechObserverSetup *setup, MoTechAchievementObserver *out);

#endif

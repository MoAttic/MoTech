#ifndef MOTECH_ACHIEVEMENT_H
#define MOTECH_ACHIEVEMENT_H

#include <stddef.h>
#include <stdint.h>

#include "motech/fs.h"
#include "motech/plugin.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The achievements of a player, kept offline first. A game or a mod brings its achievements
 * in a plain data file and reports counters. The engine finds what a counter unlocks, writes it to
 * the profile of the player and only then tells each sink. It knows no game and no service: a
 * service is a sink that a plugin fills. The data file is an object with the member game and the
 * list achievements. Each entry has the texts id, name, goal, metal and counter and the whole
 * number target. The texts badge and model may be left out. An id starts with the game and a dot,
 * a metal is bronze, steel or gold, and no text holds an escape. A file with one bad entry is
 * refused as a whole.
 */

/** The schema member of a profile file. */
#define MOTECH_ACHIEVEMENT_SCHEMA "motech.achievements/1"

/* The most sinks of one profile. */
constexpr size_t MOTECH_ACHIEVEMENT_SINKS = 8;

/* The bytes of the longest id, game or counter with its end. */
constexpr size_t MOTECH_ACHIEVEMENT_ID_BYTES = 128;

/**
 * One achievement as its file declares it.
 * @behavior Names the game, the texts a player reads, the pictures and the counter that drives it.
 * @invariant The texts live as long as the profile. badge is nullptr for a bare plate and model is
 * nullptr for the plate that every achievement shares.
 */
typedef struct MoTechAchievement {
    const char *id;
    const char *game;
    const char *name;
    const char *goal;
    const char *badge;
    const char *metal;
    const char *model;
    const char *counter;
    uint32_t target;
} MoTechAchievement;

/**
 * How far a player is with one achievement.
 * @behavior Holds the value of its counter and when it was unlocked, in seconds since 1970 UTC.
 * @invariant value is never above the target. when is 0 while it is locked and for one that was
 * taken over.
 */
typedef struct MoTechAchievementState {
    uint32_t value;
    bool unlocked;
    int64_t when;
} MoTechAchievementState;

/**
 * The open profile of one player.
 * @behavior Holds the counters, the unlocks and the achievements of every loaded game.
 * @invariant One thread uses it at a time. motech_achievements_close frees it.
 */
typedef struct MoTechAchievements MoTechAchievements;

/**
 * What a service fills in its own plugin.
 * @behavior unlock takes one id and returns MOTECH_OK once the service has it. After any other
 * answer it is asked again with the next report. progress and draws_banner may be nullptr.
 * @invariant A call returns at once, so a sink that talks to a network queues the work.
 */
typedef struct MoTechAchievementSink {
    MoTechTableHeader table;
    void *self;
    int (*unlock)(void *self, const char *id);
    int (*progress)(void *self, const char *id, uint32_t value, uint32_t target);
    bool (*draws_banner)(void *self);
} MoTechAchievementSink;

/**
 * Opens a profile.
 * @behavior Reads the file, or starts an empty profile when there is none. A null path keeps the
 * profile in memory. Counters and unlocks of a game that is not loaded stay in the file.
 * @invariant A file that is no profile stays as it is. It returns MOTECH_ERR_FORMAT, or
 * MOTECH_ERR_VERSION for another schema. The file system outlives the profile.
 */
[[nodiscard]] int motech_achievements_open(const MoTechFs *fs, const char *path,
                                           MoTechAchievements **out);

/**
 * Closes a profile.
 * @behavior Frees it. Every change was written when it was reported.
 * @invariant Safe on nullptr. A sink is never freed.
 */
void motech_achievements_close(MoTechAchievements *all);

/**
 * Adds the achievements of one game from its data file.
 * @behavior Takes the whole file or nothing of it. An achievement whose counter stands at its
 * target already unlocks with no notice.
 * @invariant Returns MOTECH_ERR_CONTRACT for a file or an id of another game, MOTECH_ERR_EXISTS for
 * an id that is held and MOTECH_ERR_FORMAT for anything else that is wrong with the file.
 */
[[nodiscard]] int motech_achievement_load(MoTechAchievements *all, const char *game,
                                          const void *json, size_t bytes);

/**
 * Tells what happened in a game.
 * @behavior Keeps the highest value of the counter, unlocks what it reached, writes the profile and
 * then tells the sinks. A new unlock raises a notice.
 * @invariant A sink never decides the result. A write that fails is returned, the unlock stands in
 * memory and the next report writes it again. A game or a counter that is empty, too long or holds
 * a quote, a backslash or a control byte returns MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_achievement_report(MoTechAchievements *all, const char *game,
                                            const char *counter, uint32_t value);

/**
 * Adds to a counter.
 * @behavior Reports the sum of the value held and by.
 * @invariant The sum stops at UINT32_MAX. It returns the refusals of motech_achievement_report.
 */
[[nodiscard]] int motech_achievement_count(MoTechAchievements *all, const char *game,
                                           const char *counter, uint32_t by);

/**
 * Takes over what a player had before.
 * @behavior Is motech_achievement_report without a notice.
 * @invariant An unlock has no time, since nobody knows when it was earned.
 */
[[nodiscard]] int motech_achievement_adopt(MoTechAchievements *all, const char *game,
                                           const char *counter, uint32_t value);

/**
 * Holds the file and the sinks back while a game reports several counters.
 * @behavior Every report until motech_achievements_commit counts and unlocks at once.
 * @invariant Nothing is written and no sink is told until then. Safe on nullptr.
 */
void motech_achievements_begin(MoTechAchievements *all);

/**
 * Ends motech_achievements_begin.
 * @behavior Writes the profile once and then tells the sinks.
 * @invariant Returns the refusal of the file system, after which the next report writes again.
 */
[[nodiscard]] int motech_achievements_commit(MoTechAchievements *all);

/**
 * Reads a counter.
 * @behavior Returns the highest value that was reported.
 * @invariant Returns 0 for a counter that was never reported.
 */
[[nodiscard]] uint32_t motech_achievement_counter(const MoTechAchievements *all, const char *game,
                                                  const char *counter);

/**
 * Counts the loaded achievements.
 * @behavior Returns how many there are in all games.
 * @invariant Returns 0 for nullptr.
 */
[[nodiscard]] size_t motech_achievement_total(const MoTechAchievements *all);

/**
 * Reads one achievement of any game, in the order they were loaded.
 * @behavior Fills what is asked for. out and state may be nullptr.
 * @invariant Returns false past the last one and then writes nothing.
 */
bool motech_achievement_at(const MoTechAchievements *all, size_t index, MoTechAchievement *out,
                           MoTechAchievementState *state);

/**
 * Takes the oldest unlock the player was not told of.
 * @behavior Gives each unlock once. A notice is dropped while a sink draws a banner of its own.
 * @invariant Returns false when none waits.
 */
bool motech_achievement_take_notice(MoTechAchievements *all, size_t *index);

/**
 * Adds a sink.
 * @behavior Copies the table and tells the sink every unlock the profile holds, so what was earned
 * offline arrives.
 * @invariant Returns the refusals of motech_table_check, MOTECH_ERR_INVALID for a sink with no
 * unlock and MOTECH_ERR_FULL past the last place.
 */
[[nodiscard]] int motech_achievement_add_sink(MoTechAchievements *all,
                                              const MoTechAchievementSink *sink);

#endif

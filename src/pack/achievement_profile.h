#ifndef MOTECH_ACHIEVEMENT_PROFILE_H
#define MOTECH_ACHIEVEMENT_PROFILE_H

#include <stddef.h>
#include <stdint.h>

/* What the profile file of a player holds: counters by game and the time of each unlock. */

/** One number of a profile. A counter names its game, and an unlock has an empty one. */
typedef struct MoTechAchievementRow {
    char *game;
    char *name;
    int64_t value;
} MoTechAchievementRow;

/** The numbers of one kind, in the order they came. */
typedef struct MoTechAchievementRows {
    MoTechAchievementRow *rows;
    size_t count;
} MoTechAchievementRows;

/** The counters and the unlocks of a player. A zeroed one is empty. */
typedef struct MoTechAchievementProfile {
    MoTechAchievementRows counters, unlocks;
} MoTechAchievementProfile;

/** Copies a text. Returns nullptr without memory. */
char *motech_achievement_copy(const char *text);
/** Tells whether a name may stand in a profile: not empty, not too long and with nothing in it that
 * JSON would escape. */
bool motech_achievement_name_ok(const char *name);

/** Finds a number. Returns nullptr for one that is not there. */
int64_t *motech_achievement_rows_find(const MoTechAchievementRows *rows, const char *game,
                                      const char *name);
/** Adds a number that is not there yet. */
[[nodiscard]] int motech_achievement_rows_add(MoTechAchievementRows *rows, const char *game,
                                              const char *name, int64_t value);

/** Reads the bytes of a profile file. A refusal leaves nothing to free. */
[[nodiscard]] int motech_achievement_profile_read(const void *bytes, size_t size,
                                                  MoTechAchievementProfile *out);
/** Writes a profile as the text of its file, which the caller frees. nullptr without memory. */
[[nodiscard]] char *motech_achievement_profile_text(const MoTechAchievementProfile *profile);
/** Frees what a profile holds and leaves it empty. */
void motech_achievement_profile_free(MoTechAchievementProfile *profile);

#endif

/* The achievements of the loaded games over the profile of one player. */
#include "motech/achievement.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "achievement_profile.h"
#include "json_place.h"

/** The most bytes of a profile file. */
static constexpr size_t PROFILE_MAX = (size_t)1024 * 1024;

/** The metals a file may name. */
static const char *const kMetals[] = {"bronze", "steel", "gold"};

/** The texts of an entry. The last two may be left out. */
enum { TEXT_ID, TEXT_NAME, TEXT_GOAL, TEXT_METAL, TEXT_COUNTER, TEXT_BADGE, TEXT_MODEL, TEXTS };
static const char *const kTexts[TEXTS] = {"id",      "name",  "goal", "metal",
                                          "counter", "badge", "model"};

/** One loaded achievement. told has one bit for each sink that has the unlock, and notice is set
 * until the player was told. */
typedef struct Entry {
    char *text[TEXTS];
    char *game;
    uint32_t target;
    uint32_t told;
    bool notice;
} Entry;

/** One open profile. dirty is set while the file misses a change, and holds between begin and
 * commit. A profile in memory has no path. */
struct MoTechAchievements {
    const MoTechFs *fs;
    char *path;
    MoTechAchievementProfile profile;
    Entry *entries;
    size_t count;
    MoTechAchievementSink sinks[MOTECH_ACHIEVEMENT_SINKS];
    size_t sink_count;
    bool dirty;
    bool holds;
};

/** How an unlock comes: in play, with a data file, or with a player who had it before. */
typedef enum Earned { EARNED_NOW, EARNED_BY_LOAD, EARNED_BEFORE } Earned;

/* ---- the profile file ---- */

/** Finds when an entry was unlocked, nullptr while it is locked. */
static const int64_t *unlock_of(const MoTechAchievements *all, const Entry *entry) {
    return motech_achievement_rows_find(&all->profile.unlocks, "", entry->text[TEXT_ID]);
}

/** Makes the folder of the file. */
static int make_folder(const MoTechAchievements *all) {
    const char *slash = strrchr(all->path, '/');
    if (slash == nullptr || slash == all->path) {
        return MOTECH_OK;
    }
    char *folder = motech_achievement_copy(all->path);
    if (folder == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    folder[slash - all->path] = 0;
    const int status = motech_fs_mkdirs(all->fs, folder);
    free(folder);
    return status;
}

/** Writes the file in one step when it misses a change. After a refusal it still misses it. */
static int write_file(MoTechAchievements *all) {
    if (!all->dirty || all->path == nullptr) {
        return MOTECH_OK;
    }
    int status = make_folder(all);
    if (status != MOTECH_OK) {
        return status;
    }
    char *text = motech_achievement_profile_text(&all->profile);
    if (text == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    status = all->fs->write(all->fs->self, all->path, text, strlen(text));
    free(text);
    all->dirty = status != MOTECH_OK;
    return status;
}

/** Reads the file of a profile. One that is not there leaves the profile empty. */
static int read_file(MoTechAchievements *all, const char *path) {
    void *bytes = nullptr;
    size_t size = 0;
    all->path = motech_achievement_copy(path);
    if (all->path == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    int status = all->fs->read(all->fs->self, path, PROFILE_MAX, &bytes, &size);
    if (status == MOTECH_ERR_NOT_FOUND) {
        return MOTECH_OK;
    }
    if (status == MOTECH_OK) {
        status = motech_achievement_profile_read(bytes, size, &all->profile);
        free(bytes);
    }
    return status;
}

int motech_achievements_open(const MoTechFs *fs, const char *path, MoTechAchievements **out) {
    if (fs == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    *out = nullptr;
    MoTechAchievements *all = calloc(1, sizeof *all);
    if (all == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    all->fs = fs;
    const int status = path != nullptr ? read_file(all, path) : MOTECH_OK;
    if (status != MOTECH_OK) {
        motech_achievements_close(all);
        return status;
    }
    *out = all;
    return MOTECH_OK;
}

/** Frees the texts of an entry. */
static void free_entry(Entry *entry) {
    for (int i = 0; i < TEXTS; i++) {
        free(entry->text[i]);
    }
    free(entry->game);
}

void motech_achievements_close(MoTechAchievements *all) {
    if (all == nullptr) {
        return;
    }
    for (size_t i = 0; i < all->count; i++) {
        free_entry(&all->entries[i]);
    }
    free(all->entries);
    free(all->path);
    motech_achievement_profile_free(&all->profile);
    free(all);
}

/* ---- the data file of a game ---- */

/** Tells whether an id starts with its game and a dot and goes on after them. */
static bool owns_id(const char *game, const char *id) {
    const size_t length = strlen(game);
    if (strncmp(id, game, length) != 0 || id[length] != '.') {
        return false;
    }
    return id[length + 1] != 0;
}

/** Tells whether a file may name a metal. */
static bool metal_known(const char *metal) {
    for (size_t i = 0; i < sizeof kMetals / sizeof kMetals[0]; i++) {
        if (strcmp(kMetals[i], metal) == 0) {
            return true;
        }
    }
    return false;
}

/** Tells whether one of the first entries has an id. */
static bool holds_id(const Entry *entries, size_t count, const char *id) {
    for (size_t i = 0; i < count; i++) {
        if (strcmp(entries[i].text[TEXT_ID], id) == 0) {
            return true;
        }
    }
    return false;
}

/** Copies the text of a node of any length. Returns nullptr for a node that holds no plain text. */
static char *copy_node(const MoTechJson *json, uint32_t node) {
    if (!motech_json_is(json, node, MOTECH_JSON_STRING)) {
        return nullptr;
    }
    const size_t cap = (size_t)json->nodes[node].size + 1;
    char *copy = malloc(cap);
    if (copy == nullptr) {
        return nullptr;
    }
    if (!motech_json_text(json, node, copy, cap)) {
        free(copy);
        return nullptr;
    }
    return copy;
}

/** Reads the texts of an entry. */
static int read_texts(const MoTechJson *json, uint32_t item, Entry *entry) {
    for (int i = 0; i < TEXTS; i++) {
        const uint32_t node = motech_json_member(json, item, kTexts[i]);
        if (node == MOTECH_JSON_NONE && i >= TEXT_BADGE) {
            continue;
        }
        entry->text[i] = copy_node(json, node);
        if (entry->text[i] == nullptr) {
            return MOTECH_ERR_FORMAT;
        }
    }
    return MOTECH_OK;
}

/** Reads an entry. The caller frees it, also after a refusal. */
static int read_entry(const MoTechJson *json, uint32_t item, const char *game, Entry *entry) {
    static constexpr MoTechJsonRange targets = {1.0, (double)UINT32_MAX};
    int64_t target = 0;
    const int status = read_texts(json, item, entry);
    if (status != MOTECH_OK) {
        return status;
    }
    if (!motech_json_whole_in(json, motech_json_member(json, item, "target"), targets, &target)) {
        return MOTECH_ERR_FORMAT;
    }
    entry->target = (uint32_t)target;
    entry->game = motech_achievement_copy(game);
    if (entry->game == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    if (!owns_id(game, entry->text[TEXT_ID])) {
        return MOTECH_ERR_CONTRACT;
    }
    const bool named = motech_achievement_name_ok(entry->text[TEXT_ID]) &&
                       motech_achievement_name_ok(entry->text[TEXT_COUNTER]);
    return named && metal_known(entry->text[TEXT_METAL]) ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Reads the list of a file behind the entries that are held, where it has room. read counts the
 * entries that were begun, which a refusal frees. */
static int read_list(MoTechAchievements *all, const char *game, const MoTechJson *json,
                     uint32_t list, size_t *read) {
    for (uint32_t i = 0; i < motech_json_count(json, list); i++) {
        Entry *entry = &all->entries[all->count + i];
        *entry = (Entry){0};
        *read = (size_t)i + 1;
        const int status = read_entry(json, motech_json_item(json, list, i), game, entry);
        if (status != MOTECH_OK) {
            return status;
        }
        if (holds_id(all->entries, all->count + i, entry->text[TEXT_ID])) {
            return MOTECH_ERR_EXISTS;
        }
    }
    return MOTECH_OK;
}

/** Holds a file to its game and reads its list. */
static int read_game(MoTechAchievements *all, const char *game, const MoTechJson *json,
                     size_t *read) {
    char named[MOTECH_ACHIEVEMENT_ID_BYTES];
    const uint32_t list = motech_json_member(json, 0, "achievements");
    const bool text =
        motech_json_text(json, motech_json_member(json, 0, "game"), named, sizeof named);
    if (!text || !motech_json_is(json, list, MOTECH_JSON_ARRAY)) {
        return MOTECH_ERR_FORMAT;
    }
    if (strcmp(named, game) != 0) {
        return MOTECH_ERR_CONTRACT;
    }
    const size_t count = all->count + motech_json_count(json, list);
    if (count == all->count) {
        return MOTECH_OK;
    }
    Entry *grown = realloc(all->entries, count * sizeof *grown);
    if (grown == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    all->entries = grown;
    return read_list(all, game, json, list, read);
}

/* ---- the unlocks ---- */

uint32_t motech_achievement_counter(const MoTechAchievements *all, const char *game,
                                    const char *counter) {
    if (all == nullptr || game == nullptr || counter == nullptr) {
        return 0;
    }
    const int64_t *held = motech_achievement_rows_find(&all->profile.counters, game, counter);
    return held != nullptr ? (uint32_t)*held : 0;
}

/** Unlocks every entry from one on whose counter stands at its target. */
static int unlock_reached(MoTechAchievements *all, size_t from, Earned how) {
    const int64_t when = how == EARNED_BEFORE ? 0 : (int64_t)time(nullptr);
    for (size_t i = from; i < all->count; i++) {
        Entry *entry = &all->entries[i];
        const uint32_t value =
            motech_achievement_counter(all, entry->game, entry->text[TEXT_COUNTER]);
        if (value < entry->target || unlock_of(all, entry) != nullptr) {
            continue;
        }
        const int status =
            motech_achievement_rows_add(&all->profile.unlocks, "", entry->text[TEXT_ID], when);
        if (status != MOTECH_OK) {
            return status;
        }
        entry->notice = how == EARNED_NOW;
        all->dirty = true;
    }
    return MOTECH_OK;
}

/** Offers an unlock to every sink that lacks it. One that refuses is asked with the next report. */
static void offer_unlock(const MoTechAchievements *all, Entry *entry) {
    for (size_t i = 0; i < all->sink_count; i++) {
        const uint32_t bit = 1u << i;
        const MoTechAchievementSink *sink = &all->sinks[i];
        const bool lacks = (entry->told & bit) == 0;
        if (lacks && sink->unlock(sink->self, entry->text[TEXT_ID]) == MOTECH_OK) {
            entry->told |= bit;
        }
    }
}

/** Offers every unlock to the sinks. */
static void tell_sinks(const MoTechAchievements *all) {
    for (size_t i = 0; all->sink_count > 0 && i < all->count; i++) {
        if (unlock_of(all, &all->entries[i]) != nullptr) {
            offer_unlock(all, &all->entries[i]);
        }
    }
}

/** Unlocks what is reached, writes the profile and tells the sinks, in this order. */
static int settle(MoTechAchievements *all, size_t from, Earned how) {
    const int status = unlock_reached(all, from, how);
    if (status != MOTECH_OK || all->holds) {
        return status;
    }
    return motech_achievements_commit(all);
}

void motech_achievements_begin(MoTechAchievements *all) {
    if (all != nullptr) {
        all->holds = true;
    }
}

int motech_achievements_commit(MoTechAchievements *all) {
    if (all == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    all->holds = false;
    const int status = write_file(all);
    tell_sinks(all);
    return status;
}

int motech_achievement_load(MoTechAchievements *all, const char *game, const void *json,
                            size_t bytes) {
    MoTechJsonFile file;
    size_t read = 0;
    const bool given = all != nullptr && json != nullptr;
    if (!given || !motech_achievement_name_ok(game)) {
        return MOTECH_ERR_INVALID;
    }
    int status = motech_json_open(json, bytes, nullptr, &file);
    if (status != MOTECH_OK) {
        return status;
    }
    status = read_game(all, game, &file.json, &read);
    motech_json_close(&file);
    if (status != MOTECH_OK) {
        for (size_t i = 0; i < read; i++) {
            free_entry(&all->entries[all->count + i]);
        }
        return status;
    }
    all->count += read;
    return settle(all, all->count - read, EARNED_BY_LOAD);
}

/* ---- the counters ---- */

/** Tells the sinks how far a locked entry is. A refusal costs nothing, since the next value tells
 * it anew. */
static void offer_progress(const MoTechAchievements *all, const Entry *entry, uint32_t value) {
    for (size_t i = 0; i < all->sink_count; i++) {
        const MoTechAchievementSink *sink = &all->sinks[i];
        if (sink->progress != nullptr) {
            (void)sink->progress(sink->self, entry->text[TEXT_ID], value, entry->target);
        }
    }
}

/** Tells the sinks of every locked entry that a counter drives. */
static void tell_progress(const MoTechAchievements *all, const char *game, const char *counter,
                          uint32_t value) {
    for (size_t i = 0; i < all->count; i++) {
        const Entry *entry = &all->entries[i];
        const bool driven =
            strcmp(entry->game, game) == 0 && strcmp(entry->text[TEXT_COUNTER], counter) == 0;
        if (driven && value < entry->target) {
            offer_progress(all, entry, value);
        }
    }
}

/** Sets a counter to a value above the one it has. */
static int set_counter(MoTechAchievements *all, const char *game, const char *counter,
                       uint32_t value) {
    int64_t *held = motech_achievement_rows_find(&all->profile.counters, game, counter);
    int status = MOTECH_OK;
    if (held != nullptr) {
        *held = value;
    } else {
        status = motech_achievement_rows_add(&all->profile.counters, game, counter, value);
    }
    all->dirty = all->dirty || status == MOTECH_OK;
    return status;
}

/** Keeps the highest value of a counter, and writes and tells what follows from it. */
static int raise_counter(MoTechAchievements *all, const char *game, const char *counter,
                         uint32_t value, Earned how) {
    const bool named = motech_achievement_name_ok(game) && motech_achievement_name_ok(counter);
    if (all == nullptr || !named) {
        return MOTECH_ERR_INVALID;
    }
    if (value <= motech_achievement_counter(all, game, counter)) {
        return settle(all, 0, how);
    }
    int status = set_counter(all, game, counter, value);
    if (status == MOTECH_OK) {
        status = settle(all, 0, how);
        tell_progress(all, game, counter, value);
    }
    return status;
}

int motech_achievement_report(MoTechAchievements *all, const char *game, const char *counter,
                              uint32_t value) {
    return raise_counter(all, game, counter, value, EARNED_NOW);
}

int motech_achievement_adopt(MoTechAchievements *all, const char *game, const char *counter,
                             uint32_t value) {
    return raise_counter(all, game, counter, value, EARNED_BEFORE);
}

int motech_achievement_count(MoTechAchievements *all, const char *game, const char *counter,
                             uint32_t by) {
    const uint32_t held = motech_achievement_counter(all, game, counter);
    const uint32_t sum = by > UINT32_MAX - held ? UINT32_MAX : held + by;
    return motech_achievement_report(all, game, counter, sum);
}

/* ---- the list, the notices and the sinks ---- */

size_t motech_achievement_total(const MoTechAchievements *all) {
    return all != nullptr ? all->count : 0;
}

/** Reads how far the player is with an entry. */
static MoTechAchievementState state_of(const MoTechAchievements *all, const Entry *entry) {
    const int64_t *when = unlock_of(all, entry);
    const uint32_t value = motech_achievement_counter(all, entry->game, entry->text[TEXT_COUNTER]);
    MoTechAchievementState state = {.value = value < entry->target ? value : entry->target};
    if (when != nullptr) {
        state.unlocked = true;
        state.when = *when;
    }
    return state;
}

bool motech_achievement_at(const MoTechAchievements *all, size_t index, MoTechAchievement *out,
                           MoTechAchievementState *state) {
    if (index >= motech_achievement_total(all)) {
        return false;
    }
    const Entry *entry = &all->entries[index];
    if (out != nullptr) {
        *out = (MoTechAchievement){.id = entry->text[TEXT_ID],
                                   .game = entry->game,
                                   .name = entry->text[TEXT_NAME],
                                   .goal = entry->text[TEXT_GOAL],
                                   .badge = entry->text[TEXT_BADGE],
                                   .metal = entry->text[TEXT_METAL],
                                   .model = entry->text[TEXT_MODEL],
                                   .counter = entry->text[TEXT_COUNTER],
                                   .target = entry->target};
    }
    if (state != nullptr) {
        *state = state_of(all, entry);
    }
    return true;
}

/** Tells whether a sink shows unlocks itself. */
static bool sink_draws(const MoTechAchievements *all) {
    for (size_t i = 0; i < all->sink_count; i++) {
        const MoTechAchievementSink *sink = &all->sinks[i];
        if (sink->draws_banner != nullptr && sink->draws_banner(sink->self)) {
            return true;
        }
    }
    return false;
}

bool motech_achievement_take_notice(MoTechAchievements *all, size_t *index) {
    for (size_t i = 0; i < motech_achievement_total(all); i++) {
        const bool waits = all->entries[i].notice;
        all->entries[i].notice = false;
        if (!waits || sink_draws(all)) {
            continue;
        }
        if (index != nullptr) {
            *index = i;
        }
        return true;
    }
    return false;
}

int motech_achievement_add_sink(MoTechAchievements *all, const MoTechAchievementSink *sink) {
    if (all == nullptr || sink == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const int status = motech_table_check(&sink->table, sizeof *sink);
    if (status != MOTECH_OK) {
        return status;
    }
    if (sink->unlock == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (all->sink_count == MOTECH_ACHIEVEMENT_SINKS) {
        return MOTECH_ERR_FULL;
    }
    all->sinks[all->sink_count++] = *sink;
    tell_sinks(all);
    return MOTECH_OK;
}

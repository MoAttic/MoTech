/* The profile file of a player: read by the strict JSON reader and written as plain text. */
#include "achievement_profile.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "json_place.h"
#include "motech/achievement.h"
#include "motech/text.h"

/** The first byte that JSON takes without an escape. */
static constexpr unsigned char FIRST_PRINTABLE = 0x20;
/** The bytes of the longest number with its end. */
static constexpr size_t NUMBER_CAP = 24;
/** The last second of the year 9999, which a double still holds exactly. */
static constexpr double LAST_SECOND = 253402300799.0;

static const char kCounters[] = "counters";
static const char kUnlocked[] = "unlocked";

/** The text of a file while it grows. */
typedef struct Writer {
    char *text;
    size_t size, cap;
    bool failed;
} Writer;

char *motech_achievement_copy(const char *text) {
    const size_t bytes = strlen(text) + 1;
    char *copy = malloc(bytes);
    if (copy != nullptr) {
        memcpy(copy, text, bytes);
    }
    return copy;
}

bool motech_achievement_name_ok(const char *name) {
    const size_t length = name != nullptr ? strlen(name) : 0;
    bool plain = length > 0 && length < MOTECH_ACHIEVEMENT_ID_BYTES;
    for (size_t i = 0; plain && i < length; i++) {
        const unsigned char byte = (unsigned char)name[i];
        const bool escaped = byte == '"' || byte == '\\';
        plain = byte >= FIRST_PRINTABLE && !escaped;
    }
    return plain;
}

/* ---- the numbers ---- */

int64_t *motech_achievement_rows_find(const MoTechAchievementRows *rows, const char *game,
                                      const char *name) {
    for (size_t i = 0; i < rows->count; i++) {
        MoTechAchievementRow *row = &rows->rows[i];
        if (strcmp(row->name, name) == 0 && strcmp(row->game, game) == 0) {
            return &row->value;
        }
    }
    return nullptr;
}

/** Frees the names of a number. */
static void free_row(MoTechAchievementRow *row) {
    free(row->game);
    free(row->name);
}

int motech_achievement_rows_add(MoTechAchievementRows *rows, const char *game, const char *name,
                                int64_t value) {
    MoTechAchievementRow *grown = realloc(rows->rows, (rows->count + 1) * sizeof *grown);
    if (grown == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    rows->rows = grown;
    MoTechAchievementRow row = {motech_achievement_copy(game), motech_achievement_copy(name),
                                value};
    if (row.game == nullptr || row.name == nullptr) {
        free_row(&row);
        return MOTECH_ERR_NOMEM;
    }
    grown[rows->count++] = row;
    return MOTECH_OK;
}

/** Frees the numbers of one kind. */
static void free_rows(MoTechAchievementRows *rows) {
    for (size_t i = 0; i < rows->count; i++) {
        free_row(&rows->rows[i]);
    }
    free(rows->rows);
}

void motech_achievement_profile_free(MoTechAchievementProfile *profile) {
    free_rows(&profile->counters);
    free_rows(&profile->unlocks);
    *profile = (MoTechAchievementProfile){0};
}

/* ---- the reader ---- */

/** Reads the members of an object as whole numbers from 0 to a limit. */
static int read_rows(const MoTechJson *json, uint32_t object, const char *game, double most,
                     MoTechAchievementRows *out) {
    if (!motech_json_is(json, object, MOTECH_JSON_OBJECT)) {
        return MOTECH_ERR_FORMAT;
    }
    uint32_t at = object + 1;
    for (uint32_t i = 0; i < motech_json_count(json, object); i++) {
        char name[MOTECH_ACHIEVEMENT_ID_BYTES];
        int64_t value = 0;
        const bool named = motech_json_text(json, at, name, sizeof name);
        if (!named || !motech_json_whole_in(json, at + 1, (MoTechJsonRange){0.0, most}, &value)) {
            return MOTECH_ERR_FORMAT;
        }
        const int status = motech_achievement_rows_add(out, game, name, value);
        if (status != MOTECH_OK) {
            return status;
        }
        at = json->nodes[at + 1].next;
    }
    return MOTECH_OK;
}

/** Reads the counters of every game. */
static int read_counters(const MoTechJson *json, uint32_t games, MoTechAchievementRows *out) {
    int status = motech_json_is(json, games, MOTECH_JSON_OBJECT) ? MOTECH_OK : MOTECH_ERR_FORMAT;
    uint32_t at = games + 1;
    for (uint32_t left = motech_json_count(json, games); status == MOTECH_OK && left > 0; left--) {
        char game[MOTECH_ACHIEVEMENT_ID_BYTES];
        status = motech_json_text(json, at, game, sizeof game)
                     ? read_rows(json, at + 1, game, (double)UINT32_MAX, out)
                     : MOTECH_ERR_FORMAT;
        at = json->nodes[at + 1].next;
    }
    return status;
}

int motech_achievement_profile_read(const void *bytes, size_t size, MoTechAchievementProfile *out) {
    MoTechJsonFile file;
    int status = motech_json_open(bytes, size, MOTECH_ACHIEVEMENT_SCHEMA, &file);
    if (status != MOTECH_OK) {
        return status;
    }
    const uint32_t counters = motech_json_member(&file.json, 0, kCounters);
    const uint32_t unlocked = motech_json_member(&file.json, 0, kUnlocked);
    MoTechAchievementProfile read = {0};
    if (counters != MOTECH_JSON_NONE) {
        status = read_counters(&file.json, counters, &read.counters);
    }
    if (status == MOTECH_OK && unlocked != MOTECH_JSON_NONE) {
        status = read_rows(&file.json, unlocked, "", LAST_SECOND, &read.unlocks);
    }
    motech_json_close(&file);
    if (status != MOTECH_OK) {
        motech_achievement_profile_free(&read);
        return status;
    }
    *out = read;
    return MOTECH_OK;
}

/* ---- the writer ---- */

/** Puts a text behind what is written. A writer without memory takes nothing more. */
static void put(Writer *w, const char *text) {
    const size_t bytes = strlen(text) + 1;
    if (w->failed) {
        return;
    }
    if (w->size + bytes > w->cap) {
        const size_t cap = 2 * (w->size + bytes);
        char *grown = realloc(w->text, cap);
        if (grown == nullptr) {
            w->failed = true;
            return;
        }
        w->text = grown;
        w->cap = cap;
    }
    memcpy(w->text + w->size, text, bytes);
    w->size += bytes - 1;
}

/** Starts a line at a depth. */
static void put_line(Writer *w, int depth) {
    put(w, "\n");
    for (int i = 0; i < depth; i++) {
        put(w, "  ");
    }
}

/** Starts a member on a line of its own. */
static void put_member(Writer *w, int depth, const char *name, bool first) {
    put(w, first ? "" : ",");
    put_line(w, depth);
    put(w, "\"");
    put(w, name);
    put(w, "\": ");
}

/** Writes the numbers of one game as an object, whose members stand one deeper than it. */
static void put_rows(Writer *w, int depth, const MoTechAchievementRows *rows, const char *game) {
    bool first = true;
    put(w, "{");
    for (size_t i = 0; i < rows->count; i++) {
        const MoTechAchievementRow *row = &rows->rows[i];
        if (strcmp(row->game, game) != 0) {
            continue;
        }
        char number[NUMBER_CAP];
        motech_text_message(number, sizeof number, "%" PRId64, row->value);
        put_member(w, depth + 1, row->name, first);
        put(w, number);
        first = false;
    }
    put_line(w, depth);
    put(w, "}");
}

/** Tells whether no number before this one has its game. */
static bool opens_game(const MoTechAchievementRows *rows, size_t at) {
    for (size_t i = 0; i < at; i++) {
        if (strcmp(rows->rows[i].game, rows->rows[at].game) == 0) {
            return false;
        }
    }
    return true;
}

/** Writes the counters, one object for each game. */
static void put_counters(Writer *w, const MoTechAchievementRows *rows) {
    put(w, "{");
    for (size_t i = 0; i < rows->count; i++) {
        if (opens_game(rows, i)) {
            put_member(w, 2, rows->rows[i].game, i == 0);
            put_rows(w, 2, rows, rows->rows[i].game);
        }
    }
    put_line(w, 1);
    put(w, "}");
}

char *motech_achievement_profile_text(const MoTechAchievementProfile *profile) {
    Writer w = {0};
    put(&w, "{");
    put_member(&w, 1, "schema", true);
    put(&w, "\"" MOTECH_ACHIEVEMENT_SCHEMA "\"");
    put_member(&w, 1, kCounters, false);
    put_counters(&w, &profile->counters);
    put_member(&w, 1, kUnlocked, false);
    put_rows(&w, 1, &profile->unlocks, "");
    put(&w, "\n}\n");
    if (w.failed) {
        free(w.text);
        return nullptr;
    }
    return w.text;
}

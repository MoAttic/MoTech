#include "ledger.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "motech/json.h"
#include "motech/text.h"

/** The schema member of a ledger file. */
static const char *const kSchema = "motech.retroachievements.unlocks/1";

/** The most bytes that one unlock and the frame around all of them take as text. */
static constexpr size_t ITEM_BYTES = 384;
static constexpr size_t FRAME_BYTES = 256;

/** The first room of a ledger, in unlocks. */
static constexpr size_t FIRST_ROOM = 16;

/** The first wait after a failure and the longest one, in milliseconds. */
static constexpr uint64_t FIRST_WAIT_MS = 1000;
static constexpr uint64_t LONGEST_WAIT_MS = 120000;

/** The largest whole number that a JSON reader keeps exact. */
static constexpr double WHOLE_MAX = 9007199254740991.0;

bool motech_ra_plain(const char *text, size_t cap) {
    if (text == nullptr || text[0] == 0) {
        return false;
    }
    for (size_t i = 0; i < cap; i++) {
        const char c = text[i];
        if (c == 0) {
            return true;
        }
        const bool printable = c > ' ' && c <= '~';
        if (!printable || c == '"' || c == '\\') {
            return false;
        }
    }
    return false;
}

bool motech_ra_copy(char *out, size_t cap, const char *text) {
    out[0] = 0;
    const size_t size = text != nullptr ? strlen(text) : 0;
    if (size >= cap) {
        return false;
    }
    if (size > 0) {
        memcpy(out, text, size + 1);
    }
    return true;
}

uint64_t motech_ra_backoff_ms(uint32_t failures) {
    uint64_t wait = FIRST_WAIT_MS;
    for (uint32_t i = 1; i < failures && wait < LONGEST_WAIT_MS; i++) {
        wait *= 2;
    }
    return wait < LONGEST_WAIT_MS ? wait : LONGEST_WAIT_MS;
}

/* ---- the unlocks ---- */

void motech_ra_ledger_free(MoTechRaLedger *ledger) {
    free(ledger->items);
    *ledger = (MoTechRaLedger){0};
}

/** Tells whether an unlock belongs to a player and a content. */
static bool belongs(const MoTechRaUnlock *unlock, const char *player, const char *content) {
    return strcmp(unlock->player, player) == 0 && strcmp(unlock->content, content) == 0;
}

int motech_ra_ledger_add(MoTechRaLedger *ledger, const MoTechRaUnlock *unlock) {
    for (size_t i = 0; i < ledger->count; i++) {
        const MoTechRaUnlock *held = &ledger->items[i];
        if (held->id == unlock->id && strcmp(held->player, unlock->player) == 0) {
            return MOTECH_ERR_EXISTS;
        }
    }
    if (ledger->count == ledger->room) {
        const size_t room = ledger->room > 0 ? ledger->room * 2 : FIRST_ROOM;
        MoTechRaUnlock *grown = realloc(ledger->items, room * sizeof *grown);
        if (grown == nullptr) {
            return MOTECH_ERR_NOMEM;
        }
        ledger->items = grown;
        ledger->room = room;
    }
    ledger->items[ledger->count++] = *unlock;
    return MOTECH_OK;
}

void motech_ra_ledger_drop(MoTechRaLedger *ledger, const MoTechRaUnlock *unlock) {
    const size_t at = (size_t)(unlock - ledger->items);
    const size_t after = ledger->count - at - 1;
    memmove(&ledger->items[at], &ledger->items[at + 1], after * sizeof *ledger->items);
    ledger->count--;
}

void motech_ra_ledger_forget_sent(MoTechRaLedger *ledger, const char *player, const char *content) {
    size_t kept = 0;
    for (size_t i = 0; i < ledger->count; i++) {
        const MoTechRaUnlock unlock = ledger->items[i];
        if (!unlock.sent || !belongs(&unlock, player, content)) {
            ledger->items[kept++] = unlock;
        }
    }
    ledger->count = kept;
}

MoTechRaUnlock *motech_ra_ledger_next(const MoTechRaLedger *ledger, const char *player) {
    for (size_t i = 0; i < ledger->count; i++) {
        MoTechRaUnlock *unlock = &ledger->items[i];
        if (!unlock->sent && strcmp(unlock->player, player) == 0) {
            return unlock;
        }
    }
    return nullptr;
}

uint32_t motech_ra_ledger_unsent(const MoTechRaLedger *ledger, const char *player) {
    uint32_t count = 0;
    for (size_t i = 0; i < ledger->count; i++) {
        const bool waits = !ledger->items[i].sent && strcmp(ledger->items[i].player, player) == 0;
        count += waits ? 1 : 0;
    }
    return count;
}

int64_t motech_ra_ledger_wait_ms(const MoTechRaLedger *ledger, const char *player,
                                 uint64_t now_ms) {
    if (motech_ra_ledger_next(ledger, player) == nullptr) {
        return -1;
    }
    return ledger->due_ms > now_ms ? (int64_t)(ledger->due_ms - now_ms) : 0;
}

void motech_ra_ledger_failed(MoTechRaLedger *ledger, uint64_t now_ms) {
    if (ledger->failures < UINT32_MAX) {
        ledger->failures++;
    }
    ledger->due_ms = now_ms + motech_ra_backoff_ms(ledger->failures);
}

void motech_ra_ledger_reached(MoTechRaLedger *ledger) {
    ledger->failures = 0;
    ledger->due_ms = 0;
}

/* ---- the file ---- */

/** Reads a whole number from 0 to a limit. */
static bool read_whole(const MoTechJson *json, uint32_t node, double most, int64_t *out) {
    double value = 0.0;
    if (!motech_json_number(json, node, &value)) {
        return false;
    }
    if (value < 0.0 || value > most) {
        return false;
    }
    *out = (int64_t)value;
    return (double)*out == value;
}

/** Reads the texts of one unlock. */
static bool read_names(const MoTechJson *json, uint32_t item, MoTechRaUnlock *out) {
    const uint32_t player = motech_json_member(json, item, "player");
    const uint32_t content = motech_json_member(json, item, "content");
    return motech_json_text(json, player, out->player, sizeof out->player) &&
           motech_json_text(json, content, out->content, sizeof out->content);
}

/** Reads one unlock of the file. */
static bool read_unlock(const MoTechJson *json, uint32_t item, MoTechRaUnlock *out) {
    static const char *const names[] = {"player", "content", "achievement", "earned_at", "sent"};
    static constexpr size_t count = sizeof names / sizeof names[0];
    static const MoTechJsonMembers members = {names, count, count};
    int64_t id = 0;
    if (!motech_json_has_only(json, item, &members) || !read_names(json, item, out)) {
        return false;
    }
    const uint32_t number = motech_json_member(json, item, "achievement");
    if (!read_whole(json, number, (double)UINT32_MAX, &id)) {
        return false;
    }
    out->id = (uint32_t)id;
    const uint32_t when = motech_json_member(json, item, "earned_at");
    return read_whole(json, when, WHOLE_MAX, &out->when) &&
           motech_json_bool(json, motech_json_member(json, item, "sent"), &out->sent);
}

/** Reads the list of a file whose schema fits. */
static int read_list(MoTechRaLedger *ledger, const MoTechJson *json) {
    char schema[MOTECH_OBSERVER_NAME_BYTES];
    const uint32_t list = motech_json_member(json, 0, "unlocks");
    const uint32_t name = motech_json_member(json, 0, "schema");
    if (!motech_json_text(json, name, schema, sizeof schema) || strcmp(schema, kSchema) != 0) {
        return MOTECH_ERR_FORMAT;
    }
    if (!motech_json_is(json, list, MOTECH_JSON_ARRAY)) {
        return MOTECH_ERR_FORMAT;
    }
    for (uint32_t i = 0; i < motech_json_count(json, list); i++) {
        MoTechRaUnlock unlock = {0};
        if (!read_unlock(json, motech_json_item(json, list, i), &unlock)) {
            return MOTECH_ERR_FORMAT;
        }
        const int status = motech_ra_ledger_add(ledger, &unlock);
        if (status != MOTECH_OK) {
            return status == MOTECH_ERR_EXISTS ? MOTECH_ERR_FORMAT : status;
        }
    }
    return MOTECH_OK;
}

int motech_ra_ledger_read(MoTechRaLedger *ledger, const char *text, size_t size) {
    MoTechJson json = {0};
    MoTechJsonNode *nodes = calloc(size + 1, sizeof *nodes);
    if (nodes == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    const MoTechJsonRoom room = {nodes, size + 1};
    int status = motech_json_read(text, size, room, &json);
    if (status == MOTECH_OK) {
        status = read_list(ledger, &json);
    }
    free(nodes);
    if (status != MOTECH_OK) {
        motech_ra_ledger_free(ledger);
    }
    return status;
}

/** Text that grows inside a buffer of a known size. */
typedef struct Text {
    char *data;
    size_t used;
    size_t cap;
} Text;

/** Makes a text with room for the frame and this many unlocks. Without memory it has no data. */
static Text text_for(size_t count) {
    const size_t cap = FRAME_BYTES + count * ITEM_BYTES;
    char *data = calloc(cap, 1);
    if (data == nullptr) {
        return (Text){0};
    }
    return (Text){.data = data, .cap = cap};
}

/** Moves past what was just written. */
static void written(Text *text) {
    text->used += strlen(text->data + text->used);
}

/** Ends a text and hands it over. One that did not fit is freed. */
static char *finish(Text *text, int status, const char *end) {
    if (status == MOTECH_OK) {
        status = motech_text_format(text->data + text->used, text->cap - text->used, "%s", end);
    }
    if (status != MOTECH_OK) {
        free(text->data);
        return nullptr;
    }
    return text->data;
}

char *motech_ra_ledger_text(const MoTechRaLedger *ledger) {
    Text text = text_for(ledger->count);
    if (text.data == nullptr) {
        return nullptr;
    }
    int status =
        motech_text_format(text.data, text.cap, "{\"schema\":\"%s\",\"unlocks\":[", kSchema);
    for (size_t i = 0; status == MOTECH_OK && i < ledger->count; i++) {
        const MoTechRaUnlock *unlock = &ledger->items[i];
        written(&text);
        status = motech_text_format(text.data + text.used, text.cap - text.used,
                                    "%s\n{\"player\":\"%s\",\"content\":\"%s\",\"achievement\":"
                                    "%" PRIu32 ",\"earned_at\":%" PRId64 ",\"sent\":%s}",
                                    i > 0 ? "," : "", unlock->player, unlock->content, unlock->id,
                                    unlock->when, (const char *[]){"false", "true"}[unlock->sent]);
    }
    written(&text);
    return finish(&text, status, "\n]}\n");
}

char *motech_ra_ledger_session(const MoTechRaLedger *ledger, const char *player,
                               const char *content, int64_t now) {
    Text text = text_for(ledger->count);
    if (text.data == nullptr) {
        return nullptr;
    }
    int status = motech_text_format(text.data, text.cap,
                                    "{\"Success\":true,\"HardcoreUnlocks\":[],\"ServerNow\":"
                                    "%" PRId64 ",\"Unlocks\":[",
                                    now);
    const char *comma = "";
    for (size_t i = 0; status == MOTECH_OK && i < ledger->count; i++) {
        const MoTechRaUnlock *unlock = &ledger->items[i];
        if (!belongs(unlock, player, content)) {
            continue;
        }
        written(&text);
        status = motech_text_format(text.data + text.used, text.cap - text.used,
                                    "%s{\"ID\":%" PRIu32 ",\"When\":%" PRId64 "}", comma,
                                    unlock->id, unlock->when);
        comma = ",";
    }
    written(&text);
    return finish(&text, status, "]}");
}

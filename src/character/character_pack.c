/* The reader of the envelope of a pack and of its characters. */
#include "motech/character_pack.h"

#include <stdlib.h>
#include <string.h>

#include "motech/text.h"
#include "record.h"

static const char kTitle[] = "title";
static constexpr size_t KIND_CAP = 16;

/* ---- one character ---- */

/** Reads an id, a mod name that starts with a letter or a digit. */
static bool read_id(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                    void *place) {
    const char *id = place;
    return motech_record_text(json, node, field, place) && motech_pack_name_valid(id) &&
           strchr("_-", id[0]) == nullptr;
}

/** Reads a whole number of the range into a uint16_t. */
static bool read_order(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                       void *place) {
    int32_t value = 0;
    if (!motech_record_whole(json, node, field, &value)) {
        return false;
    }
    uint16_t *order = place;
    *order = (uint16_t)value;
    return true;
}

/** Reads the path of an image into cap bytes. */
static bool read_image(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                       void *place) {
    return motech_record_text(json, node, field, place) &&
           motech_pack_classify(place) == MOTECH_ASSET_IMAGE;
}

/** Tells whether one of the first items of a list is this text. */
static bool stands_before(const MoTechJson *json, uint32_t list, uint32_t end, const char *text) {
    for (uint32_t i = 0; i < end; i++) {
        char other[MOTECH_PACK_ID_MAX];
        if (motech_json_text(json, motech_json_item(json, list, i), other, sizeof other) &&
            strcmp(text, other) == 0) {
            return true;
        }
    }
    return false;
}

/** Holds the moves to one name or more and none twice. The game reads them from the clips. */
static bool check_moves(const MoTechJson *json, uint32_t list, const MoTechRecordField *, void *) {
    const uint32_t count = motech_json_count(json, list);
    bool sound = count > 0 && motech_json_is(json, list, MOTECH_JSON_ARRAY);
    for (uint32_t i = 0; sound && i < count; i++) {
        char move[MOTECH_PACK_ID_MAX];
        sound = motech_json_text(json, motech_json_item(json, list, i), move, sizeof move) &&
                !stands_before(json, list, i, move);
    }
    return sound;
}

static const MoTechRecordField PREVIEW_FIELDS[] = {
    {.name = "yaw",
     .read = motech_record_number,
     .at = offsetof(MoTechPackPreview, yaw),
     .range = {-180.0, 180.0},
     .optional = true},
    {.name = "zoom",
     .read = motech_record_number,
     .at = offsetof(MoTechPackPreview, zoom),
     .range = {0.5, 3.0},
     .optional = true},
    {.name = "right",
     .read = motech_record_number,
     .at = offsetof(MoTechPackPreview, right),
     .range = {-0.5, 0.5},
     .optional = true},
    {.name = "up",
     .read = motech_record_number,
     .at = offsetof(MoTechPackPreview, up),
     .range = {-0.5, 0.5},
     .optional = true},
};
static const MoTechRecord PREVIEW = {PREVIEW_FIELDS, 4};

/** Reads the preview. */
static bool read_preview(const MoTechJson *json, uint32_t node, const MoTechRecordField *,
                         void *place) {
    return motech_record_read(json, node, &PREVIEW, place);
}

/** The members of a character, in the order they are checked. */
enum : size_t {
    CHARACTER_ID,
    CHARACTER_TITLE,
    CHARACTER_ORDER,
    CHARACTER_MODEL,
    CHARACTER_MOVES,
    CHARACTER_BOSS,
    CHARACTER_PORTRAIT,
    CHARACTER_PREVIEW,
    CHARACTER_MEMBERS
};
static const MoTechRecordField CHARACTER_FIELDS[] = {
    [CHARACTER_ID] = {.name = "id",
                      .read = read_id,
                      .at = offsetof(MoTechPackCharacter, id),
                      .cap = MOTECH_PACK_ID_MAX},
    [CHARACTER_TITLE] = {.name = kTitle,
                         .read = motech_record_text,
                         .at = offsetof(MoTechPackCharacter, title),
                         .cap = MOTECH_PACK_ENTRY_TITLE_MAX},
    [CHARACTER_ORDER] = {.name = "order",
                         .read = read_order,
                         .at = offsetof(MoTechPackCharacter, order),
                         .range = {0.0, UINT16_MAX}},
    [CHARACTER_MODEL] = {.name = "model",
                         .read = motech_record_model,
                         .at = offsetof(MoTechPackCharacter, model),
                         .cap = MOTECH_PACK_PATH_MAX},
    [CHARACTER_MOVES] = {.name = "moves", .read = check_moves},
    [CHARACTER_BOSS] = {.name = "boss",
                        .read = motech_record_truth,
                        .at = offsetof(MoTechPackCharacter, boss),
                        .optional = true},
    [CHARACTER_PORTRAIT] = {.name = "portrait",
                            .read = read_image,
                            .at = offsetof(MoTechPackCharacter, portrait),
                            .cap = MOTECH_PACK_PATH_MAX,
                            .optional = true},
    [CHARACTER_PREVIEW] = {.name = "preview",
                           .read = read_preview,
                           .at = offsetof(MoTechPackCharacter, preview),
                           .optional = true},
};
static const MoTechRecord CHARACTER = {CHARACTER_FIELDS, CHARACTER_MEMBERS};

/** Reads one character and tells its fault. */
static bool read_character(const MoTechJson *json, uint32_t node, MoTechPackCharacter *out) {
    *out = (MoTechPackCharacter){.preview = {.zoom = 1.0f}};
    const size_t bad = motech_record_fill(json, node, &CHARACTER, out);
    if (bad == CHARACTER_ID) {
        return motech_pack_refuse(&out->fault, "its id is no mod name");
    }
    if (!motech_record_holds(json, node, &CHARACTER, 0)) {
        return motech_pack_refuse(&out->fault, "it lacks a member or has one that is not known");
    }
    return bad == CHARACTER_MEMBERS ||
           motech_pack_refuse(&out->fault, "its %s is wrong", CHARACTER_FIELDS[bad].name);
}

/** Tells whether no sound character before this one has its id or its order. */
static bool stands_alone(MoTechCharacterPack *pack, size_t index) {
    MoTechPackCharacter *own = &pack->characters[index];
    for (size_t i = 0; i < index; i++) {
        const MoTechPackCharacter *other = &pack->characters[i];
        const bool same_id = strcmp(other->id, own->id) == 0;
        const bool clash = same_id || other->order == own->order;
        if (clash && !other->hidden) {
            return motech_pack_refuse(&own->fault, "an entry before it has the same %s",
                                      same_id ? "id" : "order");
        }
    }
    return true;
}

/* ---- the envelope ---- */

/** Reads the kind into a bool, true for a rompack and false for a modpak. */
static bool read_kind(const MoTechJson *json, uint32_t node, const MoTechRecordField *,
                      void *place) {
    char kind[KIND_CAP];
    if (!motech_json_text(json, node, kind, sizeof kind)) {
        return false;
    }
    bool *rompack = place;
    *rompack = strcmp(kind, "rompack") == 0;
    return *rompack || strcmp(kind, "modpak") == 0;
}

static const MoTechRecordField PACK_FIELDS[] = {
    {.name = "schema"},
    {.name = "id",
     .read = read_id,
     .at = offsetof(MoTechCharacterPack, id),
     .cap = MOTECH_PACK_ID_MAX},
    {.name = kTitle,
     .read = motech_record_text,
     .at = offsetof(MoTechCharacterPack, title),
     .cap = MOTECH_PACK_TITLE_MAX},
    {.name = "kind", .read = read_kind, .at = offsetof(MoTechCharacterPack, rompack)},
    {.name = "characters"},
    {.name = "arenas"},
    {.name = "unlocks", .optional = true},
    {.name = "earned_only", .optional = true},
};
static const MoTechRecord PACK = {PACK_FIELDS, sizeof PACK_FIELDS / sizeof PACK_FIELDS[0]};

/** Tells whether a name of the game is there and new beside the engine's and those before it. */
static bool list_name_valid(const MoTechPackLists *lists, size_t index) {
    const char *name = lists->names[index];
    bool fresh = name != nullptr;
    for (size_t i = 0; fresh && i < PACK.count; i++) {
        fresh = strcmp(name, PACK.fields[i].name) != 0;
    }
    for (size_t i = 0; fresh && i < index; i++) {
        fresh = strcmp(name, lists->names[i]) != 0;
    }
    return fresh;
}

/** Tells whether the lists of the game keep their rule. */
static bool lists_valid(const MoTechPackLists *lists) {
    if (lists == nullptr || lists->count > MOTECH_PACK_LISTS_MAX) {
        return false;
    }
    bool sound = lists->count == 0 || lists->names != nullptr;
    for (size_t i = 0; sound && i < lists->count; i++) {
        sound = list_name_valid(lists, i);
    }
    return sound;
}

/** Tells whether the envelope has its members, lists that the game named and nothing else. */
static bool members_known(const MoTechJson *json, const MoTechPackLists *lists) {
    uint32_t own = 0;
    for (size_t i = 0; i < lists->count; i++) {
        const uint32_t node = motech_json_member(json, 0, lists->names[i]);
        if (node == MOTECH_JSON_NONE) {
            continue;
        }
        if (!motech_json_is(json, node, MOTECH_JSON_ARRAY)) {
            return false;
        }
        own++;
    }
    return motech_record_holds(json, 0, &PACK, own);
}

/** Reads the envelope and every character, and hides each one that breaks a rule. */
static int read_pack(const MoTechJson *json, const MoTechPackLists *lists,
                     MoTechCharacterPack *out) {
    const uint32_t list = motech_json_member(json, 0, "characters");
    const uint32_t count = motech_json_count(json, list);
    const bool named =
        members_known(json, lists) && motech_record_fill(json, 0, &PACK, out) == PACK.count;
    if (!named || !motech_json_is(json, list, MOTECH_JSON_ARRAY)) {
        return MOTECH_ERR_FORMAT;
    }
    if (count == 0) {
        return MOTECH_OK;
    }
    out->characters = calloc(count, sizeof *out->characters);
    if (out->characters == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    out->character_count = count;
    for (uint32_t i = 0; i < count; i++) {
        MoTechPackCharacter *character = &out->characters[i];
        const bool sound = read_character(json, motech_json_item(json, list, i), character);
        character->hidden = !sound || !stands_alone(out, i);
    }
    return MOTECH_OK;
}

int motech_character_pack_read(const void *bytes, size_t size, const MoTechPackLists *lists,
                               MoTechCharacterPack *out, MoTechPackFault *fault) {
    if (bytes == nullptr || out == nullptr || !lists_valid(lists)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechJsonFile file;
    int status = motech_json_open_told(bytes, size, "motech.pack/1", fault, &file);
    if (status != MOTECH_OK) {
        return status;
    }
    MoTechCharacterPack pack = {0};
    status = read_pack(&file.json, lists, &pack);
    motech_json_close(&file);
    if (status == MOTECH_OK) {
        *out = pack;
    } else if (status == MOTECH_ERR_FORMAT) {
        (void)motech_pack_refuse(fault, "a member of the envelope is missing, wrong or not known");
    }
    return status;
}

void motech_character_pack_free(MoTechCharacterPack *pack) {
    free(pack->characters);
    *pack = (MoTechCharacterPack){0};
}

int motech_character_pack_file(const MoTechCharacterPack *pack, size_t character, const char *file,
                               char *path, size_t cap) {
    if (path == nullptr || cap == 0) {
        return MOTECH_ERR_INVALID;
    }
    path[0] = 0;
    if (pack == nullptr || file == nullptr || character >= pack->character_count) {
        return MOTECH_ERR_INVALID;
    }
    const char *id = pack->characters[character].id;
    const int status = motech_text_format(path, cap, "data/%s/%s/%s", pack->id, id, file);
    if (status != MOTECH_OK) {
        path[0] = 0;
    }
    return status;
}

/* The reader of the characters of a pack. */
#include "motech/character_pack.h"

#include <stdlib.h>
#include <string.h>

#include "motech/text.h"
#include "record.h"

static const char kTitle[] = "title";
/* The one list of the content that this reader reads. */
static const char kCharacters[] = "characters";

/* ---- one character ---- */

/** Reads the id of a character. */
static bool read_id(const MoTechJson *json, uint32_t node, const MoTechRecordField *, void *place) {
    return motech_json_mod_id(json, node, place);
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

/** Reads the path of a JSON document of the data folder into cap bytes. */
static bool read_document(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                          void *place) {
    static const char folder[] = "data/";
    return motech_record_text(json, node, field, place) &&
           motech_pack_classify(place) == MOTECH_ASSET_DATA &&
           strncmp(place, folder, sizeof folder - 1) == 0;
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
    CHARACTER_PREVIEW_MODEL,
    CHARACTER_PREVIEW_CLIPS,
    CHARACTER_MEMBERS
};
static const MoTechRecordField CHARACTER_FIELDS[] = {
    [CHARACTER_ID] = {.name = "id", .read = read_id, .at = offsetof(MoTechPackCharacter, id)},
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
    [CHARACTER_PREVIEW_MODEL] = {.name = "preview_model",
                                 .read = motech_record_model,
                                 .at = offsetof(MoTechPackCharacter, preview_model),
                                 .cap = MOTECH_PACK_PATH_MAX,
                                 .optional = true},
    [CHARACTER_PREVIEW_CLIPS] = {.name = "preview_clips",
                                 .read = read_document,
                                 .at = offsetof(MoTechPackCharacter, preview_clips),
                                 .cap = MOTECH_PACK_PATH_MAX,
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
    if (bad != CHARACTER_MEMBERS) {
        return motech_pack_refuse(&out->fault, "its %s is wrong", CHARACTER_FIELDS[bad].name);
    }
    return out->preview_clips[0] == 0 || out->preview_model[0] != 0 ||
           motech_pack_refuse(&out->fault, "it has preview_clips and no preview_model");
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

/* ---- the pack ---- */

/** Reads every character of the list and hides each one that breaks a rule. */
static int read_characters(const MoTechJson *json, uint32_t list, MoTechCharacterPack *out) {
    const uint32_t count = motech_json_count(json, list);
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

/** Tells whether the lists of a game leave room for the characters. */
static bool lists_fit(const MoTechPackLists *lists) {
    if (lists == nullptr || lists->count >= MOTECH_PACK_LISTS_MAX) {
        return false;
    }
    return lists->count == 0 || lists->names != nullptr;
}

int motech_character_pack_read(const void *bytes, size_t size, const MoTechPackLists *lists,
                               MoTechCharacterPack *out, MoTechPackFault *fault) {
    if (out == nullptr || !lists_fit(lists)) {
        return MOTECH_ERR_INVALID;
    }
    /* The envelope refuses a name of the game that is null, stands twice or is this one. */
    const char *names[MOTECH_PACK_LISTS_MAX] = {kCharacters};
    for (size_t i = 0; i < lists->count; i++) {
        names[i + 1] = lists->names[i];
    }
    const MoTechPackLists all = {names, lists->count + 1};
    MoTechPackEnvelope envelope;
    int status = motech_pack_envelope_read(bytes, size, &all, &envelope, fault);
    if (status != MOTECH_OK) {
        return status;
    }
    MoTechCharacterPack pack = {.rompack = envelope.rompack};
    memcpy(pack.id, envelope.id, sizeof pack.id);
    memcpy(pack.title, envelope.title, sizeof pack.title);
    const uint32_t list = motech_json_member(&envelope.json, envelope.content, kCharacters);
    status = read_characters(&envelope.json, list, &pack);
    motech_pack_envelope_close(&envelope);
    if (status == MOTECH_OK) {
        *out = pack;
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

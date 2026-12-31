/* The reader of the envelope of a pack and of its characters. */
#include "motech/character_pack.h"

#include <stdlib.h>
#include <string.h>

#include "json_place.h"
#include "motech/pack.h"

static const char kSchema[] = "motech.pack/1";
static const char kTitle[] = "title";
static const char kOrder[] = "order";
static const char kModel[] = "model";
static const char kMoves[] = "moves";
static const char kPortrait[] = "portrait";
static const char kPreview[] = "preview";
static const char kBoss[] = "boss";
static constexpr double YAW_MOST = 180.0;
static constexpr double ZOOM_LEAST = 0.5;
static constexpr double ZOOM_MOST = 3.0;
static constexpr double MOVE_MOST = 0.5;
static constexpr size_t KIND_CAP = 16;

/** Reads the text of a member. */
static bool read_text(const MoTechJson *json, uint32_t object, const char *name, char *out,
                      size_t cap) {
    return motech_json_text(json, motech_json_member(json, object, name), out, cap);
}

/** Reads the member id, a mod name that starts with a letter or a digit. */
static bool read_id(const MoTechJson *json, uint32_t object, char *out) {
    if (!read_text(json, object, "id", out, MOTECH_PACK_ID_MAX) || !motech_pack_name_valid(out)) {
        return false;
    }
    return out[0] != '_' && out[0] != '-';
}

/** Reads the path of a member, which must be of a kind of asset. */
static bool read_path(const MoTechJson *json, uint32_t object, const char *name,
                      MoTechAssetKind kind, char *out) {
    return read_text(json, object, name, out, MOTECH_PACK_PATH_MAX) &&
           motech_pack_classify(out) == kind;
}

/** Reads one member of the preview, which keeps its value when it is left out. */
static bool read_share(const MoTechJson *json, uint32_t object, const char *name,
                       MoTechJsonRange range, float *out) {
    const uint32_t node = motech_json_member(json, object, name);
    return node == MOTECH_JSON_NONE || motech_json_number_in(json, node, range, out);
}

/** Reads the optional preview. */
static bool read_preview(const MoTechJson *json, uint32_t entry, MoTechPackPreview *out) {
    static const char *const names[] = {"yaw", "zoom", "right", "up"};
    static const MoTechJsonMembers members = {names, 4, 0};
    const MoTechJsonRange move = {-MOVE_MOST, MOVE_MOST};
    const uint32_t preview = motech_json_member(json, entry, kPreview);
    *out = (MoTechPackPreview){.zoom = 1.0f};
    if (preview == MOTECH_JSON_NONE) {
        return true;
    }
    if (!motech_json_has_only(json, preview, &members)) {
        return false;
    }
    const bool turned =
        read_share(json, preview, "yaw", (MoTechJsonRange){-YAW_MOST, YAW_MOST}, &out->yaw) &&
        read_share(json, preview, "zoom", (MoTechJsonRange){ZOOM_LEAST, ZOOM_MOST}, &out->zoom);
    const bool moved = read_share(json, preview, "right", move, &out->right) &&
                       read_share(json, preview, "up", move, &out->up);
    return turned && moved;
}

/** Tells whether the member moves lists at least one move, each a name and none twice. */
static bool moves_valid(const MoTechJson *json, uint32_t entry) {
    const uint32_t list = motech_json_member(json, entry, kMoves);
    const uint32_t count = motech_json_count(json, list);
    if (count == 0 || !motech_json_is(json, list, MOTECH_JSON_ARRAY)) {
        return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        char name[MOTECH_PACK_ID_MAX];
        if (!motech_json_text(json, motech_json_item(json, list, i), name, sizeof name)) {
            return false;
        }
        for (uint32_t k = 0; k < i; k++) {
            char other[MOTECH_PACK_ID_MAX];
            const uint32_t node = motech_json_item(json, list, k);
            if (motech_json_text(json, node, other, sizeof other) && strcmp(name, other) == 0) {
                return false;
            }
        }
    }
    return true;
}

/** Reads the members that an entry may leave out. Returns the name of a wrong one or nullptr. */
static const char *read_options(const MoTechJson *json, uint32_t entry, MoTechPackCharacter *out) {
    const uint32_t boss = motech_json_member(json, entry, kBoss);
    if (boss != MOTECH_JSON_NONE && !motech_json_bool(json, boss, &out->boss)) {
        return kBoss;
    }
    if (motech_json_member(json, entry, kPortrait) != MOTECH_JSON_NONE &&
        !read_path(json, entry, kPortrait, MOTECH_ASSET_IMAGE, out->portrait)) {
        return kPortrait;
    }
    return read_preview(json, entry, &out->preview) ? nullptr : kPreview;
}

/** Reads the members behind the id. Returns the name of a wrong one or nullptr. */
static const char *read_rest(const MoTechJson *json, uint32_t entry, MoTechPackCharacter *out) {
    int64_t order = 0;
    if (!read_text(json, entry, kTitle, out->title, sizeof out->title)) {
        return kTitle;
    }
    const uint32_t place = motech_json_member(json, entry, kOrder);
    if (!motech_json_whole_in(json, place, (MoTechJsonRange){0.0, UINT16_MAX}, &order)) {
        return kOrder;
    }
    out->order = (uint16_t)order;
    if (!read_path(json, entry, kModel, MOTECH_ASSET_MODEL, out->model)) {
        return kModel;
    }
    return moves_valid(json, entry) ? read_options(json, entry, out) : kMoves;
}

/** Reads one entry and says what is wrong with it. */
static bool read_character(const MoTechJson *json, uint32_t entry, MoTechPackCharacter *out) {
    static const char *const names[] = {"id",   kTitle,    kOrder,   kModel,
                                        kMoves, kPortrait, kPreview, kBoss};
    static const MoTechJsonMembers members = {names, 8, 5};
    if (!read_id(json, entry, out->id)) {
        return motech_pack_refuse(&out->fault, "its id is no mod name");
    }
    if (!motech_json_has_only(json, entry, &members)) {
        return motech_pack_refuse(&out->fault, "it lacks a member or has one that is not known");
    }
    const char *bad = read_rest(json, entry, out);
    return bad == nullptr || motech_pack_refuse(&out->fault, "its %s is wrong", bad);
}

/** Tells whether no earlier sound entry has the id or the order of this one. */
static bool stands_alone(MoTechPackCharacter *characters, size_t index) {
    MoTechPackCharacter *own = &characters[index];
    for (size_t i = 0; i < index; i++) {
        const bool same_id = strcmp(characters[i].id, own->id) == 0;
        const bool same = same_id || characters[i].order == own->order;
        if (!characters[i].hidden && same) {
            return motech_pack_refuse(&own->fault, "an entry before it has the same %s",
                                      same_id ? "id" : kOrder);
        }
    }
    return true;
}

/** Reads every entry of the list. */
static int read_characters(const MoTechJson *json, MoTechCharacterPack *out) {
    const uint32_t list = motech_json_member(json, 0, "characters");
    const uint32_t count = motech_json_count(json, list);
    if (!motech_json_is(json, list, MOTECH_JSON_ARRAY)) {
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
        character->hidden = !sound || !stands_alone(out->characters, i);
    }
    return MOTECH_OK;
}

/* The members of the envelope that the engine knows, those a pack must have first. */
static const char *const kHead[] = {"schema",     "id",     kTitle,    "kind",
                                    "characters", "arenas", "unlocks", "earned_only"};
static constexpr size_t HEAD_COUNT = sizeof kHead / sizeof kHead[0];
static constexpr size_t HEAD_REQUIRED = 6;

/** Tells whether a name stands in a list of names. */
static bool named(const char *name, const char *const *names, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (strcmp(name, names[i]) == 0) {
            return true;
        }
    }
    return false;
}

/** Tells whether each name of the game is there and none stands twice beside those of the engine. */
static bool lists_valid(const MoTechPackLists *lists) {
    if (lists == nullptr || lists->count > MOTECH_PACK_LISTS_MAX) {
        return false;
    }
    const bool unnamed = lists->count > 0 && lists->names == nullptr;
    if (unnamed) {
        return false;
    }
    for (size_t i = 0; i < lists->count; i++) {
        const char *name = lists->names[i];
        if (name == nullptr || named(name, kHead, HEAD_COUNT) || named(name, lists->names, i)) {
            return false;
        }
    }
    return true;
}

/** Tells whether the envelope has no unknown member and each list of the game is an array. */
static bool members_valid(const MoTechJson *json, const MoTechPackLists *lists) {
    const char *names[HEAD_COUNT + MOTECH_PACK_LISTS_MAX];
    memcpy(names, kHead, sizeof kHead);
    for (size_t i = 0; i < lists->count; i++) {
        const uint32_t node = motech_json_member(json, 0, lists->names[i]);
        if (node != MOTECH_JSON_NONE && !motech_json_is(json, node, MOTECH_JSON_ARRAY)) {
            return false;
        }
        names[HEAD_COUNT + i] = lists->names[i];
    }
    const MoTechJsonMembers members = {names, HEAD_COUNT + lists->count, HEAD_REQUIRED};
    return motech_json_has_only(json, 0, &members);
}

/** Reads the name of the pack and holds the envelope to its members. */
static bool read_head(const MoTechJson *json, const MoTechPackLists *lists,
                      MoTechCharacterPack *out) {
    char kind[KIND_CAP];
    if (!members_valid(json, lists) || !read_id(json, 0, out->id)) {
        return false;
    }
    if (!read_text(json, 0, kTitle, out->title, sizeof out->title) ||
        !read_text(json, 0, "kind", kind, sizeof kind)) {
        return false;
    }
    out->rompack = strcmp(kind, "rompack") == 0;
    return out->rompack || strcmp(kind, "modpak") == 0;
}

int motech_character_pack_read(const void *bytes, size_t size, const MoTechPackLists *lists,
                               MoTechCharacterPack *out, MoTechPackFault *fault) {
    if (bytes == nullptr || out == nullptr || !lists_valid(lists)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechJsonFile file;
    int status = motech_json_open_told(bytes, size, kSchema, fault, &file);
    if (status != MOTECH_OK) {
        return status;
    }
    MoTechCharacterPack pack = {0};
    status = read_head(&file.json, lists, &pack) ? read_characters(&file.json, &pack)
                                                 : MOTECH_ERR_FORMAT;
    motech_json_close(&file);
    if (status == MOTECH_OK) {
        *out = pack;
    } else {
        (void)motech_pack_refuse(fault, "a member of the envelope is missing, wrong or not known");
        motech_character_pack_free(&pack);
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
    const char *const parts[] = {"data/", pack->id, "/", pack->characters[character].id, "/", file};
    size_t used = 0;
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        const size_t length = strlen(parts[i]);
        if (length >= cap - used) {
            path[0] = 0;
            return MOTECH_ERR_FULL;
        }
        memcpy(path + used, parts[i], length + 1);
        used += length;
    }
    return MOTECH_OK;
}

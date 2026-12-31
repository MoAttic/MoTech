/* The one parser of motech.pack/1. */
#include "motech/pack_envelope.h"

#include <string.h>

#include "json_place.h"

static constexpr size_t KIND_CAP = 16;
/* The most bytes of a refused name that a reason shows. */
static constexpr uint32_t NAME_SHOWN = 64;

static const char *const MEMBERS[] = {"schema", "id", "title", "kind", "content"};
static const MoTechPackLists ENVELOPE = {MEMBERS, sizeof MEMBERS / sizeof MEMBERS[0]};

/** Tells whether the lists of a read keep their rule. */
static bool lists_sound(const MoTechPackLists *lists) {
    if (lists == nullptr || lists->count > MOTECH_PACK_LISTS_MAX) {
        return false;
    }
    bool sound = lists->count == 0 || lists->names != nullptr;
    for (size_t i = 0; sound && i < lists->count; i++) {
        sound = lists->names[i] != nullptr;
        for (size_t before = 0; sound && before < i; before++) {
            sound = strcmp(lists->names[i], lists->names[before]) != 0;
        }
    }
    return sound;
}

/** Tells whether the value of a member stands under one of the names. */
static bool named(const MoTechJson *json, uint32_t object, uint32_t value,
                  const MoTechPackLists *names) {
    for (size_t i = 0; i < names->count; i++) {
        if (motech_json_member(json, object, names->names[i]) == value) {
            return true;
        }
    }
    return false;
}

/** Refuses a member and shows its name as the document writes it. */
static bool refuse_name(const MoTechJson *json, uint32_t name, const char *why,
                        MoTechPackFault *fault) {
    const MoTechJsonNode *node = &json->nodes[name];
    const int shown = (int)(node->size < NAME_SHOWN ? node->size : NAME_SHOWN);
    return motech_pack_refuse(fault, "%.*s %s", shown, json->text + node->at, why);
}

/** Holds the root to the members of the envelope. */
static bool root_known(const MoTechJson *json, MoTechPackFault *fault) {
    /* The value of a member follows the node of its name. */
    uint32_t name = 1;
    for (uint32_t left = motech_json_count(json, 0); left > 0; left--) {
        if (!named(json, 0, name + 1, &ENVELOPE)) {
            return refuse_name(json, name, "is not a member of the envelope", fault);
        }
        name = json->nodes[name + 1].next;
    }
    return true;
}

/** Holds the content to an object of arrays under the names of the read. */
static bool content_known(const MoTechJson *json, uint32_t content, const MoTechPackLists *lists,
                          MoTechPackFault *fault) {
    if (!motech_json_is(json, content, MOTECH_JSON_OBJECT)) {
        return motech_pack_refuse(fault, "content is no object");
    }
    uint32_t name = content + 1;
    for (uint32_t left = motech_json_count(json, content); left > 0; left--) {
        if (!named(json, content, name + 1, lists)) {
            return refuse_name(json, name, "is a list that the game did not name", fault);
        }
        if (!motech_json_is(json, name + 1, MOTECH_JSON_ARRAY)) {
            return refuse_name(json, name, "is no list", fault);
        }
        name = json->nodes[name + 1].next;
    }
    return true;
}

/** Reads the id, the title and the kind, and finds the content. */
static bool read_head(const MoTechJson *json, MoTechPackEnvelope *out) {
    char kind[KIND_CAP];
    out->content = motech_json_member(json, 0, "content");
    const bool sound =
        motech_json_mod_id(json, motech_json_member(json, 0, "id"), out->id) &&
        motech_json_text(json, motech_json_member(json, 0, "title"), out->title,
                         sizeof out->title) &&
        motech_json_text(json, motech_json_member(json, 0, "kind"), kind, sizeof kind);
    if (!sound || out->content == MOTECH_JSON_NONE) {
        return false;
    }
    out->rompack = strcmp(kind, "rompack") == 0;
    return out->rompack || strcmp(kind, "modpak") == 0;
}

int motech_pack_envelope_read(const void *bytes, size_t size, const MoTechPackLists *lists,
                              MoTechPackEnvelope *out, MoTechPackFault *fault) {
    if (bytes == nullptr || out == nullptr || !lists_sound(lists)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechJsonFile file;
    const int status = motech_json_open_told(bytes, size, "motech.pack/1", fault, &file);
    if (status != MOTECH_OK) {
        return status;
    }
    MoTechPackEnvelope envelope = {.json = file.json, .held = file.nodes};
    const bool sound = motech_json_is(&file.json, 0, MOTECH_JSON_OBJECT) &&
                       root_known(&file.json, fault) && read_head(&file.json, &envelope) &&
                       content_known(&file.json, envelope.content, lists, fault);
    if (!sound) {
        motech_json_close(&file);
        /* A reason that names a member stands, and this one covers the rest. */
        (void)motech_pack_refuse(fault, "a member of the envelope is missing or wrong");
        return MOTECH_ERR_FORMAT;
    }
    *out = envelope;
    return MOTECH_OK;
}

void motech_pack_envelope_close(MoTechPackEnvelope *envelope) {
    MoTechJsonFile file = {.json = envelope->json, .nodes = envelope->held};
    motech_json_close(&file);
    *envelope = (MoTechPackEnvelope){0};
}

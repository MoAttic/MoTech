/* The readers of motech.rig/1, of motech.clips/1 and of its track file. */
#include "motech/character_rig.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "json_place.h"

/** The layout of a track file: MTCL, a version, the joints and the clips, each in four bytes. */
enum : uint32_t {
    WORD_BYTES = 4,
    BYTE_BITS = 8,
    VERSION_AT = 4,
    JOINTS_AT = 8,
    CLIPS_AT = 12,
    HEADER_BYTES = 16,
    KEY_BYTES = 28
};

static const char kRigSchema[] = "motech.rig/1";
static const char kClipsSchema[] = "motech.clips/1";
static const char kPosition[] = "position";
static const char kRotation[] = "rotation";
static const char kJoint[] = "joint";
static const char kJoints[] = "joints";
static const char kSockets[] = "sockets";
static const char kMasks[] = "masks";
static const char kName[] = "name";
static const char kMagic[] = "MTCL";
/* The reasons that more than one check gives. */
static const char kTwice[] = "%s stands twice";
static const char kNoList[] = "%s is no list";
static const char kNoDocument[] = "not a %s document with its members and no other";
static const char kBadClip[] = "clip %s is malformed";
static constexpr double PLACE_MOST = 1.0e6;
static constexpr double RATE_MOST = 240.0;

/* ---- the rig ---- */

/** Reads the parent of a joint, which stands before it. */
static bool read_parent(const MoTechJson *json, uint32_t node, MoTechRigJoint *joint, size_t index,
                        MoTechPackFault *fault) {
    const MoTechJsonRange any = {-1.0, (double)MOTECH_RIG_JOINTS_MAX - 1.0};
    int64_t parent = 0;
    if (!motech_json_whole_in(json, motech_json_member(json, node, "parent"), any, &parent)) {
        return motech_pack_refuse(fault, "joint %zu is malformed", index);
    }
    joint->parent = (int32_t)parent;
    if (parent >= (int64_t)index) {
        return motech_pack_refuse(fault, "joint %s comes before its parent", joint->name);
    }
    return true;
}

/** Reads one joint, which must stand after its parent and have a name of its own. */
static bool read_joint(const MoTechJson *json, uint32_t node, MoTechRig *rig, size_t index,
                       MoTechPackFault *fault) {
    static const char *const names[] = {kName, "parent", kPosition, kRotation};
    static const MoTechJsonMembers members = {names, 4, 4};
    MoTechRigJoint *joint = &rig->joints[index];
    if (!motech_json_has_only(json, node, &members) ||
        !motech_json_text(json, motech_json_member(json, node, kName), joint->name,
                          sizeof joint->name)) {
        return motech_pack_refuse(fault, "joint %zu is malformed", index);
    }
    /* The joints so far are those before this one, so an equal name is found among them. */
    rig->joint_count = index;
    if (motech_rig_joint(rig, joint->name) >= 0) {
        return motech_pack_refuse(fault, kTwice, joint->name);
    }
    if (!read_parent(json, node, joint, index, fault)) {
        return false;
    }
    rig->joint_count = index + 1;
    const bool placed = motech_json_position(json, node, PLACE_MOST, &joint->position) &&
                        motech_json_rotation(json, node, &joint->rotation);
    return placed || motech_pack_refuse(fault, "joint %s has no place or no turn of unit length",
                                        joint->name);
}

/** Reads the joints into the room of the rig. */
static int read_joints(const MoTechJson *json, MoTechRig *rig, MoTechPackFault *fault) {
    const uint32_t list = motech_json_member(json, 0, kJoints);
    const uint32_t count = motech_json_count(json, list);
    const bool counted = count > 0 && count <= MOTECH_RIG_JOINTS_MAX;
    if (!counted || !motech_json_is(json, list, MOTECH_JSON_ARRAY)) {
        (void)motech_pack_refuse(fault, "needs 1 to %zu joints", MOTECH_RIG_JOINTS_MAX);
        return MOTECH_ERR_FORMAT;
    }
    rig->joints = calloc(count, sizeof *rig->joints);
    if (rig->joints == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    for (uint32_t i = 0; i < count; i++) {
        if (!read_joint(json, motech_json_item(json, list, i), rig, i, fault)) {
            return MOTECH_ERR_FORMAT;
        }
    }
    return MOTECH_OK;
}

/** Finds the joint that a string node names, or -1. */
static int32_t named_joint(const MoTechJson *json, uint32_t node, const MoTechRig *rig) {
    char name[MOTECH_RIG_NAME_MAX];
    return motech_json_text(json, node, name, sizeof name) ? motech_rig_joint(rig, name) : -1;
}

/** Finds a name in a list, or gives the count of the list. */
static size_t place_of(const char *name, const char *const *names, size_t count) {
    size_t place = 0;
    while (place < count && strcmp(name, names[place]) != 0) {
        place++;
    }
    return place;
}

/** The names of one kind that the game asks for, and which of them the document had so far. */
typedef struct {
    const char *kind;
    const char *member; /* the list of the document that holds them */
    const char *const *names;
    size_t count;
    bool held[MOTECH_RIG_SOCKETS_MAX];
} Asked;
static_assert(MOTECH_RIG_MASKS_MAX <= MOTECH_RIG_SOCKETS_MAX);

/** Reads the name of an entry and marks its place among the asked names. */
static bool claim(const MoTechJson *json, uint32_t node, Asked *asked, size_t *place,
                  MoTechPackFault *fault) {
    char name[MOTECH_RIG_NAME_MAX] = "";
    if (!motech_json_text(json, motech_json_member(json, node, kName), name, sizeof name)) {
        return motech_pack_refuse(fault, "a %s is malformed", asked->kind);
    }
    *place = place_of(name, asked->names, asked->count);
    if (*place == asked->count) {
        return motech_pack_refuse(fault, "%s %s is none the game asks for", asked->kind, name);
    }
    if (asked->held[*place]) {
        return motech_pack_refuse(fault, kTwice, name);
    }
    asked->held[*place] = true;
    return true;
}

/** Tells whether the document had every asked name, and else says the first it lacks. */
static bool all_held(const Asked *asked, MoTechPackFault *fault) {
    for (size_t i = 0; i < asked->count; i++) {
        if (!asked->held[i]) {
            return motech_pack_refuse(fault, "%s %s is missing", asked->kind, asked->names[i]);
        }
    }
    return true;
}

/** Reads one socket into the place of its name. */
static bool read_socket(const MoTechJson *json, uint32_t node, MoTechRig *rig, Asked *asked,
                        MoTechPackFault *fault) {
    static const char *const names[] = {kName, kJoint, kPosition, kRotation};
    static const MoTechJsonMembers members = {names, 4, 4};
    size_t place = 0;
    if (!claim(json, node, asked, &place, fault)) {
        return false;
    }
    const int32_t joint = named_joint(json, motech_json_member(json, node, kJoint), rig);
    MoTechRigSocket *out = &rig->sockets[place];
    const bool placed = motech_json_has_only(json, node, &members) &&
                        motech_json_position(json, node, PLACE_MOST, &out->position) &&
                        motech_json_rotation(json, node, &out->rotation);
    if (joint < 0 || !placed) {
        return motech_pack_refuse(fault, "socket %s names no joint or its place is malformed",
                                  asked->names[place]);
    }
    out->joint = (uint32_t)joint;
    return true;
}

/** Reads one mask and sets its bit on each of its joints. */
static bool read_mask(const MoTechJson *json, uint32_t node, MoTechRig *rig, Asked *asked,
                      MoTechPackFault *fault) {
    static const char *const names[] = {kName, kJoints};
    static const MoTechJsonMembers members = {names, 2, 2};
    size_t place = 0;
    if (!claim(json, node, asked, &place, fault)) {
        return false;
    }
    const uint32_t list = motech_json_member(json, node, kJoints);
    if (!motech_json_has_only(json, node, &members) ||
        !motech_json_is(json, list, MOTECH_JSON_ARRAY)) {
        return motech_pack_refuse(fault, "mask %s is malformed", asked->names[place]);
    }
    for (uint32_t i = 0; i < motech_json_count(json, list); i++) {
        const int32_t joint = named_joint(json, motech_json_item(json, list, i), rig);
        if (joint < 0) {
            return motech_pack_refuse(fault, "mask %s names no joint at %u", asked->names[place],
                                      (unsigned)i);
        }
        rig->joints[joint].masks |= UINT32_C(1) << place;
    }
    return true;
}

/** Reads one entry of a list of sockets or masks. */
typedef bool (*ReadEntry)(const MoTechJson *json, uint32_t node, MoTechRig *rig, Asked *asked,
                          MoTechPackFault *fault);

/** Reads a list whose entries are the asked names, each of which stands once. */
static bool read_asked(const MoTechJson *json, ReadEntry read, MoTechRig *rig, Asked *asked,
                       MoTechPackFault *fault) {
    const uint32_t list = motech_json_member(json, 0, asked->member);
    if (!motech_json_is(json, list, MOTECH_JSON_ARRAY)) {
        return motech_pack_refuse(fault, kNoList, asked->member);
    }
    for (uint32_t i = 0; i < motech_json_count(json, list); i++) {
        if (!read(json, motech_json_item(json, list, i), rig, asked, fault)) {
            return false;
        }
    }
    return all_held(asked, fault);
}

/** Reads the members of a rig. */
static int read_rig(const MoTechJson *json, const MoTechRigNames *asked, MoTechRig *rig,
                    MoTechPackFault *fault) {
    static const char *const names[] = {"schema", kJoints, kSockets, kMasks};
    static const MoTechJsonMembers members = {names, 4, 4};
    if (!motech_json_has_only(json, 0, &members)) {
        (void)motech_pack_refuse(fault, kNoDocument, kRigSchema);
        return MOTECH_ERR_FORMAT;
    }
    const int status = read_joints(json, rig, fault);
    if (status != MOTECH_OK) {
        return status;
    }
    Asked sockets = {.kind = "socket",
                     .member = kSockets,
                     .names = asked->sockets,
                     .count = asked->socket_count};
    Asked masks = {
        .kind = "mask", .member = kMasks, .names = asked->masks, .count = asked->mask_count};
    rig->socket_count = asked->socket_count;
    const bool held = read_asked(json, read_socket, rig, &sockets, fault) &&
                      read_asked(json, read_mask, rig, &masks, fault);
    return held ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Tells whether each asked name of one kind can stand in a rig and stands once. */
static bool names_valid(const char *const *names, size_t count, size_t most) {
    const bool unnamed = count > 0 && names == nullptr;
    if (count > most || unnamed) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        const char *name = names[i];
        const bool sized =
            name != nullptr && name[0] != 0 && memchr(name, 0, MOTECH_RIG_NAME_MAX) != nullptr;
        if (!sized || place_of(name, names, i) != i) {
            return false;
        }
    }
    return true;
}

int motech_rig_read(const void *bytes, size_t size, const MoTechRigNames *names, MoTechRig *out,
                    MoTechPackFault *fault) {
    if (bytes == nullptr || out == nullptr || names == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (!names_valid(names->sockets, names->socket_count, MOTECH_RIG_SOCKETS_MAX) ||
        !names_valid(names->masks, names->mask_count, MOTECH_RIG_MASKS_MAX)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechJsonFile file;
    int status = motech_json_open_told(bytes, size, kRigSchema, fault, &file);
    if (status != MOTECH_OK) {
        return status;
    }
    MoTechRig rig = {0};
    status = read_rig(&file.json, names, &rig, fault);
    motech_json_close(&file);
    if (status == MOTECH_OK) {
        *out = rig;
    } else {
        motech_rig_free(&rig);
    }
    return status;
}

void motech_rig_free(MoTechRig *rig) {
    free(rig->joints);
    *rig = (MoTechRig){0};
}

int32_t motech_rig_joint(const MoTechRig *rig, const char *name) {
    for (size_t i = 0; i < rig->joint_count; i++) {
        if (strcmp(rig->joints[i].name, name) == 0) {
            return (int32_t)i;
        }
    }
    return -1;
}

/* ---- the moves ---- */

/** What the rows of a clip document are read against. */
typedef struct {
    const MoTechJson *json;
    const uint8_t *tracks;
    size_t size;
    size_t frame_bytes;
    size_t *offsets; /* where the keys of each clip start in the tracks */
    MoTechPackFault *fault;
} Source;

/** Reads four little endian bytes. */
static uint32_t word_at(const uint8_t *bytes) {
    uint32_t value = 0;
    for (uint32_t i = 0; i < WORD_BYTES; i++) {
        value |= (uint32_t)bytes[i] << (i * BYTE_BITS);
    }
    return value;
}

/** Reads the numbers of a row and holds its keys to the size of the tracks. */
static bool read_span(const Source *from, uint32_t node, MoTechClip *clip, size_t *start) {
    const MoTechJsonRange size = {HEADER_BYTES, (double)from->size};
    int64_t source = 0, frames = 0, offset = 0;
    const uint32_t numbered = motech_json_member(from->json, node, "source_clip");
    const uint32_t long_for = motech_json_member(from->json, node, "frames");
    if (!motech_json_whole_in(from->json, numbered, (MoTechJsonRange){0.0, INT32_MAX}, &source) ||
        !motech_json_whole_in(from->json, long_for, (MoTechJsonRange){1.0, INT32_MAX}, &frames)) {
        return motech_pack_refuse(from->fault, kBadClip, clip->name);
    }
    if (!motech_json_whole_in(from->json, motech_json_member(from->json, node, "offset"), size,
                              &offset)) {
        return motech_pack_refuse(from->fault, "clip %s starts outside the file", clip->name);
    }
    clip->frames = (uint32_t)frames;
    *start = (size_t)offset;
    if ((size_t)frames > (from->size - (size_t)offset) / from->frame_bytes) {
        return motech_pack_refuse(from->fault, "clip %s has keys past the file", clip->name);
    }
    return true;
}

/** Reads one row, whose name no earlier row has. */
static bool read_row(const Source *from, uint32_t node, MoTechClips *out, size_t index) {
    static const char *const names[] = {kName, "source_clip", "frames", "rate", "loop", "offset"};
    static const MoTechJsonMembers members = {names, 6, 6};
    MoTechClip *clip = &out->clips[index];
    if (!motech_json_has_only(from->json, node, &members) ||
        !motech_json_text(from->json, motech_json_member(from->json, node, kName), clip->name,
                          sizeof clip->name)) {
        return motech_pack_refuse(from->fault, "clip %zu is malformed", index);
    }
    if (motech_clips_find(out, clip->name) != nullptr) {
        return motech_pack_refuse(from->fault, "clip %s stands twice", clip->name);
    }
    out->clip_count = index + 1;
    const uint32_t rate = motech_json_member(from->json, node, "rate");
    const uint32_t loop = motech_json_member(from->json, node, "loop");
    const bool timed =
        motech_json_number_in(from->json, rate, (MoTechJsonRange){1.0, RATE_MOST}, &clip->rate) &&
        motech_json_bool(from->json, loop, &clip->loop);
    if (!timed) {
        return motech_pack_refuse(from->fault, kBadClip, clip->name);
    }
    return read_span(from, node, clip, &from->offsets[index]);
}

/** Checks one key: every number is finite and the turn has unit length. */
static bool key_valid(const float *key) {
    enum { X = 3, Y, Z, W };
    for (size_t i = 0; i < MOTECH_VEC3_FLOATS; i++) {
        if (!isfinite(key[i])) {
            return false;
        }
    }
    return motech_json_unit((MoTechQuat){key[X], key[Y], key[Z], key[W]});
}

/** Copies the keys of one clip out of the tracks. */
static bool copy_keys(const uint8_t *from, float *to, size_t count) {
    for (size_t k = 0; k < count; k++) {
        float *key = to + k * MOTECH_CLIP_KEY_FLOATS;
        for (size_t i = 0; i < MOTECH_CLIP_KEY_FLOATS; i++) {
            const uint32_t word = word_at(from + k * KEY_BYTES + i * WORD_BYTES);
            memcpy(&key[i], &word, sizeof word);
        }
        if (!key_valid(key)) {
            return false;
        }
    }
    return true;
}

/** Copies the keys of every clip into one block. */
static int store_keys(const Source *from, MoTechClips *out) {
    size_t keys = 0;
    for (size_t c = 0; c < out->clip_count; c++) {
        keys += (size_t)out->clips[c].frames * out->joint_count;
    }
    if (keys == 0) {
        return MOTECH_ERR_FORMAT;
    }
    out->keys = calloc(keys, KEY_BYTES);
    if (out->keys == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    float *to = out->keys;
    for (size_t c = 0; c < out->clip_count; c++) {
        const size_t count = (size_t)out->clips[c].frames * out->joint_count;
        if (!copy_keys(from->tracks + from->offsets[c], to, count)) {
            (void)motech_pack_refuse(from->fault, "a key of %s has a turn off unit length",
                                     out->clips[c].name);
            return MOTECH_ERR_FORMAT;
        }
        out->clips[c].keys = to;
        to += count * MOTECH_CLIP_KEY_FLOATS;
    }
    return MOTECH_OK;
}

/** Tells whether the head of the tracks agrees with the document and the rig. */
static bool head_agrees(const Source *from, uint32_t clips, size_t joints) {
    if (from->size < HEADER_BYTES || memcmp(from->tracks, kMagic, WORD_BYTES) != 0) {
        return false;
    }
    const bool counted =
        word_at(from->tracks + JOINTS_AT) == joints && word_at(from->tracks + CLIPS_AT) == clips;
    return counted && word_at(from->tracks + VERSION_AT) == 1;
}

/** Reads the rows of the document and then the keys. */
static int read_clips(Source *from, MoTechClips *out) {
    const uint32_t list = motech_json_member(from->json, 0, "clips");
    const uint32_t count = motech_json_count(from->json, list);
    const bool counted = count > 0 && count <= MOTECH_CLIPS_MAX && out->joint_count > 0;
    if (!counted || !head_agrees(from, count, out->joint_count)) {
        (void)motech_pack_refuse(
            from->fault, "its track file is no MTCL version 1 file of these joints and clips");
        return MOTECH_ERR_FORMAT;
    }
    out->clips = calloc(count, sizeof *out->clips);
    from->offsets = calloc(count, sizeof *from->offsets);
    if (out->clips == nullptr || from->offsets == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    for (uint32_t i = 0; i < count; i++) {
        if (!read_row(from, motech_json_item(from->json, list, i), out, i)) {
            return MOTECH_ERR_FORMAT;
        }
    }
    return store_keys(from, out);
}

/** Tells whether the document has its members and as many joints as the rig. */
static bool document_agrees(const MoTechJson *json, size_t joints, MoTechPackFault *fault) {
    static const char *const names[] = {"schema", "tracks", kJoints, "clips"};
    static const MoTechJsonMembers members = {names, 4, 4};
    const MoTechJsonRange any = {0.0, INT32_MAX};
    int64_t held = 0;
    if (!motech_json_has_only(json, 0, &members) ||
        !motech_json_whole_in(json, motech_json_member(json, 0, kJoints), any, &held)) {
        return motech_pack_refuse(fault, kNoDocument, kClipsSchema);
    }
    if (held != (int64_t)joints) {
        return motech_pack_refuse(fault, "%d joints where the rig has %zu", (int)held, joints);
    }
    return true;
}

int motech_clips_read(const MoTechClipFiles *files, const MoTechRig *rig, MoTechClips *out,
                      MoTechPackFault *fault) {
    if (files == nullptr || rig == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (files->document == nullptr || files->tracks == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechJsonFile file;
    int status =
        motech_json_open_told(files->document, files->document_size, kClipsSchema, fault, &file);
    if (status != MOTECH_OK) {
        return status;
    }
    MoTechClips clips = {.joint_count = rig->joint_count};
    Source from = {.json = &file.json,
                   .tracks = files->tracks,
                   .size = files->tracks_size,
                   .frame_bytes = rig->joint_count * KEY_BYTES,
                   .fault = fault};
    status = document_agrees(&file.json, rig->joint_count, fault) ? read_clips(&from, &clips)
                                                                  : MOTECH_ERR_FORMAT;
    free(from.offsets);
    motech_json_close(&file);
    if (status == MOTECH_OK) {
        *out = clips;
    } else {
        motech_clips_free(&clips);
    }
    return status;
}

int motech_clips_tracks(const void *document, size_t size, char *path, size_t cap) {
    if (document == nullptr || path == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechJsonFile file;
    const int status = motech_json_open(document, size, kClipsSchema, &file);
    if (status != MOTECH_OK) {
        return status;
    }
    const bool held =
        motech_json_text(&file.json, motech_json_member(&file.json, 0, "tracks"), path, cap);
    motech_json_close(&file);
    return held ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

void motech_clips_free(MoTechClips *clips) {
    free(clips->clips);
    free(clips->keys);
    *clips = (MoTechClips){0};
}

const MoTechClip *motech_clips_find(const MoTechClips *clips, const char *name) {
    for (size_t i = 0; i < clips->clip_count; i++) {
        if (strcmp(clips->clips[i].name, name) == 0) {
            return &clips->clips[i];
        }
    }
    return nullptr;
}

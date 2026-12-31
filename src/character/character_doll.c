/* The reader of motech.ragdoll/1. */
#include "motech/character_doll.h"

#include <string.h>

#include "motech/physics.h"
#include "record.h"

static const char kSchema[] = "motech.ragdoll/1";
static const char kBadBone[] = "bone %zu is malformed or names no joint";

/** The word of each anatomy. The first one is the bone that hangs on none. */
static const char *const WORDS[] = {
    [0] = "root",
    [MOTECH_ANATOMY_SPINE] = "spine",
    [MOTECH_ANATOMY_NECK] = "neck",
    [MOTECH_ANATOMY_CLAVICLE] = "clavicle",
    [MOTECH_ANATOMY_SHOULDER] = "shoulder",
    [MOTECH_ANATOMY_ELBOW] = "elbow",
    [MOTECH_ANATOMY_WRIST] = "wrist",
    [MOTECH_ANATOMY_HIP] = "hip",
    [MOTECH_ANATOMY_KNEE] = "knee",
    [MOTECH_ANATOMY_ANKLE] = "ankle",
    [MOTECH_ANATOMY_TAIL] = "tail",
};
static constexpr uint32_t WORD_COUNT = sizeof WORDS / sizeof WORDS[0];

/** A bone as the file has it, with names in place of the joint and the anatomy. */
typedef struct BoneRow {
    char bone[MOTECH_RIG_NAME_MAX];
    char anatomy[MOTECH_RIG_NAME_MAX];
    MoTechDollBone out;
} BoneRow;

/** The members of a bone. The anatomy stands last, so the name is known when it is wrong. */
enum : size_t { BONE_NAME, BONE_PARENT, BONE_MASS, BONE_STRENGTH, BONE_ANATOMY, BONE_MEMBERS };
static const MoTechRecordField BONE_FIELDS[] = {
    [BONE_NAME] = {.name = "bone",
                   .read = motech_record_text,
                   .at = offsetof(BoneRow, bone),
                   .cap = MOTECH_RIG_NAME_MAX},
    [BONE_PARENT] = {.name = "parent",
                     .read = motech_record_whole,
                     .at = offsetof(BoneRow, out.parent),
                     .range = {-1.0, MOTECH_RAGDOLL_MAX_JOINTS - 1.0}},
    [BONE_MASS] = {.name = "mass",
                   .read = motech_record_number,
                   .at = offsetof(BoneRow, out.mass),
                   .range = {0.001, 1.0e6}},
    [BONE_STRENGTH] = {.name = "strength",
                       .read = motech_record_number,
                       .at = offsetof(BoneRow, out.strength),
                       .range = {0.0, 1.0}},
    [BONE_ANATOMY] = {.name = "anatomy",
                      .read = motech_record_text,
                      .at = offsetof(BoneRow, anatomy),
                      .cap = MOTECH_RIG_NAME_MAX},
};
static const MoTechRecord BONE = {BONE_FIELDS, BONE_MEMBERS};

static const MoTechRecordField DOLL_FIELDS[] = {{.name = "schema"}, {.name = "joints"}};
static const MoTechRecord DOLL = {DOLL_FIELDS, 2};

/** Finds the joint that a bone names. No earlier bone may have it. */
static bool find_joint(const MoTechRig *rig, const MoTechDoll *doll, BoneRow *row,
                       MoTechPackFault *fault) {
    const int32_t joint = motech_rig_joint(rig, row->bone);
    if (joint < 0 && strlen(row->bone) >= MOTECH_RAGDOLL_BONE_BYTES) {
        return motech_pack_refuse(fault, "the bone name %s has %d bytes or more", row->bone,
                                  MOTECH_RAGDOLL_BONE_BYTES);
    }
    if (joint < 0) {
        return motech_pack_refuse(fault, kBadBone, doll->bone_count);
    }
    row->out.joint = (uint32_t)joint;
    for (size_t i = 0; i < doll->bone_count; i++) {
        if (doll->bones[i].joint == row->out.joint) {
            return motech_pack_refuse(fault, "bone %s stands twice", row->bone);
        }
    }
    return true;
}

/** Tells whether a bone hangs on an earlier one, or on none when it is the first. */
static bool hangs(const BoneRow *row, size_t index, MoTechPackFault *fault) {
    if (row->out.parent >= (int64_t)index) {
        return motech_pack_refuse(fault, "bone %s comes before its parent", row->bone);
    }
    if (index > 0 && row->out.parent < 0) {
        return motech_pack_refuse(fault, "the doll has two roots, %s is the second", row->bone);
    }
    return true;
}

/** Finds the anatomy that a bone names. The first bone alone is the root. */
static bool find_anatomy(BoneRow *row, bool first, MoTechPackFault *fault) {
    if (row->anatomy[0] == 0) {
        return motech_pack_refuse(fault, "bone %s has no anatomy", row->bone);
    }
    uint32_t word = 0;
    while (word < WORD_COUNT && strcmp(WORDS[word], row->anatomy) != 0) {
        word++;
    }
    row->out.anatomy = word;
    const bool known = word < WORD_COUNT && first == (word == 0);
    return known ||
           motech_pack_refuse(fault, "%s is no anatomy of bone %s", row->anatomy, row->bone);
}

/** Reads the next bone of the doll. */
static bool read_bone(const MoTechJson *json, uint32_t node, const MoTechRig *rig, MoTechDoll *doll,
                      MoTechPackFault *fault) {
    BoneRow row = {0};
    const size_t index = doll->bone_count;
    const size_t bad = motech_record_fill(json, node, &BONE, &row);
    if (bad < BONE_ANATOMY || !motech_record_holds(json, node, &BONE, 0)) {
        return motech_pack_refuse(fault, kBadBone, index);
    }
    if (!find_joint(rig, doll, &row, fault) || !hangs(&row, index, fault)) {
        return false;
    }
    if (!find_anatomy(&row, index == 0, fault)) {
        return false;
    }
    doll->bones[index] = row.out;
    doll->bone_count = index + 1;
    return true;
}

/** Reads every bone. */
static bool read_doll(const MoTechJson *json, const MoTechRig *rig, MoTechDoll *doll,
                      MoTechPackFault *fault) {
    const uint32_t list = motech_json_member(json, 0, "joints");
    const uint32_t count = motech_json_count(json, list);
    if (!motech_record_holds(json, 0, &DOLL, 0) || !motech_json_is(json, list, MOTECH_JSON_ARRAY)) {
        return motech_pack_refuse(fault, "not a %s document with its members and no other",
                                  kSchema);
    }
    if (count == 0 || count > MOTECH_RAGDOLL_MAX_JOINTS) {
        return motech_pack_refuse(fault, "needs 1 to %d bones", MOTECH_RAGDOLL_MAX_JOINTS);
    }
    bool sound = true;
    for (uint32_t i = 0; sound && i < count; i++) {
        sound = read_bone(json, motech_json_item(json, list, i), rig, doll, fault);
    }
    return sound;
}

int motech_doll_read(const void *bytes, size_t size, const MoTechRig *rig, MoTechDoll *out,
                     MoTechPackFault *fault) {
    if (bytes == nullptr || rig == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechJsonFile file;
    const int status = motech_json_open_told(bytes, size, kSchema, fault, &file);
    if (status != MOTECH_OK) {
        return status;
    }
    MoTechDoll doll = {0};
    const bool sound = read_doll(&file.json, rig, &doll, fault);
    motech_json_close(&file);
    if (!sound) {
        return MOTECH_ERR_FORMAT;
    }
    *out = doll;
    return MOTECH_OK;
}

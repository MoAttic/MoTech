/* The reader of motech.ragdoll/1. */
#include "motech/character_doll.h"

#include <string.h>

#include "json_place.h"
#include "motech/physics.h"

static const char kSchema[] = "motech.ragdoll/1";
static const char kBone[] = "bone";
static const char kBadBone[] = "bone %zu is malformed or names no joint";
static constexpr double MASS_LEAST = 0.001;
static constexpr double MASS_MOST = 1.0e6;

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
static constexpr size_t WORD_COUNT = sizeof WORDS / sizeof WORDS[0];

/** Reads the anatomy of a bone. Only the first bone is a root. */
static bool read_anatomy(const MoTechJson *json, uint32_t entry, bool first, uint32_t *out,
                         MoTechPackFault *fault) {
    char word[MOTECH_RIG_NAME_MAX] = "", bone[MOTECH_RIG_NAME_MAX] = "";
    (void)motech_json_text(json, motech_json_member(json, entry, kBone), bone, sizeof bone);
    if (!motech_json_text(json, motech_json_member(json, entry, "anatomy"), word, sizeof word)) {
        return motech_pack_refuse(fault, "bone %s has no anatomy", bone);
    }
    for (uint32_t i = 0; i < WORD_COUNT; i++) {
        if (strcmp(WORDS[i], word) == 0 && first == (i == 0)) {
            *out = i;
            return true;
        }
    }
    return motech_pack_refuse(fault, "%s is no anatomy of bone %s", word, bone);
}

/** Finds the joint that a bone names. No earlier bone may have it. */
static bool read_joint(const MoTechJson *json, uint32_t entry, const MoTechRig *rig,
                       const MoTechDoll *doll, uint32_t *out) {
    char name[MOTECH_RIG_NAME_MAX];
    if (!motech_json_text(json, motech_json_member(json, entry, kBone), name, sizeof name)) {
        return false;
    }
    const int32_t joint = motech_rig_joint(rig, name);
    for (size_t i = 0; i < doll->bone_count; i++) {
        if (doll->bones[i].joint == (uint32_t)joint) {
            return false;
        }
    }
    *out = (uint32_t)joint;
    return joint >= 0;
}

/** Tells why a bone names no joint of its own. */
static bool refuse_name(const MoTechJson *json, uint32_t entry, const MoTechRig *rig, size_t index,
                        MoTechPackFault *fault) {
    char name[MOTECH_RIG_NAME_MAX] = "";
    (void)motech_json_text(json, motech_json_member(json, entry, kBone), name, sizeof name);
    if (strlen(name) >= MOTECH_RAGDOLL_BONE_BYTES) {
        return motech_pack_refuse(fault, "the bone name %s has %d bytes or more", name,
                                  MOTECH_RAGDOLL_BONE_BYTES);
    }
    if (motech_rig_joint(rig, name) >= 0) {
        return motech_pack_refuse(fault, "bone %s stands twice", name);
    }
    return motech_pack_refuse(fault, kBadBone, index);
}

/** Reads the bone above a bone. Every one but the first hangs on an earlier one. */
static bool read_parent(const MoTechJson *json, uint32_t entry, size_t index, int32_t *out,
                        MoTechPackFault *fault) {
    const MoTechJsonRange any = {-1.0, (double)MOTECH_RAGDOLL_MAX_JOINTS - 1.0};
    char name[MOTECH_RIG_NAME_MAX] = "";
    int64_t parent = 0;
    (void)motech_json_text(json, motech_json_member(json, entry, kBone), name, sizeof name);
    if (!motech_json_whole_in(json, motech_json_member(json, entry, "parent"), any, &parent)) {
        return motech_pack_refuse(fault, kBadBone, index);
    }
    if (parent >= (int64_t)index) {
        return motech_pack_refuse(fault, "bone %s comes before its parent", name);
    }
    if (index > 0 && parent < 0) {
        return motech_pack_refuse(fault, "the doll has two roots, %s is the second", name);
    }
    *out = (int32_t)parent;
    return true;
}

/** Reads one bone, which hangs on an earlier one unless it is the first. */
static bool read_bone(const MoTechJson *json, uint32_t entry, const MoTechRig *rig,
                      MoTechDoll *doll, MoTechPackFault *fault) {
    static const char *const names[] = {kBone, "parent", "anatomy", "mass", "strength"};
    static const MoTechJsonMembers members = {names, 5, 5};
    const size_t index = doll->bone_count;
    MoTechDollBone bone = {0};
    const bool weighed =
        motech_json_has_only(json, entry, &members) &&
        motech_json_number_in(json, motech_json_member(json, entry, "mass"),
                              (MoTechJsonRange){MASS_LEAST, MASS_MOST}, &bone.mass) &&
        motech_json_number_in(json, motech_json_member(json, entry, "strength"),
                              (MoTechJsonRange){0.0, 1.0}, &bone.strength);
    if (!weighed) {
        return motech_pack_refuse(fault, kBadBone, index);
    }
    if (!read_joint(json, entry, rig, doll, &bone.joint)) {
        return refuse_name(json, entry, rig, index, fault);
    }
    if (!read_parent(json, entry, index, &bone.parent, fault) ||
        !read_anatomy(json, entry, index == 0, &bone.anatomy, fault)) {
        return false;
    }
    doll->bones[doll->bone_count++] = bone;
    return true;
}

/** Reads every bone. */
static bool read_bones(const MoTechJson *json, const MoTechRig *rig, MoTechDoll *doll,
                       MoTechPackFault *fault) {
    static const char *const names[] = {"schema", "joints"};
    static const MoTechJsonMembers members = {names, 2, 2};
    const uint32_t list = motech_json_member(json, 0, "joints");
    const uint32_t count = motech_json_count(json, list);
    const bool listed =
        motech_json_has_only(json, 0, &members) && motech_json_is(json, list, MOTECH_JSON_ARRAY);
    if (!listed) {
        return motech_pack_refuse(fault, "not a %s document with its members and no other",
                                  kSchema);
    }
    if (count == 0 || count > MOTECH_RAGDOLL_MAX_JOINTS) {
        return motech_pack_refuse(fault, "needs 1 to %d bones", MOTECH_RAGDOLL_MAX_JOINTS);
    }
    for (uint32_t i = 0; i < count; i++) {
        if (!read_bone(json, motech_json_item(json, list, i), rig, doll, fault)) {
            return false;
        }
    }
    return true;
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
    const bool sound = read_bones(&file.json, rig, &doll, fault);
    motech_json_close(&file);
    if (!sound) {
        return MOTECH_ERR_FORMAT;
    }
    *out = doll;
    return MOTECH_OK;
}

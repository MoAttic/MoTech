/* The reader of motech.ragdoll/1. */
#include "motech/character_doll.h"

#include <string.h>

#include "json_place.h"

static const char kSchema[] = "motech.ragdoll/1";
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
static bool read_anatomy(const MoTechJson *json, uint32_t entry, bool first, uint32_t *out) {
    char word[MOTECH_RIG_NAME_MAX];
    if (!motech_json_text(json, motech_json_member(json, entry, "anatomy"), word, sizeof word)) {
        return false;
    }
    for (uint32_t i = 0; i < WORD_COUNT; i++) {
        if (strcmp(WORDS[i], word) == 0) {
            *out = i;
            return first == (i == 0);
        }
    }
    return false;
}

/** Finds the joint that a bone names. No earlier bone may have it. */
static bool read_joint(const MoTechJson *json, uint32_t entry, const MoTechRig *rig,
                       const MoTechDoll *doll, uint32_t *out) {
    char name[MOTECH_RIG_NAME_MAX];
    if (!motech_json_text(json, motech_json_member(json, entry, "bone"), name, sizeof name)) {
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

/** Reads one bone, which hangs on an earlier one unless it is the first. */
static bool read_bone(const MoTechJson *json, uint32_t entry, const MoTechRig *rig,
                      MoTechDoll *doll) {
    static const char *const names[] = {"bone", "parent", "anatomy", "mass", "strength"};
    static const MoTechJsonMembers members = {names, 5, 5};
    const bool first = doll->bone_count == 0;
    const MoTechJsonRange above = {first ? -1.0 : 0.0, (double)doll->bone_count - 1.0};
    MoTechDollBone bone = {0};
    int64_t parent = 0;
    if (!motech_json_has_only(json, entry, &members) ||
        !motech_json_whole_in(json, motech_json_member(json, entry, "parent"), above, &parent)) {
        return false;
    }
    bone.parent = (int32_t)parent;
    const bool weighed =
        motech_json_number_in(json, motech_json_member(json, entry, "mass"),
                              (MoTechJsonRange){MASS_LEAST, MASS_MOST}, &bone.mass) &&
        motech_json_number_in(json, motech_json_member(json, entry, "strength"),
                              (MoTechJsonRange){0.0, 1.0}, &bone.strength);
    if (!weighed || !read_joint(json, entry, rig, doll, &bone.joint)) {
        return false;
    }
    doll->bones[doll->bone_count++] = bone;
    return read_anatomy(json, entry, first, &doll->bones[doll->bone_count - 1].anatomy);
}

/** Reads every bone. */
static bool read_bones(const MoTechJson *json, const MoTechRig *rig, MoTechDoll *doll) {
    static const char *const names[] = {"schema", "joints"};
    static const MoTechJsonMembers members = {names, 2, 2};
    const uint32_t list = motech_json_member(json, 0, "joints");
    const uint32_t count = motech_json_count(json, list);
    const bool listed =
        motech_json_has_only(json, 0, &members) && motech_json_is(json, list, MOTECH_JSON_ARRAY);
    if (!listed || count > MOTECH_RAGDOLL_MAX_JOINTS) {
        return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        if (!read_bone(json, motech_json_item(json, list, i), rig, doll)) {
            return false;
        }
    }
    return count > 0;
}

int motech_doll_read(const void *bytes, size_t size, const MoTechRig *rig, MoTechDoll *out) {
    if (bytes == nullptr || rig == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechJsonFile file;
    const int status = motech_json_open(bytes, size, kSchema, &file);
    if (status != MOTECH_OK) {
        return status;
    }
    MoTechDoll doll = {0};
    const bool sound = read_bones(&file.json, rig, &doll);
    motech_json_close(&file);
    if (!sound) {
        return MOTECH_ERR_FORMAT;
    }
    *out = doll;
    return MOTECH_OK;
}

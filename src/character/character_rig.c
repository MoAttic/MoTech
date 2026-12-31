/* The reader of motech.rig/1. */
#include "motech/character_rig.h"

#include <stdlib.h>
#include <string.h>

#include "record.h"

static const char kSchema[] = "motech.rig/1";
static const char kName[] = "name";
static const char kJoints[] = "joints";
static const char kSockets[] = "sockets";
static const char kMasks[] = "masks";
static const char kPosition[] = "position";
static const char kRotation[] = "rotation";
static const char kTwice[] = "%s stands twice";
/* A place lies at most this far from its joint, in metres. */
static constexpr MoTechJsonRange PLACE = {-1.0e6, 1.0e6};

/** The members of a joint. Those of its place stand last, so its name is known when one is wrong.
 */
enum : size_t { JOINT_NAME, JOINT_PARENT, JOINT_POSITION, JOINT_ROTATION, JOINT_MEMBERS };
static const MoTechRecordField JOINT_FIELDS[] = {
    [JOINT_NAME] = {.name = kName,
                    .read = motech_record_text,
                    .at = offsetof(MoTechRigJoint, name),
                    .cap = MOTECH_RIG_NAME_MAX},
    [JOINT_PARENT] = {.name = "parent",
                      .read = motech_record_whole,
                      .at = offsetof(MoTechRigJoint, parent),
                      .range = {-1.0, MOTECH_RIG_JOINTS_MAX - 1.0}},
    [JOINT_POSITION] = {.name = kPosition,
                        .read = motech_record_position,
                        .at = offsetof(MoTechRigJoint, position),
                        .range = PLACE},
    [JOINT_ROTATION] = {.name = kRotation,
                        .read = motech_record_rotation,
                        .at = offsetof(MoTechRigJoint, rotation)},
};
static const MoTechRecord JOINT = {JOINT_FIELDS, JOINT_MEMBERS};

/** A socket as the file has it, with the name of its joint. */
typedef struct SocketRow {
    char joint[MOTECH_RIG_NAME_MAX];
    MoTechRigSocket out;
} SocketRow;
static const MoTechRecordField SOCKET_FIELDS[] = {
    {.name = kName},
    {.name = "joint",
     .read = motech_record_text,
     .at = offsetof(SocketRow, joint),
     .cap = MOTECH_RIG_NAME_MAX},
    {.name = kPosition,
     .read = motech_record_position,
     .at = offsetof(SocketRow, out.position),
     .range = PLACE},
    {.name = kRotation, .read = motech_record_rotation, .at = offsetof(SocketRow, out.rotation)},
};
static const MoTechRecord SOCKET = {SOCKET_FIELDS, 4};

static const MoTechRecordField MASK_FIELDS[] = {{.name = kName}, {.name = kJoints}};
static const MoTechRecord MASK = {MASK_FIELDS, 2};

static const MoTechRecordField RIG_FIELDS[] = {
    {.name = "schema"}, {.name = kJoints}, {.name = kSockets}, {.name = kMasks}};
static const MoTechRecord RIG = {RIG_FIELDS, 4};

/** A document, the rig that is made from it and who hears of a fault. */
typedef struct Reader {
    const MoTechJson *json;
    MoTechRig *rig;
    MoTechPackFault *fault;
} Reader;

/** Reads the next joint, which stands after its parent and has a name of its own. */
static bool read_joint(const Reader *r, uint32_t node) {
    MoTechRig *rig = r->rig;
    MoTechRigJoint joint = {0};
    const size_t index = rig->joint_count;
    const size_t bad = motech_record_fill(r->json, node, &JOINT, &joint);
    if (bad < JOINT_POSITION || !motech_record_holds(r->json, node, &JOINT, 0)) {
        return motech_pack_refuse(r->fault, "joint %zu is malformed", index);
    }
    if (motech_rig_joint(rig, joint.name) >= 0) {
        return motech_pack_refuse(r->fault, kTwice, joint.name);
    }
    if (joint.parent >= (int64_t)index) {
        return motech_pack_refuse(r->fault, "joint %s comes before its parent", joint.name);
    }
    if (bad < JOINT_MEMBERS) {
        return motech_pack_refuse(r->fault, "joint %s has no place or no turn of unit length",
                                  joint.name);
    }
    rig->joint_count = index + 1;
    rig->joints[index] = joint;
    return true;
}

/** Reads every joint into room that the rig then owns. */
static int read_joints(const Reader *r) {
    const uint32_t list = motech_json_member(r->json, 0, kJoints);
    const uint32_t count = motech_json_count(r->json, list);
    const bool counted = count > 0 && count <= MOTECH_RIG_JOINTS_MAX;
    if (!counted || !motech_json_is(r->json, list, MOTECH_JSON_ARRAY)) {
        (void)motech_pack_refuse(r->fault, "needs 1 to %zu joints", MOTECH_RIG_JOINTS_MAX);
        return MOTECH_ERR_FORMAT;
    }
    r->rig->joints = calloc(count, sizeof *r->rig->joints);
    if (r->rig->joints == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    bool sound = true;
    for (uint32_t i = 0; sound && i < count; i++) {
        sound = read_joint(r, motech_json_item(r->json, list, i));
    }
    return sound ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/* ---- the names that the game asks for ---- */

/** The names of one kind that the game asks for and the reader of what stands under one. */
typedef struct Asked {
    const char *kind;
    const char *list; /* the member of the document that holds them */
    const char *const *names;
    size_t count;
    bool (*read)(const Reader *r, uint32_t node, const char *name, size_t place);
} Asked;
/* The names that were read are the bits of one word. */
static constexpr size_t ASKED_MOST = 32;
static_assert(MOTECH_RIG_SOCKETS_MAX <= ASKED_MOST && MOTECH_RIG_MASKS_MAX <= ASKED_MOST);

/** Finds a name in a list, or gives the count of the list. */
static size_t place_of(const char *name, const char *const *names, size_t count) {
    size_t place = 0;
    while (place < count && strcmp(name, names[place]) != 0) {
        place++;
    }
    return place;
}

/** Reads a socket into its place in the rig. */
static bool read_socket(const Reader *r, uint32_t node, const char *name, size_t place) {
    SocketRow row = {0};
    const bool whole = motech_record_read(r->json, node, &SOCKET, &row);
    const int32_t joint = motech_rig_joint(r->rig, row.joint);
    if (!whole || joint < 0) {
        return motech_pack_refuse(r->fault, "socket %s names no joint or its place is malformed",
                                  name);
    }
    row.out.joint = (uint32_t)joint;
    r->rig->sockets[place] = row.out;
    return true;
}

/** Sets the bit of a mask on each of its joints. */
static bool read_mask(const Reader *r, uint32_t node, const char *name, size_t place) {
    const uint32_t list = motech_json_member(r->json, node, kJoints);
    if (!motech_record_holds(r->json, node, &MASK, 0) ||
        !motech_json_is(r->json, list, MOTECH_JSON_ARRAY)) {
        return motech_pack_refuse(r->fault, "mask %s is malformed", name);
    }
    for (uint32_t i = 0; i < motech_json_count(r->json, list); i++) {
        char held[MOTECH_RIG_NAME_MAX];
        const bool named =
            motech_json_text(r->json, motech_json_item(r->json, list, i), held, sizeof held);
        const int32_t joint = named ? motech_rig_joint(r->rig, held) : -1;
        if (joint < 0) {
            return motech_pack_refuse(r->fault, "mask %s names no joint at %u", name, (unsigned)i);
        }
        r->rig->joints[joint].masks |= UINT32_C(1) << place;
    }
    return true;
}

/** Reads one entry, whose name the game asks for and no entry before it has. */
static bool read_entry(const Reader *r, uint32_t node, const Asked *asked, uint32_t *held) {
    char name[MOTECH_RIG_NAME_MAX];
    if (!motech_json_text(r->json, motech_json_member(r->json, node, kName), name, sizeof name)) {
        return motech_pack_refuse(r->fault, "a %s is malformed", asked->kind);
    }
    const size_t place = place_of(name, asked->names, asked->count);
    if (place == asked->count) {
        return motech_pack_refuse(r->fault, "%s %s is none the game asks for", asked->kind, name);
    }
    const uint32_t bit = UINT32_C(1) << place;
    if ((*held & bit) != 0) {
        return motech_pack_refuse(r->fault, kTwice, name);
    }
    *held |= bit;
    return asked->read(r, node, name, place);
}

/** Reads a list that holds every asked name and no other. */
static bool read_asked(const Reader *r, const Asked *asked) {
    const uint32_t list = motech_json_member(r->json, 0, asked->list);
    if (!motech_json_is(r->json, list, MOTECH_JSON_ARRAY)) {
        return motech_pack_refuse(r->fault, "%s is no list", asked->list);
    }
    uint32_t held = 0;
    for (uint32_t i = 0; i < motech_json_count(r->json, list); i++) {
        if (!read_entry(r, motech_json_item(r->json, list, i), asked, &held)) {
            return false;
        }
    }
    for (size_t i = 0; i < asked->count; i++) {
        if ((held & UINT32_C(1) << i) == 0) {
            return motech_pack_refuse(r->fault, "%s %s is missing", asked->kind, asked->names[i]);
        }
    }
    return true;
}

/** Tells whether each asked name of one kind fits a rig and stands once. */
static bool names_valid(const char *const *names, size_t count, size_t most) {
    const bool given = count == 0 || names != nullptr;
    bool sound = given && count <= most;
    for (size_t i = 0; sound && i < count; i++) {
        const char *name = names[i];
        const bool sized =
            name != nullptr && name[0] != 0 && memchr(name, 0, MOTECH_RIG_NAME_MAX) != nullptr;
        sound = sized && place_of(name, names, i) == i;
    }
    return sound;
}

/* ---- the rig ---- */

/** Reads the joints and then what hangs on them. */
static int read_rig(const Reader *r, const MoTechRigNames *names) {
    if (!motech_record_holds(r->json, 0, &RIG, 0)) {
        (void)motech_pack_refuse(r->fault, "not a %s document with its members and no other",
                                 kSchema);
        return MOTECH_ERR_FORMAT;
    }
    const int status = read_joints(r);
    if (status != MOTECH_OK) {
        return status;
    }
    const Asked sockets = {"socket", kSockets, names->sockets, names->socket_count, read_socket};
    const Asked masks = {"mask", kMasks, names->masks, names->mask_count, read_mask};
    r->rig->socket_count = names->socket_count;
    return read_asked(r, &sockets) && read_asked(r, &masks) ? MOTECH_OK : MOTECH_ERR_FORMAT;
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
    int status = motech_json_open_told(bytes, size, kSchema, fault, &file);
    if (status != MOTECH_OK) {
        return status;
    }
    MoTechRig rig = {0};
    status = read_rig(&(Reader){&file.json, &rig, fault}, names);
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

#ifndef MOTECH_CHARACTER_RIG_H
#define MOTECH_CHARACTER_RIG_H

#include <stddef.h>
#include <stdint.h>

#include "motech/pack_fault.h"
#include "motech/safety.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module The bones and the moves of a pack character, read from motech.rig/1 and motech.clips/1.
 * Places are in metres, right handed with y up, facing +z with the left hand at +x, as the files
 * have them. A game that has another space turns them itself.
 */

/* The most joints of a rig and clips of a character. */
constexpr size_t MOTECH_RIG_JOINTS_MAX = 256;
constexpr size_t MOTECH_CLIPS_MAX = 1024;
/* The bytes of a joint or a clip name and of a path, the NUL included. */
constexpr size_t MOTECH_RIG_NAME_MAX = 65;
constexpr size_t MOTECH_RIG_PATH_MAX = 160;
/* The floats of a key: the place x, y, z and the turn x, y, z, w. */
constexpr size_t MOTECH_CLIP_KEY_FLOATS = 7;

/**
 * The places on a body that a game asks for.
 * @behavior Names the tags of the format. Every rig has all of them.
 * @invariant The order is that of the names in the format.
 */
typedef enum MoTechRigTagId {
    MOTECH_TAG_WEAPON = 0, /* the right palm, +z along the barrel and +y up */
    MOTECH_TAG_MUZZLE,
    MOTECH_TAG_HEAD,
    MOTECH_TAG_CHEST,
    MOTECH_TAG_FLAG,
    MOTECH_TAG_COUNT
} MoTechRigTagId;

/**
 * One joint as the character stands straight.
 * @behavior Holds the place and the turn of the joint in the space of its parent.
 * @invariant parent is -1 for a root and else below the index of the joint. rotation is a
 * quaternion x, y, z, w of unit length. half_upper is true for a joint of the upper body.
 */
typedef struct MoTechRigJoint {
    char name[MOTECH_RIG_NAME_MAX];
    int32_t parent;
    MoTechVec3 position;
    MoTechQuat rotation;
    bool half_upper;
} MoTechRigJoint;

/**
 * One place on the body that a game asks for.
 * @behavior Holds its place and its turn in the space of its joint.
 * @invariant joint is an index into the joints of the rig.
 */
typedef struct MoTechRigTag {
    uint32_t joint;
    MoTechVec3 position;
    MoTechQuat rotation;
} MoTechRigTag;

/**
 * The bones of a character.
 * @behavior Holds the joints, parents first, and the tags.
 * @invariant No two joints share a name. motech_rig_free releases the joints.
 */
typedef struct MoTechRig {
    MoTechRigJoint *joints MOTECH_COUNTED_BY(joint_count);
    size_t joint_count;
    MoTechRigTag tags[MOTECH_TAG_COUNT];
} MoTechRig;

/**
 * Reads a rig.
 * @behavior Fills the rig from the bytes of a motech.rig/1 document.
 * @invariant Returns MOTECH_ERR_FORMAT for a document that breaks a rule of the format,
 * MOTECH_ERR_VERSION for one of another schema, MOTECH_ERR_NOMEM without memory and
 * MOTECH_ERR_INVALID for a null argument. A refused call leaves the rig as it was.
 */
[[nodiscard]] int motech_rig_read(const void *bytes, size_t size, MoTechRig *out,
                                  MoTechPackFault *fault);

/**
 * Releases a rig.
 * @behavior Frees the joints and empties the rig.
 * @invariant An empty rig is accepted.
 */
void motech_rig_free(MoTechRig *rig);

/**
 * Finds a joint.
 * @behavior Returns the index of the joint with the name.
 * @invariant Returns -1 for a name that no joint has.
 */
int32_t motech_rig_joint(const MoTechRig *rig, const char *name);

/**
 * One move of a character.
 * @behavior Says how long it is and where its keys are.
 * @invariant frames is at least 1 and rate, in frames a second, is from 1 to 240. A key of joint j
 * in frame f stands at keys + (f * joint_count + j) * MOTECH_CLIP_KEY_FLOATS.
 */
typedef struct MoTechClip {
    char name[MOTECH_RIG_NAME_MAX];
    uint32_t frames;
    float rate;
    bool loop;
    const float *keys;
} MoTechClip;

/**
 * The moves of a character.
 * @behavior Holds every clip of the file, those with a number for a name too.
 * @invariant No two clips share a name. Every turn has unit length. motech_clips_free releases the
 * clips and the keys.
 */
typedef struct MoTechClips {
    MoTechClip *clips MOTECH_COUNTED_BY(clip_count);
    size_t clip_count;
    size_t joint_count;
    float *keys;
} MoTechClips;

/**
 * The two files that clips are read from.
 * @behavior Holds the document and the track file that it names.
 * @invariant Both belong to the caller, who may free them after the read.
 */
typedef struct MoTechClipFiles {
    const void *document MOTECH_SIZED_BY(document_size);
    size_t document_size;
    const void *tracks MOTECH_SIZED_BY(tracks_size);
    size_t tracks_size;
} MoTechClipFiles;

/**
 * Finds the track file of a clip document.
 * @behavior Writes the pack path that the member tracks names.
 * @invariant Returns the statuses of motech_rig_read. A cap that is too small gives
 * MOTECH_ERR_FORMAT.
 */
[[nodiscard]] int motech_clips_tracks(const void *document, size_t size, char *path, size_t cap);

/**
 * Reads the moves of a rig.
 * @behavior Fills the clips from motech.clips/1 and its MTCL version 1 track file.
 * @invariant Returns the statuses of motech_rig_read, and MOTECH_ERR_FORMAT for another number of
 * joints than the rig has. A refused call leaves the clips as they were.
 */
[[nodiscard]] int motech_clips_read(const MoTechClipFiles *files, const MoTechRig *rig,
                                    MoTechClips *out, MoTechPackFault *fault);

/**
 * Releases the moves.
 * @behavior Frees the clips and the keys and empties the struct.
 * @invariant An empty struct is accepted.
 */
void motech_clips_free(MoTechClips *clips);

/**
 * Finds a move.
 * @behavior Returns the clip with the name.
 * @invariant Returns nullptr for a name that no clip has.
 */
MOTECH_NULLABLE(const MoTechClip *)
motech_clips_find(const MoTechClips *clips, const char *name);

#endif

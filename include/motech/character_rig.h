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
/* The most sockets and joint masks that a game asks for. A mask is one bit of a joint. */
constexpr size_t MOTECH_RIG_SOCKETS_MAX = 32;
constexpr size_t MOTECH_RIG_MASKS_MAX = 32;
/* The bytes of a joint, socket, mask or clip name and of a path, the NUL included. */
constexpr size_t MOTECH_RIG_NAME_MAX = 65;
constexpr size_t MOTECH_RIG_PATH_MAX = 160;
/* The floats of a key: the place x, y, z and the turn x, y, z, w. */
constexpr size_t MOTECH_CLIP_KEY_FLOATS = 7;

/**
 * One joint as the character stands straight.
 * @behavior Holds the place and the turn of the joint in the space of its parent.
 * @invariant parent is -1 for a root and else below the index of the joint. rotation is a
 * quaternion x, y, z, w of unit length. Bit i of masks is set for a joint of the mask
 * names->masks[i].
 */
typedef struct MoTechRigJoint {
    char name[MOTECH_RIG_NAME_MAX];
    int32_t parent;
    MoTechVec3 position;
    MoTechQuat rotation;
    uint32_t masks;
} MoTechRigJoint;

/**
 * One place on the rig that a game asks for.
 * @behavior Holds its place and its turn in the space of its joint.
 * @invariant joint is an index into the joints of the rig.
 */
typedef struct MoTechRigSocket {
    uint32_t joint;
    MoTechVec3 position;
    MoTechQuat rotation;
} MoTechRigSocket;

/**
 * The names a game asks a rig for.
 * @behavior Names the sockets and the joint masks that the rig must have and no other.
 * @invariant socket_count is at most MOTECH_RIG_SOCKETS_MAX and mask_count at most
 * MOTECH_RIG_MASKS_MAX. Each name has 1 to MOTECH_RIG_NAME_MAX - 1 bytes and stands once in its
 * list. A game that asks for none of a kind has a count of 0.
 */
typedef struct MoTechRigNames {
    const char *const *sockets MOTECH_COUNTED_BY(socket_count);
    size_t socket_count;
    const char *const *masks MOTECH_COUNTED_BY(mask_count);
    size_t mask_count;
} MoTechRigNames;

/**
 * The bones of a character.
 * @behavior Holds the joints, parents first, and the sockets in the order of the asked names.
 * @invariant No two joints share a name. sockets[i] is the socket of names->sockets[i].
 * motech_rig_free releases the joints.
 */
typedef struct MoTechRig {
    MoTechRigJoint *joints MOTECH_COUNTED_BY(joint_count);
    size_t joint_count;
    MoTechRigSocket sockets[MOTECH_RIG_SOCKETS_MAX];
    size_t socket_count;
} MoTechRig;

/**
 * Reads a rig.
 * @behavior Fills the rig from the bytes of a motech.rig/1 document with the sockets and the
 * masks that the game names.
 * @invariant Returns MOTECH_ERR_FORMAT for a document that breaks a rule of the format, such as
 * one that lacks an asked name or has one the game did not ask for, MOTECH_ERR_VERSION for one of
 * another schema, MOTECH_ERR_NOMEM without memory and MOTECH_ERR_INVALID for a null argument or
 * names that break their rule. A refused call leaves the rig as it was. fault may be null.
 */
[[nodiscard]] int motech_rig_read(const void *bytes, size_t size, const MoTechRigNames *names,
                                  MoTechRig *out, MoTechPackFault *fault);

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

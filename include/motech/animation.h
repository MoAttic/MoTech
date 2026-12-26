#ifndef MOTECH_ANIMATION_H
#define MOTECH_ANIMATION_H

#include <stddef.h>
#include <stdint.h>

#include "motech/plugin.h"
#include "motech/safety.h"
#include "motech/state.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module The Animation plugin contract: skeletons, clips, layered blending, model matrices and
 * inverse kinematics over plain pose arrays. A game samples at the time of a tick for the match and
 * at the time of the picture for the eye. A pose array MUST hold one entry for each joint of its
 * skeleton. The cursors and the pose of a match are a part of its tick state.
 */

typedef uint32_t MoTechSkeletonId; /* 0 is invalid */
typedef uint32_t MoTechClipId;     /* 0 is invalid */

#define MOTECH_SKELETON_MAX_JOINTS 256
#define MOTECH_BLEND_MAX_LAYERS 16
#define MOTECH_MATRIX_FLOATS 16

/**
 * The place of a joint in the space of its parent.
 * @behavior Holds a position, a rotation and a scale for each axis.
 * @invariant The rotation has unit length.
 */
typedef struct MoTechTransform {
    MoTechVec3 position;
    MoTechQuat rotation;
    MoTechVec3 scale;
} MoTechTransform;

/**
 * One joint of a skeleton.
 * @behavior Names the joint, its parent and its place at rest.
 * @invariant The parent is a lower joint index, or -1 for a root.
 */
typedef struct MoTechSkeletonJoint {
    const char *name;
    int32_t parent;
    MoTechTransform rest;
} MoTechSkeletonJoint;

/**
 * Describes a skeleton to create.
 * @behavior Holds the joints and their count.
 * @invariant The plugin copies the joints. Every pose array of the contract uses this joint order.
 */
typedef struct MoTechSkeletonDesc {
    const MoTechSkeletonJoint *joints MOTECH_COUNTED_BY(joint_count);
    size_t joint_count;
} MoTechSkeletonDesc;

/**
 * A key of a position or a scale.
 * @behavior Holds a value at a time in seconds from the start of the clip.
 * @invariant The times of one track rise and stay within the clip.
 */
typedef struct MoTechVec3Key {
    float seconds;
    MoTechVec3 value;
} MoTechVec3Key;

/**
 * A key of a rotation.
 * @behavior Holds a unit rotation at a time in seconds from the start of the clip.
 * @invariant The times of one track rise and stay within the clip.
 */
typedef struct MoTechQuatKey {
    float seconds;
    MoTechQuat value;
} MoTechQuatKey;

/**
 * The keys of one joint.
 * @behavior Holds the position, rotation and scale keys. A list without keys keeps the rest value.
 * @invariant A null list has a count of 0.
 */
typedef struct MoTechClipTrack {
    const MoTechVec3Key *positions MOTECH_COUNTED_BY(position_count);
    const MoTechQuatKey *rotations MOTECH_COUNTED_BY(rotation_count);
    const MoTechVec3Key *scales MOTECH_COUNTED_BY(scale_count);
    uint32_t position_count;
    uint32_t rotation_count;
    uint32_t scale_count;
} MoTechClipTrack;

/**
 * Describes a clip to create.
 * @behavior Holds the skeleton, the length in seconds and one track for each joint.
 * @invariant The length is above 0. The plugin copies the keys.
 */
typedef struct MoTechClipDesc {
    MoTechSkeletonId skeleton;
    float seconds;
    const MoTechClipTrack *tracks MOTECH_COUNTED_BY(track_count);
    size_t track_count;
} MoTechClipDesc;

/**
 * One layer of a blend.
 * @behavior Gives a pose, its weight and an optional weight for each joint. An additive layer adds
 * its difference from the rest pose on top of the blended layers.
 * @invariant Weights are finite and not below 0.
 */
typedef struct MoTechBlendLayer {
    const MoTechTransform *pose;
    MOTECH_NULLABLE(const float *) joint_weights; /* nullptr gives every joint a weight of 1 */
    float weight;
    uint32_t additive; /* 0 or 1 */
} MoTechBlendLayer;

/**
 * Bends two bones so that the end joint reaches a target.
 * @behavior Names the start, middle and end joint, the target and the pole in model space, and the
 * weight. The axis is the one that the middle joint bends around in its own space.
 * @invariant Start is an ancestor of middle and middle one of end. The axis has unit length. A
 * positive turn around it opens the angle between the bones. soften is above 0 and at most 1.
 */
typedef struct MoTechTwoBoneIk {
    uint32_t start;
    uint32_t middle;
    uint32_t end;
    MoTechVec3 target;
    MoTechVec3 pole;
    MoTechVec3 middle_axis;
    float soften;
    float weight; /* 0 to 1 */
} MoTechTwoBoneIk;

/**
 * Turns one joint so that an axis of it points at a target.
 * @behavior Names the joint, and the target and the pole in model space. The forward axis, the up
 * axis and the start point of the aim are in the space of the joint.
 * @invariant forward and up have unit length.
 */
typedef struct MoTechAimIk {
    uint32_t joint;
    MoTechVec3 target;
    MoTechVec3 pole;
    MoTechVec3 forward;
    MoTechVec3 up;
    MoTechVec3 offset;
    float weight; /* 0 to 1 */
} MoTechAimIk;

/**
 * What a plugin offers.
 * @behavior `EQUAL_BITS` gives equal bits on every processor for sample, blend and model_matrices,
 * so a pose can start a ragdoll of the saved match. `IK` adds the two solvers.
 * @invariant The slots of a missing IK bit are nullptr. The solvers never promise equal bits.
 */
typedef enum MoTechAnimationCaps : uint32_t {
    MOTECH_ANIMATION_CAP_EQUAL_BITS = 1,
    MOTECH_ANIMATION_CAP_IK = 2
} MoTechAnimationCaps;

/**
 * The Animation plugin table.
 * @behavior sample writes the local pose of a clip at a time from 0 to its length. blend writes the
 * weighted mix of layers over the rest pose. model_matrices writes one column major 4x4 matrix for
 * each joint. two_bone_ik and aim_ik correct a local pose in place and return 1 when the target was
 * reached. They return 0 when it was out of reach or the weight is below 1.
 * @invariant Every pose array holds joint_count entries, and a wrong count returns
 * MOTECH_ERR_INVALID. An unknown id returns MOTECH_ERR_NOT_FOUND. A failed call writes nothing.
 * The result never depends on earlier calls. A skeleton with clips refuses its destruction with
 * MOTECH_ERR_READONLY.
 */
typedef struct MoTechAnimationApi {
    MoTechTableHeader table;
    void *self;
    uint32_t capabilities; /* MoTechAnimationCaps bits */
    uint32_t reserved;
    int (*skeleton_create)(void *self, const MoTechSkeletonDesc *desc, MoTechSkeletonId *out);
    int (*skeleton_destroy)(void *self, MoTechSkeletonId skeleton);
    int (*clip_create)(void *self, const MoTechClipDesc *desc, MoTechClipId *out);
    int (*clip_destroy)(void *self, MoTechClipId clip);
    int (*sample)(void *self, MoTechClipId clip, float seconds, MoTechTransform *pose,
                  size_t joint_count);
    int (*blend)(void *self, MoTechSkeletonId skeleton, const MoTechBlendLayer *layers,
                 size_t layer_count, MoTechTransform *pose, size_t joint_count);
    int (*model_matrices)(void *self, MoTechSkeletonId skeleton, const MoTechTransform *pose,
                          float (*matrices)[MOTECH_MATRIX_FLOATS], size_t joint_count);
    /* IK */
    int (*two_bone_ik)(void *self, MoTechSkeletonId skeleton, const MoTechTwoBoneIk *ik,
                       MoTechTransform *pose, size_t joint_count);
    int (*aim_ik)(void *self, MoTechSkeletonId skeleton, const MoTechAimIk *ik,
                  MoTechTransform *pose, size_t joint_count);
} MoTechAnimationApi;

/**
 * Checks an Animation plugin table.
 * @behavior Returns MOTECH_OK when the size prefix, the capabilities and every slot are right.
 * @invariant Returns the refusals of motech_table_check, or MOTECH_ERR_CONTRACT on an unknown
 * capability, a missing slot and a slot without its capability.
 */
[[nodiscard]] int motech_animation_api_check(const MoTechAnimationApi *api);
/**
 * Checks a skeleton description.
 * @behavior Checks the joint count, the parents, the names and the rest places.
 * @invariant Returns MOTECH_ERR_INVALID on a bad joint and MOTECH_ERR_EXISTS on a name used twice.
 */
[[nodiscard]] int motech_skeleton_validate(const MoTechSkeletonDesc *desc);
/**
 * Checks a clip description against a joint count.
 * @behavior Checks the length, the track count and that the keys of each track rise in time.
 * @invariant Returns MOTECH_ERR_INVALID on a bad key. It does not look the skeleton up.
 */
[[nodiscard]] int motech_clip_validate(const MoTechClipDesc *desc, size_t joint_count);
/**
 * Checks the layers of a blend.
 * @behavior Checks the layer count, every pose pointer and every weight.
 * @invariant Returns MOTECH_ERR_INVALID on a bad layer or without a layer.
 */
[[nodiscard]] int motech_blend_validate(const MoTechBlendLayer *layers, size_t layer_count,
                                        size_t joint_count);
/**
 * Checks a pose.
 * @behavior Returns true when every place is finite and every rotation has unit length.
 * @invariant The pose is not changed. A null pose gives false.
 */
[[nodiscard]] bool motech_transforms_valid(const MoTechTransform *pose, size_t joint_count);

/**
 * Where one clip plays.
 * @behavior Names the clip, its time, its weight and whether it is an additive layer.
 * @invariant It is plain data without padding. The time comes from ticks, never from a clock. The
 * clip is the number that the game gives it in its own content. A MoTechClipId depends on what the
 * plugin loaded before, so it never enters the state.
 */
typedef struct MoTechClipCursor {
    uint32_t clip;
    float seconds;
    float weight;
    uint32_t additive;
} MoTechClipCursor;

/**
 * The animation that a tick decides.
 * @behavior Views the cursors and the pose that the last tick sampled from them.
 * @invariant The arrays belong to the game and outlive the part. A plugin keeps no state of its own
 * that changes a result, so these arrays are all that a rollback needs.
 */
typedef struct MoTechAnimationState {
    MoTechClipCursor *cursors MOTECH_COUNTED_BY(cursor_count);
    MoTechTransform *pose MOTECH_COUNTED_BY(joint_count);
    uint32_t cursor_count;
    uint32_t joint_count;
} MoTechAnimationState;

/**
 * Makes the part "animation" of the tick state.
 * @behavior Fills a part that saves, restores and hashes every cursor and every joint.
 * @invariant Returns MOTECH_ERR_INVALID on a null argument, a null array with a count, two counts
 * of 0 or a saved form past MOTECH_STATE_PART_MAX_BYTES. A restore returns MOTECH_ERR_FORMAT and
 * writes nothing for a saved form of another size, a pose number that is not finite, a cursor time
 * or weight that is not finite or below 0, or an additive above 1. A rotation of another length
 * than 1 is restored as saved, so a pose that no tick has sampled yet comes back.
 */
[[nodiscard]] int motech_animation_state_part(MoTechAnimationState *state, MoTechStatePart *out);

#endif

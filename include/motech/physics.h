#ifndef MOTECH_PHYSICS_H
#define MOTECH_PHYSICS_H

#include <stddef.h>
#include <stdint.h>

#include "motech/physics_parts.h"
#include "motech/plugin.h"
#include "motech/safety.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module The Physics plugin contract: worlds of rigid bodies, level meshes, raycasts, driven
 * ragdolls and a saved state for rollback. A game steps a world once in each fixed tick, after its
 * own logic, and draws between the last two poses. A title MUST set every field of a body and of
 * the world config, because none has a default.
 */

typedef uint32_t MoTechRagdollId; /* 0 is invalid */

#define MOTECH_RAGDOLL_MAX_JOINTS 64
/* The largest name of a bone in bytes, with its end. */
#define MOTECH_RAGDOLL_BONE_BYTES 32
/* The fastest a limb may move at the start of a ragdoll, in units per second. */
#define MOTECH_RAGDOLL_ENTRY_SPEED 10.0f

/**
 * How a body moves.
 * @behavior `FIXED` never moves, `MOVED` follows body_move and pushes others, and `FREE` obeys
 * forces.
 * @invariant 0 is not a motion, so a forgotten field is refused.
 */
typedef enum MoTechMotion {
    MOTECH_MOTION_FIXED = 1,
    MOTECH_MOTION_MOVED,
    MOTECH_MOTION_FREE
} MoTechMotion;
/**
 * Describes a body to create.
 * @behavior Holds the shape, the motion, the start state, the surface and the collision bits.
 * @invariant The mass is above 0 exactly for a FREE body. A MESH body is FIXED and names its mesh,
 * a COMPOUND body names its compound there. Two bodies touch when the group of each has a bit in
 * the mask of the other. No field has a default.
 */
typedef struct MoTechBodyDesc {
    uint32_t shape;  /* MoTechShape */
    uint32_t motion; /* MoTechMotion */
    MoTechVec3 size; /* sphere: x is the radius. box: half extents. capsule: x is the radius and y
                        half the straight part along the y axis */
    MoTechMeshId mesh;
    MoTechVec3 position;
    MoTechQuat rotation;
    MoTechVec3 velocity;
    MoTechVec3 spin; /* radians per second around each world axis */
    float mass;
    float friction;
    float bounce;       /* 0 to 1 */
    float damping;      /* share of the velocity lost per second */
    float spin_damping; /* share of the spin lost per second */
    uint16_t group;
    uint16_t mask;
    uint32_t fast; /* 1 sweeps the body so it never skips through a thin wall */
} MoTechBodyDesc;
/**
 * The state of a body.
 * @behavior Reports the pose, the velocity, the spin and whether the body sleeps.
 * @invariant The values are those after the last step. `resting` is 0 or 1. body_set_state puts a
 * body that is not `FIXED` to sleep with 1, without its velocity and spin, and wakes it with 0.
 */
typedef struct MoTechBodyState {
    MoTechVec3 position;
    MoTechQuat rotation;
    MoTechVec3 velocity;
    MoTechVec3 spin;
    uint32_t resting;
} MoTechBodyState;
/**
 * What a live body is made of.
 * @behavior Holds the mass and the surface values of a body, with the meaning of MoTechBodyDesc.
 * @invariant The mass is above 0 exactly for a FREE body. A bone keeps the mass of its creation.
 */
typedef struct MoTechBodyMatter {
    float mass;
    float friction;
    float bounce;
    float damping;
    float spin_damping;
} MoTechBodyMatter;
/**
 * A ray to cast.
 * @behavior Starts at the origin and reaches max_distance along a unit direction.
 * @invariant Only bodies whose group has a bit in the mask are hit.
 */
typedef struct MoTechRay {
    MoTechVec3 origin;
    MoTechVec3 direction;
    float max_distance;
    uint32_t mask;
} MoTechRay;
/**
 * The result of a raycast.
 * @behavior Names the body hit, its ragdoll and joint, the level surface, the distance, the point
 * and the outward normal.
 * @invariant The ragdoll is 0 and the joint is -1 when the body is not part of a ragdoll. The
 * surface is 0 for a body that is no MESH or COMPOUND.
 */
typedef struct MoTechRayHit {
    MoTechBodyId body;
    MoTechRagdollId ragdoll;
    int32_t joint;
    uint32_t surface;
    float distance;
    MoTechVec3 point;
    MoTechVec3 normal;
} MoTechRayHit;
/**
 * How far a shape sits inside the level.
 * @behavior Names the deepest `FIXED` or `MOVED` body, the depth and the unit way out.
 * @invariant Moving the shape by depth along the way out frees it from that body.
 */
typedef struct MoTechOverlap {
    MoTechBodyId body;
    float depth;
    MoTechVec3 way_out;
} MoTechOverlap;
/**
 * The kind of a joint.
 * @behavior `BALL` swings in a cone and twists. `HINGE` turns around one axis.
 * @invariant 0 is not a kind. The root of a ragdoll has no joint and ignores the kind.
 */
typedef enum MoTechJointKind { MOTECH_JOINT_BALL = 1, MOTECH_JOINT_HINGE } MoTechJointKind;
/**
 * One bone of a ragdoll skeleton.
 * @behavior Names a bone, its parent and its body. motech_joint_bind writes the joint. Its frames
 * agree in a straight limb: bone, flexion and side of a ball, axis, bone and flexion of a hinge.
 * @invariant The parent is a lower joint index, or -1 for the root. motech_joint_check judges the
 * joint. The body is FREE and no faster than MOTECH_RAGDOLL_ENTRY_SPEED.
 */
typedef struct MoTechRagdollJoint {
    const char *bone;
    int32_t parent;
    uint32_t kind;    /* MoTechJointKind */
    uint32_t anatomy; /* MoTechAnatomy of motech/ragdoll_anatomy.h */
    MoTechBodyDesc body;
    MoTechPose parent_frame;
    MoTechPose child_frame;
    MoTechVec3 bend;          /* unit, the way it flexes, as the parent sees it */
    float bend_min, bend_max; /* radians from the straight limb, below 0 is against bend */
    float side_min, side_max; /* above 0 is towards z. Both are 0 for a hinge */
    float twist;              /* to either side around the bone, 0 for a hinge */
    float friction_torque;
} MoTechRagdollJoint;
/**
 * Describes a ragdoll to create.
 * @behavior Holds the joints of the skeleton, at most MOTECH_RAGDOLL_MAX_JOINTS.
 * @invariant Bones of one ragdoll pass through each other until ragdoll_contacts names pairs.
 */
typedef struct MoTechRagdollDesc {
    const MoTechRagdollJoint *joints MOTECH_COUNTED_BY(joint_count);
    size_t joint_count;
} MoTechRagdollDesc;
/**
 * Pulls the joints of a ragdoll towards a pose.
 * @behavior Gives each bone its wanted rotation in the space of its parent and a strength from 0
 * to 1 that scales the torque. A strength of 0 leaves the joint limp.
 * @invariant Both arrays hold one entry for each joint and the entry of the root is ignored. The
 * drive stays until the next call and is part of the saved state.
 */
typedef struct MoTechRagdollDrive {
    const MoTechQuat *targets MOTECH_COUNTED_BY(joint_count);
    const float *strengths MOTECH_COUNTED_BY(joint_count);
    size_t joint_count;
    float hertz;
    float damping_ratio;
    float max_torque;
} MoTechRagdollDrive;

/**
 * The settings of a world.
 * @behavior Sets the gravity, the exact rate, the limits of bodies, speeds and state size, and
 * when a body falls asleep.
 * @invariant No field has a default. The speed limits hold in every step. One impulse changes the
 * velocity of a body by at most max_kick.
 */
typedef struct MoTechPhysicsConfig {
    MoTechTableHeader table;
    MoTechTickRate tick_rate;
    MoTechVec3 gravity;
    uint32_t max_bodies; /* 1 to 32768, the bones of ragdolls included */
    uint32_t max_ragdolls;
    uint32_t threads; /* 1 to 64, the caller of step included. The result never depends on it */
    float max_speed;
    float max_spin;
    float max_kick;
    float rest_speed;
    float rest_seconds;
    size_t state_bytes; /* the largest state_save, 0 without SAVE_STATE */
    /* 1 to 64 equal collision steps of a tick. A long step lets a body pass a thin surface */
    uint32_t collision_steps;
    size_t max_contacts; /* since 11.1. What a step lists for contacts, 0 lists none */
} MoTechPhysicsConfig;
/**
 * What a plugin offers.
 * @behavior SAVE_STATE saves and restores a world. EQUAL_BITS gives equal bits on every processor.
 * POSE_DRIVE poses ragdolls. LEVEL_MESH simulates level meshes. OWN_CONTACTS stops own bones.
 * BODY_JOINTS ties two bodies. CONTACTS lists who touched. COMPOUND builds a body from parts.
 * @invariant The slots of a missing bit are nullptr. EQUAL_BITS needs SAVE_STATE.
 */
typedef enum MoTechPhysicsCaps : uint32_t {
    MOTECH_PHYSICS_CAP_SAVE_STATE = 1,
    MOTECH_PHYSICS_CAP_EQUAL_BITS = 2,
    MOTECH_PHYSICS_CAP_POSE_DRIVE = 4,
    MOTECH_PHYSICS_CAP_LEVEL_MESH = 8,
    MOTECH_PHYSICS_CAP_OWN_CONTACTS = 16,
    MOTECH_PHYSICS_CAP_BODY_JOINTS = 32,
    MOTECH_PHYSICS_CAP_CONTACTS = 64,
    MOTECH_PHYSICS_CAP_COMPOUND = 128
} MoTechPhysicsCaps;
/**
 * One world of a plugin.
 * @behavior Holds bodies, ragdolls and meshes that never touch those of another world.
 * @invariant Equal calls in equal order give equal results.
 */
typedef struct MoTechPhysicsWorld MoTechPhysicsWorld;
/**
 * The Physics plugin table.
 * @behavior step runs one tick of the configured rate. body_move brings a `MOVED` body to a pose
 * during the next step. body_impulse pushes at a world point, or at the center for a null point.
 * raycast and overlap return 1 on a hit and 0 on a miss. ragdoll_pose writes the world pose of
 * every bone. state_save writes the bodies with their mask and matter, the joints, the drives, the
 * contacts and what it takes to build them again. state_restore removes what did not exist then and
 * brings back what did, under the same ids. state_hash digests all of it but the contacts. contacts
 * writes the pairs of the last step in rising order of body_a and then body_b, and how many.
 * @invariant Every call that fails returns a negative status and changes nothing, except a step
 * that ran out of contacts and returns MOTECH_ERR_FULL, with the first max_contacts pairs listed.
 * An unknown id gives MOTECH_ERR_NOT_FOUND, a full world or a state above its limit
 * MOTECH_ERR_FULL, and so does contacts for a short array, but it writes the count. Two sleeping
 * bodies are not listed. A joint leaves with either body, and a world holds max_bodies joints. An
 * overlap never turns into speed. body_set_state also drops a body_move that still waits for its
 * step, so the body stays where it was set. Meshes and compounds are content: they are not saved
 * and must live as long as a state that uses them.
 */
typedef struct MoTechPhysicsApi {
    MoTechTableHeader table;
    void *self;
    uint32_t capabilities; /* MoTechPhysicsCaps bits */
    uint32_t reserved;
    int (*world_create)(void *self, const MoTechPhysicsConfig *config, MoTechPhysicsWorld **out);
    void (*world_destroy)(MoTechPhysicsWorld *world);
    int (*step)(MoTechPhysicsWorld *world);
    int (*body_create)(MoTechPhysicsWorld *world, const MoTechBodyDesc *desc, MoTechBodyId *out);
    int (*body_destroy)(MoTechPhysicsWorld *world, MoTechBodyId body);
    int (*body_state)(MoTechPhysicsWorld *world, MoTechBodyId body, MoTechBodyState *out);
    int (*body_set_state)(MoTechPhysicsWorld *world, MoTechBodyId body,
                          const MoTechBodyState *state);
    int (*body_set_mask)(MoTechPhysicsWorld *world, MoTechBodyId body, uint16_t mask);
    int (*body_set_matter)(MoTechPhysicsWorld *world, MoTechBodyId body,
                           const MoTechBodyMatter *matter);
    int (*body_move)(MoTechPhysicsWorld *world, MoTechBodyId body, const MoTechPose *pose);
    int (*body_impulse)(MoTechPhysicsWorld *world, MoTechBodyId body, MoTechVec3 impulse,
                        const MoTechVec3 *point);
    int (*raycast)(MoTechPhysicsWorld *world, const MoTechRay *ray, MoTechRayHit *hit);
    int (*overlap)(MoTechPhysicsWorld *world, const MoTechBodyDesc *shape, MoTechOverlap *out);
    int (*ragdoll_create)(MoTechPhysicsWorld *world, const MoTechRagdollDesc *desc,
                          MoTechRagdollId *out);
    int (*ragdoll_destroy)(MoTechPhysicsWorld *world, MoTechRagdollId ragdoll);
    int (*ragdoll_bone)(MoTechPhysicsWorld *world, MoTechRagdollId ragdoll, const char *bone,
                        MoTechBodyId *out);
    int (*ragdoll_pose)(MoTechPhysicsWorld *world, MoTechRagdollId ragdoll, MoTechPose *out,
                        size_t joint_count);
    int (*ragdoll_drive)(MoTechPhysicsWorld *world, MoTechRagdollId ragdoll,
                         const MoTechRagdollDrive *drive); /* POSE_DRIVE */
    /* LEVEL_MESH */
    int (*mesh_create)(MoTechPhysicsWorld *world, const MoTechLevelMesh *mesh, MoTechMeshId *out);
    int (*mesh_destroy)(MoTechPhysicsWorld *world, MoTechMeshId mesh);
    /* SAVE_STATE */
    int (*state_save)(MoTechPhysicsWorld *world, void *state, size_t capacity, size_t *size);
    int (*state_restore)(MoTechPhysicsWorld *world, const void *state, size_t size);
    int (*state_hash)(MoTechPhysicsWorld *world, uint64_t *out);
    /* OWN_CONTACTS, since 8.1. Bit j of touches[i]: bone i touches the lower bone j, no parent */
    int (*ragdoll_contacts)(MoTechPhysicsWorld *world, MoTechRagdollId ragdoll,
                            const uint64_t *touches, size_t joint_count);
    /* BODY_JOINTS, since 11.1 like all below */
    int (*joint_create)(MoTechPhysicsWorld *world, const MoTechBodyJointDesc *desc,
                        MoTechBodyJointId *out);
    int (*joint_destroy)(MoTechPhysicsWorld *world, MoTechBodyJointId joint);
    int (*joint_drive)(MoTechPhysicsWorld *world, MoTechBodyJointId joint,
                       const MoTechBodyJointDrive *drive);
    int (*joint_state)(MoTechPhysicsWorld *world, MoTechBodyJointId joint,
                       MoTechBodyJointState *out);
    /* CONTACTS */
    int (*contacts)(MoTechPhysicsWorld *world, MoTechContact *out, size_t capacity, size_t *count);
    /* COMPOUND */
    int (*compound_create)(MoTechPhysicsWorld *world, const MoTechCompoundDesc *desc,
                           MoTechMeshId *out);
    int (*compound_destroy)(MoTechPhysicsWorld *world, MoTechMeshId compound);
} MoTechPhysicsApi;

/**
 * Checks a Physics plugin table.
 * @behavior Returns MOTECH_OK when the size prefix, the capabilities and every slot are right.
 * @invariant Returns the refusals of motech_table_check, or MOTECH_ERR_CONTRACT on an unknown
 * capability, a missing slot and a slot without its capability.
 */
[[nodiscard]] int motech_physics_api_check(const MoTechPhysicsApi *api);
/**
 * Checks the settings of a world.
 * @behavior Returns MOTECH_OK when every field is finite and in range.
 * @invariant Returns the refusals of motech_table_check or MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_physics_config_check(const MoTechPhysicsConfig *config);
/**
 * Checks a body description.
 * @behavior Checks the shape, the motion, the size, the start state, the mass and the surface.
 * @invariant Returns MOTECH_ERR_INVALID on a value out of range. A plugin calls it before its own
 * checks, so every plugin refuses the same bodies.
 */
[[nodiscard]] int motech_body_validate(const MoTechBodyDesc *desc);
/**
 * Checks a ragdoll description.
 * @behavior Checks the joint count, the parents, the bone names, the bodies and the joint limits.
 * @invariant A description that passes has valid parents, unique bone names and no limb above the
 * entry speed. A name used twice returns MOTECH_ERR_EXISTS and every other fault
 * MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_ragdoll_validate(const MoTechRagdollDesc *desc);
/**
 * Checks a drive against a joint count.
 * @behavior Checks the arrays, every target, every strength, the frequency, damping and torque.
 * @invariant Returns MOTECH_ERR_INVALID on a value out of range or another joint count.
 */
[[nodiscard]] int motech_ragdoll_drive_validate(const MoTechRagdollDrive *drive,
                                                size_t joint_count);

/**
 * The last two animated poses of a body that turns into a ragdoll.
 * @behavior Gives the world pose of every bone one tick apart, and the exact rate.
 * @invariant Both arrays hold one entry for each joint.
 */
typedef struct MoTechRagdollEntry {
    const MoTechPose *previous MOTECH_COUNTED_BY(joint_count);
    const MoTechPose *current MOTECH_COUNTED_BY(joint_count);
    size_t joint_count;
    MoTechTickRate tick_rate;
    float max_spin;
} MoTechRagdollEntry;
/**
 * Starts a ragdoll from the running animation.
 * @behavior Writes the current pose into every joint body, with the velocity and the spin between
 * the two poses, limited to MOTECH_RAGDOLL_ENTRY_SPEED and to max_spin.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing on a bad argument. Equal poses give
 * equal bits on every processor.
 */
[[nodiscard]] int motech_ragdoll_enter(const MoTechRagdollEntry *entry, MoTechRagdollJoint *joints,
                                       size_t joint_count);

/**
 * Casts a ray and pushes what it hits. Bones are plain bodies, so one path serves both.
 * @behavior Applies `magnitude` along the ray at the hit point. Returns 1 on a hit, 0 on a miss or
 * a negative status.
 * @invariant A miss applies no impulse. The direction need not have unit length. A null api, world
 * or ray, a value that is not finite, a max_distance not above 0 and a direction of no length
 * return MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_physics_hit_impulse(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world,
                                             const MoTechRay *ray, float magnitude,
                                             MoTechRayHit *hit);
/**
 * An explosion in a world.
 * @behavior The push falls evenly from impulse at the center to nothing at radius. lift adds that
 * share of it along up, so a body leaves the ground. max_impulse limits the whole push.
 * @invariant center is finite, up has unit length, lift is not negative and the others are above 0.
 */
typedef struct MoTechBlast {
    MoTechVec3 center, up;
    float radius, impulse, lift, max_impulse;
} MoTechBlast;
/**
 * Pushes the listed FREE bodies that a blast reaches. Bones are plain bodies, so list them too.
 * @behavior Pushes the center of each body away from the blast, or along up when it lies on the
 * center. Returns how many the blast reached, or a negative status.
 * @invariant A bad argument, more than 32768 bodies or an id that body_state refuses pushes none. A
 * body that is not FREE ends the call there with the refusal of body_impulse.
 */
[[nodiscard]] int motech_physics_blast_impulse(const MoTechPhysicsApi *api,
                                               MoTechPhysicsWorld *world, const MoTechBlast *blast,
                                               const MoTechBodyId *bodies, size_t count);

#endif

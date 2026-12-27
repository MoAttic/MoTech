#ifndef MOTECH_PHYSICS_H
#define MOTECH_PHYSICS_H

#include <stddef.h>
#include <stdint.h>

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

typedef uint32_t MoTechBodyId;    /* 0 is invalid */
typedef uint32_t MoTechRagdollId; /* 0 is invalid */
typedef uint32_t MoTechMeshId;    /* 0 is invalid */

#define MOTECH_RAGDOLL_MAX_JOINTS 64
/* The largest name of a bone in bytes, with its end. */
#define MOTECH_RAGDOLL_BONE_BYTES 32
/* The fastest a limb may move at the start of a ragdoll, in units per second. */
#define MOTECH_RAGDOLL_ENTRY_SPEED 10.0f

/**
 * Body shape.
 * @behavior Names the shapes a body can take.
 * @invariant A plugin returns MOTECH_ERR_UNSUPPORTED for a shape it cannot simulate.
 */
typedef enum MoTechShape {
    MOTECH_SHAPE_SPHERE = 1,
    MOTECH_SHAPE_BOX,
    MOTECH_SHAPE_CAPSULE,
    MOTECH_SHAPE_MESH
} MoTechShape;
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
 * @invariant The mass is above 0 exactly for a FREE body. A MESH body is FIXED and names its mesh.
 * Two bodies touch when the group of each has a bit in the mask of the other. No field has a
 * default.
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
 * @invariant The values are those after the last step. body_set_state ignores `resting`.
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
 * A ray.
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
 * surface is 0 for a body without a mesh.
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
 * A level mesh.
 * @behavior Lists the corners, three indices and one surface number for each triangle.
 * @invariant Counter clockwise triangles face outward. The plugin copies the arrays.
 */
typedef struct MoTechLevelMesh {
    const MoTechVec3 *vertices MOTECH_COUNTED_BY(vertex_count);
    const uint32_t *indices;
    const uint16_t *surfaces MOTECH_COUNTED_BY(triangle_count);
    uint32_t vertex_count;
    uint32_t triangle_count;
} MoTechLevelMesh;

/**
 * The kind of a joint.
 * @behavior `BALL` swings in a cone and twists. `HINGE` turns around one axis.
 * @invariant 0 is not a kind. The root of a ragdoll has no joint and ignores the kind.
 */
typedef enum MoTechJointKind { MOTECH_JOINT_BALL = 1, MOTECH_JOINT_HINGE } MoTechJointKind;
/**
 * One bone of a ragdoll skeleton.
 * @behavior Names a bone, its parent, its body and the joint that ties it to the parent. The
 * frames give the joint in the space of each body. Their x axis is the twist or hinge axis.
 * @invariant The parent is a lower joint index, or -1 for the root. swing is from 0 to pi.
 * twist_min is from -pi to 0 and twist_max from 0 to pi, and they bound the twist or the hinge
 * angle. The body is FREE and starts no faster than MOTECH_RAGDOLL_ENTRY_SPEED.
 */
typedef struct MoTechRagdollJoint {
    const char *bone;
    int32_t parent;
    uint32_t kind; /* MoTechJointKind */
    MoTechBodyDesc body;
    MoTechPose parent_frame;
    MoTechPose child_frame;
    float swing;
    float twist_min;
    float twist_max;
    float friction_torque;
} MoTechRagdollJoint;
/**
 * Describes a ragdoll to create.
 * @behavior Holds the joints of the skeleton and their count.
 * @invariant The joint count stays within MOTECH_RAGDOLL_MAX_JOINTS. Bones of one ragdoll never
 * collide with each other.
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
} MoTechPhysicsConfig;
/**
 * What a plugin offers.
 * @behavior SAVE_STATE saves and restores a world. EQUAL_BITS gives equal bits on every processor.
 * POSE_DRIVE pulls ragdolls towards a pose. LEVEL_MESH simulates level meshes.
 * @invariant The slots of a missing bit are nullptr. EQUAL_BITS needs SAVE_STATE.
 */
typedef enum MoTechPhysicsCaps : uint32_t {
    MOTECH_PHYSICS_CAP_SAVE_STATE = 1,
    MOTECH_PHYSICS_CAP_EQUAL_BITS = 2,
    MOTECH_PHYSICS_CAP_POSE_DRIVE = 4,
    MOTECH_PHYSICS_CAP_LEVEL_MESH = 8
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
 * brings back what did, under the same ids. state_hash digests all of it but the contacts.
 * @invariant Every call that fails returns a negative status and changes nothing, except a step
 * that ran out of contacts and returns MOTECH_ERR_FULL. An unknown id gives
 * MOTECH_ERR_NOT_FOUND, a full world or a state above its limit MOTECH_ERR_FULL. An overlap never
 * turns into speed. body_set_state also drops a body_move that still waits for its step, so the
 * body stays where it was set. Meshes are content: they are not saved and must live as long as a
 * state that uses them.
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
    /* Looks up the body of a bone by name. */
    int (*ragdoll_bone)(MoTechPhysicsWorld *world, MoTechRagdollId ragdoll, const char *bone,
                        MoTechBodyId *out);
    int (*ragdoll_pose)(MoTechPhysicsWorld *world, MoTechRagdollId ragdoll, MoTechPose *out,
                        size_t joint_count);
    /* POSE_DRIVE */
    int (*ragdoll_drive)(MoTechPhysicsWorld *world, MoTechRagdollId ragdoll,
                         const MoTechRagdollDrive *drive);
    /* LEVEL_MESH */
    int (*mesh_create)(MoTechPhysicsWorld *world, const MoTechLevelMesh *mesh, MoTechMeshId *out);
    int (*mesh_destroy)(MoTechPhysicsWorld *world, MoTechMeshId mesh);
    /* SAVE_STATE */
    int (*state_save)(MoTechPhysicsWorld *world, void *state, size_t capacity, size_t *size);
    int (*state_restore)(MoTechPhysicsWorld *world, const void *state, size_t size);
    int (*state_hash)(MoTechPhysicsWorld *world, uint64_t *out);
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
 * Checks a level mesh.
 * @behavior Checks the arrays, the counts, every index and every corner.
 * @invariant Returns MOTECH_ERR_INVALID on a missing array, fewer than 3 corners, no triangle,
 * an index out of range or a corner that is not finite.
 */
[[nodiscard]] int motech_level_mesh_validate(const MoTechLevelMesh *mesh);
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

/* The longest duration that turns into ticks, in seconds. */
#define MOTECH_PHYSICS_SECONDS_MOST 1.0e6

/**
 * The feel of a ragdoll in SI units, free of any tick rate.
 * @behavior Holds the pull of the world, the surface of every bone, the dry friction of every
 * joint, the motors of the drive and the lengths of a death and of the struck limb going limp.
 * @invariant It holds no mass, because mass belongs to a skeleton. A game takes a preset, writes
 * the fields that differ and passes the result on. Nothing fills a field in later.
 */
typedef struct MoTechRagdollProfile {
    float gravity;             /* m/s^2, the length of the pull, along the down of the game */
    float friction;            /* Coulomb coefficient of a bone, no unit */
    float bounce;              /* restitution of a bone, 0 to 1 */
    float damping;             /* share of the velocity lost per second, 1/s */
    float spin_damping;        /* share of the spin lost per second, 1/s */
    float joint_friction;      /* dry friction torque of a joint, N m */
    float drive_hertz;         /* frequency of the joint motors, Hz */
    float drive_damping_ratio; /* 1 is critical damping */
    float drive_max_torque;    /* N m */
    double death_seconds;      /* the drive falls from full to nothing */
    double limb_seconds;       /* the same for the struck limb, shorter than a death */
} MoTechRagdollProfile;

/**
 * The grounded, weighty ragdoll preset.
 * @behavior Returns gravity 9.81, friction 0.8, bounce 0.05, damping 0.1, spin damping 0.3, joint
 * friction 0.5 N m, a 4 Hz drive of 60 N m at damping ratio 1, a death of 0.8 s and a limb of
 * 0.2 s.
 * @invariant A game asks for it by this name. No plugin and no call applies it unasked.
 */
[[nodiscard]] MoTechRagdollProfile motech_ragdoll_profile_grounded(void);
/**
 * Checks a ragdoll profile.
 * @behavior Returns MOTECH_OK when every field is finite and in range.
 * @invariant Returns MOTECH_ERR_INVALID on a null profile, a negative value, a bounce above 1, a
 * drive without frequency or torque, a duration not above 0 or above MOTECH_PHYSICS_SECONDS_MOST
 * and a limb that is not shorter than the death.
 */
[[nodiscard]] int motech_ragdoll_profile_validate(const MoTechRagdollProfile *profile);
/**
 * Gives a skeleton the surface and the joint friction of a profile.
 * @behavior Writes friction, bounce and both dampings into the body of every joint and the friction
 * torque into every joint but the root. The mass, the shape and the joint limits stay.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing on a bad profile, no joints or more than
 * MOTECH_RAGDOLL_MAX_JOINTS. A game that wants one bone to differ writes it after this call.
 */
[[nodiscard]] int motech_ragdoll_profile_apply(const MoTechRagdollProfile *profile,
                                               MoTechRagdollJoint *joints, size_t joint_count);
/**
 * The gravity of a world under a profile.
 * @behavior Writes the pull of the profile against the up direction of the game.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing on a bad profile, a null output or an up
 * that has no unit length.
 */
[[nodiscard]] int motech_ragdoll_profile_gravity(const MoTechRagdollProfile *profile, MoTechVec3 up,
                                                 MoTechVec3 *gravity);
/**
 * Turns a duration into ticks of a rate.
 * @behavior Writes the whole number of ticks nearest to the duration, the higher one of a tie, and
 * at least 1. So a duration of a tick or more lasts the same time at every rate to within half a
 * tick.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing on a rate that motech_tick_rate_valid
 * refuses, a null output or seconds not above 0 or above MOTECH_PHYSICS_SECONDS_MOST. The count
 * comes from whole nanoseconds and the two integers of the rate, equal on every processor.
 */
[[nodiscard]] int motech_physics_seconds_to_ticks(MoTechTickRate rate, double seconds,
                                                  uint32_t *ticks);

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
 * An explosion.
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

#ifndef MOTECH_PHYSICS_H
#define MOTECH_PHYSICS_H

#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module The Physics plugin contract: rigid bodies, raycasts and ragdolls.
 */

typedef uint32_t MoTechBodyId;    /* 0 is invalid */
typedef uint32_t MoTechRagdollId; /* 0 is invalid */

/**
 * Body shape.
 * @behavior Names the shapes a body can take.
 * @invariant A plugin returns MOTECH_ERR_UNSUPPORTED for a shape it cannot simulate.
 */
typedef enum MoTechShape { MOTECH_SHAPE_SPHERE = 1, MOTECH_SHAPE_BOX } MoTechShape;

/**
 * Describes a body to create.
 * @behavior Holds the shape, the size, the start position and the mass.
 * @invariant A mass of 0 makes the body static.
 */
typedef struct MoTechBodyDesc {
    uint32_t shape;
    MoTechVec3 size; /* sphere: x is the radius. box: half extents */
    MoTechVec3 position;
    float mass; /* 0 makes the body static */
} MoTechBodyDesc;

/**
 * The state of a body.
 * @behavior Reports the position and the velocity.
 * @invariant The values are those after the last step.
 */
typedef struct MoTechBodyState {
    MoTechVec3 position;
    MoTechVec3 velocity;
} MoTechBodyState;

/**
 * The result of a raycast.
 * @behavior Names the body hit, its ragdoll and joint, the distance and the hit point.
 * @invariant The ragdoll is 0 and the joint is -1 when the body is not part of a ragdoll.
 */
typedef struct MoTechRayHit {
    MoTechBodyId body;
    MoTechRagdollId ragdoll; /* 0 when the body is not part of a ragdoll */
    int32_t joint;           /* joint index inside the ragdoll, or -1 */
    float distance;
    MoTechVec3 point;
} MoTechRayHit;

#define MOTECH_RAGDOLL_MAX_JOINTS 64
/**
 * One bone of a ragdoll skeleton.
 * @behavior Names a bone, its parent joint and the body of the bone.
 * @invariant The parent is a lower joint index, or -1 for the root.
 */
typedef struct MoTechRagdollJoint {
    const char *bone;
    int32_t parent;
    MoTechBodyDesc body;
} MoTechRagdollJoint;

/**
 * Describes a ragdoll to create.
 * @behavior Holds the joints of the skeleton and their count.
 * @invariant The joint count stays within MOTECH_RAGDOLL_MAX_JOINTS.
 */
typedef struct MoTechRagdollDesc {
    const MoTechRagdollJoint *joints;
    size_t joint_count;
} MoTechRagdollDesc;

/**
 * Physics plugin contract: a rigid body world, raycasts and ragdolls. Impulses
 * change velocity by impulse / mass. Plugins return MOTECH_ERR_UNSUPPORTED for
 * shapes they cannot simulate.
 * @behavior Steps a world of bodies and ragdolls and answers raycasts.
 * @invariant An impulse changes velocity by impulse divided by mass.
 */
typedef struct MoTechPhysicsApi {
    void *self;
    void (*set_gravity)(void *self, MoTechVec3 gravity);
    void (*step)(void *self, double dt);
    MoTechBodyId (*body_create)(void *self, const MoTechBodyDesc *desc);
    int (*body_destroy)(void *self, MoTechBodyId body);
    int (*body_state)(void *self, MoTechBodyId body, MoTechBodyState *out);
    int (*body_impulse)(void *self, MoTechBodyId body, MoTechVec3 impulse);
    /* direction is a unit vector. Returns 1 on hit, 0 on miss. */
    int (*raycast)(void *self, MoTechVec3 origin, MoTechVec3 direction, float max_distance,
                   MoTechRayHit *hit);
    MoTechRagdollId (*ragdoll_create)(void *self, const MoTechRagdollDesc *desc);
    int (*ragdoll_destroy)(void *self, MoTechRagdollId ragdoll);
    /* Looks up the body of a bone by name. Returns 0 when missing. */
    MoTechBodyId (*ragdoll_bone)(void *self, MoTechRagdollId ragdoll, const char *bone);
} MoTechPhysicsApi;

/**
 * Checks a ragdoll description.
 * @behavior Checks parents, bone names (unique, non empty) and joint count.
 * @invariant A description that passes has valid parents and unique bone names.
 */
int motech_ragdoll_validate(const MoTechRagdollDesc *desc);

/**
 * Hit impulse dispatch: casts a ray and, on a hit, applies `magnitude` along the
 * ray direction to the body hit. Ragdoll bones are plain bodies, so one path
 * serves both. Returns 1 on hit, 0 on miss, or a negative status.
 * @behavior Casts the ray and pushes the body it hits.
 * @invariant A miss applies no impulse.
 */
int motech_physics_hit_impulse(const MoTechPhysicsApi *api, MoTechVec3 origin, MoTechVec3 direction,
                               float max_distance, float magnitude, MoTechRayHit *hit);

#endif

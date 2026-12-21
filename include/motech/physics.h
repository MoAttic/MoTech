#ifndef MOTECH_PHYSICS_H
#define MOTECH_PHYSICS_H

#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"
#include "motech/vec3.h"

typedef uint32_t MoTechBodyId;    /* 0 is invalid */
typedef uint32_t MoTechRagdollId; /* 0 is invalid */

typedef enum MoTechShape { MOTECH_SHAPE_SPHERE = 1, MOTECH_SHAPE_BOX } MoTechShape;

typedef struct MoTechBodyDesc {
    uint32_t shape;
    MoTechVec3 size; /* sphere: x is the radius. box: half extents */
    MoTechVec3 position;
    float mass; /* 0 makes the body static */
} MoTechBodyDesc;

typedef struct MoTechBodyState {
    MoTechVec3 position;
    MoTechVec3 velocity;
} MoTechBodyState;

typedef struct MoTechRayHit {
    MoTechBodyId body;
    MoTechRagdollId ragdoll; /* 0 when the body is not part of a ragdoll */
    int32_t joint;           /* joint index inside the ragdoll, or -1 */
    float distance;
    MoTechVec3 point;
} MoTechRayHit;

/* One bone of a ragdoll skeleton. parent is a lower joint index, or -1 for the root. */
#define MOTECH_RAGDOLL_MAX_JOINTS 64
typedef struct MoTechRagdollJoint {
    const char *bone;
    int32_t parent;
    MoTechBodyDesc body;
} MoTechRagdollJoint;

typedef struct MoTechRagdollDesc {
    const MoTechRagdollJoint *joints;
    size_t joint_count;
} MoTechRagdollDesc;

/*
 * Physics plugin contract: a rigid body world, raycasts and ragdolls. Impulses
 * change velocity by impulse / mass. Plugins return MOTECH_ERR_UNSUPPORTED for
 * shapes they cannot simulate.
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

/* Checks parents, bone names (unique, non empty) and joint count. */
int motech_ragdoll_validate(const MoTechRagdollDesc *desc);

/*
 * Hit impulse dispatch: casts a ray and, on a hit, applies `magnitude` along the
 * ray direction to the body hit. Ragdoll bones are plain bodies, so one path
 * serves both. Returns 1 on hit, 0 on miss, or a negative status.
 */
int motech_physics_hit_impulse(const MoTechPhysicsApi *api, MoTechVec3 origin, MoTechVec3 direction,
                               float max_distance, float magnitude, MoTechRayHit *hit);

#endif

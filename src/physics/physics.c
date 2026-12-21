#include "motech/physics.h"

#include <math.h>
#include <string.h>

int motech_ragdoll_validate(const MoTechRagdollDesc *desc) {
    if (!desc || !desc->joints || desc->joint_count == 0 ||
        desc->joint_count > MOTECH_RAGDOLL_MAX_JOINTS) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < desc->joint_count; i++) {
        const MoTechRagdollJoint *j = &desc->joints[i];
        if (!j->bone || !*j->bone) {
            return MOTECH_ERR_INVALID;
        }
        if (j->parent < -1 || j->parent >= (int32_t)i) {
            return MOTECH_ERR_INVALID;
        }
        if (j->parent == -1 && i != 0) {
            return MOTECH_ERR_INVALID; /* a single root, listed first */
        }
        for (size_t k = 0; k < i; k++) {
            if (strcmp(desc->joints[k].bone, j->bone) == 0) {
                return MOTECH_ERR_EXISTS;
            }
        }
    }
    return desc->joints[0].parent == -1 ? MOTECH_OK : MOTECH_ERR_INVALID;
}

int motech_physics_hit_impulse(const MoTechPhysicsApi *api, MoTechVec3 origin, MoTechVec3 direction,
                               float max_distance, float magnitude, MoTechRayHit *hit) {
    if (!api || !api->raycast || !api->body_impulse) {
        return MOTECH_ERR_INVALID;
    }
    MoTechVec3 dir = motech_vec3_normalize(direction);
    if (motech_vec3_length(dir) == 0.0f) {
        return MOTECH_ERR_INVALID;
    }
    MoTechRayHit local;
    MoTechRayHit *h = hit ? hit : &local;
    int result = api->raycast(api->self, origin, dir, max_distance, h);
    if (result <= 0) {
        return result;
    }
    int rc = api->body_impulse(api->self, h->body, motech_vec3_scale(dir, magnitude));
    return rc == MOTECH_OK ? 1 : rc;
}

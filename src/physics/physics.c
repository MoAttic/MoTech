#include "motech/physics.h"

#include <math.h>
#include <string.h>

float motech_vec3_length(MoTechVec3 a) {
    return sqrtf(motech_vec3_dot(a, a));
}

MoTechVec3 motech_vec3_normalize(MoTechVec3 a) {
    float len = motech_vec3_length(a);
    return len > 0.0f ? motech_vec3_scale(a, 1.0f / len) : motech_vec3(0.0f, 0.0f, 0.0f);
}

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
    if (!api->raycast(api->self, origin, dir, max_distance, h)) {
        return 0;
    }
    int rc = api->body_impulse(api->self, h->body, motech_vec3_scale(dir, magnitude));
    return rc == MOTECH_OK ? 1 : rc;
}

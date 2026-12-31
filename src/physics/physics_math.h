#ifndef MOTECH_PHYSICS_MATH_H
#define MOTECH_PHYSICS_MATH_H

#include <math.h>

#include "motech/vec3.h"

/* What the checks of bodies and of ragdolls share: what counts as a finite value and as a unit
 * rotation, and the shortening of a vector. */

constexpr float UNIT_TOLERANCE = 1.0e-3f;

/** True when every component is finite. */
static inline bool finite3(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

/** True when a value is finite and above 0. */
static inline bool positive(float v) {
    return isfinite(v) && v > 0.0f;
}

/** True when a value is finite and not below 0. */
static inline bool not_negative(float v) {
    return isfinite(v) && v >= 0.0f;
}

/** True for a quaternion of length 1. */
static inline bool unit4(MoTechQuat q) {
    return fabsf(motech_quat_dot(q, q) - 1.0f) <= UNIT_TOLERANCE;
}

/** True for a finite place with a rotation of length 1. */
static inline bool pose_ok(const MoTechPose *pose) {
    return finite3(pose->position) && unit4(pose->rotation);
}

/** The unit vector along a finite one, also when its square leaves the float range. */
static inline MoTechVec3 direction_of(MoTechVec3 v) {
    float largest = motech_vec3_largest(v);
    if (!finite3(v) || !(largest > 0.0f)) {
        return motech_vec3(0.0f, 0.0f, 0.0f);
    }
    return motech_vec3_normalize(motech_vec3(v.x / largest, v.y / largest, v.z / largest));
}

/** Shortens a vector to a length and keeps its direction. */
static inline MoTechVec3 limited(MoTechVec3 v, float most) {
    float length = motech_vec3_length(v);
    if (!isfinite(length)) {
        return motech_vec3_scale(direction_of(v), most);
    }
    return length > most ? motech_vec3_scale(v, most / length) : v;
}

#endif

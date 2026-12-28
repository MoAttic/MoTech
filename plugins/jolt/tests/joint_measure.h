#ifndef MOTECH_JOLT_JOINT_MEASURE_H
#define MOTECH_JOLT_JOINT_MEASURE_H

#include <math.h>

#include "motech/physics.h"

constexpr float DEGREE = 0.01745329252f;

/* How far a ball is past its range, in degrees. The turn is the bone as its joint sees it, x along
 * the straight limb. The range is an oval cone around its own middle and a twist from there. */
static inline float past_cone(const MoTechRagdollJoint *joint, MoTechQuat turn) {
    const MoTechVec3 middle = {0, -0.5f * (joint->side_max + joint->side_min),
                               0.5f * (joint->bend_max + joint->bend_min)};
    const float leans = motech_vec3_length(middle);
    const float share = leans > 0.0f ? sinf(0.5f * leans) / leans : 0.0f;
    const MoTechQuat back =
        motech_quat(0, -middle.y * share, -middle.z * share, cosf(0.5f * leans));
    const MoTechQuat off = motech_quat_mul(back, turn);
    const float near = off.w < 0.0f ? -1.0f : 1.0f;
    const float twist = 2.0f * fabsf(atan2f(near * off.x, near * off.w));
    const MoTechQuat untwist = motech_quat_normalize(motech_quat(-off.x, 0, 0, off.w));
    const MoTechQuat swing = motech_quat_mul(off, untwist);
    const float across = swing.y / sinf(0.25f * (joint->side_max - joint->side_min));
    const float flexed = swing.z / sinf(0.25f * (joint->bend_max - joint->bend_min));
    const float out = sqrtf(across * across + flexed * flexed); /* 1 on the edge of the cone */
    const float swung = fminf(sqrtf(swing.y * swing.y + swing.z * swing.z), 1.0f);
    const float cone = out > 1.0f ? 2.0f * (asinf(swung) - asinf(swung / out)) : 0.0f;
    return fmaxf(cone, twist - joint->twist) / DEGREE;
}

/* How far a joint is past its range, in degrees, and 0 or below within it. */
static inline float past_range(const MoTechRagdollJoint *joint, const MoTechPose *upper,
                               const MoTechPose *lower) {
    const MoTechQuat frame = motech_quat_mul(upper->rotation, joint->parent_frame.rotation);
    const MoTechQuat bone = motech_quat_mul(lower->rotation, joint->child_frame.rotation);
    const MoTechQuat turn = motech_quat_mul(motech_quat_inverse(frame), bone);
    if (joint->kind != MOTECH_JOINT_HINGE) {
        return past_cone(joint, motech_quat_normalize(turn));
    }
    const MoTechVec3 way = motech_quat_rotate(turn, motech_vec3(0, 1, 0));
    const float angle = atan2f(way.z, way.y);
    const float off_plane = asinf(fminf(fabsf(way.x), 1.0f));
    return fmaxf(fmaxf(joint->bend_min - angle, angle - joint->bend_max), off_plane) / DEGREE;
}

#endif

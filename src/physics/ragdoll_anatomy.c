#include "motech/ragdoll_anatomy.h"

#include <math.h>

constexpr float DEGREE = 3.14159265358979323846f / 180.0f;
constexpr float UNIT_TOLERANCE = 1.0e-3f;
/* A limit may pass its range by this much, in radians, since a game turns its degrees itself. */
constexpr float LIMIT_TOLERANCE = 1.0e-4f;
/* The least range of a bend, in radians. A smaller one is a mistake and no joint. */
constexpr float BEND_LEAST = 1.0e-2f;
/* The least cosine between a bone and the plane of its hinge or the bone above it, and between a
 * frame and its bend. */
constexpr float ALONG_LEAST = 0.8f;
constexpr float BEND_COSINE = 0.99f;
/* A limb bent by more than the arc of this sine shows the plane it bends in. */
constexpr float BENT_SINE = 0.26f;
/* The largest cosine of two axes at right angles. */
constexpr float SQUARE_MOST = 0.02f;
/* Two directions are opposite when one plus their cosine is below this. */
constexpr float OPPOSITE = 1.0e-4f;

/* The reach of each joint in degrees: back, bend, in, out and twist. */
constexpr MoTechJointRange RANGES[] = {
    [MOTECH_ANATOMY_SPINE] = {MOTECH_JOINT_BALL, 20, 40, 30, 30, 30},
    [MOTECH_ANATOMY_NECK] = {MOTECH_JOINT_BALL, 45, 45, 40, 40, 60},
    [MOTECH_ANATOMY_CLAVICLE] = {MOTECH_JOINT_BALL, 20, 20, 15, 15, 15},
    [MOTECH_ANATOMY_SHOULDER] = {MOTECH_JOINT_BALL, 50, 160, 45, 120, 80},
    [MOTECH_ANATOMY_ELBOW] = {MOTECH_JOINT_HINGE, 3, 155, 0, 0, 0},
    [MOTECH_ANATOMY_WRIST] = {MOTECH_JOINT_BALL, 60, 70, 25, 25, 80},
    [MOTECH_ANATOMY_HIP] = {MOTECH_JOINT_BALL, 20, 125, 30, 60, 45},
    [MOTECH_ANATOMY_KNEE] = {MOTECH_JOINT_HINGE, 3, 155, 0, 0, 0},
    [MOTECH_ANATOMY_ANKLE] = {MOTECH_JOINT_BALL, 45, 20, 20, 20, 20},
    [MOTECH_ANATOMY_TAIL] = {MOTECH_JOINT_BALL, 45, 45, 45, 45, 30},
};
constexpr uint32_t ANATOMIES = sizeof(RANGES) / sizeof(RANGES[0]);

/** The most that the plane of a hinge may roll around the bone above it, as cosine and sine. */
typedef struct Roll {
    float cosine;
    float sine;
} Roll;
/* An upper arm rolls far, by 75 degrees here, and a thigh by 40. */
constexpr Roll ELBOW_ROLL = {0.25881905f, 0.96592583f};
constexpr Roll KNEE_ROLL = {0.76604444f, 0.64278761f};

/** Three axes at right angles, x cross y is z. */
typedef struct Axes {
    MoTechVec3 x;
    MoTechVec3 y;
    MoTechVec3 z;
} Axes;

/** True when every component is finite. */
static bool finite3(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

/** True for a finite vector of length 1. */
static bool unit3(MoTechVec3 v) {
    return finite3(v) && fabsf(motech_vec3_dot(v, v) - 1.0f) <= UNIT_TOLERANCE;
}

/** True for a finite place with a rotation of length 1. */
static bool pose_ok(const MoTechPose *pose) {
    return finite3(pose->position) &&
           fabsf(motech_quat_dot(pose->rotation, pose->rotation) - 1.0f) <= UNIT_TOLERANCE;
}

/** True for two unit vectors at right angles. */
static bool square(MoTechVec3 a, MoTechVec3 b) {
    return unit3(a) && unit3(b) && fabsf(motech_vec3_dot(a, b)) <= SQUARE_MOST;
}

/** The part of a vector at right angles to a unit axis. */
static MoTechVec3 beside(MoTechVec3 v, MoTechVec3 axis) {
    return motech_vec3_sub(v, motech_vec3_scale(axis, motech_vec3_dot(v, axis)));
}

/** The opposite of a vector. */
static MoTechVec3 against(MoTechVec3 v) {
    return motech_vec3_scale(v, -1.0f);
}

/** An axis of a joint frame in the space of its body. */
static MoTechVec3 axis_of(const MoTechPose *frame, MoTechVec3 axis) {
    return motech_quat_rotate(frame->rotation, axis);
}

/** The rotation that takes the x, y and z axis to three axes. */
static MoTechQuat rotation_of(const Axes *a) {
    float trace = a->x.x + a->y.y + a->z.z;
    MoTechQuat q;
    if (trace > 0.0f) {
        q = motech_quat(a->y.z - a->z.y, a->z.x - a->x.z, a->x.y - a->y.x, trace + 1.0f);
    } else if (a->x.x >= a->y.y && a->x.x >= a->z.z) {
        q = motech_quat(1.0f + a->x.x - a->y.y - a->z.z, a->x.y + a->y.x, a->z.x + a->x.z,
                        a->y.z - a->z.y);
    } else if (a->y.y >= a->z.z) {
        q = motech_quat(a->x.y + a->y.x, 1.0f + a->y.y - a->x.x - a->z.z, a->y.z + a->z.y,
                        a->z.x - a->x.z);
    } else {
        q = motech_quat(a->z.x + a->x.z, a->y.z + a->z.y, 1.0f + a->z.z - a->x.x - a->y.y,
                        a->x.y - a->y.x);
    }
    return motech_quat_normalize(q);
}

/** The shortest turn from one unit vector to another. Opposite ones turn around a given axis. */
static MoTechQuat turn_between(MoTechVec3 from, MoTechVec3 to, MoTechVec3 around) {
    float w = 1.0f + motech_vec3_dot(from, to);
    if (w < OPPOSITE) {
        return motech_quat(around.x, around.y, around.z, 0.0f);
    }
    MoTechVec3 axis = motech_vec3_cross(from, to);
    return motech_quat_normalize(motech_quat(axis.x, axis.y, axis.z, w));
}

int motech_joint_range(uint32_t anatomy, MoTechJointRange *range) {
    if (!range || anatomy == 0 || anatomy >= ANATOMIES) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechJointRange *r = &RANGES[anatomy];
    *range = (MoTechJointRange){r->kind,
                                r->bend_back * DEGREE,
                                r->bend_most * DEGREE,
                                r->side_in * DEGREE,
                                r->side_out * DEGREE,
                                r->twist * DEGREE};
    return MOTECH_OK;
}

/** Writes the directions of a joint below a shoulder or a hip. */
static void limb_stance(const MoTechTrunk *trunk, MoTechVec3 parent_bone, MoTechJointPlace *place) {
    MoTechQuat turn = turn_between(against(trunk->up), parent_bone, trunk->out);
    MoTechVec3 front = motech_quat_rotate(turn, trunk->front);
    front = motech_vec3_normalize(beside(front, parent_bone));
    bool foot = place->anatomy == MOTECH_ANATOMY_ANKLE &&
                motech_vec3_dot(place->bone, front) > motech_vec3_dot(place->bone, parent_bone);
    place->along = parent_bone;
    place->bend = place->anatomy == MOTECH_ANATOMY_KNEE ? against(front) : front;
    if (foot) { /* it points to the front. A skeleton without one goes on along the shin */
        place->along = front;
        place->bend = against(parent_bone);
    }
}

/** Writes the directions of a joint of the trunk itself. False for one below a shoulder or a hip.
 */
static bool trunk_stance(const MoTechTrunk *trunk, MoTechJointPlace *place) {
    switch (place->anatomy) {
    case MOTECH_ANATOMY_SPINE:
    case MOTECH_ANATOMY_NECK:
        place->along = trunk->up;
        place->bend = trunk->front;
        return true;
    case MOTECH_ANATOMY_CLAVICLE:
        place->along = trunk->out;
        place->bend = trunk->front;
        return true;
    case MOTECH_ANATOMY_SHOULDER:
    case MOTECH_ANATOMY_HIP:
        place->along = against(trunk->up);
        place->bend = trunk->front;
        return true;
    case MOTECH_ANATOMY_TAIL:
        place->along = against(trunk->front);
        place->bend = trunk->up;
        return true;
    default:
        return false;
    }
}

/** True for a trunk of three unit axes at right angles. */
static bool trunk_ok(const MoTechTrunk *trunk) {
    return square(trunk->out, trunk->up) && square(trunk->up, trunk->front) &&
           square(trunk->out, trunk->front);
}

int motech_joint_stance(const MoTechTrunk *trunk, MoTechVec3 parent_bone, MoTechJointPlace *place) {
    MoTechJointRange range;
    bool known = trunk && place && motech_joint_range(place->anatomy, &range) == MOTECH_OK;
    if (!known || !trunk_ok(trunk) || !unit3(place->bone)) {
        return MOTECH_ERR_INVALID;
    }
    if (!trunk_stance(trunk, place)) {
        if (!unit3(parent_bone)) {
            return MOTECH_ERR_INVALID;
        }
        limb_stance(trunk, parent_bone, place);
    }
    place->out = trunk->out;
    return MOTECH_OK;
}

/** The frame of a joint as one of its bodies sees it. */
static MoTechPose frame_in(const MoTechPose *body, MoTechVec3 pivot, const Axes *axes) {
    MoTechQuat back = motech_quat_inverse(body->rotation);
    MoTechQuat turn = motech_quat_mul(back, rotation_of(axes));
    return (MoTechPose){motech_quat_rotate(back, motech_vec3_sub(pivot, body->position)),
                        motech_quat_normalize(turn)};
}

/** The axes of a hinge on a bone. The y axis is null when the bone is too far out of the plane. */
static Axes hinge_axes(MoTechVec3 axis, MoTechVec3 bone) {
    MoTechVec3 y = beside(bone, axis);
    if (!(motech_vec3_length(y) >= ALONG_LEAST)) {
        return (Axes){axis, {0, 0, 0}, {0, 0, 0}};
    }
    y = motech_vec3_normalize(y);
    return (Axes){axis, y, motech_vec3_cross(axis, y)};
}

/** The axes of a ball on its bone, without a twist. */
static Axes ball_axes(const Axes *parent, MoTechVec3 bone) {
    MoTechQuat turn = turn_between(parent->x, bone, parent->z);
    return (Axes){motech_quat_rotate(turn, parent->x), motech_quat_rotate(turn, parent->y),
                  motech_quat_rotate(turn, parent->z)};
}

/** True when the poses are finite and the bend is at right angles to the bone. */
static bool place_ok(const MoTechJointPlace *place) {
    bool posed = pose_ok(&place->parent) && pose_ok(&place->child) && finite3(place->pivot);
    bool aimed = square(place->along, place->bend) && unit3(place->out);
    return posed && aimed && unit3(place->bone);
}

int motech_joint_bind(const MoTechJointPlace *place, MoTechRagdollJoint *joint) {
    MoTechJointRange range;
    bool known = place && joint && motech_joint_range(place->anatomy, &range) == MOTECH_OK;
    if (!known || !place_ok(place)) {
        return MOTECH_ERR_INVALID;
    }
    bool hinge = range.kind == MOTECH_JOINT_HINGE;
    MoTechVec3 bend = motech_vec3_normalize(beside(place->bend, place->along));
    MoTechVec3 side = motech_vec3_cross(place->along, bend);
    Axes parent = hinge ? (Axes){side, place->along, bend} : (Axes){place->along, bend, side};
    Axes child = hinge ? hinge_axes(side, place->bone) : ball_axes(&parent, place->bone);
    if (!unit3(child.y)) {
        return MOTECH_ERR_INVALID;
    }
    bool out_is_z = motech_vec3_dot(place->out, side) >= 0.0f;
    joint->kind = range.kind;
    joint->anatomy = place->anatomy;
    joint->parent_frame = frame_in(&place->parent, place->pivot, &parent);
    joint->child_frame = frame_in(&place->child, place->pivot, &child);
    joint->bend = motech_quat_rotate(motech_quat_inverse(place->parent.rotation), bend);
    joint->bend_min = -range.bend_back;
    joint->bend_max = range.bend_most;
    joint->side_min = out_is_z ? -range.side_in : -range.side_out;
    joint->side_max = out_is_z ? range.side_out : range.side_in;
    joint->twist = range.twist;
    return MOTECH_OK;
}

/** The roll that a hinge allows. */
static Roll roll_of(uint32_t anatomy) {
    return anatomy == MOTECH_ANATOMY_ELBOW ? ELBOW_ROLL : KNEE_ROLL;
}

/** The way a limb bends in a pose, no farther from the way it was bound than its roll allows. A
 * limb that is nearly straight or bent backwards says nothing, so it keeps the bound way. */
static MoTechVec3 shown_bend(const MoTechRagdollJoint *joint, MoTechVec3 along, MoTechVec3 bone) {
    MoTechVec3 aside = beside(bone, along);
    float sine = motech_vec3_length(aside);
    float forward = motech_vec3_dot(aside, joint->bend);
    if (sine < BENT_SINE || forward < 0.0f) {
        return joint->bend;
    }
    const Roll most = roll_of(joint->anatomy);
    if (forward >= most.cosine * sine) {
        return motech_vec3_scale(aside, 1.0f / sine);
    }
    MoTechVec3 rolled = motech_vec3_normalize(beside(aside, joint->bend));
    return motech_vec3_normalize(motech_vec3_add(motech_vec3_scale(joint->bend, most.cosine),
                                                 motech_vec3_scale(rolled, most.sine)));
}

int motech_joint_settle(const MoTechPose *parent, const MoTechPose *child,
                        MoTechRagdollJoint *joint) {
    bool given = parent && child && joint;
    if (!given || !pose_ok(parent) || !pose_ok(child)) {
        return MOTECH_ERR_INVALID;
    }
    if (joint->kind != MOTECH_JOINT_HINGE) {
        return MOTECH_OK;
    }
    /* all as the parent sees it, where the hinge was bound */
    MoTechQuat turn = motech_quat_mul(motech_quat_inverse(parent->rotation), child->rotation);
    MoTechVec3 bone = axis_of(&joint->child_frame, motech_vec3(0, 1, 0));
    MoTechVec3 along = axis_of(&joint->parent_frame, motech_vec3(0, 1, 0));
    MoTechVec3 bend = shown_bend(joint, along, motech_quat_rotate(turn, bone));
    MoTechVec3 axis = motech_vec3_normalize(motech_vec3_cross(along, bend));
    Axes upper = {axis, along, motech_vec3_cross(axis, along)};
    Axes lower = hinge_axes(motech_quat_rotate(motech_quat_inverse(turn), axis), bone);
    if (!unit3(lower.y)) {
        return MOTECH_OK;
    }
    joint->bend = upper.z;
    joint->parent_frame.rotation = rotation_of(&upper);
    joint->child_frame.rotation = rotation_of(&lower);
    return MOTECH_OK;
}

/** True when a value lies from 0 to a reach. A NaN fails. */
static bool within(float value, float reach) {
    return value >= 0.0f && value <= reach + LIMIT_TOLERANCE;
}

/** True when the limits hold the straight limb and stay within the reach of the anatomy. */
static bool limits_ok(const MoTechRagdollJoint *joint, const MoTechJointRange *range) {
    bool bends =
        within(-joint->bend_min, range->bend_back) && within(joint->bend_max, range->bend_most);
    bool turns = joint->bend_max - joint->bend_min >= BEND_LEAST;
    float low = -joint->side_min;
    float high = joint->side_max;
    bool sides = within(low, range->side_out) && within(high, range->side_out);
    sides = sides && fminf(low, high) <= range->side_in + LIMIT_TOLERANCE;
    bool rolls = bends && within(joint->twist, range->twist);
    return rolls && turns && sides;
}

/** True when the body lies on the far side of its joint, though maybe beside its bone, and the
 * parent frame flexes the bone towards bend. */
static bool frames_ok(const MoTechRagdollJoint *joint) {
    bool hinge = joint->kind == MOTECH_JOINT_HINGE;
    MoTechVec3 along = hinge ? motech_vec3(0, 1, 0) : motech_vec3(1, 0, 0);
    MoTechVec3 flex = hinge ? motech_vec3(0, 0, 1) : motech_vec3(0, 1, 0);
    MoTechVec3 middle = against(joint->child_frame.position);
    float beyond = motech_vec3_dot(axis_of(&joint->child_frame, along), middle);
    float flexes = motech_vec3_dot(axis_of(&joint->parent_frame, flex), joint->bend);
    bool aimed = unit3(joint->bend) && flexes >= BEND_COSINE;
    return aimed && beyond > 0.0f;
}

/** True when a hinge goes on from the limb it hangs on and flexes the way that limb allows. */
static bool hangs_right(const MoTechRagdollJoint *joints, size_t index) {
    const MoTechRagdollJoint *joint = &joints[index];
    if (joint->kind != MOTECH_JOINT_HINGE) {
        return true;
    }
    bool elbow = joint->anatomy == MOTECH_ANATOMY_ELBOW;
    uint32_t wanted = elbow ? MOTECH_ANATOMY_SHOULDER : MOTECH_ANATOMY_HIP;
    const MoTechRagdollJoint *upper = &joints[joint->parent];
    if (joint->parent < 1 || upper->anatomy != wanted) {
        return false;
    }
    MoTechVec3 bone = axis_of(&upper->child_frame, motech_vec3(1, 0, 0));
    MoTechVec3 front = axis_of(&upper->child_frame, motech_vec3(0, 1, 0));
    MoTechVec3 straight = axis_of(&joint->parent_frame, motech_vec3(0, 1, 0));
    float forward = motech_vec3_dot(joint->bend, front);
    float least = roll_of(joint->anatomy).cosine - SQUARE_MOST;
    bool flexes = (elbow ? forward : -forward) >= least;
    return flexes && motech_vec3_dot(straight, bone) >= ALONG_LEAST;
}

int motech_joint_check(const MoTechRagdollJoint *joints, size_t index) {
    MoTechJointRange range;
    if (!joints || index == 0 || motech_joint_range(joints[index].anatomy, &range) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechRagdollJoint *joint = &joints[index];
    bool placed = joint->parent >= 0 && (size_t)joint->parent < index;
    bool framed = placed && pose_ok(&joint->parent_frame) && pose_ok(&joint->child_frame);
    bool shaped = framed && joint->kind == range.kind;
    shaped = shaped && limits_ok(joint, &range);
    bool right = shaped && frames_ok(joint) && hangs_right(joints, index);
    return right ? MOTECH_OK : MOTECH_ERR_INVALID;
}

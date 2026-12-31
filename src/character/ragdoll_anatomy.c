#include "motech/ragdoll_anatomy.h"

#include "physics_math.h"

constexpr float DEGREE = 3.14159265358979323846f / 180.0f;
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

constexpr MoTechVec3 X_AXIS = {1.0f, 0.0f, 0.0f};
constexpr MoTechVec3 Y_AXIS = {0.0f, 1.0f, 0.0f};
constexpr MoTechVec3 Z_AXIS = {0.0f, 0.0f, 1.0f};

/** A direction of a trunk, or of a limb that a trunk is carried along to. */
typedef enum Way : uint8_t { WAY_OUT, WAY_UP, WAY_DOWN, WAY_FRONT, WAY_BACK } Way;

/** One joint of a body. */
typedef struct Joint {
    MoTechJointRange reach; /* in degrees */
    bool carried;           /* its trunk goes with the bone above it */
    Way along;              /* the straight bone */
    Way flex;               /* where the bone goes as the joint bends */
} Joint;

/* The reach of each joint is its kind, then back, bend, in, out and twist. A carried trunk has the
 * bone above the joint for its down. */
constexpr Joint JOINTS[] = {
    [MOTECH_ANATOMY_SPINE] = {{MOTECH_JOINT_BALL, 20, 40, 30, 30, 30}, false, WAY_UP, WAY_FRONT},
    [MOTECH_ANATOMY_NECK] = {{MOTECH_JOINT_BALL, 45, 45, 40, 40, 60}, false, WAY_UP, WAY_FRONT},
    [MOTECH_ANATOMY_CLAVICLE] = {{MOTECH_JOINT_BALL, 20, 20, 15, 15, 15},
                                 false,
                                 WAY_OUT,
                                 WAY_FRONT},
    [MOTECH_ANATOMY_SHOULDER] = {{MOTECH_JOINT_BALL, 50, 160, 45, 120, 80},
                                 false,
                                 WAY_DOWN,
                                 WAY_FRONT},
    [MOTECH_ANATOMY_ELBOW] = {{MOTECH_JOINT_HINGE, 3, 155, 0, 0, 0}, true, WAY_DOWN, WAY_FRONT},
    [MOTECH_ANATOMY_WRIST] = {{MOTECH_JOINT_BALL, 60, 70, 25, 25, 80}, true, WAY_DOWN, WAY_FRONT},
    [MOTECH_ANATOMY_HIP] = {{MOTECH_JOINT_BALL, 20, 125, 30, 60, 45}, false, WAY_DOWN, WAY_FRONT},
    [MOTECH_ANATOMY_KNEE] = {{MOTECH_JOINT_HINGE, 3, 155, 0, 0, 0}, true, WAY_DOWN, WAY_BACK},
    [MOTECH_ANATOMY_ANKLE] = {{MOTECH_JOINT_BALL, 45, 20, 20, 20, 20}, true, WAY_DOWN, WAY_FRONT},
    [MOTECH_ANATOMY_TAIL] = {{MOTECH_JOINT_BALL, 45, 45, 45, 45, 30}, false, WAY_BACK, WAY_UP},
};
constexpr uint32_t ANATOMIES = sizeof JOINTS / sizeof JOINTS[0];

/** What a hinge asks of the limb above it. */
typedef struct Hinge {
    uint32_t hangs_on; /* the anatomy of the joint above */
    float front;       /* 1 when it flexes to the front of that limb and -1 to its back */
    /* The most that its plane may roll around the bone above it, as cosine and sine. */
    float roll_cosine;
    float roll_sine;
} Hinge;
/* An upper arm rolls far, by 75 degrees here, and a thigh by 40. */
constexpr Hinge ELBOW = {MOTECH_ANATOMY_SHOULDER, 1.0f, 0.25881905f, 0.96592583f};
constexpr Hinge KNEE = {MOTECH_ANATOMY_HIP, -1.0f, 0.76604444f, 0.64278761f};

/** The hinge of an elbow or a knee. */
static const Hinge *hinge_of(uint32_t anatomy) {
    return anatomy == MOTECH_ANATOMY_ELBOW ? &ELBOW : &KNEE;
}

/** Three axes at right angles, x cross y is z. */
typedef struct Axes {
    MoTechVec3 x;
    MoTechVec3 y;
    MoTechVec3 z;
} Axes;

/** True for a finite vector of length 1. */
static bool unit3(MoTechVec3 v) {
    return finite3(v) && fabsf(motech_vec3_dot(v, v) - 1.0f) <= UNIT_TOLERANCE;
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

/** The straight bone in a frame of a joint: y for a hinge, which turns about x, and x for a ball.
 */
static MoTechVec3 along_of(const MoTechPose *frame, uint32_t kind) {
    return motech_quat_rotate(frame->rotation, kind == MOTECH_JOINT_HINGE ? Y_AXIS : X_AXIS);
}

/** The way a bone flexes in a frame of a joint, the axis after the one along the bone. */
static MoTechVec3 flex_of(const MoTechPose *frame, uint32_t kind) {
    return motech_quat_rotate(frame->rotation, kind == MOTECH_JOINT_HINGE ? Z_AXIS : Y_AXIS);
}

/** The rotation that takes the x, y and z axis to three axes. The largest part comes first, so no
 * root is taken of a small number. */
static MoTechQuat rotation_of(const Axes *a) {
    const float trace = a->x.x + a->y.y + a->z.z;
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
    const float w = 1.0f + motech_vec3_dot(from, to);
    if (w < OPPOSITE) {
        return motech_quat(around.x, around.y, around.z, 0.0f);
    }
    const MoTechVec3 axis = motech_vec3_cross(from, to);
    return motech_quat_normalize(motech_quat(axis.x, axis.y, axis.z, w));
}

/** The joint of an anatomy, or null for none. */
static const Joint *joint_of(uint32_t anatomy) {
    return anatomy > 0 && anatomy < ANATOMIES ? &JOINTS[anatomy] : nullptr;
}

int motech_joint_range(uint32_t anatomy, MoTechJointRange *range) {
    const Joint *joint = joint_of(anatomy);
    if (!range || !joint) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechJointRange *reach = &joint->reach;
    *range = (MoTechJointRange){.kind = reach->kind,
                                .bend_back = reach->bend_back * DEGREE,
                                .bend_most = reach->bend_most * DEGREE,
                                .side_in = reach->side_in * DEGREE,
                                .side_out = reach->side_out * DEGREE,
                                .twist = reach->twist * DEGREE};
    return MOTECH_OK;
}

/* ---- where a joint points ---- */

/** A direction of a trunk. */
static MoTechVec3 way_of(const MoTechTrunk *trunk, Way way) {
    switch (way) {
    case WAY_OUT:
        return trunk->out;
    case WAY_UP:
        return trunk->up;
    case WAY_DOWN:
        return against(trunk->up);
    case WAY_FRONT:
        return trunk->front;
    case WAY_BACK:
    default:
        return against(trunk->front);
    }
}

/** The trunk after the shortest turn that takes its down to a bone. */
static MoTechTrunk carried_to(const MoTechTrunk *trunk, MoTechVec3 bone) {
    const MoTechQuat turn = turn_between(against(trunk->up), bone, trunk->out);
    const MoTechVec3 front = motech_quat_rotate(turn, trunk->front);
    return (MoTechTrunk){.out = trunk->out,
                         .up = against(bone),
                         .front = motech_vec3_normalize(beside(front, bone))};
}

/** True for a trunk of three unit axes at right angles. */
static bool trunk_ok(const MoTechTrunk *trunk) {
    return square(trunk->out, trunk->up) && square(trunk->up, trunk->front) &&
           square(trunk->out, trunk->front);
}

int motech_joint_stance(const MoTechTrunk *trunk, MoTechVec3 parent_bone, MoTechJointPlace *place) {
    const Joint *joint = place ? joint_of(place->anatomy) : nullptr;
    if (!trunk || !joint || !trunk_ok(trunk)) {
        return MOTECH_ERR_INVALID;
    }
    const bool hung = !joint->carried || unit3(parent_bone);
    if (!hung || !unit3(place->bone)) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechTrunk limb = joint->carried ? carried_to(trunk, parent_bone) : *trunk;
    /* A foot points to the front. A skeleton without one goes on along the shin. */
    const bool foot =
        place->anatomy == MOTECH_ANATOMY_ANKLE &&
        motech_vec3_dot(place->bone, limb.front) > motech_vec3_dot(place->bone, parent_bone);
    place->along = way_of(&limb, foot ? WAY_FRONT : joint->along);
    place->bend = way_of(&limb, foot ? WAY_UP : joint->flex);
    place->out = trunk->out;
    return MOTECH_OK;
}

/* ---- the frames of a joint ---- */

/** The frame of a joint as one of its bodies sees it. */
static MoTechPose frame_in(const MoTechPose *body, MoTechVec3 pivot, const Axes *axes) {
    const MoTechQuat back = motech_quat_inverse(body->rotation);
    return (MoTechPose){
        .position = motech_quat_rotate(back, motech_vec3_sub(pivot, body->position)),
        .rotation = motech_quat_normalize(motech_quat_mul(back, rotation_of(axes)))};
}

/** Finds the axes of a hinge on a bone. False when the bone is too far out of the plane. */
static bool hinge_axes(MoTechVec3 axis, MoTechVec3 bone, Axes *axes) {
    const MoTechVec3 flat = beside(bone, axis);
    if (!(motech_vec3_length(flat) >= ALONG_LEAST)) {
        return false;
    }
    const MoTechVec3 y = motech_vec3_normalize(flat);
    *axes = (Axes){axis, y, motech_vec3_cross(axis, y)};
    return true;
}

/** The axes of a ball on its bone, without a twist. */
static Axes ball_axes(const Axes *parent, MoTechVec3 bone) {
    const MoTechQuat turn = turn_between(parent->x, bone, parent->z);
    return (Axes){motech_quat_rotate(turn, parent->x), motech_quat_rotate(turn, parent->y),
                  motech_quat_rotate(turn, parent->z)};
}

/** True when the poses are finite and the bend is at right angles to the bone. */
static bool place_ok(const MoTechJointPlace *place) {
    const bool posed = pose_ok(&place->parent) && pose_ok(&place->child) && finite3(place->pivot);
    const bool aimed = square(place->along, place->bend) && unit3(place->out);
    return posed && aimed && unit3(place->bone);
}

int motech_joint_bind(const MoTechJointPlace *place, MoTechRagdollJoint *joint) {
    MoTechJointRange range;
    if (!place || !joint || motech_joint_range(place->anatomy, &range) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    if (!place_ok(place)) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechVec3 along = place->along;
    const MoTechVec3 bend = motech_vec3_normalize(beside(place->bend, along));
    const MoTechVec3 side = motech_vec3_cross(along, bend);
    Axes parent = {along, bend, side};
    Axes child;
    if (range.kind == MOTECH_JOINT_HINGE) {
        parent = (Axes){side, along, bend};
        if (!hinge_axes(side, place->bone, &child)) {
            return MOTECH_ERR_INVALID;
        }
    } else {
        child = ball_axes(&parent, place->bone);
    }
    const bool out_is_side = motech_vec3_dot(place->out, side) >= 0.0f;
    joint->kind = range.kind;
    joint->anatomy = place->anatomy;
    joint->parent_frame = frame_in(&place->parent, place->pivot, &parent);
    joint->child_frame = frame_in(&place->child, place->pivot, &child);
    joint->bend = motech_quat_rotate(motech_quat_inverse(place->parent.rotation), bend);
    joint->bend_min = -range.bend_back;
    joint->bend_max = range.bend_most;
    joint->side_min = -(out_is_side ? range.side_in : range.side_out);
    joint->side_max = out_is_side ? range.side_out : range.side_in;
    joint->twist = range.twist;
    return MOTECH_OK;
}

/** The way a limb bends in a pose, no farther from the way it was bound than its roll allows. A
 * limb that is nearly straight or bent backwards says nothing, so it keeps the bound way. */
static MoTechVec3 shown_bend(const MoTechRagdollJoint *joint, MoTechVec3 along, MoTechVec3 bone) {
    const MoTechVec3 aside = beside(bone, along);
    const float sine = motech_vec3_length(aside);
    const float forward = motech_vec3_dot(aside, joint->bend);
    if (sine < BENT_SINE || forward < 0.0f) {
        return joint->bend;
    }
    const Hinge *hinge = hinge_of(joint->anatomy);
    if (forward >= hinge->roll_cosine * sine) {
        return motech_vec3_scale(aside, 1.0f / sine);
    }
    const MoTechVec3 rolled = motech_vec3_normalize(beside(aside, joint->bend));
    return motech_vec3_normalize(motech_vec3_add(motech_vec3_scale(joint->bend, hinge->roll_cosine),
                                                 motech_vec3_scale(rolled, hinge->roll_sine)));
}

int motech_joint_settle(const MoTechPose *parent, const MoTechPose *child,
                        MoTechRagdollJoint *joint) {
    const bool given = parent && child && joint;
    if (!given || !pose_ok(parent) || !pose_ok(child)) {
        return MOTECH_ERR_INVALID;
    }
    if (joint->kind != MOTECH_JOINT_HINGE) {
        return MOTECH_OK;
    }
    /* All as the parent sees it, where the hinge was bound. */
    const MoTechQuat turn = motech_quat_mul(motech_quat_inverse(parent->rotation), child->rotation);
    const MoTechVec3 bone = along_of(&joint->child_frame, joint->kind);
    const MoTechVec3 along = along_of(&joint->parent_frame, joint->kind);
    const MoTechVec3 bend = shown_bend(joint, along, motech_quat_rotate(turn, bone));
    const MoTechVec3 axis = motech_vec3_normalize(motech_vec3_cross(along, bend));
    const Axes upper = {axis, along, motech_vec3_cross(axis, along)};
    Axes lower;
    if (hinge_axes(motech_quat_rotate(motech_quat_inverse(turn), axis), bone, &lower)) {
        joint->bend = upper.z;
        joint->parent_frame.rotation = rotation_of(&upper);
        joint->child_frame.rotation = rotation_of(&lower);
    }
    return MOTECH_OK;
}

/* ---- the check ---- */

/** True when the limits hold the straight limb and stay within the reach of the anatomy. */
static bool limits_ok(const MoTechRagdollJoint *joint, const MoTechJointRange *range) {
    const float low = -joint->side_min;
    const float high = joint->side_max;
    const struct {
        float value, reach;
    } limits[] = {{-joint->bend_min, range->bend_back},
                  {joint->bend_max, range->bend_most},
                  {low, range->side_out},
                  {high, range->side_out},
                  {fminf(low, high), range->side_in},
                  {joint->twist, range->twist}};
    bool within = joint->bend_max - joint->bend_min >= BEND_LEAST;
    for (size_t i = 0; i < sizeof limits / sizeof limits[0]; i++) {
        /* a NaN fails */
        within = within && limits[i].value >= 0.0f;
        within = within && limits[i].value <= limits[i].reach + LIMIT_TOLERANCE;
    }
    return within;
}

/** True when the body lies on the far side of its joint, though maybe beside its bone, and the
 * parent frame flexes the bone towards bend. */
static bool frames_ok(const MoTechRagdollJoint *joint) {
    const MoTechVec3 middle = against(joint->child_frame.position);
    const float beyond = motech_vec3_dot(along_of(&joint->child_frame, joint->kind), middle);
    const float flexes = motech_vec3_dot(flex_of(&joint->parent_frame, joint->kind), joint->bend);
    return unit3(joint->bend) && flexes >= BEND_COSINE && beyond > 0.0f;
}

/** True when a hinge goes on from the limb it hangs on and flexes the way that limb allows. */
static bool hangs_right(const MoTechRagdollJoint *joints, size_t index) {
    const MoTechRagdollJoint *joint = &joints[index];
    if (joint->kind != MOTECH_JOINT_HINGE) {
        return true;
    }
    const Hinge *hinge = hinge_of(joint->anatomy);
    const MoTechRagdollJoint *upper = &joints[joint->parent];
    if (joint->parent < 1 || upper->anatomy != hinge->hangs_on) {
        return false;
    }
    const MoTechVec3 bone = along_of(&upper->child_frame, upper->kind);
    const MoTechVec3 front = flex_of(&upper->child_frame, upper->kind);
    const MoTechVec3 straight = along_of(&joint->parent_frame, joint->kind);
    return hinge->front * motech_vec3_dot(joint->bend, front) >= hinge->roll_cosine - SQUARE_MOST &&
           motech_vec3_dot(straight, bone) >= ALONG_LEAST;
}

int motech_joint_check(const MoTechRagdollJoint *joints, size_t index) {
    MoTechJointRange range;
    if (!joints || index == 0 || motech_joint_range(joints[index].anatomy, &range) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechRagdollJoint *joint = &joints[index];
    if (joint->parent < 0 || (size_t)joint->parent >= index || joint->kind != range.kind) {
        return MOTECH_ERR_INVALID;
    }
    const bool framed = pose_ok(&joint->parent_frame) && pose_ok(&joint->child_frame);
    const bool shaped = framed && limits_ok(joint, &range) && frames_ok(joint);
    return shaped && hangs_right(joints, index) ? MOTECH_OK : MOTECH_ERR_INVALID;
}

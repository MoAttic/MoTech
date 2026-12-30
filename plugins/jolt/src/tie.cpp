#include "world.h"

#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>

#include <algorithm>

/*
 * The joints between any two bodies. The code calls such a joint a tie, since a joint of a ragdoll
 * is another thing here.
 */

namespace motech_jolt {

namespace {

/** A tie holds only bodies and values in these ranges. Past them the solver turns bodies into NaN.
 * A tank of 60 tons with a wheel of 50 kilograms fits. */
constexpr float TIED_MASS_LEAST = 0.1f;
constexpr float TIED_MASS_MOST = 1.0e6f;
constexpr float TIED_EXTENT_LEAST = 0.02f;
constexpr float TIED_EXTENT_MOST = 200.0f;
constexpr float TIE_REACH_MOST = 1000.0f; /* of an anchor, and of a slider to either side */
constexpr float TIE_SPEED_MOST = 1.0e4f;
constexpr float TIE_FORCE_MOST = 1.0e12f;
/** The drive of a tie torn farther apart than this is limp until the solver has closed the gap. */
constexpr float TIE_TORN_MOST = 1.0f;

/** The group of every tied body. No ragdoll has it, since the id of one is above 0. */
constexpr JPH::CollisionGroup::GroupID TIED_GROUP = 0;

/** The name of a pair of body slots, the same for both orders. */
uint64_t pair_name(uint32_t a, uint32_t b) {
    return (static_cast<uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
}

/** True when a tie can hold a body that would be built like this. */
bool body_holds(const MoTechPhysicsWorld &world, const MoTechBodyDesc &desc) {
    if (desc.motion != MOTECH_MOTION_FREE) {
        return true;
    }
    const JPH::ShapeRefC shape = make_shape(world, desc);
    if (shape == nullptr || !(desc.mass >= TIED_MASS_LEAST && desc.mass <= TIED_MASS_MOST)) {
        return false;
    }
    const JPH::Vec3 half = shape->GetLocalBounds().GetExtent();
    return half.ReduceMin() >= TIED_EXTENT_LEAST && half.ReduceMax() <= TIED_EXTENT_MOST;
}

/** The axes and the anchor of a frame, as the engine wants them around the center of mass. */
struct Anchor {
    JPH::RVec3 point;
    JPH::Vec3 axis;
    JPH::Vec3 normal;
};

/** Moves a frame from the origin of its body to the center of mass. */
Anchor anchor_of(const JPH::Body &body, const MoTechPose &frame) {
    const JPH::Quat turn = to_jolt(frame.rotation).Normalized();
    return {JPH::RVec3(to_jolt(frame.position) - body.GetShape()->GetCenterOfMass()),
            turn.RotateAxisX(), turn.RotateAxisY()};
}

/** Creates the constraint of the engine for a tie. */
JPH::TwoBodyConstraint *make_constraint(const MoTechBodyJointDesc &desc, JPH::Body &a,
                                        JPH::Body &b) {
    const Anchor one = anchor_of(a, desc.frame_a);
    const Anchor two = anchor_of(b, desc.frame_b);
    if (desc.kind == MOTECH_BODY_JOINT_FIXED) {
        JPH::FixedConstraintSettings weld;
        weld.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
        weld.mPoint1 = one.point;
        weld.mAxisX1 = one.axis;
        weld.mAxisY1 = one.normal;
        weld.mPoint2 = two.point;
        weld.mAxisX2 = two.axis;
        weld.mAxisY2 = two.normal;
        return weld.Create(a, b);
    }
    if (desc.kind == MOTECH_BODY_JOINT_HINGE) {
        JPH::HingeConstraintSettings hinge;
        hinge.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
        hinge.mPoint1 = one.point;
        hinge.mHingeAxis1 = one.axis;
        hinge.mNormalAxis1 = one.normal;
        hinge.mPoint2 = two.point;
        hinge.mHingeAxis2 = two.axis;
        hinge.mNormalAxis2 = two.normal;
        hinge.mLimitsMin = desc.min;
        hinge.mLimitsMax = desc.max;
        hinge.mMaxFrictionTorque = desc.friction;
        return hinge.Create(a, b);
    }
    JPH::SliderConstraintSettings slider;
    slider.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
    slider.mPoint1 = one.point;
    slider.mSliderAxis1 = one.axis;
    slider.mNormalAxis1 = one.normal;
    slider.mPoint2 = two.point;
    slider.mSliderAxis2 = two.axis;
    slider.mNormalAxis2 = two.normal;
    slider.mLimitsMin = desc.min;
    slider.mLimitsMax = desc.max;
    slider.mMaxFrictionForce = desc.friction;
    return slider.Create(a, b);
}

/** Where the two bodies of a tie stand to each other, in the world. */
struct Stance {
    JPH::Vec3 axis; /* unit, as body a carries it */
    JPH::Vec3 arm_a;
    JPH::Vec3 arm_b;
    JPH::Vec3 gap; /* from the anchor of a to the anchor of b */
};

Stance stance_of(const TieSlot &tie) {
    const JPH::Body &a = *tie.constraint->GetBody1();
    const JPH::Body &b = *tie.constraint->GetBody2();
    const Anchor one = anchor_of(a, tie.desc.frame_a);
    const Anchor two = anchor_of(b, tie.desc.frame_b);
    const JPH::Vec3 arm_a = a.GetRotation() * JPH::Vec3(one.point);
    const JPH::Vec3 arm_b = b.GetRotation() * JPH::Vec3(two.point);
    const JPH::Vec3 way = JPH::Vec3(b.GetCenterOfMassPosition() - a.GetCenterOfMassPosition());
    return {a.GetRotation() * one.axis, arm_a, arm_b, way + arm_b - arm_a};
}

/** The state of the motor that a mode asks for. */
JPH::EMotorState motor_of(uint32_t mode) {
    switch (mode) {
    case MOTECH_BODY_DRIVE_PLACE:
        return JPH::EMotorState::Position;
    case MOTECH_BODY_DRIVE_SPEED:
        return JPH::EMotorState::Velocity;
    default:
        return JPH::EMotorState::Off;
    }
}

/** Switches the motor of a tie on as its drive asks, or off. */
void power_tie(TieSlot &tie, bool on) {
    const JPH::EMotorState state = on ? motor_of(tie.drive.mode) : JPH::EMotorState::Off;
    if (tie.desc.kind == MOTECH_BODY_JOINT_HINGE) {
        static_cast<JPH::HingeConstraint &>(*tie.constraint).SetMotorState(state);
    } else if (tie.desc.kind == MOTECH_BODY_JOINT_SLIDER) {
        static_cast<JPH::SliderConstraint &>(*tie.constraint).SetMotorState(state);
    }
}

/** Gives the two bodies of a tie the group that lets them pass through each other. */
void group_bodies(MoTechPhysicsWorld &world, const MoTechBodyJointDesc &desc) {
    for (const MoTechBodyId id : {desc.body_a, desc.body_b}) {
        const uint32_t index = index_of(id);
        world.bodies_api().SetCollisionGroup(engine_id(index, world.bodies[index].generation),
                                             JPH::CollisionGroup(world.tied, TIED_GROUP, index));
    }
}

/** Wakes a body that can move. */
void wake(MoTechPhysicsWorld &world, MoTechBodyId id) {
    const BodySlot *slot = find_slot(world.bodies, id);
    if (slot != nullptr && slot->desc.motion != MOTECH_MOTION_FIXED) {
        world.bodies_api().ActivateBody(engine_id(index_of(id), slot->generation));
    }
}

/** Unties two bodies, wakes them and frees the slot. */
void untie(MoTechPhysicsWorld &world, uint32_t index) {
    TieSlot &tie = world.ties[index];
    drop_tie(world, index);
    wake(world, tie.desc.body_a);
    wake(world, tie.desc.body_b);
    const uint32_t next = tie.generation + 1;
    tie = TieSlot{};
    tie.generation = next;
}

int joint_create(MoTechPhysicsWorld *world, const MoTechBodyJointDesc *desc,
                 MoTechBodyJointId *out) {
    const int rc = motech_body_joint_validate(desc);
    if (world == nullptr || rc != MOTECH_OK || out == nullptr) {
        return rc != MOTECH_OK ? rc : MOTECH_ERR_INVALID;
    }
    const BodySlot *a = find_slot(world->bodies, desc->body_a);
    const BodySlot *b = find_slot(world->bodies, desc->body_b);
    if (a == nullptr || b == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (a->ragdoll != 0 || b->ragdoll != 0 || !tie_fits(*world, *desc, a->desc, b->desc)) {
        return MOTECH_ERR_INVALID;
    }
    uint32_t index = 0;
    while (index < world->ties.size() && world->ties[index].used) {
        index++;
    }
    if (index == world->bodies.size()) {
        return MOTECH_ERR_FULL;
    }
    if (index == world->ties.size()) {
        world->ties.emplace_back();
    }
    TieSlot &tie = world->ties[index];
    tie.used = true;
    tie.desc = *desc;
    tie.drive = {MOTECH_BODY_DRIVE_OFF, 0.0f, 0.0f, 0.0f, 0.0f};
    build_tie(*world, index);
    wake(*world, desc->body_a);
    wake(*world, desc->body_b);
    *out = make_id(index, tie.generation);
    return MOTECH_OK;
}

int joint_destroy(MoTechPhysicsWorld *world, MoTechBodyJointId id) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (find_slot(world->ties, id) == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    untie(*world, index_of(id));
    return MOTECH_OK;
}

int joint_drive(MoTechPhysicsWorld *world, MoTechBodyJointId id,
                const MoTechBodyJointDrive *drive) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    TieSlot *tie = find_slot(world->ties, id);
    if (tie == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    MoTechBodyJointDrive next = {};
    if (motech_body_joint_drive_read(tie->desc.kind, drive, &next) != MOTECH_OK ||
        !tie_drive_fits(next)) {
        return MOTECH_ERR_INVALID;
    }
    tie->drive = next;
    apply_tie_drive(*tie);
    wake(*world, tie->desc.body_a);
    wake(*world, tie->desc.body_b);
    return MOTECH_OK;
}

int joint_state(MoTechPhysicsWorld *world, MoTechBodyJointId id, MoTechBodyJointState *out) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const TieSlot *tie = find_slot(world->ties, id);
    if (tie == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    *out = {0.0f, 0.0f};
    if (tie->desc.kind == MOTECH_BODY_JOINT_FIXED) {
        return MOTECH_OK;
    }
    const Stance stance = stance_of(*tie);
    const JPH::Body &a = *tie->constraint->GetBody1();
    const JPH::Body &b = *tie->constraint->GetBody2();
    if (tie->desc.kind == MOTECH_BODY_JOINT_HINGE) {
        const auto &hinge = static_cast<const JPH::HingeConstraint &>(*tie->constraint);
        *out = {hinge.GetCurrentAngle(),
                (b.GetAngularVelocity() - a.GetAngularVelocity()).Dot(stance.axis)};
        return MOTECH_OK;
    }
    /* the place on a that the anchor of b passes right now */
    const JPH::Vec3 speed =
        b.GetPointVelocityCOM(stance.arm_b) - a.GetPointVelocityCOM(stance.arm_a + stance.gap);
    *out = {stance.gap.Dot(stance.axis), speed.Dot(stance.axis)};
    return MOTECH_OK;
}

} // namespace

bool TiedPairs::CanCollide(const JPH::CollisionGroup &a, const JPH::CollisionGroup &b) const {
    if (a.GetGroupFilter() != this || b.GetGroupFilter() != this) {
        return true;
    }
    return !std::binary_search(names.begin(), names.end(),
                               pair_name(a.GetSubGroupID(), b.GetSubGroupID()));
}

void TiedPairs::add(uint32_t a, uint32_t b) {
    const uint64_t name = pair_name(a, b);
    names.insert(std::upper_bound(names.begin(), names.end(), name), name);
}

void TiedPairs::remove(uint32_t a, uint32_t b) {
    const uint64_t name = pair_name(a, b);
    const auto place = std::lower_bound(names.begin(), names.end(), name);
    if (place != names.end() && *place == name) {
        names.erase(place);
    }
}

bool tie_fits(const MoTechPhysicsWorld &world, const MoTechBodyJointDesc &tie,
              const MoTechBodyDesc &a, const MoTechBodyDesc &b) {
    if (a.motion != MOTECH_MOTION_FREE && b.motion != MOTECH_MOTION_FREE) {
        return false;
    }
    const float reach = std::max(motech_vec3_length(tie.frame_a.position),
                                 motech_vec3_length(tie.frame_b.position));
    if (!(reach <= TIE_REACH_MOST) || !(tie.friction <= TIE_FORCE_MOST) ||
        !(std::max(-tie.min, tie.max) <= TIE_REACH_MOST)) {
        return false;
    }
    return body_holds(world, a) && body_holds(world, b);
}

bool tie_drive_fits(const MoTechBodyJointDrive &drive) {
    if (drive.mode == MOTECH_BODY_DRIVE_OFF) {
        return true;
    }
    return std::fabs(drive.target) <= TIE_SPEED_MOST && drive.max_force <= TIE_FORCE_MOST &&
           (drive.mode == MOTECH_BODY_DRIVE_SPEED || motor_fits(drive.hertz, drive.damping_ratio));
}

bool tied_body_holds(const MoTechPhysicsWorld &world, MoTechBodyId id, const MoTechBodyDesc &desc) {
    const bool tied = std::any_of(world.ties.begin(), world.ties.end(), [id](const TieSlot &tie) {
        return tie.used && (tie.desc.body_a == id || tie.desc.body_b == id);
    });
    return !tied || body_holds(world, desc);
}

void build_tie(MoTechPhysicsWorld &world, uint32_t index) {
    TieSlot &tie = world.ties[index];
    const uint32_t a = index_of(tie.desc.body_a);
    const uint32_t b = index_of(tie.desc.body_b);
    /* the engine hands out constant bodies, but a constraint moves both */
    auto &one = const_cast<JPH::Body &>(body_at(world, a));
    auto &two = const_cast<JPH::Body &>(body_at(world, b));
    tie.constraint = make_constraint(tie.desc, one, two);
    tie.constraint->SetUserData(TIE_NAME | index);
    apply_tie_drive(tie);
    world.system.AddConstraint(tie.constraint);
    world.tied->add(a, b);
    group_bodies(world, tie.desc);
}

void apply_tie_drive(TieSlot &tie) {
    if (tie.desc.kind == MOTECH_BODY_JOINT_FIXED) {
        return;
    }
    const JPH::MotorSettings motor(tie.drive.hertz, tie.drive.damping_ratio, tie.drive.max_force,
                                   tie.drive.max_force);
    const bool speed = tie.drive.mode == MOTECH_BODY_DRIVE_SPEED;
    const float place = speed ? 0.0f : tie.drive.target;
    const float pace = speed ? tie.drive.target : 0.0f;
    if (tie.desc.kind == MOTECH_BODY_JOINT_HINGE) {
        auto &hinge = static_cast<JPH::HingeConstraint &>(*tie.constraint);
        hinge.GetMotorSettings() = motor;
        hinge.SetTargetAngle(place);
        hinge.SetTargetAngularVelocity(pace);
    } else {
        auto &slider = static_cast<JPH::SliderConstraint &>(*tie.constraint);
        slider.GetMotorSettings() = motor;
        slider.SetTargetPosition(place);
        slider.SetTargetVelocity(pace);
    }
    power_tie(tie, true);
}

void slacken_torn_ties(MoTechPhysicsWorld &world) {
    for (TieSlot &tie : world.ties) {
        if (!tie.used || tie.drive.mode == MOTECH_BODY_DRIVE_OFF) {
            continue;
        }
        /* from the state of the engine alone, so a rollback finds the same motors on */
        const Stance stance = stance_of(tie);
        const bool slides = tie.desc.kind == MOTECH_BODY_JOINT_SLIDER;
        const JPH::Vec3 along =
            slides ? stance.axis * stance.gap.Dot(stance.axis) : JPH::Vec3::sZero();
        power_tie(tie, (stance.gap - along).Length() <= TIE_TORN_MOST);
    }
}

void drop_tie(MoTechPhysicsWorld &world, uint32_t index) {
    TieSlot &tie = world.ties[index];
    world.system.RemoveConstraint(tie.constraint);
    tie.constraint = nullptr;
    world.tied->remove(index_of(tie.desc.body_a), index_of(tie.desc.body_b));
}

void untie_body(MoTechPhysicsWorld &world, MoTechBodyId id) {
    for (uint32_t i = 0; i < world.ties.size(); i++) {
        const TieSlot &tie = world.ties[i];
        if (tie.used && (tie.desc.body_a == id || tie.desc.body_b == id)) {
            untie(world, i);
        }
    }
}

void fill_tie_calls(MoTechPhysicsApi &api) {
    api.joint_create = joint_create;
    api.joint_destroy = joint_destroy;
    api.joint_drive = joint_drive;
    api.joint_state = joint_state;
}

} // namespace motech_jolt

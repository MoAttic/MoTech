#include "world.h"

#include <Jolt/Math/Trigonometry.h>
#include <Jolt/Physics/Constraints/ConstraintPart/SwingTwistConstraintPart.h>

namespace motech_jolt {

/*
 * The engine holds the limits of a joint softly. It solves the speeds of the bones, then cuts each
 * spin to the largest one of the world, and a bone that was thrown hard leaves its range by up to
 * that spin in every step. So after each step the plugin turns such a bone back itself.
 */

namespace {

/** The first three degrees past its range of a joint, in radians, are left to the engine, so a heap
 * lies still. */
constexpr float LEFT_TO_ENGINE = 0.0524f;
/** A bone that hardly moves is left to it for twice as far, in radians and radians a second. The
 * weight of a heap holds it there, and a turn in every step would keep the heap awake. */
constexpr float LEFT_WHILE_SLOW = 2.0f * LEFT_TO_ENGINE;
constexpr float SLOW = 2.0f;
/** A turn may put a bone this deep into the level, in units. It is less than a resting contact may
 * stay, so the weight on the bone does not press it deeper than that. */
constexpr float DEPTH_MOST = 0.001f;
/** A joint loses half of what it is past its range in this time, so one that starts outside eases
 * in and does not snap. */
constexpr float EASE_SECONDS = 1.0f / 240.0f;

/** Turns an angle to the nearer end of a range that it lies outside of. */
float nearest_in(float angle, float low, float high) {
    if (angle >= low && angle <= high) {
        return angle;
    }
    const float full = 2.0f * JPH::JPH_PI;
    const float to_low = angle < low ? low - angle : low + full - angle;
    const float to_high = angle > high ? angle - high : angle + full - high;
    return to_low < to_high ? low : high;
}

/** The turn of a bone as its joint sees it, brought into the range of the joint. */
JPH::Quat in_range(const JointRecord &joint, const JPH::Quat &turn) {
    JPH::Quat swing;
    JPH::Quat twist;
    if (joint.kind == MOTECH_JOINT_HINGE) {
        turn.GetSwingTwist(swing, twist);
        const JPH::Quat near = twist.EnsureWPositive();
        const float angle = 2.0f * JPH::ATan2(near.GetX(), near.GetW());
        return JPH::Quat::sRotation(JPH::Vec3::sAxisX(),
                                    nearest_in(angle, joint.bend_min, joint.bend_max));
    }
    const JPH::Quat lean = lean_of(joint);
    const float bend = 0.5f * (joint.bend_max - joint.bend_min);
    const float side = 0.5f * (joint.side_max - joint.side_min);
    JPH::SwingTwistConstraintPart cone;
    cone.SetSwingType(JPH::ESwingType::Cone);
    cone.SetLimits(-joint.twist, joint.twist, -side, side, -bend, bend);
    (lean.Conjugated() * turn).GetSwingTwist(swing, twist);
    JPH::uint clamped = 0;
    cone.ClampSwingTwist(swing, twist, clamped);
    return clamped == 0 ? turn : lean * swing * twist;
}

/** One joint that is past its range, and the way back. */
struct Turn {
    size_t bone;
    JPH::Vec3 pivot;
    JPH::Vec3 axis;
    float angle;
};

/** Which bones hang on a bone, itself included. */
uint64_t hanging_on(const RagdollSlot &slot, size_t bone) {
    uint64_t below = uint64_t{1} << bone;
    for (size_t i = bone + 1; i < slot.joints.size(); i++) {
        if ((below >> static_cast<uint32_t>(slot.joints[i].parent) & 1u) != 0) {
            below |= uint64_t{1} << i;
        }
    }
    return below;
}

/** How fast a bone goes on out of its range, in radians a second around the way back. */
float leaving(const MoTechPhysicsWorld &world, const RagdollSlot &slot, const Turn &turn) {
    const auto parent = static_cast<size_t>(slot.joints[turn.bone].parent);
    const JPH::Vec3 spin = slot_body(world, slot, turn.bone).GetAngularVelocity() -
                           slot_body(world, slot, parent).GetAngularVelocity();
    return JPH::max(0.0f, -turn.axis.Dot(spin));
}

/** True when no bone would end inside the level by a turn around a joint. */
bool turns_free(const MoTechPhysicsWorld &world, const RagdollSlot &slot, uint64_t below,
                const Turn &turn, const JPH::Quat &by) {
    for (size_t i = turn.bone; i < slot.bodies.size(); i++) {
        if ((below >> i & 1u) == 0) {
            continue;
        }
        const JPH::Body &body = slot_body(world, slot, i);
        const JPH::Vec3 arm = JPH::Vec3(body.GetCenterOfMassPosition()) - turn.pivot;
        const MoTechBodyDesc &desc = world.bodies[index_of(slot.bodies[i])].desc;
        if (depth_in_level(world, body, desc, turn.pivot + by * arm,
                           (by * body.GetRotation()).Normalized()) > DEPTH_MOST) {
            return false;
        }
    }
    return true;
}

/** Stops a bone that leaves its range and turns it back with all that hangs on it. What it went
 * out in this step is taken back whole, and what it was out before by a share. */
void turn_back(MoTechPhysicsWorld &world, const RagdollSlot &slot, const Turn &turn) {
    const float speed = leaving(world, slot, turn);
    if (speed < SLOW && turn.angle < LEFT_WHILE_SLOW) {
        return;
    }
    const float past = turn.angle - LEFT_TO_ENGINE;
    const float fresh = JPH::min(past, speed * world.dt);
    const float share = world.dt / (world.dt + EASE_SECONDS);
    const JPH::Quat by = JPH::Quat::sRotation(turn.axis, fresh + (past - fresh) * share);
    const uint64_t below = hanging_on(slot, turn.bone);
    if (!turns_free(world, slot, below, turn, by)) {
        return; /* the contact and the joint settle it in the engine */
    }
    const JPH::Vec3 spin = turn.axis * speed;
    JPH::BodyInterface &api = world.bodies_api();
    for (size_t i = turn.bone; i < slot.bodies.size(); i++) {
        if ((below >> i & 1u) == 0) {
            continue;
        }
        const JPH::Body &body = slot_body(world, slot, i);
        const JPH::Vec3 arm = JPH::Vec3(body.GetCenterOfMassPosition()) - turn.pivot;
        api.SetLinearAndAngularVelocity(body.GetID(), body.GetLinearVelocity() + spin.Cross(arm),
                                        body.GetAngularVelocity() + spin);
        api.SetPositionAndRotation(body.GetID(), JPH::RVec3(turn.pivot + by * arm),
                                   (by * body.GetRotation()).Normalized(),
                                   JPH::EActivation::DontActivate);
    }
}

/** Finds how far a joint is past its range. False when it is within, or so near that the engine
 * holds it. */
bool past_range(const MoTechPhysicsWorld &world, const RagdollSlot &slot, size_t bone, Turn &out) {
    const JointRecord &joint = slot.joints[bone];
    const JPH::Body &upper = slot_body(world, slot, static_cast<size_t>(joint.parent));
    const JPH::Body &lower = slot_body(world, slot, bone);
    const JPH::Quat frame = upper.GetRotation() * to_jolt(joint.parent_frame.rotation);
    const JPH::Quat held = lower.GetRotation() * to_jolt(joint.child_frame.rotation);
    const JPH::Quat turn = (frame.Conjugated() * held).Normalized();
    const JPH::Quat back = (in_range(joint, turn) * turn.Conjugated()).EnsureWPositive();
    JPH::Vec3 axis;
    back.Normalized().GetAxisAngle(axis, out.angle);
    out.bone = bone;
    out.axis = frame * axis;
    out.pivot = JPH::Vec3(lower.GetCenterOfMassPosition()) +
                lower.GetRotation() * to_jolt(joint.child_frame.position);
    return out.angle > LEFT_TO_ENGINE;
}

} // namespace

JPH::Quat lean_of(const JointRecord &joint) {
    const JPH::Vec3 lean(0.0f, -0.5f * (joint.side_min + joint.side_max),
                         0.5f * (joint.bend_min + joint.bend_max));
    const float angle = lean.Length();
    return angle > 0.0f ? JPH::Quat::sRotation(lean / angle, angle) : JPH::Quat::sIdentity();
}

void hold_joints(MoTechPhysicsWorld &world) {
    for (const RagdollSlot &slot : world.ragdolls) {
        if (!slot.used || !slot_body(world, slot, 0).IsActive() || is_torn(slot)) {
            continue;
        }
        /* parents first, since a bone carries all that hangs on it */
        for (size_t i = 1; i < slot.bodies.size(); i++) {
            Turn turn;
            if (past_range(world, slot, i, turn)) {
                turn_back(world, slot, turn);
            }
        }
    }
}

} // namespace motech_jolt

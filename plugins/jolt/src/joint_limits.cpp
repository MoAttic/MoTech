#include "world.h"

#include <Jolt/Math/Trigonometry.h>

#include <algorithm>
#include <array>
#include <atomic>

namespace motech_jolt {

/*
 * The engine holds the limits of a joint softly. It solves the speeds of the bones, then cuts each
 * spin to the largest one of the world, and a bone that was thrown hard leaves its range by up to
 * that spin in every step. So after each step the plugin turns such a bone back itself. The rest of
 * the ragdoll takes the push back, so a joint never sets a ragdoll in motion.
 */

namespace {

/** The first three degrees past its range of a joint, in radians, are left to the engine, so a heap
 * lies still. */
constexpr float LEFT_TO_ENGINE = 0.0524f;
/** A bone that hardly moves is left to it for twice as far, in radians and radians a second. The
 * weight of a heap holds it there, and a turn in every step would keep the heap awake. */
constexpr float LEFT_WHILE_SLOW = 2.0f * LEFT_TO_ENGINE;
constexpr float SLOW = 2.0f;
/** A turn may put a bone this deep into the level, in units, or leave it as deep as it is. It is
 * less than a resting contact may stay, so the weight on the bone does not press it deeper. */
constexpr float DEPTH_MOST = 0.001f;
/** A joint loses half of what it is past its range in this time, so one that starts outside eases
 * in and does not snap. */
constexpr float EASE_SECONDS = 1.0f / 240.0f;
/** A limb this far past its range, in radians, started there. It turns back alone, so the start of
 * a ragdoll does not jerk its body. */
constexpr float FOLDED = 0.35f;
/** How far the level may push a ragdoll away for one turn, in units. */
constexpr float PUSHED_MOST = 0.03f;
/** How often a turn that has no room is tried again at half of its angle. */
constexpr int HALVINGS = 2;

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
JPH::Quat in_range(const JointRecord &joint, const BallRange &range, const JPH::Quat &turn) {
    JPH::Quat swing;
    JPH::Quat twist;
    if (joint.kind == MOTECH_JOINT_HINGE) {
        turn.GetSwingTwist(swing, twist);
        const JPH::Quat near = twist.EnsureWPositive();
        const float angle = 2.0f * JPH::ATan2(near.GetX(), near.GetW());
        return JPH::Quat::sRotation(JPH::Vec3::sAxisX(),
                                    nearest_in(angle, joint.bend_min, joint.bend_max));
    }
    (range.lean.Conjugated() * turn).GetSwingTwist(swing, twist);
    JPH::uint clamped = 0;
    range.cone.ClampSwingTwist(swing, twist, clamped);
    return clamped == 0 ? turn : range.lean * swing * twist;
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

/** True when a bone is part of a limb, which has a bit for each of its bones. */
bool in_limb(uint64_t limb, size_t bone) {
    return (limb >> bone & 1u) != 0;
}

/** Some bones of a ragdoll as one rigid body, with the speed and the spin that have the sums of
 * their momentum and their angular momentum. */
struct Piece {
    float mass;
    JPH::Vec3 center;
    JPH::Mat44 inertia;
    JPH::Mat44 yields; /* the inverse of the inertia */
    JPH::Vec3 speed;
    JPH::Vec3 spin;
};

/** Adds up the bones of a mask. */
Piece piece_of(const MoTechPhysicsWorld &world, const RagdollSlot &slot, uint64_t bones) {
    Piece piece = {0.0f,
                   JPH::Vec3::sZero(),
                   JPH::Mat44::sZero(),
                   JPH::Mat44::sZero(),
                   JPH::Vec3::sZero(),
                   JPH::Vec3::sZero()};
    for (size_t i = 0; i < slot.bodies.size(); i++) {
        if (in_limb(bones, i)) {
            const JPH::Body &body = slot_body(world, slot, i);
            const float mass = 1.0f / body.GetMotionProperties()->GetInverseMass();
            piece.mass += mass;
            piece.center += mass * JPH::Vec3(body.GetCenterOfMassPosition());
            piece.speed += mass * body.GetLinearVelocity();
        }
    }
    piece.center /= piece.mass;
    piece.speed /= piece.mass;
    JPH::Vec3 whirl = JPH::Vec3::sZero();
    for (size_t i = 0; i < slot.bodies.size(); i++) {
        if (in_limb(bones, i)) {
            const JPH::Body &body = slot_body(world, slot, i);
            const float mass = 1.0f / body.GetMotionProperties()->GetInverseMass();
            const JPH::Vec3 arm = JPH::Vec3(body.GetCenterOfMassPosition()) - piece.center;
            const JPH::Mat44 own = body.GetInverseInertia().Inversed3x3();
            const JPH::Mat44 cross = JPH::Mat44::sCrossProduct(arm);
            piece.inertia += own + cross.Multiply3x3RightTransposed(cross) * mass;
            whirl += arm.Cross(mass * body.GetLinearVelocity()) +
                     own.Multiply3x3(body.GetAngularVelocity());
        }
    }
    piece.yields = piece.inertia.Inversed3x3();
    piece.spin = piece.yields.Multiply3x3(whirl);
    return piece;
}

/** The two pieces of a whole that lies still. */
Piece joined(const Piece &a, const Piece &b) {
    const float mass = a.mass + b.mass;
    const JPH::Vec3 center = (a.mass * a.center + b.mass * b.center) / mass;
    JPH::Mat44 inertia = a.inertia + b.inertia;
    for (const Piece *part : {&a, &b}) {
        const JPH::Mat44 cross = JPH::Mat44::sCrossProduct(part->center - center);
        inertia += cross.Multiply3x3RightTransposed(cross) * part->mass;
    }
    return {mass, center, inertia, inertia.Inversed3x3(), JPH::Vec3::sZero(), JPH::Vec3::sZero()};
}

/** Gives the bones of a mask one more rigid motion around the center of their piece. */
void speed_up(MoTechPhysicsWorld &world, const RagdollSlot &slot, uint64_t bones,
              const Piece &piece, JPH::Vec3Arg speed, JPH::Vec3Arg spin) {
    for (size_t i = 0; i < slot.bodies.size(); i++) {
        if (in_limb(bones, i)) {
            const JPH::Body &body = slot_body(world, slot, i);
            const JPH::Vec3 arm = JPH::Vec3(body.GetCenterOfMassPosition()) - piece.center;
            world.bodies_api().SetLinearAndAngularVelocity(
                body.GetID(), body.GetLinearVelocity() + speed + spin.Cross(arm),
                body.GetAngularVelocity() + spin);
        }
    }
}

/** Stops a limb that leaves its range by a twist in the joint. The rest of the ragdoll takes the
 * opposite one, and a push at the joint keeps the two together. So the sums of momentum stay. The
 * twist is the one that takes the spin around the way back alone. It is no stronger than the one
 * after which the ragdoll moves with the least energy, or a limb pressed on a floor would drive it
 * up in step after step. */
void stop_leaving(MoTechPhysicsWorld &world, const RagdollSlot &slot, const Turn &turn,
                  uint64_t limb, const Piece &low, const Piece &top) {
    const JPH::Mat44 low_arm = JPH::Mat44::sCrossProduct(turn.pivot - low.center);
    const JPH::Mat44 top_arm = JPH::Mat44::sCrossProduct(turn.pivot - top.center);
    const JPH::Mat44 low_way = low_arm.Multiply3x3(low.yields);
    const JPH::Mat44 top_way = top_arm.Multiply3x3(top.yields);
    const JPH::Mat44 gives = JPH::Mat44::sScale(1.0f / low.mass + 1.0f / top.mass) +
                             low_way.Multiply3x3RightTransposed(low_arm) +
                             top_way.Multiply3x3RightTransposed(top_arm);
    /* what a twist asks of the push, and what spin between the two it makes with that push */
    const JPH::Mat44 pushes = gives.Inversed3x3().Multiply3x3(low_way + top_way);
    const JPH::Mat44 spins =
        low.yields + top.yields +
        (low.yields.Multiply3x3(low_arm) + top.yields.Multiply3x3(top_arm)).Multiply3x3(pushes);
    const JPH::Vec3 twist = spins.Inversed3x3().Multiply3x3(turn.axis);
    const JPH::Vec3 push = pushes.Multiply3x3(twist);
    const JPH::Vec3 apart =
        low.speed - low_arm.Multiply3x3(low.spin) - top.speed + top_arm.Multiply3x3(top.spin);
    const float least = -(twist.Dot(low.spin - top.spin) + push.Dot(apart)) / twist.Dot(turn.axis);
    const float speed = JPH::min(leaving(world, slot, turn), least);
    if (speed <= 0.0f) {
        return;
    }
    speed_up(world, slot, limb, low, push * (speed / low.mass),
             low.yields.Multiply3x3(twist + low_arm.Multiply3x3(push)) * speed);
    speed_up(world, slot, ~limb, top, push * (-speed / top.mass),
             top.yields.Multiply3x3(twist + top_arm.Multiply3x3(push)) * -speed);
}

/** A way to set the bones for one turn: the limb turns around the joint, and then the whole
 * ragdoll turns around a place that lands on another. */
struct Setting {
    JPH::Quat limb;
    JPH::Quat whole;
    JPH::Vec3 from;
    JPH::Vec3 to;
};

/** The place and the turn of a bone. */
struct Pose {
    JPH::Vec3 place;
    JPH::Quat turn;
};

/** Where a setting puts a bone. */
Pose set_bone(const JPH::Body &body, const Turn &turn, bool turns, const Setting &way) {
    Pose pose = {JPH::Vec3(body.GetCenterOfMassPosition()), body.GetRotation()};
    if (turns) {
        pose = {turn.pivot + way.limb * (pose.place - turn.pivot), way.limb * pose.turn};
    }
    return {way.to + way.whole * (pose.place - way.from), (way.whole * pose.turn).Normalized()};
}

/** What the level leaves of a setting. */
struct Room {
    bool blocked;  /* a bone would go through the level */
    JPH::Vec3 out; /* the way out of it for the bone that would be pressed in the most, or 0 */
};

/** How deep the bones of a ragdoll lie in the level before a turn. No try of the turn moves them,
 * so each is measured once for all of its tries. */
struct Depths {
    uint64_t known; /* a bit for each bone that was measured */
    std::array<float, MOTECH_RAGDOLL_MAX_JOINTS> deep;
};

/** How deep a bone lies in the level now. */
float depth_now(const MoTechPhysicsWorld &world, const RagdollSlot &slot, size_t bone,
                Depths &depths) {
    if (!in_limb(depths.known, bone)) {
        const JPH::Body &body = slot_body(world, slot, bone);
        const MoTechBodyDesc &desc = world.bodies[index_of(slot.bodies[bone])].desc;
        depths.deep[bone] = way_out(world, body, desc, JPH::Vec3(body.GetCenterOfMassPosition()),
                                    body.GetRotation())
                                .Length();
        depths.known |= uint64_t{1} << bone;
    }
    return depths.deep[bone];
}

/** Looks for room. A bone may stay as deep in the level as it lies there now. The search ends at
 * the first bone whose way out is longer than the most that the level may push. */
Room room_of(const MoTechPhysicsWorld &world, const RagdollSlot &slot, const Turn &turn,
             uint64_t limb, const Setting &way, float most, Depths &depths) {
    Room room = {false, JPH::Vec3::sZero()};
    for (size_t i = 0; i < slot.bodies.size() && !room.blocked; i++) {
        const JPH::Body &body = slot_body(world, slot, i);
        const MoTechBodyDesc &desc = world.bodies[index_of(slot.bodies[i])].desc;
        const JPH::Vec3 place(body.GetCenterOfMassPosition());
        const Pose pose = set_bone(body, turn, in_limb(limb, i), way);
        const JPH::Vec3 out = way_out(world, body, desc, pose.place, pose.turn);
        const float deep = out.Length();
        if (deep > DEPTH_MOST) {
            const float more = deep - JPH::max(depth_now(world, slot, i, depths), DEPTH_MOST);
            if (more > room.out.Length()) {
                room.out = out * (more / deep);
            }
            if (room.out.Length() > most) {
                return room;
            }
        }
        room.blocked = level_between(world, desc, place, pose.place);
    }
    return room;
}

/** Puts the bones where a setting has them, and the whole ragdoll out of the level by no more than
 * a distance. False when that is not enough. */
bool set_bones(MoTechPhysicsWorld &world, const RagdollSlot &slot, const Turn &turn, uint64_t limb,
               Setting way, float most, Depths &depths) {
    Room room = room_of(world, slot, turn, limb, way, most, depths);
    const float need = room.out.Length();
    if (!room.blocked && need > 0.0f && need <= most) {
        way.to += room.out;
        room = room_of(world, slot, turn, limb, way, 0.0f, depths);
    }
    if (room.blocked || room.out.LengthSq() > 0.0f) {
        return false;
    }
    for (size_t i = 0; i < slot.bodies.size(); i++) {
        const JPH::Body &body = slot_body(world, slot, i);
        const Pose pose = set_bone(body, turn, in_limb(limb, i), way);
        world.bodies_api().SetPositionAndRotation(body.GetID(), JPH::RVec3(pose.place), pose.turn,
                                                  JPH::EActivation::DontActivate);
    }
    return true;
}

/** Turns a limb back by an angle. The limb and the whole ragdoll come with their weight. The center
 * of mass stays and the body turns against the limb. Where the level leaves no room for that, the
 * limb turns alone, or the rest of the body does, or the level pushes the body away a little. That
 * moves its place and gives it no speed. False when nothing of it has room. */
bool set_back(MoTechPhysicsWorld &world, const RagdollSlot &slot, const Turn &turn, uint64_t limb,
              const Piece &low, const Piece &all, float angle, Depths &depths) {
    const JPH::Quat by = JPH::Quat::sRotation(turn.axis, angle);
    const JPH::Vec3 arm = low.center - turn.pivot;
    const JPH::Vec3 push = low.mass * (by * arm - arm);
    const JPH::Vec3 center = all.center + push / all.mass; /* once the limb is turned */
    const JPH::Vec3 against = -all.yields.Multiply3x3((low.center - all.center).Cross(push) +
                                                      low.inertia.Multiply3x3(turn.axis * angle));
    const float far = against.Length();
    const JPH::Quat still = JPH::Quat::sIdentity();
    const JPH::Quat whole = far > 0.0f ? JPH::Quat::sRotation(against / far, far) : still;
    const Setting both = {by, whole, center, all.center};
    const Setting alone = {by, still, turn.pivot, turn.pivot};
    const Setting around = {by, by.Conjugated(), turn.pivot, turn.pivot};
    if (turn.angle > FOLDED) {
        return set_bones(world, slot, turn, limb, alone, 0.0f, depths);
    }
    return set_bones(world, slot, turn, limb, both, 0.0f, depths) ||
           set_bones(world, slot, turn, limb, alone, 0.0f, depths) ||
           set_bones(world, slot, turn, limb, around, 0.0f, depths) ||
           set_bones(world, slot, turn, limb, both, PUSHED_MOST, depths);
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
    const uint64_t limb = hanging_on(slot, turn.bone);
    const Piece low = piece_of(world, slot, limb);
    const Piece top = piece_of(world, slot, ~limb);
    stop_leaving(world, slot, turn, limb, low, top);
    const Piece all = joined(low, top);
    float angle = fresh + (past - fresh) * share;
    Depths depths = {};
    for (int i = 0; i <= HALVINGS && !set_back(world, slot, turn, limb, low, all, angle, depths);
         i++) {
        angle *= 0.5f;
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
    const JPH::Quat within = in_range(joint, slot.ranges[bone], turn);
    if (within == turn) {
        return false;
    }
    const JPH::Quat back = (within * turn.Conjugated()).EnsureWPositive();
    JPH::Vec3 axis;
    back.Normalized().GetAxisAngle(axis, out.angle);
    if (out.angle <= LEFT_TO_ENGINE) {
        return false;
    }
    out.bone = bone;
    out.axis = axis_in_world(frame, axis);
    out.pivot = JPH::Vec3(lower.GetCenterOfMassPosition()) +
                lower.GetRotation() * to_jolt(joint.child_frame.position);
    return true;
}

/** True when no bone of a ragdoll sleeps. */
bool all_awake(const MoTechPhysicsWorld &world, const RagdollSlot &slot) {
    for (size_t i = 0; i < slot.bodies.size(); i++) {
        if (!slot_body(world, slot, i).IsActive()) {
            return false;
        }
    }
    return true;
}

/** Turns back every bone of one ragdoll that left its range. */
void hold_ragdoll(MoTechPhysicsWorld &world, const RagdollSlot &slot) {
    if (is_torn(slot)) {
        return;
    }
    /* parents first, since a bone carries all that hangs on it */
    for (size_t i = 1; i < slot.bodies.size(); i++) {
        Turn turn;
        if (past_range(world, slot, i, turn)) {
            turn_back(world, slot, turn);
        }
    }
}

} // namespace

BallRange range_of(const JointRecord &joint) {
    BallRange range = {JPH::Quat::sIdentity(), {}};
    if (joint.parent < 0 || joint.kind == MOTECH_JOINT_HINGE) {
        return range;
    }
    const float bend = 0.5f * (joint.bend_max - joint.bend_min);
    const float side = 0.5f * (joint.side_max - joint.side_min);
    range.lean = lean_of(joint);
    range.cone.SetSwingType(JPH::ESwingType::Cone);
    range.cone.SetLimits(-joint.twist, joint.twist, -side, side, -bend, bend);
    return range;
}

JPH::Quat lean_of(const JointRecord &joint) {
    const JPH::Vec3 lean(0.0f, -0.5f * (joint.side_min + joint.side_max),
                         0.5f * (joint.bend_min + joint.bend_max));
    const float angle = lean.Length();
    return angle > 0.0f ? JPH::Quat::sRotation(lean / angle, angle) : JPH::Quat::sIdentity();
}

JPH::Vec3 axis_in_world(JPH::QuatArg frame, JPH::Vec3Arg axis) {
    return (frame * axis).Normalized();
}

void hold_joints(MoTechPhysicsWorld &world, JPH::JobSystem &jobs) {
    std::vector<const RagdollSlot *> dolls;
    for (const RagdollSlot &slot : world.ragdolls) {
        if (!slot.used || !slot_body(world, slot, 0).IsActive()) {
            continue;
        }
        if (all_awake(world, slot)) {
            dolls.push_back(&slot);
        } else {
            hold_ragdoll(world, slot); /* it may wake a bone, and the engine keeps that order */
        }
    }
    /* a ragdoll moves its own bones alone and reads the level, so any order gives the same bits */
    std::atomic<size_t> next = 0;
    const auto hold = [&world, &dolls, &next] {
        for (size_t i = next++; i < dolls.size(); i = next++) {
            hold_ragdoll(world, *dolls[i]);
        }
    };
    const size_t shares = std::min(dolls.size(), static_cast<size_t>(jobs.GetMaxConcurrency()));
    if (shares <= 1) {
        hold();
        return;
    }
    JPH::JobSystem::Barrier *barrier = jobs.CreateBarrier();
    if (barrier == nullptr) {
        hold();
        return;
    }
    for (size_t i = 0; i < shares; i++) {
        barrier->AddJob(jobs.CreateJob("HoldJoints", JPH::Color::sGreen, hold));
    }
    jobs.WaitForJobs(barrier);
    jobs.DestroyBarrier(barrier);
}

} // namespace motech_jolt

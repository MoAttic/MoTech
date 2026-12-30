#include "world.h"

#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/Ragdoll/Ragdoll.h>

#include <cstring>

namespace motech_jolt {

namespace {

/** The joint names itself by its ragdoll and its index, so a save can keep the engine order. */
constexpr uint32_t JOINT_BITS = 8;
/** Past these the stiffness of a motor overflows, or below the least frequency vanishes, and the
 * solver turns it into NaN. */
constexpr float MOTOR_HERTZ_LEAST = 1.0e-3f;
constexpr float MOTOR_HERTZ_MOST = 1.0e6f;
constexpr float MOTOR_DAMPING_MOST = 1.0e6f;
/** A joint ties two bones only in these ranges. Past them, with a joint torn apart or motors at
 * full strength, the solver turns bones into NaN or never returns from its step. */
constexpr float BONE_EXTENT_LEAST = 0.02f;
constexpr float BONE_EXTENT_MOST = 2.0f;
constexpr float BONE_MASS_LEAST = 0.1f;
constexpr float BONE_MASS_MOST = 1000.0f;
/** The farthest an anchor may lie from the center of its bone: the end of the longest capsule. */
constexpr float ANCHOR_MOST = 2.0f * BONE_EXTENT_MOST;

bool bone_extent_fits(float v) {
    return v >= BONE_EXTENT_LEAST && v <= BONE_EXTENT_MOST;
}

/** A ragdoll with a joint torn farther apart than this has limp motors, since a motor that pulls
 * on it or on a joint next to it can turn the bones into NaN. */
constexpr float TORN_MOST = 1.0f;

/** The engine settings of the joint between a bone and its parent. */
JPH::Ref<JPH::TwoBodyConstraintSettings> joint_settings(const JointRecord &joint) {
    const JPH::Quat a = to_jolt(joint.parent_frame.rotation);
    const JPH::Quat b = to_jolt(joint.child_frame.rotation);
    if (joint.kind == MOTECH_JOINT_HINGE) {
        auto *hinge = new JPH::HingeConstraintSettings;
        hinge->mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
        hinge->mPoint1 = JPH::RVec3(to_jolt(joint.parent_frame.position));
        hinge->mPoint2 = JPH::RVec3(to_jolt(joint.child_frame.position));
        hinge->mHingeAxis1 = a.RotateAxisX();
        hinge->mHingeAxis2 = b.RotateAxisX();
        hinge->mNormalAxis1 = a.RotateAxisY();
        hinge->mNormalAxis2 = b.RotateAxisY();
        hinge->mLimitsMin = joint.bend_min;
        hinge->mLimitsMax = joint.bend_max;
        hinge->mMaxFrictionTorque = joint.friction_torque;
        return hinge;
    }
    const JPH::Quat middle = a * lean_of(joint);
    auto *ball = new JPH::SwingTwistConstraintSettings;
    ball->mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
    ball->mPosition1 = JPH::RVec3(to_jolt(joint.parent_frame.position));
    ball->mPosition2 = JPH::RVec3(to_jolt(joint.child_frame.position));
    ball->mTwistAxis1 = middle.RotateAxisX();
    ball->mTwistAxis2 = b.RotateAxisX();
    ball->mPlaneAxis1 = middle.RotateAxisZ();
    ball->mPlaneAxis2 = b.RotateAxisZ();
    ball->mNormalHalfConeAngle = 0.5f * (joint.bend_max - joint.bend_min);
    ball->mPlaneHalfConeAngle = 0.5f * (joint.side_max - joint.side_min);
    ball->mTwistMinAngle = -joint.twist;
    ball->mTwistMaxAngle = joint.twist;
    ball->mMaxFrictionTorque = joint.friction_torque;
    return ball;
}

/** Copies a joint into a record whose every byte is set. */
JointRecord record_of(const MoTechRagdollJoint &joint) {
    JointRecord r;
    std::memset(&r, 0, sizeof(r));
    std::memcpy(r.bone, joint.bone, std::strlen(joint.bone));
    r.parent = joint.parent;
    if (joint.parent < 0) {
        return r; /* the root has no joint */
    }
    r.kind = joint.kind;
    r.anatomy = joint.anatomy;
    r.parent_frame = joint.parent_frame;
    r.child_frame = joint.child_frame;
    r.bend = joint.bend;
    r.bend_min = joint.bend_min;
    r.bend_max = joint.bend_max;
    r.side_min = joint.side_min;
    r.side_max = joint.side_max;
    r.twist = joint.twist;
    r.friction_torque = joint.friction_torque;
    return r;
}

/** Lets the engine balance the masses of the parts and rank the joints of a whole ragdoll. */
JPH::Ref<JPH::RagdollSettings> balanced_parts(const MoTechPhysicsWorld &world,
                                              const RagdollSlot &slot) {
    JPH::Ref<JPH::RagdollSettings> settings = new JPH::RagdollSettings;
    settings->mSkeleton = new JPH::Skeleton;
    settings->mParts.resize(slot.joints.size());
    for (size_t i = 0; i < slot.joints.size(); i++) {
        const JointRecord &joint = slot.joints[i];
        const MoTechBodyDesc &desc = world.bodies[index_of(slot.bodies[i])].desc;
        settings->mSkeleton->AddJoint(joint.bone, joint.parent);
        JPH::RagdollSettings::Part &part = settings->mParts[i];
        static_cast<JPH::BodyCreationSettings &>(part) =
            body_settings(world, desc, make_shape(world, desc));
        if (joint.parent >= 0) {
            part.mToParent = joint_settings(joint);
        }
    }
    settings->Stabilize();
    settings->CalculateConstraintPriorities();
    return settings;
}

int ragdoll_create(MoTechPhysicsWorld *world, const MoTechRagdollDesc *desc, MoTechRagdollId *out) {
    int rc = motech_ragdoll_validate(desc);
    if (world == nullptr || rc != MOTECH_OK || out == nullptr) {
        return rc != MOTECH_OK ? rc : MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < desc->joint_count; i++) {
        const MoTechRagdollJoint &joint = desc->joints[i];
        if (!engine_can_hold(joint.body) || !bone_fits(joint.body) ||
            (i > 0 && !anchors_fit(joint.parent_frame.position, joint.child_frame.position))) {
            return MOTECH_ERR_INVALID;
        }
    }
    uint32_t index = 0;
    while (index < world->ragdolls.size() && world->ragdolls[index].used) {
        index++;
    }
    size_t room = 0;
    for (const BodySlot &body : world->bodies) {
        room += body.used ? 0 : 1;
    }
    if (index == world->ragdolls.size() || room < desc->joint_count) {
        return MOTECH_ERR_FULL;
    }
    RagdollSlot &slot = world->ragdolls[index];
    const MoTechRagdollId id = make_id(index, slot.generation);
    for (size_t i = 0; i < desc->joint_count; i++) {
        const uint32_t place = free_body_index(*world);
        BodySlot &body = world->bodies[place];
        body.used = true;
        body.desc = desc->joints[i].body;
        body.ragdoll = id;
        body.joint = static_cast<int32_t>(i);
        slot.bodies.push_back(make_id(place, body.generation));
        slot.joints.push_back(record_of(desc->joints[i]));
        slot.strengths.push_back(0.0f);
        slot.touches.push_back(0);
    }
    slot.used = true;
    if (!build_ragdoll(*world, index, true)) {
        return MOTECH_ERR_NOMEM;
    }
    *out = id;
    return MOTECH_OK;
}

int ragdoll_destroy(MoTechPhysicsWorld *world, MoTechRagdollId id) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    RagdollSlot *slot = find_slot(world->ragdolls, id);
    if (slot == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    drop_ragdoll(*world, index_of(id));
    for (MoTechBodyId body : slot->bodies) {
        free_slot(world->bodies[index_of(body)]);
    }
    const uint32_t next = slot->generation + 1;
    *slot = RagdollSlot{};
    slot->generation = next;
    return MOTECH_OK;
}

int ragdoll_bone(MoTechPhysicsWorld *world, MoTechRagdollId id, const char *bone,
                 MoTechBodyId *out) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const RagdollSlot *slot = find_slot(world->ragdolls, id);
    if (slot == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (bone == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < slot->joints.size(); i++) {
        if (std::strcmp(slot->joints[i].bone, bone) == 0) {
            *out = slot->bodies[i];
            return MOTECH_OK;
        }
    }
    return MOTECH_ERR_NOT_FOUND;
}

int ragdoll_pose(MoTechPhysicsWorld *world, MoTechRagdollId id, MoTechPose *out, size_t count) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const RagdollSlot *slot = find_slot(world->ragdolls, id);
    if (slot == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (out == nullptr || count != slot->bodies.size()) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < count; i++) {
        const uint32_t index = index_of(slot->bodies[i]);
        JPH::RVec3 position;
        JPH::Quat rotation;
        world->bodies_api().GetPositionAndRotation(
            engine_id(index, world->bodies[index].generation), position, rotation);
        out[i] = {from_jolt(JPH::Vec3(position)), from_jolt(rotation)};
    }
    return MOTECH_OK;
}

/** Switches the motors of one joint on or off. */
void power_joint(JPH::TwoBodyConstraint &joint, bool on) {
    const JPH::EMotorState state = on ? JPH::EMotorState::Position : JPH::EMotorState::Off;
    if (joint.GetSubType() == JPH::EConstraintSubType::Hinge) {
        static_cast<JPH::HingeConstraint &>(joint).SetMotorState(state);
        return;
    }
    auto &ball = static_cast<JPH::SwingTwistConstraint &>(joint);
    ball.SetSwingMotorState(state);
    ball.SetTwistMotorState(state);
}

/** Turns the motors of one joint towards a rotation of the bone in the space of its parent. */
void aim_joint(JPH::TwoBodyConstraint &joint, const MoTechQuat &target, bool on) {
    power_joint(joint, on);
    if (joint.GetSubType() == JPH::EConstraintSubType::Hinge) {
        static_cast<JPH::HingeConstraint &>(joint).SetTargetOrientationBS(to_jolt(target));
        return;
    }
    static_cast<JPH::SwingTwistConstraint &>(joint).SetTargetOrientationBS(to_jolt(target));
}

/** How far the two anchors of a joint have come apart. */
float gap_of(const JPH::TwoBodyConstraint &joint, const JointRecord &record) {
    const JPH::Body &parent = *joint.GetBody1();
    const JPH::Body &child = *joint.GetBody2();
    const JPH::Vec3 a = JPH::Vec3(parent.GetCenterOfMassPosition()) +
                        parent.GetRotation() * to_jolt(record.parent_frame.position);
    const JPH::Vec3 b = JPH::Vec3(child.GetCenterOfMassPosition()) +
                        child.GetRotation() * to_jolt(record.child_frame.position);
    return (a - b).Length();
}

int ragdoll_drive(MoTechPhysicsWorld *world, MoTechRagdollId id, const MoTechRagdollDrive *drive) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    RagdollSlot *slot = find_slot(world->ragdolls, id);
    if (slot == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    int rc = motech_ragdoll_drive_validate(drive, slot->joints.size());
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!motor_fits(drive->hertz, drive->damping_ratio)) {
        return MOTECH_ERR_INVALID;
    }
    slot->drive = {1, drive->hertz, drive->damping_ratio, drive->max_torque};
    slot->strengths.assign(drive->strengths, drive->strengths + drive->joint_count);
    apply_drive(*slot);
    for (size_t i = 1; i < slot->constraints.size(); i++) {
        aim_joint(*slot->constraints[i], drive->targets[i], slot->strengths[i] > 0.0f);
    }
    for (MoTechBodyId body : slot->bodies) {
        const uint32_t index = index_of(body);
        world->bodies_api().ActivateBody(engine_id(index, world->bodies[index].generation));
    }
    return MOTECH_OK;
}

/** The filter that lets the bones of a ragdoll meet where their slot says so. */
JPH::Ref<JPH::GroupFilterTable> filter_of(const RagdollSlot &slot) {
    const auto count = static_cast<JPH::CollisionGroup::SubGroupID>(slot.touches.size());
    JPH::Ref<JPH::GroupFilterTable> filter = new JPH::GroupFilterTable(count);
    for (JPH::CollisionGroup::SubGroupID a = 1; a < count; a++) {
        for (JPH::CollisionGroup::SubGroupID b = 0; b < a; b++) {
            if ((slot.touches[a] >> b & 1u) == 0) {
                filter->DisableCollision(a, b);
            }
        }
    }
    return filter;
}

int ragdoll_contacts(MoTechPhysicsWorld *world, MoTechRagdollId id, const uint64_t *touches,
                     size_t joint_count) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    RagdollSlot *slot = find_slot(world->ragdolls, id);
    if (slot == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (touches == nullptr || joint_count != slot->joints.size() ||
        !touches_fit(slot->joints, touches)) {
        return MOTECH_ERR_INVALID;
    }
    slot->touches.assign(touches, touches + joint_count);
    apply_touches(*world, index_of(id));
    return MOTECH_OK;
}

/** True when every bone of a ragdoll sleeps. */
bool all_asleep(const MoTechPhysicsWorld &world, const RagdollSlot &slot) {
    for (size_t i = 0; i < slot.bodies.size(); i++) {
        if (slot_body(world, slot, i).IsActive()) {
            return false;
        }
    }
    return true;
}

} // namespace

bool touches_fit(const std::vector<JointRecord> &joints, const uint64_t *touches) {
    for (size_t i = 0; i < joints.size(); i++) {
        const uint64_t lower = (uint64_t{1} << i) - 1u;
        const uint64_t tied = joints[i].parent >= 0 ? uint64_t{1} << joints[i].parent : 0;
        if ((touches[i] & ~(lower & ~tied)) != 0) {
            return false;
        }
    }
    return true;
}

void apply_touches(MoTechPhysicsWorld &world, uint32_t index) {
    const RagdollSlot &slot = world.ragdolls[index];
    const JPH::Ref<JPH::GroupFilterTable> filter = filter_of(slot);
    for (size_t i = 0; i < slot.bodies.size(); i++) {
        const uint32_t place = index_of(slot.bodies[i]);
        const JPH::BodyID body = engine_id(place, world.bodies[place].generation);
        world.bodies_api().SetCollisionGroup(
            body, JPH::CollisionGroup(filter, make_id(index, slot.generation),
                                      static_cast<JPH::CollisionGroup::SubGroupID>(i)));
    }
}

bool build_ragdoll(MoTechPhysicsWorld &world, uint32_t index, bool awake) {
    RagdollSlot &slot = world.ragdolls[index];
    JPH::Ref<JPH::RagdollSettings> parts = balanced_parts(world, slot);
    std::vector<JPH::Body *> made(slot.bodies.size());
    slot.constraints.assign(slot.bodies.size(), nullptr);
    slot.powered = false;
    slot.ranges.clear();
    for (const JointRecord &joint : slot.joints) {
        slot.ranges.push_back(range_of(joint));
    }
    const JPH::Ref<JPH::GroupFilterTable> filter = filter_of(slot);
    for (size_t i = 0; i < made.size(); i++) {
        JPH::BodyCreationSettings &settings = parts->mParts[i];
        settings.mCollisionGroup =
            JPH::CollisionGroup(filter, make_id(index, slot.generation),
                                static_cast<JPH::CollisionGroup::SubGroupID>(i));
        made[i] = add_body(world, index_of(slot.bodies[i]), settings, awake);
        if (made[i] == nullptr) {
            return false;
        }
        if (slot.joints[i].parent >= 0) {
            JPH::Body &parent = *made[static_cast<size_t>(slot.joints[i].parent)];
            slot.constraints[i] = parts->mParts[i].mToParent->Create(parent, *made[i]);
            slot.constraints[i]->SetUserData((static_cast<JPH::uint64>(index) << JOINT_BITS) | i);
            world.system.AddConstraint(slot.constraints[i]);
        }
    }
    return true;
}

void drop_ragdoll(MoTechPhysicsWorld &world, uint32_t index) {
    RagdollSlot &slot = world.ragdolls[index];
    for (JPH::Ref<JPH::TwoBodyConstraint> &joint : slot.constraints) {
        if (joint != nullptr) {
            world.system.RemoveConstraint(joint);
        }
    }
    slot.constraints.clear();
    for (MoTechBodyId body : slot.bodies) {
        drop_body(world, index_of(body));
    }
}

bool is_torn(const RagdollSlot &slot) {
    for (size_t i = 1; i < slot.constraints.size(); i++) {
        if (!(gap_of(*slot.constraints[i], slot.joints[i]) <= TORN_MOST)) {
            return true;
        }
    }
    return false;
}

void slacken_torn(MoTechPhysicsWorld &world) {
    for (RagdollSlot &slot : world.ragdolls) {
        if (!slot.used || slot.drive.on == 0) {
            continue;
        }
        const bool asleep = all_asleep(world, slot);
        if (asleep && slot.powered) {
            continue; /* no bone moved since */
        }
        slot.powered = asleep;
        /* all from the state of the engine, so a rollback finds the same motors on */
        const bool whole = !is_torn(slot);
        for (size_t i = 1; i < slot.constraints.size(); i++) {
            power_joint(*slot.constraints[i], whole && slot.strengths[i] > 0.0f);
        }
    }
}

bool motor_fits(float hertz, float damping_ratio) {
    return hertz >= MOTOR_HERTZ_LEAST && hertz <= MOTOR_HERTZ_MOST && damping_ratio >= 0.0f &&
           damping_ratio <= MOTOR_DAMPING_MOST;
}

bool bone_fits(const MoTechBodyDesc &desc) {
    if (!(desc.mass >= BONE_MASS_LEAST && desc.mass <= BONE_MASS_MOST) ||
        !bone_extent_fits(desc.size.x)) {
        return false;
    }
    if (desc.shape == MOTECH_SHAPE_SPHERE) {
        return true;
    }
    return bone_extent_fits(desc.size.y) &&
           (desc.shape != MOTECH_SHAPE_BOX || bone_extent_fits(desc.size.z));
}

bool anchors_fit(MoTechVec3 parent, MoTechVec3 child) {
    return motech_vec3_length(parent) <= ANCHOR_MOST && motech_vec3_length(child) <= ANCHOR_MOST;
}

void apply_drive(RagdollSlot &slot) {
    slot.powered = false;
    if (slot.drive.on == 0) {
        return;
    }
    for (size_t i = 1; i < slot.constraints.size(); i++) {
        JPH::MotorSettings motor(slot.drive.hertz, slot.drive.damping_ratio);
        motor.SetTorqueLimit(slot.drive.max_torque * slot.strengths[i]);
        JPH::TwoBodyConstraint &joint = *slot.constraints[i];
        if (joint.GetSubType() == JPH::EConstraintSubType::Hinge) {
            static_cast<JPH::HingeConstraint &>(joint).GetMotorSettings() = motor;
        } else {
            auto &ball = static_cast<JPH::SwingTwistConstraint &>(joint);
            ball.GetSwingMotorSettings() = motor;
            ball.GetTwistMotorSettings() = motor;
        }
    }
}

void fill_ragdoll_calls(MoTechPhysicsApi &api) {
    api.ragdoll_create = ragdoll_create;
    api.ragdoll_destroy = ragdoll_destroy;
    api.ragdoll_bone = ragdoll_bone;
    api.ragdoll_pose = ragdoll_pose;
    api.ragdoll_drive = ragdoll_drive;
    api.ragdoll_contacts = ragdoll_contacts;
}

} // namespace motech_jolt

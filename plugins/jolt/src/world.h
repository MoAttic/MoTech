#ifndef MOTECH_JOLT_WORLD_H
#define MOTECH_JOLT_WORLD_H

#include <Jolt/Jolt.h>

#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterMask.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <cmath>
#include <cstdlib>
#include <memory>
#include <vector>

extern "C" {
#include "motech/state.h"
#include "motech_jolt.h"
}

/*
 * Private seams of the plugin. A world keeps what it takes to build each body and joint again next
 * to the engine, because the engine saves only what a step changes.
 */

namespace motech_jolt {

/** All bodies share one broad phase layer, since groups and masks decide who touches whom. */
class OneLayer final : public JPH::BroadPhaseLayerInterface {
  public:
    JPH::uint GetNumBroadPhaseLayers() const override {
        return 1;
    }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer) const override {
        return JPH::BroadPhaseLayer(0);
    }
};

/** One place for a body. An id names the place and its generation. */
struct BodySlot {
    bool used = false;
    bool moving = false; /* body_move was called since the last step */
    uint32_t generation = 0;
    MoTechBodyDesc desc = {}; /* as created, but for the mask and the matter */
    MoTechRagdollId ragdoll = 0;
    int32_t joint = -1;
};

/** What it takes to build one joint again. It holds no padding, so its bytes are its value. */
struct JointRecord {
    char bone[MOTECH_RAGDOLL_BONE_BYTES];
    int32_t parent;
    uint32_t kind;
    uint32_t anatomy;
    MoTechPose parent_frame;
    MoTechPose child_frame;
    MoTechVec3 bend;
    float bend_min;
    float bend_max;
    float side_min;
    float side_max;
    float twist;
    float friction_torque;
};

/** The motors of a ragdoll. The engine saves their targets but not their strength. */
struct DriveRecord {
    uint32_t on;
    float hertz;
    float damping_ratio;
    float max_torque;
};

/** One place for a ragdoll. */
struct RagdollSlot {
    bool used = false;
    uint32_t generation = 0;
    DriveRecord drive = {};
    std::vector<MoTechBodyId> bodies;
    std::vector<JointRecord> joints;
    std::vector<float> strengths;
    std::vector<uint64_t> touches; /* for each bone the lower bones it touches */
    std::vector<JPH::Ref<JPH::TwoBodyConstraint>> constraints; /* the root has none */
};

/** Each body added to the broad phase may take a node of its tree, which only a rebuild gives back,
 * and the engine aborts the process without one. A step does not always rebuild, so the plugin does
 * after this many bodies and a share of the limit of the world, which keeps within the smallest
 * store of nodes and grows with a larger one. */
constexpr uint32_t ADDS_FLOOR = 64;
constexpr uint32_t ADDS_SHARE = 8;

/** How deep a resting contact may stay. The engine default of 2 cm suits bodies of a meter and lets
 * a thin limb sink into a floor. It stays above 0, so a resting body still falls asleep. */
constexpr float PENETRATION_SLOP = 0.003f;

/** The pairs of bodies and the contacts that the engine of a world can cache. */
constexpr uint32_t PAIRS_FLOOR = 2048;
constexpr uint32_t PAIRS_PER_BODY = 16;
constexpr uint32_t CONTACTS_FLOOR = 1024;
constexpr uint32_t CONTACTS_PER_BODY = 8;

/** The pairs of bodies that a world of so many bodies can cache. */
constexpr uint32_t pair_limit(uint32_t bodies) {
    return PAIRS_FLOOR + PAIRS_PER_BODY * bodies;
}
/** The contacts that a world of so many bodies can cache. */
constexpr uint32_t contact_limit(uint32_t bodies) {
    return CONTACTS_FLOOR + CONTACTS_PER_BODY * bodies;
}

/**
 * The scratch block of a step. The floor serves usual worlds. A world whose limits can ask for more
 * gets a block that holds them all, at these bytes per contact and per body next to the constraint
 * of the engine. The fixed part covers the queue of body pairs and the records of a step.
 */
constexpr size_t BYTES_PER_MIB = 1048576;
constexpr size_t SCRATCH_FLOOR_MIB = 16;
constexpr size_t SCRATCH_FLOOR_BYTES = SCRATCH_FLOOR_MIB * BYTES_PER_MIB;
constexpr size_t SCRATCH_FIXED_BYTES = BYTES_PER_MIB;
constexpr size_t SCRATCH_PER_CONTACT_BYTES = 48;
constexpr size_t SCRATCH_PER_BODY_BYTES = 512;

/** The bytes of the scratch block for a world of so many bodies. */
constexpr size_t scratch_limit(uint32_t bodies) {
    const size_t per_contact =
        size_t{JPH::ContactConstraintManager::cMaxConstraintSize} + SCRATCH_PER_CONTACT_BYTES;
    const size_t need =
        SCRATCH_FIXED_BYTES + SCRATCH_PER_BODY_BYTES * bodies + per_contact * contact_limit(bodies);
    return need > SCRATCH_FLOOR_BYTES ? need : SCRATCH_FLOOR_BYTES;
}

/** A fixed block that counts each time the engine had to go to the heap instead. The engine orders
 * its allocations by the dependencies of its jobs, so no lock is needed. */
class Scratch final : public JPH::TempAllocator {
  public:
    explicit Scratch(size_t bytes) : block(bytes) {
    }

    void *Allocate(JPH::uint size) override {
        if (!block.CanAllocate(size)) {
            fallbacks++;
            return heap.Allocate(size);
        }
        void *address = block.Allocate(size);
        peak = block.GetUsage() > peak ? block.GetUsage() : peak;
        return address;
    }

    void Free(void *address, JPH::uint size) override {
        if (address == nullptr || block.OwnsMemory(address)) {
            block.Free(address, size);
        } else {
            heap.Free(address, size);
        }
    }

    MoTechJoltScratch use() const {
        return {block.GetSize(), peak, fallbacks};
    }

  private:
    JPH::TempAllocatorImpl block;
    JPH::TempAllocatorMalloc heap;
    size_t peak = 0;
    uint64_t fallbacks = 0;
};

/** One place for a level mesh. */
struct MeshSlot {
    uint32_t generation = 0;
    uint32_t users = 0;
    JPH::ShapeRefC shape;
};

} // namespace motech_jolt

/** One world: the engine, the slots and the exact step. */
struct MoTechPhysicsWorld {
    explicit MoTechPhysicsWorld(const MoTechPhysicsConfig &settings);

    JPH::BodyInterface &bodies_api() {
        return system.GetBodyInterfaceNoLock();
    }

    MoTechPhysicsConfig config;
    float dt;
    uint32_t added = 0; /* bodies given to the broad phase since it was last rebuilt */
    motech_jolt::OneLayer layers;
    JPH::ObjectVsBroadPhaseLayerFilter broad;
    JPH::ObjectLayerPairFilterMask pairs;
    motech_jolt::Scratch scratch;
    std::unique_ptr<JPH::JobSystem> jobs;
    JPH::JobSystemSingleThreaded alone{JPH::cMaxPhysicsJobs}; /* the steps of few awake bodies */
    JPH::PhysicsSystem system;
    std::vector<motech_jolt::BodySlot> bodies;
    std::vector<uint32_t> level; /* the slots that find_level found */
    std::vector<motech_jolt::RagdollSlot> ragdolls;
    std::vector<motech_jolt::MeshSlot> meshes;
};

namespace motech_jolt {

/** The vector in the type of the engine. */
inline JPH::Vec3 to_jolt(MoTechVec3 v) {
    return JPH::Vec3(v.x, v.y, v.z);
}
/** The rotation in the type of the engine. */
inline JPH::Quat to_jolt(MoTechQuat q) {
    return JPH::Quat(q.x, q.y, q.z, q.w);
}
/** The vector in the type of the contract. */
inline MoTechVec3 from_jolt(JPH::Vec3Arg v) {
    return motech_vec3(v.GetX(), v.GetY(), v.GetZ());
}
/** The rotation in the type of the contract. */
inline MoTechQuat from_jolt(JPH::QuatArg q) {
    return motech_quat(q.GetX(), q.GetY(), q.GetZ(), q.GetW());
}

/** The id of a slot: the index above 0 in the low 16 bits and the generation above them. */
constexpr uint32_t ID_INDEX_BITS = 16;
constexpr uint32_t ID_INDEX_MASK = (1u << ID_INDEX_BITS) - 1u;

/** The id of a slot at an index in its generation. */
inline uint32_t make_id(uint32_t index, uint32_t generation) {
    return (generation << ID_INDEX_BITS) | (index + 1u);
}
/** The index of the slot that an id names. */
inline uint32_t index_of(uint32_t id) {
    return (id & ID_INDEX_MASK) - 1u;
}

/** Finds a live slot by id, or returns null. */
template <class Slot> Slot *find_slot(std::vector<Slot> &slots, uint32_t id) {
    uint32_t index = index_of(id);
    if (id == 0 || index >= slots.size() || !slots[index].used) {
        return nullptr;
    }
    return make_id(index, slots[index].generation) == id ? &slots[index] : nullptr;
}

/** The farthest a place may lie from the origin on each axis. The engine squares distances, and
 * past this a float cannot tell two places a meter apart. */
constexpr float PLACE_MOST = 1.0e7f;

/** True when a place is finite and within the range of the engine. */
inline bool place_fits(MoTechVec3 p) {
    return std::fabs(p.x) <= PLACE_MOST && std::fabs(p.y) <= PLACE_MOST &&
           std::fabs(p.z) <= PLACE_MOST;
}

/* ---- body.cpp ---- */

/** True when the place, the mass, the friction and the extents of a valid body stay finite in the
 * float math of the engine, where the inertia squares an extent and inverts the product, and a
 * contact multiplies the frictions of two bodies. */
bool engine_can_hold(const MoTechBodyDesc &desc);
/** The engine id of a slot. */
JPH::BodyID engine_id(uint32_t index, uint32_t generation);
/** The collision layer of a body. */
JPH::ObjectLayer layer_of(const MoTechBodyDesc &desc);
/** Builds the shape of a body, or returns null when its mesh is gone. */
JPH::ShapeRefC make_shape(const MoTechPhysicsWorld &world, const MoTechBodyDesc &desc);
/** The engine settings of a body. */
JPH::BodyCreationSettings body_settings(const MoTechPhysicsWorld &world, const MoTechBodyDesc &desc,
                                        const JPH::Shape *shape);
/** Adds a body to the engine under the id of its slot. */
JPH::Body *add_body(MoTechPhysicsWorld &world, uint32_t index,
                    const JPH::BodyCreationSettings &settings, bool awake);
/** Creates a body that stands alone in its slot. The slot already holds its description. */
bool build_body(MoTechPhysicsWorld &world, uint32_t index, bool awake);
/** Gives a live body the friction, bounce, dampings and mass of its slot, as its creation would.
 * The engine balances the mass of a bone, so that one stays. */
void apply_matter(MoTechPhysicsWorld &world, uint32_t index);
/** Takes a body out of the engine and leaves its slot alone. */
void drop_body(MoTechPhysicsWorld &world, uint32_t index);
/** Frees a slot, so its id is never valid again. */
void free_slot(BodySlot &slot);
/** The first free body slot, or the slot count when all are taken. */
uint32_t free_body_index(const MoTechPhysicsWorld &world);
/** Finds the shape of a mesh, or returns null. */
MeshSlot *find_mesh(MoTechPhysicsWorld &world, MoTechMeshId id);
void fill_body_calls(MoTechPhysicsApi &api);

/* ---- ragdoll.cpp ---- */

/** Creates the bodies and joints of a ragdoll from its slot. */
bool build_ragdoll(MoTechPhysicsWorld &world, uint32_t index, bool awake);
/** True when each bone names lower bones alone, and never the parent it is tied to. */
bool touches_fit(const std::vector<JointRecord> &joints, const uint64_t *touches);
/** Gives the engine the pairs of bones that touch, from the slot. */
void apply_touches(MoTechPhysicsWorld &world, uint32_t index);
/** Takes the bodies and joints of a ragdoll out of the engine and leaves the slots alone. */
void drop_ragdoll(MoTechPhysicsWorld &world, uint32_t index);
/** True when the anchors of a joint have come so far apart that nothing can hold the ragdoll. */
bool is_torn(const RagdollSlot &slot);
/** Before a step, leaves every motor of a driven ragdoll with a torn joint limp. */
void slacken_torn(MoTechPhysicsWorld &world);
/** True when the frequency and the damping of a motor keep its stiffness finite and above 0. */
bool motor_fits(float hertz, float damping_ratio);
/** True when the mass and the extents of a valid free body are ones a joint can hold. */
bool bone_fits(const MoTechBodyDesc &desc);
/** True when the anchors of a joint lie within reach of any bone. */
bool anchors_fit(MoTechVec3 parent, MoTechVec3 child);
/** Gives the motors of a ragdoll the strength in its slot. */
void apply_drive(RagdollSlot &slot);
void fill_ragdoll_calls(MoTechPhysicsApi &api);

/* ---- joint_limits.cpp ---- */

/** The middle of the range of a ball, as the frame of its parent sees it. The cone of the engine is
 * even, so it stands around this turn and not around the straight limb. */
JPH::Quat lean_of(const JointRecord &joint);
/** The axis of a turn that a frame sees, as the world sees it. The engine makes a turn only around
 * an axis of unit length, and the plain product drifts from that. */
JPH::Vec3 axis_in_world(JPH::QuatArg frame, JPH::Vec3Arg axis);
/** After a step, turns every bone back that left the range of its joint, on the threads of the
 * step. */
void hold_joints(MoTechPhysicsWorld &world, JPH::JobSystem &jobs);
/** The engine body of a used slot. The engine always holds one, so without it the program stops, as
 * it does at a bad index. */
inline const JPH::Body &body_at(const MoTechPhysicsWorld &world, uint32_t index) {
    const JPH::Body *body = world.system.GetBodyLockInterfaceNoLock().TryGetBody(
        engine_id(index, world.bodies[index].generation));
    if (body == nullptr) {
        std::abort();
    }
    return *body;
}
/** The engine body of a bone. */
inline const JPH::Body &slot_body(const MoTechPhysicsWorld &world, const RagdollSlot &slot,
                                  size_t bone) {
    return body_at(world, index_of(slot.bodies[bone]));
}

/* ---- query.cpp ---- */

/** Lists the level, which is every body that obeys no force, for the two calls below. They ask
 * these bodies alone, since a search of the broad phase passes every bone of a heap to find one
 * floor. */
void find_level(MoTechPhysicsWorld &world);
/** The shortest way out of the level for a body at a pose, 0 when it touches none of it. */
JPH::Vec3 way_out(const MoTechPhysicsWorld &world, const JPH::Body &body,
                  const MoTechBodyDesc &desc, JPH::Vec3Arg place, JPH::QuatArg turn);
/** True when the level lies between two places of the center of a body. */
bool level_between(const MoTechPhysicsWorld &world, const MoTechBodyDesc &desc, JPH::Vec3Arg from,
                   JPH::Vec3Arg to);
void fill_query_calls(MoTechPhysicsApi &api);

/* ---- state.cpp ---- */

void fill_state_calls(MoTechPhysicsApi &api);

/* ---- engine_state.cpp ---- */

/** A body that the engine section of a state must list. */
struct EngineBody {
    uint32_t id; /* as the engine writes it */
    bool fixed;
};

/** What the records of a state say its engine section holds. */
struct EngineContent {
    std::vector<EngineBody> bodies;    /* in the order of their slots */
    std::vector<uint32_t> joint_kinds; /* in the order of the solver */
};

/** True when the engine can read the whole section into this world and succeed. */
bool engine_state_fits(const MoTechPhysicsWorld &world, const uint8_t *bytes, size_t size,
                       const EngineContent &content);

} // namespace motech_jolt

#endif

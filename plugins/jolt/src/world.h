#ifndef MOTECH_JOLT_WORLD_H
#define MOTECH_JOLT_WORLD_H

#include <Jolt/Jolt.h>

#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterMask.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Constraints/ConstraintPart/SwingTwistConstraintPart.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <cmath>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <vector>

extern "C" {
#include "motech/ragdoll.h"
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

/** The range of a ball in the form that a check of its bone needs, made once from its record. */
struct BallRange {
    JPH::Quat lean; /* lean_of the joint */
    JPH::SwingTwistConstraintPart cone;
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
    std::vector<BallRange> ranges;                             /* of the joints that are no hinge */
    bool powered = false; /* the motors fit the places of a ragdoll that has slept since */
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

/** One place for a level mesh or a compound. */
struct MeshSlot {
    uint32_t generation = 0;
    bool compound = false;
    uint32_t users = 0;
    JPH::ShapeRefC shape;
};

/** One place for a joint between two bodies. */
struct TieSlot {
    bool used = false;
    uint32_t generation = 0;
    MoTechBodyJointDesc desc = {};
    MoTechBodyJointDrive drive = {};
    JPH::Ref<JPH::TwoBodyConstraint> constraint;
};

/** Lets the two bodies of a tie pass through each other. */
class TiedPairs final : public JPH::GroupFilter {
  public:
    bool CanCollide(const JPH::CollisionGroup &a, const JPH::CollisionGroup &b) const override;
    /** Adds a tie between two body slots. */
    void add(uint32_t a, uint32_t b);
    /** Takes one tie between two body slots away. */
    void remove(uint32_t a, uint32_t b);

  private:
    std::vector<uint64_t> names; /* sorted, one for each tie */
};

/** What the engine told of two bodies that touch, before it solved them. */
struct Touch {
    uint32_t first; /* the engine ids, the lower one first */
    uint32_t second;
    uint32_t surface_a;
    uint32_t surface_b;
    MoTechVec3 point;
    MoTechVec3 normal; /* from the first to the second */
    float speed;
    float depth;
    float estimate; /* of the push, for a swept body alone */
};

/** Gathers the contacts of a step, on any thread, and lists them in the order of the contract. */
class ContactLog final : public JPH::ContactListener {
  public:
    explicit ContactLog(MoTechPhysicsWorld &owner) : world(owner) {
    }
    void OnContactAdded(const JPH::Body &a, const JPH::Body &b,
                        const JPH::ContactManifold &manifold,
                        JPH::ContactSettings &settings) override;
    void OnContactPersisted(const JPH::Body &a, const JPH::Body &b,
                            const JPH::ContactManifold &manifold,
                            JPH::ContactSettings &settings) override;
    /** Adds what touched in one collision step, with the push that the engine applied. */
    void end_collision_step();
    /** Sorts the list of the whole step. Returns false when it was cut to the limit. */
    bool end_step();

  private:
    /** The push between two bodies in one collision step. */
    struct Push {
        uint64_t pair;
        float impulse;
        bool swept;
    };

    void note(const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &manifold,
              const JPH::ContactSettings &settings);
    void read_pushes();
    void list_pair(const Touch *begin, const Touch *end);

    MoTechPhysicsWorld &world;
    std::mutex lock;
    std::vector<Touch> touches;
    std::vector<Push> pushes;
    std::vector<uint8_t> bytes;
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
    bool level_known = false;    /* no body that obeys no force came or left since find_level */
    std::vector<uint32_t> level; /* the slots that find_level found */
    std::vector<uint32_t> moved; /* those of them that body_move can move */
    std::vector<motech_jolt::RagdollSlot> ragdolls;
    std::vector<motech_jolt::MeshSlot> meshes;
    std::vector<motech_jolt::TieSlot> ties;
    JPH::Ref<motech_jolt::TiedPairs> tied = new motech_jolt::TiedPairs;
    motech_jolt::ContactLog log{*this};
    std::vector<MoTechContact> contacts; /* of the last step */
};

namespace motech_jolt {

/** The vector in the type of the engine. */
inline JPH::Vec3 to_jolt(MoTechVec3 v) {
    return JPH::Vec3(v.x, v.y, v.z);
}
/** The rotation in the type of the engine. The engine asks for a unit within 1e-5, and the contract
 * allows one within 1e-3, so a rotation outside of that is made a unit. */
inline JPH::Quat to_jolt(MoTechQuat q) {
    const JPH::Quat turn(q.x, q.y, q.z, q.w);
    return turn.IsNormalized() ? turn : turn.Normalized();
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

/** The least and the largest extent of a shape. */
constexpr float EXTENT_LEAST = 1.0e-4f;
constexpr float EXTENT_MOST = 1.0e6f;

/** True when the engine can hold a shape of this extent. */
inline bool extent_fits(float v) {
    return v >= EXTENT_LEAST && v <= EXTENT_MOST;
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
/** Builds a box with slightly round edges. */
JPH::Ref<JPH::Shape> make_box(MoTechVec3 size);
/** Builds the shape of a body, or returns null when its mesh or compound is gone. */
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
void fill_body_calls(MoTechPhysicsApi &api);

/* ---- mesh.cpp ---- */

/** Finds a level mesh, or a compound, or returns null. */
MeshSlot *find_mesh(MoTechPhysicsWorld &world, MoTechMeshId id, bool compound);
/** Finds the mesh or the compound that a body names, or returns null. */
MeshSlot *mesh_of(MoTechPhysicsWorld &world, const MoTechBodyDesc &desc);
/** The surface number of a part of a body, 0 for a body without parts. */
uint32_t surface_of(const BodySlot &slot, const JPH::Body &body, const JPH::SubShapeID &part);
void fill_mesh_calls(MoTechPhysicsApi &api);

/* ---- tie.cpp ---- */

/** The bit that tells the name of a tie from the name of a joint of a ragdoll. */
constexpr uint32_t TIE_NAME = 1u << 31;

/** True when the solver can hold two such bodies with this tie. */
bool tie_fits(const MoTechPhysicsWorld &world, const MoTechBodyJointDesc &tie,
              const MoTechBodyDesc &a, const MoTechBodyDesc &b);
/** True when the solver can hold a drive that the contract allows. */
bool tie_drive_fits(const MoTechBodyJointDrive &drive);
/** True when the ties of a body can also hold it with this description. */
bool tied_body_holds(const MoTechPhysicsWorld &world, MoTechBodyId id, const MoTechBodyDesc &desc);
/** Creates the joint of the engine from the slot of a tie. Both bodies live. */
void build_tie(MoTechPhysicsWorld &world, uint32_t index);
/** Gives the motor of a tie the drive in its slot. */
void apply_tie_drive(TieSlot &tie);
/** Before a step, leaves the drive of every torn tie limp. */
void slacken_torn_ties(MoTechPhysicsWorld &world);
/** Takes the joint of a tie out of the engine and leaves its slot alone. */
void drop_tie(MoTechPhysicsWorld &world, uint32_t index);
/** Destroys every tie of a body. */
void untie_body(MoTechPhysicsWorld &world, MoTechBodyId id);
void fill_tie_calls(MoTechPhysicsApi &api);

/* ---- contacts.cpp ---- */

/** True when a list of contacts of a saved state is one that a step could have made. */
bool contacts_fit(const std::vector<MoTechContact> &list);
void fill_contact_calls(MoTechPhysicsApi &api);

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
/** Before a step, leaves every motor of a driven ragdoll with a torn joint limp. One that sleeps
 * keeps the motors it has. */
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

/** The range of a joint for the checks after each step. */
BallRange range_of(const JointRecord &joint);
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
 * floor. The list stays until such a body comes or leaves, since a world has far more slots than
 * bodies and a walk over them all costs more than the step of a world at rest. */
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

/* ---- capsule_pair.cpp ---- */

/** Collides two capsules whose center lines touch, in closed form. False, with no hit, when the
 * lines lie farther apart than the engine needs for its own cheap way. */
bool collide_touching_capsules(const JPH::CapsuleShape &first, const JPH::CapsuleShape &second,
                               JPH::Mat44Arg place_first, JPH::Mat44Arg place_second,
                               const JPH::CollideShapeSettings &settings,
                               JPH::CollideShapeCollector &collector);
/** The collision of two bodies in a step: the closed form for capsules that it covers, else the
 * collision of the engine. */
void collide_bodies(const JPH::Body &first, const JPH::Body &second, JPH::Mat44Arg place_first,
                    JPH::Mat44Arg place_second, JPH::CollideShapeSettings &settings,
                    JPH::CollideShapeCollector &collector, const JPH::ShapeFilter &filter);

/* ---- engine_state.cpp ---- */

/** A body that the engine section of a state must list. */
struct EngineBody {
    uint32_t id; /* as the engine writes it */
    bool fixed;
};

/** The layouts of a joint in the engine section of a state. */
enum class EngineJoint : uint8_t { Ball, Hinge, Driven, Welded };

/** What the records of a state say its engine section holds. */
struct EngineContent {
    std::vector<EngineBody> bodies;       /* in the order of their slots */
    std::vector<EngineJoint> joint_kinds; /* in the order of the solver */
};

/** True when the engine can read the whole section into this world and succeed. */
bool engine_state_fits(const MoTechPhysicsWorld &world, const uint8_t *bytes, size_t size,
                       const EngineContent &content);

} // namespace motech_jolt

#endif

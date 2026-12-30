#include "world.h"

#include <Jolt/Physics/StateRecorder.h>

#include <algorithm>
#include <cstring>

namespace motech_jolt {

namespace {

constexpr uint32_t MAGIC = 0x314a544du; /* "MTJ1" */
constexpr uint32_t JOINT_BITS = 8;
constexpr uint32_t JOINT_MASK = (1u << JOINT_BITS) - 1u;

/*
 * A saved state is the header, one record per body slot, one per ragdoll slot, one per tie slot,
 * the contacts of the last step, the engine order of the joints, and then the state of the engine
 * itself.
 */

/** The first bytes of a state. */
struct Header {
    uint32_t magic;
    uint32_t abi_version;
    uint32_t body_slots;
    uint32_t ragdoll_slots;
    uint32_t joint_count; /* of the engine, ties included */
    uint32_t tie_slots;
    uint32_t contact_count;
    uint32_t reserved;
    uint64_t total;
    uint64_t digest; /* of the whole state, with this field 0 */
};

/** The digest of a state of at least a header. */
uint64_t digest_of(const uint8_t *state, size_t size) {
    Header header;
    std::memcpy(&header, state, sizeof(header));
    header.digest = 0;
    const uint64_t hash = motech_state_mix(MOTECH_STATE_HASH_START, &header, sizeof(header));
    return motech_state_mix(hash, state + sizeof(header), size - sizeof(header));
}

/** What a state keeps of one body slot. A free slot keeps its generation for the next id. */
struct BodyRecord {
    uint32_t used;
    uint32_t generation;
    uint32_t moving;
    MoTechRagdollId ragdoll;
    int32_t joint;
    MoTechBodyDesc desc;
};

/** What a state keeps of one ragdoll slot, followed by its joints when it is used. */
struct RagdollRecord {
    uint32_t used;
    uint32_t generation;
    uint32_t joint_count;
    DriveRecord drive;
};

/** What a state keeps of one tie slot. */
struct TieRecord {
    uint32_t used;
    uint32_t generation;
    MoTechBodyJointDesc desc;
    MoTechBodyJointDrive drive;
};

/** Every record is made of 4 byte words, or its unset padding would reach the saved bytes. */
static_assert(sizeof(TieRecord) == 8 + 12 + 2 * sizeof(MoTechPose) + 12 + 20);
static_assert(sizeof(MoTechContact) == 48);
static_assert(sizeof(BodyRecord) == 20 + sizeof(MoTechBodyDesc));
static_assert(sizeof(MoTechBodyDesc) == 104);
static_assert(sizeof(JointRecord) == MOTECH_RAGDOLL_BONE_BYTES + 12 + 2 * sizeof(MoTechPose) + 36);

/** Writes into memory of the caller and remembers when it ran out. */
class Writer final : public JPH::StateRecorder {
  public:
    Writer(void *memory, size_t bytes) : out(static_cast<uint8_t *>(memory)), room(bytes) {
    }
    void WriteBytes(const void *data, size_t count) override {
        if (count > room - used) {
            failed = true;
            return;
        }
        std::memcpy(out + used, data, count);
        used += count;
    }
    void ReadBytes(void *, size_t) override {
        failed = true;
    }
    bool IsEOF() const override {
        return false;
    }
    bool IsFailed() const override {
        return failed;
    }

    uint8_t *out;
    size_t room;
    size_t used = 0;
    bool failed = false;
};

/** Reads from memory of the caller and never past its end. */
class Reader final : public JPH::StateRecorder {
  public:
    Reader(const void *memory, size_t bytes)
        : in(static_cast<const uint8_t *>(memory)), size(bytes) {
    }
    void ReadBytes(void *data, size_t count) override {
        if (count > size - at) {
            failed = true;
            std::memset(data, 0, count);
            return;
        }
        std::memcpy(data, in + at, count);
        at += count;
    }
    void WriteBytes(const void *, size_t) override {
        failed = true;
    }
    bool IsEOF() const override {
        return failed;
    }
    bool IsFailed() const override {
        return failed;
    }

    const uint8_t *in;
    size_t size;
    size_t at = 0;
    bool failed = false;
};

/** Digests what the engine would write. */
class Hasher final : public JPH::StateRecorder {
  public:
    void WriteBytes(const void *data, size_t count) override {
        hash = motech_state_mix(hash, data, count);
    }
    void ReadBytes(void *, size_t) override {
    }
    bool IsEOF() const override {
        return false;
    }
    bool IsFailed() const override {
        return false;
    }

    uint64_t hash = MOTECH_STATE_HASH_START;
};

/** A ragdoll of a state, before it goes into its slot. */
struct SavedRagdoll {
    RagdollRecord record = {};
    std::vector<MoTechBodyId> bodies;
    std::vector<JointRecord> joints;
    std::vector<float> strengths;
    std::vector<uint64_t> touches;
};

/** Everything of a state but the part of the engine. */
struct Saved {
    std::vector<BodyRecord> bodies;
    std::vector<SavedRagdoll> ragdolls;
    std::vector<TieRecord> ties;
    std::vector<MoTechContact> contacts;
    std::vector<uint32_t> order;
};

/** One past the last slot that was ever used. The slots after it are as new. */
template <class Slot> uint32_t slots_seen(const std::vector<Slot> &slots) {
    size_t count = slots.size();
    while (count > 0 && !slots[count - 1].used && slots[count - 1].generation == 0) {
        count--;
    }
    return static_cast<uint32_t>(count);
}

/** The joints in the order of the engine, which decides the order of its solver. */
std::vector<uint32_t> joint_order(const MoTechPhysicsWorld &world) {
    std::vector<uint32_t> order;
    for (const JPH::Ref<JPH::Constraint> &joint : world.system.GetConstraints()) {
        order.push_back(static_cast<uint32_t>(joint->GetUserData()));
    }
    return order;
}

BodyRecord record_of(const BodySlot &slot) {
    BodyRecord r;
    std::memset(&r, 0, sizeof(r));
    r.used = slot.used ? 1 : 0;
    r.generation = slot.generation;
    if (slot.used) {
        r.moving = slot.moving ? 1 : 0;
        r.ragdoll = slot.ragdoll;
        r.joint = slot.joint;
        r.desc = slot.desc;
    }
    return r;
}

TieRecord record_of(const TieSlot &tie) {
    TieRecord r;
    std::memset(&r, 0, sizeof(r));
    r.used = tie.used ? 1 : 0;
    r.generation = tie.generation;
    if (tie.used) {
        r.desc = tie.desc;
        r.drive = tie.drive;
    }
    return r;
}

template <class T> void write_all(JPH::StateRecorder &w, const std::vector<T> &values) {
    if (!values.empty()) {
        w.WriteBytes(values.data(), values.size() * sizeof(T));
    }
}

template <class T> void read_all(Reader &r, std::vector<T> &values, size_t count) {
    if (count > r.size / sizeof(T)) {
        r.failed = true;
        return;
    }
    values.resize(count);
    if (count > 0) {
        r.ReadBytes(values.data(), count * sizeof(T));
    }
}

/** Writes a ragdoll slot with its bodies, its joints, the strength of each drive and the bones
 * that touch. */
void write_ragdoll(JPH::StateRecorder &w, const RagdollSlot &slot) {
    w.Write(RagdollRecord{slot.used ? 1u : 0u, slot.generation,
                          static_cast<uint32_t>(slot.joints.size()), slot.drive});
    write_all(w, slot.bodies);
    write_all(w, slot.joints);
    write_all(w, slot.strengths);
    write_all(w, slot.touches);
}

int state_save(MoTechPhysicsWorld *world, void *state, size_t capacity, size_t *size) {
    if (world == nullptr || state == nullptr || size == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    Writer w(state, std::min(capacity, world->config.state_bytes));
    const std::vector<uint32_t> order = joint_order(*world);
    Header header = {MAGIC,
                     MOTECH_ABI_VERSION,
                     slots_seen(world->bodies),
                     slots_seen(world->ragdolls),
                     static_cast<uint32_t>(order.size()),
                     slots_seen(world->ties),
                     static_cast<uint32_t>(world->contacts.size()),
                     0,
                     0,
                     0};
    w.Write(header);
    for (uint32_t i = 0; i < header.body_slots; i++) {
        w.Write(record_of(world->bodies[i]));
    }
    for (uint32_t i = 0; i < header.ragdoll_slots; i++) {
        write_ragdoll(w, world->ragdolls[i]);
    }
    for (uint32_t i = 0; i < header.tie_slots; i++) {
        w.Write(record_of(world->ties[i]));
    }
    write_all(w, world->contacts);
    write_all(w, order);
    world->system.SaveState(w);
    if (w.failed) {
        return MOTECH_ERR_FULL;
    }
    header.total = w.used;
    std::memcpy(state, &header, sizeof(header));
    header.digest = digest_of(w.out, w.used);
    std::memcpy(state, &header, sizeof(header));
    *size = w.used;
    return MOTECH_OK;
}

/** True when a body of a state names things that exist in the state and in the world. A bone must
 * be listed by its ragdoll, or nothing would ever build it. */
bool body_fits(MoTechPhysicsWorld &world, const Saved &saved, uint32_t index) {
    const BodyRecord &r = saved.bodies[index];
    if (r.used == 0) {
        return true;
    }
    if (r.used != 1 || r.moving > 1 || motech_body_validate(&r.desc) != MOTECH_OK ||
        !engine_can_hold(r.desc) || (r.desc.mesh != 0 && mesh_of(world, r.desc) == nullptr)) {
        return false;
    }
    if (r.ragdoll == 0) {
        return r.joint == -1;
    }
    const uint32_t owner = index_of(r.ragdoll);
    if (owner >= saved.ragdolls.size()) {
        return false;
    }
    const SavedRagdoll &doll = saved.ragdolls[owner];
    return doll.record.used == 1 && make_id(owner, doll.record.generation) == r.ragdoll &&
           r.joint >= 0 && static_cast<size_t>(r.joint) < doll.bodies.size() &&
           doll.bodies[static_cast<size_t>(r.joint)] == make_id(index, r.generation);
}

/** True when the motors of a ragdoll are off or in range. */
bool drive_fits(const DriveRecord &drive) {
    return drive.on == 0 || (drive.on == 1 && motor_fits(drive.hertz, drive.damping_ratio) &&
                             std::isfinite(drive.max_torque) && drive.max_torque > 0.0f);
}

/** True when a ragdoll of a state owns bodies of the state and is one that could be created. */
bool ragdoll_fits(const Saved &saved, uint32_t index) {
    const SavedRagdoll &doll = saved.ragdolls[index];
    if (doll.record.used == 0) {
        return doll.record.joint_count == 0;
    }
    if (doll.record.used != 1 || !drive_fits(doll.record.drive)) {
        return false;
    }
    const MoTechRagdollId id = make_id(index, doll.record.generation);
    std::vector<MoTechRagdollJoint> joints(doll.joints.size());
    for (size_t i = 0; i < joints.size(); i++) {
        const uint32_t place = index_of(doll.bodies[i]);
        const JointRecord &joint = doll.joints[i];
        if (place >= saved.bodies.size() || saved.bodies[place].used != 1 ||
            doll.bodies[i] != make_id(place, saved.bodies[place].generation) ||
            saved.bodies[place].ragdoll != id ||
            saved.bodies[place].joint != static_cast<int32_t>(i) ||
            !(doll.strengths[i] >= 0.0f && doll.strengths[i] <= 1.0f) ||
            std::memchr(joint.bone, 0, sizeof(joint.bone)) == nullptr ||
            !bone_fits(saved.bodies[place].desc) ||
            !anchors_fit(joint.parent_frame.position, joint.child_frame.position)) {
            return false;
        }
        joints[i] = {joint.bone,
                     joint.parent,
                     joint.kind,
                     joint.anatomy,
                     saved.bodies[place].desc,
                     joint.parent_frame,
                     joint.child_frame,
                     joint.bend,
                     joint.bend_min,
                     joint.bend_max,
                     joint.side_min,
                     joint.side_max,
                     joint.twist,
                     joint.friction_torque};
    }
    const MoTechRagdollDesc desc = {joints.data(), joints.size()};
    return motech_ragdoll_validate(&desc) == MOTECH_OK &&
           touches_fit(doll.joints, doll.touches.data());
}

/** Finds a loose body that a state holds, or returns null. */
const MoTechBodyDesc *loose_body(const Saved &saved, MoTechBodyId id) {
    const uint32_t index = index_of(id);
    if (index >= saved.bodies.size()) {
        return nullptr;
    }
    const BodyRecord &r = saved.bodies[index];
    const bool same = r.used == 1 && r.ragdoll == 0 && make_id(index, r.generation) == id;
    return same ? &r.desc : nullptr;
}

/** True when a tie of a state is one that could be created and driven between its bodies. */
bool tie_record_fits(const MoTechPhysicsWorld &world, const Saved &saved, const TieRecord &r) {
    if (r.used == 0) {
        return true;
    }
    if (r.used != 1 || motech_body_joint_validate(&r.desc) != MOTECH_OK) {
        return false;
    }
    const MoTechBodyDesc *a = loose_body(saved, r.desc.body_a);
    const MoTechBodyDesc *b = loose_body(saved, r.desc.body_b);
    if (a == nullptr || b == nullptr || !tie_fits(world, r.desc, *a, *b)) {
        return false;
    }
    MoTechBodyJointDrive drive = {};
    return motech_body_joint_drive_read(r.desc.kind, &r.drive, &drive) == MOTECH_OK &&
           tie_drive_fits(drive);
}

/** True when the order names every joint of every ragdoll and every tie of the state once. */
bool order_fits(const Saved &saved) {
    std::vector<uint32_t> want;
    for (uint32_t doll = 0; doll < saved.ragdolls.size(); doll++) {
        for (size_t joint = 1; joint < saved.ragdolls[doll].joints.size(); joint++) {
            want.push_back((doll << JOINT_BITS) | static_cast<uint32_t>(joint));
        }
    }
    for (uint32_t tie = 0; tie < saved.ties.size(); tie++) {
        if (saved.ties[tie].used != 0) {
            want.push_back(TIE_NAME | tie);
        }
    }
    std::vector<uint32_t> have = saved.order;
    std::sort(have.begin(), have.end());
    return have == want;
}

/** What the engine section of a state with fitting records has to hold. */
EngineContent content_of(const Saved &saved) {
    EngineContent content;
    for (uint32_t i = 0; i < saved.bodies.size(); i++) {
        const BodyRecord &r = saved.bodies[i];
        if (r.used != 0) {
            content.bodies.push_back({engine_id(i, r.generation).GetIndexAndSequenceNumber(),
                                      r.desc.motion == MOTECH_MOTION_FIXED});
        }
    }
    for (uint32_t name : saved.order) {
        if ((name & TIE_NAME) != 0) {
            const uint32_t kind = saved.ties[name & ~TIE_NAME].desc.kind;
            content.joint_kinds.push_back(kind == MOTECH_BODY_JOINT_FIXED ? EngineJoint::Welded
                                                                          : EngineJoint::Driven);
            continue;
        }
        const SavedRagdoll &doll = saved.ragdolls[name >> JOINT_BITS];
        content.joint_kinds.push_back(doll.joints[name & JOINT_MASK].kind == MOTECH_JOINT_HINGE
                                          ? EngineJoint::Hinge
                                          : EngineJoint::Ball);
    }
    return content;
}

/** True when the world has room for everything that a header counts. */
bool header_fits(const MoTechPhysicsWorld &world, const Header &header) {
    return header.body_slots <= world.bodies.size() &&
           header.ragdoll_slots <= world.ragdolls.size() &&
           header.tie_slots <= world.bodies.size() &&
           header.contact_count <= world.config.max_contacts;
}

/** True when every record of a state names things that exist and could have been created. */
bool records_fit(MoTechPhysicsWorld &world, const Saved &saved) {
    for (uint32_t i = 0; i < saved.bodies.size(); i++) {
        if (!body_fits(world, saved, i)) {
            return false;
        }
    }
    for (uint32_t i = 0; i < saved.ragdolls.size(); i++) {
        if (!ragdoll_fits(saved, i)) {
            return false;
        }
    }
    const bool tied =
        std::all_of(saved.ties.begin(), saved.ties.end(), [&world, &saved](const TieRecord &tie) {
            return tie_record_fits(world, saved, tie);
        });
    return tied && contacts_fit(saved.contacts) && order_fits(saved);
}

/** Reads the records of a state and checks all of it before the world changes. */
int read_saved(MoTechPhysicsWorld &world, Reader &r, Saved &out) {
    Header header = {};
    r.Read(header);
    if (r.failed || header.magic != MAGIC || header.total != r.size) {
        return MOTECH_ERR_FORMAT;
    }
    if (header.abi_version != MOTECH_ABI_VERSION) {
        return MOTECH_ERR_VERSION;
    }
    if (header.reserved != 0 || header.digest != digest_of(r.in, r.size)) {
        return MOTECH_ERR_FORMAT;
    }
    if (!header_fits(world, header)) {
        return MOTECH_ERR_FULL;
    }
    read_all(r, out.bodies, header.body_slots);
    out.ragdolls.resize(header.ragdoll_slots);
    for (SavedRagdoll &doll : out.ragdolls) {
        r.Read(doll.record);
        if (r.failed || doll.record.joint_count > MOTECH_RAGDOLL_MAX_JOINTS) {
            return MOTECH_ERR_FORMAT;
        }
        read_all(r, doll.bodies, doll.record.joint_count);
        read_all(r, doll.joints, doll.record.joint_count);
        read_all(r, doll.strengths, doll.record.joint_count);
        read_all(r, doll.touches, doll.record.joint_count);
    }
    read_all(r, out.ties, header.tie_slots);
    read_all(r, out.contacts, header.contact_count);
    read_all(r, out.order, header.joint_count);
    const bool fits = !r.failed && records_fit(world, out) &&
                      engine_state_fits(world, r.in + r.at, r.size - r.at, content_of(out));
    return fits ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** The words of a list of records, since a record with floats has more than one form of a value. */
template <class T> std::vector<uint32_t> words_of(const T *records, size_t count) {
    static_assert(sizeof(T) % sizeof(uint32_t) == 0);
    std::vector<uint32_t> words(count * sizeof(T) / sizeof(uint32_t));
    if (!words.empty()) {
        std::memcpy(words.data(), records, count * sizeof(T));
    }
    return words;
}

/** Copies the matter that body_set_matter may change. */
void copy_matter(MoTechBodyDesc &to, const MoTechBodyDesc &from) {
    to.mass = from.mass;
    to.friction = from.friction;
    to.bounce = from.bounce;
    to.damping = from.damping;
    to.spin_damping = from.spin_damping;
}

/** True when a slot holds the very body of the state. An equal id alone does not prove it, since
 * the match may have taken another way after the save. Only the mask and the matter may differ,
 * and a bone never changes its mass. */
bool same_body(const BodySlot &slot, const BodyRecord &r) {
    BodyRecord mine = record_of(slot);
    const float mass = mine.desc.mass;
    copy_matter(mine.desc, r.desc);
    if (slot.ragdoll != 0) {
        mine.desc.mass = mass;
    }
    mine.desc.mask = r.desc.mask;
    mine.moving = r.moving;
    return mine.used == 1 && words_of(&mine, 1) == words_of(&r, 1);
}

/** True when a slot holds the very ragdoll of the state, with all its bodies. */
bool same_ragdoll(const MoTechPhysicsWorld &world, uint32_t index, const Saved &saved) {
    if (index >= saved.ragdolls.size() || saved.ragdolls[index].record.used == 0) {
        return false;
    }
    const RagdollSlot &slot = world.ragdolls[index];
    const SavedRagdoll &doll = saved.ragdolls[index];
    if (slot.generation != doll.record.generation || slot.bodies != doll.bodies ||
        words_of(slot.joints.data(), slot.joints.size()) !=
            words_of(doll.joints.data(), doll.joints.size())) {
        return false;
    }
    return std::all_of(doll.bodies.begin(), doll.bodies.end(), [&](MoTechBodyId id) {
        return same_body(world.bodies[index_of(id)], saved.bodies[index_of(id)]);
    });
}

/** True when a slot holds the very tie of the state between the very same bodies. Only the drive
 * may differ. */
bool same_tie(const MoTechPhysicsWorld &world, uint32_t index, const Saved &saved) {
    if (index >= saved.ties.size() || saved.ties[index].used == 0) {
        return false;
    }
    const TieSlot &tie = world.ties[index];
    const TieRecord &r = saved.ties[index];
    if (tie.generation != r.generation || words_of(&tie.desc, 1) != words_of(&r.desc, 1)) {
        return false;
    }
    const uint32_t a = index_of(r.desc.body_a);
    const uint32_t b = index_of(r.desc.body_b);
    return same_body(world.bodies[a], saved.bodies[a]) &&
           same_body(world.bodies[b], saved.bodies[b]);
}

/** Takes every tie, ragdoll and body out of the world that the state does not hold. */
void remove_others(MoTechPhysicsWorld &world, const Saved &saved) {
    /* ties first, since one holds on to its bodies */
    for (uint32_t i = 0; i < world.ties.size(); i++) {
        if (world.ties[i].used && !same_tie(world, i, saved)) {
            drop_tie(world, i);
            world.ties[i] = TieSlot{};
        }
    }
    for (uint32_t i = 0; i < world.ragdolls.size(); i++) {
        RagdollSlot &slot = world.ragdolls[i];
        if (slot.used && !same_ragdoll(world, i, saved)) {
            drop_ragdoll(world, i);
            for (MoTechBodyId id : slot.bodies) {
                world.bodies[index_of(id)] = BodySlot{};
            }
            slot = RagdollSlot{};
        }
    }
    for (uint32_t i = 0; i < world.bodies.size(); i++) {
        BodySlot &slot = world.bodies[i];
        const bool kept = i < saved.bodies.size() && same_body(slot, saved.bodies[i]);
        if (slot.used && slot.ragdoll == 0 && !kept) {
            drop_body(world, i);
            slot = BodySlot{};
        }
    }
}

/** Fills every body slot from the state and builds the bodies that are missing. */
bool bring_bodies(MoTechPhysicsWorld &world, const Saved &saved) {
    bool ok = true;
    for (uint32_t i = 0; i < world.bodies.size(); i++) {
        BodySlot &slot = world.bodies[i];
        const BodyRecord r = i < saved.bodies.size() ? saved.bodies[i] : BodyRecord{};
        const bool missing = r.used != 0 && !slot.used;
        slot.generation = r.generation;
        slot.used = r.used != 0;
        if (!slot.used) {
            continue;
        }
        slot.moving = r.moving != 0;
        slot.ragdoll = r.ragdoll;
        slot.joint = r.joint;
        const bool masked = slot.desc.mask != r.desc.mask;
        MoTechBodyDesc before = slot.desc;
        before.mask = r.desc.mask;
        const bool changed = words_of(&before, 1) != words_of(&r.desc, 1);
        slot.desc = r.desc;
        if (missing && r.ragdoll == 0) {
            ok = build_body(world, i, false) && ok;
        }
        if (!missing && masked) {
            world.bodies_api().SetObjectLayer(engine_id(i, slot.generation), layer_of(slot.desc));
        }
        if (!missing && changed) {
            apply_matter(world, i); /* the engine saves none of it */
        }
    }
    return ok;
}

/** Fills every ragdoll slot from the state and builds the ragdolls that are missing. */
bool bring_ragdolls(MoTechPhysicsWorld &world, const Saved &saved) {
    bool ok = true;
    for (uint32_t i = 0; i < world.ragdolls.size(); i++) {
        RagdollSlot &slot = world.ragdolls[i];
        if (i >= saved.ragdolls.size() || saved.ragdolls[i].record.used == 0) {
            slot.generation = i < saved.ragdolls.size() ? saved.ragdolls[i].record.generation : 0;
            continue;
        }
        const SavedRagdoll &doll = saved.ragdolls[i];
        const bool missing = !slot.used;
        slot.used = true;
        slot.generation = doll.record.generation;
        slot.drive = doll.record.drive;
        slot.bodies = doll.bodies;
        slot.joints = doll.joints;
        slot.strengths = doll.strengths;
        const bool regrouped = !missing && slot.touches != doll.touches;
        slot.touches = doll.touches;
        ok = (!missing || build_ragdoll(world, i, false)) && ok;
        if (regrouped) {
            apply_touches(world, i); /* the engine saves no collision group */
        }
        apply_drive(slot);
    }
    return ok;
}

/** Fills every tie slot from the state and builds the ties that are missing. */
void bring_ties(MoTechPhysicsWorld &world, const Saved &saved) {
    if (world.ties.size() < saved.ties.size()) {
        world.ties.resize(saved.ties.size());
    }
    for (uint32_t i = 0; i < world.ties.size(); i++) {
        TieSlot &tie = world.ties[i];
        const TieRecord r = i < saved.ties.size() ? saved.ties[i] : TieRecord{};
        tie.generation = r.generation;
        if (r.used == 0) {
            continue;
        }
        tie.desc = r.desc;
        tie.drive = r.drive;
        if (tie.used) {
            apply_tie_drive(tie); /* the engine saves neither the spring nor the force */
        } else {
            tie.used = true;
            build_tie(world, i);
        }
    }
}

/** Finds a joint of the engine by its name, or returns null. */
JPH::Constraint *joint_named(const MoTechPhysicsWorld &world, uint32_t name) {
    if ((name & TIE_NAME) != 0) {
        const uint32_t tie = name & ~TIE_NAME;
        return tie < world.ties.size() ? world.ties[tie].constraint.GetPtr() : nullptr;
    }
    const uint32_t doll = name >> JOINT_BITS;
    const uint32_t joint = name & JOINT_MASK;
    if (doll >= world.ragdolls.size() || joint >= world.ragdolls[doll].constraints.size()) {
        return nullptr;
    }
    return world.ragdolls[doll].constraints[joint].GetPtr();
}

/** Puts the joints of the engine into the order of the state. */
bool order_joints(MoTechPhysicsWorld &world, const std::vector<uint32_t> &order) {
    if (joint_order(world) == order) {
        return true;
    }
    std::vector<JPH::Constraint *> joints;
    for (uint32_t name : order) {
        JPH::Constraint *joint = joint_named(world, name);
        if (joint == nullptr) {
            return false;
        }
        joints.push_back(joint);
    }
    if (joints.size() != world.system.GetConstraints().size()) {
        return false;
    }
    const int count = static_cast<int>(joints.size());
    world.system.RemoveConstraints(joints.data(), count);
    world.system.AddConstraints(joints.data(), count);
    return true;
}

int state_restore(MoTechPhysicsWorld *world, const void *state, size_t size) {
    if (world == nullptr || state == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    Reader r(state, size);
    Saved saved;
    int rc = read_saved(*world, r, saved);
    if (rc != MOTECH_OK) {
        return rc;
    }
    remove_others(*world, saved);
    if (!bring_bodies(*world, saved) || !bring_ragdolls(*world, saved)) {
        return MOTECH_ERR_FORMAT;
    }
    bring_ties(*world, saved);
    world->contacts = saved.contacts;
    if (!order_joints(*world, saved.order) || !world->system.RestoreState(r) || r.failed) {
        return MOTECH_ERR_FORMAT;
    }
    return MOTECH_OK;
}

/** Digests the live state of a body next to its record. */
void hash_body(Hasher &h, MoTechPhysicsWorld &world, uint32_t index) {
    const BodySlot &slot = world.bodies[index];
    h.Write(record_of(slot));
    if (!slot.used) {
        return;
    }
    const JPH::BodyID id = engine_id(index, slot.generation);
    JPH::RVec3 position;
    JPH::Quat rotation;
    JPH::Vec3 velocity;
    JPH::Vec3 spin;
    world.bodies_api().GetPositionAndRotation(id, position, rotation);
    world.bodies_api().GetLinearAndAngularVelocity(id, velocity, spin);
    const MoTechBodyState now = {from_jolt(JPH::Vec3(position)), from_jolt(rotation),
                                 from_jolt(velocity), from_jolt(spin),
                                 world.bodies_api().IsActive(id) ? 0u : 1u};
    static_assert(sizeof(now) == 14 * sizeof(float));
    h.Write(now);
}

int state_hash(MoTechPhysicsWorld *world, uint64_t *out) {
    if (world == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    Hasher h;
    for (uint32_t i = 0; i < slots_seen(world->bodies); i++) {
        hash_body(h, *world, i);
    }
    for (uint32_t i = 0; i < slots_seen(world->ragdolls); i++) {
        write_ragdoll(h, world->ragdolls[i]);
    }
    for (uint32_t i = 0; i < slots_seen(world->ties); i++) {
        h.Write(record_of(world->ties[i]));
    }
    /* the solver order of the joints, and the impulses, motors and targets of each */
    for (const JPH::Ref<JPH::Constraint> &joint : world->system.GetConstraints()) {
        h.Write(static_cast<uint32_t>(joint->GetUserData()));
        joint->SaveState(h);
    }
    *out = h.hash;
    return MOTECH_OK;
}

} // namespace

void fill_state_calls(MoTechPhysicsApi &api) {
    api.state_save = state_save;
    api.state_restore = state_restore;
    api.state_hash = state_hash;
}

} // namespace motech_jolt

#include "world.h"

#include <Jolt/Physics/Collision/EstimateCollisionResponse.h>
#include <Jolt/Physics/StateRecorder.h>

#include <algorithm>
#include <cstring>

/*
 * The contacts of a step. The engine tells of a touch before it solves it, on any thread, so the
 * log keeps the speed from there. The push it applied is read back from its contact cache after
 * each collision step. A sort gives every thread count the same list.
 */

namespace motech_jolt {

namespace {

/** The name of a pair of engine bodies, the lower id first as the engine sorts them. */
uint64_t pair_name(uint32_t first, uint32_t second) {
    return (static_cast<uint64_t>(first) << 32) | second;
}

/** Collects what the engine saves of its contact cache. */
class CacheBytes final : public JPH::StateRecorder {
  public:
    explicit CacheBytes(std::vector<uint8_t> &memory) : bytes(memory) {
        bytes.clear();
    }
    void WriteBytes(const void *data, size_t count) override {
        const auto *from = static_cast<const uint8_t *>(data);
        bytes.insert(bytes.end(), from, from + count);
    }
    void ReadBytes(void *, size_t) override {
    }
    bool IsEOF() const override {
        return false;
    }
    bool IsFailed() const override {
        return false;
    }

  private:
    std::vector<uint8_t> &bytes;
};

/** Walks over the bytes that the engine has just written, in the layout of its pinned version. */
class Walk {
  public:
    explicit Walk(const std::vector<uint8_t> &memory) : at(memory.data()) {
    }
    template <class T> T take() {
        T value;
        std::memcpy(&value, at, sizeof(T));
        at += sizeof(T);
        return value;
    }
    void skip(size_t count) {
        at += count;
    }

  private:
    const uint8_t *at;
};

constexpr size_t PAIR_WAY_BYTES = 6 * sizeof(float);
constexpr size_t MANIFOLD_KEY_BYTES = 4 * sizeof(uint32_t);
constexpr size_t MANIFOLD_VALUE_BYTES = 6 * sizeof(float);
constexpr size_t POINT_WAY_BYTES = 6 * sizeof(float);

/** The push of all points between two bodies, summed in the order of the engine. */
float take_pair_push(Walk &walk) {
    float push = 0.0f;
    walk.skip(PAIR_WAY_BYTES);
    const auto manifolds = walk.take<uint32_t>();
    for (uint32_t i = 0; i < manifolds; i++) {
        walk.skip(MANIFOLD_KEY_BYTES);
        const auto points = walk.take<uint16_t>();
        walk.skip(MANIFOLD_VALUE_BYTES);
        for (uint32_t point = 0; point < points; point++) {
            walk.skip(POINT_WAY_BYTES);
            push += walk.take<float>();
        }
    }
    return push;
}

/** True when a body is swept, so the engine may stop it without a record of the push. */
bool is_swept(const JPH::Body &body) {
    return body.IsDynamic() &&
           body.GetMotionProperties()->GetMotionQuality() == JPH::EMotionQuality::LinearCast;
}

/** The push that stops two bodies which touch nothing else. */
float estimated_push(const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &manifold,
                     const JPH::ContactSettings &settings) {
    JPH::CollisionEstimationResult result;
    JPH::EstimateCollisionResponse(a, b, manifold, result, settings);
    float push = 0.0f;
    for (const float part : result.mContactImpulse) {
        push += part;
    }
    return push;
}

/** True when a contact comes before another in the list of the contract. */
bool contact_before(const MoTechContact &x, const MoTechContact &y) {
    return x.body_a != y.body_a ? x.body_a < y.body_a : x.body_b < y.body_b;
}

/** Adds a later touch of the same two bodies to a contact. The first of the fastest stays. */
void merge(MoTechContact &into, const MoTechContact &later) {
    const float push = into.impulse + later.impulse;
    if (later.speed > into.speed) {
        into = later;
    }
    into.impulse = push;
}

/** A touch as the contract lists it, with the lower id first. */
MoTechContact contact_of(const MoTechPhysicsWorld &world, const Touch &touch, float push) {
    const uint32_t one = JPH::BodyID(touch.first).GetIndex();
    const uint32_t two = JPH::BodyID(touch.second).GetIndex();
    const MoTechBodyId a = make_id(one, world.bodies[one].generation);
    const MoTechBodyId b = make_id(two, world.bodies[two].generation);
    if (a < b) {
        return {a,           b,   touch.surface_a, touch.surface_b, touch.point, touch.normal,
                touch.speed, push};
    }
    return {b,
            a,
            touch.surface_b,
            touch.surface_a,
            touch.point,
            motech_vec3_scale(touch.normal, -1.0f),
            touch.speed,
            push};
}

int contacts(MoTechPhysicsWorld *world, MoTechContact *out, size_t capacity, size_t *count) {
    if (world == nullptr || count == nullptr || (out == nullptr && capacity > 0)) {
        return MOTECH_ERR_INVALID;
    }
    *count = world->contacts.size();
    if (capacity < world->contacts.size()) {
        return MOTECH_ERR_FULL;
    }
    std::copy(world->contacts.begin(), world->contacts.end(), out);
    return MOTECH_OK;
}

} // namespace

void ContactLog::OnContactAdded(const JPH::Body &a, const JPH::Body &b,
                                const JPH::ContactManifold &manifold,
                                JPH::ContactSettings &settings) {
    note(a, b, manifold, settings);
}

void ContactLog::OnContactPersisted(const JPH::Body &a, const JPH::Body &b,
                                    const JPH::ContactManifold &manifold,
                                    JPH::ContactSettings &settings) {
    note(a, b, manifold, settings);
}

void ContactLog::note(const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &manifold,
                      const JPH::ContactSettings &settings) {
    Touch touch = {};
    touch.first = a.GetID().GetIndexAndSequenceNumber();
    touch.second = b.GetID().GetIndexAndSequenceNumber();
    touch.surface_a = surface_of(world.bodies[a.GetID().GetIndex()], a, manifold.mSubShapeID1);
    touch.surface_b = surface_of(world.bodies[b.GetID().GetIndex()], b, manifold.mSubShapeID2);
    touch.normal = from_jolt(manifold.mWorldSpaceNormal);
    touch.depth = manifold.mPenetrationDepth;
    touch.speed = -1.0f;
    for (JPH::uint i = 0; i < manifold.mRelativeContactPointsOn1.size(); i++) {
        const JPH::RVec3 on_a = manifold.GetWorldSpaceContactPointOn1(i);
        const JPH::RVec3 on_b = manifold.GetWorldSpaceContactPointOn2(i);
        const float closing =
            (a.GetPointVelocity(on_a) - b.GetPointVelocity(on_b)).Dot(manifold.mWorldSpaceNormal);
        const float speed = std::max(closing, 0.0f);
        if (speed > touch.speed) {
            touch.speed = speed;
            touch.point = from_jolt(JPH::Vec3(on_a));
        }
    }
    if (is_swept(a) || is_swept(b)) {
        touch.estimate = estimated_push(a, b, manifold, settings);
    }
    const std::lock_guard<std::mutex> hold(lock);
    touches.push_back(touch);
}

void ContactLog::read_pushes() {
    CacheBytes saved(bytes);
    world.system.SaveState(saved, JPH::EStateRecorderState::Contacts);
    pushes.clear();
    Walk walk(bytes);
    (void)walk.take<JPH::EStateRecorderState>();
    const auto pairs = walk.take<uint32_t>();
    for (uint32_t i = 0; i < pairs; i++) {
        const auto first = walk.take<uint32_t>();
        const auto second = walk.take<uint32_t>();
        pushes.push_back({pair_name(first, second), take_pair_push(walk), false});
    }
    /* then the contacts that only a sweep found */
    const auto swept = walk.take<uint32_t>();
    for (uint32_t i = 0; i < swept; i++) {
        const auto first = walk.take<uint32_t>();
        walk.skip(sizeof(uint32_t));
        const auto second = walk.take<uint32_t>();
        walk.skip(sizeof(uint32_t));
        pushes.push_back({pair_name(first, second), 0.0f, true});
    }
    std::stable_sort(pushes.begin(), pushes.end(),
                     [](const Push &x, const Push &y) { return x.pair < y.pair; });
}

void ContactLog::list_pair(const Touch *begin, const Touch *end) {
    const uint64_t pair = pair_name(begin->first, begin->second);
    float push = 0.0f;
    bool swept = false;
    const auto from = std::lower_bound(pushes.begin(), pushes.end(), pair,
                                       [](const Push &x, uint64_t name) { return x.pair < name; });
    for (auto place = from; place != pushes.end() && place->pair == pair; ++place) {
        push += place->impulse;
        swept = swept || place->swept;
    }
    float depth = begin->depth;
    float estimate = 0.0f;
    MoTechContact sum = contact_of(world, *begin, 0.0f);
    for (const Touch *touch = begin; touch != end; ++touch) {
        depth = std::max(depth, touch->depth);
        estimate = std::max(estimate, touch->estimate);
        merge(sum, contact_of(world, *touch, 0.0f));
    }
    sum.impulse = swept ? push + estimate : push;
    /* the engine also tells of bodies that are only near each other */
    if (sum.impulse > 0.0f || depth >= 0.0f || swept) {
        world.contacts.push_back(sum);
    }
}

void ContactLog::end_collision_step() {
    if (touches.empty()) {
        return;
    }
    read_pushes();
    /* the engine tells of one pair on one thread, so its touches keep their order */
    std::stable_sort(touches.begin(), touches.end(), [](const Touch &x, const Touch &y) {
        return pair_name(x.first, x.second) < pair_name(y.first, y.second);
    });
    const Touch *begin = touches.data();
    const Touch *end = begin + touches.size();
    while (begin != end) {
        const Touch *next = begin;
        while (next != end && next->first == begin->first && next->second == begin->second) {
            ++next;
        }
        list_pair(begin, next);
        begin = next;
    }
    touches.clear();
}

bool ContactLog::end_step() {
    std::vector<MoTechContact> &list = world.contacts;
    std::stable_sort(list.begin(), list.end(), contact_before);
    size_t kept = 0;
    for (size_t i = 0; i < list.size(); i++) {
        if (kept > 0 && !contact_before(list[kept - 1], list[i])) {
            merge(list[kept - 1], list[i]);
        } else {
            list[kept++] = list[i];
        }
    }
    const size_t most = world.config.max_contacts;
    list.resize(std::min(kept, most));
    return kept <= most;
}

bool contacts_fit(const std::vector<MoTechContact> &list) {
    for (size_t i = 0; i < list.size(); i++) {
        const MoTechContact &c = list[i];
        const bool finite = std::isfinite(motech_vec3_length(c.point)) &&
                            std::isfinite(motech_vec3_length(c.normal)) && std::isfinite(c.speed) &&
                            std::isfinite(c.impulse);
        if (!finite || c.speed < 0.0f || c.impulse < 0.0f || c.body_a == 0 ||
            c.body_a >= c.body_b || (i > 0 && !contact_before(list[i - 1], c))) {
            return false;
        }
    }
    return true;
}

void fill_contact_calls(MoTechPhysicsApi &api) {
    api.contacts = contacts;
}

} // namespace motech_jolt

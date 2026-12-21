#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>

#include <cmath>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <vector>

extern "C" {
#include "motech/physics_jolt.h"
}

namespace {
std::mutex registration;
size_t worlds;
constexpr unsigned capacity = 4096;

struct Body {
    JPH::BodyID id;
    MoTechRagdollId doll;
    int32_t joint;
    bool dynamic;
};

struct Skeleton {
    std::vector<std::pair<std::string, MoTechBodyId>> bones;
    std::vector<JPH::Ref<JPH::Constraint>> links;
};

bool validVector(MoTechVec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

JPH::Vec3 vec(MoTechVec3 v) {
    return {v.x, v.y, v.z};
}

MoTechVec3 unpack(JPH::Vec3 v) {
    return {v.GetX(), v.GetY(), v.GetZ()};
}

bool validBody(const MoTechBodyDesc &d) {
    if (!validVector(d.position) || !validVector(d.size) || !std::isfinite(d.mass) || d.mass < 0 ||
        d.size.x <= 0)
        return false;
    return d.shape == MOTECH_SHAPE_SPHERE ||
           (d.shape == MOTECH_SHAPE_BOX && d.size.y > 0 && d.size.z > 0);
}
} // namespace

// Coincident spheres moving together have no contact normal. Picking an
// arbitrary axis would separate identical trajectories without an impact.
class SphereContacts final : public JPH::ContactListener {
  public:
    JPH::ValidateResult OnContactValidate(const JPH::Body &a, const JPH::Body &b, JPH::RVec3Arg,
                                          const JPH::CollideShapeResult &) override {
        if (a.IsDynamic() && b.IsDynamic() &&
            a.GetShape()->GetSubType() == JPH::EShapeSubType::Sphere &&
            b.GetShape()->GetSubType() == JPH::EShapeSubType::Sphere &&
            a.GetPosition() == b.GetPosition() && a.GetLinearVelocity() == b.GetLinearVelocity())
            return JPH::ValidateResult::RejectAllContactsForThisBodyPair;
        return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    }
};

struct MoTechJoltWorld {
    SphereContacts contacts;
    JPH::BroadPhaseLayerInterfaceTable layers{2, 2};
    JPH::ObjectLayerPairFilterTable pairs{2};
    JPH::JobSystemSingleThreaded jobs{JPH::cMaxPhysicsJobs};
    JPH::TempAllocatorImpl scratch{8 * 1024 * 1024};
    JPH::ObjectVsBroadPhaseLayerFilterTable broad;
    JPH::PhysicsSystem system;
    std::map<MoTechBodyId, Body> bodies;
    std::map<MoTechRagdollId, Skeleton> dolls;
    MoTechBodyId nextBody = 1;
    MoTechRagdollId nextDoll = 1;
    bool gravitySet = false;

    // The broad phase table snapshots both filters at construction.
    JPH::ObjectVsBroadPhaseLayerFilterTable filters() {
        layers.MapObjectToBroadPhaseLayer(1, JPH::BroadPhaseLayer(1));
        pairs.EnableCollision(0, 1);
        pairs.EnableCollision(1, 1);
        return {layers, 2, pairs, 2};
    }

    MoTechJoltWorld() : broad(filters()) {
        system.Init(capacity, 0, 16384, 8192, layers, broad, pairs);
        system.SetContactListener(&contacts);
    }

    MoTechBodyId add(const MoTechBodyDesc &d, MoTechRagdollId doll, int32_t joint) {
        if (!nextBody || bodies.size() == capacity)
            return 0;
        JPH::RefConst<JPH::Shape> shape;
        if (d.shape == MOTECH_SHAPE_SPHERE)
            shape = new JPH::SphereShape(d.size.x);
        else
            shape = new JPH::BoxShape(vec(d.size), 0);
        const bool dynamic = d.mass > 0;
        JPH::BodyCreationSettings settings(
            shape, vec(d.position), JPH::Quat::sIdentity(),
            dynamic ? JPH::EMotionType::Dynamic : JPH::EMotionType::Static, dynamic ? 1 : 0);
        settings.mUserData = nextBody;
        settings.mLinearDamping = settings.mAngularDamping = 0;
        if (dynamic) {
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass = d.mass;
        }
        auto id = system.GetBodyInterface().CreateAndAddBody(
            settings, dynamic ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
        if (id.IsInvalid())
            return 0;
        bodies.emplace(nextBody, Body{id, doll, joint, dynamic});
        return nextBody++;
    }

    void remove(MoTechBodyId key) {
        auto id = bodies.at(key).id;
        auto &api = system.GetBodyInterface();
        api.RemoveBody(id);
        api.DestroyBody(id);
        bodies.erase(key);
    }

    void removeDoll(MoTechRagdollId key) {
        auto &doll = dolls.at(key);
        for (auto &link : doll.links)
            system.RemoveConstraint(link);
        doll.links.clear();
        for (auto &bone : doll.bones)
            remove(bone.second);
        dolls.erase(key);
    }

    ~MoTechJoltWorld() {
        while (!dolls.empty())
            removeDoll(dolls.begin()->first);
        while (!bodies.empty())
            remove(bodies.begin()->first);
    }
};

namespace {
MoTechJoltWorld &world(void *self) {
    if (!self)
        std::abort();
    return *static_cast<MoTechJoltWorld *>(self);
}

void gravity(void *self, MoTechVec3 g) {
    auto &w = world(self);
    if (!validVector(g))
        std::abort();
    w.system.SetGravity(vec(g));
    w.gravitySet = true;
}

void step(void *self, double dt) {
    auto &w = world(self);
    float time = static_cast<float>(dt);
    if (!w.gravitySet || !std::isfinite(time) || time <= 0 ||
        w.system.Update(time, 1, &w.scratch, &w.jobs) != JPH::EPhysicsUpdateError::None)
        std::abort();
}

MoTechBodyId create(void *self, const MoTechBodyDesc *d) {
    return self && d && validBody(*d) ? world(self).add(*d, 0, -1) : 0;
}

int destroy(void *self, MoTechBodyId key) {
    if (!self || !key)
        return MOTECH_ERR_INVALID;
    auto &w = world(self);
    auto it = w.bodies.find(key);
    if (it == w.bodies.end())
        return MOTECH_ERR_NOT_FOUND;
    if (it->second.doll)
        return MOTECH_ERR_CONTRACT;
    w.remove(key);
    return MOTECH_OK;
}

int state(void *self, MoTechBodyId key, MoTechBodyState *out) {
    if (!self || !key || !out)
        return MOTECH_ERR_INVALID;
    auto &w = world(self);
    auto it = w.bodies.find(key);
    if (it == w.bodies.end())
        return MOTECH_ERR_NOT_FOUND;
    auto &api = w.system.GetBodyInterface();
    auto id = it->second.id;
    *out = {unpack(api.GetPosition(id)), unpack(api.GetLinearVelocity(id))};
    return MOTECH_OK;
}

int impulse(void *self, MoTechBodyId key, MoTechVec3 value) {
    if (!self || !key || !validVector(value))
        return MOTECH_ERR_INVALID;
    auto &w = world(self);
    auto it = w.bodies.find(key);
    if (it == w.bodies.end())
        return MOTECH_ERR_NOT_FOUND;
    if (!it->second.dynamic)
        return MOTECH_ERR_READONLY;
    w.system.GetBodyInterface().AddImpulse(it->second.id, vec(value));
    return MOTECH_OK;
}

int raycast(void *self, MoTechVec3 origin, MoTechVec3 direction, float distance,
            MoTechRayHit *hit) {
    if (!self || !hit || !validVector(origin) || !validVector(direction) ||
        std::abs(motech_vec3_dot(direction, direction) - 1) > 1e-5f || !std::isfinite(distance) ||
        distance <= 0)
        return MOTECH_ERR_INVALID;
    auto &w = world(self);
    JPH::RRayCast ray(vec(origin), vec(direction) * distance);
    JPH::RayCastResult result;
    if (!w.system.GetNarrowPhaseQuery().CastRay(ray, result))
        return 0;
    auto key = static_cast<MoTechBodyId>(w.system.GetBodyInterface().GetUserData(result.mBodyID));
    const auto &body = w.bodies.at(key);
    *hit = {key, body.doll, body.joint, result.mFraction * distance,
            unpack(ray.GetPointOnRay(result.mFraction))};
    return 1;
}

MoTechRagdollId createDoll(void *self, const MoTechRagdollDesc *d) {
    if (!self || motech_ragdoll_validate(d) != MOTECH_OK)
        return 0;
    auto &w = world(self);
    if (!w.nextDoll || d->joint_count > capacity - w.bodies.size())
        return 0;
    for (size_t i = 0; i < d->joint_count; ++i) {
        const auto &body = d->joints[i].body;
        if (!validBody(body) || body.mass == 0)
            return 0;
    }
    auto key = w.nextDoll++;
    auto &doll = w.dolls[key];
    for (size_t i = 0; i < d->joint_count; ++i) {
        const auto &joint = d->joints[i];
        auto child = w.add(joint.body, key, static_cast<int32_t>(i));
        if (!child) {
            w.removeDoll(key);
            return 0;
        }
        doll.bones.emplace_back(joint.bone, child);
        if (joint.parent < 0)
            continue;
        auto parent = doll.bones[joint.parent].second;
        // The descriptor gives centers only. Pivot halfway between them.
        JPH::PointConstraintSettings settings;
        settings.mPoint1 = settings.mPoint2 =
            vec(joint.body.position) * 0.5f + vec(d->joints[joint.parent].body.position) * 0.5f;
        auto link = w.system.GetBodyInterface().CreateConstraint(&settings, w.bodies.at(parent).id,
                                                                 w.bodies.at(child).id);
        if (!link) {
            w.removeDoll(key);
            return 0;
        }
        doll.links.emplace_back(link);
        w.system.AddConstraint(link);
    }
    return key;
}

int destroyDoll(void *self, MoTechRagdollId key) {
    if (!self || !key)
        return MOTECH_ERR_INVALID;
    auto &w = world(self);
    if (!w.dolls.contains(key))
        return MOTECH_ERR_NOT_FOUND;
    w.removeDoll(key);
    return MOTECH_OK;
}

MoTechBodyId bone(void *self, MoTechRagdollId key, const char *name) {
    if (!self || !name)
        return 0;
    auto &w = world(self);
    auto it = w.dolls.find(key);
    if (it != w.dolls.end())
        for (const auto &entry : it->second.bones)
            if (entry.first == name)
                return entry.second;
    return 0;
}
} // namespace

extern "C" MoTechJoltWorld *motech_jolt_create(void) {
    std::lock_guard lock(registration);
    if (!worlds) {
        if (JPH::Factory::sInstance)
            return nullptr;
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    }
    ++worlds;
    return new MoTechJoltWorld();
}

extern "C" void motech_jolt_destroy(MoTechJoltWorld *w) {
    if (!w)
        std::abort();
    std::lock_guard lock(registration);
    delete w;
    if (!--worlds) {
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
}

extern "C" MoTechPhysicsApi motech_jolt_api(MoTechJoltWorld *w) {
    if (!w)
        std::abort();
    return {w,       gravity, step,       create,      destroy, state,
            impulse, raycast, createDoll, destroyDoll, bone};
}

#include "world.h"

#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>

namespace motech_jolt {

namespace {

/** Accepts bodies whose group has a bit in the mask of the ray. */
class RayLayers final : public JPH::ObjectLayerFilter {
  public:
    explicit RayLayers(uint32_t bits) : mask(bits) {
    }
    bool ShouldCollide(JPH::ObjectLayer layer) const override {
        return (JPH::ObjectLayerPairFilterMask::sGetGroup(layer) & mask) != 0;
    }

  private:
    uint32_t mask;
};

/** Accepts bodies that would touch the probed shape. */
class ProbeLayers final : public JPH::ObjectLayerFilter {
  public:
    explicit ProbeLayers(JPH::ObjectLayer probe) : mine(probe) {
    }
    bool ShouldCollide(JPH::ObjectLayer layer) const override {
        return pairs.ShouldCollide(mine, layer);
    }

  private:
    JPH::ObjectLayer mine;
    JPH::ObjectLayerPairFilterMask pairs;
};

/** Accepts the level: bodies that do not obey forces. */
class LevelOnly final : public JPH::BodyFilter {
  public:
    bool ShouldCollideLocked(const JPH::Body &body) const override {
        return !body.IsDynamic();
    }
};

/** Orders hits by distance and then by names, since the engine reports them in any order. */
bool ray_before(const JPH::RayCastResult &a, const JPH::RayCastResult &b) {
    if (a.mFraction != b.mFraction) {
        return a.mFraction < b.mFraction;
    }
    if (a.mBodyID != b.mBodyID) {
        return a.mBodyID < b.mBodyID;
    }
    return a.mSubShapeID2.GetValue() < b.mSubShapeID2.GetValue();
}

/** Orders overlaps by depth and then by names. */
bool deeper(const JPH::CollideShapeResult &a, const JPH::CollideShapeResult &b) {
    if (a.mPenetrationDepth != b.mPenetrationDepth) {
        return a.mPenetrationDepth > b.mPenetrationDepth;
    }
    if (a.mBodyID2 != b.mBodyID2) {
        return a.mBodyID2 < b.mBodyID2;
    }
    return a.mSubShapeID2.GetValue() < b.mSubShapeID2.GetValue();
}

int raycast(MoTechPhysicsWorld *world, const MoTechRay *ray, MoTechRayHit *hit) {
    if (world == nullptr || ray == nullptr || hit == nullptr || !(ray->max_distance > 0.0f) ||
        !(ray->max_distance <= PLACE_MOST) || !to_jolt(ray->direction).IsNormalized(1.0e-3f) ||
        !place_fits(ray->origin)) {
        return MOTECH_ERR_INVALID;
    }
    const JPH::RRayCast cast(JPH::RVec3(to_jolt(ray->origin)),
                             to_jolt(ray->direction) * ray->max_distance);
    JPH::AllHitCollisionCollector<JPH::CastRayCollector> hits;
    world->system.GetNarrowPhaseQueryNoLock().CastRay(cast, JPH::RayCastSettings(), hits, {},
                                                      RayLayers(ray->mask));
    if (!hits.HadHit()) {
        return 0;
    }
    const JPH::RayCastResult best =
        *std::min_element(hits.mHits.begin(), hits.mHits.end(), ray_before);
    const uint32_t index = best.mBodyID.GetIndex();
    const BodySlot &slot = world->bodies[index];
    const JPH::RVec3 point = cast.GetPointOnRay(best.mFraction);
    const JPH::Body *body = world->system.GetBodyLockInterfaceNoLock().TryGetBody(best.mBodyID);
    if (body == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *hit = {make_id(index, slot.generation),
            slot.ragdoll,
            slot.joint,
            surface_of(slot, *body, best.mSubShapeID2),
            best.mFraction * ray->max_distance,
            from_jolt(JPH::Vec3(point)),
            from_jolt(body->GetWorldSpaceSurfaceNormal(best.mSubShapeID2, point))};
    return 1;
}

int overlap(MoTechPhysicsWorld *world, const MoTechBodyDesc *shape, MoTechOverlap *out) {
    if (world == nullptr || motech_body_validate(shape) != MOTECH_OK || out == nullptr ||
        shape->shape == MOTECH_SHAPE_MESH || !engine_can_hold(*shape)) {
        return MOTECH_ERR_INVALID;
    }
    const JPH::ShapeRefC probe = make_shape(*world, *shape);
    if (probe == nullptr) {
        return MOTECH_ERR_NOT_FOUND; /* the compound of the shape is gone */
    }
    const JPH::RMat44 place = JPH::RMat44::sRotationTranslation(
                                  to_jolt(shape->rotation), JPH::RVec3(to_jolt(shape->position)))
                                  .PreTranslated(probe->GetCenterOfMass());
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> hits;
    world->system.GetNarrowPhaseQueryNoLock().CollideShape(
        probe, JPH::Vec3::sOne(), place, JPH::CollideShapeSettings(), place.GetTranslation(), hits,
        {}, ProbeLayers(layer_of(*shape)), LevelOnly());
    if (!hits.HadHit()) {
        return 0;
    }
    const JPH::CollideShapeResult worst =
        *std::min_element(hits.mHits.begin(), hits.mHits.end(), deeper);
    if (!(worst.mPenetrationDepth > 0.0f)) {
        return 0;
    }
    const uint32_t index = worst.mBodyID2.GetIndex();
    *out = {make_id(index, world->bodies[index].generation), worst.mPenetrationDepth,
            motech_vec3_normalize(from_jolt(-worst.mPenetrationAxis))};
    return 1;
}

} // namespace

void find_level(MoTechPhysicsWorld &world) {
    if (world.level_known) {
        return;
    }
    world.level.clear();
    world.moved.clear();
    for (uint32_t i = 0; i < world.bodies.size(); i++) {
        const BodySlot &slot = world.bodies[i];
        if (slot.used && slot.desc.motion != MOTECH_MOTION_FREE) {
            world.level.push_back(i);
        }
        if (slot.used && slot.desc.motion == MOTECH_MOTION_MOVED) {
            world.moved.push_back(i);
        }
    }
    world.level_known = true;
}

JPH::Vec3 way_out(const MoTechPhysicsWorld &world, const JPH::Body &body,
                  const MoTechBodyDesc &desc, JPH::Vec3Arg place, JPH::QuatArg turn) {
    const JPH::RMat44 pose = JPH::RMat44::sRotationTranslation(turn, JPH::RVec3(place));
    const JPH::AABox bounds = body.GetShape()->GetWorldSpaceBounds(pose, JPH::Vec3::sOne());
    const ProbeLayers layers(layer_of(desc));
    JPH::ClosestHitCollisionCollector<JPH::CollideShapeCollector> deepest;
    for (const uint32_t index : world.level) {
        const JPH::Body &part = body_at(world, index);
        if (layers.ShouldCollide(part.GetObjectLayer()) &&
            part.GetWorldSpaceBounds().Overlaps(bounds)) {
            part.GetTransformedShape().CollideShape(body.GetShape(), JPH::Vec3::sOne(), pose,
                                                    JPH::CollideShapeSettings(),
                                                    pose.GetTranslation(), deepest);
        }
    }
    if (!deepest.HadHit() || !(deepest.mHit.mPenetrationDepth > 0.0f)) {
        return JPH::Vec3::sZero();
    }
    return -deepest.mHit.mPenetrationAxis.NormalizedOr(JPH::Vec3::sZero()) *
           deepest.mHit.mPenetrationDepth;
}

bool level_between(const MoTechPhysicsWorld &world, const MoTechBodyDesc &desc, JPH::Vec3Arg from,
                   JPH::Vec3Arg to) {
    const ProbeLayers layers(layer_of(desc));
    const JPH::AABox way = JPH::AABox::sFromTwoPoints(from, to);
    const JPH::RRayCast ray(JPH::RVec3(from), to - from);
    for (const uint32_t index : world.level) {
        const JPH::Body &part = body_at(world, index);
        JPH::RayCastResult hit;
        if (layers.ShouldCollide(part.GetObjectLayer()) &&
            part.GetWorldSpaceBounds().Overlaps(way) &&
            part.GetTransformedShape().CastRay(ray, hit)) {
            return true;
        }
    }
    return false;
}

void fill_query_calls(MoTechPhysicsApi &api) {
    api.raycast = raycast;
    api.overlap = overlap;
}

} // namespace motech_jolt

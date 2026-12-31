#include "world.h"

#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/TransformedShape.h>

#include <algorithm>

/*
 * Two capsules whose center lines touch or cross, as the bones of bodies that lie in one place do.
 * The engine finds their way apart by a search over both round surfaces, which costs a heap of such
 * bones far more than its tick has. Center lines that touch leave the answer in closed form. Every
 * other pair takes the collision of the engine.
 */

namespace motech_jolt {

namespace {

/** Below this square of the sine of their angle two center lines count as parallel. */
constexpr float PARALLEL = 1.0e-6f;

/** The center line of a capsule: its middle, its direction of length one and its half length. */
struct Line {
    JPH::Vec3 middle;
    JPH::Vec3 along;
    float half;

    JPH::Vec3 at(float length) const {
        return middle + along * length;
    }
};

Line line_of(const JPH::CapsuleShape &capsule, JPH::Mat44Arg place) {
    return {place.GetTranslation(), place.GetAxisY().Normalized(),
            capsule.GetHalfHeightOfCylinder()};
}

/** The nearest places of two center lines, as lengths from their middles. Parallel lines that run
 * beside each other take the middle of the stretch they share. */
void nearest(const Line &a, const Line &b, float &on_a, float &on_b) {
    const JPH::Vec3 apart = a.middle - b.middle;
    const float turn = a.along.Dot(b.along);
    const float from_a = a.along.Dot(apart);
    const float from_b = b.along.Dot(apart);
    const float sine = 1.0f - turn * turn;
    if (sine > PARALLEL) {
        on_a = std::clamp((turn * from_b - from_a) / sine, -a.half, a.half);
    } else {
        const float low = std::max(-a.half, -from_a - b.half);
        const float high = std::min(a.half, -from_a + b.half);
        on_a = std::clamp(0.5f * (low + high), -a.half, a.half);
    }
    on_b = std::clamp(turn * on_a + from_b, -b.half, b.half);
    on_a = std::clamp(turn * on_b - from_a, -a.half, a.half);
}

/** A way out of length one, at right angles to both center lines where they allow it, from the first
 * capsule to the second where their middles tell. */
JPH::Vec3 way_apart(const Line &a, const Line &b) {
    const JPH::Vec3 across = a.along.Cross(b.along);
    const JPH::Vec3 way = across.LengthSq() > PARALLEL ? across.Normalized()
                                                       : a.along.GetNormalizedPerpendicular();
    return way.Dot(b.middle - a.middle) < 0.0f ? -way : way;
}

} // namespace

bool collide_touching_capsules(const JPH::CapsuleShape &first, const JPH::CapsuleShape &second,
                               JPH::Mat44Arg place_first, JPH::Mat44Arg place_second,
                               const JPH::CollideShapeSettings &settings,
                               JPH::CollideShapeCollector &collector) {
    const Line a = line_of(first, place_first);
    const Line b = line_of(second, place_second);
    float on_a = 0.0f;
    float on_b = 0.0f;
    nearest(a, b, on_a, on_b);
    const JPH::Vec3 p = a.at(on_a);
    const JPH::Vec3 q = b.at(on_b);
    /* the engine starts its long search at this gap */
    const float gap = settings.mCollisionTolerance;
    if ((p - q).LengthSq() > gap * gap) {
        return false;
    }
    const JPH::Vec3 way = way_apart(a, b);
    const JPH::Vec3 deep_first = p + way * first.GetRadius();
    const JPH::Vec3 deep_second = q - way * second.GetRadius();
    const float depth = (deep_second - deep_first).Length();
    if (-depth >= collector.GetEarlyOutFraction()) {
        return true;
    }
    JPH::CollideShapeResult result(deep_first, deep_second, way, depth, JPH::SubShapeID(),
                                   JPH::SubShapeID(),
                                   JPH::TransformedShape::sGetBodyID(collector.GetContext()));
    if (settings.mCollectFacesMode == JPH::ECollectFacesMode::CollectFaces) {
        const JPH::Vec3 one = JPH::Vec3::sOne();
        first.GetSupportingFace(JPH::SubShapeID(), -place_first.Multiply3x3Transposed(way), one,
                                place_first, result.mShape1Face);
        second.GetSupportingFace(JPH::SubShapeID(), place_second.Multiply3x3Transposed(way), one,
                                 place_second, result.mShape2Face);
    }
    collector.AddHit(result);
    return true;
}

void collide_bodies(const JPH::Body &first, const JPH::Body &second, JPH::Mat44Arg place_first,
                    JPH::Mat44Arg place_second, JPH::CollideShapeSettings &settings,
                    JPH::CollideShapeCollector &collector, const JPH::ShapeFilter &filter) {
    const JPH::Shape *a = first.GetShape();
    const JPH::Shape *b = second.GetShape();
    const bool capsules = a->GetSubType() == JPH::EShapeSubType::Capsule &&
                          b->GetSubType() == JPH::EShapeSubType::Capsule;
    if (capsules && filter.ShouldCollide(a, JPH::SubShapeID(), b, JPH::SubShapeID()) &&
        collide_touching_capsules(*static_cast<const JPH::CapsuleShape *>(a),
                                  *static_cast<const JPH::CapsuleShape *>(b), place_first,
                                  place_second, settings, collector)) {
        return;
    }
    JPH::PhysicsSystem::sDefaultSimCollideBodyVsBody(first, second, place_first, place_second,
                                                     settings, collector, filter);
}

} // namespace motech_jolt

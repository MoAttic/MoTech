#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>

#include <cmath>
#include <cstdio>

#include "world.h"

/*
 * Capsules whose center lines touch collide in closed form. The answer must be a way out at right
 * angles to both lines, as deep as the one the engine searches for. Lines that lie apart stay with
 * the engine, and two bodies on one spot must come apart.
 */

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            (void)std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);    \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

constexpr float RADIUS = 0.1f;
constexpr float HALF = 0.3f;

using Hits = JPH::AllHitCollisionCollector<JPH::CollideShapeCollector>;

JPH::CollideShapeSettings step_settings() {
    JPH::CollideShapeSettings settings;
    settings.mCollectFacesMode = JPH::ECollectFacesMode::CollectFaces;
    return settings;
}

/** The deepest hit of the engine alone. */
float engine_depth(const JPH::Shape &shape, JPH::Mat44Arg one, JPH::Mat44Arg two) {
    Hits hits;
    JPH::CollisionDispatch::sCollideShapeVsShape(&shape, &shape, JPH::Vec3::sOne(),
                                                 JPH::Vec3::sOne(), one, two, {}, {},
                                                 step_settings(), hits);
    float deepest = 0.0f;
    for (const JPH::CollideShapeResult &hit : hits.mHits) {
        deepest = std::fmax(deepest, hit.mPenetrationDepth);
    }
    return deepest;
}

void touching(const JPH::CapsuleShape &shape, JPH::Mat44Arg one, JPH::Mat44Arg two) {
    Hits hits;
    CHECK(motech_jolt::collide_touching_capsules(shape, shape, one, two, step_settings(), hits));
    CHECK(hits.mHits.size() == 1);
    if (hits.mHits.size() != 1) {
        return;
    }
    const JPH::CollideShapeResult &hit = hits.mHits[0];
    const JPH::Vec3 way = hit.mPenetrationAxis;
    CHECK(std::fabs(way.Length() - 1.0f) < 1.0e-5f);
    CHECK(std::fabs(way.Dot(one.GetAxisY())) < 1.0e-5f);
    CHECK(std::fabs(way.Dot(two.GetAxisY())) < 1.0e-5f);
    CHECK(std::fabs(hit.mPenetrationDepth - 2.0f * RADIUS) < 2.0e-4f);
    CHECK(std::fabs(hit.mPenetrationDepth - engine_depth(shape, one, two)) < 0.01f);
    CHECK(!hit.mShape1Face.empty() && !hit.mShape2Face.empty());
}

void check_touching(const JPH::CapsuleShape &shape) {
    const JPH::Mat44 still = JPH::Mat44::sIdentity();
    const JPH::Mat44 turned = JPH::Mat44::sRotationZ(0.5f * JPH::JPH_PI);
    const JPH::Mat44 slanted = JPH::Mat44::sRotationX(0.7f);
    touching(shape, still, still);                                           /* one place */
    touching(shape, still, turned);                                          /* crossed */
    touching(shape, still, slanted);                                         /* slanted */
    touching(shape, still, JPH::Mat44::sTranslation(JPH::Vec3(0, 0.2f, 0))); /* along one line */
}

/** Center lines apart by more than the tolerance stay with the engine, however deep the surfaces
 * overlap. */
void check_apart(const JPH::CapsuleShape &shape) {
    const JPH::Mat44 still = JPH::Mat44::sIdentity();
    for (int i = 0; i < 200; i++) {
        const auto n = static_cast<float>(i);
        const float gap = 0.001f + 0.002f * n;
        const JPH::Mat44 two = JPH::Mat44::sTranslation(JPH::Vec3(gap, 0.01f * std::sin(n), 0)) *
                               JPH::Mat44::sRotationX(0.13f * n);
        Hits hits;
        CHECK(!motech_jolt::collide_touching_capsules(shape, shape, still, two, step_settings(),
                                                      hits));
        CHECK(hits.mHits.empty());
    }
}

/** Two bodies made on one spot with no gravity come apart, and keep finite places. */
void check_bodies_part(const MoTechPhysicsApi *api) {
    MoTechPhysicsConfig config = {};
    config.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig);
    config.tick_rate = {60, MOTECH_NS_PER_SECOND};
    config.max_bodies = 4;
    config.max_ragdolls = 1;
    config.threads = 1;
    config.max_speed = 25;
    config.max_spin = 25;
    config.max_kick = 15;
    config.rest_speed = 0.05f;
    config.rest_seconds = 0.5f;
    config.state_bytes = 65536;
    config.collision_steps = 1;
    MoTechPhysicsWorld *world = nullptr;
    CHECK(api->world_create(api->self, &config, &world) == MOTECH_OK);
    if (world == nullptr) {
        return;
    }
    MoTechBodyDesc desc = {};
    desc.shape = MOTECH_SHAPE_CAPSULE;
    desc.motion = MOTECH_MOTION_FREE;
    desc.size = {RADIUS, HALF, 0};
    desc.rotation = motech_quat_identity();
    desc.mass = 5;
    desc.group = 1;
    desc.mask = 1;
    MoTechBodyId ids[2] = {};
    for (MoTechBodyId &id : ids) {
        CHECK(api->body_create(world, &desc, &id) == MOTECH_OK);
    }
    for (int i = 0; i < 60; i++) {
        CHECK(api->step(world) == MOTECH_OK);
    }
    MoTechBodyState one = {};
    MoTechBodyState two = {};
    CHECK(api->body_state(world, ids[0], &one) == MOTECH_OK);
    CHECK(api->body_state(world, ids[1], &two) == MOTECH_OK);
    const float apart = motech_vec3_length(motech_vec3_sub(one.position, two.position));
    CHECK(std::isfinite(apart) && apart > 1.5f * RADIUS);
    api->world_destroy(world);
}

} // namespace

int main() {
    MoTechJolt *jolt = nullptr;
    if (motech_jolt_create(&jolt) != MOTECH_OK) {
        return 1;
    }
    {
        const JPH::Ref<JPH::CapsuleShape> shape = new JPH::CapsuleShape(HALF, RADIUS);
        check_touching(*shape);
        check_apart(*shape);
    }
    check_bodies_part(motech_jolt_api(jolt));
    motech_jolt_destroy(jolt);
    (void)std::printf("capsule pair: %d checks failed\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}

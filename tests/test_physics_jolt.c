#include "check.h"
#include "motech/physics_jolt.h"
#ifdef MOTECH_HAVE_CONFORMANCE
#include "motech/conformance.h"
#endif

static void gibs(MoTechPhysicsApi api) {
    void *w = api.self;
    api.set_gravity(w, motech_vec3(0, -10, 0));
    MoTechBodyDesc floor_desc = {MOTECH_SHAPE_BOX, {10, 1, 10}, {0, -1, 0}, 0};
    MoTechBodyDesc gib = {MOTECH_SHAPE_SPHERE, {0.25f, 0, 0}, {-1, 1, 0}, 1};
    MoTechBodyId floor_id = api.body_create(w, &floor_desc);
    MoTechBodyId left = api.body_create(w, &gib);
    gib.shape = MOTECH_SHAPE_BOX;
    gib.size = motech_vec3(0.25f, 0.25f, 0.25f);
    gib.position.x = 1;
    MoTechBodyId right = api.body_create(w, &gib);
    CHECK(floor_id && left && right);
    MoTechVec3 x = motech_vec3(1, 0, 0);
    CHECK_EQ(api.body_impulse(w, floor_id, x), MOTECH_ERR_READONLY);
    CHECK_EQ(api.body_impulse(w, left, motech_vec3(-2, 0, 0)), MOTECH_OK);
    CHECK_EQ(api.body_impulse(w, right, motech_vec3(2, 0, 0)), MOTECH_OK);
    for (int i = 0; i < 48; ++i)
        api.step(w, 1.0 / 64);
    MoTechBodyState a = {}, b = {};
    CHECK_EQ(api.body_state(w, left, &a), MOTECH_OK);
    CHECK_EQ(api.body_state(w, right, &b), MOTECH_OK);
    CHECK(a.position.x < -1.5f && b.position.x > 1.5f);
    CHECK_NEAR(a.position.y, 0.25, 0.05);
    CHECK_NEAR(b.position.y, 0.25, 0.05);
    MoTechRayHit hit = {};
    CHECK_EQ(api.raycast(w, motech_vec3(0, 2, 0), motech_vec3(0, -1, 0), 4, &hit), 1);
    CHECK_EQ(hit.body, floor_id);
    CHECK_EQ(hit.ragdoll, 0u);
    CHECK_EQ(hit.joint, -1);
    CHECK_NEAR(hit.distance, 2, 1e-5);
    CHECK_NEAR(hit.point.y, 0, 1e-5);
    CHECK_EQ(api.raycast(w, x, gib.size, 4, &hit), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_physics_hit_impulse(&api, x, x, -1, 1, &hit), MOTECH_ERR_INVALID);
    CHECK_EQ(api.body_impulse(w, left, motech_vec3(NAN, 0, 0)), MOTECH_ERR_INVALID);
    CHECK_EQ(api.body_state(w, right, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(api.body_create(w, nullptr), 0u);
    gib.size.z = 0;
    CHECK_EQ(api.body_create(w, &gib), 0u);
    gib.shape = 99;
    CHECK_EQ(api.body_create(w, &gib), 0u);
    gib.shape = MOTECH_SHAPE_SPHERE;
    gib.mass = -1;
    CHECK_EQ(api.body_create(w, &gib), 0u);
    gib.mass = 0;
    gib.position.z = NAN;
    CHECK_EQ(api.body_create(w, &gib), 0u);
    CHECK_EQ(api.body_destroy(w, left), MOTECH_OK);
    CHECK_EQ(api.body_destroy(w, left), MOTECH_ERR_NOT_FOUND);
}

static void articulated(MoTechPhysicsApi api) {
    void *w = api.self;
    api.set_gravity(w, motech_vec3(0, 0, 0));
    MoTechRagdollJoint joints[] = {
        {"root", -1, {MOTECH_SHAPE_SPHERE, {0.25f, 0, 0}, {0, 0, 0}, 1}},
        {"hand", 0, {MOTECH_SHAPE_BOX, {0.25f, 0.25f, 0.25f}, {1, 0, 0}, 1}}};
    MoTechRagdollDesc desc = {joints, 2};
    MoTechRagdollId doll = api.ragdoll_create(w, &desc);
    CHECK(doll);
    MoTechBodyId root = api.ragdoll_bone(w, doll, "root");
    MoTechBodyId hand = api.ragdoll_bone(w, doll, "hand");
    CHECK(root && hand && root != hand);
    CHECK_EQ(api.ragdoll_bone(w, doll, "missing"), 0u);
    CHECK_EQ(api.body_destroy(w, hand), MOTECH_ERR_CONTRACT);
    MoTechRayHit hit = {};
    CHECK_EQ(
        motech_physics_hit_impulse(&api, motech_vec3(3, 0, 0), motech_vec3(-1, 0, 0), 5, 2, &hit),
        1);
    CHECK_EQ(hit.body, hand);
    CHECK_EQ(hit.ragdoll, doll);
    CHECK_EQ(hit.joint, 1);
    api.step(w, 1.0 / 64);
    MoTechBodyState state = {};
    CHECK_EQ(api.body_state(w, root, &state), MOTECH_OK);
    CHECK_NEAR(state.velocity.x, -1, 1e-4);
    CHECK_EQ(api.ragdoll_destroy(w, doll), MOTECH_OK);
    CHECK_EQ(api.body_state(w, hand, &state), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(api.ragdoll_destroy(w, doll), MOTECH_ERR_NOT_FOUND);
    joints[1].parent = 1;
    CHECK_EQ(api.ragdoll_create(w, &desc), 0u);
    joints[1].parent = 0;
    joints[1].body.size.y = -1;
    CHECK_EQ(api.ragdoll_create(w, &desc), 0u);
    CHECK_EQ(api.raycast(w, motech_vec3(-3, 0, 0), motech_vec3(1, 0, 0), 5, &hit), 0);
    joints[1].body.size.y = 0.25f;
    CHECK(api.ragdoll_create(w, &desc));
}

int main(void) {
    test_begin();
    MoTechJoltWorld *first = motech_jolt_create();
    MoTechJoltWorld *second = motech_jolt_create();
    CHECK(first && second);
    MoTechPhysicsApi api = motech_jolt_api(first);
#ifdef MOTECH_HAVE_CONFORMANCE
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_physics(&report, &api), MOTECH_OK);
    if (report.failed)
        (void)fprintf(stderr, "%s\n", report.first_failure);
#endif
    gibs(api);
    motech_jolt_destroy(first);
    articulated(motech_jolt_api(second));
    motech_jolt_destroy(second);
    MoTechJoltWorld *third = motech_jolt_create();
    CHECK(third);
    motech_jolt_destroy(third);
    return test_finish();
}

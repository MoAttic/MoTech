#include "check.h"
#include "motech/physics.h"
#include "ref_physics.h"

static MoTechBodyDesc sphere(float x, float y, float z, float radius, float mass) {
    MoTechBodyDesc d = {MOTECH_SHAPE_SPHERE, {radius, 0, 0}, {x, y, z}, mass};
    return d;
}

static void test_vec3(void) {
    MoTechVec3 a = motech_vec3(3, 4, 0);
    CHECK_NEAR(motech_vec3_length(a), 5.0, 1e-6);
    MoTechVec3 n = motech_vec3_normalize(a);
    CHECK_NEAR(n.x, 0.6, 1e-6);
    CHECK_NEAR(n.y, 0.8, 1e-6);
    CHECK_NEAR(motech_vec3_length(motech_vec3_normalize(motech_vec3(0, 0, 0))), 0.0, 1e-9);
    MoTechVec3 s = motech_vec3_add(a, motech_vec3_scale(a, 2));
    CHECK_NEAR(s.x, 9.0, 1e-6);
    CHECK_NEAR(motech_vec3_dot(a, motech_vec3(1, 1, 1)), 7.0, 1e-6);
}

static void test_ragdoll_validate(void) {
    MoTechBodyDesc b = sphere(0, 0, 0, 1, 1);
    MoTechRagdollJoint ok[] = {{"hips", -1, b}, {"spine", 0, b}, {"head", 1, b}, {"arm", 1, b}};
    MoTechRagdollDesc d = {ok, 4};
    CHECK_EQ(motech_ragdoll_validate(&d), MOTECH_OK);

    CHECK_EQ(motech_ragdoll_validate(nullptr), MOTECH_ERR_INVALID);
    MoTechRagdollDesc empty = {ok, 0};
    CHECK_EQ(motech_ragdoll_validate(&empty), MOTECH_ERR_INVALID);
    MoTechRagdollDesc nojoints = {nullptr, 2};
    CHECK_EQ(motech_ragdoll_validate(&nojoints), MOTECH_ERR_INVALID);

    MoTechRagdollJoint dup[] = {{"hips", -1, b}, {"hips", 0, b}};
    MoTechRagdollDesc dd = {dup, 2};
    CHECK_EQ(motech_ragdoll_validate(&dd), MOTECH_ERR_EXISTS);

    MoTechRagdollJoint forward[] = {{"a", -1, b}, {"b", 2, b}, {"c", 0, b}};
    MoTechRagdollDesc fd = {forward, 3};
    CHECK_EQ(motech_ragdoll_validate(&fd), MOTECH_ERR_INVALID); /* parent after child */

    MoTechRagdollJoint selfp[] = {{"a", -1, b}, {"b", 1, b}};
    MoTechRagdollDesc sd = {selfp, 2};
    CHECK_EQ(motech_ragdoll_validate(&sd), MOTECH_ERR_INVALID);

    MoTechRagdollJoint two_roots[] = {{"a", -1, b}, {"b", -1, b}};
    MoTechRagdollDesc td = {two_roots, 2};
    CHECK_EQ(motech_ragdoll_validate(&td), MOTECH_ERR_INVALID);

    MoTechRagdollJoint rooted[] = {{"a", 0, b}};
    MoTechRagdollDesc rd = {rooted, 1};
    CHECK_EQ(motech_ragdoll_validate(&rd), MOTECH_ERR_INVALID);

    MoTechRagdollJoint noname[] = {{"", -1, b}};
    MoTechRagdollDesc nd = {noname, 1};
    CHECK_EQ(motech_ragdoll_validate(&nd), MOTECH_ERR_INVALID);

    MoTechRagdollJoint low[] = {{"a", -2, b}};
    MoTechRagdollDesc ld = {low, 1};
    CHECK_EQ(motech_ragdoll_validate(&ld), MOTECH_ERR_INVALID);

    static MoTechRagdollJoint many[MOTECH_RAGDOLL_MAX_JOINTS + 1];
    static char names[MOTECH_RAGDOLL_MAX_JOINTS + 1][8];
    for (size_t i = 0; i < MOTECH_RAGDOLL_MAX_JOINTS + 1; i++) {
        (void)snprintf(names[i], sizeof(names[i]), "j%zu", i);
        many[i].bone = names[i];
        many[i].parent = i ? 0 : -1;
        many[i].body = b;
    }
    MoTechRagdollDesc full = {many, MOTECH_RAGDOLL_MAX_JOINTS};
    CHECK_EQ(motech_ragdoll_validate(&full), MOTECH_OK);
    MoTechRagdollDesc over = {many, MOTECH_RAGDOLL_MAX_JOINTS + 1};
    CHECK_EQ(motech_ragdoll_validate(&over), MOTECH_ERR_INVALID);
}

static void test_world(void) {
    RefWorld *w = ref_physics_create();
    MoTechPhysicsApi api;
    ref_physics_api(w, &api);

    /* bodies, gravity and determinism */
    MoTechBodyDesc d = sphere(0, 10, 0, 1, 2);
    MoTechBodyId id = api.body_create(api.self, &d);
    CHECK(id != 0);
    MoTechBodyDesc fixed = sphere(5, 0, 0, 1, 0);
    MoTechBodyId wall = api.body_create(api.self, &fixed);
    CHECK(wall != 0 && wall != id);
    MoTechBodyDesc box = {MOTECH_SHAPE_BOX, {1, 1, 1}, {0, 0, 0}, 1};
    CHECK_EQ(api.body_create(api.self, &box), 0u); /* unsupported shape */
    MoTechBodyDesc flat = sphere(0, 0, 0, 0, 1);
    CHECK_EQ(api.body_create(api.self, &flat), 0u);
    CHECK_EQ(api.body_create(api.self, nullptr), 0u);

    api.set_gravity(api.self, motech_vec3(0, -10, 0));
    for (int i = 0; i < 4; i++) {
        api.step(api.self, 0.25);
    }
    MoTechBodyState st;
    CHECK_EQ(api.body_state(api.self, id, &st), MOTECH_OK);
    CHECK_NEAR(st.velocity.y, -10.0, 1e-5);
    /* semi implicit Euler: y = 10 - 10 * 0.25^2 * (1+2+3+4) */
    CHECK_NEAR(st.position.y, 10.0 - 10.0 * 0.0625 * 10.0, 1e-4);
    CHECK_EQ(api.body_state(api.self, wall, &st), MOTECH_OK);
    CHECK_NEAR(st.position.y, 0.0, 1e-9); /* static bodies stay */

    /* the same inputs give the same state on a second world */
    RefWorld *w2 = ref_physics_create();
    MoTechPhysicsApi api2;
    ref_physics_api(w2, &api2);
    MoTechBodyId id2 = api2.body_create(api2.self, &d);
    api2.set_gravity(api2.self, motech_vec3(0, -10, 0));
    for (int i = 0; i < 4; i++) {
        api2.step(api2.self, 0.25);
    }
    MoTechBodyState s1, s2;
    api.body_state(api.self, id, &s1);
    api2.body_state(api2.self, id2, &s2);
    CHECK(s1.position.x == s2.position.x && s1.position.y == s2.position.y &&
          s1.position.z == s2.position.z);
    CHECK(s1.velocity.x == s2.velocity.x && s1.velocity.y == s2.velocity.y &&
          s1.velocity.z == s2.velocity.z);
    ref_physics_destroy(w2);

    /* impulses change velocity by impulse over mass, static bodies ignore them */
    api.set_gravity(api.self, motech_vec3(0, 0, 0));
    api.body_state(api.self, id, &s1);
    CHECK_EQ(api.body_impulse(api.self, id, motech_vec3(4, 0, 0)), MOTECH_OK);
    api.body_state(api.self, id, &s2);
    CHECK_NEAR(s2.velocity.x - s1.velocity.x, 2.0, 1e-6);
    CHECK_EQ(api.body_impulse(api.self, wall, motech_vec3(100, 0, 0)), MOTECH_OK);
    api.body_state(api.self, wall, &s2);
    CHECK_NEAR(s2.velocity.x, 0.0, 1e-9);

    /* raycast: nearest hit, distance limit, misses */
    MoTechRayHit hit;
    memset(&hit, 0, sizeof(hit));
    CHECK_EQ(api.raycast(api.self, motech_vec3(0, 0, 0), motech_vec3(1, 0, 0), 100, &hit), 1);
    CHECK_EQ(hit.body, wall);
    CHECK_NEAR(hit.distance, 4.0, 1e-5);
    CHECK_NEAR(hit.point.x, 4.0, 1e-5);
    CHECK_EQ(hit.ragdoll, 0u);
    CHECK_EQ(hit.joint, -1);
    CHECK_EQ(api.raycast(api.self, motech_vec3(0, 0, 0), motech_vec3(1, 0, 0), 3, &hit), 0);
    CHECK_EQ(api.raycast(api.self, motech_vec3(0, 0, 0), motech_vec3(-1, 0, 0), 100, &hit), 0);
    CHECK_EQ(api.raycast(api.self, motech_vec3(0, 0, 9), motech_vec3(1, 0, 0), 100, &hit), 0);

    /* destroy */
    CHECK_EQ(api.body_destroy(api.self, wall), MOTECH_OK);
    CHECK_EQ(api.body_destroy(api.self, wall), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(api.body_state(api.self, wall, &st), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(api.body_impulse(api.self, 9999, motech_vec3(1, 0, 0)), MOTECH_ERR_NOT_FOUND);
    ref_physics_destroy(w);
}

static void test_ragdoll_and_hit(void) {
    RefWorld *w = ref_physics_create();
    MoTechPhysicsApi api;
    ref_physics_api(w, &api);
    MoTechRagdollJoint joints[] = {
        {"hips", -1, sphere(0, 0, 0, 0.5f, 10)},
        {"torso", 0, sphere(0, 1, 0, 0.5f, 8)},
        {"head", 1, sphere(0, 2, 0, 0.3f, 4)},
    };
    MoTechRagdollDesc desc = {joints, 3};
    MoTechRagdollId rag = api.ragdoll_create(api.self, &desc);
    CHECK(rag != 0);
    MoTechBodyId hips = api.ragdoll_bone(api.self, rag, "hips");
    MoTechBodyId head = api.ragdoll_bone(api.self, rag, "head");
    CHECK(hips != 0 && head != 0 && hips != head);
    CHECK_EQ(api.ragdoll_bone(api.self, rag, "tail"), 0u);
    CHECK_EQ(api.ragdoll_bone(api.self, 77, "hips"), 0u);

    /* a ray from the side hits the head bone and reports the skeleton joint */
    MoTechRayHit hit;
    int rc =
        motech_physics_hit_impulse(&api, motech_vec3(-10, 2, 0), motech_vec3(2, 0, 0), 50, 8, &hit);
    CHECK_EQ(rc, 1);
    CHECK_EQ(hit.body, head);
    CHECK_EQ(hit.ragdoll, rag);
    CHECK_EQ(hit.joint, 2);
    MoTechBodyState st;
    api.body_state(api.self, head, &st);
    CHECK_NEAR(st.velocity.x, 2.0, 1e-5); /* 8 units along +x over mass 4, direction normalized */
    CHECK_NEAR(st.velocity.y, 0.0, 1e-6);
    api.body_state(api.self, hips, &st);
    CHECK_NEAR(st.velocity.x, 0.0, 1e-9); /* other bones untouched */

    /* the hit body moves on the next step and the others do not */
    api.step(api.self, 0.5);
    api.body_state(api.self, head, &st);
    CHECK_NEAR(st.position.x, 1.0, 1e-5);
    api.body_state(api.self, hips, &st);
    CHECK_NEAR(st.position.x, 0.0, 1e-9);

    /* misses and bad input */
    CHECK_EQ(motech_physics_hit_impulse(&api, motech_vec3(-10, 50, 0), motech_vec3(1, 0, 0), 50, 8,
                                        nullptr),
             0);
    CHECK_EQ(motech_physics_hit_impulse(&api, motech_vec3(-10, 2, 0), motech_vec3(0, 0, 0), 50, 8,
                                        nullptr),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_physics_hit_impulse(nullptr, motech_vec3(0, 0, 0), motech_vec3(1, 0, 0), 5, 1,
                                        nullptr),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_physics_hit_impulse(&api, motech_vec3(-10, 1, 0), motech_vec3(1, 0, 0), 50, 8,
                                        nullptr),
             1); /* hit without a result struct */

    /* invalid skeletons are refused, destroy frees every bone */
    MoTechRagdollJoint bad[] = {{"a", 0, sphere(0, 0, 0, 1, 1)}};
    MoTechRagdollDesc bd = {bad, 1};
    CHECK_EQ(api.ragdoll_create(api.self, &bd), 0u);
    CHECK_EQ(api.ragdoll_destroy(api.self, rag), MOTECH_OK);
    CHECK_EQ(api.ragdoll_destroy(api.self, rag), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(api.body_state(api.self, head, &st), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(api.ragdoll_bone(api.self, rag, "head"), 0u);
    ref_physics_destroy(w);
}

int main(void) {
    test_begin();
    test_vec3();
    test_ragdoll_validate();
    test_world();
    test_ragdoll_and_hit();
    return test_finish();
}

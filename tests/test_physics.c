#include "check.h"
#include "motech/physics.h"
#include "motech/ragdoll.h"
#include "motech/ragdoll_profile.h"
#include "motech/physics_state.h"
#include "motech/ragdoll_anatomy.h"
#include "ref_physics.h"
#include <stddef.h>

static MoTechBodyDesc sphere(float x, float y, float z, float radius, float mass) {
    return (MoTechBodyDesc){.shape = MOTECH_SHAPE_SPHERE,
                            .motion = mass > 0.0f ? MOTECH_MOTION_FREE : MOTECH_MOTION_FIXED,
                            .size = {radius, 0, 0},
                            .position = {x, y, z},
                            .rotation = {0, 0, 0, 1},
                            .mass = mass,
                            .group = 1,
                            .mask = 1};
}

static MoTechPhysicsConfig config(void) {
    return (MoTechPhysicsConfig){.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                 .tick_rate = {4, MOTECH_NS_PER_SECOND},
                                 .gravity = {0, -10, 0},
                                 .max_bodies = 32,
                                 .max_ragdolls = 2,
                                 .threads = 1,
                                 .max_speed = 100,
                                 .max_spin = 25,
                                 .max_kick = 15,
                                 .rest_speed = 0.05f,
                                 .rest_seconds = 0.5f,
                                 .state_bytes = 1 << 20,
                                 .collision_steps = 1};
}

/* A bone of one unit that stands on its parent, as a part of a back. */
static MoTechRagdollJoint bone(const char *name, int32_t parent, MoTechBodyDesc body) {
    const MoTechJointPlace place = {.anatomy = MOTECH_ANATOMY_SPINE,
                                    .parent = {{0, 0, 0}, {0, 0, 0, 1}},
                                    .child = {{0, 1, 0}, {0, 0, 0, 1}},
                                    .pivot = {0, 0.5f, 0},
                                    .bone = {0, 1, 0},
                                    .along = {0, 1, 0},
                                    .bend = {0, 0, 1},
                                    .out = {1, 0, 0}};
    MoTechRagdollJoint joint = {.bone = name, .parent = parent, .body = body};
    CHECK_EQ(motech_joint_bind(&place, &joint), MOTECH_OK);
    return joint;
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

static void test_quat(void) {
    const float half = 0.70710678f;
    MoTechQuat quarter = motech_quat(0, half, 0, half); /* a quarter turn around y */
    MoTechVec3 v = motech_quat_rotate(quarter, motech_vec3(1, 0, 0));
    CHECK_NEAR(v.x, 0.0, 1e-6);
    CHECK_NEAR(v.z, -1.0, 1e-6);
    MoTechQuat whole = motech_quat_mul(quarter, quarter);
    v = motech_quat_rotate(whole, motech_vec3(1, 0, 0));
    CHECK_NEAR(v.x, -1.0, 1e-6);
    MoTechQuat none = motech_quat_mul(quarter, motech_quat_inverse(quarter));
    CHECK_NEAR(none.w, 1.0, 1e-6);
    /* a * b turns by b first */
    MoTechQuat lift = motech_quat(0, 0, half, half);
    MoTechVec3 one = motech_quat_rotate(motech_quat_mul(lift, quarter), motech_vec3(1, 0, 0));
    MoTechVec3 two = motech_quat_rotate(lift, motech_quat_rotate(quarter, motech_vec3(1, 0, 0)));
    CHECK_NEAR(motech_vec3_length(motech_vec3_sub(one, two)), 0.0, 1e-6);
    CHECK_NEAR(motech_quat_normalize(motech_quat(0, 0, 0, 4)).w, 1.0, 1e-6);
    CHECK_EQ(motech_quat_normalize(motech_quat(0, 0, 0, 0)).w, 0.0f);
    CHECK_EQ(motech_quat_normalize(motech_quat(NAN, 0, 0, 1)).w, 0.0f);
}

static void test_body_validate(void) {
    MoTechBodyDesc ok = sphere(0, 0, 0, 1, 1);
    CHECK_EQ(motech_body_validate(&ok), MOTECH_OK);
    CHECK_EQ(motech_body_validate(nullptr), MOTECH_ERR_INVALID);
    MoTechBodyDesc zero = {0};
    CHECK_EQ(motech_body_validate(&zero), MOTECH_ERR_INVALID); /* nothing has a default */
    MoTechBodyDesc b = ok;
    b.mass = 0;
    CHECK_EQ(motech_body_validate(&b), MOTECH_ERR_INVALID);
    b.motion = MOTECH_MOTION_MOVED;
    CHECK_EQ(motech_body_validate(&b), MOTECH_OK);
    b.mass = 1;
    CHECK_EQ(motech_body_validate(&b), MOTECH_ERR_INVALID);
    b = ok;
    b.position.y = NAN;
    CHECK_EQ(motech_body_validate(&b), MOTECH_ERR_INVALID);
    b = ok;
    b.rotation.w = 2;
    CHECK_EQ(motech_body_validate(&b), MOTECH_ERR_INVALID);
    b = ok;
    b.bounce = 1.5f;
    CHECK_EQ(motech_body_validate(&b), MOTECH_ERR_INVALID);
    b = ok;
    b.shape = MOTECH_SHAPE_CAPSULE;
    CHECK_EQ(motech_body_validate(&b), MOTECH_ERR_INVALID); /* no height */
    b.size.y = 1;
    CHECK_EQ(motech_body_validate(&b), MOTECH_OK);
    b.shape = MOTECH_SHAPE_BOX;
    CHECK_EQ(motech_body_validate(&b), MOTECH_ERR_INVALID); /* no depth */
    b = ok;
    b.mesh = 3;
    CHECK_EQ(motech_body_validate(&b), MOTECH_ERR_INVALID); /* a mesh on a sphere */
    b.shape = MOTECH_SHAPE_MESH;
    CHECK_EQ(motech_body_validate(&b), MOTECH_ERR_INVALID); /* a mesh never moves */
    b.motion = MOTECH_MOTION_FIXED;
    b.mass = 0;
    CHECK_EQ(motech_body_validate(&b), MOTECH_OK);
}

static void test_mesh_validate(void) {
    MoTechVec3 corners[] = {{0, 0, 0}, {1, 0, 0}, {0, 0, 1}};
    uint32_t indices[] = {0, 2, 1};
    uint16_t surfaces[] = {4};
    MoTechLevelMesh mesh = {corners, indices, surfaces, 3, 1};
    CHECK_EQ(motech_level_mesh_validate(&mesh), MOTECH_OK);
    CHECK_EQ(motech_level_mesh_validate(nullptr), MOTECH_ERR_INVALID);
    indices[1] = 3;
    CHECK_EQ(motech_level_mesh_validate(&mesh), MOTECH_ERR_INVALID);
    indices[1] = 2;
    corners[2].x = INFINITY;
    CHECK_EQ(motech_level_mesh_validate(&mesh), MOTECH_ERR_INVALID);
    corners[2].x = 0;
    mesh.surfaces = nullptr;
    CHECK_EQ(motech_level_mesh_validate(&mesh), MOTECH_ERR_INVALID);
}

static int validate(MoTechRagdollJoint *joints, size_t count) {
    MoTechRagdollDesc desc = {joints, count};
    return motech_ragdoll_validate(&desc);
}

static void test_ragdoll_validate(void) {
    MoTechBodyDesc b = sphere(0, 0, 0, 1, 1);
    MoTechRagdollJoint ok[] = {bone("hips", -1, b), bone("spine", 0, b), bone("head", 1, b),
                               bone("arm", 1, b)};
    CHECK_EQ(validate(ok, 4), MOTECH_OK);
    CHECK_EQ(motech_ragdoll_validate(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(validate(ok, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(validate(nullptr, 2), MOTECH_ERR_INVALID);

    MoTechRagdollJoint dup[] = {bone("hips", -1, b), bone("hips", 0, b)};
    CHECK_EQ(validate(dup, 2), MOTECH_ERR_EXISTS);
    MoTechRagdollJoint forward[] = {bone("a", -1, b), bone("b", 2, b), bone("c", 0, b)};
    CHECK_EQ(validate(forward, 3), MOTECH_ERR_INVALID); /* parent after child */
    MoTechRagdollJoint selfp[] = {bone("a", -1, b), bone("b", 1, b)};
    CHECK_EQ(validate(selfp, 2), MOTECH_ERR_INVALID);
    MoTechRagdollJoint two_roots[] = {bone("a", -1, b), bone("b", -1, b)};
    CHECK_EQ(validate(two_roots, 2), MOTECH_ERR_INVALID);
    MoTechRagdollJoint rooted[] = {bone("a", 0, b)};
    CHECK_EQ(validate(rooted, 1), MOTECH_ERR_INVALID);
    MoTechRagdollJoint noname[] = {bone("", -1, b)};
    CHECK_EQ(validate(noname, 1), MOTECH_ERR_INVALID);
    MoTechRagdollJoint longname[] = {bone("a name that is far too long to fit", -1, b)};
    CHECK_EQ(validate(longname, 1), MOTECH_ERR_INVALID);
    MoTechRagdollJoint low[] = {bone("a", -2, b)};
    CHECK_EQ(validate(low, 1), MOTECH_ERR_INVALID);

    /* joints and limbs */
    ok[1].friction_torque = -1;
    CHECK_EQ(validate(ok, 4), MOTECH_ERR_INVALID);
    ok[1].friction_torque = 0;
    ok[1].kind = 0;
    CHECK_EQ(validate(ok, 4), MOTECH_ERR_INVALID);
    ok[1].kind = MOTECH_JOINT_HINGE; /* a spine is a ball */
    CHECK_EQ(validate(ok, 4), MOTECH_ERR_INVALID);
    ok[1].kind = MOTECH_JOINT_BALL;
    CHECK_EQ(validate(ok, 4), MOTECH_OK);
    ok[1].bend_min = 0.5f; /* the limits hold the angle 0 */
    CHECK_EQ(validate(ok, 4), MOTECH_ERR_INVALID);
    ok[1].bend_min = 0;
    const MoTechQuat upright = ok[1].parent_frame.rotation;
    ok[1].parent_frame.rotation.w = 0;
    CHECK_EQ(validate(ok, 4), MOTECH_ERR_INVALID);
    ok[1].parent_frame.rotation = upright;
    ok[2].body.velocity = motech_vec3(0, MOTECH_RAGDOLL_ENTRY_SPEED, 0);
    CHECK_EQ(validate(ok, 4), MOTECH_OK);
    ok[2].body.velocity.y += 1;
    CHECK_EQ(validate(ok, 4), MOTECH_ERR_INVALID); /* too fast to start */
    ok[2].body = sphere(0, 0, 0, 1, 0);
    CHECK_EQ(validate(ok, 4), MOTECH_ERR_INVALID); /* a limb is free */

    static MoTechRagdollJoint many[MOTECH_RAGDOLL_MAX_JOINTS + 1];
    static char names[MOTECH_RAGDOLL_MAX_JOINTS + 1][8];
    for (size_t i = 0; i < MOTECH_RAGDOLL_MAX_JOINTS + 1; i++) {
        test_format(names[i], sizeof(names[i]), "j%zu", i);
        many[i] = bone(names[i], i ? 0 : -1, b);
    }
    CHECK_EQ(validate(many, MOTECH_RAGDOLL_MAX_JOINTS), MOTECH_OK);
    CHECK_EQ(validate(many, MOTECH_RAGDOLL_MAX_JOINTS + 1), MOTECH_ERR_INVALID);
}

static void test_drive_validate(void) {
    MoTechQuat targets[] = {{0, 0, 0, 1}, {0, 0, 0, 1}};
    float strengths[] = {0, 1};
    MoTechRagdollDrive drive = {targets, strengths, 2, 8, 1, 100};
    CHECK_EQ(motech_ragdoll_drive_validate(&drive, 2), MOTECH_OK);
    CHECK_EQ(motech_ragdoll_drive_validate(&drive, 3), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ragdoll_drive_validate(nullptr, 2), MOTECH_ERR_INVALID);
    strengths[1] = 1.5f;
    CHECK_EQ(motech_ragdoll_drive_validate(&drive, 2), MOTECH_ERR_INVALID);
    strengths[1] = 1;
    targets[1].w = 0;
    CHECK_EQ(motech_ragdoll_drive_validate(&drive, 2), MOTECH_ERR_INVALID);
    targets[1].w = 1;
    drive.max_torque = 0;
    CHECK_EQ(motech_ragdoll_drive_validate(&drive, 2), MOTECH_ERR_INVALID);
}

static void test_enter(void) {
    MoTechBodyDesc b = sphere(9, 9, 9, 1, 1);
    MoTechRagdollJoint joints[] = {bone("hips", -1, b), bone("head", 0, b)};
    MoTechPose from[] = {{{0, 0, 0}, {0, 0, 0, 1}}, {{0, 1, 0}, {0, 0, 0, 1}}};
    /* the hips move 2 units per second, the head 40, and the head turns by 0.2 radians */
    const float turn = 0.09983342f;
    MoTechPose to[] = {{{0.5f, 0, 0}, {0, 0, 0, 1}}, {{10, 1, 0}, {0, 0, -turn, -0.99500417f}}};
    MoTechRagdollEntry entry = {from, to, 2, {4, MOTECH_NS_PER_SECOND}, 25};
    CHECK_EQ(motech_ragdoll_enter(&entry, joints, 2), MOTECH_OK);
    CHECK_NEAR(joints[0].body.position.x, 0.5, 1e-6);
    CHECK_NEAR(joints[0].body.velocity.x, 2.0, 1e-5);
    CHECK_NEAR(joints[1].body.velocity.x, MOTECH_RAGDOLL_ENTRY_SPEED, 1e-4);
    CHECK_NEAR(joints[1].body.spin.z, 2.0 * 4.0 * (double)turn, 1e-5); /* the short way round */
    CHECK_EQ(validate(joints, 2), MOTECH_OK);
    entry.max_spin = 0.25f;
    CHECK_EQ(motech_ragdoll_enter(&entry, joints, 2), MOTECH_OK);
    CHECK_NEAR(joints[1].body.spin.z, 0.25, 1e-6);

    joints[0].body.velocity.x = 7;
    CHECK_EQ(motech_ragdoll_enter(&entry, joints, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ragdoll_enter(nullptr, joints, 2), MOTECH_ERR_INVALID);
    to[1].rotation.w = NAN;
    CHECK_EQ(motech_ragdoll_enter(&entry, joints, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(joints[0].body.velocity.x, 7.0f); /* a refusal writes nothing */
}

/* A drive slot that is set and never called. */
static int drive_nothing(MoTechPhysicsWorld *world, MoTechRagdollId ragdoll,
                         const MoTechRagdollDrive *drive) {
    (void)world;
    (void)ragdoll;
    (void)drive;
    return MOTECH_OK;
}

static void test_table(void) {
    CHECK_EQ(motech_physics_api_check(nullptr), MOTECH_ERR_INVALID);
    MoTechPhysicsApi api = *ref_physics_api();
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_OK);
    api.step = nullptr;
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_ERR_CONTRACT);
    api = *ref_physics_api();
    api.capabilities |= MOTECH_PHYSICS_CAP_LEVEL_MESH; /* a promise without its slots */
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_ERR_CONTRACT);
    api = *ref_physics_api();
    api.capabilities = 0; /* slots without their promise */
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_ERR_CONTRACT);
    api = *ref_physics_api();
    api.capabilities |= 1u << 9;
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_ERR_CONTRACT);
    api = *ref_physics_api();
    api.table.abi_version = (MOTECH_ABI_MAJOR + 1u) << 16; /* another major is refused */
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_ERR_VERSION);
    api = *ref_physics_api();
    api.table.struct_size = offsetof(MoTechPhysicsApi, state_hash);
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_ERR_CONTRACT);
    api.capabilities = MOTECH_PHYSICS_CAP_SAVE_STATE | MOTECH_PHYSICS_CAP_RAGDOLL;
    api.table.struct_size = offsetof(MoTechPhysicsApi, ragdoll_contacts); /* a shorter table */
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_OK);
    api.capabilities |= MOTECH_PHYSICS_CAP_OWN_CONTACTS; /* its slot is past the end */
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_ERR_CONTRACT);
    api = *ref_physics_api();
    api.capabilities &= ~(uint32_t)MOTECH_PHYSICS_CAP_RAGDOLL; /* slots without their promise */
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_ERR_CONTRACT);
    api.ragdoll_create = nullptr;
    api.ragdoll_destroy = nullptr;
    api.ragdoll_bone = nullptr;
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_ERR_CONTRACT); /* one slot is left */
    api.ragdoll_pose = nullptr;
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_OK);
    api.ragdoll_drive = drive_nothing;
    api.capabilities |= MOTECH_PHYSICS_CAP_POSE_DRIVE; /* a drive needs ragdolls */
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_ERR_CONTRACT);

    MoTechPhysicsConfig c = config();
    CHECK_EQ(motech_physics_config_check(&c), MOTECH_OK);
    c.max_speed = 1; /* below the entry speed of a ragdoll */
    CHECK_EQ(motech_physics_config_check(&c), MOTECH_ERR_INVALID);
    c = config();
    c.tick_rate.ticks = 0;
    CHECK_EQ(motech_physics_config_check(&c), MOTECH_ERR_INVALID);
    c = config();
    c.max_bodies = 0;
    CHECK_EQ(motech_physics_config_check(&c), MOTECH_ERR_INVALID);
    c = config();
    c.threads = 0; /* no field has a default */
    CHECK_EQ(motech_physics_config_check(&c), MOTECH_ERR_INVALID);
    c.threads = 65;
    CHECK_EQ(motech_physics_config_check(&c), MOTECH_ERR_INVALID);
    c = config();
    c.collision_steps = 0; /* unset */
    CHECK_EQ(motech_physics_config_check(&c), MOTECH_ERR_INVALID);
    c.collision_steps = 65;
    CHECK_EQ(motech_physics_config_check(&c), MOTECH_ERR_INVALID);
    c = config();
    c.table.struct_size = offsetof(MoTechPhysicsConfig, collision_steps); /* the old table */
    CHECK(motech_physics_config_check(&c) != MOTECH_OK);
}

static void test_state_part(void) {
    MoTechPhysicsApi api = *ref_physics_api();
    MoTechPhysicsConfig c = config();
    MoTechPhysicsWorld *w = nullptr;
    CHECK_EQ(api.world_create(api.self, &c, &w), MOTECH_OK);
    MoTechPhysicsState state = {&api, w, c.state_bytes};
    MoTechStatePart part;
    CHECK_EQ(motech_physics_state_part(&state, &part), MOTECH_OK);
    const MoTechStateSet set = {.parts = &part, .count = 1};
    CHECK_EQ(motech_state_check(&set), MOTECH_OK);
    MoTechStateHash first;
    MoTechStateHash second;
    CHECK_EQ(motech_state_hash(&set, &first), MOTECH_OK);
    MoTechBodyDesc d = sphere(0, 10, 0, 1, 2);
    MoTechBodyId id = 0;
    CHECK_EQ(api.body_create(w, &d, &id), MOTECH_OK);
    CHECK_EQ(motech_state_hash(&set, &second), MOTECH_OK);
    CHECK(first.total != second.total);
    state.state_bytes = 0;
    CHECK_EQ(motech_physics_state_part(&state, &part), MOTECH_ERR_INVALID);
    /* a part past the limit of the tick state is one that no set takes */
    state.state_bytes = MOTECH_STATE_PART_MAX_BYTES;
    CHECK_EQ(motech_physics_state_part(&state, &part), MOTECH_OK);
    CHECK_EQ(motech_state_check(&set), MOTECH_OK);
    state.state_bytes = (size_t)MOTECH_STATE_PART_MAX_BYTES + 1;
    CHECK_EQ(motech_physics_state_part(&state, &part), MOTECH_ERR_INVALID);
    state.state_bytes = SIZE_MAX;
    CHECK_EQ(motech_physics_state_part(&state, &part), MOTECH_ERR_INVALID);
    state.state_bytes = c.state_bytes;
    api.capabilities = 0;
    CHECK_EQ(motech_physics_state_part(&state, &part), MOTECH_ERR_UNSUPPORTED);
    api.world_destroy(w);
}

static void test_world(void) {
    const MoTechPhysicsApi *api = ref_physics_api();
    MoTechPhysicsConfig c = config();
    MoTechPhysicsWorld *w = nullptr;
    CHECK_EQ(api->world_create(api->self, &c, &w), MOTECH_OK);
    MoTechBodyDesc d = sphere(0, 10, 0, 1, 2);
    MoTechBodyId id = 0;
    CHECK_EQ(api->body_create(w, &d, &id), MOTECH_OK);
    MoTechBodyDesc box = sphere(0, 0, 0, 1, 1);
    box.shape = MOTECH_SHAPE_BOX;
    box.size = motech_vec3(1, 1, 1);
    MoTechBodyId none = 0;
    CHECK_EQ(api->body_create(w, &box, &none), MOTECH_ERR_UNSUPPORTED);
    CHECK_EQ(none, 0u);
    for (int i = 0; i < 4; i++) {
        CHECK_EQ(api->step(w), MOTECH_OK);
    }
    MoTechBodyState st;
    CHECK_EQ(api->body_state(w, id, &st), MOTECH_OK);
    CHECK_NEAR(st.velocity.y, -10.0, 1e-5);
    /* semi implicit Euler: y = 10 - 10 * 0.25^2 * (1+2+3+4) */
    CHECK_NEAR(st.position.y, 10.0 - 10.0 * 0.0625 * 10.0, 1e-4);
    st.position = motech_vec3(0, 0, 5);
    st.velocity = motech_vec3(0, 0, 0);
    CHECK_EQ(api->body_set_state(w, id, &st), MOTECH_OK);

    /* the direction is normalized, and a push acts at the point of the hit */
    MoTechRay ray = {{0, 0, 0}, {0, 0, 9}, 50, 1};
    MoTechRayHit hit;
    CHECK_EQ(motech_physics_hit_impulse(api, w, &ray, 8, &hit), 1);
    CHECK_EQ(hit.body, id);
    CHECK_NEAR(hit.distance, 4.0, 1e-5);
    CHECK_EQ(api->body_state(w, id, &st), MOTECH_OK);
    CHECK_NEAR(st.velocity.z, 4.0, 1e-5);
    CHECK_EQ(motech_physics_hit_impulse(api, w, &ray, 8, nullptr), 1);
    ray.mask = 2;
    CHECK_EQ(motech_physics_hit_impulse(api, w, &ray, 8, &hit), 0);
    ray.direction = motech_vec3(0, 0, 0);
    CHECK_EQ(motech_physics_hit_impulse(api, w, &ray, 8, &hit), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_physics_hit_impulse(nullptr, w, &ray, 8, &hit), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_physics_hit_impulse(api, w, nullptr, 8, &hit), MOTECH_ERR_INVALID);
    api->world_destroy(w);
}

/* One second of free fall ends at the same speed at any exact rate. */
static void test_weird_rates(void) {
    const MoTechPhysicsApi *api = ref_physics_api();
    static const uint32_t rates[] = {37, 984};
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); r++) {
        MoTechPhysicsConfig c = config();
        c.tick_rate = (MoTechTickRate){rates[r], MOTECH_NS_PER_SECOND};
        CHECK_EQ(motech_physics_config_check(&c), MOTECH_OK);
        MoTechPhysicsWorld *w = nullptr;
        CHECK_EQ(api->world_create(api->self, &c, &w), MOTECH_OK);
        MoTechBodyDesc d = sphere(0, 1999, 0, 1, 2);
        MoTechBodyId id = 0;
        CHECK_EQ(api->body_create(w, &d, &id), MOTECH_OK);
        for (uint32_t i = 0; i < rates[r]; i++) {
            CHECK_EQ(api->step(w), MOTECH_OK);
        }
        MoTechBodyState st;
        CHECK_EQ(api->body_state(w, id, &st), MOTECH_OK);
        CHECK_NEAR(st.velocity.y, -10.0, 1e-2);
        api->world_destroy(w);

        /* one unit in one tick is as fast as the rate, up to the entry speed */
        MoTechRagdollJoint joints[] = {bone("hips", -1, sphere(0, 0, 0, 1, 1))};
        MoTechPose from = {{0, 0, 0}, {0, 0, 0, 1}};
        MoTechPose to = {{0.001f, 0, 0}, {0, 0, 0, 1}};
        MoTechRagdollEntry entry = {&from, &to, 1, c.tick_rate, 25};
        CHECK_EQ(motech_ragdoll_enter(&entry, joints, 1), MOTECH_OK);
        CHECK_NEAR(joints[0].body.velocity.x, 0.001 * (double)rates[r], 1e-5);

        /* positions so far apart that the step overflows keep their direction */
        from.position = motech_vec3(-3.0e38f, 0, 0);
        to.position = motech_vec3(3.0e38f, 0, 0);
        CHECK_EQ(motech_ragdoll_enter(&entry, joints, 1), MOTECH_OK);
        CHECK_NEAR(joints[0].body.velocity.x, MOTECH_RAGDOLL_ENTRY_SPEED, 1e-4);
        CHECK_EQ(joints[0].body.velocity.y, 0.0f);
        CHECK_EQ(validate(joints, 1), MOTECH_OK);
        from.position = motech_vec3(0, 0, 0);
        to.position = motech_vec3(1.0e30f, -1.0e30f, 0);
        CHECK_EQ(motech_ragdoll_enter(&entry, joints, 1), MOTECH_OK);
        const double diagonal = (double)MOTECH_RAGDOLL_ENTRY_SPEED * 0.70710678;
        CHECK_NEAR(joints[0].body.velocity.x, diagonal, 1e-4);
        CHECK_NEAR(joints[0].body.velocity.y, -diagonal, 1e-4);
    }
}

/* A ray direction of any finite length is a direction. */
static void test_weird_ray_lengths(void) {
    const MoTechPhysicsApi *api = ref_physics_api();
    MoTechPhysicsConfig c = config();
    MoTechPhysicsWorld *w = nullptr;
    CHECK_EQ(api->world_create(api->self, &c, &w), MOTECH_OK);
    MoTechBodyDesc d = sphere(0, 0, 5, 1, 2);
    MoTechBodyId id = 0;
    CHECK_EQ(api->body_create(w, &d, &id), MOTECH_OK);
    static const float lengths[] = {1.0e-44f, 1.0e-23f, 1.0e30f, 3.0e38f};
    MoTechRayHit hit;
    for (size_t i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++) {
        MoTechRay ray = {{0, 0, 0}, {0, 0, lengths[i]}, 50, 1};
        CHECK_EQ(motech_physics_hit_impulse(api, w, &ray, 0.0f, &hit), 1);
        CHECK_NEAR(hit.distance, 4.0, 1e-5);
    }
    MoTechRay lost = {{0, 0, 0}, {0, NAN, 1}, 50, 1};
    CHECK_EQ(motech_physics_hit_impulse(api, w, &lost, 8, &hit), MOTECH_ERR_INVALID);
    lost.direction = motech_vec3(INFINITY, 0, 0);
    CHECK_EQ(motech_physics_hit_impulse(api, w, &lost, 8, &hit), MOTECH_ERR_INVALID);
    api->world_destroy(w);
}

/* Huge steps clamp to the entry speed instead of stopping, and a pose that is not finite is
 * refused without writing, at odd rates. */
static void test_hostile_velocities(void) {
    static const uint32_t rates[] = {37, 984};
    static const float spoiled[] = {NAN, INFINITY, -INFINITY};
    /* a finite velocity whose square overflows, and a step that overflows by itself */
    static const float far_apart[] = {1.0e20f, 3.0e38f};
    const double axis = (double)MOTECH_RAGDOLL_ENTRY_SPEED * 0.57735027; /* 1 / sqrt(3) */
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); r++) {
        MoTechRagdollJoint joints[] = {bone("hips", -1, sphere(0, 0, 0, 1, 1))};
        MoTechPose from = {{0, 0, 0}, {0, 0, 0, 1}};
        MoTechPose to = from;
        MoTechRagdollEntry entry = {&from, &to, 1, {rates[r], MOTECH_NS_PER_SECOND}, 3.0e38f};
        for (size_t i = 0; i < sizeof(far_apart) / sizeof(far_apart[0]); i++) {
            const float d = far_apart[i];
            from.position = motech_vec3(d, d, d);
            to.position = motech_vec3(-d, -d, -d);
            CHECK_EQ(motech_ragdoll_enter(&entry, joints, 1), MOTECH_OK);
            CHECK_NEAR(joints[0].body.velocity.x, -axis, 1e-4);
            CHECK_NEAR(joints[0].body.velocity.y, -axis, 1e-4);
            CHECK_NEAR(joints[0].body.velocity.z, -axis, 1e-4);
            CHECK_EQ(validate(joints, 1), MOTECH_OK);
        }
        joints[0].body.velocity.x = 7;
        for (size_t i = 0; i < sizeof(spoiled) / sizeof(spoiled[0]); i++) {
            from.position = motech_vec3(spoiled[i], 0, 0);
            to.position = motech_vec3(0, 0, 0);
            CHECK_EQ(motech_ragdoll_enter(&entry, joints, 1), MOTECH_ERR_INVALID);
            from.position = motech_vec3(0, 0, 0);
            to.position = motech_vec3(0, spoiled[i], 0);
            CHECK_EQ(motech_ragdoll_enter(&entry, joints, 1), MOTECH_ERR_INVALID);
        }
        CHECK_EQ(joints[0].body.velocity.x, 7.0f);
    }
}

/* A size that is not finite on an unused axis, and a ray that starts or reaches nowhere. */
static void test_hostile_sizes_and_rays(void) {
    MoTechBodyDesc b = sphere(0, 0, 5, 1, 2);
    b.size.y = NAN;
    CHECK_EQ(motech_body_validate(&b), MOTECH_ERR_INVALID);
    b.size.y = 0;
    b.size.z = INFINITY;
    CHECK_EQ(motech_body_validate(&b), MOTECH_ERR_INVALID);
    b.size.z = 0;

    const MoTechPhysicsApi *api = ref_physics_api();
    MoTechPhysicsConfig c = config();
    MoTechPhysicsWorld *w = nullptr;
    CHECK_EQ(api->world_create(api->self, &c, &w), MOTECH_OK);
    MoTechBodyId id = 0;
    CHECK_EQ(api->body_create(w, &b, &id), MOTECH_OK);
    const MoTechRay good = {{0, 0, 0}, {0, 0, 1}, 50, 1};
    MoTechRayHit hit;
    static const float reaches[] = {NAN, INFINITY, -INFINITY, -1.0f, 0.0f};
    for (size_t i = 0; i < sizeof(reaches) / sizeof(reaches[0]); i++) {
        MoTechRay ray = good;
        ray.max_distance = reaches[i];
        CHECK_EQ(motech_physics_hit_impulse(api, w, &ray, 8, &hit), MOTECH_ERR_INVALID);
    }
    static const float starts[] = {NAN, INFINITY, -INFINITY};
    for (size_t i = 0; i < sizeof(starts) / sizeof(starts[0]); i++) {
        MoTechRay ray = good;
        ray.origin.x = starts[i];
        CHECK_EQ(motech_physics_hit_impulse(api, w, &ray, 8, &hit), MOTECH_ERR_INVALID);
    }
    MoTechBodyState st;
    CHECK_EQ(api->body_state(w, id, &st), MOTECH_OK);
    CHECK_EQ(st.velocity.z, 0.0f); /* a refused ray pushes nothing */
    CHECK_EQ(motech_physics_hit_impulse(api, w, &good, 8, &hit), 1);
    api->world_destroy(w);
}

static void test_profile_defaults(void) {
    const MoTechRagdollProfile p = motech_ragdoll_profile_grounded();
    CHECK_EQ(motech_ragdoll_profile_validate(&p), MOTECH_OK);
    CHECK_NEAR(p.gravity, 9.81, 1.0e-6);
    CHECK_NEAR(p.friction, 0.8, 1.0e-6);
    CHECK_NEAR(p.bounce, 0.05, 1.0e-6);
    CHECK_NEAR(p.damping, 0.1, 1.0e-6);
    CHECK_NEAR(p.spin_damping, 0.3, 1.0e-6);
    CHECK_NEAR(p.joint_friction, 0.5, 1.0e-6);
    CHECK_NEAR(p.drive_hertz, 4.0, 0.0);
    CHECK_NEAR(p.drive_damping_ratio, 1.0, 0.0);
    CHECK_NEAR(p.drive_max_torque, 60.0, 0.0);
    CHECK_NEAR(p.death_seconds, 0.8, 0.0);
    CHECK_NEAR(p.limb_seconds, 0.2, 0.0);
}

static uint32_t ticks_at(uint64_t ticks, uint64_t period_ns, double seconds) {
    uint32_t out = 0;
    const MoTechTickRate rate = {ticks, period_ns};
    CHECK_EQ(motech_physics_seconds_to_ticks(rate, seconds, &out), MOTECH_OK);
    return out;
}

static void test_seconds_to_ticks(void) {
    static const uint64_t rates[] = {30, 60, 120, 240, 1000};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        CHECK_EQ(ticks_at(rates[i], MOTECH_NS_PER_SECOND, 0.8), rates[i] * 4 / 5);
        CHECK_EQ(ticks_at(rates[i], MOTECH_NS_PER_SECOND, 0.2), rates[i] / 5);
    }
    CHECK_EQ(ticks_at(60000, 1001 * MOTECH_NS_PER_SECOND, 0.8), 48);
    CHECK_EQ(ticks_at(60, MOTECH_NS_PER_SECOND, (double)0.8f), 48); /* a float override */
    CHECK_EQ(ticks_at(10, MOTECH_NS_PER_SECOND, 0.25), 3);          /* a tie goes up */
    CHECK_EQ(ticks_at(10, MOTECH_NS_PER_SECOND, 0.24), 2);
    CHECK_EQ(ticks_at(1, MOTECH_NS_PER_SECOND, 0.2), 1);
    CHECK_EQ(ticks_at(1000, MOTECH_NS_PER_SECOND, MOTECH_PHYSICS_SECONDS_MOST), 1000000000);

    uint32_t out = 7;
    const MoTechTickRate rate = {60, MOTECH_NS_PER_SECOND};
    const double wrong[] = {0.0, -1.0, (double)NAN, (double)INFINITY,
                            2.0 * MOTECH_PHYSICS_SECONDS_MOST};
    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        CHECK_EQ(motech_physics_seconds_to_ticks(rate, wrong[i], &out), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_physics_seconds_to_ticks((MoTechTickRate){0, 1}, 1.0, &out),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_physics_seconds_to_ticks(rate, 1.0, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(out, 7);
}

static void test_profile_overrides(void) {
    MoTechRagdollProfile p = motech_ragdoll_profile_grounded();
    p.joint_friction = 2.0f;
    p.death_seconds = 0.75;
    MoTechRagdollJoint joints[2] = {
        bone("hip", -1, sphere(0, 1, 0, 0.2f, 10)),
        bone("leg", 0, sphere(0, 0.5f, 0, 0.1f, 5)),
    };
    joints[0].friction_torque = 9.0f;
    CHECK_EQ(motech_ragdoll_profile_apply(&p, joints, 2), MOTECH_OK);
    CHECK_NEAR(joints[1].friction_torque, 2.0, 0.0);
    CHECK_NEAR(joints[0].friction_torque, 9.0, 0.0); /* the root has no joint */
    CHECK_NEAR(joints[0].body.friction, 0.8, 1.0e-6);
    CHECK_NEAR(joints[1].body.bounce, 0.05, 1.0e-6);
    CHECK_NEAR(joints[1].body.damping, 0.1, 1.0e-6);
    CHECK_NEAR(joints[1].body.spin_damping, 0.3, 1.0e-6);
    CHECK_NEAR(joints[1].body.mass, 5.0, 0.0);
    CHECK_NEAR(motech_ragdoll_profile_grounded().joint_friction, 0.5, 0.0);

    MoTechVec3 gravity = {1, 2, 3};
    CHECK_EQ(motech_ragdoll_profile_gravity(&p, motech_vec3(0, 0, 1), &gravity), MOTECH_OK);
    CHECK_NEAR(gravity.z, -9.81, 1.0e-6);
    CHECK_NEAR(gravity.x, 0.0, 0.0);
    CHECK_EQ(motech_ragdoll_profile_gravity(&p, motech_vec3(0, 2, 0), &gravity),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ragdoll_profile_gravity(&p, motech_vec3(0, 1, 0), nullptr), MOTECH_ERR_INVALID);

    CHECK_EQ(motech_ragdoll_profile_apply(&p, joints, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ragdoll_profile_apply(&p, joints, MOTECH_RAGDOLL_MAX_JOINTS + 1),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ragdoll_profile_apply(&p, nullptr, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ragdoll_profile_validate(nullptr), MOTECH_ERR_INVALID);
    p.limb_seconds = p.death_seconds;
    CHECK_EQ(motech_ragdoll_profile_validate(&p), MOTECH_ERR_INVALID);
    p = motech_ragdoll_profile_grounded();
    p.bounce = 1.5f;
    joints[1].body.friction = 0.25f;
    CHECK_EQ(motech_ragdoll_profile_apply(&p, joints, 2), MOTECH_ERR_INVALID);
    CHECK_NEAR(joints[1].body.friction, 0.25, 0.0);
    p.bounce = 0.0f;
    p.drive_max_torque = 0.0f;
    CHECK_EQ(motech_ragdoll_profile_validate(&p), MOTECH_ERR_INVALID);
}

int main(void) {
    test_begin();
    test_profile_defaults();
    test_seconds_to_ticks();
    test_profile_overrides();
    test_vec3();
    test_quat();
    test_body_validate();
    test_mesh_validate();
    test_ragdoll_validate();
    test_drive_validate();
    test_enter();
    test_table();
    test_state_part();
    test_world();
    test_weird_rates();
    test_weird_ray_lengths();
    test_hostile_velocities();
    test_hostile_sizes_and_rays();
    return test_finish();
}

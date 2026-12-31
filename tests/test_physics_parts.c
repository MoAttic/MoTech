#include <stddef.h>

#include "check.h"
#include "motech/physics.h"
#include "motech/ragdoll.h"
#include "ref_physics.h"

/* The checks of compounds, joints and drives, their tables, and a hull with a turret on the
 * reference plugin. */

static const MoTechQuat STILL = {0, 0, 0, 1};
static const MoTechVec3 WEDGE[] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}};

static int compound(const MoTechCompoundPart *parts, size_t count) {
    const MoTechCompoundDesc desc = {parts, count};
    return motech_compound_validate(&desc);
}

static void test_compound(void) {
    const MoTechCompoundPart box = {.kind = MOTECH_PART_BOX, .size = {1, 1, 1}, .rotation = STILL};
    const MoTechCompoundPart hull = {
        .kind = MOTECH_PART_HULL, .rotation = STILL, .points = WEDGE, .point_count = 4};
    CHECK_EQ(motech_compound_validate(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(compound(nullptr, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(compound(&box, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(compound(&box, 1), MOTECH_OK);
    CHECK_EQ(compound(&hull, 1), MOTECH_OK);
    static MoTechCompoundPart many[MOTECH_COMPOUND_MAX_PARTS + 1];
    for (size_t i = 0; i < sizeof(many) / sizeof(many[0]); i++) {
        many[i] = i % 2 == 0 ? box : hull;
    }
    CHECK_EQ(compound(many, MOTECH_COMPOUND_MAX_PARTS), MOTECH_OK);
    CHECK_EQ(compound(many, MOTECH_COMPOUND_MAX_PARTS + 1), MOTECH_ERR_INVALID);

    MoTechCompoundPart bad[] = {box, box, box, box, box, hull, hull, hull};
    bad[0].kind = 0;
    bad[1].size.y = 0;
    bad[2].size.z = NAN;
    bad[3].rotation.w = 2;
    bad[4].points = WEDGE; /* a box has no points */
    bad[5].points = nullptr;
    bad[6].point_count = 3;
    bad[7].point_count = MOTECH_HULL_MAX_POINTS + 1;
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_EQ(compound(&bad[i], 1), MOTECH_ERR_INVALID);
    }
    const MoTechVec3 broken[] = {{0, 0, 0}, {1, 0, 0}, {0, INFINITY, 0}, {0, 0, 1}};
    MoTechCompoundPart torn = hull;
    torn.points = broken;
    CHECK_EQ(compound(&torn, 1), MOTECH_ERR_INVALID);
}

/* A compound body names its compound, moves in every way and is no bone. */
static void test_compound_body(void) {
    MoTechBodyDesc body = {
        .shape = MOTECH_SHAPE_COMPOUND, .motion = MOTECH_MOTION_FREE, .rotation = STILL, .mass = 1};
    CHECK_EQ(motech_body_validate(&body), MOTECH_ERR_INVALID);
    body.mesh = 1;
    CHECK_EQ(motech_body_validate(&body), MOTECH_OK);
    const MoTechRagdollJoint bone = {.bone = "hips", .parent = -1, .body = body};
    const MoTechRagdollDesc ragdoll = {&bone, 1};
    CHECK_EQ(motech_ragdoll_validate(&ragdoll), MOTECH_ERR_INVALID);
    body.motion = MOTECH_MOTION_MOVED;
    body.mass = 0;
    CHECK_EQ(motech_body_validate(&body), MOTECH_OK);
}

static MoTechBodyJointDesc turret_ring(MoTechBodyId hull, MoTechBodyId turret) {
    const float half = 0.70710678f; /* turns x to y, so the turret turns around the up axis */
    return (MoTechBodyJointDesc){.kind = MOTECH_BODY_JOINT_HINGE,
                                 .body_a = hull,
                                 .body_b = turret,
                                 .frame_a = {{0, 1, 0}, {0, 0, half, half}},
                                 .frame_b = {{0, 0, 0}, {0, 0, half, half}},
                                 .min = -MOTECH_HINGE_FREE,
                                 .max = MOTECH_HINGE_FREE};
}

static void test_joint(void) {
    const MoTechBodyJointDesc ring = turret_ring(1, 2);
    CHECK_EQ(motech_body_joint_validate(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_body_joint_validate(&ring), MOTECH_OK);
    MoTechBodyJointDesc bad[] = {ring, ring, ring, ring, ring, ring, ring, ring};
    bad[0].kind = 0;
    bad[1].body_b = 1;
    bad[2].frame_a.position.x = NAN;
    bad[3].frame_b.rotation.w = 0;
    bad[4].max = 4; /* past half a turn */
    bad[5].min = 0.5f;
    bad[6].friction = -1;
    bad[7].kind = MOTECH_BODY_JOINT_FIXED; /* a weld with limits */
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_EQ(motech_body_joint_validate(&bad[i]), MOTECH_ERR_INVALID);
    }
    MoTechBodyJointDesc other = ring;
    other.kind = MOTECH_BODY_JOINT_SLIDER;
    other.max = 40;
    CHECK_EQ(motech_body_joint_validate(&other), MOTECH_OK);
    other.min = 0;
    other.max = 0; /* a slider that cannot slide is a weld */
    CHECK_EQ(motech_body_joint_validate(&other), MOTECH_ERR_INVALID);
    other.kind = MOTECH_BODY_JOINT_FIXED;
    CHECK_EQ(motech_body_joint_validate(&other), MOTECH_OK);
}

static void test_drive(void) {
    const uint32_t hinge = MOTECH_BODY_JOINT_HINGE;
    MoTechBodyJointDrive out = {0};
    MoTechBodyJointDrive drive = {MOTECH_BODY_DRIVE_PLACE, 0.5f, 8, 1, 100};
    CHECK_EQ(motech_body_joint_drive_read(hinge, nullptr, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_body_joint_drive_read(hinge, &drive, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_body_joint_drive_read(hinge, &drive, &out), MOTECH_OK);
    CHECK(out.hertz == 8 && out.damping_ratio == 1);
    CHECK_EQ(motech_body_joint_drive_read(MOTECH_BODY_JOINT_FIXED, &drive, &out),
             MOTECH_ERR_INVALID);
    drive.hertz = 0;
    CHECK_EQ(motech_body_joint_drive_read(hinge, &drive, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(out.hertz, 8.0f); /* a refusal writes nothing */
    drive.mode = MOTECH_BODY_DRIVE_SPEED;
    drive.damping_ratio = NAN; /* a motor has no spring */
    CHECK_EQ(motech_body_joint_drive_read(hinge, &drive, &out), MOTECH_OK);
    CHECK(out.damping_ratio == 0 && out.target == 0.5f);
    drive.max_force = 0;
    CHECK_EQ(motech_body_joint_drive_read(hinge, &drive, &out), MOTECH_ERR_INVALID);
    drive.mode = 0;
    drive.max_force = 1;
    CHECK_EQ(motech_body_joint_drive_read(hinge, &drive, &out), MOTECH_ERR_INVALID);
    drive.mode = MOTECH_BODY_DRIVE_OFF;
    CHECK_EQ(motech_body_joint_drive_read(MOTECH_BODY_JOINT_FIXED, &drive, &drive), MOTECH_OK);
    CHECK(drive.target == 0 && drive.max_force == 0);
}

static MoTechPhysicsConfig config(size_t contacts) {
    return (MoTechPhysicsConfig){.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                 .tick_rate = {60, MOTECH_NS_PER_SECOND},
                                 .max_bodies = 16,
                                 .threads = 1,
                                 .max_speed = 100,
                                 .max_spin = 25,
                                 .max_kick = 15,
                                 .rest_speed = 0.05f,
                                 .rest_seconds = 0.5f,
                                 .state_bytes = 1 << 20,
                                 .collision_steps = 1,
                                 .max_contacts = contacts};
}

/* Each of these capabilities needs all its slots, and a shorter table or config has none of them.
 */
static void test_tables(void) {
    MoTechPhysicsApi api = *ref_physics_api();
    api.joint_state = nullptr;
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_ERR_CONTRACT);
    api = *ref_physics_api();
    api.capabilities |= MOTECH_PHYSICS_CAP_COMPOUND; /* a promise without its slots */
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_ERR_CONTRACT);
    api = *ref_physics_api();
    api.capabilities &= ~(uint32_t)MOTECH_PHYSICS_CAP_CONTACTS; /* a slot without its promise */
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_ERR_CONTRACT);
    api = *ref_physics_api();
    api.table.struct_size = offsetof(MoTechPhysicsApi, joint_create);
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_ERR_CONTRACT); /* its slots are past the end */
    api.capabilities = MOTECH_PHYSICS_CAP_SAVE_STATE | MOTECH_PHYSICS_CAP_RAGDOLL;
    CHECK_EQ(motech_physics_api_check(&api), MOTECH_OK);

    MoTechPhysicsConfig c = config(MOTECH_CONTACTS_MAX);
    CHECK_EQ(motech_physics_config_check(&c), MOTECH_OK);
    c.max_contacts++;
    CHECK_EQ(motech_physics_config_check(&c), MOTECH_ERR_INVALID);
    c.table.struct_size = offsetof(MoTechPhysicsConfig, max_contacts); /* a shorter config */
    CHECK_EQ(motech_physics_config_check(&c), MOTECH_OK);
    const MoTechPhysicsApi *ref = ref_physics_api();
    MoTechPhysicsWorld *w = nullptr;
    size_t count = 1;
    CHECK_EQ(ref->world_create(ref->self, &c, &w), MOTECH_OK);
    CHECK_EQ(ref->contacts(w, nullptr, 0, &count), MOTECH_OK);
    CHECK_EQ(count, 0u);
    ref->world_destroy(w);
}

/* A turret follows its aim while the hull drives, and never touches the hull. */
static void test_hull_and_turret(void) {
    const MoTechPhysicsApi *api = ref_physics_api();
    const MoTechPhysicsConfig c = config(4);
    MoTechPhysicsWorld *w = nullptr;
    CHECK_EQ(api->world_create(api->self, &c, &w), MOTECH_OK);
    MoTechBodyDesc body = {.shape = MOTECH_SHAPE_SPHERE,
                           .motion = MOTECH_MOTION_FREE,
                           .size = {1, 0, 0},
                           .rotation = STILL,
                           .velocity = {3, 0, 0},
                           .mass = 50,
                           .group = 1,
                           .mask = 1};
    MoTechBodyId hull = 0;
    MoTechBodyId turret = 0;
    CHECK_EQ(api->body_create(w, &body, &hull), MOTECH_OK);
    body.position.y = 1;
    body.mass = 10;
    CHECK_EQ(api->body_create(w, &body, &turret), MOTECH_OK);
    const MoTechBodyJointDesc ring = turret_ring(hull, turret);
    MoTechBodyJointId joint = 0;
    CHECK_EQ(api->joint_create(w, &ring, &joint), MOTECH_OK);
    const MoTechBodyJointDrive aim = {MOTECH_BODY_DRIVE_PLACE, 1.5f, 8, 1, 1000};
    CHECK_EQ(api->joint_drive(w, joint, &aim), MOTECH_OK);
    for (int i = 0; i < 90; i++) {
        size_t count = 1;
        CHECK_EQ(api->step(w), MOTECH_OK);
        CHECK_EQ(api->contacts(w, nullptr, 0, &count), MOTECH_OK);
        CHECK_EQ(count, 0u);
    }
    MoTechBodyJointState at = {0};
    MoTechBodyState on = {0};
    MoTechBodyState under = {0};
    CHECK_EQ(api->joint_state(w, joint, &at), MOTECH_OK);
    CHECK_NEAR(at.place, 1.5, 1e-3);
    CHECK_EQ(api->body_state(w, turret, &on), MOTECH_OK);
    CHECK_EQ(api->body_state(w, hull, &under), MOTECH_OK);
    CHECK_NEAR(on.position.x, under.position.x, 1e-4);
    CHECK_NEAR(on.position.y, under.position.y + 1, 1e-4);
    CHECK_NEAR(on.rotation.y, 0.68163876, 1e-3); /* the sine of half the aim, around the up axis */
    CHECK_EQ(api->body_destroy(w, hull), MOTECH_OK);
    CHECK_EQ(api->joint_state(w, joint, &at), MOTECH_ERR_NOT_FOUND);
    api->world_destroy(w);
}

int main(void) {
    test_begin();
    test_compound();
    test_compound_body();
    test_joint();
    test_drive();
    test_tables();
    test_hull_and_turret();
    return test_finish();
}

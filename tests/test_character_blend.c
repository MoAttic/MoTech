#include "motech/character_blend.h"
#include "motech/ragdoll.h"

#include "check.h"

/* The character: pelvis, thigh, shin, chest and head. */
enum { PELVIS, THIGH, SHIN, CHEST, HEAD, BONES };
static const int32_t BONE_PARENTS[BONES] = {-1, PELVIS, THIGH, PELVIS, CHEST};
static const MoTechCharacterRig RIG = {BONE_PARENTS, BONES};
static const MoTechCharacterBlendConfig CONFIG = {.death_ticks = 8,
                                                  .death_limb_ticks = 4,
                                                  .flinch_ticks = 4,
                                                  .flinch_strength = 0.25f,
                                                  .hertz = 10.0f,
                                                  .damping_ratio = 1.0f,
                                                  .max_torque = 100.0f};

/* A quarter turn around x, y and z. */
#define HALF_ROOT 0.70710678f

/* ---- the fake physics ---- */

enum { FIRST_BONE = 10 };

struct MoTechPhysicsWorld {
    int drives, pins, rays;
    int drive_result;
    float strengths[BONES];
    MoTechQuat targets[BONES];
    MoTechBodyState root;
    MoTechBodyState bones[BONES]; /* the bodies from FIRST_BONE */
    int reads, sets;
    int state_result;
    MoTechRay ray;
    int ground; /* 0 makes every ray miss */
    float height;
    MoTechVec3 normal;
};

static int fake_drive(MoTechPhysicsWorld *world, MoTechRagdollId ragdoll,
                      const MoTechRagdollDrive *drive) {
    CHECK_EQ(ragdoll, 7u);
    CHECK_EQ(motech_ragdoll_drive_validate(drive, BONES), MOTECH_OK);
    memcpy(world->strengths, drive->strengths, sizeof(world->strengths));
    memcpy(world->targets, drive->targets, sizeof(world->targets));
    world->drives++;
    return world->drive_result;
}

static int fake_set_state(MoTechPhysicsWorld *world, MoTechBodyId body,
                          const MoTechBodyState *state) {
    if (body >= FIRST_BONE && body < FIRST_BONE + BONES) {
        world->bones[body - FIRST_BONE] = *state;
        world->sets++;
        return MOTECH_OK;
    }
    CHECK_EQ(body, 3u);
    world->root = *state;
    world->pins++;
    return MOTECH_OK;
}

static int fake_state(MoTechPhysicsWorld *world, MoTechBodyId body, MoTechBodyState *out) {
    CHECK(body >= FIRST_BONE && body < FIRST_BONE + BONES);
    if (body < FIRST_BONE || body >= FIRST_BONE + BONES) {
        return MOTECH_ERR_INVALID;
    }
    world->reads++;
    *out = world->bones[body - FIRST_BONE];
    return world->state_result;
}

static int fake_raycast(MoTechPhysicsWorld *world, const MoTechRay *ray, MoTechRayHit *hit) {
    world->rays++;
    world->ray = *ray;
    if (!world->ground) {
        return 0;
    }
    *hit = (MoTechRayHit){.point = motech_vec3(ray->origin.x, world->height, ray->origin.z),
                          .normal = world->normal};
    return 1;
}

static const MoTechPhysicsApi API = {.ragdoll_drive = fake_drive,
                                     .body_state = fake_state,
                                     .body_set_state = fake_set_state,
                                     .raycast = fake_raycast};

/* ---- helpers ---- */

static void animation_pose(MoTechPose *pose, float shift) {
    for (int i = 0; i < BONES; i++) {
        pose[i] = (MoTechPose){motech_vec3((float)i + shift, 1.0f, 0.0f), motech_quat_identity()};
    }
    pose[THIGH].rotation = motech_quat(HALF_ROOT, 0.0f, 0.0f, HALF_ROOT);
}

static bool same_bits(const void *a, const void *b, size_t size) {
    return memcmp(a, b, size) == 0;
}

static float strength_of(const MoTechCharacterBlend *blend, int joint) {
    MoTechCharacterFrame frame = {.rig = &RIG, .config = &CONFIG, .blend = blend};
    float strengths[BONES];
    CHECK_EQ(motech_character_blend_strengths(&frame, strengths), MOTECH_OK);
    return strengths[joint];
}

/* ---- refusals ---- */

static void test_refusals(void) {
    CHECK_EQ(motech_character_blend_config_check(&CONFIG), MOTECH_OK);
    MoTechCharacterBlendConfig bad = CONFIG;
    bad.death_limb_ticks = bad.death_ticks;
    CHECK_EQ(motech_character_blend_config_check(&bad), MOTECH_ERR_INVALID);
    bad = CONFIG;
    bad.hertz = 0.0f;
    CHECK_EQ(motech_character_blend_config_check(&bad), MOTECH_ERR_INVALID);
    const int32_t two_roots[] = {-1, -1};
    const MoTechCharacterRig rig = {two_roots, 2};
    CHECK_EQ(motech_character_rig_check(&rig), MOTECH_ERR_INVALID);
    MoTechCharacterBlend blend = {0};
    CHECK_EQ(motech_character_blend_step(&blend, &CONFIG), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_character_blend_init(&blend, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_character_blend_init(&blend, 1), MOTECH_OK);
    CHECK_EQ(motech_character_blend_hit(&blend, &RIG, &CONFIG, -1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_character_blend_kill(&blend, &RIG, BONES), MOTECH_ERR_INVALID);
}

/* ---- part A ---- */

static void test_death(void) {
    MoTechPhysicsWorld fake = {0};
    const MoTechCharacterWorld world = {&API, &fake};
    MoTechCharacterBlend blend;
    MoTechPose animation[BONES];
    const MoTechCharacterFrame frame = {&RIG, &CONFIG, &blend, animation, 3};
    CHECK_EQ(motech_character_blend_init(&blend, 1), MOTECH_OK);
    CHECK_EQ(motech_character_blend_kill(&blend, &RIG, THIGH), 1);
    CHECK_EQ(motech_character_blend_kill(&blend, &RIG, HEAD), 0);
    CHECK_EQ(blend.struck, THIGH);
    float body = 2.0f;
    float limb = 2.0f;
    for (uint32_t tick = 0; tick <= CONFIG.death_ticks; tick++) {
        animation_pose(animation, (float)tick);
        CHECK_EQ(motech_character_blend_apply(&frame, &world, 7), 1);
        CHECK(fake.strengths[CHEST] < body);
        CHECK(tick == 0 || fake.strengths[SHIN] < fake.strengths[CHEST] ||
              fake.strengths[CHEST] == 0.0f);
        CHECK(fake.strengths[SHIN] <= limb);
        CHECK_EQ(fake.strengths[SHIN], fake.strengths[THIGH]);
        CHECK_EQ(fake.strengths[HEAD], fake.strengths[CHEST]);
        CHECK_EQ(fake.strengths[CHEST], (float)(CONFIG.death_ticks - tick) / 8.0f);
        body = fake.strengths[CHEST];
        limb = fake.strengths[SHIN];
        CHECK(tick < CONFIG.death_limb_ticks || limb == 0.0f);
        CHECK_EQ(motech_character_blend_step(&blend, &CONFIG), MOTECH_OK);
    }
    /* the targets are the local rotations of the live animation, and a corpse has no pinned root */
    CHECK_NEAR(fake.targets[THIGH].x, HALF_ROOT, 1e-6);
    CHECK_NEAR(fake.targets[SHIN].x, -HALF_ROOT, 1e-6);
    CHECK_EQ(fake.pins, 0);
    CHECK_EQ(motech_character_blend_active(&blend, &CONFIG), 0);
    CHECK_EQ(motech_character_blend_apply(&frame, &world, 7), 0);
    CHECK_EQ(fake.drives, (int)CONFIG.death_ticks + 1);
    MoTechPose ragdoll[BONES];
    MoTechPose out[BONES];
    animation_pose(ragdoll, 100.0f);
    CHECK_EQ(motech_character_blend_pose(&frame, ragdoll, out), MOTECH_OK);
    CHECK(same_bits(out, ragdoll, sizeof(out)));
}

/* ---- part B ---- */

static void test_flinch(void) {
    MoTechPhysicsWorld fake = {0};
    const MoTechCharacterWorld world = {&API, &fake};
    MoTechCharacterBlend blend;
    MoTechPose animation[BONES];
    MoTechPose ragdoll[BONES];
    MoTechPose out[BONES];
    const MoTechCharacterFrame frame = {&RIG, &CONFIG, &blend, animation, 3};
    animation_pose(animation, 0.0f);
    animation_pose(ragdoll, 4.0f);
    ragdoll[CHEST].position.x += 2.0f;
    CHECK_EQ(motech_character_blend_init(&blend, 1), MOTECH_OK);
    CHECK_EQ(motech_character_blend_apply(&frame, &world, 7), 0);
    CHECK_EQ(motech_character_blend_hit(&blend, &RIG, &CONFIG, CHEST), 1);
    float last = 0.0f;
    for (uint32_t tick = 0; tick < CONFIG.flinch_ticks; tick++) {
        CHECK_EQ(motech_character_blend_apply(&frame, &world, 7), 1);
        CHECK_EQ(fake.strengths[THIGH], 1.0f);
        CHECK_EQ(fake.strengths[HEAD], fake.strengths[CHEST]);
        CHECK(fake.strengths[CHEST] > last && fake.strengths[CHEST] < 1.0f);
        last = fake.strengths[CHEST];
        CHECK(tick != 0 || last == CONFIG.flinch_strength);
        CHECK_EQ(motech_character_blend_pose(&frame, ragdoll, out), MOTECH_OK);
        CHECK(same_bits(&out[SHIN], &animation[SHIN], sizeof(out[SHIN])));
        /* the ragdoll trails 4 m behind, and only the own 2 m of the hit limb are drawn */
        CHECK_NEAR(out[CHEST].position.x, 3.0f + 2.0f * (1.0f - last), 1e-5);
        CHECK(same_bits(&out[PELVIS].position, &animation[PELVIS].position, sizeof(MoTechVec3)));
        CHECK_EQ(motech_character_blend_step(&blend, &CONFIG), MOTECH_OK);
    }
    CHECK_EQ(fake.pins, (int)CONFIG.flinch_ticks);
    CHECK(same_bits(&fake.root.position, &animation[PELVIS].position, sizeof(MoTechVec3)));
    CHECK_EQ(strength_of(&blend, CHEST), 1.0f);
    CHECK_EQ(motech_character_blend_apply(&frame, &world, 7), 0);
    CHECK_EQ(motech_character_blend_pose(&frame, ragdoll, out), MOTECH_OK);
    CHECK(same_bits(out, animation, sizeof(out)));
    fake.drive_result = MOTECH_ERR_NOT_FOUND;
    CHECK_EQ(motech_character_blend_hit(&blend, &RIG, &CONFIG, HEAD), 1);
    CHECK_EQ(motech_character_blend_apply(&frame, &world, 7), MOTECH_ERR_NOT_FOUND);
}

/* ---- the death handoff ---- */

static const MoTechBodyId BONE_IDS[BONES] = {10, 11, 12, 13, 14};

/* A standing ragdoll that sleeps one meter behind its animation. */
static void stand_ragdoll(MoTechPhysicsWorld *fake) {
    const float heights[BONES] = {1.0f, 0.5f, 0.0f, 1.5f, 2.0f};
    for (int i = 0; i < BONES; i++) {
        fake->bones[i] = (MoTechBodyState){.position = motech_vec3(-1.0f, heights[i], 0.0f),
                                           .rotation = motech_quat_identity(),
                                           .resting = 1};
    }
    fake->bones[SHIN].velocity = motech_vec3(0.0f, 0.0f, 0.25f);
}

static const MoTechCharacterRelease RELEASE = {.bones = BONE_IDS,
                                               .count = BONES,
                                               .velocity = {3.0f, 1.0f, 0.0f},
                                               .topple = {0.0f, 0.0f, -0.5f},
                                               .up = {0.0f, 1.0f, 0.0f}};

/* A death leaves no bone standing still or behind. */
static void test_release(void) {
    MoTechPhysicsWorld fake = {0};
    const MoTechCharacterWorld world = {&API, &fake};
    MoTechCharacterBlend blend;
    MoTechPose animation[BONES];
    const MoTechCharacterFrame frame = {&RIG, &CONFIG, &blend, animation, 3};
    animation_pose(animation, 0.0f);
    stand_ragdoll(&fake);
    CHECK_EQ(motech_character_blend_init(&blend, 1), MOTECH_OK);
    CHECK_EQ(motech_character_blend_kill(&blend, &RIG, -1), 1);
    CHECK_EQ(motech_character_blend_release(&frame, &world, &RELEASE), 1);
    CHECK_EQ(fake.sets, BONES);
    for (int i = 0; i < BONES; i++) {
        CHECK_NEAR(fake.bones[i].position.x, 0.0f, 1e-6);
        CHECK_NEAR(fake.bones[i].velocity.x, 3.0f, 1e-6);
        CHECK_NEAR(fake.bones[i].velocity.y, 1.0f, 1e-6);
    }
    /* the feet stay, the head tips by all of the topple and the hips by half */
    CHECK_NEAR(fake.bones[SHIN].velocity.z, 0.25f, 1e-6);
    CHECK_NEAR(fake.bones[PELVIS].velocity.z, -0.25f, 1e-6);
    CHECK_NEAR(fake.bones[HEAD].velocity.z, -0.5f, 1e-6);
    CHECK_EQ(motech_character_blend_step(&blend, &CONFIG), MOTECH_OK);
    CHECK_EQ(motech_character_blend_release(&frame, &world, &RELEASE), 0);
    CHECK_EQ(fake.sets, BONES);
}

/* A release refuses what would leave a body standing, and a layer that is off calls nothing. */
static void test_release_refusals(void) {
    MoTechPhysicsWorld fake = {0};
    const MoTechCharacterWorld world = {&API, &fake};
    MoTechCharacterBlend blend;
    MoTechPose animation[BONES];
    const MoTechCharacterFrame frame = {&RIG, &CONFIG, &blend, animation, 3};
    animation_pose(animation, 0.0f);
    stand_ragdoll(&fake);
    CHECK_EQ(motech_character_blend_init(&blend, 0), MOTECH_OK);
    CHECK_EQ(motech_character_blend_kill(&blend, &RIG, -1), 0);
    CHECK_EQ(motech_character_blend_release(&frame, &world, &RELEASE), 0);
    CHECK_EQ(fake.reads, 0);
    CHECK_EQ(motech_character_blend_init(&blend, 1), MOTECH_OK);
    CHECK_EQ(motech_character_blend_kill(&blend, &RIG, -1), 1);
    MoTechCharacterRelease bad = RELEASE;
    bad.topple = motech_vec3(0.0f, 0.0f, 0.0f);
    CHECK_EQ(motech_character_blend_release(&frame, &world, &bad), MOTECH_ERR_INVALID);
    bad.topple = motech_vec3(0.0f, 1.0f, 0.0f);
    CHECK_EQ(motech_character_blend_release(&frame, &world, &bad), MOTECH_ERR_INVALID);
    bad = RELEASE;
    bad.count = BONES - 1;
    CHECK_EQ(motech_character_blend_release(&frame, &world, &bad), MOTECH_ERR_INVALID);
    fake.state_result = MOTECH_ERR_NOT_FOUND;
    CHECK_EQ(motech_character_blend_release(&frame, &world, &RELEASE), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(fake.sets, 0);
}

/* A death in a flinch only raises the weight of the ragdoll, and never pins its root again. */
static void test_handoff(void) {
    MoTechPhysicsWorld fake = {0};
    const MoTechCharacterWorld world = {&API, &fake};
    MoTechCharacterBlend blend;
    MoTechPose animation[BONES];
    MoTechPose ragdoll[BONES];
    MoTechPose out[BONES];
    const MoTechCharacterFrame frame = {&RIG, &CONFIG, &blend, animation, 3};
    animation_pose(animation, 0.0f);
    animation_pose(ragdoll, 0.0f);
    ragdoll[HEAD].position.x += 1.0f;
    CHECK_EQ(motech_character_blend_init(&blend, 1), MOTECH_OK);
    CHECK_EQ(motech_character_blend_hit(&blend, &RIG, &CONFIG, HEAD), 1);
    CHECK_EQ(motech_character_blend_apply(&frame, &world, 7), 1);
    CHECK_EQ(motech_character_blend_pose(&frame, ragdoll, out), MOTECH_OK);
    float weight = out[HEAD].position.x - animation[HEAD].position.x;
    CHECK(weight > 0.0f && weight < 1.0f);
    CHECK_EQ(motech_character_blend_kill(&blend, &RIG, HEAD), 1);
    const int pins = fake.pins;
    for (uint32_t tick = 0; tick < 2 * CONFIG.death_ticks; tick++) {
        CHECK(motech_character_blend_apply(&frame, &world, 7) >= 0);
        CHECK_EQ(motech_character_blend_pose(&frame, ragdoll, out), MOTECH_OK);
        const float next = out[HEAD].position.x - animation[HEAD].position.x;
        CHECK(next >= weight);
        weight = next;
        CHECK_EQ(motech_character_blend_step(&blend, &CONFIG), MOTECH_OK);
    }
    CHECK_EQ(weight, 1.0f);
    CHECK_EQ(fake.pins, pins);
}

/* ---- part C ---- */

/* The animation skeleton: origin, hip, knee, ankle. The leg hangs down and the knee bends to +z. */
enum { ORIGIN, HIP, KNEE, ANKLE, JOINTS };
static const int32_t PARENTS[JOINTS] = {-1, ORIGIN, HIP, KNEE};

static void stand(MoTechTransform *pose) {
    for (int i = 0; i < JOINTS; i++) {
        pose[i] = (MoTechTransform){motech_vec3(0.0f, -1.0f, 0.0f), motech_quat_identity(),
                                    motech_vec3(1.0f, 1.0f, 1.0f)};
    }
    pose[ORIGIN].position = motech_vec3(0.0f, 0.0f, 0.0f);
    pose[HIP].position = motech_vec3(0.0f, 2.0f, 0.0f);
}

static MoTechVec3 model_position(const MoTechTransform *pose, int joint) {
    MoTechVec3 at = pose[joint].position;
    for (int i = PARENTS[joint]; i >= 0; i = PARENTS[i]) {
        at = motech_vec3_add(pose[i].position, motech_quat_rotate(pose[i].rotation, at));
    }
    return at;
}

static MoTechQuat model_rotation(const MoTechTransform *pose, int joint) {
    MoTechQuat turn = pose[joint].rotation;
    for (int i = PARENTS[joint]; i >= 0; i = PARENTS[i]) {
        turn = motech_quat_mul(pose[i].rotation, turn);
    }
    return turn;
}

static void check_near3(MoTechVec3 a, MoTechVec3 b) {
    CHECK_NEAR(a.x, b.x, 1e-5);
    CHECK_NEAR(a.y, b.y, 1e-5);
    CHECK_NEAR(a.z, b.z, 1e-5);
}

static MoTechTwoBoneIk leg_to(MoTechVec3 target) {
    return (MoTechTwoBoneIk){.start = HIP,
                             .middle = KNEE,
                             .end = ANKLE,
                             .target = target,
                             .pole = motech_vec3(0.0f, 0.0f, 1.0f),
                             .middle_axis = motech_vec3(-1.0f, 0.0f, 0.0f),
                             .soften = 1.0f,
                             .weight = 1.0f};
}

static void test_two_bone(void) {
    MoTechCharacterBlend blend;
    CHECK_EQ(motech_character_blend_init(&blend, 1), MOTECH_OK);
    MoTechTransform pose[JOINTS];
    const MoTechCharacterFigure figure = {PARENTS, pose, JOINTS};
    stand(pose);
    MoTechTwoBoneIk ik = leg_to(motech_vec3(0.3f, 0.7f, 0.4f));
    CHECK_EQ(motech_character_blend_two_bone(&blend, &figure, &ik), 1);
    check_near3(model_position(pose, ANKLE), ik.target);
    CHECK(model_position(pose, KNEE).z > 0.3f);
    /* out of reach ends straight at the full length */
    stand(pose);
    ik = leg_to(motech_vec3(0.0f, -3.0f, 0.0f));
    CHECK_EQ(motech_character_blend_two_bone(&blend, &figure, &ik), 0);
    check_near3(model_position(pose, ANKLE), motech_vec3(0.0f, 0.0f, 0.0f));
    /* softened short of the full length, and half weight goes part of the way */
    stand(pose);
    ik = leg_to(motech_vec3(0.0f, 0.02f, 0.0f));
    ik.soften = 0.9f;
    CHECK_EQ(motech_character_blend_two_bone(&blend, &figure, &ik), 0);
    CHECK(model_position(pose, ANKLE).y > 0.02f);
    stand(pose);
    ik = leg_to(motech_vec3(0.0f, 1.0f, 0.0f));
    ik.weight = 0.5f;
    CHECK_EQ(motech_character_blend_two_bone(&blend, &figure, &ik), 0);
    CHECK(model_position(pose, ANKLE).y > 0.1f && model_position(pose, ANKLE).y < 0.9f);
    ik.end = HIP;
    CHECK_EQ(motech_character_blend_two_bone(&blend, &figure, &ik), MOTECH_ERR_INVALID);
    pose[HIP].scale.x = 2.0f;
    ik = leg_to(motech_vec3(0.0f, 1.0f, 0.0f));
    CHECK_EQ(motech_character_blend_two_bone(&blend, &figure, &ik), MOTECH_ERR_UNSUPPORTED);
}

static MoTechAimIk head_at(MoTechVec3 target) {
    return (MoTechAimIk){.joint = HIP,
                         .target = target,
                         .pole = motech_vec3(0.0f, 1.0f, 0.0f),
                         .forward = motech_vec3(0.0f, 0.0f, 1.0f),
                         .up = motech_vec3(0.0f, 1.0f, 0.0f),
                         .offset = motech_vec3(0.0f, 0.25f, 0.0f),
                         .weight = 1.0f};
}

static void test_aim_and_grip(void) {
    MoTechCharacterBlend blend;
    CHECK_EQ(motech_character_blend_init(&blend, 1), MOTECH_OK);
    MoTechTransform pose[JOINTS];
    const MoTechCharacterFigure figure = {PARENTS, pose, JOINTS};
    stand(pose);
    MoTechAimIk aim = head_at(motech_vec3(3.0f, 3.0f, 1.0f));
    CHECK_EQ(motech_character_blend_aim(&blend, &figure, &aim), 1);
    /* the ray from the offset along forward passes through the target */
    const MoTechQuat turn = model_rotation(pose, HIP);
    const MoTechVec3 from =
        motech_vec3_add(model_position(pose, HIP), motech_quat_rotate(turn, aim.offset));
    const MoTechVec3 forward = motech_quat_rotate(turn, aim.forward);
    const MoTechVec3 to = motech_vec3_sub(aim.target, from);
    CHECK_NEAR(motech_vec3_length(motech_vec3_cross(forward, to)), 0.0f, 1e-5);
    CHECK(motech_vec3_dot(forward, to) > 0.0f);
    CHECK(motech_quat_rotate(turn, aim.up).y > 0.5f);
    stand(pose);
    aim = head_at(motech_vec3(0.0f, 2.1f, 0.0f));
    CHECK_EQ(motech_character_blend_aim(&blend, &figure, &aim), 0);
    CHECK_EQ(pose[HIP].rotation.w, 1.0f);
    const MoTechTwoBoneIk arm = leg_to(motech_vec3(0.2f, 0.8f, 0.5f));
    const MoTechQuat grip = motech_quat(0.0f, HALF_ROOT, 0.0f, HALF_ROOT);
    CHECK_EQ(motech_character_blend_grip(&blend, &figure, &arm, grip), 1);
    check_near3(model_position(pose, ANKLE), arm.target);
    CHECK_NEAR(fabsf(motech_quat_dot(model_rotation(pose, ANKLE), grip)), 1.0f, 1e-5);
}

static MoTechCharacterFoot foot_of(void) {
    return (MoTechCharacterFoot){
        .leg = leg_to(motech_vec3(0.0f, 0.0f, 0.0f)),
        .model = {motech_vec3(5.0f, 1.0f, -2.0f), motech_quat(0.0f, HALF_ROOT, 0.0f, HALF_ROOT)},
        .up = motech_vec3(0.0f, 1.0f, 0.0f),
        .above = 0.5f,
        .below = 0.5f,
        .mask = 4};
}

static void test_foot(void) {
    MoTechPhysicsWorld fake = {.ground = 1, .height = 1.3f, .normal = {0.6f, 0.8f, 0.0f}};
    const MoTechCharacterWorld world = {&API, &fake};
    MoTechCharacterBlend blend;
    CHECK_EQ(motech_character_blend_init(&blend, 1), MOTECH_OK);
    MoTechTransform pose[JOINTS];
    MoTechTransform before[JOINTS];
    const MoTechCharacterFigure figure = {PARENTS, pose, JOINTS};
    const MoTechCharacterFoot foot = foot_of();
    stand(pose);
    CHECK_EQ(motech_character_blend_foot(&blend, &figure, &foot, &world), 1);
    CHECK_EQ(fake.ray.mask, 4u);
    CHECK_NEAR(fake.ray.origin.y, 1.5f, 1e-6);
    CHECK_NEAR(fake.ray.max_distance, 1.0f, 1e-6);
    /* the animated foot stood on the floor of the model, now it stands on the step */
    check_near3(model_position(pose, ANKLE), motech_vec3(0.0f, 0.3f, 0.0f));
    const MoTechVec3 sole = motech_quat_rotate(
        motech_quat_mul(foot.model.rotation, model_rotation(pose, ANKLE)), foot.up);
    check_near3(sole, fake.normal);
    stand(pose);
    memcpy(before, pose, sizeof(pose));
    fake.ground = 0;
    CHECK_EQ(motech_character_blend_foot(&blend, &figure, &foot, &world), 0);
    CHECK(same_bits(pose, before, sizeof(pose)));
}

/* Equal inputs give these bits on every processor and compiler. */
static void test_equal_bits(void) {
    MoTechPhysicsWorld fake = {.ground = 1, .height = 1.17f, .normal = {0.0f, 0.8f, 0.6f}};
    const MoTechCharacterWorld world = {&API, &fake};
    MoTechCharacterBlend blend;
    CHECK_EQ(motech_character_blend_init(&blend, 1), MOTECH_OK);
    MoTechTransform pose[JOINTS];
    const MoTechCharacterFigure figure = {PARENTS, pose, JOINTS};
    const MoTechCharacterFoot foot = foot_of();
    MoTechAimIk aim = head_at(motech_vec3(1.7f, 2.3f, 4.1f));
    aim.weight = 0.7f;
    uint64_t hashes[2];
    for (int run = 0; run < 2; run++) {
        stand(pose);
        CHECK(motech_character_blend_aim(&blend, &figure, &aim) >= 0);
        CHECK(motech_character_blend_foot(&blend, &figure, &foot, &world) >= 0);
        hashes[run] = motech_state_mix(MOTECH_STATE_HASH_START, pose, sizeof(pose));
    }
    CHECK_EQ(hashes[0], hashes[1]);
    CHECK_EQ(hashes[0], 0x9eae7286da857a87ull);
}

/* ---- part D ---- */

static void test_off_and_dead(void) {
    MoTechPhysicsWorld fake = {.ground = 1, .height = 1.3f, .normal = {0.0f, 1.0f, 0.0f}};
    const MoTechCharacterWorld world = {&API, &fake};
    MoTechCharacterBlend blend;
    MoTechPose animation[BONES];
    MoTechTransform pose[JOINTS];
    MoTechTransform before[JOINTS];
    const MoTechCharacterFigure figure = {PARENTS, pose, JOINTS};
    const MoTechCharacterFrame frame = {&RIG, &CONFIG, &blend, animation, 3};
    const MoTechCharacterFoot foot = foot_of();
    const MoTechAimIk aim = head_at(motech_vec3(3.0f, 3.0f, 1.0f));
    animation_pose(animation, 0.0f);
    stand(pose);
    memcpy(before, pose, sizeof(pose));
    for (uint32_t enabled = 0; enabled < 2; enabled++) {
        /* first off and alive, then on and dead */
        CHECK_EQ(motech_character_blend_init(&blend, enabled), MOTECH_OK);
        if (enabled) {
            CHECK_EQ(motech_character_blend_kill(&blend, &RIG, -1), 1);
        } else {
            CHECK_EQ(motech_character_blend_hit(&blend, &RIG, &CONFIG, CHEST), 0);
        }
        CHECK_EQ(motech_character_blend_two_bone(&blend, &figure, &foot.leg), 0);
        CHECK_EQ(motech_character_blend_grip(&blend, &figure, &foot.leg, motech_quat_identity()),
                 0);
        CHECK_EQ(motech_character_blend_aim(&blend, &figure, &aim), 0);
        CHECK_EQ(motech_character_blend_foot(&blend, &figure, &foot, &world), 0);
        CHECK(same_bits(pose, before, sizeof(pose)));
    }
    /* turning the layer off drops the death, and turning it on again never restarts it */
    CHECK_EQ(motech_character_blend_enable(&blend, 0), MOTECH_OK);
    CHECK_EQ(motech_character_blend_apply(&frame, &world, 7), 0);
    CHECK_EQ(motech_character_blend_enable(&blend, 1), MOTECH_OK);
    CHECK_EQ(motech_character_blend_apply(&frame, &world, 7), 0);
    CHECK_EQ(motech_character_blend_init(&blend, 0), MOTECH_OK);
    CHECK_EQ(motech_character_blend_kill(&blend, &RIG, SHIN), 0);
    CHECK_EQ(blend.phase, (uint32_t)MOTECH_CHARACTER_DEAD);
    CHECK_EQ(motech_character_blend_apply(&frame, &world, 7), 0);
    CHECK_EQ(fake.drives + fake.pins + fake.rays, 0);
}

/* Plays ticks with a death of one character and hits on the other, and notes each hash. */
static void play(MoTechCharacterBlend *blends, const MoTechStatePart *part, uint32_t from,
                 uint64_t *hashes) {
    for (uint32_t tick = from; tick < 12; tick++) {
        if (tick == 2) {
            CHECK_EQ(motech_character_blend_kill(&blends[0], &RIG, HEAD), 1);
        }
        if (tick == 3 || tick == 6) {
            CHECK_EQ(motech_character_blend_hit(&blends[1], &RIG, &CONFIG, THIGH), 1);
        }
        CHECK_EQ(motech_character_blend_step(&blends[0], &CONFIG), MOTECH_OK);
        CHECK_EQ(motech_character_blend_step(&blends[1], &CONFIG), MOTECH_OK);
        CHECK_EQ(part->hash(part->self, &hashes[tick]), MOTECH_OK);
    }
}

static void test_save_restore(void) {
    MoTechCharacterBlend blends[2];
    MoTechCharacterSet set = {blends, 2};
    MoTechStatePart part;
    CHECK_EQ(motech_character_blend_state_part(&set, &part), MOTECH_OK);
    CHECK_EQ(motech_character_blend_init(&blends[0], 1), MOTECH_OK);
    CHECK_EQ(motech_character_blend_init(&blends[1], 1), MOTECH_OK);
    uint64_t first[12];
    uint64_t again[12];
    uint8_t saved[sizeof(blends)];
    size_t size = 0;
    MoTechCharacterBlend start[2];
    memcpy(start, blends, sizeof(blends));
    play(blends, &part, 0, first);
    memcpy(blends, start, sizeof(blends));
    for (uint32_t tick = 0; tick < 5; tick++) {
        /* the same ticks up to the middle of a death and a flinch */
        if (tick == 2) {
            CHECK_EQ(motech_character_blend_kill(&blends[0], &RIG, HEAD), 1);
        }
        if (tick == 3) {
            CHECK_EQ(motech_character_blend_hit(&blends[1], &RIG, &CONFIG, THIGH), 1);
        }
        CHECK_EQ(motech_character_blend_step(&blends[0], &CONFIG), MOTECH_OK);
        CHECK_EQ(motech_character_blend_step(&blends[1], &CONFIG), MOTECH_OK);
    }
    CHECK_EQ(part.save(part.self, saved, sizeof(saved), &size), MOTECH_OK);
    CHECK_EQ(size, sizeof(blends));
    const float weak = strength_of(&blends[1], SHIN);
    play(blends, &part, 5, again);
    CHECK_EQ(part.restore(part.self, saved, size), MOTECH_OK);
    CHECK_EQ(strength_of(&blends[1], SHIN), weak);
    play(blends, &part, 5, again);
    CHECK(same_bits(&first[5], &again[5], 7 * sizeof(first[0])));
    /* a bad record changes no record */
    memcpy(start, blends, sizeof(blends));
    saved[sizeof(MoTechCharacterBlend) + 4] = 9;
    CHECK_EQ(part.restore(part.self, saved, size), MOTECH_ERR_FORMAT);
    CHECK_EQ(part.restore(part.self, saved, size - 4), MOTECH_ERR_FORMAT);
    CHECK(same_bits(blends, start, sizeof(blends)));
    CHECK_EQ(part.save(part.self, saved, size - 1, &size), MOTECH_ERR_FULL);
}

static void test_profile(void) {
    MoTechRagdollProfile profile = motech_ragdoll_profile_grounded();
    MoTechCharacterBlendConfig config = {.flinch_ticks = 9, .flinch_strength = 0.5f};
    MoTechTickRate rate = {60, MOTECH_NS_PER_SECOND};
    CHECK_EQ(motech_character_blend_profile(&profile, rate, &config), MOTECH_OK);
    CHECK_EQ(config.death_ticks, 48);
    CHECK_EQ(config.death_limb_ticks, 12);
    CHECK_EQ(config.flinch_ticks, 9);
    CHECK_NEAR(config.hertz, 4.0, 0.0);
    CHECK_NEAR(config.max_torque, 60.0, 0.0);
    CHECK_EQ(motech_character_blend_config_check(&config), MOTECH_OK);
    rate.ticks = 240;
    profile.drive_max_torque = 150.0f;
    CHECK_EQ(motech_character_blend_profile(&profile, rate, &config), MOTECH_OK);
    CHECK_EQ(config.death_ticks, 192);
    CHECK_EQ(config.death_limb_ticks, 48);
    CHECK_NEAR(config.max_torque, 150.0, 0.0);

    CHECK_EQ(motech_character_blend_profile(&profile, rate, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_character_blend_profile(nullptr, rate, &config), MOTECH_ERR_INVALID);
    rate.ticks = 1; /* both durations round to one tick */
    CHECK_EQ(motech_character_blend_profile(&profile, rate, &config), MOTECH_ERR_INVALID);
    rate.ticks = 1000;
    profile.death_seconds = 100.0; /* past the longest death */
    CHECK_EQ(motech_character_blend_profile(&profile, rate, &config), MOTECH_ERR_INVALID);
    CHECK_EQ(config.death_ticks, 192);
}

int main(void) {
    test_begin();
    test_profile();
    test_refusals();
    test_death();
    test_flinch();
    test_release();
    test_release_refusals();
    test_handoff();
    test_two_bone();
    test_aim_and_grip();
    test_foot();
    test_equal_bits();
    test_off_and_dead();
    test_save_restore();
    return test_finish();
}

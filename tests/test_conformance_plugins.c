#include <stddef.h>

#include "check.h"
#include "motech/conformance.h"
#include "motech/fs.h"
#include "ref_animation.h"
#include "ref_physics.h"

/* The conformance checks of the plugins pass on the references and catch broken plugins. */

static void print_failure(void *user, const char *line) {
    (void)user;
    (void)fprintf(stderr, "%s\n", line);
}

static uint32_t physics_failures(const MoTechPhysicsApi *api, MoTechConformanceLogFn log) {
    MoTechConformance report;
    motech_conformance_init(&report, log, nullptr);
    int rc = motech_conformance_physics(&report, api);
    CHECK_EQ(rc, report.failed == 0 ? MOTECH_OK : MOTECH_ERR_CONTRACT);
    return report.failed;
}

/* A restore that forgets to bring anything back. */
static int lazy_restore(MoTechPhysicsWorld *world, const void *state, size_t size) {
    (void)world;
    (void)state;
    (void)size;
    return MOTECH_OK;
}

/* A step that stands still. */
static int lazy_step(MoTechPhysicsWorld *world) {
    (void)world;
    return MOTECH_OK;
}

/* A list of contacts from the last to the first. */
static int backward_contacts(MoTechPhysicsWorld *world, MoTechContact *out, size_t capacity,
                             size_t *count) {
    const int rc = ref_physics_api()->contacts(world, out, capacity, count);
    for (size_t i = 0; rc == MOTECH_OK && i < *count / 2; i++) {
        const MoTechContact first = out[i];
        out[i] = out[*count - 1 - i];
        out[*count - 1 - i] = first;
    }
    return rc;
}

/* A joint that takes a drive and never obeys it. */
static int lazy_drive(MoTechPhysicsWorld *world, MoTechBodyJointId joint,
                      const MoTechBodyJointDrive *drive) {
    const MoTechBodyJointDrive off = {.mode = MOTECH_BODY_DRIVE_OFF};
    const int rc = ref_physics_api()->joint_drive(world, joint, drive);
    return rc == MOTECH_OK ? ref_physics_api()->joint_drive(world, joint, &off) : rc;
}

/* A plugin that offers less still passes, and one that does it wrong does not. */
static void test_body_parts(void) {
    MoTechPhysicsApi plain = *ref_physics_api();
    plain.capabilities = MOTECH_PHYSICS_CAP_SAVE_STATE | MOTECH_PHYSICS_CAP_RAGDOLL;
    plain.joint_create = nullptr;
    plain.joint_destroy = nullptr;
    plain.joint_drive = nullptr;
    plain.joint_state = nullptr;
    plain.contacts = nullptr;
    CHECK_EQ(physics_failures(&plain, print_failure), 0u);
    plain.table.struct_size = offsetof(MoTechPhysicsApi, joint_create); /* a shorter table */
    CHECK_EQ(physics_failures(&plain, print_failure), 0u);
    MoTechPhysicsApi broken = *ref_physics_api();
    broken.contacts = backward_contacts;
    CHECK(physics_failures(&broken, nullptr) > 0u);
    broken = *ref_physics_api();
    broken.joint_drive = lazy_drive;
    CHECK(physics_failures(&broken, nullptr) > 0u);
}

/* A plugin without ragdolls leaves their four slots empty and passes. */
static void test_no_ragdolls(void) {
    MoTechPhysicsApi solid = *ref_physics_api();
    solid.capabilities &= ~(uint32_t)MOTECH_PHYSICS_CAP_RAGDOLL;
    solid.ragdoll_create = nullptr;
    solid.ragdoll_destroy = nullptr;
    solid.ragdoll_bone = nullptr;
    solid.ragdoll_pose = nullptr;
    CHECK_EQ(physics_failures(&solid, print_failure), 0u);
}

static void test_physics(void) {
    CHECK_EQ(physics_failures(ref_physics_api(), print_failure), 0u);
    CHECK(physics_failures(nullptr, nullptr) > 0u);
    MoTechPhysicsApi broken = *ref_physics_api();
    broken.state_restore = lazy_restore;
    CHECK(physics_failures(&broken, nullptr) > 0u);
    broken = *ref_physics_api();
    broken.step = lazy_step;
    CHECK(physics_failures(&broken, nullptr) > 0u);
}

/* A sample that always gives the first frame. */
static int frozen_sample(void *self, MoTechClipId clip, float seconds, MoTechTransform *pose,
                         size_t joint_count) {
    MoTechAnimationApi real;
    ref_animation_api(self, &real);
    return real.sample(self, clip, seconds > 0.0f ? 0.0f : seconds, pose, joint_count);
}

static void test_animation(void) {
    RefAnimation *animation = ref_animation_create();
    CHECK(animation != nullptr);
    if (!animation) {
        return;
    }
    MoTechAnimationApi api;
    ref_animation_api(animation, &api);
    MoTechConformance report;
    motech_conformance_init(&report, print_failure, nullptr);
    CHECK_EQ(motech_conformance_animation(&report, &api), MOTECH_OK);
    CHECK(report.passed > 30u);
    api.sample = frozen_sample;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_animation(&report, &api), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_animation(&report, nullptr), MOTECH_ERR_CONTRACT);
    ref_animation_destroy(animation);
}

/* A save that fails, so the check never learns how large a state is. */
static int no_save(MoTechPhysicsWorld *world, void *state, size_t capacity, size_t *size) {
    (void)world;
    (void)state;
    (void)capacity;
    (void)size;
    return MOTECH_ERR_FULL;
}

static size_t g_largest_restore;

/* A restore that only notes the largest size it was handed. */
static int noted_restore(MoTechPhysicsWorld *world, const void *state, size_t size) {
    (void)world;
    (void)state;
    g_largest_restore = size > g_largest_restore ? size : g_largest_restore;
    return MOTECH_ERR_FORMAT;
}

/* A failed save must not turn into a restore of a size that wrapped around. */
static void test_failed_save(void) {
    MoTechPhysicsApi broken = *ref_physics_api();
    broken.state_save = no_save;
    broken.state_restore = noted_restore;
    CHECK(physics_failures(&broken, nullptr) > 0u);
    CHECK_EQ(g_largest_restore, 0u);
}

/* The reference holds one clip and refuses a second one instead of replacing the first. */
static void test_one_clip(void) {
    RefAnimation *animation = ref_animation_create();
    CHECK(animation != nullptr);
    if (!animation) {
        return;
    }
    MoTechAnimationApi api;
    ref_animation_api(animation, &api);
    const MoTechSkeletonJoint joint = {"root", -1, {{0, 0, 0}, {0, 0, 0, 1}, {1, 1, 1}}};
    const MoTechSkeletonDesc skeleton = {&joint, 1};
    const MoTechClipTrack still = {0};
    MoTechClipDesc clip = {0, 1.0f, &still, 1};
    MoTechClipId first = 0;
    MoTechClipId second = 0;
    CHECK_EQ(api.skeleton_create(api.self, &skeleton, &clip.skeleton), MOTECH_OK);
    CHECK_EQ(api.clip_create(api.self, &clip, &first), MOTECH_OK);
    clip.seconds = 2.0f;
    CHECK_EQ(api.clip_create(api.self, &clip, &second), MOTECH_ERR_FULL);
    CHECK_EQ(second, 0u);
    MoTechTransform pose;
    CHECK_EQ(api.sample(api.self, first, 2.0f, &pose, 1), MOTECH_ERR_INVALID);
    ref_animation_destroy(animation);
}

/* A world of one counter whose step refuses one chosen call. */
typedef struct Counter {
    uint32_t value;
    uint32_t calls;
    uint32_t refused_call;
} Counter;

static int counter_step(void *self, const MoTechSimInput *input) {
    (void)input;
    Counter *counter = self;
    counter->value++;
    return ++counter->calls == counter->refused_call ? MOTECH_ERR_FULL : MOTECH_OK;
}

static int counter_save(void *self, void *bytes, size_t capacity, size_t *size) {
    if (capacity < sizeof(uint32_t)) {
        return MOTECH_ERR_FULL;
    }
    motech_state_put_u32(bytes, ((const Counter *)self)->value);
    *size = sizeof(uint32_t);
    return MOTECH_OK;
}

static int counter_restore(void *self, const void *bytes, size_t size) {
    if (size != sizeof(uint32_t)) {
        return MOTECH_ERR_FORMAT;
    }
    ((Counter *)self)->value = motech_state_get_u32(bytes);
    return MOTECH_OK;
}

static int counter_hash(void *self, uint64_t *out) {
    *out = ((const Counter *)self)->value + 1u;
    return MOTECH_OK;
}

/* A second pass that stops early is one failure. Its unwritten ticks are never compared. */
static void test_stopped_pass(void) {
    enum { TICKS = 8 };
    Counter counter = {.refused_call = TICKS + 3};
    const MoTechStatePart part = {"counter",    &counter,        sizeof(uint32_t),
                                  counter_save, counter_restore, counter_hash};
    const MoTechSimOps ops = {.table = MOTECH_TABLE_HEADER(MoTechSimOps),
                              .self = &counter,
                              .capabilities =
                                  MOTECH_SIM_CAP_STEP_WORLD | MOTECH_SIM_CAP_WORLD_STATE,
                              .state = {.parts = &part, .count = 1},
                              .step_world = counter_step};
    static MoTechMoveCmd cmds[TICKS * MOTECH_PARTICIPANT_MAX];
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_sim(&report, &ops, MOTECH_SIM_TIER_LOCKSTEP, cmds, TICKS),
             MOTECH_ERR_CONTRACT);
    CHECK_EQ(report.failed, 1u);
    CHECK_EQ(counter.value, 0u);
}

/* A file system with a missing call fails the report before the check calls through it. */
static void test_incomplete_fs(void) {
    const MoTechFs *host = motech_fs_host();
    MoTechFs broken[] = {*host, *host, *host, *host, *host, *host};
    broken[0].kind = nullptr;
    broken[1].read = nullptr;
    broken[2].write = nullptr;
    broken[3].mkdir = nullptr;
    broken[4].list = nullptr;
    broken[5].remove_all = nullptr;
    for (size_t i = 0; i < sizeof broken / sizeof broken[0]; i++) {
        MoTechConformance report;
        motech_conformance_init(&report, nullptr, nullptr);
        CHECK_EQ(motech_conformance_pack(&report, &broken[i], "/nowhere/scratch"),
                 MOTECH_ERR_CONTRACT);
        CHECK_EQ(report.failed, 1u);
    }
}

int main(void) {
    test_begin();
    test_stopped_pass();
    test_physics();
    test_body_parts();
    test_no_ragdolls();
    test_animation();
    test_failed_save();
    test_one_clip();
    test_incomplete_fs();
    return test_finish();
}

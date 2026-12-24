#include "check.h"
#include "motech/conformance.h"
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

int main(void) {
    test_begin();
    test_physics();
    test_animation();
    return test_finish();
}

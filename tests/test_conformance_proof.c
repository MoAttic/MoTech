#include "check.h"
#include "motech/conformance_proof.h"
#include "ref_animation.h"
#include "ref_physics.h"

/* A short proof passes on the reference plugins, and a broken plugin is named with its tick. */

enum { TICKS = 96, BACK = 8, THREADS = 4 };

static void print_failure(void *user, const char *line) {
    (void)user;
    (void)fprintf(stderr, "%s\n", line);
}

static MoTechReferenceProof plan(const MoTechPhysicsApi *physics,
                                 const MoTechAnimationApi *animation) {
    return (MoTechReferenceProof){physics, animation, TICKS, BACK, THREADS};
}

static void test_passes(void) {
    RefAnimation *animation = ref_animation_create();
    MoTechAnimationApi api;
    ref_animation_api(animation, &api);
    const MoTechReferenceProof proof = plan(ref_physics_api(), &api);
    MoTechProofResult result;
    MoTechConformance report;
    motech_conformance_init(&report, print_failure, nullptr);
    CHECK_EQ(motech_conformance_reference_proof(&report, &proof, &result), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    CHECK(result.hash != 0 && result.part[0] == 0 && result.pass[0] == 0);
    ref_animation_destroy(animation);
}

/* A restore that brings nothing back, so the bodies stay where the wrong guess left them. */
static int lazy_restore(MoTechPhysicsWorld *, const void *, size_t) {
    return MOTECH_OK;
}

/* A step that differs in the second world of this process. */
static int g_worlds;
static int g_steps;
static int counted_create(void *self, const MoTechPhysicsConfig *config, MoTechPhysicsWorld **out) {
    g_worlds++;
    g_steps = 0;
    return ref_physics_api()->world_create(self, config, out);
}
static int odd_step(MoTechPhysicsWorld *world) {
    g_steps++;
    const int rc = ref_physics_api()->step(world);
    if (g_worlds == 2 && g_steps == 41) { /* the step of tick 40 */
        CHECK_EQ(ref_physics_api()->body_set_mask(world, 1u, 0), MOTECH_OK); /* the ground */
    }
    return rc;
}

static void test_names_the_part(void) {
    MoTechPhysicsApi broken = *ref_physics_api();
    broken.state_restore = lazy_restore;
    MoTechReferenceProof proof = plan(&broken, nullptr);
    MoTechProofResult result;
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_reference_proof(&report, &proof, &result), MOTECH_ERR_CONTRACT);
    CHECK_STR(result.pass, "rollback");
    CHECK_STR(result.part, "physics");
    CHECK_EQ(result.tick, 0u);

    broken = *ref_physics_api();
    broken.world_create = counted_create;
    broken.step = odd_step;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_reference_proof(&report, &proof, &result), MOTECH_ERR_CONTRACT);
    CHECK_STR(result.pass, "second run");
    CHECK_STR(result.part, "physics");
    CHECK_EQ(result.tick, 40u);
    CHECK(strstr(report.first_failure, "tick 40, part physics") != nullptr);
}

static void test_refusals(void) {
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    MoTechReferenceProof proof = plan(nullptr, nullptr);
    CHECK_EQ(motech_conformance_reference_proof(&report, &proof, nullptr), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_reference_proof(nullptr, &proof, nullptr), MOTECH_ERR_INVALID);
    proof = plan(ref_physics_api(), nullptr);
    proof.threads = 1;
    CHECK_EQ(motech_conformance_reference_proof(&report, &proof, nullptr), MOTECH_ERR_CONTRACT);
    proof.threads = THREADS;
    proof.back = 7; /* no divisor of the length */
    CHECK_EQ(motech_conformance_reference_proof(&report, &proof, nullptr), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_proof(&report, nullptr, nullptr), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_proof(nullptr, nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_determinism(&report, nullptr), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_determinism(nullptr, nullptr), MOTECH_ERR_INVALID);
}

/* An open that says it worked and gives no engine. */
static int empty_open(void *, uint32_t, MoTechEngine **) {
    return MOTECH_OK;
}

static void empty_close(void *, MoTechEngine *) {
}

static size_t no_inputs(void *, uint64_t, MoTechTickInput *, size_t) {
    return 0;
}

static void test_empty_open(void) {
    const MoTechConformanceProof proof = {.table = MOTECH_TABLE_HEADER(MoTechConformanceProof),
                                          .ticks = TICKS,
                                          .back = BACK,
                                          .threads = THREADS,
                                          .seed = 1,
                                          .open = empty_open,
                                          .close = empty_close,
                                          .inputs = no_inputs};
    MoTechProofResult result;
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_proof(&report, &proof, &result), MOTECH_ERR_CONTRACT);
    CHECK_STR(result.pass, "first run");
    CHECK_STR(result.part, "open");
}

/* A refused plan leaves an empty result. */
static void test_refused_result(void) {
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    MoTechProofResult result;
    memset(&result, 'x', sizeof(result));
    CHECK_EQ(motech_conformance_proof(&report, nullptr, &result), MOTECH_ERR_CONTRACT);
    CHECK(result.hash == 0 && result.tick == 0 && result.pass[0] == 0 && result.part[0] == 0);
    memset(&result, 'x', sizeof(result));
    const MoTechReferenceProof none = plan(nullptr, nullptr);
    CHECK_EQ(motech_conformance_reference_proof(&report, &none, &result), MOTECH_ERR_CONTRACT);
    CHECK(result.hash == 0 && result.tick == 0 && result.pass[0] == 0 && result.part[0] == 0);
}

/* A table with a missing slot fails the report before the game calls through it. */
static void test_incomplete_tables(void) {
    const MoTechPhysicsApi physics = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsApi),
                                      .capabilities = MOTECH_PHYSICS_CAP_SAVE_STATE};
    const MoTechAnimationApi animation = {.table = MOTECH_TABLE_HEADER(MoTechAnimationApi)};
    const MoTechReferenceProof plans[] = {plan(&physics, nullptr), plan(nullptr, &animation)};
    for (size_t i = 0; i < sizeof plans / sizeof plans[0]; i++) {
        MoTechConformance report;
        motech_conformance_init(&report, nullptr, nullptr);
        CHECK_EQ(motech_conformance_reference_proof(&report, &plans[i], nullptr),
                 MOTECH_ERR_CONTRACT);
        CHECK_EQ(report.failed, 1u);
    }
}

int main(void) {
    test_begin();
    test_incomplete_tables();
    test_passes();
    test_names_the_part();
    test_refusals();
    test_empty_open();
    test_refused_result();
    return test_finish();
}

#include "check.h"
#include "motech/conformance.h"

/*
 * The GPU conformance checks pass on the software device and catch broken devices. Each part runs
 * the whole suite once or twice, so each is a test of its own, named by the argument.
 */

static MoTechGpuSoft *g_soft;

static void print_failure(void *user, const char *line) {
    (void)user;
    (void)fprintf(stderr, "%s\n", line);
}

static int set_output(void *user, int32_t width, int32_t height) {
    (void)user;
    return motech_gpu_soft_set_output(g_soft, width, height);
}

/* A show that says it worked and never calls done. */
static int silent_show(void *self, const MoTechGpuShow *show) {
    (void)self;
    (void)show;
    return MOTECH_OK;
}

static int refused_output(void *user, int32_t width, int32_t height) {
    (void)user;
    (void)width;
    (void)height;
    return MOTECH_ERR_IO;
}

/* The full check must fail on this stage and name its first failure. */
static bool refused_stage(const MoTechConformanceGpu *stage) {
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    int rc = motech_conformance_gpu(&report, stage);
    return rc == MOTECH_ERR_CONTRACT && report.failed > 0 && report.first_failure[0] != 0;
}

/* A second run on the same device passes the same checks, so the first one left no surface. */
static void test_repeat(void) {
    const MoTechConformanceGpu stage = {motech_gpu_soft_api(g_soft), set_output, nullptr};
    MoTechConformance first;
    MoTechConformance again;
    motech_conformance_init(&first, print_failure, nullptr);
    motech_conformance_init(&again, print_failure, nullptr);
    CHECK_EQ(motech_conformance_gpu(&first, &stage), MOTECH_OK);
    CHECK_EQ(motech_conformance_gpu(&again, &stage), MOTECH_OK);
    CHECK(first.passed > 0);
    CHECK_EQ(first.passed, again.passed);
}

static void test_broken_stages(void) {
    const MoTechGpuApi *good = motech_gpu_soft_api(g_soft);
    MoTechGpuApi broken = *good;
    broken.show = silent_show;
    CHECK(refused_stage(&(MoTechConformanceGpu){&broken, set_output, nullptr}));
    broken = *good;
    broken.table.abi_version = 0;
    CHECK(refused_stage(&(MoTechConformanceGpu){&broken, set_output, nullptr}));
    broken = *good;
    broken.table.struct_size = (uint32_t)sizeof(MoTechTableHeader);
    CHECK(refused_stage(&(MoTechConformanceGpu){&broken, set_output, nullptr}));
    CHECK(refused_stage(&(MoTechConformanceGpu){good, refused_output, nullptr}));
    CHECK(refused_stage(&(MoTechConformanceGpu){good, nullptr, nullptr}));
    CHECK(refused_stage(&(MoTechConformanceGpu){nullptr, set_output, nullptr}));
    CHECK(refused_stage(nullptr));
}

static uint32_t failures(const MoTechGpuApi *api, MoTechConformanceLogFn log) {
    MoTechConformanceGpu stage = {api, set_output, nullptr};
    MoTechConformance report;
    motech_conformance_init(&report, log, nullptr);
    int rc = motech_conformance_gpu(&report, &stage);
    CHECK_EQ(rc, report.failed == 0 ? MOTECH_OK : MOTECH_ERR_CONTRACT);
    return report.failed;
}

/* A replay that says it worked and does nothing. */
static int lazy_replay(void *self, const MoTechGpuList *list) {
    (void)self;
    (void)list;
    return MOTECH_OK;
}

static void test_broken_replay(void) {
    MoTechGpuApi broken = *motech_gpu_soft_api(g_soft);
    broken.replay = lazy_replay;
    CHECK(failures(&broken, nullptr) > 0u);
    broken.replay = nullptr;
    CHECK(failures(&broken, nullptr) > 0u);
    CHECK(failures(nullptr, nullptr) > 0u);
    CHECK_EQ(motech_conformance_gpu(nullptr, nullptr), MOTECH_ERR_INVALID);
}

int main(int argc, char **argv) {
    static const struct {
        const char *name;
        void (*run)(void);
    } parts[] = {
        {"repeat", test_repeat}, {"stages", test_broken_stages}, {"replay", test_broken_replay}};
    uint32_t ran = 0;
    test_begin();
    g_soft = motech_gpu_soft_create();
    CHECK(g_soft != nullptr);
    for (size_t i = 0; argc == 2 && i < sizeof parts / sizeof parts[0]; i++) {
        if (strcmp(argv[1], parts[i].name) == 0) {
            parts[i].run();
            ran++;
        }
    }
    CHECK_EQ(ran, 1u); /* a part that nobody knows is no pass */
    motech_gpu_soft_destroy(g_soft);
    return test_finish();
}

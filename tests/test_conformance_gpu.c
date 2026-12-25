#include "check.h"
#include "motech/conformance.h"

/* The GPU conformance checks pass on the software device and catch broken devices. */

static MoTechGpuSoft *g_soft;

static void print_failure(void *user, const char *line) {
    (void)user;
    (void)fprintf(stderr, "%s\n", line);
}

static int set_output(void *user, int32_t width, int32_t height) {
    (void)user;
    return motech_gpu_soft_set_output(g_soft, width, height);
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

int main(void) {
    test_begin();
    g_soft = motech_gpu_soft_create();
    CHECK(g_soft != nullptr);
    CHECK_EQ(failures(motech_gpu_soft_api(g_soft), print_failure), 0u);
    MoTechGpuApi broken = *motech_gpu_soft_api(g_soft);
    broken.replay = lazy_replay;
    CHECK(failures(&broken, nullptr) > 0u);
    broken.replay = nullptr;
    CHECK(failures(&broken, nullptr) > 0u);
    CHECK(failures(nullptr, nullptr) > 0u);
    CHECK_EQ(motech_conformance_gpu(nullptr, nullptr), MOTECH_ERR_INVALID);
    motech_gpu_soft_destroy(g_soft);
    return test_finish();
}

#include "check.h"
#include "gpu_cases.h"

/* The software device at odd sizes, the largest one included, and at odd show rates. */

static void print_failure(void *user, const char *line) {
    (void)user;
    (void)fprintf(stderr, "%s\n", line);
}

static int set_output(void *user, int32_t width, int32_t height) {
    return motech_gpu_soft_set_output((MoTechGpuSoft *)user, width, height);
}

int main(void) {
    test_begin();
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    CHECK(soft != nullptr);
    MoTechConformanceGpu stage = {motech_gpu_soft_api(soft), set_output, soft};
    CHECK_EQ(gpu_check_cases(&stage, print_failure), 0u);
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_gpu_size(&report, &stage, nullptr), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_gpu_rate(&report, &stage, 0, 1), MOTECH_ERR_CONTRACT);
    static const MoTechConformanceGpuSize unusable[] = {
        {0, 2, 1, 1}, {2, 1, 1, 1}, {2, 2, 0, 1}, {2, 2, 1, -1}};
    for (size_t i = 0; i < sizeof unusable / sizeof unusable[0]; i++) {
        CHECK_EQ(motech_conformance_gpu_size(&report, &stage, &unusable[i]), MOTECH_ERR_CONTRACT);
    }
    CHECK_EQ(motech_conformance_gpu_size(nullptr, &stage, &unusable[0]), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_gpu_rate(nullptr, &stage, 1, 1), MOTECH_ERR_INVALID);
    motech_gpu_soft_destroy(soft);
    return test_finish();
}

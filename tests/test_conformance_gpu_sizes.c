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

/* The smallest usable pairs and strips first, then the largest outputs. */
static const MoTechConformanceGpuSize ODD_SIZES[] = {
    {2, 2, 1, 1},     {37, 2, 3, 1},        {2, 1999, 1, 37},
    {1999, 2, 37, 1}, {20000, 10984, 1, 1}, {INT32_MAX, INT32_MAX, 1, 1}};
constexpr size_t SMALL_SIZES = 2;

/* Shows per second and lists per second, at the limit of the list count and at odd rates. */
static const uint32_t ODD_RATES[][2] = {{1, 37}, {37, 1}, {984, 1}, {1, 254}, {1, 1}};
constexpr size_t RATE_COUNT = sizeof ODD_RATES / sizeof ODD_RATES[0];

/* Runs the first `sizes` odd sizes and `rates` odd rates and gives the count of passed checks. */
static uint32_t odd_cases(const MoTechConformanceGpu *stage, size_t sizes, size_t rates) {
    MoTechConformance report;
    motech_conformance_init(&report, print_failure, nullptr);
    for (size_t i = 0; i < sizes; i++) {
        CHECK_EQ(motech_conformance_gpu_size(&report, stage, &ODD_SIZES[i]), MOTECH_OK);
    }
    for (size_t i = 0; i < rates; i++) {
        CHECK_EQ(motech_conformance_gpu_rate(&report, stage, ODD_RATES[i][0], ODD_RATES[i][1]),
                 MOTECH_OK);
    }
    CHECK_EQ(report.failed, 0u);
    return report.passed;
}

/* A list count past 254 does not fit its column, and nothing runs without a stage or a size. */
static void test_refusals(MoTechGpuSoft *soft, const MoTechConformanceGpu *stage) {
    static const MoTechConformanceGpuSize unusable[] = {
        {0, 2, 1, 1}, {2, 1, 1, 1},         {2, 2, 0, 1},         {2, 2, 1, -1},
        {1, 1, 1, 1}, {INT32_MIN, 2, 1, 1}, {2, 2, INT32_MIN, 1}, {-2, -2, 1, 1}};
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_gpu_size(&report, stage, nullptr), MOTECH_ERR_CONTRACT);
    for (size_t i = 0; i < sizeof unusable / sizeof unusable[0]; i++) {
        CHECK_EQ(motech_conformance_gpu_size(&report, stage, &unusable[i]), MOTECH_ERR_CONTRACT);
    }
    CHECK_EQ(motech_conformance_gpu_size(&report, nullptr, &ODD_SIZES[0]), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_gpu_rate(&report, stage, 0, 1), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_gpu_rate(&report, stage, 1, 0), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_gpu_rate(&report, stage, 1, 255), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_gpu_rate(&report, stage, 1, UINT32_MAX), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_gpu_rate(&report, nullptr, 1, 1), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_gpu_size(nullptr, stage, &unusable[0]), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_gpu_rate(nullptr, stage, 1, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gpu_soft_set_output(nullptr, 2, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gpu_soft_set_output(soft, 0, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gpu_soft_set_output(soft, 2, INT32_MIN), MOTECH_ERR_INVALID);
}

int main(void) {
    test_begin();
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    CHECK(soft != nullptr);
    MoTechConformanceGpu stage = {motech_gpu_soft_api(soft), set_output, soft};
    CHECK_EQ(gpu_check_cases(&stage, print_failure), 0u);
    CHECK(odd_cases(&stage, sizeof ODD_SIZES / sizeof ODD_SIZES[0], RATE_COUNT) > 0);
    const uint32_t small = odd_cases(&stage, SMALL_SIZES, 2);
    CHECK_EQ(odd_cases(&stage, SMALL_SIZES, 2), small);
    test_refusals(soft, &stage);
    motech_gpu_soft_destroy(soft);
    return test_finish();
}

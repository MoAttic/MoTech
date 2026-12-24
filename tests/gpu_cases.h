#ifndef MOTECH_TEST_GPU_CASES_H
#define MOTECH_TEST_GPU_CASES_H

#include "motech/conformance.h"

/* The sizes and rates that every GPU device is checked at. */

static const MoTechConformanceGpuSize GPU_SIZES[] = {
    {20000, 10984, 640, 448}, {1337, 777, 1337, 777}, {419, 1999, 419, 1999}};
static const uint32_t GPU_SHOW_RATES[] = {984, 37};
constexpr uint32_t GPU_LIST_RATE = 60;

/* Runs every size and rate and returns the number of failures. */
static inline uint32_t gpu_check_cases(const MoTechConformanceGpu *stage,
                                       MoTechConformanceLogFn log) {
    MoTechConformance report;
    motech_conformance_init(&report, log, nullptr);
    for (size_t i = 0; i < sizeof GPU_SIZES / sizeof GPU_SIZES[0]; i++) {
        (void)motech_conformance_gpu_size(&report, stage, &GPU_SIZES[i]);
    }
    for (size_t i = 0; i < sizeof GPU_SHOW_RATES / sizeof GPU_SHOW_RATES[0]; i++) {
        (void)motech_conformance_gpu_rate(&report, stage, GPU_SHOW_RATES[i], GPU_LIST_RATE);
    }
    return report.failed;
}

#endif

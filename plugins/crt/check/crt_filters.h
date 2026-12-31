#ifndef MOTECH_CRT_CHECK_FILTERS_H
#define MOTECH_CRT_CHECK_FILTERS_H

#include <gpu_loan.h>
#include <motech_oled_care.h>

#include "motech_crt.h"

/* Puts the CRT filter and OLED Care around a real device and around the software device and
 * compares the output. The caller has targets 1 and 2 of the loan scene on both devices. */

/** The overlay of a loan show, and the sizes and mode pairs that are compared. */
enum { CRT_CHECK_RUNS = 3, CRT_CHECK_QUADS = 4, CRT_CHECK_SIZES = 4, CRT_CHECK_PAIRS = 3 };
/** The pixels of the largest size. */
enum { CRT_CHECK_WIDE = 233, CRT_CHECK_HIGH = 2160 };

/** Both filters around one device: the title, CRT, OLED Care, the device. */
typedef struct CrtCheckChain {
    MoTechOledHealthFilter *care;
    MoTechCrtFilter *crt;
} CrtCheckChain;

/** Builds the chain with each filter in its own mode. */
static inline bool crt_check_open(CrtCheckChain *chain, const MoTechGpuApi *inner,
                                  uint32_t crt_mode, uint32_t care_mode) {
    MoTechCrtConfig lines;
    MoTechOledCareConfig care;
    if (motech_crt_preset(crt_mode, &lines) != MOTECH_OK ||
        motech_oled_care_preset(care_mode, &care) != MOTECH_OK) {
        return false;
    }
    if (motech_oled_care_create(inner, CRT_CHECK_RUNS + 1, CRT_CHECK_QUADS + 1, &chain->care) !=
            MOTECH_OK ||
        motech_oled_care_set_config(chain->care, &care) != MOTECH_OK) {
        return false;
    }
    int rc = motech_crt_create(motech_oled_care_api(chain->care), CRT_CHECK_RUNS, &chain->crt);
    return rc == MOTECH_OK && motech_crt_set_config(chain->crt, &lines) == MOTECH_OK;
}

/** Frees the chain from the outside in. */
static inline void crt_check_close(CrtCheckChain *chain) {
    motech_crt_destroy(chain->crt);
    motech_oled_care_destroy(chain->care);
}

/** Compares every size with one pair of modes and returns the number of shows that differ. */
static inline uint32_t crt_check_pair(const MoTechConformanceGpu devices[2], uint32_t crt_mode,
                                      uint32_t care_mode, uint32_t *pixels,
                                      MoTechConformanceLogFn log) {
    static const int32_t sizes[CRT_CHECK_SIZES][2] = {{GPU_LOAN_WIDTH * 5, GPU_LOAN_HEIGHT * 5},
                                                      {427, 243},
                                                      {101, 199},
                                                      {CRT_CHECK_WIDE, CRT_CHECK_HIGH}};
    CrtCheckChain chains[2] = {{nullptr, nullptr}, {nullptr, nullptr}};
    bool ready = crt_check_open(&chains[0], devices[0].api, crt_mode, care_mode) &&
                 crt_check_open(&chains[1], devices[1].api, crt_mode, care_mode);
    uint32_t failed = ready ? 0 : 1;
    for (size_t i = 0; ready && i < CRT_CHECK_SIZES; i++) {
        MoTechConformanceGpu stages[2] = {devices[0], devices[1]};
        for (size_t s = 0; s < 2; s++) {
            stages[s].api = motech_crt_api(chains[s].crt);
            failed += stages[s].set_output(stages[s].user, sizes[i][0], sizes[i][1]) != MOTECH_OK;
        }
        failed += gpu_loan_size(stages, pixels, sizes[i][0], sizes[i][1], log);
    }
    crt_check_close(&chains[0]);
    crt_check_close(&chains[1]);
    return failed;
}

/** Compares CRT alone, OLED Care alone and both, and returns the number of shows that differ. */
static inline uint32_t crt_check_filters(const MoTechConformanceGpu devices[2],
                                         MoTechConformanceLogFn log) {
    static const uint32_t pairs[CRT_CHECK_PAIRS][2] = {{MOTECH_CRT_ON, MOTECH_OLED_CARE_OFF},
                                                       {MOTECH_CRT_OFF, MOTECH_OLED_CARE_STRONG},
                                                       {MOTECH_CRT_ON, MOTECH_OLED_CARE_STRONG}};
    uint32_t *pixels =
        (uint32_t *)calloc((size_t)2 * CRT_CHECK_WIDE * CRT_CHECK_HIGH, sizeof(uint32_t));
    if (!pixels) {
        log(nullptr, "no memory for the filtered pictures");
        return 1;
    }
    uint32_t failed = 0;
    for (size_t i = 0; i < CRT_CHECK_PAIRS; i++) {
        failed += crt_check_pair(devices, pairs[i][0], pairs[i][1], pixels, log);
    }
    free(pixels);
    return failed;
}

#endif

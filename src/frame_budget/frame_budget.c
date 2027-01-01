#include "motech/frame_budget.h"

#include <inttypes.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "motech/text.h"

static_assert(MOTECH_FRAME_MEASURE_COUNT <= sizeof(uint32_t) * CHAR_BIT,
              "a report has a bit for every measure");

/** The names of the measures, each in the place of its number. */
static const char *const NAMES[MOTECH_FRAME_MEASURE_COUNT] = {
    [MOTECH_PROFILE_DRAWS] = "draws",
    [MOTECH_PROFILE_VERTICES] = "vertices",
    [MOTECH_PROFILE_INDICES] = "indices",
    [MOTECH_PROFILE_PASSES] = "passes",
    [MOTECH_PROFILE_CLEARS] = "clears",
    [MOTECH_PROFILE_COPIES] = "copies",
    [MOTECH_PROFILE_READBACKS] = "readbacks",
    [MOTECH_PROFILE_PIPELINE_CHANGES] = "pipeline changes",
    [MOTECH_PROFILE_PIPELINE_CREATES] = "pipeline creates",
    [MOTECH_PROFILE_TEXTURE_BINDS] = "texture binds",
    [MOTECH_PROFILE_TARGET_BINDS] = "target binds",
    [MOTECH_PROFILE_UNIFORM_BYTES] = "uniform bytes",
    [MOTECH_PROFILE_VERTEX_BYTES] = "vertex bytes",
    [MOTECH_PROFILE_TEXTURE_BYTES] = "texture bytes",
    [MOTECH_PROFILE_SHADER_CREATES] = "shader creates",
    [MOTECH_PROFILE_COLD_COMPILES] = "cold compiles",
    [MOTECH_PROFILE_WARM_COMPILES] = "warm compiles",
    [MOTECH_PROFILE_COLD_COMPILE_NS] = "cold compile ns",
    [MOTECH_PROFILE_WARM_COMPILE_NS] = "warm compile ns",
    [MOTECH_FRAME_WALL_NS] = "wall ns",
    [MOTECH_FRAME_CPU_NS] = "cpu ns"};

/** The open frame and the report. Any thread adds to the sums, and one thread owns the rest. */
struct MoTechFrameMeter {
    MoTechProfilerApi api;
    uint64_t (*wall_ns)(void);
    uint64_t (*cpu_ns)(void);
    _Atomic uint64_t sums[MOTECH_PROFILE_COUNTER_COUNT];
    uint64_t wall_began, cpu_began;
    bool playing;
    MoTechFrameReport report;
};

MoTechFrameCost motech_frame_budget_unlimited(void) {
    MoTechFrameCost budget;
    for (uint32_t i = 0; i < MOTECH_FRAME_MEASURE_COUNT; i++) {
        budget.of[i] = MOTECH_FRAME_NO_LIMIT;
    }
    return budget;
}

uint32_t motech_frame_budget_over(const MoTechFrameCost *budget, const MoTechFrameCost *cost) {
    uint32_t over = 0;
    for (uint32_t i = 0; i < MOTECH_FRAME_MEASURE_COUNT; i++) {
        over |= (uint32_t)(cost->of[i] > budget->of[i]) << i;
    }
    return over;
}

const char *motech_frame_measure_name(uint32_t measure) {
    return measure < MOTECH_FRAME_MEASURE_COUNT ? NAMES[measure] : "unknown";
}

/** Hears a zone, which no budget limits. */
static void on_zone([[maybe_unused]] void *self, [[maybe_unused]] const MoTechProfileSite *site) {
}

/** Hears an arena, which no budget limits. */
static void on_arena([[maybe_unused]] void *self, [[maybe_unused]] const MoTechProfileSite *site,
                     [[maybe_unused]] uint64_t used, [[maybe_unused]] uint64_t capacity) {
}

/** Hears the time of the GPU, which comes frames after the draws that it belongs to. */
static void on_gpu_time([[maybe_unused]] void *self, [[maybe_unused]] uint64_t ns) {
}

/** Hears a change of stacks, which moves no count to another frame. */
static void on_stack([[maybe_unused]] void *self, [[maybe_unused]] const void *stack) {
}

/** Gives the clock of the meter, which times a compile. */
static uint64_t on_now(void *self) {
    const MoTechFrameMeter *meter = (const MoTechFrameMeter *)self;
    return meter->wall_ns();
}

/** Hears that a thread hands something on, which no budget limits. */
static void on_send([[maybe_unused]] void *self, [[maybe_unused]] const void *key) {
}

/** Hears that a thread got something, which no budget limits. */
static void on_take([[maybe_unused]] void *self, [[maybe_unused]] const MoTechProfileSite *site,
                    [[maybe_unused]] const void *key) {
}

/** Hears the time of a pass, which comes frames after its draws as the time of the GPU does. */
static void on_gpu_pass([[maybe_unused]] void *self, [[maybe_unused]] const MoTechProfileSite *site,
                        [[maybe_unused]] uint64_t start_ns, [[maybe_unused]] uint64_t ns) {
}

/** Adds to the sum of a counter. */
static void on_count(void *self, uint32_t counter, uint64_t amount) {
    MoTechFrameMeter *meter = (MoTechFrameMeter *)self;
    if (counter < MOTECH_PROFILE_COUNTER_COUNT) {
        atomic_fetch_add_explicit(&meter->sums[counter], amount, memory_order_relaxed);
    }
}

/** Takes the cost since the last call and begins the next frame. */
static MoTechFrameCost take_frame(MoTechFrameMeter *meter) {
    MoTechFrameCost cost;
    for (uint32_t i = 0; i < MOTECH_PROFILE_COUNTER_COUNT; i++) {
        cost.of[i] = atomic_exchange_explicit(&meter->sums[i], 0, memory_order_relaxed);
    }
    const uint64_t wall = meter->wall_ns();
    const uint64_t cpu = meter->cpu_ns();
    cost.of[MOTECH_FRAME_WALL_NS] = wall - meter->wall_began;
    cost.of[MOTECH_FRAME_CPU_NS] = cpu - meter->cpu_began;
    meter->wall_began = wall;
    meter->cpu_began = cpu;
    return cost;
}

/** Judges the frame that ends here. */
static void on_frame_end(void *self) {
    MoTechFrameMeter *meter = (MoTechFrameMeter *)self;
    if (!meter->playing) {
        return;
    }
    MoTechFrameReport *report = &meter->report;
    const MoTechFrameCost cost = take_frame(meter);
    const uint32_t over = motech_frame_budget_over(&report->budget, &cost);
    for (uint32_t i = 0; i < MOTECH_FRAME_MEASURE_COUNT; i++) {
        report->peak.of[i] = cost.of[i] > report->peak.of[i] ? cost.of[i] : report->peak.of[i];
    }
    if (over != 0) {
        report->first_over = report->frames_over == 0 ? report->frames : report->first_over;
        report->frames_over++;
        report->over |= over;
    }
    report->frames++;
}

int motech_frame_meter_create(const MoTechFrameMeterConfig *config, MoTechFrameMeter **out) {
    if (!config || !out) {
        return MOTECH_ERR_INVALID;
    }
    const int rc = motech_table_check(&config->table,
                                      MOTECH_TABLE_BYTES_THROUGH(MoTechFrameMeterConfig, cpu_ns));
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!config->wall_ns || !config->cpu_ns) {
        return MOTECH_ERR_INVALID;
    }
    MoTechFrameMeter *meter = (MoTechFrameMeter *)calloc(1, sizeof(MoTechFrameMeter));
    if (!meter) {
        return MOTECH_ERR_NOMEM;
    }
    meter->api = (MoTechProfilerApi){.table = MOTECH_TABLE_HEADER(MoTechProfilerApi),
                                     .self = meter,
                                     .zone_begin = on_zone,
                                     .zone_end = on_zone,
                                     .count = on_count,
                                     .arena = on_arena,
                                     .gpu_time = on_gpu_time,
                                     .frame_end = on_frame_end,
                                     .stack = on_stack,
                                     .now = on_now,
                                     .send = on_send,
                                     .take = on_take,
                                     .gpu_pass = on_gpu_pass};
    meter->wall_ns = config->wall_ns;
    meter->cpu_ns = config->cpu_ns;
    meter->report.budget = config->budget;
    *out = meter;
    return MOTECH_OK;
}

void motech_frame_meter_destroy(MoTechFrameMeter *meter) {
    free(meter);
}

const MoTechProfilerApi *motech_frame_meter_api(const MoTechFrameMeter *meter) {
    return &meter->api;
}

void motech_frame_meter_play(MoTechFrameMeter *meter, bool playing) {
    if (playing) {
        (void)take_frame(meter);
    }
    meter->playing = playing;
}

int motech_frame_meter_result(const MoTechFrameMeter *meter, MoTechFrameReport *out) {
    if (!meter || !out) {
        return MOTECH_ERR_INVALID;
    }
    *out = meter->report;
    if (out->frames == 0) {
        return MOTECH_ERR_NOT_FOUND;
    }
    return out->frames_over == 0 ? MOTECH_OK : MOTECH_ERR_FULL;
}

/** Writes the measures that were over behind the text that is there. */
static int append_measures(const MoTechFrameReport *report, char *text, size_t cap) {
    int rc = MOTECH_OK;
    const char *gap = ": ";
    for (uint32_t i = 0; i < MOTECH_FRAME_MEASURE_COUNT && rc == MOTECH_OK; i++) {
        if ((report->over >> i & 1u) != 0) {
            const size_t used = strlen(text);
            rc = motech_text_format(text + used, cap - used, "%s%s %" PRIu64 " (limit %" PRIu64 ")",
                                    gap, NAMES[i], report->peak.of[i], report->budget.of[i]);
            gap = ", ";
        }
    }
    return rc;
}

int motech_frame_report_text(const MoTechFrameReport *report, char *text, size_t cap) {
    if (!report) {
        return MOTECH_ERR_INVALID;
    }
    if (report->frames_over == 0) {
        return motech_text_format(text, cap, "0 of %" PRIu64 " frames over the budget",
                                  report->frames);
    }
    const int rc = motech_text_format(
        text, cap, "%" PRIu64 " of %" PRIu64 " frames over the budget, first frame %" PRIu64,
        report->frames_over, report->frames, report->first_over);
    return rc == MOTECH_OK ? append_measures(report, text, cap) : rc;
}

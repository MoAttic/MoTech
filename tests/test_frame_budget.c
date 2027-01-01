#include "check.h"
#include "motech/frame_budget.h"

/*
 * The frame budgets on clocks that move only when the test says so, so every cost is exact. The
 * marks go straight to the table of the meter. A build with the seam also sends them through it.
 */

static uint64_t g_wall;
static uint64_t g_cpu;

static uint64_t test_wall(void) {
    return g_wall;
}

static uint64_t test_cpu(void) {
    return g_cpu;
}

static MoTechFrameMeterConfig config_of(MoTechFrameCost budget) {
    return (MoTechFrameMeterConfig){.table = MOTECH_TABLE_HEADER(MoTechFrameMeterConfig),
                                    .budget = budget,
                                    .wall_ns = test_wall,
                                    .cpu_ns = test_cpu};
}

static MoTechFrameMeter *meter_of(MoTechFrameCost budget) {
    const MoTechFrameMeterConfig config = config_of(budget);
    MoTechFrameMeter *meter = nullptr;
    CHECK_EQ(motech_frame_meter_create(&config, &meter), MOTECH_OK);
    if (!meter) {
        exit(1);
    }
    return meter;
}

/** Plays one frame that costs exactly this. */
static void play_frame(const MoTechFrameMeter *meter, const MoTechFrameCost *cost) {
    const MoTechProfilerApi *api = motech_frame_meter_api(meter);
    for (uint32_t i = 0; i < MOTECH_PROFILE_COUNTER_COUNT; i++) {
        api->count(api->self, i, cost->of[i]);
    }
    g_wall += cost->of[MOTECH_FRAME_WALL_NS];
    g_cpu += cost->of[MOTECH_FRAME_CPU_NS];
    api->frame_end(api->self);
}

static void test_refusals(void) {
    const MoTechFrameMeterConfig good = config_of(motech_frame_budget_unlimited());
    MoTechFrameMeterConfig bad = good;
    MoTechFrameMeter *meter = nullptr;
    MoTechFrameReport report;
    CHECK_EQ(motech_frame_meter_create(nullptr, &meter), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_frame_meter_create(&good, nullptr), MOTECH_ERR_INVALID);
    bad.table.abi_version = 0;
    CHECK_EQ(motech_frame_meter_create(&bad, &meter), MOTECH_ERR_VERSION);
    bad = good;
    bad.table.struct_size = (uint32_t)offsetof(MoTechFrameMeterConfig, cpu_ns);
    CHECK_EQ(motech_frame_meter_create(&bad, &meter), MOTECH_ERR_CONTRACT);
    bad = good;
    bad.wall_ns = nullptr;
    CHECK_EQ(motech_frame_meter_create(&bad, &meter), MOTECH_ERR_INVALID);
    bad = good;
    bad.cpu_ns = nullptr;
    CHECK_EQ(motech_frame_meter_create(&bad, &meter), MOTECH_ERR_INVALID);
    CHECK(meter == nullptr);
    CHECK_EQ(motech_frame_meter_result(nullptr, &report), MOTECH_ERR_INVALID);
    meter = meter_of(motech_frame_budget_unlimited());
    CHECK_EQ(motech_frame_meter_result(meter, nullptr), MOTECH_ERR_INVALID);
    motech_frame_meter_destroy(meter);
    motech_frame_meter_destroy(nullptr);
}

/* Each measure is held by its own limit: at the limit it passes, one above it fails alone. */
static void test_each_measure(void) {
    static const uint64_t LIMITS[] = {0, 1, 900, UINT64_MAX - 1};
    for (uint32_t measure = 0; measure < MOTECH_FRAME_MEASURE_COUNT; measure++) {
        for (size_t i = 0; i < sizeof LIMITS / sizeof LIMITS[0]; i++) {
            MoTechFrameCost budget = motech_frame_budget_unlimited();
            budget.of[measure] = LIMITS[i];
            MoTechFrameCost cost = {0};
            MoTechFrameReport report;
            MoTechFrameMeter *meter = meter_of(budget);
            motech_frame_meter_play(meter, true);
            cost.of[measure] = LIMITS[i];
            play_frame(meter, &cost);
            CHECK_EQ(motech_frame_meter_result(meter, &report), MOTECH_OK);
            CHECK_EQ(report.over, 0u);
            cost.of[measure] = LIMITS[i] + 1;
            play_frame(meter, &cost);
            CHECK_EQ(motech_frame_meter_result(meter, &report), MOTECH_ERR_FULL);
            CHECK_EQ(report.over, 1u << measure);
            CHECK_EQ(report.frames, 2u);
            CHECK_EQ(report.frames_over, 1u);
            CHECK_EQ(report.first_over, 1u);
            CHECK_EQ(report.peak.of[measure], LIMITS[i] + 1);
            motech_frame_meter_destroy(meter);
        }
    }
}

/* A budget without a limit takes the largest cost there is. */
static void test_unlimited_budget(void) {
    const MoTechFrameCost budget = motech_frame_budget_unlimited();
    CHECK_EQ(motech_frame_budget_over(&budget, &budget), 0u);
    const MoTechFrameCost none = {0};
    CHECK_EQ(motech_frame_budget_over(&none, &budget), (1u << MOTECH_FRAME_MEASURE_COUNT) - 1u);
}

/* A pipeline may be created while a level loads and never in play. */
static void test_loading(void) {
    MoTechFrameCost budget = motech_frame_budget_unlimited();
    budget.of[MOTECH_PROFILE_PIPELINE_CREATES] = 0;
    budget.of[MOTECH_FRAME_WALL_NS] = 1000;
    budget.of[MOTECH_FRAME_CPU_NS] = 800;
    const MoTechFrameCost loading = {.of = {[MOTECH_PROFILE_PIPELINE_CREATES] = 40,
                                            [MOTECH_FRAME_WALL_NS] = 90000,
                                            [MOTECH_FRAME_CPU_NS] = 70000}};
    const MoTechFrameCost playing = {.of = {[MOTECH_PROFILE_DRAWS] = 12,
                                            [MOTECH_FRAME_WALL_NS] = 1000,
                                            [MOTECH_FRAME_CPU_NS] = 800}};
    MoTechFrameReport report;
    MoTechFrameMeter *meter = meter_of(budget);
    const MoTechProfilerApi *api = motech_frame_meter_api(meter);
    play_frame(meter, &loading);
    CHECK_EQ(motech_frame_meter_result(meter, &report), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(report.frames, 0u);
    motech_frame_meter_play(meter, true);
    play_frame(meter, &playing);
    /* the open frame already holds the work of the next level, and leaving drops it */
    api->count(api->self, MOTECH_PROFILE_PIPELINE_CREATES, 7);
    motech_frame_meter_play(meter, false);
    play_frame(meter, &loading);
    motech_frame_meter_play(meter, true);
    play_frame(meter, &playing);
    CHECK_EQ(motech_frame_meter_result(meter, &report), MOTECH_OK);
    CHECK_EQ(report.frames, 2u);
    CHECK_EQ(report.peak.of[MOTECH_PROFILE_DRAWS], 12u);
    CHECK_EQ(report.peak.of[MOTECH_PROFILE_PIPELINE_CREATES], 0u);
    motech_frame_meter_destroy(meter);
}

/* The report keeps the first bad frame, every broken limit and the worst of each measure. */
static void test_report(void) {
    MoTechFrameCost budget = motech_frame_budget_unlimited();
    budget.of[MOTECH_PROFILE_DRAWS] = 900;
    budget.of[MOTECH_PROFILE_READBACKS] = 0;
    const MoTechFrameCost costs[] = {{.of = {[MOTECH_PROFILE_DRAWS] = 900}},
                                     {.of = {[MOTECH_PROFILE_DRAWS] = 901}},
                                     {.of = {[MOTECH_PROFILE_DRAWS] = 1200}},
                                     {.of = {[MOTECH_PROFILE_READBACKS] = 1}},
                                     {.of = {[MOTECH_PROFILE_DRAWS] = 3}}};
    char text[256];
    MoTechFrameReport report;
    MoTechFrameMeter *meter = meter_of(budget);
    motech_frame_meter_play(meter, true);
    play_frame(meter, &costs[0]);
    CHECK_EQ(motech_frame_meter_result(meter, &report), MOTECH_OK);
    CHECK_EQ(motech_frame_report_text(&report, text, sizeof text), MOTECH_OK);
    CHECK_STR(text, "0 of 1 frames over the budget");
    for (size_t i = 1; i < sizeof costs / sizeof costs[0]; i++) {
        play_frame(meter, &costs[i]);
    }
    CHECK_EQ(motech_frame_meter_result(meter, &report), MOTECH_ERR_FULL);
    CHECK_EQ(report.over, 1u << MOTECH_PROFILE_DRAWS | 1u << MOTECH_PROFILE_READBACKS);
    CHECK_EQ(motech_frame_report_text(&report, text, sizeof text), MOTECH_OK);
    static const char whole[] = "3 of 5 frames over the budget, first frame 1: "
                                "draws 1200 (limit 900), readbacks 1 (limit 0)";
    CHECK_STR(text, whole);
    CHECK_EQ(motech_frame_report_text(&report, text, sizeof whole), MOTECH_OK);
    /* no cut passes as a whole line, wherever it falls */
    for (size_t cap = 1; cap < sizeof whole; cap++) {
        CHECK_EQ(motech_frame_report_text(&report, text, cap), MOTECH_ERR_FULL);
    }
    CHECK_EQ(motech_frame_report_text(&report, text, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_frame_report_text(&report, nullptr, sizeof text), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_frame_report_text(nullptr, text, sizeof text), MOTECH_ERR_INVALID);
    motech_frame_meter_destroy(meter);
}

static void test_names(void) {
    for (uint32_t i = 0; i < MOTECH_FRAME_MEASURE_COUNT; i++) {
        const char *name = motech_frame_measure_name(i);
        CHECK(name != nullptr && name[0] != 0);
        for (uint32_t other = 0; other < i; other++) {
            CHECK(!test_same_text(name, motech_frame_measure_name(other)));
        }
    }
    CHECK_STR(motech_frame_measure_name(MOTECH_PROFILE_TEXTURE_BINDS), "texture binds");
    CHECK_STR(motech_frame_measure_name(MOTECH_FRAME_MEASURE_COUNT), "unknown");
    CHECK_STR(motech_frame_measure_name(UINT32_MAX), "unknown");
}

/* A mark that no budget limits changes nothing, and neither does a counter that does not exist. */
static void test_other_marks(void) {
    static const MoTechProfileSite site = {
        "Tick Run", "src/a.c", 1, MOTECH_PROFILE_TAG_GAME, MOTECH_PROFILE_WALL, 0};
    const MoTechFrameCost none = {0};
    MoTechFrameReport report;
    MoTechFrameMeter *meter = meter_of(none);
    const MoTechProfilerApi *api = motech_frame_meter_api(meter);
    motech_frame_meter_play(meter, true);
    api->zone_begin(api->self, &site);
    api->stack(api->self, &site);
    api->arena(api->self, &site, 10, 20);
    api->gpu_time(api->self, 5000);
    api->send(api->self, &site);
    api->take(api->self, &site, &site);
    api->gpu_pass(api->self, &site, 1, 5000);
    api->count(api->self, MOTECH_PROFILE_COUNTER_COUNT, 1);
    api->count(api->self, UINT32_MAX, 1);
    api->zone_end(api->self, &site);
    api->frame_end(api->self);
    CHECK_EQ(motech_frame_meter_result(meter, &report), MOTECH_OK);
    motech_frame_meter_destroy(meter);
}

#if MOTECH_PROFILE

/* The macros of the engine reach the meter through the seam. */
static void test_seam(void) {
    MoTechFrameCost budget = motech_frame_budget_unlimited();
    budget.of[MOTECH_PROFILE_PASSES] = 2;
    MoTechFrameReport report;
    MoTechFrameMeter *meter = meter_of(budget);
    CHECK_EQ(motech_profile_bind(motech_frame_meter_api(meter)), MOTECH_OK);
    motech_frame_meter_play(meter, true);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_PASSES, 2);
    MOTECH_PROFILE_FRAME_END();
    CHECK_EQ(motech_frame_meter_result(meter, &report), MOTECH_OK);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_PASSES, 2);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_PASSES, 1);
    MOTECH_PROFILE_FRAME_END();
    CHECK_EQ(motech_frame_meter_result(meter, &report), MOTECH_ERR_FULL);
    CHECK_EQ(report.over, 1u << MOTECH_PROFILE_PASSES);
    CHECK_EQ(motech_profile_unbind(motech_frame_meter_api(meter)), MOTECH_OK);
    motech_frame_meter_destroy(meter);
}

/** Compiles a pipeline for some time on the clock of the test. */
static void compile_for(uint64_t ns, uint32_t bits) {
    MOTECH_PROFILE_COMPILE_BEGIN(compile_zone, "Pipeline Compile", MOTECH_PROFILE_TAG_GPU);
    g_wall += ns;
    MOTECH_PROFILE_COMPILE_END(compile_zone, bits);
}

/* A budget lets a warm compile into play and holds a cold one by its count and by its time. */
static void test_compiles(void) {
    MoTechFrameCost budget = motech_frame_budget_unlimited();
    budget.of[MOTECH_PROFILE_COLD_COMPILES] = 0;
    budget.of[MOTECH_PROFILE_COLD_COMPILE_NS] = 1000;
    budget.of[MOTECH_PROFILE_WARM_COMPILE_NS] = 50;
    char text[256];
    MoTechFrameReport report;
    MoTechFrameMeter *meter = meter_of(budget);
    g_wall = 1; /* a clock at 0 would say that no profiler heard the start */
    CHECK_EQ(motech_profile_bind(motech_frame_meter_api(meter)), MOTECH_OK);
    compile_for(31000, MOTECH_PROFILE_PIPELINE); /* before play, as a loading screen does */
    motech_frame_meter_play(meter, true);
    compile_for(50, MOTECH_PROFILE_PIPELINE | MOTECH_PROFILE_WARM);
    MOTECH_PROFILE_FRAME_END();
    CHECK_EQ(motech_frame_meter_result(meter, &report), MOTECH_OK);
    CHECK_EQ(report.peak.of[MOTECH_PROFILE_WARM_COMPILES], 1u);
    CHECK_EQ(report.peak.of[MOTECH_PROFILE_WARM_COMPILE_NS], 50u);
    compile_for(31000, MOTECH_PROFILE_PIPELINE);
    MOTECH_PROFILE_FRAME_END();
    CHECK_EQ(motech_frame_meter_result(meter, &report), MOTECH_ERR_FULL);
    CHECK_EQ(motech_frame_report_text(&report, text, sizeof text), MOTECH_OK);
    CHECK_STR(text, "1 of 2 frames over the budget, first frame 1: cold compiles 1 (limit 0), "
                    "cold compile ns 31000 (limit 1000)");
    CHECK_EQ(motech_profile_unbind(motech_frame_meter_api(meter)), MOTECH_OK);
    motech_frame_meter_destroy(meter);
}

#endif

int main(void) {
    test_begin();
    test_refusals();
    test_each_measure();
    test_unlimited_budget();
    test_loading();
    test_report();
    test_names();
    test_other_marks();
#if MOTECH_PROFILE
    test_seam();
    test_compiles();
#endif
    return test_finish();
}

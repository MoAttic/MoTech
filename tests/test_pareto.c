/* The sums and the report lines of the Pareto report, over samples in memory. */
#include "check.h"
#include "pareto.h"

#define HEAD "version game 1.0\nhz 100\nticks_start 0 0\nticks_end 10 30\n"
#define SECOND(n, ms)                                                                              \
    "perf: t=1 pictures=" n " fps=1.0 ms_avg=" ms " ms_p99=4.00 ms_max=9.00 passes=50.0 "          \
    "batches=1.0 vertices=1 indices=1 rss_mib=90.0 peak_mib=100.5 majflt=0\n"

/* What a report line says, through a stream in memory. */
static void report(char *out, size_t size, const ParetoTarget *target, const ParetoWindow *window) {
    FILE *stream = fmemopen(out, size, "w");
    CHECK(stream != nullptr);
    if (stream == nullptr)
        return;
    CHECK(window != nullptr ? Pareto_Measured(stream, target, window)
                            : Pareto_Blocked(stream, target->name, target->guest, "say \"no\"\n"));
    CHECK(fclose(stream) == 0);
}

static void test_sums_weigh_by_pictures(void) {
    ParetoWindow window = {0};
    const char *samples = HEAD "gpu 20\ngpu 40\n" SECOND("100", "2.00") SECOND("300", "4.00");
    CHECK(Pareto_Sum(samples, 10, &window) == nullptr);
    CHECK_EQ(window.seconds, 2u);
    CHECK_EQ(window.pictures, 400u);
    CHECK_NEAR(window.frame_ms, 3.5, 1e-9);
    CHECK_NEAR(window.main_cpu_ms, 0.25, 1e-9);
    CHECK_NEAR(window.cpu_ms, 0.75, 1e-9);
    CHECK_NEAR(window.gpu_percent, 30, 1e-9);
    CHECK_NEAR(window.peak_mib, 100.5, 1e-9);
    CHECK_STR(window.version, "game 1.0");
}

static void test_missing_or_broken_samples_are_refused(void) {
    ParetoWindow window = {0};
    CHECK(Pareto_Sum(HEAD, 10, &window) != nullptr);
    CHECK(Pareto_Sum(SECOND("100", "2.00"), 10, &window) != nullptr);
    CHECK(Pareto_Sum(HEAD "perf: t=1 pictures=5\n", 10, &window) != nullptr);
    CHECK(Pareto_Sum(HEAD SECOND("100", "2.00") "noise\n", 10, &window) != nullptr);
    CHECK(Pareto_Sum(HEAD SECOND("100", "2.00"), 60, &window) != nullptr);
    CHECK(
        Pareto_Sum("version v\nhz 100\nticks_start 0 0\nticks_end 900 900\n" SECOND("100", "2.00"),
                   10, &window) != nullptr);
}

static void test_parts_add_up_to_the_gap(void) {
    ParetoWindow window = {0};
    CHECK(Pareto_Sum(HEAD SECOND("100", "4.00"), 10, &window) == nullptr);
    const ParetoTarget target = {.name = "a",
                                 .guest = "g",
                                 .width = 16,
                                 .height = 9,
                                 .fps = 500,
                                 .cpu_budget_ms = 1,
                                 .min_passes = 10};
    char line[2048] = {0};
    report(line, sizeof line, &target, &window);
    /* 4 ms against 2 ms: the frame thread is 1 ms of it and the rest 3 ms. */
    CHECK(strstr(line, "\"gap_ms\":2.0000") != nullptr);
    CHECK(strstr(line, "\"ms\":3.0000,\"over_ms\":1.5000,\"gap_share_pct\":75.0,"
                       "\"max_win_pct\":100.0") != nullptr);
    CHECK(strstr(line, "\"ms\":1.0000,\"over_ms\":0.5000,\"gap_share_pct\":25.0,"
                       "\"max_win_pct\":50.0") != nullptr);
    CHECK(strstr(line, "\"cpu_gap_ms\":2.0000") != nullptr);
    CHECK(strstr(line, "\"target_met\":false") != nullptr);
    CHECK(strstr(line, "\"gpu_busy_pct\":null") != nullptr);
}

static void test_a_met_target_has_no_gap(void) {
    ParetoWindow window = {0};
    CHECK(Pareto_Sum(HEAD SECOND("100", "4.00"), 10, &window) == nullptr);
    const ParetoTarget target = {
        .name = "a", .guest = "g", .width = 16, .height = 9, .fps = 60, .min_passes = 10};
    char line[2048] = {0};
    report(line, sizeof line, &target, &window);
    CHECK(strstr(line, "\"gap_ms\":0.0000,\"target_met\":true") != nullptr);
    CHECK(strstr(line, "\"cpu_budget_ms\":null,\"cpu_gap_ms\":null") != nullptr);
    CHECK(strstr(line, "\"over_ms\":0.0000,\"gap_share_pct\":0.0,\"max_win_pct\":0.0") != nullptr);
}

static void test_a_blocked_line_escapes_its_reason(void) {
    const ParetoTarget target = {.name = "a", .guest = "g"};
    char line[256] = {0};
    report(line, sizeof line, &target, nullptr);
    CHECK_STR(line, "{\"target\":\"a\",\"guest\":\"g\",\"status\":\"blocked\","
                    "\"reason\":\"say \\\"no\\\"\\u000a\"}\n");
}

int main(void) {
    test_begin();
    test_sums_weigh_by_pictures();
    test_missing_or_broken_samples_are_refused();
    test_parts_add_up_to_the_gap();
    test_a_met_target_has_no_gap();
    test_a_blocked_line_escapes_its_reason();
    return test_finish();
}

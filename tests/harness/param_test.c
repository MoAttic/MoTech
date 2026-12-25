#include "check.h"
#include "matrix.h"
#include "param.h"

enum { LOG_CAP = 8 };

/* What one sweep showed the test. */
typedef struct Seen {
    size_t checks;
    size_t fails;
    MoTechParamCase log[LOG_CAP];
    MoTechParamCase failed[LOG_CAP];
    int refuse_hz; /* the check fails every case at this rate */
} Seen;

static bool record(const MoTechParamCase *item, void *user) {
    Seen *seen = (Seen *)user;
    CHECK_EQ(item->index, seen->checks);
    if (seen->checks < LOG_CAP) {
        seen->log[seen->checks] = *item;
    }
    seen->checks++;
    return seen->refuse_hz == 0 || item->hz != seen->refuse_hz;
}

static void record_fail(const MoTechParamCase *item, void *user) {
    Seen *seen = (Seen *)user;
    if (seen->fails < LOG_CAP) {
        seen->failed[seen->fails] = *item;
    }
    seen->fails++;
}

static MoTechParamResult sweep(const MoTechParamTable *table, Seen *seen) {
    MoTechParamRun run = {.check = record, .fail = record_fail, .user = seen};
    return motech_param_run(table, &run);
}

static void check_case(const MoTechParamCase *item, int width, int height, int hz) {
    CHECK_EQ(item->width, width);
    CHECK_EQ(item->height, height);
    CHECK_EQ(item->hz, hz);
}

static void test_pairs_in_order(void) {
    const MoTechParamSize sizes[] = {{(int)WEIRD_MID_W, (int)WEIRD_MID_H},
                                     {(int)WEIRD_TALL_W, (int)WEIRD_TALL_H}};
    const int rates[] = {(int)WEIRD_HZ_LOW, (int)WEIRD_HZ_HIGH};
    MoTechParamTable table = {sizes, 2, rates, 2};
    Seen seen = {0};
    MoTechParamResult result = sweep(&table, &seen);
    CHECK(motech_param_ok(result));
    CHECK_EQ(result.cases, 4U);
    CHECK_EQ(seen.fails, 0U);
    check_case(&seen.log[0], 1337, 777, 37);
    check_case(&seen.log[1], 1337, 777, 984);
    check_case(&seen.log[2], 419, 1999, 37);
    check_case(&seen.log[3], 419, 1999, 984);
}

static void test_one_axis(void) {
    const MoTechParamSize sizes[] = {{(int)WEIRD_MAX_W, (int)WEIRD_MAX_H}};
    const int rates[] = {(int)WEIRD_HZ_HIGH};
    Seen by_size = {0};
    CHECK(motech_param_ok(sweep(&(MoTechParamTable){.sizes = sizes, .size_count = 1}, &by_size)));
    CHECK_EQ(by_size.checks, 1U);
    check_case(&by_size.log[0], 20000, 10984, 0);
    Seen by_rate = {0};
    CHECK(motech_param_ok(sweep(&(MoTechParamTable){.rates = rates, .rate_count = 1}, &by_rate)));
    CHECK_EQ(by_rate.checks, 1U);
    check_case(&by_rate.log[0], 0, 0, 984);
}

/* The whole shared matrix, turned into tables at run time. */
static void test_shared_matrix(void) {
    MoTechParamSize sizes[MATRIX_SIZE_COUNT];
    for (size_t i = 0; i < MATRIX_SIZE_COUNT; i++) {
        sizes[i] = (MoTechParamSize){MATRIX_SIZES[i].width, MATRIX_SIZES[i].height};
    }
    MoTechParamTable table = {sizes, MATRIX_SIZE_COUNT, MATRIX_RATES, MATRIX_RATE_COUNT};
    Seen seen = {0};
    MoTechParamResult result = sweep(&table, &seen);
    CHECK(motech_param_ok(result));
    CHECK_EQ(result.cases, MATRIX_SIZE_COUNT * MATRIX_RATE_COUNT);
    CHECK_EQ(seen.checks, result.cases);
}

/* True when a case carries the size and the rate that its index names. */
static bool pair_matches(const MoTechParamCase *item, void *user) {
    const MoTechParamTable *table = (const MoTechParamTable *)user;
    const size_t size = item->index / table->rate_count;
    return size < table->size_count && item->width == table->sizes[size].width &&
           item->height == table->sizes[size].height &&
           item->hz == table->rates[item->index % table->rate_count];
}

/* Every case of a sweep is its own pair, down to 1 Hz on 1 by 1. */
static void test_every_case_is_its_pair(void) {
    static const MoTechParamSize sizes[] = {{1, 1}, {1337, 777}, {419, 1999}, {1999, 419}};
    static const int rates[] = {1, 37, 984};
    MoTechParamTable table = {sizes, 4, rates, 3};
    const MoTechParamRun run = {.check = pair_matches, .fail = motech_param_print, .user = &table};
    MoTechParamResult result = motech_param_run(&table, &run);
    CHECK(motech_param_ok(result));
    CHECK_EQ(result.cases, 12U);
}

/* A result that ran nothing never passes, refused or not. */
static void test_empty_result(void) {
    CHECK(!motech_param_ok((MoTechParamResult){0}));
    CHECK(!motech_param_ok((MoTechParamResult){.cases = 1, .refused = true}));
    CHECK(!motech_param_ok((MoTechParamResult){.cases = 1, .failed = 1}));
}

static void test_failures_are_each_heard(void) {
    const MoTechParamSize sizes[] = {{(int)WEIRD_MID_W, (int)WEIRD_MID_H},
                                     {(int)WEIRD_TALL_W, (int)WEIRD_TALL_H}};
    const int rates[] = {(int)WEIRD_HZ_LOW, (int)WEIRD_HZ_HIGH};
    MoTechParamTable table = {sizes, 2, rates, 2};
    Seen seen = {.refuse_hz = (int)WEIRD_HZ_HIGH};
    MoTechParamResult result = sweep(&table, &seen);
    CHECK(!motech_param_ok(result));
    CHECK(!result.refused);
    CHECK_EQ(result.cases, 4U);
    CHECK_EQ(result.failed, 2U);
    CHECK_EQ(seen.fails, 2U);
    check_case(&seen.failed[0], 1337, 777, 984);
    check_case(&seen.failed[1], 419, 1999, 984);
}

static void check_refused(const MoTechParamTable *table) {
    Seen seen = {0};
    MoTechParamResult result = sweep(table, &seen);
    CHECK(result.refused);
    CHECK(!motech_param_ok(result));
    CHECK_EQ(result.cases, 0U);
    CHECK_EQ(result.failed, 0U);
    CHECK_EQ(seen.checks, 0U);
}

static void test_bad_tables_run_nothing(void) {
    const MoTechParamSize sizes[] = {{(int)WEIRD_MID_W, (int)WEIRD_MID_H}, {0, 1}};
    const MoTechParamSize flat[] = {{1, -1}};
    const int rates[] = {(int)WEIRD_HZ_LOW, 0};
    check_refused(nullptr);
    check_refused(&(MoTechParamTable){0});
    check_refused(&(MoTechParamTable){.sizes = sizes, .size_count = 2});
    check_refused(&(MoTechParamTable){.sizes = flat, .size_count = 1});
    check_refused(&(MoTechParamTable){.rates = rates, .rate_count = 2});
    check_refused(&(MoTechParamTable){.sizes = sizes});
    check_refused(&(MoTechParamTable){.size_count = 1, .rates = rates, .rate_count = 1});
    check_refused(&(MoTechParamTable){.rates = rates});
    check_refused(&(MoTechParamTable){.sizes = sizes, .size_count = 1, .rate_count = 1});
}

static void test_missing_functions(void) {
    const int rates[] = {(int)WEIRD_HZ_LOW};
    MoTechParamTable table = {.rates = rates, .rate_count = 1};
    Seen seen = {0};
    CHECK(motech_param_run(&table, nullptr).refused);
    CHECK(motech_param_run(&table, &(MoTechParamRun){.fail = record_fail, .user = &seen}).refused);
    CHECK(motech_param_run(&table, &(MoTechParamRun){.check = record, .user = &seen}).refused);
    CHECK_EQ(seen.checks, 0U);
}

/* The host seam arms a budget of a second or more, then the usual one again. */
static void test_long_budget_arms(void) {
    test_host_limit_cpu(20 * TEST_BUDGET_US);
    test_host_limit_cpu(TEST_BUDGET_US);
}

int main(void) {
    test_begin();
    test_long_budget_arms();
    test_pairs_in_order();
    test_one_axis();
    test_shared_matrix();
    test_every_case_is_its_pair();
    test_empty_result();
    test_failures_are_each_heard();
    test_bad_tables_run_nothing();
    test_missing_functions();
    return test_finish();
}

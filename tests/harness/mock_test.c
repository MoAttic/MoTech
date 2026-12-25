#include "check.h"
#include "mock.h"

enum { SCRIPT_CAP = 3 };

/* What the fail function of a test heard. */
typedef struct Heard {
    int faults;
    MoTechMockFault fault;
    const MoTechMockCall *expected;
    const MoTechMockCall *actual;
} Heard;

static void hear(const MoTechMockReport *report, void *user) {
    Heard *heard = (Heard *)user;
    heard->faults++;
    heard->fault = report->fault;
    heard->expected = report->expected;
    heard->actual = report->actual;
}

/* A mock with its storage and what it reported. */
typedef struct Rig {
    MoTechMock mock;
    MoTechMockCall script[SCRIPT_CAP];
    Heard heard;
} Rig;

static const MoTechMockCall OPEN = {.name = "open", .args = {7}, .arg_count = 1, .result = 3};
static const MoTechMockCall READ = {.name = "read", .args = {3, 16}, .arg_count = 2, .result = 16};

static void rig_start(Rig *rig) {
    *rig = (Rig){0};
    CHECK(motech_mock_init(&rig->mock, rig->script, SCRIPT_CAP, hear, &rig->heard));
    CHECK(motech_mock_expect(&rig->mock, &OPEN));
    CHECK(motech_mock_expect(&rig->mock, &READ));
}

/* One fault was heard, the answer stayed untouched and the mock refuses what would have matched. */
static void check_latched(Rig *rig, MoTechMockFault fault) {
    int64_t answer = -1;
    CHECK_EQ(rig->heard.faults, 1);
    CHECK_EQ(rig->heard.fault, fault);
    CHECK(!motech_mock_call(&rig->mock, &OPEN, &answer));
    CHECK(!motech_mock_expect(&rig->mock, &OPEN));
    CHECK(!motech_mock_verify(&rig->mock));
    CHECK_EQ(answer, -1);
    CHECK_EQ(rig->heard.faults, 1);
}

static void test_script_played(void) {
    Rig rig;
    rig_start(&rig);
    int64_t answer = 0;
    CHECK(motech_mock_call(&rig.mock, &OPEN, &answer));
    CHECK_EQ(answer, 3);
    CHECK(motech_mock_call(&rig.mock, &READ, nullptr));
    CHECK(motech_mock_verify(&rig.mock));
    CHECK_EQ(rig.heard.faults, 0);
}

static void test_wrong_order(void) {
    Rig rig;
    rig_start(&rig);
    int64_t answer = -1;
    CHECK(!motech_mock_call(&rig.mock, &READ, &answer));
    CHECK_EQ(answer, -1);
    CHECK_STR(rig.heard.expected->name, "open");
    CHECK_STR(rig.heard.actual->name, "read");
    check_latched(&rig, MOTECH_MOCK_WRONG_NAME);
}

static void test_wrong_arguments(void) {
    Rig rig;
    rig_start(&rig);
    MoTechMockCall other = OPEN;
    other.args[0] = 8;
    CHECK(!motech_mock_call(&rig.mock, &other, nullptr));
    CHECK(rig.heard.expected == &rig.script[0]);
    CHECK(rig.heard.actual == &other);
    check_latched(&rig, MOTECH_MOCK_WRONG_ARGS);
    rig_start(&rig);
    MoTechMockCall shorter = OPEN;
    shorter.arg_count = 0;
    CHECK(!motech_mock_call(&rig.mock, &shorter, nullptr));
    check_latched(&rig, MOTECH_MOCK_WRONG_ARGS);
}

static void test_call_after_the_end(void) {
    Rig rig;
    rig_start(&rig);
    CHECK(motech_mock_call(&rig.mock, &OPEN, nullptr));
    CHECK(motech_mock_call(&rig.mock, &READ, nullptr));
    CHECK(!motech_mock_call(&rig.mock, &READ, nullptr));
    CHECK(rig.heard.expected == nullptr);
    check_latched(&rig, MOTECH_MOCK_UNEXPECTED);
}

static void test_missing_call(void) {
    Rig rig;
    rig_start(&rig);
    CHECK(motech_mock_call(&rig.mock, &OPEN, nullptr));
    CHECK(!motech_mock_verify(&rig.mock));
    CHECK_STR(rig.heard.expected->name, "read");
    CHECK(rig.heard.actual == nullptr);
    check_latched(&rig, MOTECH_MOCK_MISSING);
}

static void test_bad_calls(void) {
    Rig rig;
    rig_start(&rig);
    CHECK(motech_mock_expect(&rig.mock, &READ));
    CHECK(!motech_mock_expect(&rig.mock, &READ));
    check_latched(&rig, MOTECH_MOCK_SCRIPT_FULL);
    rig_start(&rig);
    MoTechMockCall wide = OPEN;
    wide.arg_count = MOTECH_MOCK_ARGS + 1;
    CHECK(!motech_mock_expect(&rig.mock, &wide));
    check_latched(&rig, MOTECH_MOCK_BAD_CALL);
    rig_start(&rig);
    CHECK(!motech_mock_call(&rig.mock, &(MoTechMockCall){0}, nullptr));
    check_latched(&rig, MOTECH_MOCK_BAD_CALL);
}

/* A missing call is a fault, and only the arguments that a call records are compared. */
static void test_null_and_unused(void) {
    Rig rig;
    rig_start(&rig);
    CHECK(!motech_mock_call(&rig.mock, nullptr, nullptr));
    check_latched(&rig, MOTECH_MOCK_BAD_CALL);
    rig_start(&rig);
    CHECK(!motech_mock_expect(&rig.mock, nullptr));
    check_latched(&rig, MOTECH_MOCK_BAD_CALL);
    rig_start(&rig);
    MoTechMockCall noisy = OPEN;
    noisy.args[1] = 41;
    noisy.result = 99;
    int64_t answer = 0;
    CHECK(motech_mock_call(&rig.mock, &noisy, &answer));
    CHECK_EQ(answer, 3);
}

static void test_init_refuses(void) {
    MoTechMock mock = {0};
    MoTechMockCall script[1];
    CHECK(!motech_mock_init(nullptr, script, 1, hear, nullptr));
    CHECK(!motech_mock_init(&mock, nullptr, 1, hear, nullptr));
    CHECK(!motech_mock_init(&mock, script, 0, hear, nullptr));
    CHECK(!motech_mock_init(&mock, script, 1, nullptr, nullptr));
    CHECK(mock.script == nullptr);
}

/* A missing mock and one that no init set up refuse every call and never pass a test. */
static void test_unset_mock_refuses(void) {
    MoTechMock zeroed = {0};
    MoTechMock *const mocks[] = {nullptr, &zeroed};
    for (size_t i = 0; i < sizeof(mocks) / sizeof(mocks[0]); i++) {
        int64_t answer = -1;
        CHECK(!motech_mock_expect(mocks[i], &OPEN));
        CHECK(!motech_mock_call(mocks[i], &OPEN, &answer));
        CHECK(!motech_mock_verify(mocks[i]));
        CHECK_EQ(answer, -1);
    }
}

int main(void) {
    test_begin();
    test_script_played();
    test_wrong_order();
    test_wrong_arguments();
    test_call_after_the_end();
    test_missing_call();
    test_bad_calls();
    test_null_and_unused();
    test_init_refuses();
    test_unset_mock_refuses();
    return test_finish();
}

#include "mock.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* One word for each fault, in the order of the enum. */
static const char *const FAULT_NAMES[] = {"unexpected call", "wrong function", "wrong arguments",
                                          "missing call",    "script full",    "bad call"};

/* Latches the mock and tells the fail function, once. */
static void fault(MoTechMock *mock, MoTechMockFault kind, const MoTechMockCall *expected,
                  const MoTechMockCall *actual) {
    mock->faulted = true;
    MoTechMockReport report = {.fault = kind, .expected = expected, .actual = actual};
    mock->fail(&report, mock->user);
}

/* False for a missing mock and for a zeroed one that no init has set up. */
static bool ready(const MoTechMock *mock) {
    return mock != nullptr && mock->fail != nullptr;
}

static bool well_formed(const MoTechMockCall *call) {
    return call != nullptr && call->name != nullptr && call->arg_count <= MOTECH_MOCK_ARGS;
}

static bool same_args(const MoTechMockCall *a, const MoTechMockCall *b) {
    if (a->arg_count != b->arg_count) {
        return false;
    }
    for (size_t i = 0; i < a->arg_count; i++) {
        if (a->args[i] != b->args[i]) {
            return false;
        }
    }
    return true;
}

bool motech_mock_init(MoTechMock *mock, MoTechMockCall *script, size_t capacity,
                      MoTechMockFail fail, void *user) {
    if (mock == nullptr || script == nullptr || capacity == 0 || fail == nullptr) {
        return false;
    }
    *mock = (MoTechMock){
        .script = script, .capacity = capacity, .fail = fail, .user = user, .faulted = false};
    return true;
}

bool motech_mock_expect(MoTechMock *mock, const MoTechMockCall *expected) {
    if (!ready(mock) || mock->faulted) {
        return false;
    }
    if (!well_formed(expected)) {
        fault(mock, MOTECH_MOCK_BAD_CALL, expected, nullptr);
        return false;
    }
    if (mock->count == mock->capacity) {
        fault(mock, MOTECH_MOCK_SCRIPT_FULL, expected, nullptr);
        return false;
    }
    mock->script[mock->count++] = *expected;
    return true;
}

bool motech_mock_call(MoTechMock *mock, const MoTechMockCall *actual, int64_t *result) {
    if (!ready(mock) || mock->faulted) {
        return false;
    }
    if (!well_formed(actual)) {
        fault(mock, MOTECH_MOCK_BAD_CALL, nullptr, actual);
        return false;
    }
    if (mock->next == mock->count) {
        fault(mock, MOTECH_MOCK_UNEXPECTED, nullptr, actual);
        return false;
    }
    const MoTechMockCall *expected = &mock->script[mock->next];
    if (strcmp(expected->name, actual->name) != 0) {
        fault(mock, MOTECH_MOCK_WRONG_NAME, expected, actual);
        return false;
    }
    if (!same_args(expected, actual)) {
        fault(mock, MOTECH_MOCK_WRONG_ARGS, expected, actual);
        return false;
    }
    mock->next++;
    if (result != nullptr) {
        *result = expected->result;
    }
    return true;
}

bool motech_mock_verify(MoTechMock *mock) {
    if (!ready(mock)) {
        return false;
    }
    if (!mock->faulted && mock->next < mock->count) {
        fault(mock, MOTECH_MOCK_MISSING, &mock->script[mock->next], nullptr);
    }
    return !mock->faulted;
}

/* Prints one call of a report as name(arguments), when there is one. */
static void print_call(const char *label, const MoTechMockCall *call) {
    if (call == nullptr) {
        return;
    }
    (void)fprintf(stderr, "  %s %s(", label, call->name != nullptr ? call->name : "?");
    for (size_t i = 0; i < call->arg_count && i < MOTECH_MOCK_ARGS; i++) {
        (void)fprintf(stderr, "%s%" PRId64, i > 0 ? ", " : "", call->args[i]);
    }
    (void)fputs(")\n", stderr);
}

void motech_mock_abort(const MoTechMockReport *report, void *) {
    (void)fprintf(stderr, "mock: %s\n", FAULT_NAMES[report->fault]);
    print_call("expected", report->expected);
    print_call("got", report->actual);
    abort();
}

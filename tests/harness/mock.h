#ifndef MOTECH_TEST_MOCK_H
#define MOTECH_TEST_MOCK_H

#include <stddef.h>
#include <stdint.h>

/*
 * A strict scripted mock. A test lists the calls it expects, in order, and each fake function of a
 * seam hands the call it got to motech_mock_call. The first call that differs from the script is a
 * fault: the fail function hears it, and the mock refuses everything after it. The script lives in
 * storage of the caller, so nothing is allocated. A project that fetches MoTech links the
 * motech_testing target to use it.
 */

/* The most arguments one call records. */
constexpr size_t MOTECH_MOCK_ARGS = 4;

/*
 * One call: its name, its arguments and, in the script, what it answers. The name is borrowed and
 * MUST outlive the mock. A pointer argument is recorded as its uintptr_t value.
 */
typedef struct MoTechMockCall {
    const char *name;
    int64_t args[MOTECH_MOCK_ARGS];
    size_t arg_count;
    int64_t result; /* read from the script, ignored on the call that happens */
} MoTechMockCall;

/* What went wrong. */
typedef enum MoTechMockFault {
    MOTECH_MOCK_UNEXPECTED,  /* a call after the script ran out */
    MOTECH_MOCK_WRONG_NAME,  /* another function than the next one of the script */
    MOTECH_MOCK_WRONG_ARGS,  /* the right function with other arguments */
    MOTECH_MOCK_MISSING,     /* verify found a call of the script that never happened */
    MOTECH_MOCK_SCRIPT_FULL, /* more expectations than the storage holds */
    MOTECH_MOCK_BAD_CALL     /* no name, or more arguments than a call records */
} MoTechMockFault;

/* One fault with the calls it concerns. Either call is null when there is none. */
typedef struct MoTechMockReport {
    MoTechMockFault fault;
    const MoTechMockCall *expected;
    const MoTechMockCall *actual;
} MoTechMockReport;

/* Hears the one fault of a mock. It may end the program. */
typedef void (*MoTechMockFail)(const MoTechMockReport *report, void *user);

/* The state of one mock. Set it up with motech_mock_init and change no member. */
typedef struct MoTechMock {
    MoTechMockCall *script;
    size_t capacity;
    size_t count;
    size_t next;
    MoTechMockFail fail;
    void *user;
    bool faulted;
} MoTechMock;

/*
 * Starts an empty script of `capacity` calls in `script`. Returns false, leaving the mock as it
 * was, when the mock, the storage or the fail function is missing or the capacity is zero.
 */
[[nodiscard]] bool motech_mock_init(MoTechMock *mock, MoTechMockCall *script, size_t capacity,
                                    MoTechMockFail fail, void *user);

/* Appends one expected call. Returns false on a fault. */
bool motech_mock_expect(MoTechMock *mock, const MoTechMockCall *expected);

/*
 * Matches the call that happened against the next one of the script. On a match it consumes it,
 * writes the scripted answer to `result` and returns true. Otherwise `result` keeps its value. A
 * null `result` is for a function that returns nothing.
 */
[[nodiscard]] bool motech_mock_call(MoTechMock *mock, const MoTechMockCall *actual,
                                    int64_t *result);

/* True when no fault happened and every call of the script did. Call it at the end of a test. */
[[nodiscard]] bool motech_mock_verify(MoTechMock *mock);

/* A fail function that prints the fault to standard error and aborts. It ignores the user. */
void motech_mock_abort(const MoTechMockReport *report, void *user);

#endif

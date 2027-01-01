#include "test_host.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* The system counts CPU time in steps of 100 nanoseconds. */
constexpr int64_t STEPS_PER_US = 10;
constexpr unsigned WORD_BITS = 32;
constexpr size_t LINK_CAP = 512;

static uint64_t steps_of(FILETIME time) {
    return ((uint64_t)time.dwHighDateTime << WORD_BITS) | time.dwLowDateTime;
}

int64_t test_host_cpu_us(void) {
    FILETIME created;
    FILETIME ended;
    FILETIME kernel;
    FILETIME user;
    if (GetProcessTimes(GetCurrentProcess(), &created, &ended, &kernel, &user) == 0) {
        return 0;
    }
    return (int64_t)((steps_of(kernel) + steps_of(user)) / (uint64_t)STEPS_PER_US);
}

/* A job object ends its process at a limit of user time, which is the timer signal of Windows. */
void test_host_limit_cpu(int64_t microseconds) {
    static HANDLE job = nullptr;
    if (job == nullptr) {
        job = CreateJobObjectW(nullptr, nullptr);
        if (job == nullptr || AssignProcessToJobObject(job, GetCurrentProcess()) == 0) {
            (void)fprintf(stderr, "cannot put the test into a job\n");
            exit(1);
        }
    }
    JOBOBJECT_BASIC_LIMIT_INFORMATION limit;
    memset(&limit, 0, sizeof(limit));
    if (microseconds > 0) {
        limit.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_TIME;
        limit.PerProcessUserTimeLimit.QuadPart = microseconds * STEPS_PER_US;
    }
    if (SetInformationJobObject(job, JobObjectBasicLimitInformation, &limit, sizeof(limit)) == 0) {
        (void)fprintf(stderr, "cannot limit the CPU time of the test\n");
        exit(1);
    }
}

bool test_host_scratch_dir(char *name, size_t cap) {
    int n = snprintf(name, cap, "motech_test_%lu_%llu", GetCurrentProcessId(), GetTickCount64());
    return n > 0 && (size_t)n < cap && CreateDirectoryA(name, nullptr) != 0;
}

bool test_host_symlink(const char *target, const char *path, bool folder) {
    /* a link keeps its target as written, and Windows resolves only backslashes in it */
    char native[LINK_CAP];
    int n = snprintf(native, sizeof(native), "%s", target);
    if (n < 0 || (size_t)n >= sizeof(native)) {
        return false;
    }
    for (char *slash = strchr(native, '/'); slash != nullptr; slash = strchr(slash, '/')) {
        *slash = '\\';
    }
    /* the second flag allows the call without administrator rights in developer mode */
    DWORD flags = SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
    flags |= folder ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0;
    if (CreateSymbolicLinkA(path, native, flags) == 0) {
        (void)fprintf(stderr, "no symbolic link at %s, system error %lu\n", path, GetLastError());
        return false;
    }
    return true;
}

/* A private file has the two entries of its own list and takes none from its folder. */
bool test_host_private(const char *path) {
    alignas(ACL) unsigned char bytes[1024];
    DWORD size = 0;
    ACL *list = nullptr;
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    if (GetFileSecurityA(path, DACL_SECURITY_INFORMATION, bytes, sizeof(bytes), &size) == 0 ||
        GetSecurityDescriptorDacl(bytes, &present, &list, &defaulted) == 0 ||
        GetSecurityDescriptorControl(bytes, &control, &revision) == 0) {
        return false;
    }
    return present && list != nullptr && list->AceCount == 2 && (control & SE_DACL_PROTECTED) != 0;
}

void *test_host_hold(const char *path) {
    return fopen(path, "rb");
}

bool test_host_held(void *file, const char *text) {
    FILE *f = file;
    bool same = true;
    for (const char *c = text; *c != '\0'; c++) {
        same = same && fgetc(f) == (unsigned char)*c;
    }
    return fclose(f) == 0 && same;
}

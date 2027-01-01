#ifndef MOTECH_TEST_HOST_H
#define MOTECH_TEST_HOST_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"

/*
 * What a test needs from the machine and ISO C does not give. CMake builds host_posix.c or
 * host_win32.c for it, so no test names a platform.
 */

/* Formats into a test buffer and ends the run when the text fails or does not fit. */
[[gnu::format(MOTECH_PRINTF_RULES, 3, 4)]] void test_format(char *dst, size_t cap, const char *fmt,
                                                            ...);

/* The CPU time this process has used, in microseconds. */
int64_t test_host_cpu_us(void);

/* Ends the process with an error once it has used this much CPU time. 0 takes the limit away. */
void test_host_limit_cpu(int64_t microseconds);

/* Creates a fresh folder below the current one and writes its name. False when it fails. */
bool test_host_scratch_dir(char *name, size_t cap);

/* Creates a symbolic link at `path`. `folder` tells whether the target is a folder. */
bool test_host_symlink(const char *target, const char *path, bool folder);

/* Tells whether the owner of a file and the system alone can open it. */
bool test_host_private(const char *path);

/* Opens a file as a game does that reads from it for long. Null when it fails. */
void *test_host_hold(const char *path);

/* Closes such a file and tells whether its first bytes were still the text. */
bool test_host_held(void *file, const char *text);

#endif

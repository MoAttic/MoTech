#ifndef MOTECH_TEST_FORTIFIED_MEMCHR_H
#define MOTECH_TEST_FORTIFIED_MEMCHR_H

#include <stddef.h>

/*
 * The memchr check of Android's fortified C library, for a test on Linux. It stops the program when
 * the count passes the end of a bounded object, even when the byte stands earlier. glibc and ASan
 * both let that pass. The link of the test sends every memchr to test_fortified_memchr.
 */

/* Bounds an object until test_unbound. A test may bound two at a time. */
void test_bound(const void *object, size_t size);

/* Forgets every bounded object. */
void test_unbound(void);

/* Gives what memchr gives. */
void *test_fortified_memchr(const void *s, int c, size_t n);

#endif

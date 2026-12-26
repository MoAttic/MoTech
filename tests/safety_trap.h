#ifndef MOTECH_TEST_SAFETY_TRAP_H
#define MOTECH_TEST_SAFETY_TRAP_H

#include <stddef.h>

/* The number of elements of every array in safety_trap.c. */
constexpr size_t TRAP_ROOM = 4;

/*
 * The index to read: the last element, or the place behind it. It lives in a file of its own, so
 * neither the compiler nor the analyzer knows the index where the arrays are read.
 */
size_t trap_index(bool past);

#endif

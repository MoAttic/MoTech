#ifndef MOTECH_PROFILER_HEAP_WRAP_H
#define MOTECH_PROFILER_HEAP_WRAP_H

#include <stddef.h>

/*
 * The names that the linker makes under --wrap. Android has aligned_alloc since
 * API 28, and no program for an older one can call it.
 */
#if defined(__ANDROID__) && __ANDROID_API__ < 28
#define MP_ALIGNED_ALLOC 0
#else
#define MP_ALIGNED_ALLOC 1
#endif

/* What it leaves of the C library. */
void *__real_malloc(size_t bytes);
void *__real_calloc(size_t count, size_t bytes);
void *__real_realloc(void *block, size_t bytes);
#if MP_ALIGNED_ALLOC
void *__real_aligned_alloc(size_t alignment, size_t bytes);
#endif
int __real_posix_memalign(void **out, size_t alignment, size_t bytes);
void __real_free(void *block);

/* What it sends every call of the program to. */
void *__wrap_malloc(size_t bytes);
void *__wrap_calloc(size_t count, size_t bytes);
void *__wrap_realloc(void *block, size_t bytes);
#if MP_ALIGNED_ALLOC
void *__wrap_aligned_alloc(size_t alignment, size_t bytes);
#endif
int __wrap_posix_memalign(void **out, size_t alignment, size_t bytes);
void __wrap_free(void *block);
void *__wrap_reallocarray(void *block, size_t count, size_t bytes);

#endif

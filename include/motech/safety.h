#ifndef MOTECH_SAFETY_H
#define MOTECH_SAFETY_H

/**
 * @module The safety marks: counted arrays, null, borrowed pointers and locks. A mark states a fact
 * that the checks of the lint profile hold code to. The profile sets MOTECH_SAFETY for the
 * compilers it was tested with, and MOTECH_SAFETY_LATE where a mark in C can name another field of
 * its struct. Everywhere else a mark is empty, so no mark changes an ABI. This is the one file that
 * MAY hold compiler attributes.
 */

#if defined(MOTECH_SAFETY) && MOTECH_SAFETY != 1
#error "MOTECH_SAFETY is not 1. motech_lint_profile sets it, so set no value by hand."
#endif
#if defined(MOTECH_SAFETY_LATE) && !defined(MOTECH_SAFETY)
#error "MOTECH_SAFETY_LATE needs MOTECH_SAFETY. motech_lint_profile sets both."
#endif

/*
 * The format rules of printf in ISO C, for the format attribute of a function that takes one. The
 * plain name means the rules of Microsoft under MinGW. The Clang of the Android NDK knows only it.
 */
#if defined(__clang__) && __clang_major__ < 23
#define MOTECH_PRINTF_RULES printf
#else
#define MOTECH_PRINTF_RULES gnu_printf
#endif

/*
 * Counted arrays. The mark follows the name of a pointer field and names a field of the same
 * struct.
 *
 *   MOTECH_COUNTED_BY(n)           n elements are behind the pointer
 *   MOTECH_COUNTED_BY_OR_NULL(n)   the same, or the pointer is null whatever n holds
 *   MOTECH_SIZED_BY(n)             n bytes are behind the pointer, for a pointer to void
 *   MOTECH_SIZED_BY_OR_NULL(n)     the same, or the pointer is null whatever n holds
 *
 * An index outside the count stops the program. C++ and the Clang of the Android NDK have no such
 * marks, so they are empty there.
 */
#if defined(MOTECH_SAFETY_LATE) && !defined(__cplusplus)
#define MOTECH_COUNTED_BY(n) __attribute__((counted_by(n)))
#define MOTECH_COUNTED_BY_OR_NULL(n) __attribute__((counted_by_or_null(n)))
#define MOTECH_SIZED_BY(n) __attribute__((sized_by(n)))
#define MOTECH_SIZED_BY_OR_NULL(n) __attribute__((sized_by_or_null(n)))
#else
#define MOTECH_COUNTED_BY(n)
#define MOTECH_COUNTED_BY_OR_NULL(n)
#define MOTECH_SIZED_BY(n)
#define MOTECH_SIZED_BY_OR_NULL(n)
#endif

#if defined(MOTECH_SAFETY)

/*
 * Null. The mark wraps a whole pointer type, such as MOTECH_NULLABLE(const char *) name.
 *
 *   MOTECH_NULLABLE(type)   may be null, so test it before it goes to a MOTECH_NONNULL parameter
 *   MOTECH_NONNULL(type)    is never null, and the callee does not test it
 *
 * A pointer without a mark makes no claim. A function that refuses null with a status has none.
 */
#define MOTECH_NULLABLE(type) type _Nullable
#define MOTECH_NONNULL(type) type _Nonnull

/*
 * Borrowed pointers. The mark follows the name of a parameter. The result of the function points
 * into that argument, so it must not outlive it.
 */
#define MOTECH_BORROWED __attribute__((lifetimebound))

/*
 * Locks. No lock of the C library carries a mark, so a lock is a struct of its own.
 *
 *   MOTECH_LOCK_TYPE              after the word struct: values of the type are locks
 *   MOTECH_GUARDED_BY(l)          after a field: read and write it only while l is held
 *   MOTECH_POINTS_GUARDED_BY(l)   the same for what a pointer field points at
 *   MOTECH_TAKES_LOCK(...)        after a prototype: takes the lock and returns with it held
 *   MOTECH_TRIES_LOCK(...)        the same when it returns the first argument, such as true
 *   MOTECH_DROPS_LOCK(...)        releases the lock
 *   MOTECH_NEEDS_LOCK(...)        the caller already holds the lock
 *   MOTECH_WITHOUT_LOCK(...)      the caller does not hold the lock
 *
 * The two marks on fields are empty for C under the Clang of the Android NDK.
 */
#if defined(MOTECH_SAFETY_LATE) || defined(__cplusplus)
#define MOTECH_GUARDED_BY(l) __attribute__((guarded_by(l)))
#define MOTECH_POINTS_GUARDED_BY(l) __attribute__((pt_guarded_by(l)))
#else
#define MOTECH_GUARDED_BY(l)
#define MOTECH_POINTS_GUARDED_BY(l)
#endif
#define MOTECH_LOCK_TYPE __attribute__((capability("mutex")))
#define MOTECH_TAKES_LOCK(...) __attribute__((acquire_capability(__VA_ARGS__)))
#define MOTECH_TRIES_LOCK(...) __attribute__((try_acquire_capability(__VA_ARGS__)))
#define MOTECH_DROPS_LOCK(...) __attribute__((release_capability(__VA_ARGS__)))
#define MOTECH_NEEDS_LOCK(...) __attribute__((requires_capability(__VA_ARGS__)))
#define MOTECH_WITHOUT_LOCK(...) __attribute__((locks_excluded(__VA_ARGS__)))

#else

#define MOTECH_NULLABLE(type) type
#define MOTECH_NONNULL(type) type
#define MOTECH_BORROWED
#define MOTECH_LOCK_TYPE
#define MOTECH_GUARDED_BY(l)
#define MOTECH_POINTS_GUARDED_BY(l)
#define MOTECH_TAKES_LOCK(...)
#define MOTECH_TRIES_LOCK(...)
#define MOTECH_DROPS_LOCK(...)
#define MOTECH_NEEDS_LOCK(...)
#define MOTECH_WITHOUT_LOCK(...)

#endif

#endif

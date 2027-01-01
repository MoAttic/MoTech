#include "internal.h"

#include <string.h>

/*
 * The function times. The compiler calls these two at the start and the end of every function of a
 * target that motech_profiler_time names. GCC and every Clang do it, the one of the Android NDK
 * too. The address of a function is its identity, and its name is looked up after the run.
 */

/* Protected, so the calls of this program or library reach these and never the empty ones of libc,
 * while a library beside it reaches them too. */
[[gnu::visibility("protected")]] void __cyg_profile_func_enter(void *function, void *caller);
[[gnu::visibility("protected")]] void __cyg_profile_func_exit(void *function, void *caller);

/** The frame that a frame names as the one around it. Every supported processor keeps it first. */
static const void *outer_frame(const void *frame) {
    const void *outer = nullptr;
    memcpy(&outer, frame, sizeof outer);
    return outer;
}

/** Takes the start of a timed function from the compiler. */
void __cyg_profile_func_enter(void *function, void *caller) {
    /* a timed function keeps its frame pointer, so the one of this hook leads to it */
    const void *frame = outer_frame(__builtin_frame_address(0));
    mp_function_begin(function, (MpPlace){.frame = (uintptr_t)frame,
                                          .outer_frame = (uintptr_t)outer_frame(frame),
                                          .caller = caller});
}

/** Takes the end of a timed function from the compiler. */
void __cyg_profile_func_exit(void *function, [[maybe_unused]] void *caller) {
    mp_function_end(function);
}

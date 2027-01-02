#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "heap_wrap.h"
#include "internal.h"
#include "locks_wrap.h"
#include "motech_profiler_gl.h"

/*
 * A game without the profiler seam that still links the plugin and uses every mark. It names one
 * symbol of each unit of the plugin and of the seam. A weak name pulls no unit out of a library, so
 * it is null unless something else brought its unit into the program.
 *
 * The marks must also cost nothing, so a function with every mark and the same one without any are
 * compared byte for byte.
 */

static_assert(MOTECH_PROFILE == 0, "this program stands for a release");

/* Their headers declare them only in a build with the seam. */
int motech_profile_bind(const MoTechProfilerApi *api);
int motech_profiler_start(const char *folder);
int motech_gl_passes_create(const void *config, void **out);

#pragma weak motech_profiler_create
#pragma weak mp_writer_start
#pragma weak mp_write_metrics
#pragma weak mp_calls_start
#pragma weak mp_write_report
#pragma weak mp_function_name
#pragma weak motech_profiler_start
#pragma weak __wrap_malloc
#pragma weak mp_locks_start
#pragma weak __wrap_pthread_mutex_lock
#pragma weak motech_profile_bind
#pragma weak motech_gl_passes_create

/** What a mark could name. No build reads it. */
[[maybe_unused]] static int g_kept;

/** Counts a unit that is in the program and names it. */
static int held(bool present, const char *unit) {
    if (present) {
        (void)fprintf(stderr, "a release holds %s\n", unit);
    }
    return present;
}

/** Works as a game does, with a mark of each kind, and gives back what it was given. */
static int play(int value) {
    MOTECH_PROFILE_BEGIN(zone, "Release Zone", MOTECH_PROFILE_TAG_GAME, MOTECH_PROFILE_CPU);
    int *volatile block = (int *)malloc(sizeof *block); /* a call that no optimizer removes */
    if (!block) {
        exit(1);
    }
    *block = value;
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, 1);
    MOTECH_PROFILE_COMPILE_BEGIN(compile, "Release Compile", MOTECH_PROFILE_TAG_GPU);
    MOTECH_PROFILE_COMPILE_END(compile, MOTECH_PROFILE_PIPELINE);
    MOTECH_PROFILE_SEND(block);
    MOTECH_PROFILE_TAKE("Release Take", MOTECH_PROFILE_TAG_GAME, block);
    MOTECH_PROFILE_ARENA("Release Arena", MOTECH_PROFILE_TAG_GAME, 1, 2);
    MOTECH_PROFILE_GPU_TIME(1);
    MOTECH_GL_PASS_BEGIN(nullptr, pass, "Release Pass");
    MOTECH_GL_PASS_END(nullptr);
    MOTECH_PROFILE_STACK(nullptr);
    MOTECH_PROFILE_FRAME_END();
    const int kept = *block;
    free(block);
    MOTECH_PROFILE_END(zone);
    return kept;
}

/* Each of the two functions has a section of its own, whose ends the linker names. The compiler may
 * not see that they are alike and make one of both. */
#if defined(__clang__)
#define ALONE(place) [[gnu::noinline, gnu::used, gnu::section(place)]]
#else
#define ALONE(place) [[gnu::noipa, gnu::used, gnu::section(place)]]
#endif

/** Works with every mark that a game sets. */
ALONE("marked_code") static uint32_t marked(uint32_t value) {
    MOTECH_PROFILE_BEGIN(zone, "Release Zone", MOTECH_PROFILE_TAG_GAME, MOTECH_PROFILE_CPU);
    MOTECH_PROFILE_COMPILE_BEGIN(compile, "Release Compile", MOTECH_PROFILE_TAG_GPU);
    const uint32_t mixed = value * 31u ^ value >> 3;
    MOTECH_PROFILE_COMPILE_END(compile, MOTECH_PROFILE_PIPELINE);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, mixed);
    MOTECH_PROFILE_ARENA("Release Arena", MOTECH_PROFILE_TAG_GAME, mixed, 2);
    MOTECH_PROFILE_SEND(&g_kept);
    MOTECH_PROFILE_TAKE("Release Take", MOTECH_PROFILE_TAG_GAME, &g_kept);
    MOTECH_PROFILE_GPU_TIME(mixed);
    MOTECH_GL_PASS_BEGIN(&g_kept, pass, "Release Pass");
    MOTECH_GL_PASS_END(&g_kept);
    MOTECH_PROFILE_STACK(&g_kept);
    MOTECH_PROFILE_FRAME_END();
    MOTECH_PROFILE_END(zone);
    return mixed;
}

/** Works the same without one. */
ALONE("plain_code") static uint32_t plain(uint32_t value) {
    const uint32_t mixed = value * 31u ^ value >> 3;
    return mixed;
}

extern const unsigned char __start_marked_code[], __stop_marked_code[];
extern const unsigned char __start_plain_code[], __stop_plain_code[];

/** True when the marks left the code of a function as it is without them. */
static bool marks_cost_nothing(void) {
    const size_t with = (size_t)(__stop_marked_code - __start_marked_code);
    const size_t without = (size_t)(__stop_plain_code - __start_plain_code);
    (void)printf("%zu bytes of code with the marks, %zu without\n", with, without);
    return marked(7) == plain(7) && with > 0 && with == without &&
           memcmp(__start_marked_code, __start_plain_code, with) == 0;
}

int main(void) {
    int found = held(play(1) != 1, "a broken block");
    found += held(motech_profiler_create != nullptr, "plugin.c");
    found += held(mp_writer_start != nullptr, "writer.c");
    found += held(mp_write_metrics != nullptr, "metrics.c");
    found += held(mp_calls_start != nullptr, "calls.c");
    found += held(mp_write_report != nullptr, "report.c");
    found += held(mp_function_name != nullptr, "names.c");
    found += held(motech_profiler_start != nullptr, "switch.c");
    found += held(__wrap_malloc != nullptr, "heap.c");
    found += held(mp_locks_start != nullptr || __wrap_pthread_mutex_lock != nullptr, "locks.c");
    found += held(motech_gl_passes_create != nullptr, "gl.c");
    found += held(!marks_cost_nothing(), "code of the marks");
    found += held(motech_profile_bind != nullptr, "the seam");
    return found != 0;
}

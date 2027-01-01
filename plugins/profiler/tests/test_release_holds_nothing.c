#include <stdio.h>
#include <stdlib.h>

#include "heap_wrap.h"
#include "internal.h"

/*
 * A game without the profiler seam that still links the plugin and uses every mark. It names one
 * symbol of each unit of the plugin and of the seam. A weak name pulls no unit out of a library, so
 * it is null unless something else brought its unit into the program.
 */

static_assert(MOTECH_PROFILE == 0, "this program stands for a release");

/* Their headers declare them only in a build with the seam. */
int motech_profile_bind(const MoTechProfilerApi *api);
int motech_profiler_start(const char *folder);

#pragma weak motech_profiler_create
#pragma weak mp_writer_start
#pragma weak mp_write_metrics
#pragma weak mp_calls_start
#pragma weak mp_write_report
#pragma weak mp_function_name
#pragma weak motech_profiler_start
#pragma weak __wrap_malloc
#pragma weak motech_profile_bind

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
    MOTECH_PROFILE_ARENA("Release Arena", MOTECH_PROFILE_TAG_GAME, 1, 2);
    MOTECH_PROFILE_GPU_TIME(1);
    MOTECH_PROFILE_STACK(nullptr);
    MOTECH_PROFILE_FRAME_END();
    const int kept = *block;
    free(block);
    MOTECH_PROFILE_END(zone);
    return kept;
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
    found += held(motech_profile_bind != nullptr, "the seam");
    return found != 0;
}

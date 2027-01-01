#include <stdlib.h>

#include "motech_profiler.h"

/*
 * A game without the profiler seam that still links the plugin and uses every mark. The test reads
 * the symbols and the texts of this program and finds nothing of the profiler.
 */

static_assert(MOTECH_PROFILE == 0, "this program stands for a release");

int main(int argc, char **argv) {
    MOTECH_PROFILE_BEGIN(zone, "Release Zone", MOTECH_PROFILE_TAG_GAME, MOTECH_PROFILE_CPU);
    char *block = (char *)malloc((size_t)argc);
    if (!block) {
        return 1;
    }
    block[0] = argv[0] ? argv[0][0] : 0;
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, 1);
    MOTECH_PROFILE_ARENA("Release Arena", MOTECH_PROFILE_TAG_GAME, 1, 2);
    MOTECH_PROFILE_GPU_TIME(1);
    MOTECH_PROFILE_STACK(nullptr);
    MOTECH_PROFILE_FRAME_END();
    const int rc = block[0] == 1;
    free(block);
    MOTECH_PROFILE_END(zone);
    return rc;
}

#include "motech/profiler.h"
#include "timed_library.h"

/*
 * A game without one line about a run. The same program is built with and without the seam:
 * check_timed_game.cmake reads the call tree of the one and the symbols of the other.
 */

/* Clang leaves a function that it puts into its caller out of the tree, so these stay apart. */

/** The frames that the game plays. */
enum { FRAMES = 20, NUMBERS = 1000, SUM = 499500 };

/** Works inside a zone of its own, as the physics of a game does. */
[[gnu::noinline]] static int step_world(void) {
    MOTECH_PROFILE_BEGIN(zone, "World Step", MOTECH_PROFILE_TAG_PHYSICS, MOTECH_PROFILE_WALL);
    const int sum = library_sum(NUMBERS);
    MOTECH_PROFILE_END(zone);
    return sum;
}

/** Plays one frame. */
[[gnu::noinline]] static int play_frame(void) {
    const int sum = step_world();
    MOTECH_PROFILE_FRAME_END();
    return sum;
}

int main(void) {
    int (*volatile frame)(void) = play_frame; /* a call that no optimizer folds */
    int broken = 0;
    for (int i = 0; i < FRAMES; i++) {
        broken += frame() != SUM;
    }
    return broken;
}

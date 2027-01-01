#ifndef MOTECH_MUSIC_STACK_H
#define MOTECH_MUSIC_STACK_H

#include <stddef.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The names of music cues and the stack of the cues that wait under the one that plays. A
 * game pushes a cue for a passing state and pops it to go back to the song before, at the frame
 * where it was left. Nothing here allocates or plays.
 */

/* The bytes of a cue name and of the path of a song, the NUL included. */
constexpr size_t MOTECH_MUSIC_CUE_MAX = 64;
constexpr size_t MOTECH_MUSIC_PATH_MAX = 256;
/* The cues that a stack holds, the one that plays included. */
constexpr size_t MOTECH_MUSIC_STACK_DEPTH = 8;

/**
 * One cue of the stack.
 * @behavior Names the cue, the song that was picked for it and the frame where that song goes on.
 * path is the one of a MoTechMusicChoice, so a cue with many songs goes back to the same one. It is
 * empty for a song without a file.
 * @invariant cue passes motech_music_cue_valid, but for an empty one that stands for no cue. Both
 * texts end inside their bytes.
 */
typedef struct MoTechMusicContext {
    char cue[MOTECH_MUSIC_CUE_MAX];
    char path[MOTECH_MUSIC_PATH_MAX];
    size_t start_frame;
} MoTechMusicContext;

/**
 * The stack of cues.
 * @behavior Holds the cue that plays on top of those that wait.
 * @invariant All zero is an empty stack. Only the calls of this header change it. It owns nothing,
 * so a copy is a saved stack.
 */
typedef struct MoTechMusicStack {
    MoTechMusicContext contexts[MOTECH_MUSIC_STACK_DEPTH];
    size_t depth;
} MoTechMusicStack;

/**
 * Checks a cue name.
 * @behavior Returns true for parts of a to z, 0 to 9, '_' and '-' with one '/' between two, such as
 * "level/harbor".
 * @invariant A name has at least one part, no empty part and fits MOTECH_MUSIC_CUE_MAX. Null gives
 * false.
 */
[[nodiscard]] bool motech_music_cue_valid(const char *cue);
/**
 * Puts a cue on top.
 * @behavior Saves left_frame, the motech_music_position of the song that plays, in the cue that was
 * on top and puts next over it. On an empty stack left_frame does not count.
 * @invariant Changes nothing when it refuses. Returns MOTECH_ERR_INVALID for a null argument or a
 * context that breaks its rule and MOTECH_ERR_FULL with MOTECH_MUSIC_STACK_DEPTH cues.
 */
[[nodiscard]] int motech_music_stack_push(MoTechMusicStack *stack, const MoTechMusicContext *next,
                                          size_t left_frame);
/**
 * Takes the top cue off.
 * @behavior Writes the cue that is on top now, whose start_frame is where its song was left. After
 * the last cue that is an empty context, so the game stops its music.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument and MOTECH_ERR_NOT_FOUND on an empty
 * stack, and then writes nothing.
 */
[[nodiscard]] int motech_music_stack_pop(MoTechMusicStack *stack, MoTechMusicContext *back);
/**
 * Changes the top cue.
 * @behavior Puts next in the place of the top cue. The cues under it stay as they are. On an empty
 * stack it is the first cue.
 * @invariant Returns MOTECH_ERR_INVALID and changes nothing for a null argument or a context that
 * breaks its rule.
 */
[[nodiscard]] int motech_music_stack_replace(MoTechMusicStack *stack,
                                             const MoTechMusicContext *next);
/**
 * Reads the top cue.
 * @behavior Returns the cue that plays, or nullptr on an empty stack.
 * @invariant The pointer is good until the next change of the stack. Null gives nullptr.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechMusicContext *)
    motech_music_stack_top(const MoTechMusicStack *stack MOTECH_BORROWED);

#endif

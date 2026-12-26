#ifndef MOTECH_GAMEMODE_HUD_H
#define MOTECH_GAMEMODE_HUD_H

#include <stdint.h>

/**
 * @module The display of a game mode: numbers for one viewer, which each title draws in its own
 * art. A mode MUST NOT put a word or a picture here. Include motech/gamemode.h, which includes this
 * file.
 */

/* The most lines that a mode shows one viewer. */
#define MOTECH_GAME_HUD_MAX 4u

/**
 * What a line of the display shows.
 * @behavior Names a number that every title can draw. CLOCK and HOLD count ticks.
 * @invariant 0 is no kind.
 */
typedef enum MoTechGameHudKind : uint32_t {
    MOTECH_GAME_HUD_SCORE = 1,
    MOTECH_GAME_HUD_ROUND_SCORE,
    MOTECH_GAME_HUD_OBJECTIVE,
    MOTECH_GAME_HUD_CLOCK,
    MOTECH_GAME_HUD_HOLD,
    MOTECH_GAME_HUD_LIVES,
    MOTECH_GAME_HUD_REMAINING /* seats or teams still in */
} MoTechGameHudKind;

/**
 * One line of the display of a viewer.
 * @behavior Gives a value and its limit.
 * @invariant limit is 0 for none.
 */
typedef struct MoTechGameHudItem {
    uint32_t kind; /* MoTechGameHudKind */
    int32_t value;
    int32_t limit;
} MoTechGameHudItem;

#endif

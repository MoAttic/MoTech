#ifndef MOTECH_GAMEMODE_STATE_H
#define MOTECH_GAMEMODE_STATE_H

#include "motech/gamemode.h"
#include "motech/state.h"
#include "motech/status.h"

/**
 * @module The state part of a match, for a rollback, a save and a state hash. The saved form holds
 * the id of the mode and no pointer. A restore MUST have a registry that holds this mode.
 */

/**
 * The owner of the state part of a match.
 * @behavior Ties a match to the registry that finds its mode again.
 * @invariant The caller keeps it alive as long as the part.
 */
typedef struct MoTechGameMatchState {
    MoTechGameMatch *match;
    const MoTechGameModes *modes;
} MoTechGameMatchState;

/**
 * Makes the part "game mode" of the tick state.
 * @behavior Fills a part that saves, restores and hashes the match and both of its arrays. Its size
 * comes from the seat and team counts, so make it again after a start with other counts.
 * @invariant The match must have its arrays, or the call returns MOTECH_ERR_INVALID. A match above
 * MOTECH_STATE_PART_MAX_BYTES returns MOTECH_ERR_FULL. A restore with an unknown mode returns
 * MOTECH_ERR_NOT_FOUND, and one with other counts or a bad index MOTECH_ERR_FORMAT. Both change
 * nothing.
 */
[[nodiscard]] int motech_game_match_state_part(MoTechGameMatchState *state, MoTechStatePart *out);

#endif

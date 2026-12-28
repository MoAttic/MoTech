<!-- motech:generated, do not edit by hand -->
[Prev](gamemode.md) | [Up](../../Home.md) | [Next](picture_clock.md)

# gamemode_state

The state part of a match, for a rollback, a save and a state hash. The saved form holds the id of the mode and no pointer. A restore MUST have a registry that holds this mode.

- Module: `gamemode`
- Header: `include/motech/gamemode_state.h`
- Source: `src/core/gamemode_state.c`

## Types

- `MoTechGameMatchState`: Ties a match to the registry that finds its mode again.

## Functions

- `motech_game_match_state_part`: Fills a part that saves, restores and hashes the match and both of its arrays. Its size comes from the seat and team counts, so make it again after a start with other counts.

---

## Related

- Module: `gamemode`
- Uses:
  - [status](../../include/motech/status.md)
  - [gamemode](gamemode.md)
  - [state](state.md)
- Used By: none

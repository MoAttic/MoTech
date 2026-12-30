[Up](Home)

# Game Modes

`motech/gamemode.h` splits a game mode from the title that plays it. A mode is one constant table of data and callbacks. The title tells the match facts, such as "seat 3 eliminated seat 5". The mode changes the match record and asks for effects, such as "respawn seat 5". The title carries them out, so no mode names a weapon, a body or a sound. The module is optional, and a title without matches leaves it out. See [Genres](Genres).

`motech_gamemode` needs only the contracts and the random numbers. It allocates nothing and has no global state, so two matches can run side by side.

## Words

- A seat is one place of a match. In a title with netplay its index is the participant id.
- A side is a team when any present seat has one, else a seat. Limits and wins compare sides.
- Indices are `uint32_t`. `UINT32_MAX` means none, and in `participants_max` and `teams_max` it means no cap. The caller owns the seat and team arrays, so only its memory bounds a match.

## A title

1. Keep a zeroed `MoTechGameModes` and register the built in modes, then those of mods. The order is the order of the menus.
2. Offer a mode only where `motech_game_mode_fits` is true. Show its rules with their labels and ranges.
3. Fill `MoTechGameSetup`: the arrays, `PRESENT` and a team for each seat, one value for each rule.
4. Call `motech_game_match_start`.
5. In each fixed step state the facts with `spawned`, `eliminated`, `touched` and `left`, then call `motech_game_match_tick` once.
6. Set `effect_count` to 0 before each of these calls and carry out the effects after it.
7. In `ROUND_OVER` show the round, then call `motech_game_match_next_round`. A seat that leaves meanwhile is stated as left after that call.
8. In `MATCH_OVER` read `result`.

The title reads the seat flags and never asks which mode runs. `RESTRICT_ATTACK` stops an attack and `RESTRICT_PICKUP` a pickup.

## Places and traits of a title

The upper 16 bits of `traits` and `markers`, `MOTECH_GAME_TITLE_BITS`, belong to the title. The lower bits belong to MoTech, and a lower bit without a name is refused.

```c
constexpr uint32_t MARKER_CHECKPOINTS = 1u << 16;
```

A mode sets the bit in its `markers`. The title sets it in the markers of each level that has the place. `motech_game_mode_fits` then offers the mode only there. MoTech reads no trait of the title.

## Teams

- `teams_max` 0 is a mode without teams. `teams_min` 0 with `teams_max` of 2 or more makes them optional.
- Every present seat has a team or none has. A mode may give the teams in `match_start`.
- The team after `match_start` is the `home_team`. A mode with `TEAM_CHANGE` moves seats during a round, and each new round begins with the home teams.

## A mode

| Callback | Runs |
|---|---|
| `match_start` | once, before the phase is `PLAY` |
| `round_start` | when a round begins, with no seat in the world |
| `spawned` | when a seat entered the world |
| `eliminated` | when a seat fell, with who caused it |
| `touched` | when a living seat reached an object |
| `left` | when a seat leaves the match |
| `tick` | once for each fixed step, after the clocks moved |
| `decide` | after `eliminated`, `touched`, `left` and `tick` |
| `hud` | when the title builds the display of a viewer |

- State of a seat belongs in `MoTechGameSeat`, state of the match in `bytes`. Write numbers there with `motech_state_put_u32`.
- Draw with `motech_shared_random_keyed` only, so a predicted tick gives the same numbers.
- Objects move by effects alone. A mode with `CARRY` takes every object from a seat that fell or leaves, or the match ends with `MOTECH_ERR_CONTRACT`.
- Seconds are ticks in the match. `motech_game_rule` returns ticks for both rules in seconds.
- `decide` calls `motech_game_decide_last`, then `motech_game_decide_limit`, or writes the phase and the result. A call that finds the round already over does nothing.
- The match counts who won each round and ends when a side reaches the `ROUNDS` rule. A mode does not count rounds.

```c
static int decide(MoTechGameStep *step) {
    int rc = motech_game_decide_last(step);
    return rc == MOTECH_OK ? motech_game_decide_limit(step, MOTECH_GAME_RULE_ROUNDS) : rc;
}
```

## State

`motech_game_match_state_part` makes the part "game mode" of the tick state. It holds the id of the mode, the match, both arrays and `bytes`. A restore finds the mode in the registry by its id. It checks every index first and changes nothing when it refuses.

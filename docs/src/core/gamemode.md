<!-- motech:generated, do not edit by hand -->
[Prev](fs_win32.md) | [Up](../../Home.md) | [Next](gamemode_state.md)

# gamemode

The game modes of a title: a registry of mode tables, the record of one match and the callbacks that decide it. A seat is one place of a match, and its index is the participant id in a title with netplay. A callback MUST NOT render, play sound, allocate or read a clock.

- Module: `gamemode`
- Header: `include/motech/gamemode.h`
- Source: `src/core/gamemode.c`

## Types

- `MoTechGameTraits`: Each bit states one property that a title may read without a callback.
- `MoTechGameMarkers`: Each bit names one group of markers. A mode fits an arena that has all of its groups.
- `MoTechGameRuleKind`: Names the unit of a rule. A mode has at most one rule of each kind. 0 is no kind.
- `MoTechGameRule`: Gives a menu its label and range, and the match its value.
- `MoTechGameSeatFlags`: The title reads the bits each tick instead of asking which mode runs.
- `MoTechGameSeat`: Holds the numbers that modes, menus and results share, and all that a mode keeps for a seat. A mode adds round_score to score when the round ends.
- `MoTechGameTeam`: Holds what its seats earned while they were in it, and the rounds it won.
- `MoTechGameObjectState`: ABSENT is not in the world. HOME is at its marker. Only effects change the state.
- `MoTechGameObject`: Says who has it and for how long. The title owns its exact position.
- `MoTechGamePhase`: ROUND_OVER waits for motech_game_match_next_round. MATCH_OVER is final.
- `MoTechGameResult`: Names one seat, one team, or neither for a draw. At most one of the two is set.
- `MoTechGameMatch`: Holds everything that a mode reads or writes. `bytes` belongs to the mode alone, which writes numbers there with motech_state_put_u32, so that every machine saves the same bytes.
- `MoTechGameEffectKind`: The comment of each kind names its members. Forms and cues are numbers of the title.
- `MoTechGameEffect`: The title carries out effects in order, after the call returns and before the next.
- `MoTechGameStep`: Gives the match, the shared random record and room for effects.
- `MoTechGameModeDef`: Describes the mode for menus and holds its callbacks. A negative status of any but hud ends the match as a draw. credited is MOTECH_GAME_SEAT_NONE when nobody caused the fall, and the victim itself for a self elimination. decide stays in PLAY, or sets ROUND_OVER and round_result, or sets MATCH_OVER and result. hud writes at most `capacity` items and changes nothing.
- `MoTechGameModes`: Keeps the order of registration. Ids are unique. A zeroed record is empty.
- `MoTechGameSetup`: Names the mode, the arrays that the match will use and one value for each rule. The caller sets flags of each seat to PRESENT or 0, and team to a team or MOTECH_GAME_TEAM_NONE.

## Functions

- `motech_game_mode_check`: Returns MOTECH_OK, a refusal of motech_table_check or MOTECH_ERR_CONTRACT.
- `motech_game_modes_register`: Checks the table and appends it. A taken id returns MOTECH_ERR_EXISTS and a full registry MOTECH_ERR_FULL. A refused call changes nothing.
- `motech_game_modes_find`: Returns the table, or nullptr when no mode has the id.
- `motech_game_mode_fits`: Returns true when `markers` holds every place of the mode and both counts are in range. 0 teams fit a mode with optional teams or none, and 1 team never fits.
- `motech_game_match_start`: Clears the record and the arrays, then runs match_start and round_start.
- `motech_game_match_next_round`: Clears round_score, the objects and every flag but PRESENT, gives each seat its home_team, then runs round_start. Any phase but ROUND_OVER returns MOTECH_ERR_INVALID.
- `motech_game_match_tick`: Moves the clocks and the hold time of each carrier, then runs tick and decide.
- `motech_game_match_spawned`: Sets ALIVE and runs spawned.
- `motech_game_match_eliminated`: Counts the fall and the elimination, clears ALIVE, then runs eliminated and decide.
- `motech_game_match_touched`: Runs touched and decide.
- `motech_game_match_left`: Runs left, clears every flag, then runs decide.
- `motech_game_match_hud`: Runs hud, or writes no item for a mode without one.
- `motech_game_effect`: Appends the effect and moves the object in the match when it names one. No room returns MOTECH_ERR_FULL and a bad member MOTECH_ERR_INVALID.
- `motech_game_score`: Adds both amounts. A sum outside 32 bits returns MOTECH_ERR_INVALID and adds nothing.
- `motech_game_team_set`: Keeps the totals of both teams. After match_start the mode needs TEAM_CHANGE.
- `motech_game_rule`: Returns the value of the rule of this kind, or 0 when the mode has none.
- `motech_game_decide_limit`: Sets MATCH_OVER when a side reached the rule of this kind. When SECONDS ran out it ends the round with ROUNDS, else the match. The highest total of `kind` wins and equal ones draw.
- `motech_game_decide_last`: Sets ROUND_OVER with ROUNDS, or else MATCH_OVER, when at most one seat, or one team when any seat has one, is not OUT. None left gives a draw.

---

## Related

- Module: `gamemode`
- Uses:
  - [gamemode_hud](../../include/motech/gamemode_hud.md)
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [plugin](plugin.md)
  - [shared_random](shared_random.md)
- Used By:
  - [gamemode_state](gamemode_state.md)

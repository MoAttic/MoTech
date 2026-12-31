<!-- motech:generated, do not edit by hand -->
[Prev](record.md) | [Up](../../Home.md) | [Next](../character_blend/character_blend.md)

# select_exit

The way a pack character leaves the character select screen, read from the optional file motech.select-exit/1: the move it plays, the prop that comes along and the path both take. Places are in metres, right handed with y up, and count from where the character stood. It is picture alone and no part of the tick state.

- Module: `character`
- Header: `include/motech/select_exit.h`
- Source: `src/character/select_exit.c`

## Types

- `MoTechSelectExitKey`: Says where the character is at a time and which way it faces.
- `MoTechSelectExitRolling`: Names a node of the model of the prop and its radius in metres.
- `MoTechSelectExit`: Holds what the file says. A character without a prop has an empty prop_model.
- `MoTechSelectExitPose`: Holds the place, the turn and the way gone since the start in metres.

## Functions

- `motech_select_exit_read`: Fills the exit from the bytes of a motech.select-exit/1 document.
- `motech_select_exit_seconds`: Returns the time of its last key.
- `motech_select_exit_at`: Returns the pose between the two keys around the time. Before the start it is the first key, and after the end the last one.
- `motech_select_exit_roll`: Returns the angle in radians, the distance over the radius.

---

## Related

- Module: `character`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
- Used By: none

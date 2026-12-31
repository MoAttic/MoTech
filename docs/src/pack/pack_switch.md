<!-- motech:generated, do not edit by hand -->
[Prev](pack_cues.md) | [Up](../../Home.md) | [Next](select_exit.md)

# pack_switch

Which installed packs a player turned on and off. Each pack has one archived cvar of its own, so the choice lives in the config of the player. Nothing here reads, moves or deletes a file of a pack. A game asks for each pack it finds and leaves out what is off.

- Module: `pack`
- Header: `include/motech/pack_switch.h`
- Source: `src/pack/pack_switch.c`

## Functions

- `motech_pack_switch_name`: Joins the prefix and the id. A dot stands for a minus, which no cvar name takes. Gives MOTECH_ERR_INVALID for an id that is no pack name and MOTECH_ERR_FULL for a short buffer.
- `motech_pack_switch_register`: A pack that the config does not name is on. Gives MOTECH_ERR_FORMAT for a saved value that is neither 0 nor 1, and the pack is on again then. A second call changes nothing.
- `motech_pack_switch_on`: Returns false only for a pack whose switch is off. A pack with no switch is on.
- `motech_pack_switch_set`: Stores the choice and marks the cvar modified, so a game that watches it reloads live. MOTECH_ERR_NOT_FOUND tells that the pack has no switch.

---

## Related

- Module: `pack`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [cvar](../core/cvar.md)
  - [character_pack](character_pack.md)
  - [vfs](vfs.md)
- Used By: none

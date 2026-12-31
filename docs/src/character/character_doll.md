<!-- motech:generated, do not edit by hand -->
[Prev](character_clips.md) | [Up](../../Home.md) | [Next](character_pack.md)

# character_doll

The bones that fall of a pack character, read from motech.ragdoll/1. The file says which joint of a body each bone turns about, so it also tells a game with a skeleton of its own which joint of the rig is a knee or an elbow. The names of the joints say nothing.

- Module: `character`
- Header: `include/motech/character_doll.h`
- Source: `src/character/character_doll.c`

## Types

- `MoTechDollBone`: Names its joint of the rig, the bone it hangs on and what ties the two.
- `MoTechDoll`: Holds the bones in the order of the file, each after the one it hangs on.

## Functions

- `motech_doll_read`: Fills the doll from the bytes of a motech.ragdoll/1 document.

---

## Related

- Module: `character`
- Uses:
  - [pack_fault](../../include/motech/pack_fault.md)
  - [status](../../include/motech/status.md)
  - [character_clips](character_clips.md)
  - [ragdoll_anatomy](ragdoll_anatomy.md)
  - [physics](../physics/physics.md)
- Used By: none

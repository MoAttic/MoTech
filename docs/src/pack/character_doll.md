<!-- motech:generated, do not edit by hand -->
[Prev](catalog_boot.md) | [Up](../../Home.md) | [Next](character_model.md)

# character_doll

The bones that fall of a pack character, read from motech.ragdoll/1. The file says which joint of a body each bone turns about, so it also tells a game with a skeleton of its own which joint of the rig is a knee or an elbow. The names of the joints say nothing.

- Module: `pack`
- Header: `include/motech/character_doll.h`
- Source: `src/pack/character_doll.c`

## Types

- `MoTechDollBone`: Names its joint of the rig, the bone it hangs on and what ties the two.
- `MoTechDoll`: Holds the bones in the order of the file, each after the one it hangs on.

## Functions

- `motech_doll_read`: Fills the doll from the bytes of a motech.ragdoll/1 document.

---

## Related

- Module: `pack`
- Uses:
  - [pack_fault](../../include/motech/pack_fault.md)
  - [status](../../include/motech/status.md)
  - [character_rig](character_rig.md)
  - [physics](../physics/physics.md)
  - [ragdoll_anatomy](../physics/ragdoll_anatomy.md)
- Used By: none

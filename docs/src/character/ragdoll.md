<!-- motech:generated, do not edit by hand -->
[Prev](character_rig.md) | [Up](../../Home.md) | [Next](ragdoll_anatomy.md)

# ragdoll

The checks of a ragdoll and of its drive, and the start of one from a running animation. A Physics plugin that offers MOTECH_PHYSICS_CAP_RAGDOLL links them. The types of its table are in motech/physics.h.

- Module: `character`
- Header: `include/motech/ragdoll.h`
- Source: `src/character/ragdoll.c`

## Types

- `MoTechRagdollEntry`: Gives the world pose of every bone one tick apart, and the exact rate.

## Functions

- `motech_ragdoll_validate`: Checks the joint count, the parents, the bone names, the bodies and the joint limits.
- `motech_ragdoll_drive_validate`: Checks the arrays, every target, every strength, the frequency, damping and torque.
- `motech_ragdoll_enter`: Writes the current pose into every joint body, with the velocity and the spin between the two poses, limited to MOTECH_RAGDOLL_ENTRY_SPEED and to max_spin.

---

## Related

- Module: `character`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [ragdoll_anatomy](ragdoll_anatomy.md)
  - [physics](../physics/physics.md)
- Used By: none

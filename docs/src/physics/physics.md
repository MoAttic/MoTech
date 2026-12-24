<!-- motech:generated, do not edit by hand -->
[Prev](../participant/replay.md) | [Up](../../Home.md) | [Next](../pointer/pointer.md)

# physics

The Physics plugin contract: rigid bodies, raycasts and ragdolls.

- Module: `physics`
- Header: `include/motech/physics.h`
- Source: `src/physics/physics.c`

## Types

- `MoTechShape`: Names the shapes a body can take.
- `MoTechBodyDesc`: Holds the shape, the size, the start position and the mass.
- `MoTechBodyState`: Reports the position and the velocity.
- `MoTechRayHit`: Names the body hit, its ragdoll and joint, the distance and the hit point.
- `MoTechRagdollJoint`: Names a bone, its parent joint and the body of the bone.
- `MoTechRagdollDesc`: Holds the joints of the skeleton and their count.
- `MoTechPhysicsApi`: Steps a world of bodies and ragdolls and answers raycasts.

## Functions

- `motech_ragdoll_validate`: Checks parents, bone names (unique, non empty) and joint count.
- `motech_physics_hit_impulse`: Casts the ray and pushes the body it hits.

---

## Related

- Module: `physics`
- Uses: [status](../../include/motech/status.md), [vec3](../../include/motech/vec3.md)
- Used By: [conformance](../core/conformance.md)

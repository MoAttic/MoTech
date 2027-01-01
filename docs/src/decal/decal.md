<!-- motech:generated, do not edit by hand -->
[Prev](../cursor/cursor.md) | [Up](../../Home.md) | [Next](../frame_budget/frame_budget.md)

# decal

Decals: marks projected onto the triangles of a level mesh, so that they lie on the surfaces and follow their corners, and the ring that fades the oldest mark out. The triangles come in the same float bits on every processor. The ring is state of the game, so a game that rolls back MUST keep it in its tick state.

- Module: `decal`
- Header: `include/motech/decal.h`
- Source: `src/decal/decal.c`

## Types

- `MoTechDecal`: Names the hit point, the normal of the surface hit, the direction of the top of the picture, the half size of the picture, how far the box reaches to both sides of the hit plane, the least dot of a face normal with the hit normal, the lift off the surface and the color.
- `MoTechDecalSlot`: Holds the tick at which the mark started to fade.
- `MoTechDecalRing`: Holds the places, how many marks stay at full strength, how long a fade takes in ticks and where the next mark goes. The game keeps the triangles of a mark under the number of its place.

## Functions

- `motech_decal_project`: Cuts every triangle of the mesh to the box of the mark and writes the pieces as a list of triangles with no index, with u and v from 0 to 1 and the normal of the face. A face that is turned from the hit plane counts as folded out of it around the line where the two meet, so the picture runs over a corner with no stretch. A turned face that rises above the hit plane counts only when it looks at the hit, and one that drops below it only when it looks away, as the side of a step does. Each vertex is lifted off its face by offset.
- `motech_decal_ring_init`: Takes the places and empties the ring.
- `motech_decal_ring_push`: Writes the number of the place. When limit marks stand at full strength, the oldest of them starts to fade at this tick. When every place is taken, the oldest mark goes at once.
- `motech_decal_ring_alpha`: Returns 1 for a mark that stays, a share that falls to 0 over fade_ticks for a mark that fades and 0 for a place without a mark.

---

## Related

- Module: `decal`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
  - [physics](../physics/physics.md)
  - [scene](../render/scene.md)
- Used By: none

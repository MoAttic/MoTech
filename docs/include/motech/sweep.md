<!-- motech:generated, do not edit by hand -->
[Prev](status.md) | [Up](../../Home.md) | [Next](vec3.md)

# sweep

The broadphase of a swept body: the box it can touch on its way, the triangles that box leaves out, and a list of the objects on the way that grows with them. The exact test stays with the caller. What is left out here the exact test would refuse too, so a caller gets the same contact, bit for bit, with or without it.

- Module: `contracts`
- Header: `include/motech/sweep.h`

## Types

- `MoTechSweepBody`: slack is how far behind its start the exact test still takes a contact. margin is the length that the rounding of the exact test may move a point, in the units of the level.
- `MoTechSweepBox`: motech_sweep_box fills it once for a sweep, and it serves any number of triangles.
- `MoTechSweepHit`: at is the part of the way where the sweep meets it.
- `MoTechSweepHits`: Holds the first hits in itself, so a common sweep asks for no memory. items is where all of them stand.

## Functions

- `motech_sweep_box`: Covers the way from one point to the other, grown by the body, its slack and its margin.
- `motech_sweep_past`: Returns true when all are below low or all are above high.
- `motech_sweep_misses`: Returns true for a triangle that lies past one side of the box. The rounded normal of a sliver tilts, and the exact test can then find a contact beside the triangle, so a sliver is never left out.
- `motech_sweep_hits_start`: Points the list at its own room.
- `motech_sweep_hits_add`: Doubles the room when it is full.
- `motech_sweep_hits_end`: Gives its memory back and leaves it empty and ready for the next sweep.

---

## Related

- Module: `contracts`
- Uses:
  - [safety](safety.md)
  - [vec3](vec3.md)
- Used By: none

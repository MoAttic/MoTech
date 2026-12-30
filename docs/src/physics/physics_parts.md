<!-- motech:generated, do not edit by hand -->
[Prev](physics.md) | [Up](../../Home.md) | [Next](physics_state.md)

# physics_parts

What the bodies of the Physics plugin contract are made of and how they meet: shapes, level meshes, compounds of boxes and hulls, joints between any two bodies, and the contacts of a step. They carry no rule of a vehicle, a crane or a door, so the handling stays with the title. `motech/physics.h` has the calls and includes this header.

- Module: `physics`
- Header: `include/motech/physics_parts.h`
- Source: `src/physics/physics_parts.c`

## Types

- `MoTechShape`: Names the shapes a body can take.
- `MoTechLevelMesh`: Lists the corners, three indices and one surface number for each triangle.
- `MoTechPartKind`: `BOX` takes half extents. `HULL` is the smallest convex solid around its points.
- `MoTechCompoundPart`: Holds the kind, its size or its points, its place in the body and a surface number that a raycast and a contact report.
- `MoTechCompoundDesc`: Lists 1 to MOTECH_COMPOUND_MAX_PARTS parts that move as one rigid body.
- `MoTechBodyJointKind`: `FIXED` welds them. `HINGE` turns body b around the x axis of the frames, in radians. `SLIDER` moves body b along that axis, in units, and never turns it.
- `MoTechBodyJointDesc`: Each frame is a pose as its body sees it. The place of the joint is 0 where both frames agree, and grows as b turns counter clockwise around the axis or moves along it.
- `MoTechBodyDriveMode`: `OFF` leaves it to forces. `PLACE` pulls it to a place like a damped spring. `SPEED` keeps a speed like a motor.
- `MoTechBodyJointDrive`: Holds the mode, the wanted place or speed and the most force, or torque of a hinge. The hertz and damping_ratio shape the spring of `PLACE`.
- `MoTechBodyJointState`: Reports the place and its change per second, in radians or units.
- `MoTechContact`: speed is how fast they closed in at the touch, before the step stopped them. impulse is the push along the normal of the whole step, a weight that rests included. The point, the normal and the surfaces are those of the fastest touch.

## Functions

- `motech_level_mesh_validate`: Checks the arrays, the counts, every index and every corner.
- `motech_compound_validate`: Checks the counts, the kinds, the sizes, the places and every point.
- `motech_body_joint_validate`: Checks the kind, the ids, both frames, the limits and the friction.
- `motech_body_joint_drive_read`: Checks the mode, the target, the spring and the force. out may be the drive itself.

---

## Related

- Module: `physics`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
- Used By:
  - [physics](physics.md)
